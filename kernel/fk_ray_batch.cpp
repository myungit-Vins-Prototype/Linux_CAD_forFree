#include "fk_ray_batch.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <new>
#include <optional>
#include <numeric>
#include <stdexcept>

#include "fk_cancel.h"
#include "fk_cache_budget.h"
#include "fk_parallel.h"
#include "fk_precision.h"

namespace ForgeCad::Kernel {
namespace {

constexpr std::size_t globalLimit = 64u * 1024 * 1024;
constexpr std::size_t globalClassifierLimit = 32u * 1024 * 1024;
constexpr unsigned sparseThreshold = 3;
constexpr std::size_t conservativeRemaining = 32;

// Il costo di partizione cresce con la profondita' del BVH. Anticipare
// solo quando tre dei primi quattro raggi hanno gia' escluso oltre l'80%
// delle facce. Su campioni tardivi o misti resta il margine di 32 raggi.
constexpr std::size_t minimumRemaining(std::size_t faces, std::size_t sampled) {
    if (sampled > 4) return conservativeRemaining;
    if (faces <= 512) return 12;
    if (faces <= 2048) return 20;
    if (faces <= 8192) return 28;
    return conservativeRemaining;
}

int directionGroup(const Vec3 &u, bool window) {
    int axis = 0;
    for (int d = 1; d < 3; ++d)
        if (std::abs(u[d]) > std::abs(u[axis])) axis = d;
    return (window ? 6 : 0) + 2 * axis + (u[axis] < 0);
}

void observe(std::atomic<signed char> &score, std::size_t hits, std::size_t faces) {
    // Isteresi del selettore leggero: conteggio sul filtro gia' eseguito.
    const int delta = 5ull * hits < faces ? 1 : (4ull * hits > faces ? -1 : 0);
    if (!delta) return;
    auto old = score.load(std::memory_order_relaxed);
    while (old + delta >= -2 && old + delta <= 2)
        if (score.compare_exchange_weak(old, static_cast<signed char>(old + delta), std::memory_order_relaxed)) return;
}

struct Candidate {
    double distance;
    FaceId face;
    std::uint32_t position;
};

// Buffer privato del raggio. Per i casi piccoli non si alloca neppure
// il vettore temporaneo dello stable_sort. Le posizioni sono quelle
// dell'indice piatto, anche se il BVH visita le facce in un altro ordine.
class RayQuery {
public:
    RayQuery(const Vec3 &o, const Vec3 &d, double tol, const Interval *w)
        : origin(o), unit(normalized(d)), scale(norm(d)), tolerance(tol), window(w) {}

    bool overlaps(const Box &raw, Interval &range) const {
        return clipLineToBox(origin, unit, raw.padded(10.0 * tolerance), range) && range.hi >= 0.0
            && (!window || !(range.hi < window->lo || range.lo > window->hi));
    }

    void consider(FaceId f, const Box &box, std::size_t position) {
        Interval range;
        if (!overlaps(box, range)) return;
        const Candidate c{std::max(0.0, range.lo), f, static_cast<std::uint32_t>(position)};
        if (count < local.size()) local[count] = c;
        else {
            if (count == local.size()) {
                overflow.reserve(2 * local.size());
                overflow.insert(overflow.end(), local.begin(), local.end());
            }
            overflow.push_back(c);
        }
        ++count;
    }

    void scan(const RayFaceIndex &index) {
        for (std::size_t i = 0; i < index.faces.size(); ++i)
            consider(index.faces[i].first, index.faces[i].second, i);
    }

    bool resolve(const Body &body, double &t, FaceId *face, RayBatch *batch = nullptr) {
        Candidate *first = overflow.empty() ? local.data() : overflow.data();
        std::sort(first, first + count, [](const Candidate &a, const Candidate &b) {
            return a.distance < b.distance || (a.distance == b.distance && a.position < b.position);
        });
        double best = 1e300;
        FaceId bestFace;
        for (const Candidate *candidate = first; candidate != first + count; ++candidate) {
            if (candidate->distance > best) break;
            const FaceId f = candidate->face;
            bool grazing = false;
            std::vector<double> hits;
            try {
                hits = intersectLineSurface(origin, unit, *body.face(f).surface, grazing, tolerance);
            } catch (const std::domain_error &) {
                continue;
            }
            for (double hit : hits) {
                if (hit < 0.0 || hit >= best) continue;
                if (window && (hit < window->lo || hit > window->hi)) continue;
                try {
                    const Vec3 point = origin + hit * unit;
                    const auto location = batch ? batch->classify(f, point, tolerance)
                                                : classifyPointOnFace(body, f, point, tolerance);
                    if (location != PointLocation::Outside) {
                        best = hit;
                        bestFace = f;
                    }
                } catch (const std::exception &) {
                }
            }
        }
        if (best == 1e300) return false;
        t = best / scale;
        if (face) *face = bestFace;
        return true;
    }

    const Vec3 &origin;
    Vec3 unit;
    double scale, tolerance;
    const Interval *window;
    std::size_t count = 0;
private:
    std::array<Candidate, 8> local;
    std::vector<Candidate> overflow;
};

} // namespace

bool firstRayHit(const Body &body, const Vec3 &origin, const Vec3 &direction, double tolerance, double &t,
                 FaceId *face, const RayFaceIndex *index, const Interval *window) {
    RayQuery query(origin, direction, tolerance, window);
    if (index) {
        Interval range;
        if (!query.overlaps(index->bounds, range)) return false;
        query.scan(*index);
    } else {
        std::size_t position = 0;
        for (FaceId f : body.faceIds()) query.consider(f, faceBox(body, f), position++);
    }
    return query.resolve(body, t, face);
}

// I nodi della tabella, i dati condivisi e i contenitori di PreparedFace
// usano la stessa risorsa. Anche le allocazioni transitorie di una crescita
// vengono prenotate prima di chiedere memoria all'allocatore.
struct RayBatch::ClassifierCache final : std::pmr::memory_resource {
    struct Entry {
        std::optional<FaceClassifier> ready;
    };

    const std::size_t limit, sharedLimit;
    const double tolerance, precision;
    std::atomic<std::size_t> bytes{0}, built{0}, hits{0};
    // 61 contatori a corrispondenza diretta. Una collisione puo' ritardare
    // il riuso, mai confondere due facce: la chiave completa resta in tabella.
    std::array<std::atomic<std::uint64_t>, 61> recent{};
    std::mutex mutex;
    bool full = false;
    using Table = std::pmr::map<int, Entry>;
    Table entries{this};

    // Solo rimandi a nodi pronti. Inserire in map non sposta i nodi e il
    // lotto li conserva immutabili fino alla fine di tutti i worker.
    // 11 posizioni per distribuire anche serie di solidi da 6 facce.
    std::array<std::atomic<const Table::value_type *>, 11> published{};

    ClassifierCache(std::size_t local, std::size_t shared, double tol)
        : limit(local), sharedLimit(shared), tolerance(tol), precision(linearResolution()) {
        for (auto &slot : published) slot.store(nullptr, std::memory_order_relaxed);
        for (auto &slot : recent) slot.store(0, std::memory_order_relaxed);
    }

    bool repeated(const Body &body, FaceId f, bool sparseBatch) {
        const auto id = static_cast<std::uint32_t>(f.index);
        auto &slot = recent[id % recent.size()];
        const std::uint64_t key = (std::uint64_t(id) + 1) << 3;
        auto old = slot.load(std::memory_order_relaxed);
        for (;;) {
            if (old == key + 7) return true;
            auto next = (old >> 3) == (key >> 3) ? old + 1 : key + 1;
            // Pochi raggi per faccia: un piano con un solo contorno e'
            // economico. Attendi sei usi invece di tre per prepararlo.
            if (next == key + 3) {
                const auto &face = body.face(f);
                if (!sparseBatch || face.loops.size() != 1 || face.surface->type() != SurfaceType::Plane)
                    next = key + 7;
            } else if (next == key + 6) next = key + 7;
            if (slot.compare_exchange_weak(old, next, std::memory_order_relaxed)) return next == key + 7;
        }
    }

    // La tabella e' locale al lotto, non elimina ne' modifica classificatori
    // gia' pubblicati. Il puntatore resta valido fino al join dei worker.
    const FaceClassifier *lookup(const Body &body, FaceId face, bool count, bool sparseBatch) {
        if (!repeated(body, face, sparseBatch)) return nullptr;
        auto &slot = published[static_cast<std::uint32_t>(face.index) % published.size()];
        const auto *node = slot.load(std::memory_order_acquire);
        if (node && node->first == face.index) {
            if (count) hits.fetch_add(1, std::memory_order_relaxed);
            return &*node->second.ready;
        }
        Table::value_type *entry;
        {
            std::lock_guard<std::mutex> lock(mutex);
            const auto it = entries.find(face.index);
            if (it != entries.end()) {
                // Dopo un rifiuto o durante la costruzione si va in diretta.
                if (!it->second.ready) return nullptr;
                slot.store(&*it, std::memory_order_release);
                if (count) hits.fetch_add(1, std::memory_order_relaxed);
                return &*it->second.ready;
            }
            if (full) return nullptr;
            try {
                // Una sola prenotazione alla soglia. La preparazione
                // avviene fuori dal lock per non fermare gli altri worker.
                entry = &*entries.try_emplace(face.index).first;
            } catch (const std::bad_alloc &) {
                full = true;
                return nullptr;
            }
        }
        try {
            cancellationPoint();
            FaceClassifier prepared(body, face, tolerance, *this);
            std::lock_guard<std::mutex> lock(mutex);
            entry->second.ready.emplace(std::move(prepared));
            built.fetch_add(1, std::memory_order_relaxed);
            slot.store(entry, std::memory_order_release);
            return &*entry->second.ready;
        } catch (const std::exception &) {
            // Le ottimizzazioni facoltative non devono impedire il percorso
            // diretto, anche se la preparazione incontra geometria non valida.
            // OperationCancelled non deriva da std::exception e si propaga.
            return nullptr;
        }
    }

private:
    static bool claim(std::atomic<std::size_t> &used, std::size_t cap, std::size_t n) {
        auto value = used.load(std::memory_order_relaxed);
        while (value <= cap && n <= cap - value) {
            if (used.compare_exchange_weak(value, value + n, std::memory_order_relaxed)) return true;
        }
        return false;
    }
    void *do_allocate(std::size_t n, std::size_t alignment) override {
        if (!claim(bytes, limit, n)) throw std::bad_alloc{};
        if (!detail::reserveCache(CacheKind::Classifier, n, sharedLimit)) {
            bytes.fetch_sub(n, std::memory_order_relaxed);
            throw std::bad_alloc{};
        }
        try {
            return std::pmr::new_delete_resource()->allocate(n, alignment);
        } catch (...) {
            detail::releaseCache(CacheKind::Classifier, n);
            bytes.fetch_sub(n, std::memory_order_relaxed);
            throw;
        }
    }
    void do_deallocate(void *ptr, std::size_t n, std::size_t alignment) override {
        std::pmr::new_delete_resource()->deallocate(ptr, n, alignment);
        detail::releaseCache(CacheKind::Classifier, n);
        bytes.fetch_sub(n, std::memory_order_relaxed);
    }
    bool do_is_equal(const std::pmr::memory_resource &other) const noexcept override { return this == &other; }
};

std::size_t RayBatch::reservedClassifierBytes() { return cacheUsage().forKind(CacheKind::Classifier); }

std::size_t RayBatch::memoryLimit(std::size_t maximum, std::size_t divisor) {
    if (!options_.availableMemory) return maximum;
    std::call_once(memoryProbe_, [&] {
        try {
            available_ = options_.availableMemory();
        } catch (const std::bad_alloc &) {
            available_ = 1; // nessun margine per acceleratori facoltativi
        }
    });
    return available_ ? std::min<std::uint64_t>(maximum, available_ / divisor) : maximum;
}

PointLocation RayBatch::classify(FaceId face, const Vec3 &point, double tolerance) {
    cancellationPoint();
    if (options_.maxClassifierBytes && expected_ >= 3 && tolerance >= 0. && std::isfinite(tolerance)) {
        std::call_once(startCache_, [&] {
            const auto limit = memoryLimit(globalClassifierLimit, 128);
            if (!limit) return;
            try {
                cache_ = std::make_unique<ClassifierCache>(options_.maxClassifierBytes, limit, tolerance);
                cacheReady_.store(true, std::memory_order_release);
            } catch (const std::bad_alloc &) {
            }
        });
        // Un lotto e' ottimizzato per un solo profilo. Le interrogazioni
        // con parametri diversi non usano ne' alimentano la preparazione.
        if (cache_ && cache_->tolerance == tolerance && cache_->precision == linearResolution()) {
            if (const auto *prepared = cache_->lookup(body_, face, options_.collectStatistics,
                                                      expected_ / 2 < index_.faces.size())) {
                try {
                    return prepared->classify(point);
                } catch (const std::exception &) {
                    // Ripeti con il percorso di riferimento anche in caso di errore.
                }
            }
        }
    }
    return classifyPointOnFace(body_, face, point, tolerance);
}

RayBatch::RayBatch(const Body &body, const RayFaceIndex &index, std::size_t expectedRays, RayBatchOptions options)
    : body_(body), index_(index), options_(options), expected_(expectedRays) {
    for (auto &score : scores_) score.store(0, std::memory_order_relaxed);
    if (options_.filter == RayFilter::Linear || !options_.maxTreeBytes || index.faces.empty()) return;
    if (options_.filter == RayFilter::Bvh) {
        if (build()) state_.store(State::Ready, std::memory_order_release);
    } else if (index.faces.size() >= 64 && expectedRays >= minimumRemaining(index.faces.size(), 0) + sparseThreshold) {
        state_.store(State::Sampling, std::memory_order_relaxed);
    }
}

RayBatch::~RayBatch() {
    if (bytes_) {
        order_.reset();
        boxes_.reset();
        detail::releaseCache(CacheKind::Tree, bytes_);
    }
}

std::size_t RayBatch::reservedTreeBytes() { return cacheUsage().forKind(CacheKind::Tree); }

bool RayBatch::build() {
    const std::size_t n = index_.faces.size();
    if (n > globalLimit / sizeof(std::uint32_t)) return false;
    const auto limit = memoryLimit(globalLimit, 64);
    // A parita' di corpo, con meno RAM si allargano le foglie prima
    // di rinunciare al BVH. Nessun vettore di posizioni per worker.
    std::size_t leaves = 1;
    while (leaves * 8 < n) leaves *= 2;
    std::size_t bytes;
    for (;;) {
        bytes = n * sizeof(std::uint32_t) + (2 * leaves - 1) * sizeof(Box);
        if (bytes <= options_.maxTreeBytes && detail::reserveCache(CacheKind::Tree, bytes, limit)) break;
        if (leaves == 1 || (leaves / 2) * 64 < n) return false;
        leaves /= 2;
    }
    const auto release = [&] {
        order_.reset();
        boxes_.reset();
        detail::releaseCache(CacheKind::Tree, bytes);
    };
    try {
        cancellationPoint();
        for (const auto &entry : index_.faces) {
            const Box &box = entry.second;
            if (box.isEmpty() || !isFinite(box.lo) || !isFinite(box.hi)) {
                release();
                return false;
            }
        }
        leaves_ = leaves;
        boxes_ = std::make_unique<Box[]>(2 * leaves - 1);
        order_ = std::make_unique<std::uint32_t[]>(n);
        std::iota(order_.get(), order_.get() + n, 0u);
        partition(0, 0, n);
        bytes_ = bytes;
        return true;
    } catch (const std::bad_alloc &) {
        release();
        return false;
    } catch (...) {
        release();
        throw;
    }
}

void RayBatch::partition(std::size_t node, std::size_t begin, std::size_t end) {
    cancellationPoint();
    Box &box = boxes_[node];
    for (auto i = begin; i < end; ++i) box.add(index_.faces[order_[i]].second);
    if (node >= leaves_ - 1) return;
    const Vec3 extent = box.hi - box.lo;
    int axis = 0;
    for (int d = 1; d < 3; ++d) if (extent[d] > extent[axis]) axis = d;
    const auto center = [&](std::uint32_t i) {
        const Box &b = index_.faces[i].second;
        return 0.5 * b.lo[axis] + 0.5 * b.hi[axis];
    };
    const auto mid = (begin + end) / 2;
    std::nth_element(order_.get() + begin, order_.get() + mid, order_.get() + end,
                     [&](std::uint32_t a, std::uint32_t b) {
                         const double x = center(a), y = center(b);
                         return x == y ? a < b : x < y;
                     });
    partition(2 * node + 1, begin, mid);
    partition(2 * node + 2, mid, end);
}

bool RayBatch::firstHit(const Vec3 &origin, const Vec3 &direction, double tolerance, double &t,
                        FaceId *face, const Interval *window) {
    cancellationPoint();
    RayQuery query(origin, direction, tolerance, window);
    State state = state_.load(std::memory_order_acquire);
    if (state == State::Sampling) {
        const auto ordinal = sampled_.fetch_add(1, std::memory_order_relaxed);
        const auto remaining = ordinal < expected_ ? expected_ - ordinal : 0;
        // In parallelFor gli altri worker consumano il lotto mentre uno
        // costruisce. Per i lotti brevi rimane la scansione condivisa.
        const auto required = parallelDepth ? conservativeRemaining : minimumRemaining(index_.faces.size(), ordinal);
        if (remaining < required && state_.compare_exchange_strong(state, State::Linear))
            state = State::Linear;
    }
    Interval range;
    if (!query.overlaps(index_.bounds, range)) {
        if (options_.collectStatistics) rejected_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }

    // Un solo costruttore. Nel frattempo gli altri worker continuano a
    // scandire l'indice piatto. Ready pubblica entrambi gli array immutabili.
    if (state == State::Sampling &&
        sparse_.load(std::memory_order_relaxed) >= sparseThreshold &&
        state_.compare_exchange_strong(state, State::Building, std::memory_order_acq_rel)) {
        try {
            state = build() ? State::Ready : State::Linear;
        } catch (...) {
            state_.store(State::Linear, std::memory_order_release);
            throw;
        }
        state_.store(state, std::memory_order_release);
    }
    const bool learn = options_.filter == RayFilter::Automatic && state != State::Linear;
    auto &score = scores_[learn ? directionGroup(query.unit, window != nullptr) : 0];
    const bool useTree = state == State::Ready && (!learn || score.load(std::memory_order_relaxed) >= 0);
    if (useTree) {
        const auto visit = [&](const auto &self, std::size_t node, std::size_t begin, std::size_t end) -> void {
            Interval clipped;
            if (node && !query.overlaps(boxes_[node], clipped)) return;
            if (node < leaves_ - 1) {
                const auto mid = (begin + end) / 2;
                self(self, 2 * node + 1, begin, mid);
                self(self, 2 * node + 2, mid, end);
            } else {
                for (auto k = begin; k < end; ++k) {
                    const auto position = order_[k];
                    const auto &entry = index_.faces[position];
                    query.consider(entry.first, entry.second, position);
                }
            }
        };
        visit(visit, 0, 0, index_.faces.size());
    } else {
        query.scan(index_);
    }
    if (learn) {
        observe(score, query.count, index_.faces.size());
        if (state == State::Sampling && query.count * 5ull < index_.faces.size() &&
            sparse_.load(std::memory_order_relaxed) < sparseThreshold)
            sparse_.fetch_add(1, std::memory_order_relaxed);
    }
    if (options_.collectStatistics) (useTree ? bvh_ : linear_).fetch_add(1, std::memory_order_relaxed);
    return query.resolve(body_, t, face, this);
}

RayBatchStatistics RayBatch::statistics() const {
    const bool ready = state_.load(std::memory_order_acquire) == State::Ready;
    RayBatchStatistics result{linear_.load(), bvh_.load(), rejected_.load(), ready ? bytes_ : 0, ready ? leaves_ : 0};
    if (cacheReady_.load(std::memory_order_acquire)) {
        result.classifiers = cache_->built.load();
        result.classifierHits = cache_->hits.load();
        result.classifierBytes = cache_->bytes.load();
    }
    return result;
}

} // namespace ForgeCad::Kernel

#include "fk_vertex_edges.h"

#include <algorithm>
#include <limits>
#include <new>
#include "fk_cancel.h"

namespace ForgeCad::Kernel::detail {

void IncidentEdges::append(EdgeId e) {
    if (count_ < local_.size()) local_[count_] = e;
    else {
        if (extra_.empty()) extra_.assign(local_.begin(), local_.end());
        extra_.push_back(e);
    }
    ++count_;
}

void VertexEdges::prepare(std::size_t vertices, std::size_t incidences) {
    // ID cancellati: gli intervalli vuoti preservano gli indici originali.
    // Evita anche una tabella entro budget ma quasi interamente vuota.
    if (!incidences || vertices > 2 * incidences ||
        incidences > std::numeric_limits<std::uint32_t>::max() ||
        incidences > limit_ / sizeof(EdgeId) ||
        vertices + 1 > (limit_ - incidences * sizeof(EdgeId)) / sizeof(std::uint32_t)) return;
    CacheLease pending;
    const auto bytes = (vertices + 1) * sizeof(std::uint32_t) + incidences * sizeof(EdgeId);
    if (!pending.acquire(CacheKind::Adjacency, bytes)) return;
    try {
        std::vector<std::uint32_t> offsets(vertices + 1);
        std::vector<EdgeId> ids(incidences);
        const auto visit = [&](auto add) {
            for (EdgeId e : body_.edgeIds()) {
                if ((e.index & 255) == 0) cancellationPoint();
                const VertexId a = body_.edgeStart(e), b = body_.edgeEnd(e);
                add(std::size_t(a.index) + 1, e);
                if (b != a) add(std::size_t(b.index) + 1, e);
            }
        };
        visit([&](std::size_t i, EdgeId) { ++offsets[i]; });
        // Prefissi esclusivi traslati di una posizione: dopo il riempimento
        // i cursori sono gia' i limiti finali, senza un terzo vettore.
        std::uint32_t sum = 0;
        for (auto &value : offsets) {
            const auto degree = value;
            value = sum;
            sum += degree;
        }
        visit([&](std::size_t i, EdgeId e) { ids[offsets[i]++] = e; });
        offsets_.swap(offsets);
        ids_.swap(ids);
        lease_ = std::move(pending);
    } catch (const std::bad_alloc &) {
        // Indice facoltativo. La scansione resta disponibile.
    }
}

IncidentEdges VertexEdges::at(VertexId v) & {
    cancellationPoint();
    IncidentEdges result;
    if (!v.valid()) return result;
    if (v == last_) return recent_;
    if (incidences_) {
        prepare(vertices_, incidences_);
        incidences_ = 0;
    }
    if (!offsets_.empty()) {
        const auto i = std::size_t(v.index);
        if (i + 1 < offsets_.size()) {
            result.view_ = ids_.data() + offsets_[i];
            result.count_ = offsets_[i + 1] - offsets_[i];
        }
        return result;
    }
    constexpr unsigned threshold = 4;
    const bool measure = scans_ < threshold && ++scans_ == threshold && limit_;
    std::size_t incidences = 0;
    bool valid = true;
    int highest = -1;
    for (EdgeId e : body_.edgeIds()) {
        if ((e.index & 255) == 0) cancellationPoint();
        const VertexId a = body_.edgeStart(e), b = body_.edgeEnd(e);
        if (a == v || b == v) result.append(e);
        if (measure) {
            valid = valid && a.valid() && b.valid();
            highest = std::max({highest, a.index, b.index});
            incidences += a == b ? 1 : 2;
        }
    }
    // Si costruisce solo se arriva una quinta richiesta senza riuso.
    if (valid && incidences >= 64) {
        vertices_ = std::size_t(highest) + 1;
        incidences_ = incidences;
    }
    if (result.size() <= result.local_.size()) {
        recent_ = result;
        last_ = v;
    }
    return result;
}

} // namespace ForgeCad::Kernel::detail

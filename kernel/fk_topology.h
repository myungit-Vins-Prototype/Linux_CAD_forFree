#ifndef FORGECAD_FK_TOPOLOGY_H
#define FORGECAD_FK_TOPOLOGY_H

#include <atomic>
#include <memory>
#include <mutex>
#include <tuple>
#include <type_traits>
#include <utility>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <string>
#include <vector>

#include "fk_curve.h"
#include "fk_surface.h"

// Topologia B-rep sul modello di Parasolid:
//
//   Body -> Region -> Shell -> Face -> Loop -> Fin -> Edge -> Vertex
//
// - La region 0 e' sempre l'esterno (vuoto infinito); i solidi sono region
//   "solid" delimitate da shell.
// - Una fin e' l'uso di un edge da parte di un loop (il "half-edge" di
//   Mantyla, il "coedge" di ACIS): ogni edge di un solido chiuso ha due fin,
//   una per ciascuna faccia adiacente, percorse in versi opposti.
// - Le facce periodiche non hanno spigolo di cucitura: il fianco di un
//   cilindro ha due loop (i due cerchi), non un loop con seam come in OCCT.
// - Un loop puo' essere un vertice isolato (senza fin): serve agli operatori
//   di Eulero e ai corpi degeneri.
// - Convenzione di orientamento: camminando lungo una fin con la normale
//   della faccia verso l'alto, la faccia e' a sinistra. Quindi il loop esterno
//   gira in senso antiorario attorno alla normale e i fori in senso orario.
//
// Le entita' stanno in vettori e si riferiscono tra loro con indici
// tipizzati: il body si copia con un assegnamento (utile per l'Undo) e non ci
// sono cicli di puntatori. Le entita' cancellate restano come "morte"
// (alive = false) finche' il body esiste.
namespace ForgeCad::Kernel {

template <class Tag>
struct Id {
    int index = -1;
    constexpr Id() = default;
    constexpr explicit Id(int value) : index(value) {}
    constexpr bool valid() const { return index >= 0; }
    friend constexpr bool operator==(Id a, Id b) { return a.index == b.index; }
    friend constexpr bool operator!=(Id a, Id b) { return a.index != b.index; }
};

using VertexId = Id<struct VertexTag>;
using EdgeId = Id<struct EdgeTag>;
using FinId = Id<struct FinTag>;
using LoopId = Id<struct LoopTag>;
using FaceId = Id<struct FaceTag>;
using ShellId = Id<struct ShellTag>;
using RegionId = Id<struct RegionTag>;

// tolerance == 0: tolleranza di default (linearResolution()). Una tolleranza
// locale maggiore (vertici ed edge "tolleranti" di Parasolid, TVERTEX/TEDGE
// di ACIS) si usa quando la geometria non si chiude entro quella di default,
// per esempio sui risultati delle intersezioni o sui dati importati.
struct Vertex {
    Vec3 point;
    double tolerance = 0.0;
    bool alive = true;
};

struct Edge {
    FinId forward;   // fin che percorre l'edge nel verso della curva
    FinId backward;  // fin opposta
    CurvePtr<3> curve;
    Interval range;  // tratto di curva: range.lo nel vertice iniziale
    double tolerance = 0.0;
    bool alive = true;
};

struct Fin {
    LoopId loop;
    EdgeId edge;
    FinId next, previous;  // nel loop
    VertexId vertex;       // vertice di partenza (nel verso del loop)
    bool sense = true;     // true: percorre l'edge nel suo verso
    // SP-curve: la curva dell'edge nello spazio (u, v) della faccia, con lo
    // stesso parametro dell'edge (S(pcurve(t)) = curve(t), qualunque sia
    // `sense`). Facoltativa; vedi fk_pcurve.h.
    CurvePtr<2> pcurve;
    double pcurveTolerance = 0.0;  // 0: SP-curve esatta; altrimenti scarto massimo in 3D dell'approssimazione
    bool alive = true;
};

struct Loop {
    FaceId face;
    FinId first;            // una fin qualsiasi del ciclo
    VertexId isolatedVertex;  // valido solo per i loop senza fin
    bool alive = true;
};

// I contorni di una faccia sono ordinati. Il primo ID resta nel record
// fino al secondo inserimento. Nessun valore di LoopId funge da sentinella.
// Gli iteratori sono invalidati da riallocazione o ritorno al formato locale.
class FaceLoops {
public:
    FaceLoops() = default;
    friend bool operator==(const FaceLoops &a, const FaceLoops &b) noexcept;
    friend bool operator!=(const FaceLoops &a, const FaceLoops &b) noexcept { return !(a == b); }
    FaceLoops(std::initializer_list<LoopId> ids);
    FaceLoops(const FaceLoops &other);
    FaceLoops(FaceLoops &&other) noexcept { swap(other); }
    FaceLoops &operator=(FaceLoops other) noexcept { swap(other); return *this; }
    ~FaceLoops() { if (capacity_ > 1) delete[] storage_.heap; }

    bool empty() const noexcept { return size_ == 0; }
    std::size_t size() const noexcept { return size_; }
    std::size_t capacity() const noexcept { return capacity_; }
    LoopId *begin() noexcept { return capacity_ == 1 ? &storage_.local : storage_.heap; }
    const LoopId *begin() const noexcept { return capacity_ == 1 ? &storage_.local : storage_.heap; }
    LoopId *end() noexcept { return begin() + size_; }
    const LoopId *end() const noexcept { return begin() + size_; }
    LoopId &operator[](std::size_t i) noexcept { return begin()[i]; }
    const LoopId &operator[](std::size_t i) const noexcept { return begin()[i]; }
    LoopId &at(std::size_t i);
    const LoopId &at(std::size_t i) const;
    LoopId &front() noexcept { return *begin(); }
    const LoopId &front() const noexcept { return *begin(); }
    LoopId &back() noexcept { return end()[-1]; }
    const LoopId &back() const noexcept { return end()[-1]; }

    void push_back(LoopId id);
    void resize(std::size_t count);
    void clear() noexcept { *this = FaceLoops{}; }
    LoopId *erase(const LoopId *first, const LoopId *last);
    LoopId *erase(const LoopId *pos) { return erase(pos, pos + 1); }

private:
    // Unione di due tipi banalmente copiabili. La capacita' identifica il
    // membro attivo anche nel breve intervallo fra riserva e inserimento.
    union Storage {
        LoopId local;
        LoopId *heap;
        constexpr Storage() : local{} {}
    } storage_;
    std::uint32_t size_ = 0, capacity_ = 1;
    void reserve(std::size_t count);
    void swap(FaceLoops &other) noexcept;
};

struct Face {
    ShellId shell;
    FaceLoops loops;
    SurfacePtr surface;
    bool sense = true;  // true: la normale della faccia e' quella della superficie
    bool alive = true;
};

struct Shell {
    RegionId region;
    std::vector<FaceId> faces;
    bool alive = true;
};

struct Region {
    bool solid = false;
    std::vector<ShellId> shells;
    bool alive = true;
};

struct TopologyCounts {
    int vertices = 0, edges = 0, fins = 0, loops = 0, faces = 0, shells = 0, regions = 0;
    int rings() const { return loops - faces; }  // loop oltre al primo di ogni faccia
};

class Body;

// Viste in sola lettura. Gli ID sono restituiti per valore, come nella
// visita dei vettori di snapshot. Saltano gli slot cancellati senza rinumerarli.
template <class Entity, class IdT>
class LiveIds {
    friend class Body;
    const std::vector<Entity> &store_;
    explicit LiveIds(const std::vector<Entity> &store) : store_(store) {}
public:
    class iterator {
        const std::vector<Entity> *store_ = nullptr;
        std::size_t pos_ = 0;
        void skip() {
            while (pos_ < store_->size() && !(*store_)[pos_].alive) ++pos_;
        }
    public:
        using iterator_category = std::input_iterator_tag;
        using value_type = IdT;
        using difference_type = std::ptrdiff_t;
        using pointer = void;
        using reference = IdT;

        iterator() = default;
        iterator(const std::vector<Entity> &store, std::size_t pos) : store_(&store), pos_(pos) { skip(); }
        IdT operator*() const { return IdT(static_cast<int>(pos_)); }
        iterator &operator++() { ++pos_; skip(); return *this; }
        iterator operator++(int) { auto old = *this; ++*this; return old; }
        friend bool operator==(iterator a, iterator b) { return a.store_ == b.store_ && a.pos_ == b.pos_; }
        friend bool operator!=(iterator a, iterator b) { return !(a == b); }
    };

    iterator begin() const { return {store_, 0}; }
    iterator end() const { return {store_, store_.size()}; }
    // Costo lineare, anche se ci sono slot cancellati.
    std::size_t size() const { return static_cast<std::size_t>(std::distance(begin(), end())); }
};

// Visita il ciclo collegato senza materializzarlo. Il limite di passi
// rileva anche i cicli corrotti che non tornano alla fin iniziale.
class FinCycle {
    friend class Body;
    const std::vector<Fin> &store_;
    FinId first_;
    FinCycle(const std::vector<Fin> &store, FinId first) : store_(store), first_(first) {}
public:
    class iterator {
        const std::vector<Fin> *store_ = nullptr;
        FinId first_, current_;
        std::size_t remaining_ = 0;
        void validate() const;
    public:
        using iterator_category = std::input_iterator_tag;
        using value_type = FinId;
        using difference_type = std::ptrdiff_t;
        using pointer = void;
        using reference = FinId;

        iterator() = default;
        iterator(const std::vector<Fin> &store, FinId first);
        FinId operator*() const { return current_; }
        iterator &operator++();
        iterator operator++(int) { auto old = *this; ++*this; return old; }
        friend bool operator==(const iterator &a, const iterator &b) {
            return a.store_ == b.store_ && a.current_ == b.current_;
        }
        friend bool operator!=(const iterator &a, const iterator &b) { return !(a == b); }
    };

    iterator begin() const { return {store_, first_}; }
    iterator end() const { return {}; }
};

namespace detail {
struct RigidModel;


// I vettori locali possono avere riferimenti scrivibili ancora in uso: si
// copiano sempre per valore. Solo publishBody trasferisce le righe in blocchi
// immutabili. Un puntatore e una maschera per corpo, anche per i piccoli.
template<class... Types>
class RevisionTables {
    template<class T> using Rows = std::vector<T>;
    template<class T> using Block = std::shared_ptr<const Rows<T>>;
    struct Snapshot {
        std::tuple<Block<Types>...> blocks;
        std::shared_ptr<const RigidModel> model;
    };
    // Sincronizzare il corpo che riceve la copia, non la sorgente condivisa
    // da tutte le istanze. Un numero primo evita alias regolari fra indirizzi
    // a distanza multipla di una pagina. Le collisioni causano solo attesa.
    std::mutex &firstWrite() {
        static std::mutex locks[127];
        const auto key = reinterpret_cast<std::uintptr_t>(this) / alignof(RevisionTables);
        return locks[key % 127];
    }
    static_assert(sizeof...(Types) < 32);
    static constexpr unsigned all = (1u << sizeof...(Types)) - 1;
    template<class T> static constexpr unsigned bit() {
        constexpr bool matches[] = {std::is_same_v<T, Types>...};
        for (unsigned i = 0; i < sizeof...(Types); ++i)
            if (matches[i]) return 1u << i;
        return 0;
    }

    std::tuple<Rows<Types>...> local_;
    std::shared_ptr<const Snapshot> source_;
    std::atomic<unsigned> shared_{0};

    template<class T> Block<T> freezeTable(unsigned mask) {
        if (mask & bit<T>()) return std::get<Block<T>>(source_->blocks);
        return std::make_shared<const Rows<T>>(std::move(std::get<Rows<T>>(local_)));
    }

public:
    RevisionTables() = default;
    RevisionTables(const RevisionTables &other)
        : local_(other.local_), source_(other.source_),
          shared_(other.shared_.load(std::memory_order_relaxed)) {
        if (!shared_.load(std::memory_order_relaxed)) source_.reset();
    }
    RevisionTables(RevisionTables &&other) noexcept
        : local_(std::move(other.local_)), source_(std::move(other.source_)),
          shared_(other.shared_.load(std::memory_order_relaxed)) {
        other.shared_.store(0, std::memory_order_relaxed);
    }
    RevisionTables &operator=(const RevisionTables &other) {
        if (this != &other) *this = RevisionTables(other);
        return *this;
    }
    RevisionTables &operator=(RevisionTables &&other) noexcept {
        if (this != &other) {
            local_ = std::move(other.local_);
            source_ = std::move(other.source_);
            shared_.store(other.shared_.load(std::memory_order_relaxed), std::memory_order_relaxed);
            other.shared_.store(0, std::memory_order_relaxed);
        }
        return *this;
    }

    template<class T> const Rows<T> &read() const {
        if (shared_.load(std::memory_order_acquire) & bit<T>())
            return *std::get<Block<T>>(source_->blocks);
        return std::get<Rows<T>>(local_);
    }

    template<class T> Rows<T> &edit() {
        auto &rows = std::get<Rows<T>>(local_);
        if (shared_.load(std::memory_order_acquire) & bit<T>()) {
            // Uno stesso corpo puo' essere aperto da worker su ID distinti.
            // Tutti i distacchi di questa revisione usano lo stesso mutex.
            std::lock_guard<std::mutex> guard(firstWrite());
            const unsigned mask = shared_.load(std::memory_order_relaxed);
            if (mask & bit<T>()) {
                rows = Rows<T>(*std::get<Block<T>>(source_->blocks));
                shared_.store(mask & ~bit<T>(), std::memory_order_release);
            }
        }
        return rows;
    }

    // Solo a costruzione terminata. Non creare catene di istantanee: il
    // nuovo registro eredita i singoli blocchi rimasti invariati.
    // Un accesso mutabile può anche essere una lettura. Verificare le sole
    // tabelle staccate prima di riutilizzare il riferimento della posa.
    template<class Equal>
    const RigidModel *rigidModel(Equal equal) const {
        if (!source_ || !source_->model) return nullptr;
        const auto mask = shared_.load(std::memory_order_acquire);
        return ((bool(mask & bit<Types>()) ||
                 equal(std::get<Rows<Types>>(local_), *std::get<Block<Types>>(source_->blocks))) && ...)
               ? source_->model.get() : nullptr;
    }

    void freeze(std::shared_ptr<const RigidModel> model = {}) {
        const unsigned mask = shared_.load(std::memory_order_relaxed);
        if (mask == all && !model) return;
        auto next = std::make_shared<Snapshot>();
        next->model = std::move(model);
        ((std::get<Block<Types>>(next->blocks) = freezeTable<Types>(mask)), ...);
        source_ = std::move(next);
        shared_.store(all, std::memory_order_relaxed);
    }
};

struct BodyIO;  // fk_body_io.cpp: scrittura e lettura delle entita' cosi' come sono
}

class BodyHistory;

class Body {
public:
    // Pubblicazione esclusiva a costruzione terminata. Come per il passaggio
    // a shared_ptr<const Body>, non conservare riferimenti mutabili ai dati
    // trasferiti. Per ogni modifica successiva fare una copia del Body.
    friend std::shared_ptr<const Body> publishBody(Body body);

    Body();  // solo la region esterna

    // L'accesso non const rende privata la tabella e puo' allocare.
    // Riacquisire i riferimenti const dopo una modifica tramite l'ID.
    // Accesso (std::out_of_range per id non validi o entita' cancellate).
    const Vertex &vertex(VertexId id) const;
    Vertex &vertex(VertexId id);
    const Edge &edge(EdgeId id) const;
    Edge &edge(EdgeId id);
    const Fin &fin(FinId id) const;
    Fin &fin(FinId id);
    const Loop &loop(LoopId id) const;
    Loop &loop(LoopId id);
    const Face &face(FaceId id) const;
    Face &face(FaceId id);
    const Shell &shell(ShellId id) const;
    Shell &shell(ShellId id);
    const Region &region(RegionId id) const;
    Region &region(RegionId id);

    bool contains(VertexId id) const;
    bool contains(EdgeId id) const;
    bool contains(FinId id) const;
    bool contains(LoopId id) const;
    bool contains(FaceId id) const;
    bool contains(ShellId id) const;
    bool contains(RegionId id) const;

    RegionId exteriorRegion() const { return RegionId(0); }

    // Viste senza allocazioni. Il corpo deve rimanere vivo e la topologia
    // invariata durante la visita. Per modifiche usare gli snapshot sotto.
    LiveIds<Face, FaceId> faceIds() const & { return LiveIds<Face, FaceId>(tables_.read<Face>()); }
    LiveIds<Edge, EdgeId> edgeIds() const & { return LiveIds<Edge, EdgeId>(tables_.read<Edge>()); }
    FinCycle finCycle(LoopId l) const & { return FinCycle(tables_.read<Fin>(), loop(l).first); }
    LiveIds<Face, FaceId> faceIds() const && = delete;
    LiveIds<Edge, EdgeId> edgeIds() const && = delete;
    FinCycle finCycle(LoopId) const && = delete;

    // Entita' vive.
    std::vector<VertexId> vertices() const;
    std::vector<EdgeId> edges() const;
    std::vector<FinId> fins() const;
    std::vector<LoopId> loops() const;
    std::vector<FaceId> faces() const;
    std::vector<ShellId> shells() const;
    std::vector<RegionId> regions() const;
    TopologyCounts counts() const;

    // Navigazione.
    VertexId finStart(FinId f) const { return fin(f).vertex; }
    VertexId finEnd(FinId f) const { return fin(fin(f).next).vertex; }
    FinId otherFin(FinId f) const;
    FaceId finFace(FinId f) const { return loop(fin(f).loop).face; }
    // Estremi dell'edge (anche per gli edge di bordo delle lamine, con una fin sola).
    VertexId edgeStart(EdgeId e) const {
        const Edge &ed = edge(e);
        return ed.forward.valid() ? fin(ed.forward).vertex : finEnd(ed.backward);
    }
    VertexId edgeEnd(EdgeId e) const {
        const Edge &ed = edge(e);
        return ed.backward.valid() ? fin(ed.backward).vertex : finEnd(ed.forward);
    }
    // Edge di bordo di una lamina: una sola fin.
    bool isLaminar(EdgeId e) const { return !edge(e).forward.valid() || !edge(e).backward.valid(); }
    // Fin del loop nell'ordine del ciclo, a partire da loop.first.
    std::vector<FinId> loopFins(LoopId l) const;
    // Prima fin del loop che parte da v (non valida se non c'e').
    FinId findFin(LoopId l, VertexId v) const;
    // Punto della fin al parametro normalizzato s in [0, 1] (nel verso della fin).
    Vec3 finPoint(FinId f, double s) const;

    // Inverte il verso dell'edge: scambia le fin forward/backward e, se c'e',
    // sostituisce la curva (e le SP-curve delle fin) con quella percorsa al contrario. La topologia non
    // cambia: il verso di un edge e' solo un'etichetta.
    void reverseEdge(EdgeId edge);

    // --- Costruzione diretta (risultati delle booleane, import) ---
    struct BuildEdge {
        int start = -1, end = -1;  // indici nei vertici; start nel punto curve(range.lo)
        CurvePtr<3> curve;
        Interval range;
        double tolerance = 0.0;
    };
    struct BuildFin {
        int edge = -1;
        bool sense = true;  // true: percorre l'edge nel suo verso
        CurvePtr<2> pcurve;  // facoltativa (vedi Fin::pcurve)
        double pcurveTolerance = 0.0;
    };
    struct BuildFace {
        SurfacePtr surface;
        bool sense = true;
        std::vector<std::vector<BuildFin>> loops;  // ogni loop: fin nell'ordine del ciclo; nessuno: faccia senza bordo
    };
    // Body con una region solida; le shell sono le componenti connesse delle
    // facce (attraverso gli edge). Ogni edge deve essere usato da esattamente
    // due fin di verso opposto (altrimenti std::invalid_argument). Le SP-curve
    // sono quelle date nelle BuildFin (le mancanti: vedi computePCurves).
    static Body build(const std::vector<Vec3> &vertices, const std::vector<BuildEdge> &edges,
                      const std::vector<BuildFace> &faces);
    // Lamina (sheet body di Parasolid): superfici aperte senza volume, in una
    // region non solida. Gli edge interni hanno due fin di verso opposto,
    // quelli di bordo ("laminari") una sola.
    static Body buildSheet(const std::vector<Vec3> &vertices, const std::vector<BuildEdge> &edges,
                           const std::vector<BuildFace> &faces);
    // Collezione disgiunta senza fusione geometrica: mantiene regioni solide,
    // lamine, geometria condivisa e tolleranze. Storia Same verso ogni input.
    static Body collect(const std::vector<const Body *> &bodies, BodyHistory *history = nullptr);
    // Il body e' fatto di lamine (nessuna region solida).
    bool isSheet() const;

    // --- Operatori di Eulero (Mantyla, "An Introduction to Solid Modeling") ---
    // Ognuno lascia il body topologicamente valido e ha la sua inversa.
    // Non assegnano geometria, tranne i punti dei vertici nuovi e, in semv,
    // la divisione della curva dell'edge.

    struct MvfsResult {
        VertexId vertex;
        FaceId face;
        LoopId loop;
        ShellId shell;
        RegionId region;
    };
    // Make Vertex Face Shell: nuovo solido minimo (un vertice, una faccia il
    // cui unico loop e' il vertice isolato, una shell, una region solida).
    MvfsResult mvfs(const Vec3 &point);
    // Inversa: la shell deve essere minima.
    void kvfs(ShellId shell);

    struct MevResult {
        EdgeId edge;
        VertexId vertex;
    };
    // Make Edge Vertex: nuovo edge "sperone" dal vertice isolato del loop...
    MevResult mev(LoopId isolatedLoop, const Vec3 &point);
    // ...oppure dal vertice iniziale di `before`, inserito nel loop subito prima
    // di `before`. L'edge va dal vecchio vertice al nuovo.
    MevResult mev(FinId before, const Vec3 &point);
    // Inversa: uno dei due vertici dell'edge deve avere solo questo edge.
    void kev(EdgeId edge);

    struct MefResult {
        EdgeId edge;
        FaceId face;
        LoopId loop;
    };
    // Make Edge Face: edge dal vertice di `first` a quello di `second` (stesso
    // loop). Le fin da `first` a quella prima di `second` passano al loop
    // della nuova faccia (fin backward); il vecchio loop tiene la fin forward.
    // first == second: edge chiuso (un cerchio) su quel vertice.
    MefResult mef(FinId first, FinId second);
    // Edge chiuso sul vertice isolato del loop.
    MefResult mef(LoopId isolatedLoop);
    // Inversa: elimina l'edge e la faccia della sua fin backward, fondendola
    // in quella della fin forward (che eredita anche gli altri loop).
    void kef(EdgeId edge);

    // Kill Edge Make Ring: le due fin dell'edge sono nello stesso loop;
    // togliendo l'edge il loop si divide in due. Il tratto tra la fin forward
    // e la backward diventa un nuovo loop (anello) della stessa faccia, che
    // viene restituito.
    LoopId kemr(EdgeId edge);
    // Inversa: unisce due loop della stessa faccia con un nuovo edge dal
    // vertice di `first` (in firstLoop) a quello di `second` (in secondLoop).
    // Una fin non valida indica un loop fatto di un vertice isolato.
    EdgeId mekr(LoopId firstLoop, FinId first, LoopId secondLoop, FinId second);

    // Kill Face Make Ring Hole: una faccia con un solo loop diventa un anello
    // di un'altra faccia della stessa shell (aumenta il genere, per esempio un
    // foro passante).
    void kfmrh(FaceId kill, FaceId keep);
    // Inversa: l'anello diventa l'unico loop di una nuova faccia.
    FaceId mfkrh(LoopId ring);

    struct SemvResult {
        VertexId vertex;
        EdgeId edge;  // seconda meta', dal nuovo vertice alla vecchia fine
    };
    // Split Edge Make Vertex: divide l'edge in un punto. Se l'edge ha una
    // curva, le due meta' la condividono con il range diviso in `parameter`.
    SemvResult semv(EdgeId edge, const Vec3 &point, double parameter = 0.0);
    // Inversa: riunisce l'edge creato da semv con quello che lo precede.
    void jekv(EdgeId secondHalf);

private:
    friend struct detail::BodyIO;
    friend struct detail::RigidModel;
    static Body buildShells(const std::vector<Vec3> &vertices, const std::vector<BuildEdge> &edges,
                            const std::vector<BuildFace> &faces, bool sheet);
    VertexId newVertex(const Vec3 &point);
    EdgeId newEdge();
    FinId newFin(LoopId loop, EdgeId edge, VertexId vertex, bool sense);
    LoopId newLoop(FaceId face);
    FaceId newFace(ShellId shell);
    ShellId newShell(RegionId region);
    RegionId newRegion(bool solid);
    void link(FinId from, FinId to);
    int finsAt(VertexId v) const;

    detail::RevisionTables<Vertex, Edge, Fin, Loop, Face, Shell, Region> tables_;
};

// I corpi pubblicati hanno identita' distinte anche a topologia condivisa.
std::shared_ptr<const Body> publishBody(Body body);

}

#endif

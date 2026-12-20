#include "fk_topology.h"

#include <algorithm>
#include <limits>
#include <memory>
#include <stdexcept>

#include "fk_curve_ops.h"

namespace ForgeCad::Kernel {
namespace {

template <class T, class Tag>
T &entity(std::vector<T> &store, Id<Tag> id, const char *what) {
    if (id.index < 0 || id.index >= int(store.size()) || !store[id.index].alive)
        throw std::out_of_range(std::string("Body: ") + what + " non valido");
    return store[id.index];
}

template <class T, class Tag>
const T &entity(const std::vector<T> &store, Id<Tag> id, const char *what) {
    if (id.index < 0 || id.index >= int(store.size()) || !store[id.index].alive)
        throw std::out_of_range(std::string("Body: ") + what + " non valido");
    return store[id.index];
}

template <class T, class Tag>
bool isAlive(const std::vector<T> &store, Id<Tag> id) {
    return id.index >= 0 && id.index < int(store.size()) && store[id.index].alive;
}

template <class IdT, class T>
std::vector<IdT> aliveIds(const std::vector<T> &store) {
    std::vector<IdT> result;
    for (int i = 0; i < int(store.size()); ++i)
        if (store[i].alive) result.push_back(IdT(i));
    return result;
}

template <class Container, class IdT>
void eraseValue(Container &values, IdT value) {
    values.erase(std::remove(values.begin(), values.end(), value), values.end());
}

}

FaceLoops::FaceLoops(std::initializer_list<LoopId> ids) {
    reserve(ids.size());
    std::copy(ids.begin(), ids.end(), begin());
    size_ = static_cast<std::uint32_t>(ids.size());
}

FaceLoops::FaceLoops(const FaceLoops &other) {
    reserve(other.size());
    std::copy(other.begin(), other.end(), begin());
    size_ = other.size_;
}

bool operator==(const FaceLoops &a, const FaceLoops &b) noexcept {
    return std::equal(a.begin(), a.end(), b.begin(), b.end());
}

void FaceLoops::swap(FaceLoops &other) noexcept {
    std::swap(storage_, other.storage_);
    std::swap(size_, other.size_);
    std::swap(capacity_, other.capacity_);
}

void FaceLoops::reserve(std::size_t count) {
    if (count <= capacity_) return;
    if (count > std::size_t(std::numeric_limits<int>::max()))
        throw std::length_error("FaceLoops: troppi contorni");
    auto next = std::make_unique<LoopId[]>(count);
    std::copy(begin(), end(), next.get());
    if (capacity_ > 1) delete[] storage_.heap;
    storage_.heap = next.release();
    capacity_ = static_cast<std::uint32_t>(count);
}

void FaceLoops::push_back(LoopId id) {
    if (size_ == capacity_) {
        const auto limit = std::size_t(std::numeric_limits<int>::max());
        reserve(std::max(size() + 1, std::min(capacity() * 2, limit)));
    }
    begin()[size_++] = id;
}

void FaceLoops::resize(std::size_t count) {
    if (count <= 1 && capacity_ > 1) {
        const LoopId kept = count ? front() : LoopId{};
        clear();
        storage_.local = kept;
    } else if (count > size_) {
        reserve(count);
        std::fill(begin() + size_, begin() + count, LoopId{});
    }
    size_ = static_cast<std::uint32_t>(count);
}

LoopId *FaceLoops::erase(const LoopId *first, const LoopId *last) {
    const auto offset = first - begin();
    const auto removed = last - first;
    if (removed) {
        std::copy(last, static_cast<const LoopId *>(end()), begin() + offset);
        resize(size_ - removed);
    }
    return begin() + offset;
}

const LoopId &FaceLoops::at(std::size_t i) const {
    if (i >= size_) throw std::out_of_range("FaceLoops: indice non valido");
    return (*this)[i];
}
LoopId &FaceLoops::at(std::size_t i) {
    if (i >= size_) throw std::out_of_range("FaceLoops: indice non valido");
    return (*this)[i];
}

std::shared_ptr<const Body> publishBody(Body body) {
    // Stimare gli slot reali, inclusi quelli morti. Per i piccoli primitivi
    // non conviene creare sette blocchi con controllo di condivisione.
    const std::size_t bytes =
        body.tables_.read<Vertex>().size() * sizeof(Vertex) + body.tables_.read<Edge>().size() * sizeof(Edge) +
        body.tables_.read<Fin>().size() * sizeof(Fin) + body.tables_.read<Loop>().size() * sizeof(Loop) +
        body.tables_.read<Face>().size() * sizeof(Face) + body.tables_.read<Shell>().size() * sizeof(Shell) +
        body.tables_.read<Region>().size() * sizeof(Region);
    if (bytes >= 8192) body.tables_.freeze();
    return std::make_shared<const Body>(std::move(body));
}

Body::Body() { tables_.edit<Region>().push_back(Region{}); }  // region 0: esterno

const Vertex &Body::vertex(VertexId id) const { return entity(tables_.read<Vertex>(), id, "vertice"); }
Vertex &Body::vertex(VertexId id) { return entity(tables_.edit<Vertex>(), id, "vertice"); }
const Edge &Body::edge(EdgeId id) const { return entity(tables_.read<Edge>(), id, "edge"); }
Edge &Body::edge(EdgeId id) { return entity(tables_.edit<Edge>(), id, "edge"); }
const Fin &Body::fin(FinId id) const { return entity(tables_.read<Fin>(), id, "fin"); }
Fin &Body::fin(FinId id) { return entity(tables_.edit<Fin>(), id, "fin"); }
const Loop &Body::loop(LoopId id) const { return entity(tables_.read<Loop>(), id, "loop"); }
Loop &Body::loop(LoopId id) { return entity(tables_.edit<Loop>(), id, "loop"); }
const Face &Body::face(FaceId id) const { return entity(tables_.read<Face>(), id, "faccia"); }
Face &Body::face(FaceId id) { return entity(tables_.edit<Face>(), id, "faccia"); }
const Shell &Body::shell(ShellId id) const { return entity(tables_.read<Shell>(), id, "shell"); }
Shell &Body::shell(ShellId id) { return entity(tables_.edit<Shell>(), id, "shell"); }
const Region &Body::region(RegionId id) const { return entity(tables_.read<Region>(), id, "region"); }
Region &Body::region(RegionId id) { return entity(tables_.edit<Region>(), id, "region"); }

bool Body::contains(VertexId id) const { return isAlive(tables_.read<Vertex>(), id); }
bool Body::contains(EdgeId id) const { return isAlive(tables_.read<Edge>(), id); }
bool Body::contains(FinId id) const { return isAlive(tables_.read<Fin>(), id); }
bool Body::contains(LoopId id) const { return isAlive(tables_.read<Loop>(), id); }
bool Body::contains(FaceId id) const { return isAlive(tables_.read<Face>(), id); }
bool Body::contains(ShellId id) const { return isAlive(tables_.read<Shell>(), id); }
bool Body::contains(RegionId id) const { return isAlive(tables_.read<Region>(), id); }

std::vector<VertexId> Body::vertices() const { return aliveIds<VertexId>(tables_.read<Vertex>()); }
std::vector<EdgeId> Body::edges() const { return aliveIds<EdgeId>(tables_.read<Edge>()); }
std::vector<FinId> Body::fins() const { return aliveIds<FinId>(tables_.read<Fin>()); }
std::vector<LoopId> Body::loops() const { return aliveIds<LoopId>(tables_.read<Loop>()); }
std::vector<FaceId> Body::faces() const { return aliveIds<FaceId>(tables_.read<Face>()); }
std::vector<ShellId> Body::shells() const { return aliveIds<ShellId>(tables_.read<Shell>()); }
std::vector<RegionId> Body::regions() const { return aliveIds<RegionId>(tables_.read<Region>()); }

TopologyCounts Body::counts() const {
    const auto count = [](const auto &store) {
        return static_cast<int>(std::count_if(store.begin(), store.end(), [](const auto &e) { return e.alive; }));
    };
    TopologyCounts result;
    result.vertices = count(tables_.read<Vertex>());
    result.edges = count(tables_.read<Edge>());
    result.fins = count(tables_.read<Fin>());
    result.loops = count(tables_.read<Loop>());
    result.faces = count(tables_.read<Face>());
    result.shells = count(tables_.read<Shell>());
    result.regions = count(tables_.read<Region>());
    return result;
}

FinId Body::otherFin(FinId f) const {
    const Edge &e = edge(fin(f).edge);
    return e.forward == f ? e.backward : e.forward;
}

FinCycle::iterator::iterator(const std::vector<Fin> &store, FinId first) {
    if (!first.valid()) return; // loop ridotto a un vertice
    store_ = &store;
    current_ = first_ = first;
    remaining_ = store.size();
    validate();
}

void FinCycle::iterator::validate() const {
    if (!current_.valid() || std::size_t(current_.index) >= store_->size() || !(*store_)[current_.index].alive)
        throw std::out_of_range("Body: fin non valido");
}

FinCycle::iterator &FinCycle::iterator::operator++() {
    current_ = (*store_)[current_.index].next;
    if (current_ == first_) {
        *this = iterator{};
    } else {
        validate();
        if (--remaining_ == 0) throw std::logic_error("Body::loopFins: ciclo non chiuso");
    }
    return *this;
}

std::vector<FinId> Body::loopFins(LoopId l) const {
    const auto cycle = finCycle(l);
    return {cycle.begin(), cycle.end()};
}

FinId Body::findFin(LoopId l, VertexId v) const {
    FinId found;
    for (FinId f : finCycle(l))
        if (!found.valid() && fin(f).vertex == v) found = f;
    return found;
}

Vec3 Body::finPoint(FinId f, double s) const {
    const Fin &fn = fin(f);
    const Edge &e = edge(fn.edge);
    const double along = fn.sense ? s : 1.0 - s;
    if (e.curve) return e.curve->point(e.range.lo + along * e.range.length());
    const Vec3 a = vertex(fn.vertex).point, b = vertex(finEnd(f)).point;
    return a + s * (b - a);
}

void Body::reverseEdge(EdgeId e) {
    Edge &ed = edge(e);
    Fin *forward = ed.forward.valid() ? &fin(ed.forward) : nullptr;
    Fin *backward = ed.backward.valid() ? &fin(ed.backward) : nullptr;
    if (!forward && !backward) throw std::logic_error("Body::reverseEdge: edge senza fin");
    // Prepara tutte le curve prima di mutare la topologia: anche un errore
    // durante la costruzione lascia l'edge e le sue fin invariati.
    const CurvePtr<3> curve = ed.curve ? reversedCurve<3>(ed.curve) : nullptr;
    const CurvePtr<2> forwardPCurve = forward && forward->pcurve ? reversedCurve<2>(forward->pcurve) : nullptr;
    const CurvePtr<2> backwardPCurve = backward && backward->pcurve ? reversedCurve<2>(backward->pcurve) : nullptr;
    std::swap(ed.forward, ed.backward);
    if (forward) { forward->sense = false; forward->pcurve = forwardPCurve; }
    if (backward) { backward->sense = true; backward->pcurve = backwardPCurve; }
    if (ed.curve) {
        ed.curve = curve;
        ed.range = {-ed.range.hi, -ed.range.lo};
    }
}

// --- Creazione ed eliminazione elementare ---------------------------------

VertexId Body::newVertex(const Vec3 &point) {
    Vertex v;
    v.point = point;
    tables_.edit<Vertex>().push_back(v);
    return VertexId(int(tables_.read<Vertex>().size()) - 1);
}

EdgeId Body::newEdge() {
    tables_.edit<Edge>().push_back(Edge{});
    return EdgeId(int(tables_.read<Edge>().size()) - 1);
}

FinId Body::newFin(LoopId l, EdgeId e, VertexId v, bool sense) {
    Fin f;
    f.loop = l;
    f.edge = e;
    f.vertex = v;
    f.sense = sense;
    tables_.edit<Fin>().push_back(f);
    const FinId id(int(tables_.read<Fin>().size()) - 1);
    tables_.edit<Fin>().back().next = tables_.edit<Fin>().back().previous = id;
    return id;
}

LoopId Body::newLoop(FaceId faceId) {
    Loop l;
    l.face = faceId;
    tables_.edit<Loop>().push_back(l);
    const LoopId id(int(tables_.read<Loop>().size()) - 1);
    face(faceId).loops.push_back(id);
    return id;
}

FaceId Body::newFace(ShellId shellId) {
    Face f;
    f.shell = shellId;
    tables_.edit<Face>().push_back(f);
    const FaceId id(int(tables_.read<Face>().size()) - 1);
    shell(shellId).faces.push_back(id);
    return id;
}

ShellId Body::newShell(RegionId regionId) {
    Shell s;
    s.region = regionId;
    tables_.edit<Shell>().push_back(s);
    const ShellId id(int(tables_.read<Shell>().size()) - 1);
    region(regionId).shells.push_back(id);
    return id;
}

RegionId Body::newRegion(bool solid) {
    Region r;
    r.solid = solid;
    tables_.edit<Region>().push_back(r);
    return RegionId(int(tables_.read<Region>().size()) - 1);
}

void Body::link(FinId from, FinId to) {
    fin(from).next = to;
    fin(to).previous = from;
}

int Body::finsAt(VertexId v) const {
    int count = 0;
    for (const Fin &f : tables_.read<Fin>())
        if (f.alive && f.vertex == v) ++count;
    return count;
}

// --- Costruzione diretta -----------------------------------------------------

Body Body::build(const std::vector<Vec3> &points, const std::vector<BuildEdge> &edgeSpecs, const std::vector<BuildFace> &faceSpecs) {
    return buildShells(points, edgeSpecs, faceSpecs, false);
}

Body Body::buildSheet(const std::vector<Vec3> &points, const std::vector<BuildEdge> &edgeSpecs, const std::vector<BuildFace> &faceSpecs) {
    return buildShells(points, edgeSpecs, faceSpecs, true);
}

bool Body::isSheet() const {
    bool any = false;
    for (RegionId r : regions()) {
        if (r == exteriorRegion()) continue;
        if (region(r).solid) return false;
        any = any || !region(r).shells.empty();
    }
    return any;
}

Body Body::buildShells(const std::vector<Vec3> &points, const std::vector<BuildEdge> &edgeSpecs, const std::vector<BuildFace> &faceSpecs,
                       bool sheet) {
    // Shell: componenti connesse delle facce (union-find sugli edge).
    std::vector<int> parent(faceSpecs.size());
    for (std::size_t i = 0; i < parent.size(); ++i) parent[i] = int(i);
    auto root = [&](int i) {
        while (parent[i] != i) i = parent[i] = parent[parent[i]];
        return i;
    };
    std::vector<int> firstFace(edgeSpecs.size(), -1), forwardCount(edgeSpecs.size(), 0), backwardCount(edgeSpecs.size(), 0);
    for (std::size_t f = 0; f < faceSpecs.size(); ++f)
        for (const auto &loopSpec : faceSpecs[f].loops)
            for (const BuildFin &finSpec : loopSpec) {
                if (finSpec.edge < 0 || finSpec.edge >= int(edgeSpecs.size())) throw std::invalid_argument("Body::build: edge inesistente");
                (finSpec.sense ? forwardCount : backwardCount)[finSpec.edge]++;
                if (firstFace[finSpec.edge] < 0) firstFace[finSpec.edge] = int(f);
                else parent[root(int(f))] = root(firstFace[finSpec.edge]);
            }
    for (std::size_t e = 0; e < edgeSpecs.size(); ++e) {
        const bool laminar = sheet && forwardCount[e] + backwardCount[e] == 1;
        if (!laminar && (forwardCount[e] != 1 || backwardCount[e] != 1))
            throw std::invalid_argument("Body::build: l'edge " + std::to_string(e) + " non ha due fin opposte");
    }

    Body body;
    const RegionId region = body.newRegion(!sheet);
    std::vector<ShellId> shellOf(faceSpecs.size());
    std::vector<int> shellIndex(faceSpecs.size(), -1);
    for (std::size_t f = 0; f < faceSpecs.size(); ++f) {
        const int r = root(int(f));
        if (shellIndex[r] < 0) shellIndex[r] = body.newShell(region).index;
        shellOf[f] = ShellId(shellIndex[r]);
    }
    std::vector<VertexId> vertexIds;
    for (const Vec3 &p : points) vertexIds.push_back(body.newVertex(p));
    std::vector<EdgeId> edgeIds;
    for (const BuildEdge &spec : edgeSpecs) {
        const EdgeId e = body.newEdge();
        body.edge(e).curve = spec.curve;
        body.edge(e).range = spec.range;
        body.edge(e).tolerance = spec.tolerance;
        edgeIds.push_back(e);
    }
    for (std::size_t f = 0; f < faceSpecs.size(); ++f) {
        const FaceId face = body.newFace(shellOf[f]);
        body.face(face).surface = faceSpecs[f].surface;
        body.face(face).sense = faceSpecs[f].sense;
        if (faceSpecs[f].loops.empty()) {
            // Faccia senza bordo (sfera o toro interi): un loop fatto di un
            // vertice isolato su un punto della superficie.
            if (!faceSpecs[f].surface) throw std::invalid_argument("Body::build: faccia senza bordo e senza superficie");
            const Surface &surface = *faceSpecs[f].surface;
            const Interval u = surface.uDomain(), v = surface.vDomain();
            const LoopId l = body.newLoop(face);
            body.loop(l).isolatedVertex = body.newVertex(surface.point(u.isFinite() ? u.lo : 0.0, v.isFinite() ? 0.5 * (v.lo + v.hi) : 0.0));
            continue;
        }
        for (const auto &loopSpec : faceSpecs[f].loops) {
            const LoopId l = body.newLoop(face);
            FinId first, previous;
            for (const BuildFin &finSpec : loopSpec) {
                const BuildEdge &spec = edgeSpecs[finSpec.edge];
                const VertexId start = vertexIds[finSpec.sense ? spec.start : spec.end];
                const FinId fin = body.newFin(l, edgeIds[finSpec.edge], start, finSpec.sense);
                (finSpec.sense ? body.edge(edgeIds[finSpec.edge]).forward : body.edge(edgeIds[finSpec.edge]).backward) = fin;
                body.fin(fin).pcurve = finSpec.pcurve;
                body.fin(fin).pcurveTolerance = finSpec.pcurveTolerance;
                if (!first.valid()) first = fin;
                else body.link(previous, fin);
                previous = fin;
            }
            if (!first.valid()) throw std::invalid_argument("Body::build: loop vuoto");
            body.link(previous, first);
            body.loop(l).first = first;
        }
    }
    return body;
}

// --- Operatori di Eulero ---------------------------------------------------

Body::MvfsResult Body::mvfs(const Vec3 &point) {
    MvfsResult r;
    r.region = newRegion(true);
    r.shell = newShell(r.region);
    r.face = newFace(r.shell);
    r.loop = newLoop(r.face);
    r.vertex = newVertex(point);
    loop(r.loop).isolatedVertex = r.vertex;
    return r;
}

void Body::kvfs(ShellId s) {
    const Shell &sh = shell(s);
    if (sh.faces.size() != 1) throw std::logic_error("kvfs: la shell non e' minima");
    const FaceId f = sh.faces.front();
    if (face(f).loops.size() != 1) throw std::logic_error("kvfs: la shell non e' minima");
    const LoopId l = face(f).loops.front();
    if (!loop(l).isolatedVertex.valid()) throw std::logic_error("kvfs: la shell non e' minima");
    vertex(loop(l).isolatedVertex).alive = false;
    loop(l).alive = false;
    face(f).alive = false;
    const RegionId r = sh.region;
    shell(s).alive = false;
    eraseValue(region(r).shells, s);
    if (r != exteriorRegion() && region(r).shells.empty()) region(r).alive = false;
}

Body::MevResult Body::mev(LoopId l, const Vec3 &point) {
    const VertexId v1 = loop(l).isolatedVertex;
    if (!v1.valid()) throw std::logic_error("mev: il loop non e' un vertice isolato");
    const VertexId v2 = newVertex(point);
    const EdgeId e = newEdge();
    const FinId a = newFin(l, e, v1, true), b = newFin(l, e, v2, false);
    link(a, b);
    link(b, a);
    edge(e).forward = a;
    edge(e).backward = b;
    loop(l).isolatedVertex = VertexId();
    loop(l).first = a;
    return {e, v2};
}

Body::MevResult Body::mev(FinId before, const Vec3 &point) {
    const LoopId l = fin(before).loop;
    const VertexId v1 = fin(before).vertex;
    const FinId p = fin(before).previous;
    const VertexId v2 = newVertex(point);
    const EdgeId e = newEdge();
    const FinId a = newFin(l, e, v1, true), b = newFin(l, e, v2, false);
    link(p, a);
    link(a, b);
    link(b, before);
    edge(e).forward = a;
    edge(e).backward = b;
    return {e, v2};
}

void Body::kev(EdgeId e) {
    const FinId a = edge(e).forward, b = edge(e).backward;
    const LoopId l = fin(a).loop;
    if (fin(b).loop != l) throw std::logic_error("kev: le fin dell'edge sono in loop diversi");
    const bool aThenB = fin(a).next == b, bThenA = fin(b).next == a;
    // La punta dello sperone: il vertice da cui la fin torna subito indietro.
    VertexId tip;
    if (aThenB && finsAt(fin(b).vertex) == 1) tip = fin(b).vertex;
    else if (bThenA && finsAt(fin(a).vertex) == 1) tip = fin(a).vertex;
    else throw std::logic_error("kev: l'edge non e' uno sperone");

    if (aThenB && bThenA) {
        loop(l).first = FinId();
        loop(l).isolatedVertex = tip == fin(b).vertex ? fin(a).vertex : fin(b).vertex;
    } else if (tip == fin(b).vertex) {
        const FinId after = fin(b).next;
        link(fin(a).previous, after);
        loop(l).first = after;
    } else {
        const FinId after = fin(a).next;
        link(fin(b).previous, after);
        loop(l).first = after;
    }
    fin(a).alive = fin(b).alive = false;
    edge(e).alive = false;
    vertex(tip).alive = false;
}

Body::MefResult Body::mef(FinId first, FinId second) {
    const LoopId l1 = fin(first).loop;
    if (fin(second).loop != l1) throw std::logic_error("mef: le fin sono in loop diversi");
    const VertexId v1 = fin(first).vertex, v2 = fin(second).vertex;
    const FaceId newF = newFace(face(loop(l1).face).shell);
    const LoopId l2 = newLoop(newF);
    const EdgeId e = newEdge();
    const FinId a = newFin(l1, e, v1, true), b = newFin(l2, e, v2, false);
    edge(e).forward = a;
    edge(e).backward = b;
    if (first == second) {
        link(fin(first).previous, a);
        link(a, first);
        link(b, b);
    } else {
        const FinId p1 = fin(first).previous, p2 = fin(second).previous;
        link(p1, a);
        link(a, second);
        link(p2, b);
        link(b, first);
        for (FinId f = first; f != b; f = fin(f).next) fin(f).loop = l2;
    }
    loop(l1).first = a;
    loop(l2).first = b;
    return {e, newF, l2};
}

Body::MefResult Body::mef(LoopId l) {
    const VertexId v = loop(l).isolatedVertex;
    if (!v.valid()) throw std::logic_error("mef: il loop non e' un vertice isolato");
    const FaceId newF = newFace(face(loop(l).face).shell);
    const LoopId l2 = newLoop(newF);
    const EdgeId e = newEdge();
    const FinId a = newFin(l, e, v, true), b = newFin(l2, e, v, false);
    edge(e).forward = a;
    edge(e).backward = b;
    loop(l).isolatedVertex = VertexId();
    loop(l).first = a;
    loop(l2).first = b;
    return {e, newF, l2};
}

void Body::kef(EdgeId e) {
    const FinId a = edge(e).forward, b = edge(e).backward;
    const LoopId l1 = fin(a).loop, l2 = fin(b).loop;
    const FaceId f1 = loop(l1).face, f2 = loop(l2).face;
    if (f1 == f2) throw std::logic_error("kef: le fin sono nella stessa faccia (usare kemr)");
    const FinId pa = fin(a).previous, na = fin(a).next, pb = fin(b).previous, nb = fin(b).next;
    const bool aAlone = na == a, bAlone = nb == b;
    FinId keep;
    if (aAlone && bAlone) {
        loop(l1).isolatedVertex = fin(a).vertex;
    } else if (bAlone) {
        link(pa, na);
        keep = na;
    } else if (aAlone) {
        link(pb, nb);
        keep = nb;
    } else {
        link(pa, nb);
        link(pb, na);
        keep = na;
    }
    if (!bAlone)
        for (FinId f = nb;; f = fin(f).next) {
            fin(f).loop = l1;
            if (f == pb) break;
        }
    loop(l1).first = keep;
    // Gli altri loop della faccia eliminata passano alla faccia che resta.
    for (LoopId other : face(f2).loops) {
        if (other == l2) continue;
        loop(other).face = f1;
        face(f1).loops.push_back(other);
    }
    loop(l2).alive = false;
    eraseValue(shell(face(f2).shell).faces, f2);
    face(f2).alive = false;
    fin(a).alive = fin(b).alive = false;
    edge(e).alive = false;
}

LoopId Body::kemr(EdgeId e) {
    const FinId a = edge(e).forward, b = edge(e).backward;
    const LoopId l = fin(a).loop;
    if (fin(b).loop != l) throw std::logic_error("kemr: le fin dell'edge sono in loop diversi");
    const FinId na = fin(a).next, pa = fin(a).previous, nb = fin(b).next, pb = fin(b).previous;
    const bool xEmpty = na == b, yEmpty = nb == a;
    const LoopId ring = newLoop(loop(l).face);
    // Tratto X (tra a e b) -> nuovo anello.
    if (xEmpty) {
        loop(ring).isolatedVertex = fin(b).vertex;
    } else {
        link(pb, na);
        for (FinId f = na;; f = fin(f).next) {
            fin(f).loop = ring;
            if (f == pb) break;
        }
        loop(ring).first = na;
    }
    // Tratto Y (tra b e a) -> resta nel loop.
    if (yEmpty) {
        loop(l).first = FinId();
        loop(l).isolatedVertex = fin(a).vertex;
    } else {
        link(pa, nb);
        loop(l).first = nb;
    }
    fin(a).alive = fin(b).alive = false;
    edge(e).alive = false;
    return ring;
}

EdgeId Body::mekr(LoopId l1, FinId f1, LoopId l2, FinId f2) {
    if (l1 == l2) throw std::logic_error("mekr: serve due loop diversi");
    if (loop(l1).face != loop(l2).face) throw std::logic_error("mekr: i loop sono in facce diverse");
    if (f1.valid() ? fin(f1).loop != l1 : !loop(l1).isolatedVertex.valid())
        throw std::logic_error("mekr: posizione non valida nel primo loop");
    if (f2.valid() ? fin(f2).loop != l2 : !loop(l2).isolatedVertex.valid())
        throw std::logic_error("mekr: posizione non valida nel secondo loop");
    const VertexId v1 = f1.valid() ? fin(f1).vertex : loop(l1).isolatedVertex;
    const VertexId v2 = f2.valid() ? fin(f2).vertex : loop(l2).isolatedVertex;
    const EdgeId e = newEdge();
    const FinId a = newFin(l1, e, v1, true), b = newFin(l1, e, v2, false);
    edge(e).forward = a;
    edge(e).backward = b;
    // ... p1 -> a -> [secondo loop da f2] -> b -> f1 ...
    if (f2.valid()) {
        const FinId last2 = fin(f2).previous;
        for (FinId f = f2;; f = fin(f).next) {
            fin(f).loop = l1;
            if (f == last2) break;
        }
        link(a, f2);
        link(last2, b);
    } else {
        link(a, b);
    }
    if (f1.valid()) {
        const FinId p1 = fin(f1).previous;
        link(p1, a);
        link(b, f1);
    } else {
        link(b, a);
        loop(l1).isolatedVertex = VertexId();
    }
    loop(l1).first = a;
    eraseValue(face(loop(l2).face).loops, l2);
    loop(l2).alive = false;
    return e;
}

void Body::kfmrh(FaceId kill, FaceId keep) {
    if (kill == keep) throw std::logic_error("kfmrh: stessa faccia");
    if (face(kill).loops.size() != 1) throw std::logic_error("kfmrh: la faccia da eliminare deve avere un solo loop");
    if (face(kill).shell != face(keep).shell) throw std::logic_error("kfmrh: facce in shell diverse");
    const LoopId l = face(kill).loops.front();
    loop(l).face = keep;
    face(keep).loops.push_back(l);
    eraseValue(shell(face(kill).shell).faces, kill);
    face(kill).alive = false;
}

FaceId Body::mfkrh(LoopId ring) {
    const FaceId f = loop(ring).face;
    if (face(f).loops.size() < 2) throw std::logic_error("mfkrh: il loop e' l'unico della faccia");
    eraseValue(face(f).loops, ring);
    Face created;
    created.shell = face(f).shell;
    created.loops = {ring};
    tables_.edit<Face>().push_back(created);
    const FaceId id(int(tables_.read<Face>().size()) - 1);
    shell(created.shell).faces.push_back(id);
    loop(ring).face = id;
    return id;
}

Body::SemvResult Body::semv(EdgeId e, const Vec3 &point, double parameter) {
    const FinId a = edge(e).forward, b = edge(e).backward;
    const VertexId end = fin(b).vertex;
    const VertexId middle = newVertex(point);
    const EdgeId e2 = newEdge();
    const FinId a2 = newFin(fin(a).loop, e2, middle, true);
    const FinId b2 = newFin(fin(b).loop, e2, end, false);
    edge(e2).forward = a2;
    edge(e2).backward = b2;
    {
        const FinId na = fin(a).next;
        link(a, a2);
        link(a2, na);
    }
    {
        const FinId pb = fin(b).previous;  // dopo il blocco sopra, se na era b vale a2
        link(pb, b2);
        link(b2, b);
    }
    fin(b).vertex = middle;
    // Le SP-curve hanno il parametro dell'edge: le due meta' le condividono.
    fin(a2).pcurve = fin(a).pcurve;
    fin(a2).pcurveTolerance = fin(a).pcurveTolerance;
    fin(b2).pcurve = fin(b).pcurve;
    fin(b2).pcurveTolerance = fin(b).pcurveTolerance;
    Edge &first = edge(e);
    if (first.curve) {
        Edge &second = edge(e2);
        second.curve = first.curve;
        second.range = {parameter, first.range.hi};
        second.tolerance = first.tolerance;
        first.range.hi = parameter;
    }
    return {middle, e2};
}

void Body::jekv(EdgeId e2) {
    const FinId a2 = edge(e2).forward, b2 = edge(e2).backward;
    const VertexId middle = fin(a2).vertex;
    const FinId a = fin(a2).previous, b = fin(b2).next;
    const EdgeId e = fin(a).edge;
    if (e == e2 || fin(b).edge != e || edge(e).forward != a || edge(e).backward != b)
        throw std::logic_error("jekv: l'edge non segue un altro edge nello stesso verso");
    if (finsAt(middle) != 2) throw std::logic_error("jekv: il vertice intermedio ha altri edge");
    const FinId na2 = fin(a2).next, pb2 = fin(b2).previous;
    if (na2 == b2) {
        link(a, b);
    } else {
        link(a, na2);
        link(pb2, b);
    }
    fin(b).vertex = fin(b2).vertex;
    if (loop(fin(a2).loop).first == a2) loop(fin(a2).loop).first = a;
    if (loop(fin(b2).loop).first == b2) loop(fin(b2).loop).first = b;
    Edge &first = edge(e);
    const Edge &second = edge(e2);
    if (first.curve && first.curve == second.curve) first.range.hi = second.range.hi;
    fin(a2).alive = fin(b2).alive = false;
    edge(e2).alive = false;
    vertex(middle).alive = false;
}

}

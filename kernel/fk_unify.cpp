#include <set>
#include "fk_unify.h"
#include "fk_history.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <stdexcept>
#include <unordered_set>

#include "fk_curve_algo.h"
#include "fk_pcurve.h"
#include "fk_surface_algo.h"
#include "fk_nurbs_join.h"

namespace ForgeCad::Kernel {
namespace {

// Stessa superficie (anche oggetti diversi: piani coincidenti, cilindri
// coassiali, ...) e normali della faccia concordi.
bool sameDomain(const Face &a, const Face &b, double tolerance) {
    if (a.surface == b.surface) return a.sense == b.sense;
    if (!sameSurface(*a.surface, *b.surface, tolerance)) return false;
    const Interval u = a.surface->uDomain(), v = a.surface->vDomain();
    const double u0 = u.isFinite() ? 0.5 * (u.lo + u.hi) : 0.0, v0 = v.isFinite() ? 0.5 * (v.lo + v.hi) : 0.0;
    try {
        const Vec3 p = a.surface->point(u0, v0);
        const SurfaceProjection onB = projectPoint(*b.surface, p);
        const Vec3 na = a.surface->normal(u0, v0) * (a.sense ? 1.0 : -1.0);
        const Vec3 nb = b.surface->normal(onB.u, onB.v) * (b.sense ? 1.0 : -1.0);
        return dot(na, nb) > 0.0;
    } catch (const std::exception &) {
        return false;  // punto singolare (polo, vertice): non si rischia
    }
}

struct Lists {
    std::vector<Vec3> vertices;
    std::vector<double> vertexTolerance;
    std::vector<VertexId> vertexSources;
    std::vector<Body::BuildEdge> edges;
    std::vector<bool> alive;
    std::vector<std::vector<EdgeId>> edgeSources;
    std::vector<bool> edgeModified;
    std::vector<double> joinError;
    std::vector<Body::BuildFace> faces;
    std::vector<std::vector<FaceId>> faceSources;
    std::vector<bool> faceModified;
};

double angleOn(const Circle<3> &circle, const Vec3 &p) {
    const Vec3 d = p - circle.center();
    return std::atan2(dot(d, circle.yAxis()), dot(d, circle.xAxis()));
}

double positiveModulo(double x, double period) {
    x = std::fmod(x, period);
    return x < 0.0 ? x + period : x;
}

// Edge che unisce e1 (con il vertice v in comune) ed e2 sulla stessa curva:
// curva, tratto e vertici, con il parametro crescente da start a end.
// `samePointer`: stessa curva di prima (le SP-curve restano valide).
bool mergeEdges(const Lists &lists, int e1, int e2, int v, double tolerance, Body::BuildEdge &merged, bool &samePointer, std::optional<detail::JoinContinuity> joinSplines, double &introducedError) {
    const Body::BuildEdge &a = lists.edges[e1], &b = lists.edges[e2];
    const bool forward1 = a.end == v, forward2 = b.start == v;  // e1 va verso v, e2 parte da v
    const int far1 = forward1 ? a.start : a.end, far2 = forward2 ? b.end : b.start;
    merged.tolerance = std::max(a.tolerance, b.tolerance);
    samePointer = false;
    introducedError = 0.0;
    auto near = [](double s, double t) { return std::fabs(s - t) <= 1e-9 * (1.0 + std::fabs(s) + std::fabs(t)); };
    if (a.curve == b.curve) {
        if (forward1 != forward2) return false;
        const Curve<3> &curve = *a.curve;
        // Tratti contigui (sulle curve periodiche a meno di un periodo).
        const Interval first = forward1 ? a.range : b.range, second = forward1 ? b.range : a.range;
        double shift = 0.0;
        if (curve.isPeriodic()) shift = curve.period() * std::round((first.hi - second.lo) / curve.period());
        if (!near(first.hi, second.lo + shift)) return false;
        merged.curve = a.curve;
        merged.range = {first.lo, second.hi + shift};
        if (curve.isPeriodic() && merged.range.length() > curve.period() * (1.0 + 1e-12)) return false;
        merged.start = forward1 ? far1 : far2;
        merged.end = forward1 ? far2 : far1;
        samePointer = true;
        return true;
    }
    const Vec3 pa = lists.vertices[far1], pv = lists.vertices[v], pb = lists.vertices[far2];
    if (a.curve->type() == CurveType::Line && b.curve->type() == CurveType::Line) {
        const auto &la = static_cast<const Line<3> &>(*a.curve), &lb = static_cast<const Line<3> &>(*b.curve);
        if (norm(cross(la.direction(), lb.direction())) > 1e-12 || far1 == far2) return false;
        const Vec3 d = normalized(pb - pa);
        if (norm(cross(pv - pa, d)) > tolerance || dot(pv - pa, d) <= 0.0 || dot(pb - pv, d) <= 0.0) return false;
        merged.curve = std::make_shared<Line<3>>(pa, d);
        merged.range = {0.0, distance(pa, pb)};
        merged.start = far1;
        merged.end = far2;
        return true;
    }
    if (a.curve->type() == CurveType::Circle && b.curve->type() == CurveType::Circle) {
        const auto &ca = static_cast<const Circle<3> &>(*a.curve), &cb = static_cast<const Circle<3> &>(*b.curve);
        const Vec3 normalA = cross(ca.xAxis(), ca.yAxis()), normalB = cross(cb.xAxis(), cb.yAxis());
        if (distance(ca.center(), cb.center()) > tolerance || std::fabs(ca.radius() - cb.radius()) > tolerance
            || std::fabs(dot(normalA, normalB)) < 1.0 - 1e-12)
            return false;
        const double middle = angleOn(ca, b.curve->point(0.5 * (b.range.lo + b.range.hi)));
        if (forward1) {
            // Parametro crescente da far1 a v lungo e1: si prosegue oltre v.
            const double tv = a.range.hi;
            double tb = far2 == far1 ? a.range.lo + kTwoPi : tv + positiveModulo(angleOn(ca, pb) - tv, kTwoPi);
            if (far2 != far1 && tb - tv < 1e-12) tb += kTwoPi;
            if (!(tv + positiveModulo(middle - tv, kTwoPi) < tb)) return false;
            merged.range = {a.range.lo, tb};
            merged.start = far1;
            merged.end = far2;
        } else {
            const double tv = a.range.lo;
            double tb = far2 == far1 ? a.range.hi - kTwoPi : tv - positiveModulo(tv - angleOn(ca, pb), kTwoPi);
            if (far2 != far1 && tv - tb < 1e-12) tb -= kTwoPi;
            if (!(tv - positiveModulo(tv - middle, kTwoPi) > tb)) return false;
            merged.range = {tb, a.range.hi};
            merged.start = far2;
            merged.end = far1;
        }
        if (merged.range.length() > kTwoPi * (1.0 + 1e-12)) return false;
        merged.curve = a.curve;
        return true;
    }
    if (joinSplines) {
        const double budget = scaledAccuracy(1e-9); // budget di fit dei trim, fissato prima della concatenazione
        if (std::max(lists.joinError[e1], lists.joinError[e2])+budget > linearResolution()) return false;
        if (auto curve = detail::joinTangentSplineCurves(a.curve, a.range, forward1, b.curve, b.range, forward2, budget, *joinSplines)) {
            merged.curve = std::move(curve);
            merged.range = merged.curve->domain();
            merged.start = far1;
            merged.end = far2;
            merged.tolerance += budget;
            introducedError = budget;
            return true;
        }
    }
    return false;
}

// Unisce gli edge nei vertici che separano solo due edge sulla stessa curva.
void mergeCollinearEdges(Lists &lists, double tolerance, std::optional<detail::JoinContinuity> joinSplines, const std::set<int> &seam) {
    std::vector<std::vector<SurfacePole>> poles;
    for (const Body::BuildFace &face : lists.faces) poles.push_back(surfacePoles(*face.surface));
    for (bool changed = true; changed;) {
        changed = false;
        std::map<int, std::vector<int>> incident;
        for (std::size_t e = 0; e < lists.edges.size(); ++e) {
            if (!lists.alive[e]) continue;
            incident[lists.edges[e].start].push_back(int(e));
            if (lists.edges[e].end != lists.edges[e].start) incident[lists.edges[e].end].push_back(int(e));
            else incident[lists.edges[e].start].push_back(int(e));  // edge chiuso: il vertice resta
        }
        for (const auto &[v, edges] : incident) {
            if (joinSplines==detail::JoinContinuity::Position && !seam.count(lists.vertexSources.at(v).index)) continue;
            if (edges.size() != 2 || edges[0] == edges[1]) continue;
            const int e1 = edges[0], e2 = edges[1];
            // Un vertice in un polo di una delle facce (sfera, vertice del
            // cono) resta: li' l'SP-curve salta lungo la linea del polo.
            bool atPole = false;
            for (std::size_t f = 0; f < lists.faces.size() && !atPole; ++f) {
                if (poles[f].empty() || poleIndex(poles[f], lists.vertices[v], std::max(tolerance, 10.0 * lists.edges[e1].tolerance)) < 0) continue;
                for (const std::vector<Body::BuildFin> &loop : lists.faces[f].loops)
                    for (const Body::BuildFin &fin : loop) atPole = atPole || fin.edge == e1;
            }
            if (atPole) continue;
            Body::BuildEdge merged;
            bool samePointer;
            double introducedError = 0.0;
            if (!mergeEdges(lists, e1, e2, v, tolerance, merged, samePointer, joinSplines, introducedError)) continue;
            // Nei loop le due fin sono consecutive: diventano una.
            std::vector<std::pair<std::size_t, std::size_t>> places;  // faccia, loop
            bool consistent = true;
            for (std::size_t f = 0; f < lists.faces.size() && consistent; ++f)
                for (std::size_t l = 0; l < lists.faces[f].loops.size(); ++l) {
                    std::vector<Body::BuildFin> &loop = lists.faces[f].loops[l];
                    for (std::size_t i = 0; i < loop.size(); ++i) {
                        const std::size_t j = (i + 1) % loop.size();
                        const bool pair = (loop[i].edge == e1 && loop[j].edge == e2) || (loop[i].edge == e2 && loop[j].edge == e1);
                        if (!pair || i == j) continue;
                        const Body::BuildFin &first = loop[i];
                        const Body::BuildEdge &firstEdge = lists.edges[first.edge];
                        const double tm = 0.5 * (firstEdge.range.lo + firstEdge.range.hi);
                        const Vec3 travel = firstEdge.curve->derivative(tm) * (first.sense ? 1.0 : -1.0);
                        const CurveProjection<3> onMerged = projectPoint(*merged.curve, firstEdge.curve->point(tm), merged.range);
                        Body::BuildFin fin;
                        fin.edge = e1;
                        fin.sense = dot(travel, merged.curve->derivative(onMerged.parameter)) > 0.0;
                        if (samePointer && loop[i].pcurve && loop[i].pcurve == loop[j].pcurve) {
                            fin.pcurve = loop[i].pcurve;
                            fin.pcurveTolerance = std::max(loop[i].pcurveTolerance, loop[j].pcurveTolerance);
                        }
                        loop[i] = fin;
                        loop.erase(loop.begin() + j);
                        if (!lists.faceModified.empty()) lists.faceModified[f] = true;
                        places.emplace_back(f, l);
                        break;
                    }
                }
            // Due fin (una sola sul bordo di una lamina).
            std::size_t uses = 0;
            for (const Body::BuildFace &face : lists.faces)
                for (const std::vector<Body::BuildFin> &loop : face.loops)
                    for (const Body::BuildFin &fin : loop) uses += fin.edge == e1 ? 1 : 0;
            if (places.size() != uses || uses == 0) throw std::logic_error("unifySameDomain: fin non consecutive in un vertice di grado 2");
            merged.tolerance = std::max(merged.tolerance, 0.0);
            lists.edgeSources[e1].insert(lists.edgeSources[e1].end(), lists.edgeSources[e2].begin(), lists.edgeSources[e2].end());
            lists.edgeSources[e2].clear();
            lists.edgeModified[e1] = true;
            lists.joinError[e1] = std::max(lists.joinError[e1], lists.joinError[e2])+introducedError;
            lists.edges[e1] = merged;
            lists.alive[e2] = false;
            changed = true;
            break;  // l'incidenza e' cambiata
        }
    }
}

}

static Body unifyBody(const Body &body, double tolerance, BodyHistory *history, std::optional<detail::JoinContinuity> joinSplines,
                      bool deferTrims = false, const Body *original = nullptr) {
    if (history) *history = BodyHistory();
    const std::vector<FaceId> faceIds = body.faces();
    std::map<int, int> position;
    for (std::size_t i = 0; i < faceIds.size(); ++i) position[faceIds[i].index] = int(i);
    std::vector<int> parent(faceIds.size());
    for (std::size_t i = 0; i < parent.size(); ++i) parent[i] = int(i);
    std::function<int(int)> find = [&](int i) { return parent[i] == i ? i : parent[i] = find(parent[i]); };

    // 1. Facce sulla stessa superficie unite attraverso gli edge.
    std::map<int, bool> internal;  // edge -> tra due facce dello stesso gruppo
    for (EdgeId e : body.edges()) {
        const Edge &edge = body.edge(e);
        if (body.isLaminar(e)) continue;  // bordo di una lamina
        const FaceId f1 = body.finFace(edge.forward), f2 = body.finFace(edge.backward);
        // Nel percorso circoscritto al raccordo si tolgono soltanto
        // le cuciture delle superfici appena composte.
        if (original && (body.face(f1).surface != body.face(f2).surface ||
                         body.face(f1).surface == original->face(f1).surface)) continue;
        if (f1 == f2 || sameDomain(body.face(f1), body.face(f2), tolerance)) parent[find(position[f1.index])] = find(position[f2.index]);
    }
    for (EdgeId e : body.edges()) {
        const Edge &edge = body.edge(e);
        bool parameterSeam = false;
        if (!body.isLaminar(e)) {
            const FaceId first = body.finFace(edge.forward), second = body.finFace(edge.backward);
            const Surface &surface = *body.face(first).surface;
            // Una NURBS chiusa ma non periodica richiede entrambi i lati del
            // rettangolo UV. La cucitura della stessa faccia non e' un bordo
            // interno tra facce da fondere: rimuoverla apre il dominio UV.
            parameterSeam = first == second && (original || (!surface.isUPeriodic() && !surface.isVPeriodic()));
        }
        internal[e.index] = !body.isLaminar(e) && !parameterSeam
            && find(position[body.finFace(edge.forward).index]) == find(position[body.finFace(edge.backward).index]);
    }

    // 2. Loop dei gruppi: dopo una fin che resta viene la prossima che resta
    // girando attorno al vertice (next della fin gemella degli edge tolti).
    Lists lists;
    std::map<int, int> vertexIndex, edgeIndex;
    auto vertexOf = [&](VertexId v) {
        const auto found = vertexIndex.find(v.index);
        if (found != vertexIndex.end()) return found->second;
        lists.vertices.push_back(body.vertex(v).point);
        lists.vertexTolerance.push_back(body.vertex(v).tolerance);
        lists.vertexSources.push_back(v);
        return vertexIndex[v.index] = int(lists.vertices.size()) - 1;
    };
    auto edgeOf = [&](EdgeId e) {
        const auto found = edgeIndex.find(e.index);
        if (found != edgeIndex.end()) return found->second;
        const Edge &edge = body.edge(e);
        Body::BuildEdge spec;
        spec.curve = edge.curve;
        spec.range = edge.range;
        spec.tolerance = edge.tolerance;
        spec.start = vertexOf(body.edgeStart(e));
        spec.end = vertexOf(body.edgeEnd(e));
        lists.edges.push_back(spec);
        lists.alive.push_back(true);
        lists.edgeSources.push_back({e});
        lists.edgeModified.push_back(false);
        lists.joinError.push_back(0.0);
        return edgeIndex[e.index] = int(lists.edges.size()) - 1;
    };
    std::map<int, std::vector<FaceId>> groups;
    for (std::size_t i = 0; i < faceIds.size(); ++i) groups[find(int(i))].push_back(faceIds[i]);
    // Un gruppo piano puo' avere un foro che tocca il perimetro in
    // un vertice anche se ogni faccia e il solido sono regolari.
    // In quel caso conserva le facce e i bordi che le separano.
    const auto pinchedPlanarBoundary = [&](const std::vector<FaceId> &members) {
        if (members.size() < 2 || body.face(members.front()).surface->type() != SurfaceType::Plane)
            return false;
        std::unordered_set<int> starts;
        for (FaceId face : members)
            for (LoopId loop : body.face(face).loops)
                for (FinId fin : body.loopFins(loop)) {
                    if (internal.at(body.fin(fin).edge.index)) continue;
                    if (!starts.insert(body.finStart(fin).index).second) return true;
                }
        return false;
    };
    std::vector<std::vector<FaceId>> patches;
    patches.reserve(groups.size());
    for (auto &[root, members] : groups) {
        if (!pinchedPlanarBoundary(members)) {
            patches.push_back(std::move(members));
            continue;
        }
        for (FaceId face : members) {
            for (LoopId loop : body.face(face).loops)
                for (FinId fin : body.loopFins(loop)) internal[body.fin(fin).edge.index] = false;
            patches.push_back({face});
        }
    }
    for (const auto &members : patches) {
        const Face &representative = body.face(members.front());
        Body::BuildFace built;
        built.surface = representative.surface;
        built.sense = representative.sense;
        std::map<int, bool> visited;
        for (FaceId f : members)
            for (LoopId l : body.face(f).loops)
                for (FinId start : body.loopFins(l)) {
                    if (internal[body.fin(start).edge.index] || visited[start.index]) continue;
                    std::vector<Body::BuildFin> loop;
                    FinId fin = start;
                    for (std::size_t guard = 0;; ++guard) {
                        if (guard > 100000) throw std::logic_error("unifySameDomain: loop non chiuso");
                        visited[fin.index] = true;
                        const Fin &data = body.fin(fin);
                        Body::BuildFin spec;
                        spec.edge = edgeOf(data.edge);
                        spec.sense = data.sense;
                        if (body.face(body.finFace(fin)).surface == representative.surface) {
                            spec.pcurve = data.pcurve;
                            spec.pcurveTolerance = data.pcurveTolerance;
                        }
                        loop.push_back(spec);
                        FinId next = data.next;
                        for (std::size_t turn = 0; internal[body.fin(next).edge.index]; ++turn) {
                            if (turn > 100000) throw std::logic_error("unifySameDomain: vertice senza uscita");
                            next = body.fin(body.otherFin(next)).next;
                        }
                        fin = next;
                        if (fin == start) break;
                    }
                    built.loops.push_back(std::move(loop));
                }
        // Una faccia senza edge (sfera o toro intero: loop di un vertice
        // isolato) resta senza loop; Body::build ne rifa' il vertice.
        bool edgeless = true;
        for (FaceId f : members)
            for (LoopId l : body.face(f).loops) edgeless = edgeless && !body.loop(l).first.valid();
        if (!built.loops.empty() || edgeless) {
            lists.faces.push_back(std::move(built));
            if (history) {
                bool modified = members.size() > 1;
                for (FaceId f : members)
                    for (LoopId l : body.face(f).loops)
                        for (FinId fin : body.loopFins(l)) modified = modified || internal[body.fin(fin).edge.index];
                lists.faceSources.push_back(members);
                lists.faceModified.push_back(modified);
            }
        }
    }

    // 3. Edge sulla stessa curva separati da un vertice che non serve piu'.
    std::set<int> seam;
    if (joinSplines==detail::JoinContinuity::Position)
        for (auto e : body.edges()) if (internal[e.index]) {
            seam.insert(body.edgeStart(e).index);
            seam.insert(body.edgeEnd(e).index);
        }
    mergeCollinearEdges(lists, tolerance, joinSplines, seam);

    // Solo gli edge e i vertici rimasti.
    std::vector<int> newEdge(lists.edges.size(), -1), newVertex(lists.vertices.size(), -1);
    std::vector<Body::BuildEdge> edges;
    std::vector<Vec3> vertices;
    for (std::size_t e = 0; e < lists.edges.size(); ++e) {
        if (!lists.alive[e]) continue;
        Body::BuildEdge spec = lists.edges[e];
        for (int *v : {&spec.start, &spec.end}) {
            if (newVertex[*v] < 0) {
                newVertex[*v] = int(vertices.size());
                vertices.push_back(lists.vertices[*v]);
            }
            *v = newVertex[*v];
        }
        newEdge[e] = int(edges.size());
        edges.push_back(spec);
    }
    for (Body::BuildFace &face : lists.faces)
        for (std::vector<Body::BuildFin> &loop : face.loops)
            for (Body::BuildFin &fin : loop) fin.edge = newEdge[fin.edge];
    Body result = body.isSheet() ? Body::buildSheet(vertices, edges, lists.faces) : Body::build(vertices, edges, lists.faces);
    const auto resultVertices = result.vertices();
    for (std::size_t i = 0; i < newVertex.size(); ++i)
        if (newVertex[i] >= 0) result.vertex(resultVertices.at(std::size_t(newVertex[i]))).tolerance = lists.vertexTolerance[i];
    if (!deferTrims) computePCurves(result);
    if (history) {
        BodyHistory declared = makeHistory({&body}, result);
        const auto faces = result.faces();
        if (faces.size() != lists.faceSources.size()) throw std::logic_error("unifySameDomain: mappa delle facce incoerente");
        for (std::size_t i = 0; i < faces.size(); ++i) {
            std::vector<HistoryLink> origins;
            for (FaceId source : lists.faceSources[i])
                origins.push_back({0, EntityKind::Face, source.index, lists.faceModified[i] ? HistoryRelation::Modified : HistoryRelation::Same});
            declared.declareOrigins(EntityKind::Face, faces[i].index, std::move(origins));
        }
        const auto resultEdges = result.edges();
        for (std::size_t i = 0; i < newEdge.size(); ++i) if (newEdge[i] >= 0) {
            std::vector<HistoryLink> origins;
            for (EdgeId source : lists.edgeSources[i]) origins.push_back({0, EntityKind::Edge, source.index,
                lists.edgeModified[i] ? HistoryRelation::Modified : HistoryRelation::Same});
            declared.declareOrigins(EntityKind::Edge, resultEdges.at(std::size_t(newEdge[i])).index, std::move(origins));
        }
        for (std::size_t i = 0; i < newVertex.size(); ++i) if (newVertex[i] >= 0)
            declared.declareOrigins(EntityKind::Vertex, resultVertices.at(std::size_t(newVertex[i])).index,
                {{0, EntityKind::Vertex, lists.vertexSources[i].index, HistoryRelation::Same}});
        *history = std::move(declared);
    }
    return result;
}

Body unifySameDomain(const Body &body, double tolerance, BodyHistory *history) {
    return unifyBody(body, tolerance, history, std::nullopt);
}

static std::optional<Body> unifyCharts(const Body &input, BodyHistory *history, detail::JoinContinuity mode,
                                       bool deferTrims = false, const std::vector<EdgeId> *chain = nullptr) {
    Body charts = input;
    bool any = false;
    for (bool changed = true; changed;) {
        changed = false;
        for (EdgeId e : charts.edges()) {
            cancellationPoint();
            if (charts.isLaminar(e)) continue;
            const Edge &edge = charts.edge(e);
            const FaceId first = charts.finFace(edge.forward), second = charts.finFace(edge.backward);
            const auto a = charts.face(first).surface, b = charts.face(second).surface;
            if (a == b || a->type() != SurfaceType::BSpline || b->type() != SurfaceType::BSpline) continue;
            const auto joined = detail::joinTangentNurbs(static_cast<const BSplineSurface &>(*a), static_cast<const BSplineSurface &>(*b),mode);
            if (!joined || (charts.face(first).sense != joined->reverseNormalA) != (charts.face(second).sense != joined->reverseNormalB)) continue;
            const auto onBoundary = [&](FinId id, const Surface &surface, int axis, double parameter) {
                // La cucitura effettiva deve essere proprio il bordo
                // isoparametrico certificato, non un'altra intersezione
                // fra le stesse superfici. Il limite UV e' solo roundoff.
                auto curve = charts.fin(id).pcurve;
                if (!curve) curve = exactPCurve(surface,edge.curve,edge.range,std::max(linearResolution(),edge.tolerance));
                if (!curve) return false;
                const double roundoff = 128*kMachineEpsilon*std::max(1.0,std::fabs(parameter));
                const auto on = [&](const Vec2 &p) { return std::fabs(p[axis]-parameter)<=roundoff; };
                if (curve->type()==CurveType::Line) return on(curve->point(edge.range.lo)) && on(curve->point(edge.range.hi));
                const auto *spline=dynamic_cast<const BSplineCurve<2>*>(curve.get());
                if (!spline) return false;
                return std::all_of(spline->poles().begin(),spline->poles().end(),on);
            };
            if (!onBoundary(edge.forward,*a,joined->boundaryAxisA,joined->boundaryA)
                || !onBoundary(edge.backward,*b,joined->boundaryAxisB,joined->boundaryB)) continue;
            for (FaceId f : charts.faces()) {
                const bool onA = charts.face(f).surface == a, onB = charts.face(f).surface == b;
                if (!onA && !onB) continue;
                charts.face(f).surface = joined->surface;
                if (onA ? joined->reverseNormalA : joined->reverseNormalB) charts.face(f).sense = !charts.face(f).sense;
                for (LoopId l : charts.face(f).loops) for (FinId fin : charts.loopFins(l)) {
                    charts.fin(fin).pcurve.reset();
                    charts.fin(fin).pcurveTolerance = 0.0;
                }
            }
            changed = any = true;
            break;
        }
    }
    if (!any) return {};
    if (chain) {
        // La selezione deve effettivamente attraversare una cucitura:
        // due carte distinte, composte nello stesso appoggio. Una sola
        // carta toccata non giustifica cancellare la giunzione del fianco.
        std::map<const Surface *, std::set<int>> incident;
        for (EdgeId e : *chain) {
            for (FinId use : {input.edge(e).forward, input.edge(e).backward}) {
                const FaceId f = input.finFace(use);
                if (charts.face(f).surface != input.face(f).surface)
                    incident[charts.face(f).surface.get()].insert(f.index);
            }
        }
        bool crossed = false;
        for (FaceId f : charts.faces()) {
            if (charts.face(f).surface == input.face(f).surface) continue;
            if (incident[charts.face(f).surface.get()].size() > 1) {
                crossed = true;
                continue;
            }
            charts.face(f) = input.face(f);
            for (LoopId l : charts.face(f).loops)
                for (FinId use : charts.loopFins(l)) charts.fin(use) = input.fin(use);
        }
        if (!crossed) return {};
    }
    BodyHistory merged;
    Body result = unifyBody(charts, linearResolution(), history ? &merged : nullptr, mode, deferTrims, chain ? &input : nullptr);
    if (history) {
        BodyHistory atlas = makeHistory({&input}, charts);
        for (FaceId f : charts.faces()) atlas.declareOrigins(EntityKind::Face, f.index,
            {{0, EntityKind::Face, f.index, charts.face(f).surface == input.face(f).surface ? HistoryRelation::Same : HistoryRelation::Modified}});
        for (EdgeId e : charts.edges()) atlas.declareOrigins(EntityKind::Edge, e.index, {{0, EntityKind::Edge, e.index, HistoryRelation::Same}});
        for (VertexId v : charts.vertices()) atlas.declareOrigins(EntityKind::Vertex, v.index, {{0, EntityKind::Vertex, v.index, HistoryRelation::Same}});
        *history = BodyHistory::compose(atlas, merged, 0);
    }
    return result;
}


std::optional<Body> unifyTangentNurbsSupports(const Body &input, BodyHistory *history) {
    return unifyCharts(input,history,detail::JoinContinuity::Tangent);
}

std::optional<Body> detail::blendSupportAtlas(const Body &input, BodyHistory &history,
                                               const std::vector<EdgeId> *chain) {
    return unifyCharts(input, &history, JoinContinuity::Tangent, true, chain);
}

std::optional<Body> detail::draftPositionAtlas(const Body &input, BodyHistory *history) {
    return unifyCharts(input,history,JoinContinuity::Position);
}
}

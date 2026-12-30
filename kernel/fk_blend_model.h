#ifndef FORGECAD_FK_BLEND_MODEL_H
#define FORGECAD_FK_BLEND_MODEL_H

#include <map>
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <vector>

#include "fk_blend.h"
#include "fk_body_check.h"
#include "fk_precision.h"
#include "fk_history.h"
#include "fk_curve_algo.h"
#include "fk_surface_algo.h"
#include "fk_topology.h"

// Interno ai raccordi senza booleane (fk_blend_loop, fk_blend_surface): il
// body come liste modificabili di Body::build, per la chirurgia topologica.
namespace ForgeCad::Kernel::detail {

[[noreturn]] inline void throwBlendIssue(const CheckIssue &issue) {
    const auto message = "blendEdges: raccordo non valido (" + describe(issue.code) + ": " + issue.message + ")";
    if (issue.code == CheckCode::LoopsCross) throw BlendContourError(message);
    throw std::domain_error(message);
}

// Preparare prima tutti gli appoggi della catena. Convertire solo i
// tratti rettilinei tra guide libere cambia i rifili comuni ai giunti.
struct RollingSupport {
    SurfacePtr surface;
    CurvePtr<3> first, second;
    bool sense = true;

    void apply(Body::BuildFace &face, Body::BuildEdge &a, Body::BuildEdge &b) const {
        face.surface=surface;
        face.sense=sense;
        a.curve=first;
        b.curve=second;
    }
};

// Per una sfera a raggio costante il centro percorre l'intersezione
// dei due appoggi traslati. Si usa il parametro della guida originale
// anche per i due contatti, così i tagli a mitra restano invariati.
inline bool rollingSupport(const Face &a, const Face &b, const Edge &guide,
                           double radius, bool convex, RollingSupport &support) {
    auto &first=support.first, &second=support.second;
    const double r = convex ? radius : -radius;
    const auto normal = [](const Face &f) {
        return (f.sense ? 1. : -1.) * static_cast<const Plane &>(*f.surface).frame().zDir();
    };
    if (guide.curve->type()==CurveType::Line && a.surface->type()==SurfaceType::Plane &&
        b.surface->type()==SurfaceType::Plane) {
        const auto &line=static_cast<const Line<3> &>(*guide.curve);
        const Vec3 u=normal(a), v=normal(b), dir=line.direction();
        const double denom=1.+dot(u,v);
        if (denom<=angularResolution() || std::abs(dot(dir,u))>angularResolution() ||
            std::abs(dot(dir,v))>angularResolution()) return false;
        const Vec3 center=line.origin()-(r/denom)*(u+v);
        support.surface=std::make_shared<CylindricalSurface>(Frame3(center,dir,u),radius);
        first=std::make_shared<Line<3>>(center+r*u,dir);
        second=std::make_shared<Line<3>>(center+r*v,dir);
    } else if (guide.curve->type()==CurveType::Circle) {
        const bool flip=a.surface->type()!=SurfaceType::Plane;
        const auto &plane=flip ? b : a, &wall=flip ? a : b;
        if (plane.surface->type()!=SurfaceType::Plane || wall.surface->type()!=SurfaceType::Cylinder) return false;
        const auto &arc=static_cast<const Circle<3> &>(*guide.curve);
        const auto &c=static_cast<const CylindricalSurface &>(*wall.surface);
        const Vec3 z=normal(plane), x=arc.xAxis(), y=arc.yAxis();
        if (norm(cross(z,c.frame().zDir()))>angularResolution() ||
            norm(cross(z,cross(x,y)))>angularResolution() ||
            norm(cross(z,arc.center()-c.frame().origin()))>linearResolution() ||
            std::abs(arc.radius()-c.radius())>linearResolution()) return false;
        const double major=c.radius()-(wall.sense ? r : -r);
        if (major<=linearResolution()) return false;
        const Vec3 center=arc.center()-r*z;
        support.surface=std::make_shared<ToroidalSurface>(Frame3(center,z,x),major,radius);
        (flip ? second : first)=std::make_shared<Circle<3>>(arc.center(),x,y,major);
        (flip ? first : second)=std::make_shared<Circle<3>>(center,x,y,c.radius());
    } else return false;
    support.sense=convex;
    return true;
}

// Identita' topologica nota, usata prima del primo passaggio del raccordo.
inline BodyHistory blendIdentityHistory(const Body &body) {
    BodyHistory history = makeHistory({&body}, body);
    for (FaceId f : body.faces()) history.declareOrigins(EntityKind::Face, f.index, {{0, EntityKind::Face, f.index, HistoryRelation::Same}});
    for (EdgeId e : body.edges()) history.declareOrigins(EntityKind::Edge, e.index, {{0, EntityKind::Edge, e.index, HistoryRelation::Same}});
    for (VertexId v : body.vertices()) history.declareOrigins(EntityKind::Vertex, v.index, {{0, EntityKind::Vertex, v.index, HistoryRelation::Same}});
    return history;
}

// Tutti gli stadi si riferiscono allo stesso ingresso del raccordo. Le
// booleane hanno due slot: qui si ricompongono senza duplicare l'operando.
inline BodyHistory blendBooleanHistory(const Body &input, const Body &result, const BodyHistory &before,
                                       const BodyHistory &tool, const BodyHistory &step) {
    BodyHistory history = makeHistory({&input}, result);
    for (FaceId f : result.faces()) {
        bool complete = step.isDeclared(EntityKind::Face, f.index);
        std::vector<HistoryLink> origins;
        for (const auto &link : step.origins(EntityKind::Face, f.index)) {
            const auto &source = link.operand == 0 ? before : tool;
            complete = complete && source.isDeclared(link.kind, link.index);
            for (auto inner : source.origins(link.kind, link.index)) {
                inner.relation = std::max(inner.relation, link.relation);
                origins.push_back(inner);
            }
        }
        // Un fianco originale rifilato conserva la sua identita'. I bordi
        // degli utensili complanari non lo trasformano in una faccia nuova.
        const bool inherited = std::any_of(origins.begin(), origins.end(), [](const HistoryLink &link) {
            return link.kind == EntityKind::Face && link.relation != HistoryRelation::Generated;
        });
        if (inherited) origins.erase(std::remove_if(origins.begin(), origins.end(), [](const HistoryLink &link) {
            return link.relation == HistoryRelation::Generated;
        }), origins.end());
        if (complete) history.declareOrigins(EntityKind::Face, f.index, std::move(origins));
    }
    return history;
}

// Distanze di uno smusso asimmetrico sulle facce della fin forward e della
// fin backward dell'edge: la faccia di riferimento e' quella con la normale
// uscente piu' vicina a sides.referenceNormal nel punto medio.
inline std::pair<double, double> chamferDistances(const Body &body, EdgeId e, const ChamferSides &sides) {
    const Edge &edge = body.edge(e);
    const double t = 0.5 * (edge.range.lo + edge.range.hi);
    const Vec3 p = edge.curve->point(t);
    auto normalOf = [&](FinId fin) {
        const Face &face = body.face(body.finFace(fin));
        Vec2 uv;
        if (body.fin(fin).pcurve) {
            uv = body.fin(fin).pcurve->point(t);
        } else {
            const SurfaceProjection projection = projectPoint(*face.surface, p);
            uv = Vec2(projection.u, projection.v);
        }
        const Vec3 n = normalAt(*face.surface, uv.x(), uv.y());
        return face.sense ? n : -n;
    };
    const double a = dot(normalOf(edge.forward), sides.referenceNormal), b = dot(normalOf(edge.backward), sides.referenceNormal);
    return a >= b ? std::make_pair(sides.onReference, sides.onOther) : std::make_pair(sides.onOther, sides.onReference);
}

// Modello modificabile del body: le liste di Body::build.
struct BlendModel {
    std::vector<Vec3> points;
    std::vector<double> pointTolerance;
    std::vector<Body::BuildEdge> edges;
    std::vector<bool> edgeAlive;
    std::vector<Body::BuildFace> faces;
    std::map<int, int> vertexIndex, edgeIndex, faceIndex;
    const Body *historyInput = nullptr;
    std::map<int, int> edgeSources; // indice nelle liste -> edge originale, anche dopo semv
    std::map<int, std::vector<HistoryLink>> generatedFaces;

    bool sheet = false;  // lamina: si ricostruisce con Body::buildSheet

    explicit BlendModel(const Body &body, const Body *input = nullptr, const std::map<int, int> &splitSources = {})
        : historyInput(input), sheet(body.isSheet()) {
        for (VertexId v : body.vertices()) {
            vertexIndex[v.index] = int(points.size());
            points.push_back(body.vertex(v).point);
            pointTolerance.push_back(body.vertex(v).tolerance);
        }
        for (EdgeId e : body.edges()) {
            const Edge &edge = body.edge(e);
            edgeIndex[e.index] = int(edges.size());
            if (input) {
                const auto split = splitSources.find(e.index);
                if (split != splitSources.end()) edgeSources[int(edges.size())] = split->second;
                else if (input->contains(e)) edgeSources[int(edges.size())] = e.index;
            }
            edges.push_back({vertexIndex.at(body.edgeStart(e).index), vertexIndex.at(body.edgeEnd(e).index), edge.curve, edge.range, edge.tolerance});
            edgeAlive.push_back(true);
        }
        for (FaceId f : body.faces()) {
            const Face &face = body.face(f);
            faceIndex[f.index] = int(faces.size());
            Body::BuildFace built;
            built.surface = face.surface;
            built.sense = face.sense;
            for (LoopId l : face.loops) {
                std::vector<Body::BuildFin> loop;
                for (FinId fin : body.loopFins(l)) {
                    const Fin &data = body.fin(fin);
                    loop.push_back({edgeIndex.at(data.edge.index), data.sense, data.pcurve, data.pcurveTolerance});
                }
                if (!loop.empty()) built.loops.push_back(std::move(loop));
            }
            faces.push_back(std::move(built));
        }
    }
    void addGeneratedFace(Body::BuildFace face, EntityKind kind, int source) {
        if (historyInput && ((kind == EntityKind::Edge && historyInput->contains(EdgeId(source)))
            || (kind == EntityKind::Vertex && historyInput->contains(VertexId(source)))))
            generatedFaces[int(faces.size())] = {{0, kind, source, HistoryRelation::Generated}};
        faces.push_back(std::move(face));
    }
    int addPoint(const Vec3 &p) {
        points.push_back(p);
        pointTolerance.push_back(0.0);
        return int(points.size()) - 1;
    }
    int addEdge(int start, int end, CurvePtr<3> curve, const Interval &range, double tolerance = 0.0) {
        edges.push_back({start, end, std::move(curve), range, tolerance});
        edgeAlive.push_back(true);
        return int(edges.size()) - 1;
    }
    // Sposta l'estremo `vertex` dell'edge nel punto `point` (nuovo vertice) accorciandone il tratto.
    // Con `extend` un edge rettilineo si puo' anche allungare (un raccordo che
    // finisce in un angolo concavo contro un piano normale al bordo).
    // endWindow ammette anche un prolungamento locale di un arco, gia'
    // delimitato dal chiamante sul solo estremo interessato.
    void moveEnd(int edge, int vertex, int point, bool extend = false, const Interval *endWindow = nullptr) {
        Body::BuildEdge &e = edges[std::size_t(edge)];
        Interval window = e.range;
        if (extend && e.curve->type() == CurveType::Line) {
            const double reach = 2.0 * (e.range.length() + distance(points[std::size_t(point)], e.curve->point(e.range.lo)));
            window = {e.range.lo - reach, e.range.hi + reach};
        }
        if (endWindow) window = *endWindow;
        const double t = projectPoint(*e.curve, points[std::size_t(point)], window).parameter;
        if (extend && (t <= e.range.lo || t >= e.range.hi)) {
            // Allungamento: l'estremo spostato deve restare dalla sua parte.
            if ((e.start == vertex && t < e.range.hi) || (e.end == vertex && t > e.range.lo)) {
                if (e.start == vertex) {
                    e.range.lo = t;
                    e.start = point;
                } else {
                    e.range.hi = t;
                    e.end = point;
                }
                return;
            }
        }
        if (e.start == vertex) {
            if (!(t > e.range.lo && t < e.range.hi))
                throw std::domain_error("blendEdges: raggio troppo grande per lo spigolo vicino " + std::to_string(edge)
                                        + " (parametro " + std::to_string(t) + ", intervallo "
                                        + std::to_string(e.range.lo) + ".." + std::to_string(e.range.hi) + ")");
            e.range.lo = t;
            e.start = point;
        } else if (e.end == vertex) {
            if (!(t > e.range.lo && t < e.range.hi))
                throw std::domain_error("blendEdges: raggio troppo grande per lo spigolo vicino " + std::to_string(edge)
                                        + " (parametro " + std::to_string(t) + ", intervallo "
                                        + std::to_string(e.range.lo) + ".." + std::to_string(e.range.hi) + ")");
            e.range.hi = t;
            e.end = point;
        } else {
            throw std::logic_error("blendEdges: edge senza il vertice");
        }
    }
    // Una cucitura puo' essere suddivisa in piu' edge dopo un'estensione.
    // Attraversa solo vertici di grado due e continuazioni tangenti: non
    // supera angoli o biforcazioni della topologia.
    std::vector<std::pair<int, int>> edgeChain(int edge, int vertex) const {
        std::vector<std::pair<int, int>> chain;
        for (std::size_t guard = 0; guard < edges.size(); ++guard) {
            const auto &e = edges[std::size_t(edge)];
            if (!edgeAlive[std::size_t(edge)] || (e.start != vertex && e.end != vertex)) break;
            chain.push_back({edge, vertex});
            const int far = e.start == vertex ? e.end : e.start;
            int next = -1, count = 0;
            for (std::size_t k = 0; k < edges.size(); ++k) {
                if (!edgeAlive[k] || int(k) == edge) continue;
                if (edges[k].start == far || edges[k].end == far) { next = int(k); ++count; }
            }
            if (count != 1) break;
            const auto &n = edges[std::size_t(next)];
            const auto tangent = [](const Body::BuildEdge &edge, bool end) {
                Vec3 values[2];
                if (end) edge.curve->evaluateLeft(edge.range.hi, 1, values);
                else edge.curve->evaluate(edge.range.lo, 1, values);
                return values[1];
            };
            const Vec3 arriving = (e.end == far ? 1.0 : -1.0) * tangent(e, e.end == far);
            const Vec3 leaving = (n.start == far ? 1.0 : -1.0) * tangent(n, n.end == far);
            if (dot(normalized(arriving), normalized(leaving)) < 1.0 - 1e-6) break;
            if (next == chain.front().first) break;
            edge = next;
            vertex = far;
        }
        return chain;
    }
    Vec3 projectOnEdgeChain(int edge, int vertex, const Vec3 &p) const {
        Vec3 best = p;
        double gap = std::numeric_limits<double>::infinity();
        for (const auto &step : edgeChain(edge, vertex)) {
            const auto &e = edges[std::size_t(step.first)];
            const auto q = projectPoint(*e.curve, p, e.range);
            if (q.distance < gap) { gap = q.distance; best = q.point; }
        }
        return best;
    }
    void moveEndAlongChain(int edge, int vertex, int point, bool extend = false, const Interval *endWindow = nullptr) {
        const auto chain = edgeChain(edge, vertex);
        std::size_t best = 0;
        double gap = std::numeric_limits<double>::infinity();
        for (std::size_t k = 0; k < chain.size(); ++k) {
            const auto &e = edges[std::size_t(chain[k].first)];
            const auto q = projectPoint(*e.curve, points[std::size_t(point)], e.range);
            if (q.parameter > e.range.lo && q.parameter < e.range.hi && q.distance < gap) {
                best = k; gap = q.distance;
            }
        }
        if (best == 0 || gap > std::max(1e-7, pointTolerance[std::size_t(point)])) {
            moveEnd(edge, vertex, point, extend, endWindow);
            return;
        }
        // Verifica e accorcia prima di rimuovere gli edge interamente consumati.
        moveEnd(chain[best].first, chain[best].second, point);
        for (std::size_t k = 0; k < best; ++k) {
            const int consumed = chain[k].first;
            edgeAlive[std::size_t(consumed)] = false;
            for (auto &face : faces) for (auto &loop : face.loops)
                loop.erase(std::remove_if(loop.begin(), loop.end(), [&](const Body::BuildFin &fin) {
                    return fin.edge == consumed;
                }), loop.end());
        }
    }
    // Sostituisce l'edge `from` con `to` (stesso verso) nelle fin della faccia.
    void replaceFin(int face, int from, int to) {
        for (auto &loop : faces[std::size_t(face)].loops)
            for (Body::BuildFin &fin : loop)
                if (fin.edge == from) {
                    fin.edge = to;
                    fin.pcurve = nullptr;
                    fin.pcurveTolerance = 0.0;
                    return;
                }
        throw std::logic_error("blendEdges: fin non trovata");
    }
    // Inserisce nel loop della faccia che passa per `vertex` la fin di `edge`
    // subito dopo la fin che vi arriva.
    void insertFinAfter(int face, int vertex, int edge, bool sense) {
        for (auto &loop : faces[std::size_t(face)].loops)
            for (std::size_t k = 0; k < loop.size(); ++k) {
                const Body::BuildEdge &e = edges[std::size_t(loop[k].edge)];
                const int end = loop[k].sense ? e.end : e.start;
                if (end != vertex) continue;
                loop.insert(loop.begin() + std::ptrdiff_t(k + 1), Body::BuildFin{edge, sense, nullptr, 0.0});
                return;
            }
        throw std::logic_error("blendEdges: vertice non trovato nel loop");
    }
    Body build(BodyHistory *history = nullptr, std::vector<EdgeId> *modelEdges = nullptr) const {
        // Solo i vertici usati, rinumerati.
        std::vector<int> used(points.size(), -1);
        std::vector<Vec3> kept;
        std::vector<double> keptTolerance;
        std::vector<Body::BuildEdge> keptEdges;
        std::vector<int> edgeMap(edges.size(), -1);
        auto point = [&](int index) {
            if (used[std::size_t(index)] < 0) {
                used[std::size_t(index)] = int(kept.size());
                kept.push_back(points[std::size_t(index)]);
                keptTolerance.push_back(pointTolerance[std::size_t(index)]);
            }
            return used[std::size_t(index)];
        };
        std::vector<Body::BuildFace> keptFaces = faces;
        for (Body::BuildFace &face : keptFaces)
            for (auto &loop : face.loops)
                for (Body::BuildFin &fin : loop) {
                    if (edgeMap[std::size_t(fin.edge)] < 0) {
                        Body::BuildEdge e = edges[std::size_t(fin.edge)];
                        e.start = point(e.start);
                        e.end = point(e.end);
                        edgeMap[std::size_t(fin.edge)] = int(keptEdges.size());
                        keptEdges.push_back(e);
                    }
                    fin.edge = edgeMap[std::size_t(fin.edge)];
                }
        Body body = sheet ? Body::buildSheet(kept, keptEdges, keptFaces) : Body::build(kept, keptEdges, keptFaces);
        const std::vector<VertexId> vertices = body.vertices();
        for (VertexId v : vertices)
            for (std::size_t k = 0; k < kept.size(); ++k)
                if (keptTolerance[k] > 0.0 && distance(body.vertex(v).point, kept[k]) == 0.0) body.vertex(v).tolerance = keptTolerance[k];
        if (history && historyInput) {
            BodyHistory declared = makeHistory({historyInput}, body);
            const auto sameEdge = [&](int index, int source) {
                const auto &now = edges.at(std::size_t(index));
                const auto &old = historyInput->edge(EdgeId(source));
                return now.curve == old.curve && now.range.lo == old.range.lo && now.range.hi == old.range.hi
                    && distance(points[std::size_t(now.start)], historyInput->vertex(historyInput->edgeStart(EdgeId(source))).point) == 0.0
                    && distance(points[std::size_t(now.end)], historyInput->vertex(historyInput->edgeEnd(EdgeId(source))).point) == 0.0;
            };
            const auto resultEdges = body.edges();
            for (const auto &[index, source] : edgeSources)
                if (edgeMap.at(std::size_t(index)) >= 0)
                    declared.declareOrigins(EntityKind::Edge, resultEdges.at(std::size_t(edgeMap[std::size_t(index)])).index,
                        {{0, EntityKind::Edge, source, sameEdge(index, source) ? HistoryRelation::Same : HistoryRelation::Modified}});
            const auto resultVertices = body.vertices();
            for (const auto &[source, index] : vertexIndex)
                if (historyInput->contains(VertexId(source)) && used.at(std::size_t(index)) >= 0)
                    declared.declareOrigins(EntityKind::Vertex, resultVertices.at(std::size_t(used[std::size_t(index)])).index,
                        {{0, EntityKind::Vertex, source, HistoryRelation::Same}});
            const auto resultFaces = body.faces();
            for (const auto &[source, index] : faceIndex) {
                const auto &now = faces.at(std::size_t(index));
                const auto &old = historyInput->face(FaceId(source));
                bool same = now.surface == old.surface && now.sense == old.sense && now.loops.size() == old.loops.size();
                for (std::size_t l = 0; same && l < now.loops.size(); ++l) {
                    const auto fins = historyInput->loopFins(old.loops[l]);
                    same = fins.size() == now.loops[l].size();
                    for (std::size_t f = 0; same && f < fins.size(); ++f) {
                        const auto &fin = now.loops[l][f];
                        const auto &previous = historyInput->fin(fins[f]);
                        const auto sourceEdge = edgeSources.find(fin.edge);
                        same = sourceEdge != edgeSources.end() && sourceEdge->second == previous.edge.index
                            && fin.sense == previous.sense && sameEdge(fin.edge, sourceEdge->second);
                    }
                }
                declared.declareOrigins(EntityKind::Face, resultFaces.at(std::size_t(index)).index,
                    {{0, EntityKind::Face, source, same ? HistoryRelation::Same : HistoryRelation::Modified}});
            }
            for (const auto &[index, origins] : generatedFaces)
                declared.declareOrigins(EntityKind::Face, resultFaces.at(std::size_t(index)).index, origins);
            *history = std::move(declared);
        }
        if (modelEdges) {
            const auto resultEdges = body.edges();
            std::vector<EdgeId> mapped(edges.size());
            for (std::size_t i = 0; i < edgeMap.size(); ++i)
                if (edgeMap[i] >= 0) mapped[i] = resultEdges.at(std::size_t(edgeMap[i]));
            *modelEdges = std::move(mapped);
        }
        return body;
    }
};

}

#endif

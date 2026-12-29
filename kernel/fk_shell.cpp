#include "fk_pcurve.h"
#include "fk_blend_model.h"
#include <sstream>
#include "fk_blend_section.h"
#include "fk_draft.h"
#include "fk_draft_triangle.h"
#include "fk_extrude.h"
#include "fk_transform.h"
#include "fk_history_tools.h"
#include "fk_shell.h"
#include "fk_blend.h"
#include "fk_unify.h"
#include "fk_shell_draft.h"

#include "fk_body_check.h"
#include "fk_bspline_surface.h"
#include "fk_nurbs.h"
#include "fk_sheet.h"
#include "fk_classify.h"
#include "fk_mass.h"
#include "fk_primitives.h"
#include <algorithm>
#include <cmath>
#include <exception>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>

#include "fk_boolean.h"
#include "fk_offset.h"
#include "fk_precision.h"
#include "fk_sew_volume.h"
#include "fk_parallel.h"

namespace ForgeCad::Kernel {

namespace {

// Certificato sul dominio UV che contiene tutti i contorni. Un box globale
// del supporto puo' comprendere pezzi estranei alla faccia rifilata.
bool splineAbovePlane(const Body &body, FaceId id, const Vec3 &origin, const Vec3 &normal, double budget) {
    const auto &face = body.face(id);
    const auto &source = static_cast<const BSplineSurface &>(*face.surface);
    Interval u = source.uDomain(), v = source.vDomain();
    const auto include = [&](const Vec2 &uv) {
        u.lo = std::min(u.lo, uv.x()); u.hi = std::max(u.hi, uv.x());
        v.lo = std::min(v.lo, uv.y()); v.hi = std::max(v.hi, uv.y());
    };
    for (LoopId l : face.loops) for (FinId f : body.loopFins(l)) {
        const auto &fin = body.fin(f);
        if (!fin.pcurve) return false;
        const Curve<2> *curve = fin.pcurve.get();
        while (curve->type() == CurveType::Trimmed) curve = static_cast<const TrimmedCurve<2> *>(curve)->basis().get();
        if (curve->type() == CurveType::BSpline) {
            for (const Vec2 &pole : static_cast<const BSplineCurve<2> &>(*curve).poles()) include(pole);
        } else if (curve->type() == CurveType::Line) {
            const auto range = body.edge(fin.edge).range;
            include(curve->point(range.lo)); include(curve->point(range.hi));
        } else return false;
    }
    // Anche piccoli prolungamenti delle SP-curve sono coperti dal certificato.
    const auto surface = extendBSplineSurface(source, u, v);
    bool above = true;
    bool positive[2] = {true, true}, negative[2] = {true, true};
    for (int i = 0; i < surface.uPoleCount(); ++i) for (int j = 0; j < surface.vPoleCount(); ++j) {
        above = above && dot(surface.pole(i, j) - origin, normal) >= -budget;
        for (int direction = 0; direction < 2; ++direction) {
            const int a = i + (direction == 0), b = j + (direction == 1);
            if (a >= surface.uPoleCount() || b >= surface.vPoleCount()) continue;
            const double delta = dot(surface.pole(a, b) - surface.pole(i, j), normal);
            positive[direction] = positive[direction] && delta >= 0.0;
            negative[direction] = negative[direction] && delta <= 0.0;
        }
    }
    if (above) return true;
    // Per un polinomio, quota monotona in una direzione: il minimo sulla
    // faccia cade sul contorno, verificato separatamente dal chiamante.
    return !surface.isRational() && (positive[0] || negative[0] || positive[1] || negative[1]);
}

// Un piano di appoggio delimita tutto il corpo da una parte. Un piano
// interno di un pezzo concavo non deve tagliare altre parti della cavita'.
bool supportingPlane(const Body &body, FaceId id) {
    const auto &face = body.face(id);
    if (face.surface->type() != SurfaceType::Plane || face.loops.size() != 1) return false;
    const auto &plane = static_cast<const Plane &>(*face.surface);
    const Vec3 origin = plane.frame().origin();
    const Vec3 inward = plane.frame().zDir() * (face.sense ? -1.0 : 1.0);
    double budget = linearResolution();
    for (LoopId l : face.loops) for (FinId f : body.loopFins(l))
        budget = std::max(budget, body.edge(body.fin(f).edge).tolerance);
    const auto above = [&](const Box &bounds) {
        for (int k = 0; k < 8; ++k) {
            const Vec3 corner(k & 1 ? bounds.hi.x() : bounds.lo.x(), k & 2 ? bounds.hi.y() : bounds.lo.y(),
                              k & 4 ? bounds.hi.z() : bounds.lo.z());
            if (dot(corner - origin, inward) < -budget) return false;
        }
        return true;
    };
    for (FaceId f : body.faces()) {
        if (above(faceBox(body, f))) continue;
        const auto type = body.face(f).surface->type();
        if (type == SurfaceType::BSpline) {
            if (!splineAbovePlane(body, f, origin, inward, budget)) return false;
        } else if (type != SurfaceType::Plane && type != SurfaceType::Extrusion && type != SurfaceType::Cylinder && type != SurfaceType::Cone) return false;
        // Piani, coni, cilindri ed estrusioni hanno quota affine lungo ogni
        // generatrice: il minimo sulla faccia limitata e' sul suo contorno.
        // I poli Bezier danno il limite nella direzione del piano, senza
        // dipendere dall'orientamento degli assi o da soli campioni.
        for (LoopId l : body.face(f).loops) for (FinId fin : body.loopFins(l)) {
            const auto &edge = body.edge(body.fin(fin).edge);
            for (const auto &piece : rationalBezierPieces(*edge.curve, edge.range))
                for (const Vec3 &pole : piece.poles())
                    if (dot(pole - origin, inward) < -budget) return false;
        }
    }
    return true;
}

// La corrispondenza delle facce dell'offset permette di costruire le due
// pelli senza intersecare di nuovo superfici libere quasi coincidenti.
// Per aperture planari disgiunte si aggiungono i contorni interni come fori;
// annidamento, chiusura, geometria e genealogia vengono verificati qui.
std::optional<Body> nestedShell(const Body &outer, const Body &inner, const std::set<int> &openings, const BodyHistory &inside, double cavity,
                                BodyHistory *history) {
    if (outer.shells().size() != 1 || inner.shells().size() != 1) return {};
    std::map<int, FaceId> caps;
    for (auto f : inner.faces()) {
        const auto &origins = inside.origins(EntityKind::Face, f.index);
        if (origins.size() != 1 || origins.front().kind != EntityKind::Face) return {};
        if (openings.count(origins.front().index)) {
            if (!caps.emplace(origins.front().index, f).second) return {};
        }
    }
    for (int index : openings) {
        if (!caps.count(index) || outer.face(FaceId{index}).surface->type() != SurfaceType::Plane ||
            outer.face(FaceId{index}).loops.size() != 1)
            return {};
        const auto f = caps.at(index);
        if (inner.face(f).loops.size() != 1 || inner.face(f).surface != outer.face(FaceId{index}).surface) return {};
        FaceClassifier classify(outer, FaceId{index}, booleanConnectionTolerance());
        for (auto l : inner.face(f).loops)
            for (auto fid : inner.loopFins(l)) {
                const auto &e = inner.edge(inner.fin(fid).edge);
                for (int k = 0; k <= 16; ++k)
                    if (classify.classify(e.curve->point(e.range.lo + k * e.range.length() / 16.)) != PointLocation::Inside)
                        return {};
            }
    }
    const SolidClassifier classify(outer, booleanConnectionTolerance(), true);
    // Stessi punti di controllo su dati immutabili. Riduzione nell'ordine
    // topologico, per conservare anche il primo errore del percorso seriale.
    const auto innerEdges = inner.edges();
    const auto innerFaces = inner.faces();
    const std::size_t count = innerEdges.size() + innerFaces.size();
    std::vector<unsigned char> accepted(count);
    std::vector<std::exception_ptr> failures(count);
    parallelFor(count, count >= 12 ? std::min(8u, threadCount(0)) : 1, [&](std::size_t i) {
        try {
            if (i < innerEdges.size()) {
                const auto &edge = inner.edge(innerEdges[i]);
                for (int k = 0; k <= 8; ++k)
                    if (classify.classify(edge.curve->point(edge.range.lo + k * edge.range.length() / 8.)) == PointLocation::Outside)
                        return;
            } else {
                Vec3 p;
                if (!faceInteriorPoint(inner, innerFaces[i - innerEdges.size()], p)
                    || classify.classify(p) == PointLocation::Outside) return;
            }
            accepted[i] = 1;
        } catch (const OperationCancelled &) { throw; }
        catch (...) { failures[i] = std::current_exception(); }
    });
    for (std::size_t i = 0; i < count; ++i) {
        if (failures[i]) std::rethrow_exception(failures[i]);
        if (!accepted[i]) return {};
    }
    // Qui serve un controllo di contenimento/segno, non il tensore alla
    // massima precisione. I gusci quasi degeneri usano la quadratura completa.
    double innerVolume = cavity > 0. ? cavity : detail::preliminaryVolume(inner);
    double outerVolume = detail::preliminaryVolume(outer);
    if (!std::isfinite(innerVolume) || !std::isfinite(outerVolume)
        || innerVolume <= 1e-5 * std::fabs(outerVolume)
        || std::fabs(outerVolume - innerVolume) < 1e-5 * std::fabs(outerVolume)) {
        innerVolume = massProperties(inner).volume;
        outerVolume = massProperties(outer).volume;
    }
    if (!std::isfinite(innerVolume) || !std::isfinite(outerVolume) || !(innerVolume > 0.0 && innerVolume < outerVolume))
        return {};
    std::vector<Vec3> points;
    std::vector<double> vertexTolerances;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::vector<std::vector<HistoryLink>> origins;
    std::map<int, int> pointOf[2], edgeOf[2];
    const Body *sources[2] = {&outer, &inner};
    for (int b = 0; b < 2; ++b) {
        const auto &body = *sources[b];
        for (auto v : body.vertices()) {
            pointOf[b][v.index] = int(points.size());
            points.push_back(body.vertex(v).point);
            vertexTolerances.push_back(body.vertex(v).tolerance);
        }
        for (auto e : body.edges()) {
            const auto &x = body.edge(e);
            edgeOf[b][e.index] = int(edges.size());
            edges.push_back(
                {pointOf[b].at(body.edgeStart(e).index), pointOf[b].at(body.edgeEnd(e).index), x.curve, x.range, x.tolerance});
        }
    }
    const auto loopOf = [&](int b, LoopId l, bool reverse) {
        const auto &body = *sources[b];
        std::vector<Body::BuildFin> loop;
        for (auto fid : body.loopFins(l)) {
            const auto &fin = body.fin(fid);
            loop.push_back({edgeOf[b].at(fin.edge.index), fin.sense, fin.pcurve, fin.pcurveTolerance});
        }
        if (reverse) {
            std::reverse(loop.begin(), loop.end());
            for (auto &x : loop)
                x.sense = !x.sense;
        }
        return loop;
    };
    for (auto f : outer.faces()) {
        const auto &x = outer.face(f);
        Body::BuildFace face;
        face.surface = x.surface;
        face.sense = x.sense;
        for (auto l : x.loops)
            face.loops.push_back(loopOf(0, l, false));
        if (openings.count(f.index))
            for (auto l : inner.face(caps.at(f.index)).loops)
                face.loops.push_back(loopOf(1, l, true));
        faces.push_back(std::move(face));
        origins.push_back(
            {{0, EntityKind::Face, f.index, openings.count(f.index) ? HistoryRelation::Modified : HistoryRelation::Same}});
    }
    for (auto f : inner.faces()) {
        const auto &sourceOrigins = inside.origins(EntityKind::Face, f.index);
        if (openings.count(sourceOrigins.front().index)) continue;
        const auto &x = inner.face(f);
        Body::BuildFace face;
        face.surface = x.surface;
        face.sense = !x.sense;
        for (auto l : x.loops)
            face.loops.push_back(loopOf(1, l, true));
        faces.push_back(std::move(face));
        origins.push_back(sourceOrigins);
    }
    auto result = Body::build(points, edges, faces);
    for (auto v : result.vertices())
        result.vertex(v).tolerance = vertexTolerances.at(v.index);
    CheckOptions options;
    options.loopCrossings = true;
    auto issues = checkBody(result, options);
    if (!issues.empty()) return {};
    if (history) {
        *history = makeHistory({&outer}, result);
        auto fs = result.faces();
        for (std::size_t i = 0; i < fs.size(); ++i)
            history->declareOrigins(EntityKind::Face, fs[i].index, origins[i]);
        for (auto e : outer.edges())
            history->declareOrigins(EntityKind::Edge, edgeOf[0].at(e.index),
                                    {{0, EntityKind::Edge, e.index, HistoryRelation::Same}});
        for (auto e : inner.edges())
            if (edgeOf[1].count(e.index) && inside.isDeclared(EntityKind::Edge, e.index))
                history->declareOrigins(EntityKind::Edge, edgeOf[1].at(e.index), inside.origins(EntityKind::Edge, e.index));
        for (auto v : outer.vertices())
            history->declareOrigins(EntityKind::Vertex, pointOf[0].at(v.index),
                                    {{0, EntityKind::Vertex, v.index, HistoryRelation::Same}});
    }
    return result;
}
} // namespace

// Su un prisma sformato con un solo angolo di apertura la traslazione
// del piano neutro di t/sin(a) arretra tutti i fianchi di t. Lo sformo
// ricalcola le quote di scomparsa anche se il primo apice ha già
// spezzato le pareti. Il contorno inferiore deve essere quello neutro.
static std::optional<Body> taperedCavity(const Body &solid, FaceId opening, double t, BodyHistory *history) {
    const auto &top=solid.face(opening);
    if (top.surface->type()!=SurfaceType::Plane || top.loops.size()!=1) return {};
    const auto z=(top.sense ? 1. : -1.)*top.surface->normal(0,0);
    FaceId base;
    double sine=0.;
    double bottom=0.;
    std::set<int> ring;
    bool apex=false;
    const auto tol=linearResolution();
    for (auto id : solid.faces()) {
        if (id==opening) continue;
        const auto &f=solid.face(id);
        if (f.loops.size()!=1) return {};
        const auto &s=*f.surface;
        double rate;
        if (s.type()==SurfaceType::Plane) {
            const auto n=(f.sense ? 1. : -1.)*s.normal(0,0);
            if (norm(n+z)<angularResolution()) {
                if (base.valid()) return {};
                base=id;
                continue;
            }
            rate=-dot(n,z);
        } else if (s.type()==SurfaceType::Cone) {
            const auto &c=static_cast<const ConicalSurface &>(s);
            if (norm(cross(c.frame().zDir(),z))>angularResolution()) return {};
            rate=(f.sense ? 1. : -1.)*dot(z,c.frame().zDir())*std::sin(c.semiAngle());
            if (!f.sense && solid.loopFins(f.loops.front()).size()==3) apex=true;
        } else {
            // Le pezze del fondo devono contrarsi tutte alla stessa quota.
            double r=0.;
            if (s.type()==SurfaceType::Cylinder && f.sense)
                r=static_cast<const CylindricalSurface &>(s).radius();
            else if (s.type()==SurfaceType::Torus && f.sense)
                r=static_cast<const ToroidalSurface &>(s).minorRadius();
            else r=detail::circularBlendRadius(solid,f,t);
            if (!(r>tol && r<=t+tol) || (bottom && std::abs(r-bottom)>tol) ||
                solid.loopFins(f.loops.front()).size()!=4) return {};
            ring.insert(id.index);
            bottom=r;
            continue;
        }
        if (rate<=angularResolution() || (sine>0. && std::abs(rate-sine)>angularResolution())) return {};
        sine=rate;
    }
    if (!apex || !base.valid() || sine>=1.) return {};
    const auto &plane=static_cast<const Plane &>(*solid.face(base).surface).frame();
    const Frame3 frame(plane.origin(),z,plane.xDir());
    const double height=dot(top.surface->point(0,0)-frame.origin(),z);
    if (height<=t+tol) return {};
    const auto xy=[&](Vec3 p) {
        const auto q=frame.toLocal(p);
        return Vec2(q.x(),q.y());
    };
    ProfileRegion profile;
    const auto fins=solid.loopFins(solid.face(base).loops.front());
    for (auto it=fins.rbegin();it!=fins.rend();++it) {
        const auto fin=*it;
        if (bottom>0.) {
            const auto across=solid.otherFin(fin);
            if (!across.valid() || !ring.erase(solid.finFace(across).index)) return {};
            const auto side=solid.otherFin(solid.fin(solid.fin(across).next).next);
            if (!side.valid()) return {};
            const auto parent=solid.finFace(side);
            const auto &surface=*solid.face(parent).surface;
            // Prolungare le due generatrici incidenti fino al piano di
            // appoggio. Restano fissati sia il verso sia le origini.
            const auto foot=[&](FinId id) -> std::optional<Vec2> {
                const auto *line=dynamic_cast<const Line<3>*>(solid.edge(solid.fin(id).edge).curve.get());
                if (!line || std::abs(dot(z,line->direction()))<=angularResolution()) return {};
                return xy(line->origin()+line->direction()*(dot(z,frame.origin()-line->origin())/dot(z,line->direction())));
            };
            const auto p=foot(solid.fin(side).previous), q=foot(solid.fin(side).next);
            if (!p || !q || distance(*p,*q)<=tol) return {};
            if (surface.type()==SurfaceType::Plane)
                profile.outer.segments.push_back({std::make_shared<Line<2>>(*p,*q-*p),{0.,distance(*p,*q)},parent.index});
            else if (surface.type()==SurfaceType::Cone) {
                const auto &c=static_cast<const ConicalSurface &>(surface);
                const auto center=xy(c.frame().origin()), x=normalized(*p-center);
                const double r=distance(*p,center);
                if (std::abs(r-distance(*q,center))>tol) return {};
                Vec2 y(-x.y(),x.x());
                if (dot(y,*q-center)<0.) y=-y;
                const auto extent=std::atan2(dot(y,*q-center),dot(x,*q-center));
                if (!(extent>0. && extent<kPi)) return {};
                profile.outer.segments.push_back({std::make_shared<Circle<2>>(center,x,y,r),{0.,extent},parent.index});
            } else return {};
            continue;
        }
        const auto &e=solid.edge(solid.fin(fin).edge);
        const auto p=xy(solid.vertex(solid.finEnd(fin)).point), q=xy(solid.vertex(solid.finStart(fin)).point);
        const int parent=solid.finFace(solid.otherFin(fin)).index;
        if (e.curve->type()==CurveType::Line)
            profile.outer.segments.push_back({std::make_shared<Line<2>>(p,q-p),{0.,distance(p,q)},parent});
        else if (e.curve->type()==CurveType::Circle && e.range.length()<kPi) {
            const auto &c=static_cast<const Circle<3> &>(*e.curve);
            const auto center=xy(c.center()), x=normalized(p-center);
            Vec2 y(-x.y(),x.x());
            if (dot(y,q-center)<0.) y=-y;
            profile.outer.segments.push_back({std::make_shared<Circle<2>>(center,x,y,c.radius()),{0.,e.range.length()},parent});
        } else return {};
    }
    // Escludere altri tagli o cambi di sezione prima di traslare il
    // piano neutro. Ricostruire il corpo di partenza e confrontare anche
    // le posizioni dei vertici, indipendentemente dal loro ordine.
    const auto prism=makeExtrusion(frame,profile,height);
    if (!ring.empty()) return {};
    auto reference=draftFaces(prism,draftSideFaces(prism,z),frame.origin(),z,-std::asin(sine));
    if (bottom>0.) {
        EdgeId seed;
        for (auto f:reference.faces()) {
            const auto &face=reference.face(f);
            if (face.surface->type()!=SurfaceType::Plane ||
                norm((face.sense ? 1.:-1.)*face.surface->normal(0,0)+z)>angularResolution()) continue;
            if (seed.valid() || face.loops.size()!=1) return {};
            for (auto id:reference.loopFins(face.loops.front()))
                if (reference.edge(reference.fin(id).edge).curve->type()==CurveType::Line)
                    seed=reference.fin(id).edge;
        }
        if (!seed.valid()) return {};
        // Solo una controprova sul solido esterno, prima di traslare
        // il neutro. Nessun riferimento deriva dal modello di verifica.
        reference=blendEdges(reference,{seed},bottom,false);
    }
    if (reference.faces().size()!=solid.faces().size() || reference.edges().size()!=solid.edges().size() ||
        reference.vertices().size()!=solid.vertices().size()) return {};
    auto vertices=reference.vertices();
    for (auto v : solid.vertices()) {
        auto it=std::find_if(vertices.begin(),vertices.end(),[&](VertexId u) {
            return distance(reference.vertex(u).point,solid.vertex(v).point)<=tol;
        });
        if (it==vertices.end()) return {};
        vertices.erase(it);
    }
    const auto original=massProperties(solid), computed=massProperties(reference);
    if (std::abs(original.volume-computed.volume)>tol*original.area ||
        std::abs(original.area-computed.area)>tol*std::sqrt(original.area)) return {};
    ExtrusionProvenance provenance;
    auto blank=makeExtrusion(Frame3(frame.origin()+t*z,z,frame.xDir()),profile,height-t,&provenance);
    auto links=makeHistory({&solid},blank);
    for (const auto &f : provenance.faces) {
        const int parent=f.role==ExtrusionFaceRole::Start ? base.index :
                         f.role==ExtrusionFaceRole::End ? opening.index : f.source;
        links.declareOrigins(EntityKind::Face,f.face.index,{{0,EntityKind::Face,parent,HistoryRelation::Modified}});
    }
    BodyHistory stage;
    auto cavity=draftFaces(blank,draftSideFaces(blank,z),frame.origin()+(t/sine)*z,z,-std::asin(sine),&stage);
    if (cavity.shells().size()!=1 || cavity.isSheet() || !checkBody(cavity,{true,true,true}).empty()) return {};
    auto inside=detail::transportHistory(stage,{&links});
    auto outer=detail::indexHistory(solid,solid,HistoryRelation::Same);
    BodyHistory cut;
    auto result=booleanOperation(solid,cavity,BooleanOperation::Subtract,{},&cut);
    if (result.shells().size()!=1 || result.isSheet() || !checkBody(result,{true,true,true}).empty()) return {};
    const double residual=original.volume-massProperties(cavity).volume;
    if (!(residual>0.) || std::abs(massProperties(result).volume-residual)>tol*original.area) return {};
    if (history) *history=detail::transportHistory(cut,{&outer,&inside});
    return result;
}

// Se l'apertura è tangente al raccordo convesso, il cilindro interno
// di raggio r-t manca il piano di apertura di t. Prolungare il fianco
// interno fino al piano. La sottrazione lo rifila sul raccordo esterno.
static bool roundedOpening(const Body &solid, const Face &face, const std::set<int> &openings) {
    if (openings.empty() || !face.sense || face.loops.size()!=1 ||
        face.surface->type()!=SurfaceType::Cylinder) return false;
    const auto &c = static_cast<const CylindricalSurface &>(*face.surface);
    const auto axis = c.frame().zDir();
    int rails=0, open=0;
    for (auto fin : solid.loopFins(face.loops.front())) {
        const auto other = solid.otherFin(fin);
        if (!other.valid()) return false;
        const auto id = solid.finFace(other);
        const auto &adj = solid.face(id);
        const auto &edge = solid.edge(solid.fin(fin).edge);
        if (adj.surface->type()!=SurfaceType::Plane || !edge.curve || edge.curve->type()!=CurveType::Line) continue;
        const auto &p = static_cast<const Plane &>(*adj.surface).frame();
        const auto n = p.zDir()*(adj.sense ? 1. : -1.);
        const auto base = c.frame().origin()+c.radius()*n;
        if (std::abs(dot(n,axis))>angularResolution() ||
            std::abs(dot(p.origin()-base,n))>linearResolution() ||
            norm(cross(edge.curve->point(edge.range.lo)-base,axis))>linearResolution() ||
            norm(cross(edge.curve->point(edge.range.hi)-base,axis))>linearResolution()) continue;
        ++rails;
        if (openings.count(id.index)) ++open;
    }
    return rails==2 && open==1;
}

// Anche sulla cavità il bordo cono-cilindro può cambiare arresto.
// Con soli supporti analitici regolari costruire gli offset esatti
// prima del rifilo per usare la stessa intersezione dello sformo.
static std::optional<OffsetResult> mixedCavity(const Body &solid, const std::vector<FaceOffset> &offsets) {
    bool mixed = false;
    for (auto e : solid.edges()) {
        const auto &edge = solid.edge(e);
        if (!edge.forward.valid() || !edge.backward.valid()) return {};
        auto a=solid.face(solid.finFace(edge.forward)).surface->type();
        auto b=solid.face(solid.finFace(edge.backward)).surface->type();
        if (a==SurfaceType::Cylinder) std::swap(a,b);
        if (a==SurfaceType::Cone && b==SurfaceType::Cylinder) { mixed=true; break; }
    }
    if (!mixed) return {};
    auto targets=offsets;
    for (auto &spec : targets) {
        const auto &face = solid.face(spec.face);
        const auto &s = *face.surface;
        if (s.type()!=SurfaceType::Plane && s.type()!=SurfaceType::Cone && s.type()!=SurfaceType::Cylinder)
            return {};
        if (spec.distance==0. || spec.collapse) continue;
        if (s.type()==SurfaceType::Cone && face.sense && spec.distance<0.) {
            const auto &c=static_cast<const ConicalSurface &>(s);
            const auto &basis=c.frame();
            const auto axis=basis.zDir();
            const double a=c.semiAngle(), slope=std::tan(a);
            const double r=c.referenceRadius()+spec.distance/std::cos(a);
            // Se il piano di appoggio più largo è già oltre l'apice
            // interno, il raccordo scompare in tutta la cavità.
            for (const auto &other : offsets) {
                const auto &base=solid.face(other.face);
                if (base.surface->type()!=SurfaceType::Plane || other.collapse) continue;
                const auto &plane=static_cast<const Plane &>(*base.surface).frame();
                const auto n=(base.sense ? 1. : -1.)*plane.zDir();
                if (norm(cross(n,axis))>angularResolution() || dot(n,axis)*slope<=0.) continue;
                const double h=dot(plane.origin()+other.distance*n-basis.origin(),axis);
                if (r+h*slope < -linearResolution() && supportingPlane(solid,other.face)) {
                    spec.collapse=true;
                    break;
                }
            }
            if (spec.collapse) continue;
            // Il riferimento neutro può essere esterno al tronco.
            // Riparametrizzare sullo stesso asse, sulla falda positiva.
            if (c.referenceRadius()+spec.distance*std::cos(a)<0.) {
                double h=0.;
                for (auto loop : face.loops) for (auto fin : solid.loopFins(loop)) {
                    const auto p=solid.vertex(solid.finStart(fin)).point;
                    const double level=dot(p-basis.origin(),axis);
                    if (level*slope>h*slope) h=level;
                }
                if (r+h*slope<=linearResolution())
                    throw std::domain_error("guscio: lo spessore esaurisce il raccordo conico prima dell'appoggio");
                spec.replacement=std::make_shared<ConicalSurface>(
                    Frame3(basis.origin()+h*axis,axis,basis.xDir()),a,r+h*slope);
                spec.distance=0.;
                continue;
            }
        }
        spec.replacement=offsetSurface(s,face.sense ? spec.distance : -spec.distance,
                                       s.uDomain(),s.vDomain(),linearResolution());
        spec.distance=0.;
    }
    return offsetJoinedFaces(solid,targets,linearResolution());
}

static std::vector<FaceOffset> cavityOffsets(const Body &solid, const std::set<int> &openings,
                                             double thickness, bool retryReference=false) {
    // La cavita' conserva i supporti dell'esterno. Le facce dell'apertura
    // restano alla quota originale; le altre si spostano verso l'interno.
    // I raccordi analitici il cui raggio residuo e' nullo entro la risoluzione
    // si contraggono: i supporti adiacenti si prolungano fino a intersecarsi.
    std::vector<FaceOffset> offsets;
    for (FaceId f : solid.faces()) {
        const auto &face = solid.face(f);
        const auto &surface = *face.surface;
        const bool opening = openings.count(f.index) != 0;
        double radius = 0.0;
        if (surface.type() == SurfaceType::Cylinder) radius = static_cast<const CylindricalSurface &>(surface).radius();
        else if (surface.type() == SurfaceType::Sphere) radius = static_cast<const SphericalSurface &>(surface).radius();
        else if (surface.type() == SurfaceType::Torus) radius = static_cast<const ToroidalSurface &>(surface).minorRadius();
        else if (surface.type() == SurfaceType::Cone && face.loops.size()==1 && face.sense && !opening) {
            // La sezione trasversa del cono arretra di t / cos(a).
            // Quando una sezione si annulla, il rifilo ricostruisce
            // il tratto residuo fra il piano di estremita' e l'apice.
            const auto &cone = static_cast<const ConicalSurface &>(surface);
            const auto &axis = cone.frame().zDir();
            double minRadius = std::numeric_limits<double>::infinity();
            int rails = 0, caps = 0, vanished = 0;
            bool throughBase = false;
            bool planar = true;
            for (auto fin : solid.loopFins(face.loops.front())) {
                const auto other = solid.otherFin(fin);
                if (!other.valid()) { planar=false; break; }
                const auto id = solid.finFace(other);
                const auto &adj = solid.face(id);
                // Se anche il raccordo trasversale scompare, il suo bordo
                // comune col cono non è un vincolo della cavità residua.
                if (adj.sense && !openings.count(id.index) && adj.surface->type()==SurfaceType::Cylinder &&
                    (static_cast<const CylindricalSurface &>(*adj.surface).radius()-thickness<=linearResolution() ||
                     roundedOpening(solid,adj,openings))) {
                    ++vanished;
                    continue;
                }
                FaceId cap=id;
                // Il fondo può terminare su un toro o una pezza circolare. Se il
                // tubo scompare, il vincolo assiale è il piano della base
                // opposto al cono, non il bordo alla quota del contatto.
                if (!openings.count(id.index) && (detail::circularBlendRadius(solid,adj,thickness)>0. ||
                    (adj.sense && adj.surface->type()==SurfaceType::Torus &&
                    static_cast<const ToroidalSurface &>(*adj.surface).minorRadius()-thickness<=linearResolution() &&
                    adj.loops.size()==1 && solid.loopFins(adj.loops.front()).size()==4))) {
                    const auto across=solid.otherFin(solid.fin(solid.fin(other).next).next);
                    if (!across.valid()) { planar=false; break; }
                    cap=solid.finFace(across);
                    throughBase = true;
                }
                const auto &base=solid.face(cap);
                if (base.surface->type()!=SurfaceType::Plane) { planar=false; break; }
                const auto &plane = static_cast<const Plane &>(*base.surface).frame();
                const auto n = (base.sense ? 1. : -1.) * plane.zDir();
                if (norm(cross(n,axis))>angularResolution()) {
                    if (cap!=id) { planar=false; break; }
                    ++rails;
                    continue;
                }
                const double shift = openings.count(cap.index) ? 0. : -thickness;
                const double h = dot(plane.origin()+shift*n-cone.frame().origin(),axis);
                minRadius = std::min(minRadius, cone.referenceRadius()*std::cos(cone.semiAngle()) +
                                                h*std::sin(cone.semiAngle()));
                ++caps;
            }
            // Il riferimento neutro del cono può essere esterno al
            // tronco. In quel caso riaprire la generatrice sul tratto
            // positivo anche se entrambe le basi sono superstiti.
            const bool rebase = (throughBase || retryReference) && cone.referenceRadius()<thickness*std::cos(cone.semiAngle());
            if (planar && rails==2 && ((caps==0 && vanished==1) || caps==1 ||
                                       (caps==2 && (minRadius<=thickness || rebase))))
                radius = thickness;
        }
        const bool collapse = !opening && face.sense && radius > 0.0 &&
            (radius - thickness <= linearResolution() || roundedOpening(solid, face, openings));
        offsets.push_back({f, opening ? 0.0 : -thickness, collapse || (!opening && detail::circularBlendRadius(solid, face, thickness)>0.)});
    }
    return offsets;
}

// Uno sformo con più apici divide tutte le pareti a ogni cambio di
// sezione. La contrazione ha bisogno dell'intera generatrice. Fondere
// le fasce adiacenti solo per calcolare l'offset della cavità.
static std::optional<OffsetResult> continuousCavity(const Body &solid, const std::set<int> &openings, double thickness) {
    bool split=false;
    for (auto e:solid.edges()) {
        const auto &edge=solid.edge(e);
        if (!edge.forward.valid() || !edge.backward.valid()) return {};
        const auto &a=solid.face(solid.finFace(edge.forward)), &b=solid.face(solid.finFace(edge.backward));
        if (a.surface->type()==SurfaceType::Cone && b.surface->type()==SurfaceType::Cone && a.sense==b.sense) {
            split=true;
            break;
        }
    }
    if (!split) return {};
    BodyHistory merge;
    auto united=unifySameDomain(solid,linearResolution(),&merge);
    if (united.faces().size()>=solid.faces().size() || united.isSheet() ||
        united.shells().size()!=solid.shells().size() || !checkBody(united,{true,true,true}).empty()) return {};
    std::set<int> lids, seen;
    bool joinedCone=false;
    for (auto f:united.faces()) {
        const auto &links=merge.origins(EntityKind::Face,f.index);
        if (links.empty()) return {};
        const bool open=openings.count(links.front().index);
        for (auto link:links) {
            if (link.kind!=EntityKind::Face || link.operand!=0 || bool(openings.count(link.index))!=open) return {};
            seen.insert(link.index);
        }
        if (open) lids.insert(f.index);
        else if (links.size()>1 && united.face(f).surface->type()==SurfaceType::Cone) joinedCone=true;
    }
    if (!joinedCone || seen.size()!=solid.faces().size()) return {};
    const auto offsets=cavityOffsets(united,lids,thickness,true);
    auto result=detail::offsetShellFaces(united,offsets,linearResolution());
    result.history=detail::transportHistory(result.history,{&merge});
    return result;
}

// Un foro che intacca solo uno spigolo ha due archi fra gli
// stessi vertici. Se il cilindro interno raggiunge un terzo piano,
// la vecchia incidenza non vale più. Ricomponi la retta dei due
// piani, poi sottrai alla cavità il cilindro allargato.
static std::optional<Body> notchCavity(const Body &solid, const std::set<int> &openings, double thickness,
                                       BodyHistory *history) {
    if (solid.shells().size() != 1 || solid.isSheet() || !(thickness > 0.))
        return {};
    for (auto hole : solid.faces()) {
        const auto &face = solid.face(hole);
        const auto *cylinder = dynamic_cast<const CylindricalSurface *>(face.surface.get());
        if (!cylinder || face.sense || openings.count(hole.index) || face.loops.size() != 1)
            continue;
        const auto arcs = solid.loopFins(face.loops.front());
        if (arcs.size() != 2)
            continue;
        const auto a = solid.otherFin(arcs[0]), b = solid.otherFin(arcs[1]);
        if (!a.valid() || !b.valid())
            continue;
        const auto left = solid.fin(a).previous, right = solid.fin(a).next;
        if (solid.otherFin(left) != solid.fin(b).next || solid.otherFin(right) != solid.fin(b).previous)
            continue;
        const auto f1 = solid.finFace(a), f2 = solid.finFace(b);
        if (f1 == f2 || openings.count(f1.index) || openings.count(f2.index) ||
            solid.face(f1).surface->type() != SurfaceType::Plane || solid.face(f2).surface->type() != SurfaceType::Plane ||
            solid.edge(solid.fin(left).edge).curve->type() != CurveType::Line ||
            solid.edge(solid.fin(right).edge).curve->type() != CurveType::Line)
            continue;
        const auto u = solid.finStart(left), v = solid.finEnd(right);
        const Vec3 start = solid.vertex(u).point, segment = solid.vertex(v).point - start;
        if (norm(segment) <= linearResolution())
            continue;
        const Vec3 dir = normalized(segment);
        const auto along = [&](VertexId id) { return dot(solid.vertex(id).point - start, dir); };
        if (!(0 < along(solid.finStart(a)) && along(solid.finStart(a)) < along(solid.finEnd(a)) &&
              along(solid.finEnd(a)) < norm(segment)))
            continue;
        detail::BlendModel model(solid, &solid);
        int rail = model.addEdge(model.vertexIndex.at(u.index), model.vertexIndex.at(v.index),
                                 std::make_shared<Line<3>>(start, dir), {0., norm(segment)});
        int replaced = 0;
        for (auto adjacent : {a, b}) {
            auto &target = model.faces[model.faceIndex.at(solid.finFace(adjacent).index)];
            for (auto &loop : target.loops) {
                const int mid = model.edgeIndex.at(solid.fin(adjacent).edge.index);
                auto here = std::find_if(loop.begin(), loop.end(), [&](const auto &fin) { return fin.edge == mid; });
                if (here == loop.end() || loop.size() < 5)
                    continue;
                std::rotate(loop.begin(), here == loop.begin() ? loop.end() - 1 : here - 1, loop.end());
                loop.erase(loop.begin(), loop.begin() + 2);
                loop.front() = {rail, adjacent == a, nullptr, 0.};
                ++replaced;
            }
        }
        if (replaced != 2)
            continue;
        int removed = model.faceIndex.at(hole.index);
        model.faces.erase(model.faces.begin() + removed);
        model.faceIndex.erase(hole.index);
        for (auto &[id, index] : model.faceIndex)
            if (index > removed)
                --index;
        BodyHistory restored;
        auto healed = model.build(&restored);
        if (computePCurves(healed) != 0 || !checkBody(healed, {true, true, true}).empty())
            return {};
        std::set<int> mapped;
        for (int id : openings)
            mapped.insert(healed.faces().at(model.faceIndex.at(id)).index);
        const auto &frame = cylinder->frame();
        Box box;
        for (auto f : healed.faces())
            box.add(faceBox(healed, f));
        const double reach = box.diagonal() + distance(frame.origin(), start);
        auto tool = [&](double radius) {
            return makeCylinder(Frame3(frame.origin() - reach * frame.zDir(), frame.zDir(), frame.xDir()), radius,
                                2. * reach);
        };
        BooleanOptions options;
        options.tolerance = linearResolution();
        const auto replay = booleanOperation(healed, tool(cylinder->radius()), BooleanOperation::Subtract, options);
        const auto original = massProperties(solid);
        if (replay.faces().size() != solid.faces().size() ||
            std::abs(massProperties(replay).volume - original.volume) > linearResolution() * original.area)
            return {};
        const auto offsets = cavityOffsets(healed, mapped, thickness);
        auto offset = detail::offsetShellFaces(healed, offsets, linearResolution());
        BodyHistory sewn, clip, cut;
        auto inner = sewSheets({&offset.body}, linearResolution(), true, &sewn);
        if (!inner.solid || !checkBody(inner.body, {true, true, true}).empty())
            return {};
        auto enlarged = tool(cylinder->radius() + thickness);
        auto cavity = booleanOperation(inner.body, enlarged, BooleanOperation::Subtract, options, &clip);
        if (cavity.isSheet() || !checkBody(cavity, {true, true, true}).empty())
            return {};
        // Il cilindro non deve intaccare un'altra parte della cavità.
        // Richiedi una sola pezza e la discendenza di entrambi gli appoggi.
        auto offsetNames = detail::transportHistory(offset.history, {&restored});
        auto names = detail::transportHistory(sewn, {&offsetNames});
        auto bore = detail::generatedFaces(solid, enlarged, {{0, EntityKind::Face, hole.index, HistoryRelation::Modified}});
        auto inside = detail::transportHistory(clip, {&names, &bore});
        FaceId patch;
        for (auto f : cavity.faces())
            for (auto origin : clip.origins(EntityKind::Face, f.index))
                if (origin.operand == 1) {
                    if (patch.valid() || cavity.face(f).surface->type() != SurfaceType::Cylinder)
                        return {};
                    patch = f;
                }
        if (!patch.valid() || cavity.face(patch).loops.size() != 1)
            return {};
        std::set<int> supports;
        for (auto fin : cavity.loopFins(cavity.face(patch).loops.front())) {
            const auto across = cavity.finFace(cavity.otherFin(fin));
            for (auto origin : inside.origins(EntityKind::Face, across.index))
                if (origin.kind == EntityKind::Face)
                    supports.insert(origin.index);
        }
        if (!supports.count(f1.index) || !supports.count(f2.index))
            return {};
        auto result = booleanOperation(solid, cavity, BooleanOperation::Subtract, options, &cut);
        if (result.shells().size() != (openings.empty() ? 2u : 1u) || result.isSheet() ||
            !checkBody(result, {true, true, true}).empty())
            return {};
        const double residual = original.volume - massProperties(cavity).volume;
        if (!(residual > 0.) || std::abs(massProperties(result).volume - residual) > linearResolution() * original.area)
            return {};
        if (history) {
            auto outer = detail::indexHistory(solid, solid, HistoryRelation::Same);
            *history = detail::transportHistory(cut, {&outer, &inside});
        }
        return result;
    }
    return {};
}

static Body shellBodyUnchecked(const Body &solid, const std::vector<FaceId> &removed, double thickness, BodyHistory *history) {
    if (history) *history = {};
    if (solid.isSheet() || solid.faces().empty()) throw std::domain_error("guscio: serve un solido");
    if (!(thickness > linearResolution()) || !std::isfinite(thickness))
        throw std::domain_error("guscio: lo spessore deve essere positivo e finito");
    std::set<int> openings;
    for (FaceId f : removed) {
        if (!solid.contains(f)) throw std::invalid_argument("guscio: faccia dell'apertura assente");
        openings.insert(f.index);
    }
    if (openings.size() == solid.faces().size()) throw std::domain_error("guscio: non resta nessuna faccia");

    auto offsets=cavityOffsets(solid,openings,thickness);
    bool freeform = false, tolerant = false, survivingSpline = false;
    for (const auto &spec : offsets) {
        if (solid.face(spec.face).surface->type() == SurfaceType::BSpline) {
            freeform = true;
            survivingSpline |= !spec.collapse;
        }
    }
    for (EdgeId e : solid.edges())
        tolerant = tolerant || solid.edge(e).tolerance > linearResolution();
    // L'apertura planare permette di comporre i gusci usando la storia
    // dell'offset anche con bordi esatti. nestedShell controlla i contorni,
    // il contenimento e il volume prima di rinunciare alla sottrazione.
    const bool nested = freeform && solid.shells().size() == 1 && (!survivingSpline || tolerant || !openings.empty());
    // Nel guscio chiuso il vincolo del fondo si applica dopo le giunzioni
    // delle pareti, con un taglio piano: evita una rifilatura mal condizionata
    // simultanea di tre supporti quasi tangenti.
    FaceId temporaryCap;
    if (nested && survivingSpline && openings.empty())
        for (FaceId f : solid.faces())
            if (supportingPlane(solid, f)) {
                const auto &face = solid.face(f);
                // Un piano tangente perde il contatto quando si sposta
                // solo il raccordo. Non usarlo come chiusura temporanea.
                bool tangent = false;
                for (auto fin : solid.loopFins(face.loops.front())) {
                    const auto other = solid.otherFin(fin);
                    if (!other.valid()) continue;
                    const auto &use = solid.fin(other);
                    const auto &adj = solid.face(solid.finFace(other));
                    if (!use.pcurve) continue;
                    const auto range = solid.edge(use.edge).range;
                    const auto uv = use.pcurve->point((range.lo+range.hi)*.5);
                    if (norm(cross(adj.surface->normal(uv.x(),uv.y()),face.surface->normal(0,0))) <= angularResolution())
                        tangent = true;
                }
                if (tangent) continue;
                temporaryCap = f;
                break;
            }
    if (temporaryCap.valid())
        for (auto &spec : offsets)
            if (spec.face == temporaryCap) spec.distance = 0;
    // All'apice del cono non esiste una normale unica da traslare.
    // Se il raccordo resta attivo occorre rifilare i supporti spostati.
    bool singular=false, concaveTip=false;
    for (const auto &spec : offsets) {
        const auto &face=solid.face(spec.face);
        if (spec.collapse || spec.distance==0. || face.surface->type()!=SurfaceType::Cone) continue;
        const auto &c=static_cast<const ConicalSurface &>(*face.surface);
        if (std::abs(std::sin(c.semiAngle()))<=angularResolution()) continue;
        const auto tip=c.apex();
        for (auto loop : face.loops) for (auto fin : solid.loopFins(loop))
            if (distance(solid.vertex(solid.finStart(fin)).point,tip)<=linearResolution()) {
                singular=true;
                concaveTip |= !face.sense;
            }
    }
    OffsetResult offset;
    if (singular) {
        if (removed.size()==1)
            if (auto result=taperedCavity(solid,removed.front(),thickness,history)) return *result;
        auto candidate=mixedCavity(solid,offsets);
        if (!candidate && !concaveTip && !temporaryCap.valid())
            candidate=continuousCavity(solid,openings,thickness);
        if (!candidate && concaveTip)
            throw std::domain_error("guscio: il raccordo conico concavo termina lungo la parete, prolungamento oltre l'apice non supportato");
        if (!candidate) throw std::domain_error("guscio: impossibile rifilare il raccordo all'apice con lo spessore richiesto");
        offset=std::move(*candidate);
    } else try {
        offset=detail::offsetShellFaces(solid, offsets, linearResolution());
    } catch (const std::domain_error &) {
        if (removed.size()==1)
            if (auto result=taperedCavity(solid,removed.front(),thickness,history)) return *result;
        auto candidate=mixedCavity(solid,offsets);
        if (!candidate && !temporaryCap.valid())
            candidate=continuousCavity(solid,openings,thickness);
        // Se il riferimento di un cono è fuori dal tronco, un raggio
        // negativo in quel piano non esclude un tratto regolare.
        if (!candidate && !temporaryCap.valid()) {
            const auto retry=cavityOffsets(solid,openings,thickness,true);
            for (std::size_t i=0;i<retry.size();++i)
                if (retry[i].collapse && !offsets[i].collapse) {
                    candidate=detail::offsetShellFaces(solid,retry,linearResolution());
                    break;
                }
        }
        if (!candidate) throw;
        offset=std::move(*candidate);
    }
    BodyHistory sewn;
    double volume = 0.;
    auto inner = nested && !temporaryCap.valid()
        ? detail::sewCavity(offset.body, booleanConnectionTolerance(), sewn, volume)
        : sewSheets({&offset.body}, booleanConnectionTolerance(), true, &sewn);
    if (!inner.solid) throw std::domain_error("guscio: la superficie interna non si chiude");
    auto insideDirect = detail::transportHistory(sewn, {&offset.history});
    if (temporaryCap.valid()) {
        const auto &face = solid.face(temporaryCap);
        const auto &plane = static_cast<const Plane &>(*face.surface);
        const Vec3 inward = plane.frame().zDir() * (face.sense ? -1.0 : 1.0);
        const Frame3 frame(plane.frame().origin() + thickness * inward, inward, plane.frame().xDir());
        Box bounds;
        for (auto f : inner.body.faces())
            bounds.add(faceBox(inner.body, f));
        Box local;
        for (int i = 0; i < 8; ++i)
            local.add(frame.toLocal(Vec3(i & 1 ? bounds.hi.x() : bounds.lo.x(), i & 2 ? bounds.hi.y() : bounds.lo.y(),
                                         i & 4 ? bounds.hi.z() : bounds.lo.z())));
        // Gli altri cinque lati del parallelepipedo restano oltre i box
        // delle facce. Solo il piano a quota spessore puo' rifilare la cavita'.
        const double margin = std::max(1., .01 * bounds.diagonal());
        const Frame3 boxFrame(frame.toGlobal(Vec3(local.lo.x() - margin, local.lo.y() - margin, 0)), frame.zDir(), frame.xDir());
        const auto tool = makeBox(boxFrame, local.hi.x() - local.lo.x() + 2 * margin, local.hi.y() - local.lo.y() + 2 * margin,
                                  local.hi.z() + margin);
        BodyHistory cutHistory;
        // Il taglio deve rispettare la precisione dell'offset (1e-7 mm),
        // distinta dal budget predefinito di connessione delle booleane.
        BooleanOptions clipOptions;
        clipOptions.tolerance = linearResolution();
        auto clipped = booleanOperation(inner.body, tool, BooleanOperation::Intersect, clipOptions, &cutHistory);
        auto toolHistory =
            detail::generatedFaces(solid, tool, {{0, EntityKind::Face, temporaryCap.index, HistoryRelation::Modified}});
        insideDirect = detail::transportHistory(cutHistory, {&insideDirect, &toolHistory});
        inner.body = std::move(clipped);
    }
    if (nested)
        if (auto result = nestedShell(solid, inner.body, openings, insideDirect, volume, history)) return *result;
    BodyHistory cut;
    auto result = booleanOperation(solid, inner.body, BooleanOperation::Subtract, {}, history ? &cut : nullptr);
    if (history) {
        auto original = detail::indexHistory(solid, solid, HistoryRelation::Same);
        *history = detail::transportHistory(cut, {&original, &insideDirect});
    }
    return result;
}

// Un generatore rifilato vicino all'apice può rispettare la distanza
// lineare ma perdere la tangenza. La condizione sui due supporti
// distingue un piano tangente da una sezione intenzionalmente secante.
static bool lostConeTangency(const Body &shell) {
    for (auto id:shell.faces()) {
        const auto &face=shell.face(id);
        const auto *cone=dynamic_cast<const ConicalSurface *>(face.surface.get());
        if (!cone || face.sense) continue;
        const double a=cone->semiAngle();
        const auto &frame=cone->frame();
        for (auto loop:face.loops) for (auto fin:shell.loopFins(loop)) {
            const auto &use=shell.fin(fin);
            const auto &edge=shell.edge(use.edge);
            const auto other=shell.otherFin(fin);
            if (!other.valid() || !use.pcurve || !edge.curve || edge.curve->type()!=CurveType::Line) continue;
            const auto &adj=shell.face(shell.finFace(other));
            const auto *plane=dynamic_cast<const Plane *>(adj.surface.get());
            if (!plane) continue;
            const Vec3 n=(adj.sense==face.sense ? 1. : -1.)*plane->frame().zDir();
            if (std::abs(dot(n,frame.zDir())+std::sin(a))>angularResolution() ||
                std::abs(dot(n,plane->frame().origin()-frame.origin())-cone->referenceRadius()*std::cos(a))>linearResolution())
                continue;
            const auto uv=use.pcurve->point(edge.range.lo+.5*edge.range.length());
            if (distance(cone->normal(uv.x(),uv.y()),n)>linearResolution()) return true;
        }
    }
    return false;
}

// Un arco meridiano approssimato entro la risoluzione lineare può
// perdere la tangenza quando il raggio minore residuo è molto piccolo.
// Confrontare lo scarto delle normali a 1 mm dal punto comune.
static bool lostMeridianTangency(const Body &shell) {
    for (auto id : shell.faces()) {
        const auto &face = shell.face(id);
        if (face.sense || !face.surface || face.surface->type()!=SurfaceType::Torus) continue;
        const auto &torus = static_cast<const ToroidalSurface &>(*face.surface);
        for (auto loop : face.loops) for (auto use : shell.loopFins(loop)) {
            const auto &edge = shell.edge(shell.fin(use).edge);
            if (!edge.curve || edge.curve->type()!=CurveType::BSpline) continue;
            const auto other = shell.otherFin(use);
            if (!other.valid()) continue;
            const auto &adj = shell.face(shell.finFace(other));
            if (adj.sense || !adj.surface || adj.surface->type()!=SurfaceType::Cylinder ||
                !shell.fin(use).pcurve || !shell.fin(other).pcurve) continue;
            const auto &cylinder = static_cast<const CylindricalSurface &>(*adj.surface);
            const auto axis = cylinder.frame().zDir();
            if (std::abs(torus.minorRadius()-cylinder.radius())>linearResolution() ||
                std::abs(dot(axis,torus.frame().zDir()))>angularResolution() ||
                std::abs(norm(cross(cylinder.frame().origin()-torus.frame().origin(),axis))-torus.majorRadius())
                    >linearResolution()) continue;
            for (int i=1;i<16;++i) {
                const double t = edge.range.lo+edge.range.length()*i/16.;
                const auto p = shell.fin(use).pcurve->point(t), q = shell.fin(other).pcurve->point(t);
                if (distance(torus.normal(p.x(),p.y()),cylinder.normal(q.x(),q.y()))>linearResolution()) return true;
            }
        }
    }
    return false;
}

// Un risalto chiuso ha una circonferenza sul fondo pieno e l'altra
// come contorno interno del piano di parete. Misurare le quote lungo
// la normale uscente della parete, dal piano originale verso il risalto.
static std::string closedBoss(const Body &b,const std::vector<FaceId> &removed,double t) {
    for(auto id:b.faces()) {
        const auto &face=b.face(id);
        if(!face.sense || face.loops.size()!=2 || std::find(removed.begin(),removed.end(),id)!=removed.end()) continue;
        const auto *cylinder=dynamic_cast<const CylindricalSurface*>(face.surface.get());
        const auto *cone=dynamic_cast<const ConicalSurface*>(face.surface.get());
        if(!cylinder&&!cone)continue;
        const auto &axis=cylinder?cylinder->frame():cone->frame();
        FaceId cap,base;
        for(auto loop:face.loops){
            const auto fins=b.loopFins(loop);
            if(fins.size()!=1) continue;
            const auto other=b.otherFin(fins.front());
            if(!other.valid())continue;
            const auto adj=b.finFace(other);
            const auto &p=b.face(adj);
            if(p.surface->type()!=SurfaceType::Plane||std::find(removed.begin(),removed.end(),adj)!=removed.end())continue;
            if(norm(cross(p.surface->normal(0,0),axis.zDir()))>angularResolution())continue;
            if(p.loops.front()==b.fin(other).loop)cap=adj;
            else base=adj;
        }
        if(!cap.valid()||!base.valid())continue;
        const auto n=(b.face(base).sense?1.:-1.)*b.face(base).surface->normal(0,0);
        const auto p=b.face(base).surface->point(0,0);
        const double h=dot(b.face(cap).surface->point(0,0)-p,n);
        if(!(h>linearResolution()))continue;
        const double slope=cone?std::tan(cone->semiAngle()):0.;
        const double m=slope*dot(axis.zDir(),n);
        const double r=cylinder?cylinder->radius():cone->referenceRadius()+slope*dot(p-axis.origin(),axis.zDir());
        const double intercept=r-t*std::hypot(1.,m);
        const double lo=-t, hi=h-t;
        if(intercept+m*lo>0.)continue;
        std::ostringstream text;
        text.precision(10);
        if(m>0. && intercept+m*hi>0.)
            text<<"guscio: la cavità del risalto si chiude a quota "<<-intercept/m<<" mm e rimarrebbe isolata";
        else if(intercept+m*hi<=0.)
            text<<"guscio: la cavità del risalto è chiusa su tutto il tratto da quota "<<lo<<" a "<<hi<<" mm";
        else continue;
        text<<" (zero sul piano di attacco, verso positivo verso il fondo del risalto)";
        return text.str();
    }
    return {};
}

Body shellBody(const Body &solid, const std::vector<FaceId> &removed, double thickness, BodyHistory *history) {
    if (history) *history = {};
    BodyHistory raw;
    if (const auto *model = detail::RigidModel::of(solid)) {
        auto result = shellBody(*model->local, removed, thickness, history ? &raw : nullptr);
        return model->place(solid, result, history, raw);
    }
    // Su un profilo estruso i due contorni devono restare paralleli.
    // Se i raccordi longitudinali sono tolleranti, calcolare la cavità
    // nel riferimento del piano aperto, senza alterare la geometria.
    if (removed.size() == 1 && solid.contains(removed.front()) && !solid.isSheet() &&
        solid.face(removed.front()).surface->type() == SurfaceType::Plane) {
        const auto &cap = static_cast<const Plane &>(*solid.face(removed.front()).surface).frame();
        bool tolerant = false, rounded = false, prism = true;
        for (auto id : solid.edges()) tolerant |= solid.edge(id).tolerance > linearResolution();
        if (tolerant) {
            Box bounds;
            for (auto v : solid.vertices()) bounds.add(solid.vertex(v).point);
            for (auto f : solid.faces()) {
                const auto &surface = *solid.face(f).surface;
                if (surface.type() == SurfaceType::Cylinder) {
                    const auto &axis = static_cast<const CylindricalSurface &>(surface).frame().zDir();
                    if (norm(cross(axis,cap.zDir())) > angularResolution()) prism = false;
                    rounded = true;
                } else if (surface.type() == SurfaceType::Plane) {
                    const auto n = surface.normal(0,0);
                    if (norm(cross(n,cap.zDir())) > angularResolution() &&
                        std::abs(dot(n,cap.zDir())) > angularResolution()) prism = false;
                } else prism = false;
                if (!prism) break;
            }
            if (prism && rounded && !bounds.isEmpty() && norm(bounds.lo)>32.*std::max(1.,bounds.diagonal())) {
                try {
                    const auto frame = Transform3::fromFrame(cap);
                    auto local = detail::workingBody(solid,frame.inverted());
                    BodyHistory step;
                    const auto cavity = shellBodyUnchecked(local,removed,thickness,history ? &step : nullptr);
                    auto world = detail::workingBody(cavity,frame,&local,&solid);
                    if (!world.isSheet() && checkBody(world,{true,true,true}).empty()) {
                        if (history) *history = std::move(step);
                        return world;
                    }
                } catch (const std::domain_error &) {}
            }
        }
    }
    // Il grado è solo un prefiltro. draftedShell verifica incidenze,
    // supporti, poli e pesi prima di usare la parallela razionale.
    // Evitare che il fit generico di una superficie libera sostituisca
    // un canale per cui esiste una costruzione esatta.
    for (auto id : solid.faces()) {
        const auto *patch = dynamic_cast<const BSplineSurface *>(solid.face(id).surface.get());
        if (!patch || patch->uDegree() != 2 || patch->uPoleCount() != 3 ||
            patch->vPoleCount() != patch->vDegree() + 1) continue;
        const int degree = patch->vDegree();
        if (degree != detail::polarChannelDegree && degree != detail::hermiteChannelDegree &&
            degree != detail::triangleChannelDegree) continue;
        // La posa della rete è conservata anche dopo la rilettura.
        // Ricostruire gli appoggi nel riferimento della pezza prima
        // di confrontare i coefficienti omogenei.
        std::optional<Body> exact;
        if (patch->basis()) {
            const auto pose = Transform3::translation(patch->placement().translationPart());
            const auto local = detail::workingBody(solid,pose.inverted());
            auto inside = detail::draftedShell(local,removed,thickness,history ? &raw : nullptr);
            if (inside) exact = detail::workingBody(*inside,pose,&local,&solid);
        } else {
            exact = detail::draftedShell(solid,removed,thickness,history ? &raw : nullptr);
        }
        if (exact && (removed.empty() || !lostConeTangency(*exact)) &&
            !exact->isSheet() && checkBody(*exact, {true,true,true}).empty()) {
            if (history) *history = std::move(raw);
            return std::move(*exact);
        }
        break;
    }
    Body result;
    try {
        result = shellBodyUnchecked(solid, removed, thickness, history ? &raw : nullptr);
    } catch (const std::domain_error &) {
        auto rebuilt = detail::draftedShell(solid, removed, thickness, history ? &raw : nullptr);
        if (rebuilt) result = std::move(*rebuilt);
        else {
            // Su piccoli raggi residui la sottrazione di coordinate a metri
            // dall'origine può dominare il fit UV. Riprovare sugli stessi
            // supporti in coordinate locali, poi ricontrollare nel mondo.
            const BSplineSurface *placed=nullptr;
            for (auto f : solid.faces()) {
                const auto *patch=dynamic_cast<const BSplineSurface *>(solid.face(f).surface.get());
                if (patch && patch->basis()) { placed=patch; break; }
            }
            if (!placed) {
                const auto message=closedBoss(solid,removed,thickness);
                if (!message.empty()) throw std::domain_error(message);
                throw;
            }
            const auto &frame=placed->placement();
            const Vec3 x=frame.applyToVector({1,0,0}), y=frame.applyToVector({0,1,0});
            if (dot(cross(x,y),frame.applyToVector({0,0,1}))<=0.) throw;
            Body local;
            try { local=detail::workingBody(solid,frame.inverted()); }
            catch (const std::invalid_argument &) { throw std::domain_error("guscio: riferimento della superficie non rigido"); }
            auto inside=shellBodyUnchecked(local,removed,thickness,history ? &raw : nullptr);
            result=detail::workingBody(inside,frame,&local,&solid);
        }
    }
    if ((removed.empty() && lostMeridianTangency(result)) ||
        (removed.size()==1 && lostConeTangency(result))) {
        BodyHistory corrected;
        if (auto rebuilt = detail::draftedShell(solid, removed, thickness, history ? &corrected : nullptr)) {
            if (removed.empty() || !lostConeTangency(*rebuilt)) {
                result = std::move(*rebuilt);
                raw = std::move(corrected);
            }
        }
    }
    if (!result.isSheet()) {
        const auto issues = checkBody(result, {true, true, true});
        if (!issues.empty() && issues.front().code==CheckCode::LoopsCross) {
            std::set<int> open;
            for (auto id : removed) open.insert(id.index);
            try {
                if (auto alternative=notchCavity(solid,open,thickness,history)) return *alternative;
            } catch (const std::domain_error &) {
                // In assenza di una ricostruzione verificata conserva
                // il punto d'incrocio della costruzione iniziale.
            }
        }
        if (!issues.empty()) throw std::domain_error("svuotamento: " + issues.front().message);
    }
    if (history) *history = std::move(raw);
    return result;
}


} // namespace ForgeCad::Kernel

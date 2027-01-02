#include "cad_thread.h"
#include "cad_element_names.h"
#include "cad_datum.h"
#include "cad_kernel.h"
#include "cad_sketch_refs.h"
#include "cad_snap.h"
#include "cad_topology_ref.h"
#include "fk_body_check.h"
#include "fk_boolean.h"
#include "fk_revolve.h"
#include "fk_history_tools.h"
#include "fk_primitives.h"
#include "fk_bspline_surface.h"
#include "fk_cancel.h"
#include "fk_classify.h"
#include "fk_hermite.h"
#include "fk_pcurve.h"
#include "fk_surface_algo.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace ForgeCad {

ThreadPilot threadPilot(double nominal, double pitch, int grade) {
    // ISO 965-1:2013, tabella 2. TD1 in micrometri, zero = grado non definito.
    struct Row { double pitch; int tolerance[5]; };
    static constexpr Row table[] = {
        {0.2,{38,0,0,0,0}}, {0.25,{45,56,0,0,0}}, {0.3,{53,67,85,0,0}},
        {0.35,{63,80,100,0,0}}, {0.4,{71,90,112,0,0}}, {0.45,{80,100,125,0,0}},
        {0.5,{90,112,140,180,0}}, {0.6,{100,125,160,200,0}}, {0.7,{112,140,180,224,0}},
        {0.75,{118,150,190,236,0}}, {0.8,{125,160,200,250,315}}, {1,{150,190,236,300,375}},
        {1.25,{170,212,265,335,425}}, {1.5,{190,236,300,375,475}}, {1.75,{212,265,335,425,530}},
        {2,{236,300,375,475,600}}, {2.5,{280,355,450,560,710}}, {3,{315,400,500,630,800}},
        {3.5,{355,450,560,710,900}}, {4,{375,475,600,750,950}}, {4.5,{425,530,670,850,1060}},
        {5,{450,560,710,900,1120}}, {5.5,{475,600,750,950,1180}}, {6,{500,630,800,1000,1250}}
    };
    if (grade < 4 || grade > 8 || !std::isfinite(nominal) || !std::isfinite(pitch)) return {};
    for (const Row &row : table) {
        if (std::abs(pitch - row.pitch) > 1e-10) continue;
        const int width = row.tolerance[grade - 4];
        // H: scostamento inferiore nullo. Centro campo come obiettivo CAD.
        const double lo = std::round(1000 * (nominal - 5 * std::sqrt(3.) / 8 * pitch)) / 1000;
        if (!width || !(lo > 0)) return {};
        return {lo + width / 2000., lo, lo + width / 1000.};
    }
    return {};
}

namespace {
using namespace Kernel;
using Contour = std::vector<Body::BuildFin>;

// Il numero di riga puo' cambiare dopo una cancellazione. Non sostituire
// un tratto mancante con quello che ne ha occupato l'indice.
bool findSource(const SketchObject &sketch, ConstraintRef &ref, quint64 id) {
    if (ref.kind != 0 && ref.kind != 1) return false;
    const auto &ids = ref.kind == 0 ? sketch.segmentSources : sketch.curveSources;
    const int count = ref.kind == 0 ? sketch.segments.size() : sketch.curves.size();
    if (ref.element >= 0 && ref.element < count && ids.id(ref.element) == id) return true;
    for (int i = 0; i < count; ++i)
        if (ids.id(i) == id) { ref.element = i; return true; }
    return false;
}

QString resolveCenter(ThreadCenter &center, int owner, const QVector<SketchObject> &sketches,
                      const QVector<ExtrusionObject> &bodies) {
    auto &ref = center.source;
    if (ref.kind == -1) return {};
    ref.index = sketchReferenceSourceIndex(ref, sketches, bodies);
    if (ref.index < 0) return QStringLiteral("sorgente mancante");
    Vec3 point;
    if (ref.kind == 6 || ref.kind == 7) {
        const auto &sketch = sketches.at(ref.index);
        if (!sketch.supportError.isEmpty()) return sketch.supportError;
        if (!sketch.referenceError.isEmpty()) return sketch.referenceError;
        if (sketch.datumPlane >= owner || !findSource(sketch,ref.element,center.firstId))
            return QStringLiteral("entità dello schizzo non disponibile");
        if (ref.kind == 7) {
            QPointF q;
            if (center.second.kind >= 0) {
                if (!findSource(sketch,center.second,center.secondId) || center.second == ref.element)
                    return QStringLiteral("seconda entità dell’intersezione mancante");
                // Solo la coppia originale. Per le curve con più soluzioni
                // il centro precedente distingue il ramo scelto.
                SketchObject pair;
                for (const auto &key : {ref.element,center.second}) {
                    if (key.kind == 0) pair.segments.append(sketch.segments.at(key.element));
                    else pair.curves.append(sketch.curves.at(key.element));
                }
                const auto seed = worldToSketch(Vec3(ref.point.x,ref.point.y,ref.point.z),sketch);
                const auto hit = snapIntersection(seed,pair,{},std::numeric_limits<double>::max());
                if (!hit.found) return QStringLiteral("le due entità non si intersecano più");
                q = hit.point;
            } else {
                if (ref.element.kind != 0) return QStringLiteral("punto medio non valido");
                const auto &line = sketch.segments.at(ref.element.element);
                q = (line.first+line.second)*.5;
            }
            point = sketchToWorld(q,sketch);
        }
    } else if (ref.kind != 10) return QStringLiteral("riferimento non valido");
    if (ref.kind == 6 || ref.kind == 10) {
        QString error;
        ResolvedRef resolved;
        if (!resolveGeometryRef(ref,owner,sketches,bodies,resolved,&error,GeometryRefTopology::RequireName)
            || !resolved.hasPoint) return error.isEmpty() ? QStringLiteral("punto mancante") : error;
        point = resolved.point;
    }
    ref.point.x = point.x(); ref.point.y = point.y(); ref.point.z = point.z();
    return {};
}

void reverseContour(Contour &loop) {
    std::reverse(loop.begin(), loop.end());
    for (auto &fin : loop) fin.sense = !fin.sense;
}

struct End {
    Vec3 center;
    FaceId cap;
    LoopId loop;
    double tip = 0; // semiangolo in radianti, zero per un piano
};

// Una punta di trapano chiude il foro in un solo vertice. Non confonderla
// con una svasatura, un raccordo o la parete di un secondo foro.
double blindTip(const Body &body, FaceId cap, const Vec3 &center, const Vec3 &intoTip, double radius) {
    const auto &face = body.face(cap);
    if (face.sense || face.loops.size() != 1 || face.surface->type() != SurfaceType::Cone) return 0;
    const auto &cone = static_cast<const ConicalSurface&>(*face.surface);
    const double angle = std::abs(cone.semiAngle());
    if (norm(cross(cone.frame().zDir(),intoTip)) > angularResolution()
        || distance(cone.apex(),center + radius/std::tan(angle)*intoTip) > linearResolution()) return 0;
    return angle;
}

// Le scatole includono anche ampie zone esterne ai contorni. Copri ogni
// tratto del volume da liberare con una sfera circoscritta, suddividendolo
// se necessario. Un esito incerto non autorizza mai il taglio locale.
bool clearSpan(const Body &body, FaceId f, const Vec3 &a, const Vec3 &b, double ra, double rb, int &budget) {
    if (--budget < 0) return false;
    const auto &surface = *body.face(f).surface;
    const auto mid = (a+b)*.5;
    const double half = distance(a,b)*.5;
    const double margin = booleanConnectionTolerance();
    const double limit = std::hypot(half,std::max(ra,rb)) + margin;
    SurfaceProjection projection;
    if (!projectPointWithin(surface,mid,limit,projection)) return true;
    double d = projection.distance;
    // Su piano, cilindro e sfera il minimo interno è la proiezione
    // ortogonale. Se cade fuori dalla faccia il minimo è sul bordo.
    if (classifyPointOnFace(body,f,projection.point,margin) == PointLocation::Outside) {
        // Su tori, coni e spline può esistere un secondo minimo
        // interno al rifilo. Non sostituirlo con la distanza dai bordi.
        if (surface.type() != SurfaceType::Plane && surface.type() != SurfaceType::Cylinder
            && surface.type() != SurfaceType::Sphere) return false;
        d = distanceToFaceBoundary(body,f,mid);
        if (d > limit) return true;
    }
    const double r = (ra+rb)*.5;
    if (half <= margin || d <= r+margin) return false;
    return clearSpan(body,f,a,mid,ra,r,budget) && clearSpan(body,f,mid,b,r,rb,budget);
}

// Il medesimo ingombro della verifica rapida, incluse le due eventuali
// punte. La sezione della booleana conserva la provenienza delle facce.
bool clearBySection(const Body &body, const HelixBase &base, double outer, double before, double after,
                    const std::vector<FaceId> &uncertain) {
    std::vector<Vec2> profile{{0,-before}};
    if (before) profile.push_back({base.radius,0});
    profile.push_back({outer,0});
    profile.push_back({outer,base.length});
    if (after) profile.push_back({base.radius,base.length});
    profile.push_back({0,base.length+after});
    ProfileRegion region;
    for (std::size_t i=0; i<profile.size(); ++i) {
        const auto d = profile[(i+1)%profile.size()]-profile[i];
        if (norm(d)>0.) region.outer.segments.push_back({std::make_shared<Line<2>>(profile[i],d),{0,norm(d)}});
    }
    const auto tool = makeRevolution(Frame3(base.origin,base.axis,base.xRef),region);
    for (const auto &hit : bodySectionCurvesWithOrigins(body,tool))
        if (std::find(uncertain.begin(),uncertain.end(),hit.firstFace) != uncertain.end()) return false;
    // Anche una faccia interamente contenuta non genera curve di sezione.
    const SolidClassifier classify(tool,booleanConnectionTolerance());
    for (auto face : uncertain) {
        Vec3 point;
        if (!faceInteriorPoint(body,face,point) || classify.classify(point) != PointLocation::Outside) return false;
    }
    return true;
}

bool clearEnvelope(const Body &body, FaceId side, HelixBase base, double outer, const End ends[2]) {
    const auto bore = base;
    std::vector<FaceId> uncertain;
    const auto axis = base.axis;
    const double margin = booleanConnectionTolerance();
    const auto start = base.origin, endPoint = start+base.length*axis;
    // La punta ha raggio decrescente. Un cilindro a diametro nominale fino
    // all'apice darebbe falsi contatti con la parete di fondo.
    const double before = ends[0].tip ? base.radius/std::tan(ends[0].tip) : 0;
    const double after = ends[1].tip ? base.radius/std::tan(ends[1].tip) : 0;
    base.origin = start - before*axis;
    base.length += before+after;
    Box bounds;
    for (int i = 0; i < 3; ++i) {
        const double a = base.origin[i], b = a + base.length * axis[i];
        const double extent = outer * std::sqrt(std::max(0., 1 - axis[i] * axis[i])) + margin;
        bounds.lo[i] = std::min(a,b) - extent;
        bounds.hi[i] = std::max(a,b) + extent;
    }
    for (auto f : body.faceIds()) {
        if (f == side || f == ends[0].cap || f == ends[1].cap) continue;
        const auto &s = *body.face(f).surface;
        if (s.type() == SurfaceType::Plane) {
            // Il box del bordo circolare di una lamatura puo' estendersi
            // oltre il piano. Proietta invece l'intero cilindro sulla normale.
            const auto &plane = static_cast<const Plane&>(s).frame();
            const Vec3 n = plane.zDir();
            const double start = dot(base.origin - plane.origin(), n);
            const double end = start + base.length * dot(axis,n);
            const double extent = outer * norm(cross(axis,n)) + margin;
            if (std::min(start,end) > extent || std::max(start,end) < -extent) continue;
        }
        if (s.type() == SurfaceType::Cylinder) {
            const auto &c = static_cast<const CylindricalSurface&>(s);
            const auto delta = c.frame().origin() - base.origin;
            // Distanza fra gli assi alle due estremita': per convessita'
            // il massimo nel tratto non supera quello dei due estremi.
            const auto other = c.frame().zDir();
            const auto d0 = cross(delta,other), d1 = cross(delta - base.length*axis,other);
            if (c.radius() > outer + std::max(norm(d0), norm(d1)) + margin) continue;
            const auto diff = d1 - d0;
            const double u = dot(diff,diff) > 0 ? std::clamp(-dot(d0,diff)/dot(diff,diff),0.,1.) : 0.;
            if (norm(d0+u*diff) > outer + c.radius() + margin) continue;
        }
        if (!bounds.overlaps(faceBox(body,f))) continue;
        const bool simple = s.type() == SurfaceType::Plane || s.type() == SurfaceType::Cylinder
                         || s.type() == SurfaceType::Sphere;
        const bool projectable = simple || s.type() == SurfaceType::Torus || s.type() == SurfaceType::Cone
                               || s.type() == SurfaceType::BSpline;
        int budget = 128;
        if (projectable && clearSpan(body,f,start,endPoint,outer,outer,budget)
            && (!before || clearSpan(body,f,base.origin,start,0,base.radius,budget))
            && (!after || clearSpan(body,f,endPoint,endPoint+after*axis,base.radius,0,budget))) continue;
        if (simple && budget >= 0) return false;
        uncertain.push_back(f);
    }
    return uncertain.empty() || clearBySection(body,bore,outer,before,after,uncertain);
}

// Anche più archi possono delimitare un unico imbocco. Tutti devono
// appartenere allo stesso anello della faccia adiacente, senza diramazioni.
bool threadEnds(const Body &body, FaceId side, End ends[2]) {
    const auto &face = body.face(side);
    if (face.loops.size() != 2 || face.surface->type() != SurfaceType::Cylinder) return false;
    const auto &cylinder = static_cast<const CylindricalSurface&>(*face.surface);
    const auto axis = cylinder.frame().zDir();
    const double tol = linearResolution();
    for (int k = 0; k < 2; ++k) {
        const auto fins = body.loopFins(face.loops[k]);
        if (fins.empty()) return false;
        auto &end = ends[k];
        double travel = 0;
        for (auto fin : fins) {
            const auto &use = body.fin(fin);
            const auto &edge = body.edge(use.edge);
            const auto *curve = edge.curve.get();
            while (curve->type() == CurveType::Trimmed)
                curve = static_cast<const TrimmedCurve<3>&>(*curve).basis().get();
            if (curve->type() != CurveType::Circle) return false;
            const auto &circle = static_cast<const Circle<3>&>(*curve);
            const auto normal = cross(circle.xAxis(),circle.yAxis());
            if (norm(cross(axis,normal)) > angularResolution()
                || std::abs(circle.radius()-cylinder.radius()) > tol) return false;
            const auto mate = body.otherFin(fin);
            if (!mate.valid()) return false;
            if (fin == fins.front()) {
                end.center = circle.center();
                end.loop = body.fin(mate).loop;
                end.cap = body.finFace(mate);
                if (end.cap == side || body.loopFins(end.loop).size() != fins.size()
                    || norm(cross(end.center-cylinder.frame().origin(),axis)) > tol) return false;
            } else if (body.fin(mate).loop != end.loop || distance(end.center,circle.center()) > tol) return false;
            travel += (use.sense == (dot(axis,normal)>0) ? 1 : -1)*edge.range.length();
        }
        if (std::abs(std::abs(travel)-kTwoPi)*cylinder.radius() > tol) return false;
    }
    if (ends[0].cap == ends[1].cap) return false;
    if (dot(ends[1].center-ends[0].center,axis) < 0) std::swap(ends[0],ends[1]);
    for (int k = 0; k < 2; ++k) {
        auto &end = ends[k];
        const auto &surface = *body.face(end.cap).surface;
        if (surface.type() == SurfaceType::Plane) {
            if (norm(cross(axis,static_cast<const Plane&>(surface).frame().zDir())) > angularResolution()) return false;
        } else {
            if (face.sense) return false;
            end.tip = blindTip(body,end.cap,end.center,k ? axis : -axis,cylinder.radius());
            if (!end.tip) return false;
        }
    }
    return true;
}

// Gli indici di costruzione sono gli indici finali di Body::build.
// Conserva le origini esplicite anche per le entita' che cambiano indice.
struct Splice {
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::vector<HistoryLink> origins[3];
    HistoryLink generated;
    DeclaredAliases labels;
    bool thinWall = false;
    void warn(QString *notice) const {
        if (notice && thinWall)
            *notice = QStringLiteral("Parete sottile. Verifica lo spazio intorno al filetto entro un quarto di passo.");
    }
    std::map<int,int> originalFaces;

    int vertex(const Vec3 &p) {
        points.push_back(p);
        return int(points.size()) - 1;
    }
    int edge(int a, int b, CurvePtr<3> curve, Interval range) {
        edges.push_back({a, b, std::move(curve), range});
        return int(edges.size()) - 1;
    }

    bool copy(const Body &body, FaceId side, const End ends[2], int caps[2]) {
        generated = {0, EntityKind::Face, side.index, HistoryRelation::Generated};
        std::map<int,int> vertices, originalEdges;
        for (auto e : body.edgeIds()) {
            const auto &data = body.edge(e);
            if (side.valid() && (body.finFace(data.forward) == side || body.finFace(data.backward) == side)) continue;
            const auto index = [&](VertexId v) {
                const auto it = vertices.find(v.index);
                if (it != vertices.end()) return it->second;
                origins[0].push_back({0, EntityKind::Vertex, v.index});
                return vertices[v.index] = vertex(body.vertex(v).point);
            };
            const int a = index(body.edgeStart(e)), b = index(body.edgeEnd(e));
            originalEdges[e.index] = edge(a, b, data.curve, data.range);
            edges.back().tolerance = data.tolerance;
            origins[1].push_back({0, EntityKind::Edge, e.index});
        }
        for (auto f : body.faceIds()) {
            if (f == side) continue;
            if (!side.valid()) originalFaces.emplace(f.index,int(faces.size()));
            auto relation = HistoryRelation::Same;
            for (int k = 0; k < 2; ++k)
                if (f == ends[k].cap) {
                    caps[k] = int(faces.size());
                    relation = HistoryRelation::Modified;
                }
            Body::BuildFace spec{body.face(f).surface, body.face(f).sense, {}};
            for (auto l : body.face(f).loops) {
                if (l == ends[0].loop || l == ends[1].loop) continue;
                if (!body.loop(l).first.valid()) return false;
                Contour contour;
                for (auto fin : body.finCycle(l)) {
                    const auto &use = body.fin(fin);
                    contour.push_back({originalEdges.at(use.edge.index),use.sense,use.pcurve,use.pcurveTolerance});
                }
                spec.loops.push_back(std::move(contour));
            }
            faces.push_back(std::move(spec));
            origins[2].push_back({0, EntityKind::Face, f.index, relation});
        }
        return true;
    }

    ForgeBody finish(const ForgeBody &source) {
        auto body = Body::build(points, edges, faces);
        for (int v = 0; v < int(origins[0].size()); ++v)
            body.vertex(VertexId(v)).tolerance = source->vertex(VertexId(origins[0][v].index)).tolerance;
        if (computePCurves(body) || !checkBody(body).empty()) return {};
        auto history = makeHistory({source.get()}, body);
        for (int k = 0; k < 3; ++k)
            for (int i = 0; i < history.resultSize(EntityKind(k)); ++i)
                history.declareOrigins(EntityKind(k), i, {i < int(origins[k].size()) ? origins[k][i] : generated});
        auto result = publishBody(std::move(body));
        registerDeclaredHistory(result, {source}, std::move(history), std::move(labels));
        return result;
    }
};

CurvePtr<2> affineUV(Interval range, Vec2 a, Vec2 b) {
    return std::make_shared<BSplineCurve<2>>(1, std::vector<double>{range.lo,range.lo,range.hi,range.hi},
                                               std::vector<Vec2>{a,b});
}

} // namespace

ThreadBottom threadBottom(const Body &body, const ThreadFaceInfo &face) {
    End ends[2];
    if (!face.internal || face.planar || face.conical || face.face < 0
        || !threadEnds(body,FaceId(face.face),ends)) return {};
    for (int k = 0; k < 2; ++k)
        if (ends[k].tip) return {ends[k].tip*360/kPi,k == 0};
    return {};
}

// I punti autonomi sono entità distinte da estremi e poli di altre curve.
// Le cache di proiezione invisibili non sono posizioni scelte dall'utente.
static bool isDrillPoint(const SketchObject &sketch, int i) {
    return sketch.curves.at(i).tool == DrawingTool::Point && !isHiddenSketchReference(sketch,1,i);
}

int threadSketchPointCount(const SketchObject &sketch) {
    int count = 0;
    for (int i = 0; i < sketch.curves.size(); ++i) count += isDrillPoint(sketch,i);
    return count;
}

bool threadSketchFace(const Body &body, const SketchObject &sketch,
                      const QVector<ThreadCenter> &centers, EdgePoint &face) {
    if (body.isSheet() || centers.isEmpty()) return false;
    const auto axes = sketchAxes(sketch);
    const auto &p = centers.first().source.point;
    const Vec3 point(p.x,p.y,p.z);
    FaceId found;
    for (auto id : body.faceIds()) {
        const auto &surface = *body.face(id).surface;
        if (surface.type() != SurfaceType::Plane) continue;
        const auto &plane = static_cast<const Plane&>(surface).frame();
        if (norm(cross(plane.zDir(),axes.zDir())) > angularResolution()
            || std::abs(dot(point-plane.origin(),plane.zDir())) > sketchConnectionTolerance()
            || classifyPointOnFace(body,id,point,linearResolution()) != PointLocation::Inside) continue;
        if (found.valid()) return false;
        found = id;
    }
    if (!found.valid()) return false;
    face = faceReference(body,found,point);
    return true;
}

QString resolveThreadCenters(ThreadParameters &p, int owner, const QVector<SketchObject> &sketches,
                             const QVector<ExtrusionObject> &bodies) {
    if (wholeThreadSketch(p)) {
        const auto index = sketchReferenceSourceIndex(p.centers.first().source,sketches,bodies);
        p.centers.clear();
        if (index < 0) return QStringLiteral("Schizzo dei centri non disponibile.");
        const auto &sketch = sketches.at(index);
        if (sketch.datumPlane >= owner || sketch.historyRebuildPending)
            return QStringLiteral("Lo schizzo dei centri deve precedere la filettatura.");
        if (!sketch.supportError.isEmpty()) return sketch.supportError;
        if (!sketch.referenceError.isEmpty()) return sketch.referenceError;
        for (int i = 0; i < sketch.curves.size(); ++i) {
            if (!isDrillPoint(sketch,i)) continue;
            const auto &points = sketch.curves.at(i).controlPoints;
            if (points.size() != 1) return QStringLiteral("Punto %1 dello schizzo non valido.").arg(i+1);
            const auto q = sketchToWorld(points.first(),sketch);
            ThreadCenter center;
            center.source = {6,index,{1,i,0},{q.x(),q.y(),q.z()},sketch.storyId};
            center.firstId = sketch.curveSources.id(i);
            p.centers.append(center);
        }
    } else {
        for (int i = 0; i < p.centers.size(); ++i) {
            const auto error = resolveCenter(p.centers[i],owner,sketches,bodies);
            if (!error.isEmpty()) return QStringLiteral("Centro %1 · %2").arg(i+1).arg(error);
        }
    }
    if (p.centers.isEmpty()) return {};
    const auto &first = p.centers.constFirst().source.point;
    p.face.x = first.x; p.face.y = first.y; p.face.z = first.z;
    return {};
}

bool curvedThreadBase(const Body &body, const ThreadParameters &p, ThreadFaceInfo &info,
                      HelixBase &base, QString *error, int owner, const QVector<SketchObject> &sketches,
                      const QVector<ExtrusionObject> &bodies) {
    auto fail = [&](QString message) {
        if (error) *error = std::move(message);
        return false;
    };
    info = {};
    base = {};
    try {
        TopologyReferenceResolution resolution;
        const FaceId id = resolveFaceReference(body,p.face,linearResolution(),ReferenceState::Same,&resolution);
        if (!id.valid() || (!p.face.name.isEmpty() && resolution.method != TopologyResolutionMethod::Name)
            || !p.centers.isEmpty() || int(body.face(id).surface->type()) != p.face.geometry)
            return fail(QStringLiteral("Scegli un solo punto sulla faccia curva di ingresso."));
        const auto &face = body.face(id);
        const auto hit = projectPoint(*face.surface,Vec3(p.face.x,p.face.y,p.face.z));
        const double tol = linearResolution();
        if (classifyPointOnFace(body,id,hit.point,tol) != PointLocation::Inside)
            return fail(QStringLiteral("Il centro deve essere interno alla faccia di ingresso."));
        base.origin = hit.point;
        const auto normal = (face.sense ? -1. : 1.) * face.surface->normal(hit.u,hit.v);
        base.axis = normal;
        const auto &ref = p.drillDirection;
        if (ref.kind == 7) {
            const int i = sketchReferenceSourceIndex(ref,sketches,bodies);
            if (i < 0 || !sketches.at(i).supportError.isEmpty() || !sketches.at(i).referenceError.isEmpty()
                || sketches.at(i).historyRebuildPending || sketches.at(i).datumPlane >= owner)
                return fail(QStringLiteral("Schizzo della direzione non disponibile."));
            base.axis = sketchAxes(sketches.at(i)).zDir();
        } else if (ref.kind >= 0) {
            ResolvedRef resolved;
            if (!resolveGeometryRef(ref,owner,sketches,bodies,resolved,error,GeometryRefTopology::RequireName)) return false;
            if (!resolved.hasLine && !resolved.hasPlane) return fail(QStringLiteral("Direzione di foratura non valida."));
            base.axis = resolved.direction;
        }
        if (dot(normal,base.axis) < 0.) base.axis = -base.axis;
        if (dot(normal,base.axis) <= angularResolution())
            return fail(QStringLiteral("La direzione è tangente alla superficie di ingresso."));
        base.xRef = helixReference(base.axis);
        const double inset = 4*tol/dot(normal,base.axis);
        FaceId exit;
        double length = 0.;
        const auto start = base.origin + inset*base.axis;
        if (SolidClassifier(body,tol).classify(start) != PointLocation::Inside ||
            !firstRayHit(body,start,base.axis,tol,length,&exit) || length <= tol)
            return fail(QStringLiteral("Nessuna uscita valida nella direzione di foratura."));
        info.face = id.index;
        info.exitFace = exit.index; // anche la stessa faccia, per un tondo
        info.internal = true;
        info.length = base.length = length+inset;
        return true;
    } catch (const std::exception &failure) {
        return fail(QString::fromUtf8(failure.what()));
    }
}

bool threadPlaneInfo(const Body &body, const EdgePoint &point, ThreadFaceInfo &info, HelixBase &base) {
    const FaceId id(info.face);
    const auto &face = body.face(id);
    const auto &plane = static_cast<const Plane&>(*face.surface).frame();
    const Vec3 picked(point.x,point.y,point.z);
    base.axis = face.sense ? -plane.zDir() : plane.zDir();
    base.xRef = plane.xDir();
    base.origin = picked - dot(picked - plane.origin(),base.axis)*base.axis;
    const double tol = linearResolution();
    if (classifyPointOnFace(body,id,base.origin,tol) != PointLocation::Inside) return false;
    // Evita la radice a distanza zero sulla superficie di ingresso.
    const double inset = 4*tol;
    double distance = 0;
    FaceId exit;
    if (!firstRayHit(body,base.origin+inset*base.axis,base.axis,tol,distance,&exit) || exit == id) return false;
    info.exitFace = exit.index;
    info.internal = info.planar = true;
    info.length = base.length = distance + inset;
    return info.length > inset;
}

static bool appendThread(Splice &out, const ForgeBody &body, const ThreadFaceInfo &face, const HelixBase &base,
                         const ThreadParameters &p, double length, double depth, double half);

// Il positivo del foro usa gli stessi fianchi assiali del trapianto
// locale. La sottrazione rifila insieme il cilindro e le spire.
static ForgeBody clippedThread(const ForgeBody &body, const ThreadFaceInfo &info, HelixBase bore,
                               const ThreadParameters &p, double depth, double half, QString *notice) {
    const double outer = bore.radius + depth;
    const double tol = booleanConnectionTolerance();
    const auto length = bore.length;
    const bool full = p.length == 0. || std::abs(p.length-length) <= linearResolution();
    if (!full && !(p.length > 0. && p.length < length)) throw std::domain_error("lunghezza del filetto fuori dal foro");
    End ends[2];
    ends[0].cap = FaceId(info.face);
    ends[1].cap = FaceId(info.exitFace);
    const SolidClassifier classify(*body,tol);
    // Ferma l'utensile appena i fondi sono esterni. Non attraversare
    // un'altra parete per raggiungere il lato opposto del box del pezzo.
    double extra[2]{};
    for (int k=0; k<2; ++k) {
        const auto &surface = *body->face(ends[k].cap).surface;
        const auto center = bore.origin + (k*length)*bore.axis;
        const auto outward = k ? bore.axis : -bore.axis;
        double pad = std::max(p.pitch,outer);
        for (int step=0; ; ++step) {
            const auto point = center+pad*outward;
            if (classify.classify(point) != PointLocation::Outside || step >= 12)
                throw std::domain_error("impossibile isolare la prima uscita del foro");
            SurfaceProjection near;
            if (!projectPointWithin(surface,point,outer+tol,near)) break;
            pad *= 2.;
        }
        extra[k] = std::ceil(pad/p.pitch)*p.pitch;
    }
    bore.origin = bore.origin-extra[0]*bore.axis;
    bore.length += extra[0]+extra[1];
    if (!(bore.length/p.pitch < std::numeric_limits<int>::max()/64)) throw std::domain_error("numero di spire eccessivo");
    if (!clearEnvelope(*body,{},bore,outer,ends))
        throw std::domain_error("il foro incontra un'altra parete prima di completare il passaggio");
    if (notice) {
        bool clear = false;
        try {
            clear = clearEnvelope(*body,{},bore,outer+.25*p.pitch,ends);
        } catch (const std::logic_error &) {
            // Il controllo supplementare non invalida quello nominale.
        }
        if (!clear) *notice = QStringLiteral("Verifica la parete sottile intorno al foro.");
    }
    const auto blank = publishBody(makeCylinder(Frame3(bore.origin,bore.axis,bore.xRef),bore.radius,bore.length));
    ThreadFaceInfo shaft;
    shaft.diameter = 2*bore.radius;
    shaft.length = bore.length;
    for (auto f : blank->faceIds())
        if (blank->face(f).surface->type() == SurfaceType::Cylinder) shaft.face = f.index;
    const auto cutter = directThread(blank,shaft,bore,p,full ? bore.length : extra[0]+p.length,depth,half);
    if (!cutter) throw std::domain_error("costruzione del profilo filettato non riuscita");
    registerDeclaredHistory(cutter,{body},detail::generatedFaces(*body,*cutter,
                            {{0,EntityKind::Face,info.face,HistoryRelation::Generated}}));
    return forgeBooleanWithHistory(body,cutter,Kernel::BooleanOperation::Subtract);
}

ForgeBody drillThread(const ForgeBody &body, const ThreadFaceInfo &info, HelixBase base, const ThreadParameters &p,
                      const SketchObject *pointSketch, QString *notice) {
    if (pointSketch && norm(cross(sketchAxes(*pointSketch).zDir(),base.axis)) > angularResolution())
        throw std::domain_error("lo schizzo non è sul piano di foratura");
    if (p.standard != 0 || !(p.nominalDiameter > 0) || !std::isfinite(p.nominalDiameter))
        throw std::domain_error("scegli una misura metrica ISO per la foratura");
    const auto limits = threadPilot(p.nominalDiameter,p.pitch,p.pilotClass);
    const double diameter = p.manualPilot == 0 ? limits.diameter : p.manualPilot;
    const double tol = linearResolution();
    if (!(diameter > tol && diameter < p.nominalDiameter - tol))
        throw std::domain_error("scegli un diametro di preforo valido per il filetto");
    base.radius = diameter/2;
    const double depth = p.nominalDiameter/2 - base.radius;
    const double half = depth/std::sqrt(3.);
    if (half >= p.pitch/2 - tol) throw std::domain_error("preforo troppo piccolo, le spire si sovrappongono");
    if (!(p.tipAngle > 0 && p.tipAngle <= 180)) throw std::domain_error("angolo della punta non valido");
    const double tip = p.tipAngle < 180 ? base.radius/std::tan(p.tipAngle*kPi/360) : 0;
    if (p.throughHole) {
        const auto &exit = *body->face(FaceId(info.exitFace)).surface;
        if (!info.planar || exit.type() != SurfaceType::Plane ||
            norm(cross(static_cast<const Plane &>(exit).frame().zDir(),base.axis)) > angularResolution()) {
            if (p.centers.size() > 1) throw std::domain_error("scegli un centro per volta per le uscite non parallele");
            return clippedThread(body,info,base,p,depth,half,notice);
        }
    }
    // Un solo trapianto topologico e una sola verifica del risultato.
    // Nessun solido intermedio da ricopiare al centro successivo.
    Splice out;
    std::vector<Vec3> placed;
    const int count = std::max(1,int(p.centers.size()));
    for (int i = 0; i < count; ++i) {
        cancellationPoint();
        auto current = info;
        auto hole = base;
        try {
            if (!p.centers.isEmpty()) {
                const auto &c = p.centers.at(i).source;
                if (c.kind >= 0 && std::abs(dot(Vec3(c.point.x,c.point.y,c.point.z)-base.origin,base.axis)) > sketchConnectionTolerance())
                    throw std::domain_error("il punto associato è fuori dal piano di foratura");
                if (i && !threadPlaneInfo(*body,c.point,current,hole))
                    throw std::domain_error("centro esterno alla faccia di foratura");
            }
            for (const auto &other : placed)
                if (norm(other-hole.origin) <= p.nominalDiameter+booleanConnectionTolerance())
                    throw std::domain_error("i fori filettati si sovrappongono");
            placed.push_back(hole.origin);
            if (!p.throughHole) {
                if (!(p.holeDepth > tol && p.holeDepth+tip < current.length - booleanConnectionTolerance()))
                    throw std::domain_error("foro e punta superano lo spessore disponibile, riduci la profondità o scegli Passante");
                hole.length = p.holeDepth;
            }
            const double length = p.length == 0 ? hole.length : p.length;
            if (!(length > tol && length <= hole.length + tol))
                throw std::domain_error("la profondità del filetto deve rientrare nella parte cilindrica del foro");
            if (!(length/p.pitch < std::numeric_limits<int>::max()/64)) throw std::domain_error("numero di spire eccessivo");
            const auto start = out.faces.size();
            if (!appendThread(out,body,current,hole,p,length,depth,half))
                throw std::domain_error("foro troppo vicino ad altri bordi o superfici, verifica centro e profondità");
            if (pointSketch) {
                // Il nome del foro segue l'ID del punto anche se un punto
                // precedente viene cancellato e cambia il numero di riga.
                const std::string prefix = "thread/" + std::to_string(pointSketch->storyId) + "/"
                    + std::to_string(p.centers.at(i).firstId) + "/";
                auto &names = out.labels.faces;
                names.resize(out.faces.size());
                size_t flank = 0;
                for (auto k = std::max(start,out.originalFaces.size()); k < out.faces.size(); ++k) {
                    const auto type = out.faces[k].surface->type();
                    if (type == SurfaceType::Cylinder) names[k] = {prefix+"bore"};
                    else if (type == SurfaceType::Cone) names[k] = {prefix+"tip"};
                    else if (type == SurfaceType::Plane) names[k] = {prefix+(k == start || k == out.originalFaces.size() ? "bottom" : "stop")};
                    else names[k] = {prefix+"flank/"+std::to_string(flank++)};
                }
            }
        } catch (const std::domain_error &error) {
            throw std::domain_error("Centro "+std::to_string(i+1)+" · "+error.what());
        }
    }
    auto result = out.finish(body);
    if (!result) throw std::domain_error("controllo del solido filettato non superato");
    out.warn(notice);
    return result;
}

ForgeBody directThread(const ForgeBody &body, const ThreadFaceInfo &face, const HelixBase &base,
                       const ThreadParameters &p, double length, double depth, double half, QString *notice) {
    Splice out;
    if (!appendThread(out,body,face,base,p,length,depth,half)) return {};
    auto result = out.finish(body);
    if (result) out.warn(notice);
    return result;
}

static bool appendThread(Splice &out, const ForgeBody &body, const ThreadFaceInfo &face, const HelixBase &base,
                         const ThreadParameters &p, double length, double depth, double half) {
    const FaceId side(face.face);
    End ends[2];
    const double outer = std::max(face.diameter / 2, base.radius + depth);
    const bool blind = face.planar && !p.throughHole;
    const bool cone = blind && p.tipAngle < 180;
    if (face.planar) {
        if (body->regions().size() != 2) return {};
        ends[0].cap = side;
        if (!blind) ends[1].cap = FaceId(face.exitFace);
        for (int k = 0; k < (blind ? 1 : 2); ++k) {
            const auto &s = *body->face(ends[k].cap).surface;
            if (s.type() != SurfaceType::Plane ||
                norm(cross(static_cast<const Plane&>(s).frame().zDir(),base.axis)) > angularResolution())
                throw std::domain_error("il foro passante richiede un piano di uscita parallelo");
            const auto center = base.origin + (k*base.length)*base.axis;
            const double wall = distanceToFaceBoundary(*body,ends[k].cap,center) - outer;
            if (wall <= booleanConnectionTolerance()) return {};
            if (wall < .25*p.pitch) out.thinWall = true;
        }
        if (cone) ends[1].tip = p.tipAngle*kPi/360;
        if (!clearEnvelope(*body,side,base,outer,ends)) return {};
    } else {
        if (body->regions().size() != 2 || !threadEnds(*body,side,ends))
            throw std::domain_error("verifica i bordi del cilindro. Servono anelli circolari su piani perpendicolari o una punta conica coassiale");
        if (dot(ends[1].center-ends[0].center,base.axis) < 0) std::swap(ends[0],ends[1]);
        if (distance(ends[0].center,base.origin) > linearResolution()
            || distance(ends[1].center,base.origin+base.length*base.axis) > linearResolution()) return false;
        if (!clearEnvelope(*body,side,base,outer,ends))
            throw std::domain_error("spazio insufficiente o non verificabile intorno al filetto o alla punta. Controlla diametro e pareti vicine");
    }
    // Un quarto di passo è solo una soglia di avviso. Il diametro
    // nominale è già stato verificato con le tolleranze del kernel.
    if (!out.thinWall && face.internal) {
        try {
            out.thinWall = !clearEnvelope(*body,side,base,outer+.25*p.pitch,ends);
        } catch (const std::logic_error &) {
            out.thinWall = true;
        }
    }
    int caps[2] = {-1,-1};
    if (out.faces.empty()) {
        if (!out.copy(*body, face.planar ? FaceId{} : side, ends, caps)) return false;
    } else {
        for (int k = 0; k < (blind ? 1 : 2); ++k) {
            caps[k] = out.originalFaces.at(ends[k].cap.index);
            out.origins[2][caps[k]] = {0,EntityKind::Face,ends[k].cap.index,HistoryRelation::Modified};
        }
    }
    out.generated = {0,EntityKind::Face,side.index,HistoryRelation::Generated};
    if (!face.planar) {
        // Mantieni profondità cilindrica e angolo. Varia solo l'altezza
        // della punta, senza perdere la genealogia della faccia conica.
        for (int k = 0; k < 2; ++k) if (ends[k].tip && 2*base.radius != face.diameter) {
            auto &surface = out.faces[caps[k]].surface;
            const auto &tip = static_cast<const ConicalSurface&>(*surface);
            const Frame3 frame(base.origin+(k*base.length)*base.axis,tip.frame().zDir(),tip.frame().xDir());
            surface = std::make_shared<ConicalSurface>(frame,tip.semiAngle(),base.radius);
        }
    }
    if (blind) {
        caps[1] = int(out.faces.size());
        const Frame3 bottom(base.origin+base.length*base.axis,base.axis,base.xRef);
        SurfacePtr surface;
        if (cone) surface = std::make_shared<ConicalSurface>(bottom,-p.tipAngle*kPi/360,base.radius);
        else surface = std::make_shared<Plane>(bottom);
        out.faces.push_back({std::move(surface),false,{}});
    }
    const auto putLoop = [&](int k,Contour loop) {
        auto &loops = out.faces[caps[k]].loops;
        if (!ends[k].loop.valid()) {
            loops.push_back(std::move(loop));
            return;
        }
        const auto &old = body->face(ends[k].cap).loops;
        const auto index = std::find(old.begin(),old.end(),ends[k].loop) - old.begin();
        loops.insert(loops.begin()+index,std::move(loop));
    };

    const Frame3 frame(base.origin, base.axis, base.xRef);
    const double hand = p.leftHanded ? -1 : 1;
    const bool positive = p.leftHanded == face.internal;
    const Vec3 x = frame.xDir(), y = hand * frame.yDir(), z = frame.zDir();
    const double rise = p.pitch / kTwoPi;
    const double radius = base.radius;
    const double fitTol = marchingFitTolerance();
    const bool full = base.length - length <= linearResolution();
    if (full) length = base.length;
    // t e' l'angolo percorso, w lo scostamento assiale. Su ciascun fianco
    // r(w) e' lineare, z(t,w) = t*rise+w. Il rifilo con un piano z=costante
    // e' quindi una retta in UV. Non serve tracciare intersezioni.
    const double offset[] = {-half, 0, half}, radii[] = {radius, radius+depth, radius};
    const auto radial = [&](double t) { return std::cos(t)*x + std::sin(t)*y; };
    const auto tangent = [&](double t) { return -std::sin(t)*x + std::cos(t)*y; };
    const auto circle = [&](double h) {
        return std::make_shared<Circle<3>>(base.origin + h*z,x,y,radius);
    };
    struct Section {
        double angle[3];
        int vertex[3], crossEdge[2];
    };
    const auto section = [&](double h, bool planar) {
        Section s{};
        for (int j = 0; j < 3; ++j) {
            const double t = (h - (planar ? offset[j] : 0)) / rise;
            s.angle[j] = t;
            s.vertex[j] = out.vertex(base.origin + radii[j]*radial(t) + (rise*t + offset[j])*z);
        }
        for (int j = 0; j < 2; ++j) {
            const int a = s.vertex[j], b = s.vertex[j+1];
            if (!planar) {
                const auto dir = out.points[b]-out.points[a];
                s.crossEdge[j] = out.edge(a,b,std::make_shared<Line<3>>(out.points[a],dir),{0,norm(dir)});
                continue;
            }
            // Spirale d'imbocco, parametrizzata dal vertice basso a quello alto.
            const double dt = s.angle[j+1]-s.angle[j], dr = radii[j+1]-radii[j];
            const auto spiral = detail::fitQuinticRows([&](double u, bool, Vec3 *q) {
                const double t = s.angle[j]+dt*u, r = radii[j]+dr*u;
                const auto n = radial(t), d = tangent(t);
                q[0] = base.origin + h*z + r*n;
                q[1] = dr*n + (r*dt)*d;
                q[2] = (2*dr*dt)*d - (r*dt*dt)*n;
            },1,{0,1},fitTol);
            s.crossEdge[j] = out.edge(a,b,std::make_shared<BSplineCurve<3>>(detail::rowCurve(spiral,0)),{0,1});
        }
        return s;
    };
    const auto start = section(0,true);
    auto previous = start;
    Contour lower, upper;
    const int spans = length > 2*half + linearResolution() ? std::max(2,int(std::ceil(2*length/p.pitch))) : 1;
    for (int i = 1; i <= spans; ++i) {
        cancellationPoint();
        // Sezioni interne radiali, sezioni terminali piane.
        const auto next = section(i == spans ? length : half + (length-2*half)*i/spans, i==spans);
        const auto fit = detail::fitQuinticRows([&](double t, bool, Vec3 *q) {
            const auto n = radial(t), d = tangent(t);
            for (int j=0; j<3; ++j) {
                q[3*j] = base.origin + radii[j]*n + (rise*t+offset[j])*z;
                q[3*j+1] = radii[j]*d + rise*z;
                q[3*j+2] = -radii[j]*n;
            }
        },3,{previous.angle[2],next.angle[0]},fitTol,kHalfPi);
        int helix[3];
        for (int j=0; j<3; ++j) {
            const Interval range{previous.angle[j],next.angle[j]};
            helix[j] = out.edge(previous.vertex[j],next.vertex[j],
                                std::make_shared<BSplineCurve<3>>(detail::rowCurve(fit,j)),range);
            if (j != 1) {
                const auto uv = [&](double t) { return Vec2(hand*t,rise*t + offset[j]); };
                (j == 0 ? lower : upper).push_back({helix[j],true,affineUV(range,uv(range.lo),uv(range.hi)),fitTol});
            }
        }
        for (int j=0; j<2; ++j) {
            std::vector<Vec3> poles;
            for (std::size_t k=0; k<fit.poles[0].size(); ++k) {
                poles.push_back(fit.poles[j][k]);
                poles.push_back(fit.poles[j+1][k]);
            }
            const auto surface = std::make_shared<BSplineSurface>(5,1,fit.knots,std::vector<double>{0,0,1,1},
                int(fit.poles[0].size()),2,std::move(poles));
            const auto across = [&](const Section &s, bool forward) {
                const int e = s.crossEdge[j];
                return Body::BuildFin{e,forward,affineUV(out.edges[e].range,{s.angle[j],0},{s.angle[j+1],1}),2*fitTol};
            };
            Contour loop{{helix[j],true,std::make_shared<Line<2>>(Vec2(0,0),Vec2(1,0)),0},across(next,true),
                         {helix[j+1],false,std::make_shared<Line<2>>(Vec2(0,1),Vec2(1,0)),0},across(previous,false)};
            if (!positive) reverseContour(loop);
            out.faces.push_back({surface,positive,{std::move(loop)}});
        }
        previous = next;
    }
    // Il tratto cilindrico fra le spire resta analitico. In fondo a una
    // filettatura parziale il piano chiude solo la gola, lasciando il gambo.
    const auto cap = [&](int k,const Section &s,double h) {
        const bool stop = (k && !full) || ends[k].tip;
        const int a = stop ? 2 : 0, b = 2-a;
        const double lo = s.angle[a], hi = s.angle[b] + (stop ? 0 : kTwoPi);
        const int arc = out.edge(s.vertex[a],s.vertex[b],circle(h),{lo,hi});
        Contour loop{{s.crossEdge[0],true,{},0},{s.crossEdge[1],true,{},0},{arc,stop,{},0}};
        if (positive == bool(k)) reverseContour(loop);
        if (stop) {
            auto plane = std::make_shared<Plane>(Frame3(base.origin+h*z,z,x));
            out.faces.push_back({plane,k ? !face.internal : face.internal,{std::move(loop)}});
            if (!k || full) {
                // Il cono condivide due archi con la gola e il cilindro.
                const double end = lo + kTwoPi;
                const int rest = out.edge(s.vertex[0],s.vertex[2],circle(h),{hi,end});
                const bool sense = positive == bool(k);
                putLoop(k,{{arc,sense,{},0},{rest,sense,{},0}});
                return Body::BuildFin{rest,!k,affineUV({hi,end},{hand*hi,h},{hand*end,h}),0};
            }
        } else putLoop(k,std::move(loop));
        return Body::BuildFin{arc,!k || stop,affineUV({lo,hi},{hand*lo,h},{hand*hi,h}),0};
    };
    Contour land{cap(0,start,0)};
    land.insert(land.end(),upper.begin(),upper.end());
    land.push_back(cap(1,previous,length));
    reverseContour(lower);
    land.insert(land.end(),lower.begin(),lower.end());
    if (!positive) reverseContour(land);
    Body::BuildFace cylinder{std::make_shared<CylindricalSurface>(frame,radius),!face.internal,{std::move(land)}};
    if (!full) {
        const auto end = circle(base.length);
        const int v = out.vertex(end->point(0));
        const int e = out.edge(v,v,end,{0,kTwoPi});
        cylinder.loops.push_back({{e,!positive,{},0}});
        putLoop(1,{{e,positive,{},0}});
    }
    out.origins[2].resize(out.faces.size(),out.generated);
    out.origins[2].push_back({0,EntityKind::Face,side.index,face.planar ? HistoryRelation::Generated : HistoryRelation::Modified});
    out.faces.push_back(std::move(cylinder));
    return true;
}

} // namespace ForgeCad

#include "cad_render_metrics.h"
#include "cad_mesh_edges.h"
#include "fk_body_io.h"
#include "cad_linked_part.h"
#include "cad_forge.h"
#include "cad_thread.h"
#include "cad_extrude.h"
#include "cad_sketch_regions.h"
#include "cad_build_diagnostic.h"
#include "cad_loft_diagnostics.h"
#include "cad_loft_correspondence.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <functional>
#include <limits>
#include <map>
#include <set>

#include <QRegularExpression>

#include "cad_cuda_tessellation.h"
#include "cad_curve_solver.h"
#include "cad_kernel.h"
#include "cad_datum.h"
#include "cad_topology_ref.h"
#include "cad_element_names.h"
#include "fk_history_tools.h"
#include "fk_blend.h"
#include "fk_blend_crossing.h"
#include "fk_blend_contour.h"
#include "fk_boolean.h"
#include "fk_bspline.h"
#include "fk_bspline_surface.h"
#include "fk_classify.h"
#include "fk_extrude.h"
#include "fk_curve_algo.h"
#include "fk_helix.h"
#include "fk_loft.h"
#include "fk_nurbs.h"
#include "cad_features.h"
#include "fk_sweep.h"
#include "fk_intersect.h"
#include "fk_primitives.h"
#include "fk_revolve.h"
#include "fk_sheet.h"
#include "fk_surface_algo.h"
#include "fk_stored_surface.h"
#include "fk_transform.h"
#include "fk_mass.h"
#include "fk_micro.h"
#include "fk_offset.h"
#include "fk_planar.h"
#include "fk_sew.h"
#include "fk_boundary.h"
#include "fk_fill.h"
#include "fk_curve_ops.h"
#include "fk_project.h"
#include "cad_memory.h"
#include "cad_projection_memory.h"
#include "fk_parallel.h"
#include "fk_thicken.h"
#include "fk_shell.h"
#include "fk_draft.h"
#include "fk_step.h"
#include "fk_tessellate.h"
#include "fk_unify.h"

namespace ForgeCad {
namespace {

using namespace Kernel;

void setError(QString *error, const QString &message) {
    if (error) *error = message;
}

Vec2 toVec(const QPointF &point) { return Vec2(point.x(), point.y()); }
QVector3D toDisplay(const Vec3 &v) { return QVector3D(float(v.x()), float(v.y()), float(v.z())); }

void reportCurvature(BuildDiagnostic *diagnostic, const OffsetCurvatureError &failure) {
    if (!diagnostic) return;
    diagnostic->context = QStringLiteral("Raggio di curvatura locale %1 mm")
        .arg(failure.radius, 0, 'g', 5);
    if (failure.sourcePoint)
        diagnostic->paths.append(QVector<QVector3D>{toDisplay(*failure.sourcePoint)});
}

// Verifica le coordinate effettivamente inviate al renderer. Il B-rep e la
// triangolazione double restano invariati; nessuna soglia elimina facce sottili.
bool validDisplayTriangle(const std::array<QVector3D, 3> &points) {
    for (const QVector3D &point : points)
        if (!std::isfinite(point.x()) || !std::isfinite(point.y()) || !std::isfinite(point.z())) return false;
    // Distinzione esplicita anche su ARM con FMA, dove cross(v,v) puo'
    // lasciare residui. Double evita underflow/overflow dell'area in float.
    const auto &a=points[0], &b=points[1], &c=points[2];
    if (a==b || b==c || a==c) return false;
    const Vec3 u(double(b.x())-a.x(), double(b.y())-a.y(), double(b.z())-a.z());
    const Vec3 v(double(c.x())-a.x(), double(c.y())-a.y(), double(c.z())-a.z());
    const Vec3 area=cross(u,v);
    if (area.x()==0.0 && area.y()==0.0 && area.z()==0.0) return false;
    return true;
}

bool appendDisplayTriangle(BodyDisplay &display, int face, const std::array<QVector3D, 3> &points,
                           const std::array<QVector3D, 3> &normals) {
    if (!validDisplayTriangle(points)) return false;
    display.triangleFaces.append(face);
    for (int corner=0; corner<3; ++corner) {
        display.vertices.append(points[corner]);
        display.normals.append(normals[corner]);
    }
    return true;
}

bool appendDisplayTriangle(BodyDisplay &display, const FaceMesh &face, const std::array<int, 3> &triangle) {
    return appendDisplayTriangle(display, face.face.index,
        {toDisplay(face.points[std::size_t(triangle[0])]), toDisplay(face.points[std::size_t(triangle[1])]),
         toDisplay(face.points[std::size_t(triangle[2])])},
        {toDisplay(face.normals[std::size_t(triangle[0])]), toDisplay(face.normals[std::size_t(triangle[1])]),
         toDisplay(face.normals[std::size_t(triangle[2])])});
}

ProfileSegment lineSegment(const Vec2 &a, const Vec2 &b) {
    return {std::make_shared<Line<2>>(a, b - a), {0.0, distance(a, b)}};
}

// Utensile CAD lungo l'elica esatta. Lo sweep genera poche superfici B-spline
// continue per l'intera lunghezza: la tassellazione resta una proprieta'
// della vista/export e non entra nella B-rep usata dalle lavorazioni.
Body sweptHelicalTool(const std::shared_ptr<const HelixCurve> &helix, std::vector<Vec2> polygon,
                      const Frame3 &profileFrame) {
    double area = 0.0;
    for (std::size_t j = 0; j < polygon.size(); ++j) area += cross(polygon[j], polygon[(j + 1) % polygon.size()]);
    if (area < 0.0) std::reverse(polygon.begin(), polygon.end());
    ProfileRegion region;
    for (std::size_t j = 0; j < polygon.size(); ++j)
        region.outer.segments.push_back(lineSegment(polygon[j], polygon[(j + 1) % polygon.size()]));
    // Una sola pezza lunga molti giri e' geometricamente corretta, ma rende
    // molto mal condizionata e lenta l'intersezione B-spline/cilindro. Pezze
    // di un quarto di giro condividono posizione e tangente (G1), conservano
    // la stessa elica esatta e hanno domini ben condizionati per le booleane.
    std::vector<PathSegment> path;
    const Interval domain = helix->domain();
    const int spans = std::max(1, int(std::ceil(domain.length() / kHalfPi)));
    path.reserve(std::size_t(spans));
    for (int span = 0; span < spans; ++span) {
        const double lo = domain.lo + domain.length() * span / spans;
        const double hi = domain.lo + domain.length() * (span + 1) / spans;
        path.push_back({helix, {lo, hi}});
    }
    return sweepRegions(profileFrame, {region}, path, SweepOrientation::Frenet);
}

}

// Segmenti e curve dello schizzo (curveGeometry di cad_curve_solver), senza costruzione.
static std::vector<ProfileSegment> sketchSegmentsWithSources(const SketchObject &sketch, std::vector<std::string> *keys,
                                                            std::vector<SketchPathSource> *sources = nullptr) {
    const double confusion = linearResolution();
    std::vector<ProfileSegment> result;
    for (int index = 0; index < sketch.segments.size(); ++index) {
        if (sketch.isConstructionSegment(index)) continue;
        const SketchSegment &segment = sketch.segments.at(index);
        const Vec2 a = toVec(segment.first), b = toVec(segment.second);
        if (distance(a, b) > confusion) {
            auto piece = lineSegment(a, b); piece.source = int(result.size());
            result.push_back(std::move(piece));
            if (keys) keys->push_back("L" + std::to_string(sketch.segmentSources.id(index)));
            if (sources) sources->push_back({{0, index, -1}, 0, false, {}});
        }
    }
    for (int index = 0; index < sketch.curves.size(); ++index) {
        const CurveObject &curve = sketch.curves.at(index);
        if (curve.construction) continue;
        int part = 0;
        for (ProfileSegment &piece : curveGeometry(curve)) {
            piece.source = int(result.size()); result.push_back(std::move(piece));
            if (keys) keys->push_back("C" + std::to_string(sketch.curveSources.id(index)) + "." + std::to_string(part));
            if (sources) sources->push_back({{1, index, -1}, part, false, {}});
            ++part;
        }
    }
    return result;
}

std::vector<ProfileSegment> forgeSketchSegments(const SketchObject &sketch, std::vector<SketchPathSource> *sources) {
    if (sources) sources->clear();
    return sketchSegmentsWithSources(sketch, nullptr, sources);
}

// Ogni costruttore emette gli alias mentre monta le facce; gli intermedi
// conservano le proprie dichiarazioni fino alla registrazione della feature.
static ForgeBody declaredRoot(Body body, FaceAliases labels) {
    auto history=makeHistory({},body);
    for(FaceId f:body.faces()) {
        if(std::size_t(f.index)>=labels.size()||labels[std::size_t(f.index)].empty())throw std::logic_error("costruzione: faccia senza sorgente dichiarata");
        history.declareOrigins(EntityKind::Face,f.index,{});
    }
    for(EdgeId e:body.edges())history.declareOrigins(EntityKind::Edge,e.index,{});
    for(VertexId v:body.vertices())history.declareOrigins(EntityKind::Vertex,v.index,{});
    const auto result=Kernel::publishBody(std::move(body));
    registerDeclaredHistory(result,{},std::move(history),std::move(labels));return result;
}
template<class Build> static ForgeBody declaredConstruction(Build build) {
    FaceAliases labels;Body body=build(labels);return declaredRoot(std::move(body),std::move(labels));
}
template<class Build> static ForgeBody declaredModification(const std::vector<ForgeBody> &operands,Build build) {
    BodyHistory history;Body body=build(history);const auto result=Kernel::publishBody(std::move(body));
    registerDeclaredHistory(result,operands,std::move(history));return result;
}
static ForgeBody declaredSheet(const ForgeBody &body) {
    if(body->isSheet())return body;
    return declaredModification({body},[&](BodyHistory &h){return facesAsSheet(*body,body->faces(),&h);});
}

// I nomi correnti sono distinti dai ruoli anteriori al taglio anche per
// il figlio che conserva l'ID del tratto. L'evento è l'ID del nuovo figlio.
// Non si deduce una discendenza dalla coincidenza dei supporti.
using SplitParents = std::map<std::string, std::string>;
static SplitParents splitProfileKeys(const SketchObject &sketch, std::vector<std::string> &keys) {
    SplitParents parents;
    std::map<std::string, std::string> current;
    for (const auto *sources : {&sketch.segmentSources, &sketch.curveSources}) {
        const auto key = [&](quint64 id) {
            return sources == &sketch.segmentSources ? "L" + std::to_string(id) : "C" + std::to_string(id) + ".0";
        };
        quint64 previous = 0;
        for (const auto &[parent, child] : sources->splits) {
            if (parent >= child || child <= previous || child >= sources->next)
                throw std::logic_error("discendenza dei tratti di profilo non valida");
            previous = child;
            const auto base = key(parent), next = base + "@" + std::to_string(child);
            const auto prior = current.count(base) ? current.at(base) : base;
            parents.emplace(next, prior);
            parents.emplace(key(child), prior);
            current[base] = next;
        }
    }
    for (auto &key : keys)
        if (const auto it = current.find(key); it != current.end()) key = it->second;
    return parents;
}

// Il figlio corrente conserva l'ascendenza anche quando il risultato
// confluisce in una booleana.
static void declareSplitParents(std::vector<std::string> &labels, const std::string &key, const SplitParents &parents) {
    for (auto it = parents.find(key); it != parents.end(); it = parents.find(it->second))
        labels.push_back("split." + it->second + "=" + key);
}

static ForgeBody declaredExtrusionRoot(Body body, const ExtrusionProvenance &provenance, const std::vector<std::string> &keys, bool reverseCaps,
                                       const std::string &sidePrefix = "side.", const SplitParents &parents = {}) {
    BodyHistory history = makeHistory({}, body);
    for (FaceId f : body.faces()) history.declareOrigins(EntityKind::Face, f.index, {});
    for (EdgeId e : body.edges()) history.declareOrigins(EntityKind::Edge, e.index, {});
    for (VertexId v : body.vertices()) history.declareOrigins(EntityKind::Vertex, v.index, {});
    DeclaredAliases labels;
    labels.faces.resize(std::size_t(history.resultSize(EntityKind::Face)));
    for (const auto &origin : provenance.faces) {
        if (!body.contains(origin.face)) throw std::logic_error("estrusione: faccia dichiarata non valida");
        std::string label;
        if (origin.role == ExtrusionFaceRole::Start) label = reverseCaps ? "cap.end" : "cap.start";
        else if (origin.role == ExtrusionFaceRole::End) label = reverseCaps ? "cap.start" : "cap.end";
        else {
            if (origin.source < 0 || origin.source >= int(keys.size())) throw std::logic_error("estrusione: tratto sorgente non valido");
            const auto &key = keys[std::size_t(origin.source)];
            label = sidePrefix + key;
            declareSplitParents(labels.faces[std::size_t(origin.face.index)], key, parents);
        }
        labels.faces[std::size_t(origin.face.index)].push_back(std::move(label));
    }
    if (!provenance.openSides.empty()) {
        labels.edges.resize(std::size_t(history.resultSize(EntityKind::Edge)));
        labels.vertices.resize(std::size_t(history.resultSize(EntityKind::Vertex)));
    }
    for (const auto &side : provenance.openSides) {
        const auto key = "side." + keys.at(std::size_t(side.source));
        const auto start = reverseCaps ? side.endProfile : side.startProfile;
        const auto end = reverseCaps ? side.startProfile : side.endProfile;
        labels.edges.at(std::size_t(start.index)).push_back(key + "|profile.start");
        labels.edges.at(std::size_t(end.index)).push_back(key + "|profile.end");
        labels.edges.at(std::size_t(side.firstRail.index)).push_back(key + "|rail.first");
        labels.edges.at(std::size_t(side.lastRail.index)).push_back(key + "|rail.last");
        for (const auto profile : {start, end}) {
            const auto first = side.reversedFromSource ? body.edgeEnd(profile) : body.edgeStart(profile);
            const auto last = side.reversedFromSource ? body.edgeStart(profile) : body.edgeEnd(profile);
            const auto level = key + (profile == start ? "|start" : "|end");
            labels.vertices.at(std::size_t(first.index)).push_back(level + ".first");
            labels.vertices.at(std::size_t(last.index)).push_back(level + ".last");
        }
    }
    const ForgeBody result = Kernel::publishBody(std::move(body));
    registerDeclaredHistory(result, {}, std::move(history), std::move(labels));
    return result;
}


void forgeSketchFrame(const SketchObject &sketch, double distance, Frame3 &frame, double &height) {
    frame = sketchAxes(sketch);
    height = dot(extrusionVector(sketch, distance), frame.zDir());
}

// Le regioni delle aree scelte hanno interni disgiunti e al piu' vertici in
// comune: i solidi restano pezzi separati dello stesso body, senza booleana.
static ForgeBody unitedAreas(const ForgeBody &first, const ForgeBody &second, bool areas) {
    return areas ? forgeCombined(first, second) : forgeBooleanWithHistory(first, second, Kernel::BooleanOperation::Unite);
}

ForgeBody forgeExtrusion(const SketchObject &sketch, double distance, QString *error, double start, bool surfaceOnly, bool reverseCaps,
                         const QVector<SketchRegionRef> &areas) {
    if (std::abs(distance) <= linearResolution()) {
        setError(error, QStringLiteral("La distanza di estrusione e' nulla."));
        return nullptr;
    }
    try {
        std::vector<std::string> keys;
        const std::vector<ProfileSegment> segments = sketchSegmentsWithSources(sketch, &keys);
        const auto parents = splitProfileKeys(sketch, keys);
        if (segments.empty()) {
            setError(error, QStringLiteral("Lo schizzo non contiene geometria."));
            return nullptr;
        }
        Profile profile;
        if (areas.isEmpty()) profile = buildProfile(segments, sketchConnectionTolerance());
        else if (!sketchAreaRegions(sketch, areas, profile.regions, error)) return nullptr;
        Frame3 frame;
        double height;
        forgeSketchFrame(sketch, distance, frame, height);
        if (start != 0.0) frame = Frame3(frame.origin() + extrusionVector(sketch, start), frame.zDir(), frame.xDir());
        const auto solid = [&](const ProfileRegion &region, ExtrusionProvenance &origins) {
            Body body = makeExtrusion(frame, region, height, &origins);
            return declaredExtrusionRoot(std::move(body), origins, keys, reverseCaps, "side.", parents);
        };
        const auto open = [&] {
            ExtrusionProvenance origins;
            Body body = makeSheetExtrusion(frame, profile.chains, height, &origins);
            return declaredExtrusionRoot(std::move(body), origins, keys, reverseCaps, "side.", parents);
        };
        if (profile.regions.empty()) return open();
        if (surfaceOnly) {
            std::vector<ForgeBody> sheets;
            for (const ProfileRegion &region : profile.regions) {
                ExtrusionProvenance origins;
                const ForgeBody source = solid(region, origins);
                std::vector<FaceId> sides;
                for (const auto &origin : origins.faces)
                    if (origin.role == ExtrusionFaceRole::Side) sides.push_back(origin.face);
                if (!sides.empty()) {
                    BodyHistory history;
                    Body body = facesAsSheet(*source, sides, &history);
                    ForgeBody sheet = Kernel::publishBody(std::move(body));
                    registerDeclaredHistory(sheet, {source}, std::move(history));
                    sheets.push_back(std::move(sheet));
                }
            }
            if (!profile.chains.empty()) sheets.push_back(open());
            if (sheets.empty()) throw std::domain_error("lo schizzo non produce superfici");
            if (sheets.size() == 1) return sheets.front();
            if (!areas.isEmpty()) {
                ForgeBody result = sheets.front();
                for (std::size_t i = 1; i < sheets.size(); ++i) result = forgeCombined(result, sheets[i]);
                return result;
            }
            std::vector<const Body *> pointers;
            for (const auto &sheet : sheets) pointers.push_back(sheet.get());
            BodyHistory history;
            Body body = sewSheets(pointers, sketchConnectionTolerance(), false, &history).body;
            const ForgeBody result = Kernel::publishBody(std::move(body));
            registerDeclaredHistory(result, sheets, std::move(history));
            return result;
        }
        ExtrusionProvenance origins;
        ForgeBody result = solid(profile.regions.front(), origins);
        for (std::size_t i = 1; i < profile.regions.size(); ++i) {
            const auto next = solid(profile.regions[i], origins);
            result = unitedAreas(result, next, !areas.isEmpty());
        }
        return result;
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Estrusione non riuscita: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

ForgeBody forgeRevolution(const SketchObject &sketch, int axis, double angleDegrees, QString *error, const QVector<SketchRegionRef> &areas) {
    QPointF point, direction;
    if (!sketchRevolutionAxis(sketch, axis, point, direction, error)) return nullptr;
    return forgeRevolution(sketch, point, direction, angleDegrees, error, areas);
}

static ForgeBody declaredRevolutionRoot(Body body, const RevolutionProvenance &provenance,
                                         const std::vector<std::string> &keys, const SplitParents &parents) {
    BodyHistory history = makeHistory({}, body);
    FaceAliases labels(std::size_t(history.resultSize(EntityKind::Face)));
    for (const auto &origin : provenance.faces) {
        if (!body.contains(origin.face)) throw std::logic_error("rivoluzione: faccia dichiarata non valida");
        std::string label;
        if (origin.role == RevolutionFaceRole::Start) label = "cap.start";
        else if (origin.role == RevolutionFaceRole::End) label = "cap.end";
        else {
            if (origin.source < 0 || origin.source >= int(keys.size())) throw std::logic_error("rivoluzione: tratto sorgente non valido");
            const auto &key = keys[std::size_t(origin.source)];
            label = "side." + key;
            declareSplitParents(labels[std::size_t(origin.face.index)], key, parents);
        }
        labels[std::size_t(origin.face.index)].push_back(std::move(label));
        history.declareOrigins(EntityKind::Face, origin.face.index, {});
    }
    for (EdgeId e : body.edges()) history.declareOrigins(EntityKind::Edge, e.index, {});
    for (VertexId v : body.vertices()) history.declareOrigins(EntityKind::Vertex, v.index, {});
    const ForgeBody result = Kernel::publishBody(std::move(body));
    registerDeclaredHistory(result, {}, std::move(history), std::move(labels));
    return result;
}

bool sketchLineFromWorld(const SketchObject &sketch, const Vec3 &point, const Vec3 &direction, QPointF &linePoint,
                         QPointF &lineDirection, QString *error) {
    const Frame3 axes = sketchAxes(sketch);
    const Vec3 n = axes.zDir();
    const double scale = std::max(1.0, norm(point - axes.origin()));
    if (std::abs(dot(n, direction)) > 1.0e-9 || std::abs(dot(n, point - axes.origin())) > linearResolution() * scale) {
        setError(error, QStringLiteral("L'asse di rivoluzione deve stare nel piano dello schizzo."));
        return false;
    }
    const Vec3 xs = axes.xDir(), ys = axes.yDir();
    const QPointF d(dot(direction, xs), dot(direction, ys));
    const double length = std::hypot(d.x(), d.y());
    if (!(length > 0.0)) {
        setError(error, QStringLiteral("L'asse di rivoluzione non e' una retta valida."));
        return false;
    }
    linePoint = worldToSketch(point, sketch);
    lineDirection = d / length;
    return true;
}

ForgeBody forgeRevolution(const SketchObject &sketch, const QPointF &point, const QPointF &direction, double angleDegrees, QString *error,
                          const QVector<SketchRegionRef> &areas) {
    if (std::abs(angleDegrees) <= 1.0e-9) {
        setError(error, QStringLiteral("L'angolo di rivoluzione e' nullo."));
        return nullptr;
    }
    const int side = revolutionAreaSide(sketch, areas, point, direction, error);
    if (side == 0) return nullptr;
    // Il kernel vuole il profilo nel semipiano x >= 0 del piano XZ del suo
    // sistema, con l'asse lungo Z: coordinate (x, y) = (distanza dall'asse,
    // posizione lungo l'asse). E' un movimento rigido del piano (rotazione e
    // traslazione: archi e curve restano esatti e con lo stesso verso). Con il
    // profilo a sinistra dell'asse lo si percorre al contrario e l'angolo
    // cambia segno (la stessa rotazione).
    const QPointF axisDirection = side > 0 ? -direction : direction;
    const QPointF normal(axisDirection.y(), -axisDirection.x());  // a destra dell'asse
    const double angle = (side > 0 ? -angleDegrees : angleDegrees) * kPi / 180.0;
    const auto local = [&](const QPointF &q) {
        const QPointF r = q - point;
        double x = r.x() * normal.x() + r.y() * normal.y();
        // Estremi sull'asse entro la tolleranza di collegamento dello schizzo.
        if (std::abs(x) <= sketchConnectionTolerance()) x = 0.0;
        return QPointF(x, r.x() * axisDirection.x() + r.y() * axisDirection.y());
    };
    const auto localHandle = [&](const QPointF &q) {
        const QPointF r = q - point;
        return QPointF(r.x() * normal.x() + r.y() * normal.y(), r.x() * axisDirection.x() + r.y() * axisDirection.y());
    };
    SketchObject profileSketch = sketch;
    for (SketchSegment &segment : profileSketch.segments) segment = qMakePair(local(segment.first), local(segment.second));
    for (CurveObject &curve : profileSketch.curves) {
        for (QPointF &control : curve.controlPoints) control = local(control);
        for (QPair<QPointF, QPointF> &handles : curve.tangentHandles) handles = qMakePair(localHandle(handles.first), localHandle(handles.second));
    }
    try {
        std::vector<std::string> keys;
        const std::vector<ProfileSegment> segments = sketchSegmentsWithSources(profileSketch, &keys);
        const auto parents = splitProfileKeys(profileSketch, keys);
        Profile profile;
        if (areas.isEmpty()) profile = buildProfile(segments, sketchConnectionTolerance());
        else {
            // Le aree si riconoscono nello schizzo e si riportano nel sistema dell'asse.
            SketchAreaSelection selection;
            if (!selectSketchAreas(sketch, areas, selection, error)) return nullptr;
            for (Vec2 &p : selection.points) p = toVec(localHandle(QPointF(p.x(), p.y())));
            profile.regions = selectedRegions(segments, selection);
        }
        if (profile.regions.empty() && profile.chains.empty()) {
            setError(error, QStringLiteral("Lo schizzo non ha un profilo da far ruotare."));
            return nullptr;
        }
        const Frame3 axes = sketchAxes(sketch);
        const Vec3 xs = axes.xDir(), ys = axes.yDir();
        const Frame3 frame(sketchToWorld(point, sketch), axisDirection.x() * xs + axisDirection.y() * ys,
                           normal.x() * xs + normal.y() * ys);
        // Nessun contorno chiuso: le catene aperte diventano una superficie
        // (lamina), come nell'estrusione.
        RevolutionProvenance origins;
        if (profile.regions.empty()) {
            Body body = makeSheetRevolution(frame, profile.chains, angle, &origins);
            return declaredRevolutionRoot(std::move(body), origins, keys, parents);
        }
        const auto solid = [&](const ProfileRegion &region) {
            Body body = makeRevolution(frame, region, angle, &origins);
            return declaredRevolutionRoot(std::move(body), origins, keys, parents);
        };
        ForgeBody result = solid(profile.regions.front());
        for (std::size_t i = 1; i < profile.regions.size(); ++i)
            result = unitedAreas(result, solid(profile.regions[i]), !areas.isEmpty());
        return result;
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Rivoluzione non riuscita: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

ForgeBody forgePrimitive(const PrimitiveParameters &parameters, QString *error) {
    const QString invalid = primitiveError(parameters);
    if (!invalid.isEmpty()) {
        setError(error, invalid);
        return nullptr;
    }
    const Frame3 frame = primitiveAxes(parameters);
    const double *size = parameters.size;
    try {
        Body body;FaceAliases labels;
        switch (parameters.kind) {
        case PrimitiveKind::Box: body = makeBox(frame, size[0], size[1], size[2], &labels); break;
        case PrimitiveKind::Cylinder: body = makeCylinder(frame, size[0], size[1], &labels); break;
        case PrimitiveKind::Sphere: body = makeSphere(frame, size[0], &labels); break;
        case PrimitiveKind::Cone: body = makeCone(frame, size[0], size[1], size[2], &labels); break;
        case PrimitiveKind::Torus: body = makeTorus(frame, size[0], size[1], &labels); break;
        }
        return declaredRoot(std::move(body),std::move(labels));
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Primitiva non riuscita: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

bool forgeBlendHasEffect(const ForgeBody &base, const ForgeBody &result) {
    if (!base || !result) return false;
    const TopologyCounts a = base->counts(), b = result->counts();
    if (a.vertices != b.vertices || a.edges != b.edges || a.faces != b.faces) return true;
    try {
        const MassProperties first = massProperties(*base), second = massProperties(*result);
        const auto changed = [](double x, double y) {
            return std::fabs(x - y) > 1e-6 * std::max({1.0, std::fabs(x), std::fabs(y)});
        };
        return changed(first.area, second.area) || changed(first.volume, second.volume);
    } catch (const std::exception &) {
        return true;
    }
}

namespace {

// Micro-geometrie (fk_micro) attorno agli spigoli di un raccordo fallito:
// facce dei loro lati o che toccano i loro vertici, spigoli scelti o che ne
// toccano i vertici. Testo da aggiungere all'errore, vuoto se non ce ne sono.
QString microFeatureHint(const Body &body, const std::vector<EdgeId> &edges) {
    // Anche l'anteprima passa di qui a ogni clic: sui corpi grandi (STEP con
    // migliaia di facce) l'analisi non e' gratuita, si lascia al comando.
    if (edges.empty() || body.faces().size() > 500) return {};
    std::set<int> faces, vertices, selected;
    for (EdgeId e : edges) {
        selected.insert(e.index);
        vertices.insert(body.edgeStart(e).index);
        vertices.insert(body.edgeEnd(e).index);
        for (FinId fin : {body.edge(e).forward, body.edge(e).backward})
            if (fin.valid()) faces.insert(body.finFace(fin).index);
    }
    const auto touches = [&](EdgeId e) { return vertices.count(body.edgeStart(e).index) || vertices.count(body.edgeEnd(e).index); };
    QStringList found;
    std::vector<MicroFeature> features;
    try {
        features = findMicroFeatures(body);
    } catch (const std::exception &) {
        return {};
    }
    // Prima le facce sottili, poi i giunti quasi tangenti, poi gli spigoli corti
    // (di solito i lati corti delle stesse facce sottili).
    std::stable_sort(features.begin(), features.end(), [](const MicroFeature &a, const MicroFeature &b) {
        const auto rank = [](MicroFeature::Kind kind) {
            return kind == MicroFeature::Kind::ThinFace ? 0 : kind == MicroFeature::Kind::NearTangentEdge ? 1 : 2;
        };
        return rank(a.kind) < rank(b.kind);
    });
    for (const MicroFeature &feature : features) {
        bool near = false;
        if (feature.kind == MicroFeature::Kind::ThinFace) {
            near = faces.count(feature.index) > 0;
            for (EdgeId e : faceBoundaryEdges(body, FaceId(feature.index))) near = near || touches(e) || selected.count(e.index);
            if (near) found << QStringLiteral("faccia sottile F%1 (%2 mm)").arg(feature.index).arg(feature.measure, 0, 'g', 2);
        } else {
            const EdgeId e(feature.index);
            near = selected.count(e.index) || touches(e);
            for (FinId fin : {body.edge(e).forward, body.edge(e).backward})
                near = near || (fin.valid() && faces.count(body.finFace(fin).index));
            if (!near) continue;
            if (feature.kind == MicroFeature::Kind::ShortEdge) found << QStringLiteral("spigolo corto E%1 (%2 mm)").arg(feature.index).arg(feature.measure, 0, 'g', 2);
            else found << QStringLiteral("spigolo quasi tangente E%1 (%2 gradi)").arg(feature.index).arg(feature.measure * 180.0 / M_PI, 0, 'g', 2);
        }
    }
    if (found.isEmpty()) return {};
    const int shown = std::min<int>(4, int(found.size()));
    QString list = found.mid(0, shown).join(QStringLiteral(", "));
    if (found.size() > shown) list += QStringLiteral(" e altre %1").arg(found.size() - shown);
    return QStringLiteral(". Le micro-geometrie vicine agli spigoli possono limitare l'operazione (%1). "
                          "Analisi → Micro-geometrie le evidenzia nella vista.").arg(list);
}

}

ForgeBody forgeBlend(const ForgeBody &base, const QVector<EdgePoint> &points, double size, bool chamfer, QString *error, const ChamferSpec &spec,
                     bool sameState) {
    if (!base) {
        setError(error, QStringLiteral("Il corpo da raccordare non ha geometria valida."));
        return nullptr;
    }
    if (points.isEmpty()) {
        setError(error, QStringLiteral("Nessuno spigolo scelto."));
        return nullptr;
    }
    std::vector<EdgeId> edges;
    try {
        {
            const auto &f = spec.fillet;
            if (chamfer && (f.mode != 0 || f.saddleRunout) && (spec.mode != 0 || spec.tangentRunout))
                throw std::domain_error("lo smusso avanzato richiede distanze uguali senza chiusura tangente");
            if (f.mode < 0 || f.mode > 3 || (f.mode == 2 && f.paths.isEmpty() && (f.radii.size() < 2 || f.radii.size() > 64)))
                throw std::domain_error("raccordo: parametri o numero di punti non validi");
            if (f.mode == 1 && f.conicControl == 0) {
                const int family = f.rho < .5 ? 0 : f.rho > .5 ? 2 : 1;
                if (family != f.conicType) throw std::domain_error("raccordo: coefficiente rho incompatibile con il tipo di conica");
            }
        }
        Box box;
        for (VertexId v : base->vertices()) box.add(base->vertex(v).point);
        for (FaceId f : base->faces()) box.add(faceBox(*base, f));
        const double reach = 1e-3 * std::max(1.0, box.diagonal());
        // Spigoli scelti e bordi delle facce scelte, nello stato attuale della base.
        if (spec.fillet.mode == 3) {
            if (points.size() != 2) {setError(error,QStringLiteral("Seleziona due facce dello stesso corpo."));return nullptr;}
            const auto state = sameState ? ReferenceState::Same : ReferenceState::Other;
            const FaceId a = resolveFaceReference(*base, points[0], reach, state), b = resolveFaceReference(*base, points[1], reach, state);
            if (!a.valid() || !b.valid() || (a == b && !base->isSheet())) {setError(error,QStringLiteral("Seleziona due facce valide o i due rami di una lamina autointersecante."));return nullptr;}
            for (EdgeId e : base->edges()) {
                const auto &edge = base->edge(e); if (base->isLaminar(e)) continue;
                const FaceId x = base->finFace(edge.forward), y = base->finFace(edge.backward);
                if ((x == a && y == b) || (x == b && y == a)) edges.push_back(e);
            }
            if (edges.empty() && base->isSheet()) {
                const auto pick = [](const EdgePoint &p) { return Vec3{p.x, p.y, p.z}; };
                BodyHistory declared;
                auto built = Kernel::publishBody(blendCrossingSheets(*base, a, pick(points[0]), b, pick(points[1]), size, &declared, chamfer));
                registerDeclaredHistory(built, {base}, std::move(declared));
                return built;
            }
            if (edges.empty()) {setError(error,QStringLiteral("Le due facce devono condividere un bordo: seleziona due facce adiacenti dello stesso corpo cucito."));return nullptr;}
        } else if (!resolveBlendEdges(*base, points, reach, edges, sameState ? ReferenceState::Same : ReferenceState::Other)) {
            setError(error, QStringLiteral("Uno degli spigoli o delle facce scelti non esiste in questo punto della storia: sceglili di nuovo."));
            return nullptr;
        }
        // Il riferimento associativo alla faccia si espande a ogni ricostruzione.
        // Applica anche qui l'esclusione usata dal picker, anche senza propagazione.
        if (spec.fillet.mode != 3 && std::any_of(points.begin(), points.end(),
                [](const EdgePoint &point) { return point.role == kEdgePointFaceBoundary; })) {
            edges.erase(std::remove_if(edges.begin(), edges.end(), [&](EdgeId e) {
                return smoothBlendEdge(*base, e);
            }), edges.end());
            if (edges.empty()) {
                setError(error, QStringLiteral("La faccia scelta ha solo giunzioni tangenti."));
                return nullptr;
            }
        }
        if (base->isSheet()) {
            edges.erase(std::remove_if(edges.begin(), edges.end(), [&](EdgeId e) { return base->isLaminar(e); }), edges.end());
            if (edges.empty()) {
                setError(error, QStringLiteral("Scegli uno spigolo condiviso da due facce cucite: i bordi liberi non sono raccordabili o smussabili."));
                return nullptr;
            }
        }
        Body result;
        BodyHistory declared;
        if (spec.fillet.mode == 1 || spec.fillet.mode == 2 || spec.fillet.saddleRunout) {
            const auto &f = spec.fillet;
            if (f.mode == 1 && (!(f.rho > 0 && f.rho < 1) || !std::isfinite(f.rho)))
                throw std::domain_error("coefficiente rho non valido");
            BlendProfileSpec profile;
            profile.chamfer = chamfer;
            profile.saddleRunout = f.saddleRunout;
            if (f.mode == 1) {
                profile.rho = f.rho;
                if (chamfer) {
                    if (!std::isfinite(spec.second) || spec.second <= 0.)
                        throw std::domain_error("smusso conico: la distanza al centro deve essere positiva");
                    profile.radii = {size, spec.second, size};
                }
                if (f.conicControl == 1) {profile.conicRadius = f.conicRadius;profile.conicFamily = f.conicType;}
            } else if (f.mode == 2) {
                profile.radii.assign(f.radii.begin(), f.radii.end());profile.smooth=f.smooth;profile.reverse=f.reverse;
                for(const auto &path:f.paths) {
                    BlendRadiusPath law; law.radii.assign(path.radii.begin(),path.radii.end());law.smooth=path.smooth;law.reverse=path.reverse;
                    for(int index:path.edges) {
                        if(index<0||index>=points.size()||points[index].role!=kEdgePointEdge)throw std::domain_error("raggio variabile: riferimento al bordo non valido");
                        const auto edge=resolveEdgeReference(*base,points[index],reach,sameState?ReferenceState::Same:ReferenceState::Other);
                        if(!edge.valid())throw std::domain_error("raggio variabile: bordo non piu disponibile");
                        law.edges.push_back(edge);
                    }
                    profile.paths.push_back(std::move(law));
                }
            }
            double reference = chamfer && f.mode == 1 ? std::max(size, spec.second) : size;
            if(f.mode==2) {
                for(double radius:f.radii) reference=std::max(reference,radius);
                for(const auto &path:f.paths) for(double radius:path.radii) reference=std::max(reference,radius);
            }
            result = blendProfileEdges(*base, edges, reference, profile, f.propagate, &declared);
        } else if (!chamfer || spec.mode == 0) {
            result = blendEdges(*base, edges, size, chamfer, &declared, spec.fillet.propagate, spec.tangentRunout && (chamfer || spec.fillet.mode == 0));
        } else {
            // Smusso asimmetrico: le distanze di ogni spigolo con la stessa regola di buildBlend.
            std::vector<ChamferSides> sides;
            for (EdgeId e : edges) {
                const Edge &edge = base->edge(e);
                const double t = 0.5 * (edge.range.lo + edge.range.hi);
                const Vec3 p = edge.curve->point(t);
                double normals[2][3];
                Vec3 outward[2];
                int k = 0;
                for (FinId fin : {edge.forward, edge.backward}) {
                    const Face &face = base->face(base->finFace(fin));
                    const SurfaceProjection projection = projectPoint(*face.surface, p);
                    const Vec3 n = normalAt(*face.surface, projection.u, projection.v);
                    outward[k] = face.sense ? n : -n;
                    normals[k][0] = outward[k].x();
                    normals[k][1] = outward[k].y();
                    normals[k][2] = outward[k].z();
                    ++k;
                }
                bool firstIsReference = true;
                double onReference = 0.0, onOther = 0.0;
                if (!chamferDistances(spec, size, normals[0], normals[1], firstIsReference, onReference, onOther, error)) return nullptr;
                sides.push_back({outward[firstIsReference ? 0 : 1], onReference, onOther});
            }
            result = chamferEdges(*base, edges, sides, &declared, spec.fillet.propagate, spec.tangentRunout);
        }
        ForgeBody built = Kernel::publishBody(std::move(result));
        if (!forgeBlendHasEffect(base, built)) {
            setError(error, QStringLiteral("%1 non riuscito: il calcolo non modifica il corpo; lo spigolo termina contro facce incompatibili.")
                                .arg(chamfer ? QStringLiteral("Smusso") : QStringLiteral("Raccordo")));
            return nullptr;
        }
        registerDeclaredHistory(built, {base}, std::move(declared));
        return built;
    } catch (const Kernel::BlendClosureError &failure) {
        const auto operation = chamfer ? QStringLiteral("Smusso") : QStringLiteral("Raccordo");
        const auto parameter = chamfer ? QStringLiteral("Distanza") : QStringLiteral("Raggio");
        setError(error, QStringLiteral("%1 non riuscito. %2 %3 mm. Il contatto supera il bordo terminale E%4 "
                                       "(corda %5 mm). Scarto di chiusura %6 mm. Verifica il gradino tra le facce "
                                       "adiacenti o la quota della lavorazione.")
                        .arg(operation,parameter).arg(size,0,'g',6).arg(failure.boundary.index)
                        .arg(failure.chord,0,'g',6).arg(failure.gap,0,'g',6));
        return nullptr;
    } catch (const Kernel::BlendContourError &failure) {
        // Gli indici del controllo si riferiscono al corpo scartato.
        // Evita di attribuire il difetto a bordi vicini del corpo iniziale.
        const auto hint = chamfer
            ? QStringLiteral("Smusso non riuscito. I contorni si incrociano o si sovrappongono. "
                             "Verifica lo spazio disponibile o riduci le distanze.")
            : QStringLiteral("Raccordo non riuscito. I contorni si incrociano o si sovrappongono. "
                             "Verifica lo spazio disponibile o riduci il raggio.");
        setError(error, QStringLiteral("%1 Dettagli del risultato provvisorio — %2")
                            .arg(hint, QString::fromUtf8(failure.what())));
        return nullptr;
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("%1 non riuscito: %2%3").arg(chamfer ? QStringLiteral("Smusso") : QStringLiteral("Raccordo"),
                                                                 QString::fromUtf8(failure.what()), microFeatureHint(*base, edges)));
        return nullptr;
    }
}

namespace {

// Lo strumento del taglio: il corpo, o una lamina piana grande sul piano di riferimento.
Body trimTool(const Body &sheet, const ForgeBody &tool, int plane) {
    if (tool) return *tool;
    Box box;
    for (VertexId v : sheet.vertices()) box.add(sheet.vertex(v).point);
    for (FaceId f : sheet.faces()) box.add(faceBox(sheet, f));
    const double reach = 10.0 * (box.diagonal() + norm(0.5 * (box.lo + box.hi))) + 10.0;
    return makePlaneSheet(sketchAxes(plane), reach);
}

double trimToolReach(const Body &body, const Vec3 &origin = Vec3()) {
    Box box;
    for (VertexId vertex : body.vertices()) box.add(body.vertex(vertex).point);
    for (FaceId face : body.faces()) box.add(faceBox(body, face));
    return 10.0 * (box.diagonal() + norm(0.5 * (box.lo + box.hi) - origin)) + 10.0;
}

}

ForgeBody forgeTrimSheet(const ForgeBody &sheet, const ForgeBody &tool, int plane, const EdgePoint &keep, QString *error) {
    if (!sheet) {
        setError(error, QStringLiteral("Il corpo da tagliare non ha geometria valida."));
        return nullptr;
    }
    try {
        const auto target=declaredSheet(sheet);
        const auto cutter=tool?tool:declaredConstruction([&](FaceAliases &labels){Body b=trimTool(*target,{},plane);labels={{"plane"}};return b;});
        return declaredModification({target,cutter},[&](BodyHistory &h){return trimSheet(*target,*cutter,Vec3(keep.x,keep.y,keep.z),scaledAccuracy(1e-6),&h);});
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Taglio non riuscito: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

ForgeBody forgeDivideSheet(const ForgeBody &sheet, const ForgeBody &tool, int plane, QString *error) {
    if (!sheet || !sheet->isSheet()) {
        setError(error, QStringLiteral("Scegli una superficie da dividere."));
        return nullptr;
    }
    try {
        const auto cutter = tool ? tool : declaredConstruction([&](FaceAliases &labels) {
            labels = {{"plane"}};
            return trimTool(*sheet, {}, plane);
        });
        BooleanOptions options;
        options.tolerance = scaledAccuracy(1e-6);
        BodyHistory history;
        auto geometry = Kernel::publishBody(partitionSheet(*sheet, *cutter, options, &history));
        const auto cutterAliases = constructionFaceAliases(cutter);
        const auto targetNames = cutterAliases.empty() ? nullptr : elementNamesOf(*sheet);
        std::map<std::string, int> faceNameCounts;
        if (targetNames)
            for (const auto &names : targetNames->faces)
                for (const auto &name : names) ++faceNameCounts[name];

        // Il nome storico identifica un tratto con un solo risultato.
        // Per i frammenti, anche la faccia sorgente deve avere un nome univoco
        // e la coppia tratto/faccia identificare un solo bordo.
        struct CutEdge {
            EdgeId edge;
            std::string source, face;
        };
        std::vector<CutEdge> candidates;
        std::map<std::string, int> counts;
        std::map<std::pair<std::string, std::string>, int> faceCounts;
        for (const EdgeId edge : cutterAliases.empty() ? std::vector<EdgeId>{} : geometry->edges()) {
            const auto &origins = history.origins(EntityKind::Edge, edge.index);
            std::set<std::string> sources, faces;
            int cutterOrigins = 0;
            for (const auto &link : origins) {
                if (link.operand == 0 && link.kind == EntityKind::Face
                    && link.relation == HistoryRelation::Generated && targetNames) {
                    const auto name = targetNames->primary(EntityKind::Face, link.index);
                    const auto found = faceNameCounts.find(name);
                    if (found != faceNameCounts.end() && found->second == 1) faces.insert(name);
                }
                if (link.operand != 1) continue;
                ++cutterOrigins;
                if (link.kind != EntityKind::Face || link.relation != HistoryRelation::Generated
                    || std::size_t(link.index) >= cutterAliases.size()) continue;
                for (const auto &label : cutterAliases[std::size_t(link.index)])
                    if (label.rfind("through.S", 0) == 0) sources.insert(label);
            }
            for (const auto &source : sources) {
                ++counts[source];
                for (const auto &face : faces) ++faceCounts[{source, face}];
            }
            const auto &built = geometry->edge(edge);
            if (sources.size() == 1 && cutterOrigins == 1 && origins.size() == 2
                && history.isDeclared(EntityKind::Edge, edge.index) && built.forward.valid() && built.backward.valid())
                candidates.push_back({edge, *sources.begin(), faces.empty() ? std::string() : *faces.begin()});
        }
        DeclaredAliases aliases;
        for (const auto &[edge, source, face] : candidates) {
            const bool uniqueSource = counts.at(source) == 1;
            const bool uniquePair = !face.empty() && faceCounts.at({source, face}) == 1;
            if (!uniqueSource && !uniquePair) continue;
            if (aliases.edges.empty()) aliases.edges.resize(std::size_t(history.resultSize(EntityKind::Edge)));
            auto &names = aliases.edges[std::size_t(edge.index)];
            if (uniqueSource) names.push_back(source);
            if (uniquePair) names.push_back("throughFace" + source.substr(7) + "@" + face);
        }
        registerDeclaredHistory(geometry, {sheet, cutter}, std::move(history), std::move(aliases));
        return geometry;
    } catch (const OperationCancelled &) {
        throw;
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Divisione non riuscita: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

ForgeBody forgeTrimBoth(const ForgeBody &first, const ForgeBody &second, const EdgePoint &firstKeep,
                        const EdgePoint &secondKeep, QString *error) {
    if (!first || !second) {
        setError(error, QStringLiteral("I due corpi da rifilare devono avere geometria valida."));
        return nullptr;
    }
    try {
        const auto a=declaredSheet(first),b=declaredSheet(second);
        const auto keptA=declaredModification({a,b},[&](BodyHistory &h){return trimSheet(*a,*b,Vec3(firstKeep.x,firstKeep.y,firstKeep.z),scaledAccuracy(1e-6),&h);});
        const auto keptB=declaredModification({b,a},[&](BodyHistory &h){return trimSheet(*b,*a,Vec3(secondKeep.x,secondKeep.y,secondKeep.z),scaledAccuracy(1e-6),&h);});
        return declaredModification({keptA,keptB},[&](BodyHistory &h){return sewSheets({keptA.get(),keptB.get()},scaledAccuracy(1e-6),false,&h).body;});
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Taglio reciproco non riuscito: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

ForgeBody forgeTrimPlaneTool(const ForgeBody &target, const Frame3 &frame, QString *error) {
    if (!target) {
        setError(error, QStringLiteral("Il corpo da tagliare non ha geometria valida."));
        return nullptr;
    }
    try {
        return declaredConstruction([&](FaceAliases &labels){Body b=makePlaneSheet(frame,trimToolReach(*target,frame.origin()));labels={{"plane"}};return b;});
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Piano di taglio non valido: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

ForgeBody forgeTrimSketchTool(const ForgeBody &target, const SketchObject &sketch, QString *error) {
    if (!target) {
        setError(error, QStringLiteral("Il corpo da tagliare non ha geometria valida."));
        return nullptr;
    }
    try {
        std::vector<std::string> keys;
        const std::vector<ProfileSegment> segments=sketchSegmentsWithSources(sketch,&keys);
        if (segments.empty()) throw std::domain_error("lo schizzo non contiene curve utilizzabili");
        const Profile profile = buildProfile(segments, sketchConnectionTolerance());
        const std::string sidePrefix = "through.S" + std::to_string(sketch.storyId) + ".";
        const Frame3 axes = sketchAxes(sketch);
        const double reach = trimToolReach(*target, axes.origin());
        const Frame3 frame(axes.origin() - reach * axes.zDir(), axes.zDir(), axes.xDir());
        std::vector<ForgeBody> cutters;
        for (const ProfileRegion &region : profile.regions) {
            ExtrusionProvenance origins;Body body=makeExtrusion(frame,region,2.0*reach,&origins);
            const auto solid=declaredExtrusionRoot(std::move(body),origins,keys,false,sidePrefix);
            std::vector<FaceId> sides;for(const auto &o:origins.faces)if(o.role==ExtrusionFaceRole::Side)sides.push_back(o.face);
            if(!sides.empty())cutters.push_back(declaredModification({solid},[&](BodyHistory &h){return facesAsSheet(*solid,sides,&h);}));
        }
        if(!profile.chains.empty()) {
            ExtrusionProvenance origins;Body body=makeSheetExtrusion(frame,profile.chains,2.0*reach,&origins);
            cutters.push_back(declaredExtrusionRoot(std::move(body),origins,keys,false,sidePrefix));
        }
        if (cutters.empty()) throw std::domain_error("lo schizzo non produce superfici di taglio");
        std::vector<const Body *> pointers;
        for(const auto &cutter:cutters)pointers.push_back(cutter.get());
        return declaredModification(cutters,[&](BodyHistory &h){return sewSheets(pointers,scaledAccuracy(1e-6),false,&h).body;});
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Schizzo di taglio non valido: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

static Vec3 projectionDirection(const Body &target, const SketchObject &sketch, bool reverse,
                                std::size_t &faceCount) {
    const Frame3 axes = sketchAxes(sketch);
    Box box;
    for (VertexId vertex : target.vertices()) box.add(target.vertex(vertex).point);
    const auto faces = target.faces();
    faceCount = faces.size();
    for (FaceId face : faces) box.add(faceBox(target, face));
    // Verso il corpo: dalla parte del piano dove sta il centro del suo box.
    const double side = dot(0.5 * (box.lo + box.hi) - axes.origin(), axes.zDir());
    Vec3 direction = side > 0.0 ? axes.zDir() : -1.0 * axes.zDir();
    return reverse ? -1.0 * direction : direction;
}

Vec3 forgeProjectionDirection(const Body &target, const SketchObject &sketch, bool reverse) {
    std::size_t faceCount;
    return projectionDirection(target, sketch, reverse, faceCount);
}

ForgeBody forgeProjectedCut(const ForgeBody &target, const SketchObject &sketch, int mode, bool reverse, QString *error, QString *summary) {
    if (!target) {
        setError(error, QStringLiteral("Il corpo da tagliare non ha geometria valida."));
        return nullptr;
    }
    try {
        std::vector<std::string> keys;
        const std::vector<ProfileSegment> segments = sketchSegmentsWithSources(sketch, &keys);
        if (segments.empty()) throw std::domain_error("lo schizzo non contiene curve utilizzabili");
        const Profile profile = buildProfile(segments, sketchConnectionTolerance());
        const Frame3 axes = sketchAxes(sketch);
        ProjectedCutReport report;
        const ProjectedCutMode cutMode = mode == 1 ? ProjectedCutMode::KeepInside : (mode == 2 ? ProjectedCutMode::SplitOnly : ProjectedCutMode::RemoveInside);
        BodyHistory declared;
        ProjectionOptions options;
        std::size_t faceCount;
        const Vec3 direction = projectionDirection(*target, sketch, reverse, faceCount);
        options.rays.availableMemory = NativeMemory::projectionMemoryProbe(segments.size(), faceCount);
        Body result = projectedProfileCut(*target, axes, profile.regions, profile.chains, direction,
                                          cutMode, &report, options, &declared);
        if (summary) {
            *summary = QStringLiteral("%1 tratti impressi, %2 su bordi esistenti (entro %5 mm), %3 pezzi di faccia tolti; scarto massimo %4 mm.")
                           .arg(report.cuts)
                           .arg(report.followedEdges)
                           .arg(report.removed)
                           .arg(report.deviation, 0, 'g', 3)
                           .arg(report.followedGap, 0, 'g', 3);
        }
        DeclaredAliases aliases;
        if (!report.edgeSources.empty()) {
            const auto targetNames = elementNamesOf(*target);
            const auto sourceFace = [&](FinId fin) -> int {
                if (!fin.valid()) return -1;
                const int face = result.finFace(fin).index;
                const auto &origins = declared.origins(EntityKind::Face, face);
                if (!declared.isDeclared(EntityKind::Face, face) || origins.size() != 1) return -1;
                const auto &origin = origins.front();
                return origin.operand == 0 && origin.kind == EntityKind::Face
                    && origin.relation != HistoryRelation::Generated ? origin.index : -1;
            };
            std::vector<int> counts(keys.size(), 0);
            std::map<std::pair<int, int>, int> faceCounts;
            for (const auto &[edge, source] : report.edgeSources) {
                ++counts.at(std::size_t(source));
                const auto &built = result.edge(edge);
                const int forward = sourceFace(built.forward);
                const int backward = sourceFace(built.backward);
                if (forward >= 0) ++faceCounts[{source, forward}];
                if (backward >= 0 && backward != forward) ++faceCounts[{source, backward}];
            }
            aliases.edges.resize(std::size_t(declared.resultSize(EntityKind::Edge)));
            for (const auto &[edge, source] : report.edgeSources) {
                auto &names = aliases.edges.at(std::size_t(edge.index));
                const auto suffix = ".S" + std::to_string(sketch.storyId) + "." + keys.at(std::size_t(source));
                if (counts.at(std::size_t(source)) == 1) names.push_back("projection" + suffix);

                // Entrambe le fin montate devono risalire alla stessa faccia.
                // Un bordo a un giunto non identifica un frammento di quella faccia.
                const auto &built = result.edge(edge);
                const int face = sourceFace(built.forward);
                if (targetNames && face >= 0 && face == sourceFace(built.backward)
                    && result.finFace(built.forward) != result.finFace(built.backward)
                    && faceCounts.at({source, face}) == 1) {
                    const auto name = targetNames->primary(EntityKind::Face, face);
                    if (!name.empty() && targetNames->find(EntityKind::Face, name) == std::vector<int>{face})
                        names.push_back("projectionFace" + suffix + "@" + name);
                }
                if (!names.empty()) declared.declareOrigins(EntityKind::Edge, edge.index, {});
            }
        }
        auto geometry = Kernel::publishBody(std::move(result));
        registerDeclaredHistory(geometry, {target}, std::move(declared), std::move(aliases));
        return geometry;
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Taglio con la proiezione dello schizzo non riuscito: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

QVector<ForgeCurve> forgeProjectedCurves(const ForgeBody &target, const SketchObject &sketch, bool reverse, QString *error, QString *summary) {
    QVector<ForgeCurve> result;
    if (!target) {
        setError(error, QStringLiteral("Il corpo su cui proiettare non ha geometria valida."));
        return result;
    }
    try {
        const std::vector<ProfileSegment> segments = forgeSketchSegments(sketch);
        if (segments.empty()) throw std::domain_error("lo schizzo non contiene curve utilizzabili");
        const Profile profile = buildProfile(segments, sketchConnectionTolerance());
        const Frame3 axes = sketchAxes(sketch);
        std::size_t faceCount;
        const Vec3 direction = projectionDirection(*target, sketch, reverse, faceCount);
        std::vector<const ProfileLoop *> loops;
        for (const ProfileRegion &region : profile.regions) {
            loops.push_back(&region.outer);
            for (const ProfileLoop &hole : region.holes) loops.push_back(&hole);
        }
        for (const ProfileLoop &chain : profile.chains) loops.push_back(&chain);
        std::vector<CurveSpan> spans;
        std::vector<std::size_t> loopEnd;  // primo tratto del loop successivo
        for (const ProfileLoop *loop : loops) {
            for (const ProfileSegment &segment : loop->segments) spans.push_back({embedCurve(segment.curve, axes), segment.range});
            loopEnd.push_back(spans.size());
        }
        ProjectionOptions options;
        options.rays.availableMemory = NativeMemory::projectionMemoryProbe(spans.size(), faceCount);
        const auto projected = projectCurves(*target, spans, direction, options);
        double deviation = 0.0;
        std::size_t next = 0;
        for (std::size_t end : loopEnd) {
            std::vector<ProjectedPiece> pieces;
            for (; next < end; ++next) pieces.insert(pieces.end(), projected[next].begin(), projected[next].end());
            for (const ProjectedChain &chain : joinProjectedPieces(pieces)) {
                deviation = std::max(deviation, chain.deviation);
                result.append(chain.curve);
            }
        }
        if (result.isEmpty()) throw std::domain_error("la proiezione dello schizzo non incontra il corpo");
        if (summary)
            *summary = QStringLiteral("%1 curve proiettate; scarto massimo %2 mm.").arg(result.size()).arg(deviation, 0, 'g', 3);
    } catch (const std::exception &failure) {
        result.clear();
        setError(error, QStringLiteral("Proiezione dello schizzo non riuscita: %1").arg(QString::fromUtf8(failure.what())));
    }
    return result;
}

namespace {
SheetPiece describeSheetPiece(const ForgeBody &geometry) {
    SheetPiece info;
    info.geometry = geometry;
    forgeTessellate(*geometry, 0, info.display);
    double largest = -1.;
    for (int k = 0; k + 2 < info.display.vertices.size(); k += 3) {
        const auto toPoint = [](const QVector3D &p) { return Vec3(p.x(), p.y(), p.z()); };
        const auto a = toPoint(info.display.vertices.at(k)), b = toPoint(info.display.vertices.at(k + 1)),
                   c = toPoint(info.display.vertices.at(k + 2));
        const double twiceArea = norm(cross(b - a, c - a));
        info.area += .5 * twiceArea;
        if (twiceArea > largest) {
            largest = twiceArea;
            const auto center = (a + b + c) / 3.;
            info.point = {center.x(), center.y(), center.z()};
        }
    }
    return info;
}

QVector<ForgeBody> splitTrimSurface(const ForgeBody &target, const ForgeBody &cutter) {
    std::vector<BodyHistory> histories;
    auto split = splitSheet(*target, *cutter, {}, &histories);
    if (split.empty()) throw std::domain_error("il taglio non ha prodotto regioni");
    QVector<ForgeBody> result;
    result.reserve(qsizetype(split.size()));
    for (std::size_t i = 0; i < split.size(); ++i) {
        auto piece = Kernel::publishBody(std::move(split[i]));
        registerDeclaredHistory(piece, {target, cutter}, std::move(histories[i]));
        result.append(std::move(piece));
    }
    return result;
}

QVector<QVector<ForgeBody>> splitTrimSurfaces(const QVector<ForgeBody> &operands, bool reciprocal) {
    if (operands.size() < 2 || std::any_of(operands.cbegin(), operands.cend(), [](const ForgeBody &body) { return !body; }))
        throw std::domain_error("servono una superficie da tagliare e almeno uno strumento valido");
    auto surfaces = operands;
    for (int i = 0; i < (reciprocal ? surfaces.size() : 1); ++i) surfaces[i] = declaredSheet(surfaces[i]);
    QVector<QVector<ForgeBody>> result;
    bool divided = false;
    for (int i = 0; i < (reciprocal ? surfaces.size() : 1); ++i) {
        QVector<ForgeBody> pieces{surfaces[i]};
        for (int j = 0; j < surfaces.size(); ++j) {
            if (i == j) continue;
            QVector<ForgeBody> next;
            for (const auto &piece : std::as_const(pieces)) {
                cancellationPoint();
                next += splitTrimSurface(piece, surfaces[j]);
            }
            pieces = std::move(next);
        }
        divided = divided || pieces.size() > 1;
        result.append(std::move(pieces));
    }
    if (!divided) throw std::domain_error("le superfici selezionate non dividono i corpi da rifilare");
    return result;
}
}

QVector<QVector<SheetPiece>> forgeTrimSurfacePieces(const QVector<ForgeBody> &operands, bool reciprocal, QString *error) {
    try {
        QVector<QVector<SheetPiece>> result;
        for (const auto &pieces : splitTrimSurfaces(operands, reciprocal)) {
            QVector<SheetPiece> described;
            for (const auto &piece : pieces) described.append(describeSheetPiece(piece));
            result.append(std::move(described));
        }
        return result;
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Taglio non riuscito: %1").arg(QString::fromUtf8(failure.what())));
        return {};
    }
}

QVector<int> forgeTrimRegionIndices(const QVector<ForgeBody> &pieces, const QVector<SpatialPoint> &points) {
    QVector<int> result;
    if (pieces.isEmpty()) return result;
    std::vector<const Body *> regions;
    regions.reserve(std::size_t(pieces.size()));
    for (const auto &piece : pieces) regions.push_back(piece.get());
    for (const auto &p : points) {
        const int index = int(detail::closestSheetPiece(regions, Vec3(p.x, p.y, p.z)));
        if (!result.contains(index)) result.append(index);
    }
    return result;
}

static QVector<int> retainedTrimIndices(const QVector<ForgeBody> &parts, const QVector<SpatialPoint> &marks,
                                        bool removeSelected, bool requireDistinct) {
    auto selected = forgeTrimRegionIndices(parts, marks);
    if ((removeSelected || requireDistinct) && selected.size() != marks.size())
        throw std::domain_error("alcune parti non sono più distinte. Riseleziona le parti");
    std::sort(selected.begin(), selected.end());
    if (!removeSelected) return selected;
    QVector<int> kept;
    for (int i = 0; i < parts.size(); ++i)
        if (!std::binary_search(selected.cbegin(), selected.cend(), i)) kept.append(i);
    return kept;
}

ForgeBody forgeTrimSurfaces(const QVector<ForgeBody> &operands, const QVector<QVector<SpatialPoint>> &regions,
                            bool reciprocal, QString *error, bool removeSelected) {
    try {
        if (regions.size() != operands.size())
            throw std::domain_error("le regioni scelte non corrispondono ai corpi selezionati");
        const auto split = splitTrimSurfaces(operands, reciprocal);
        QVector<ForgeBody> kept;
        for (int i = 0; i < split.size(); ++i) {
            const auto indices = retainedTrimIndices(split[i], regions[i], removeSelected, false);
            for (int index : indices) kept.append(split[i][index]);
        }
        if (kept.isEmpty()) throw std::domain_error("deve rimanere almeno una regione");
        if (kept.size() == 1) return kept.front();
        return forgeSew(kept, scaledAccuracy(1e-6), false, error);
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Taglio non riuscito: %1").arg(QString::fromUtf8(failure.what())));
        return {};
    }
}

ForgeBody forgeTrimSelected(const ForgeBody &sheet, const ForgeBody &tool, int plane,
                            const QVector<SpatialPoint> &regions, QString *error, bool removeSelected) {
    try {
        if (!sheet || regions.isEmpty()) throw std::domain_error("scegli almeno una parte");
        const auto target = declaredSheet(sheet);
        const auto cutter = tool ? tool : declaredConstruction([&](FaceAliases &labels) {
            labels = {{"plane"}};
            return trimTool(*target, {}, plane);
        });
        const auto split = splitTrimSurface(target, cutter);
        if (split.size() < 2) throw std::domain_error("lo strumento non divide il corpo");
        const auto indices = retainedTrimIndices(split, regions, removeSelected, true);
        if (indices.isEmpty()) throw std::domain_error("deve rimanere almeno una parte del corpo");
        QVector<ForgeBody> kept;
        for (int i : indices) kept.append(split[i]);
        if (kept.size() == 1) return kept.front();
        return forgeSew(kept, scaledAccuracy(1e-6), false, error);
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Taglio non riuscito: %1").arg(QString::fromUtf8(failure.what())));
        return {};
    }
}

ForgeBody forgeTrimSharedBoth(const QVector<ForgeBody> &targets, const ForgeBody &tool,
                              const QVector<QVector<SpatialPoint>> &regions, bool removeSelected, QString *error) {
    try {
        if (!tool || targets.isEmpty() || regions.size() != targets.size() + 1)
            throw std::domain_error("controlla le superfici e lo strumento comune");
        QVector<ForgeBody> results;
        for (int i = 0; i < regions.size(); ++i) {
            cancellationPoint();
            // Non intersecare mai due bersagli tra loro. Solo l'ultimo gruppo
            // viene suddiviso da più superfici, in ordine di selezione.
            const auto cutters = i < targets.size() ? QVector<ForgeBody>{targets[i], tool}
                                                   : QVector<ForgeBody>{tool} + targets;
            const auto parts = splitTrimSurfaces(cutters, false).front();
            const auto indices = retainedTrimIndices(parts, regions[i], removeSelected, true);
            QVector<ForgeBody> kept;
            for (int index : indices) kept.append(parts[index]);
            if (kept.isEmpty()) continue;
            const auto result = kept.size() == 1 ? kept.front() : forgeSew(kept, scaledAccuracy(1e-6), false, error);
            if (!result) return {};
            results.append(result);
        }
        if (results.isEmpty()) throw std::domain_error("deve rimanere almeno una parte");
        return forgeCollectTrim(results, error);
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Rifilo con strumento comune non riuscito: %1").arg(QString::fromUtf8(failure.what())));
        return {};
    }
}

ForgeBody forgeCollectTrim(const QVector<ForgeBody> &results, QString *error) {
    try {
        if (results.size() == 1) return results.front();
        std::vector<const Body *> raw;
        for (const auto &result : results) raw.push_back(result.get());
        // Nessuna cucitura fra bersagli diversi, anche se hanno bordi coincidenti.
        return declaredModification(std::vector<ForgeBody>(results.cbegin(), results.cend()),
                                    [&](BodyHistory &history) { return Body::collect(raw, &history); });
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Raccolta dei risultati non riuscita: %1").arg(QString::fromUtf8(failure.what())));
        return {};
    }
}

QVector<SheetPiece> forgeSheetPieces(const ForgeBody &sheet, const ForgeBody &tool, int plane, QString *error) {
    QVector<SheetPiece> result;
    if (!sheet) {
        setError(error, QStringLiteral("Il corpo da tagliare non ha geometria valida."));
        return result;
    }
    try {
        const auto target = declaredSheet(sheet);
        const auto cutter = tool ? tool : declaredConstruction([&](FaceAliases &labels) {
            labels = {{"plane"}};
            return trimTool(*target, {}, plane);
        });
        for (const auto &piece : splitTrimSurface(target, cutter)) result.append(describeSheetPiece(piece));
        if (result.size() < 2)
            setError(error, QStringLiteral("Lo strumento non interseca il corpo da tagliare oppure non lo divide in due regioni."));
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Taglio non riuscito: %1").arg(QString::fromUtf8(failure.what())));
        result.clear();
    }
    return result;
}

int forgeClosestSheetPiece(const QVector<SheetPiece> &pieces, const EdgePoint &point) {
    const Vec3 p(point.x, point.y, point.z);
    int closest = -1;
    double best = std::numeric_limits<double>::max();
    for (int k = 0; k < pieces.size(); ++k) {
        if (!pieces.at(k).geometry) continue;
        const Body &body = *pieces.at(k).geometry;
        double distance = std::numeric_limits<double>::max();
        for (FaceId face : body.faces()) {
            const SurfaceProjection projection = projectPoint(*body.face(face).surface, p);
            const double candidate = classifyPointOnFace(body, face, projection.point, 1e-7) != PointLocation::Outside
                ? projection.distance : distanceToFaceBoundary(body, face, p);
            distance = std::min(distance, candidate);
        }
        if (distance < best) best = distance, closest = k;
    }
    return closest;
}

ForgeBody forgeScale(const ForgeBody &base, double factor, int mode, const EdgePoint &point, QString *error) {
    if (!base) {
        setError(error, QStringLiteral("Il corpo da scalare non ha geometria valida."));
        return nullptr;
    }
    try {
        Vec3 center(point.x, point.y, point.z);
        if (mode == 0) center = Vec3();
        if (mode == 1) {
            if (base->isSheet()) {
                setError(error, QStringLiteral("Il baricentro vale per i solidi: per una superficie scegli l'origine o un punto."));
                return nullptr;
            }
            center = massProperties(*base).centroid;
        }
        return declaredModification({base},[&](BodyHistory &h){return scaleBody(*base,center,factor,&h);});
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Scala non riuscita: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

ForgeBody forgeExtendSheet(const ForgeBody &sheet, const QVector<EdgePoint> &points, double distance, bool linear, QString *error) {
    if (!sheet || !sheet->isSheet()) {
        setError(error, QStringLiteral("Si estendono solo le superfici (estrusioni di profili aperti)."));
        return nullptr;
    }
    if (points.isEmpty()) {
        setError(error, QStringLiteral("Nessun bordo scelto."));
        return nullptr;
    }
    try {
        Box box;
        for (VertexId v : sheet->vertices()) box.add(sheet->vertex(v).point);
        const double reach = 1e-3 * std::max(1.0, box.diagonal());
        std::vector<EdgeId> edges;
        for (const EdgePoint &point : points) {
            const EdgeId e = resolveEdgeReference(*sheet, point, reach);
            if (!e.valid()) {
                setError(error, QStringLiteral("Uno dei bordi scelti non esiste piu' nella superficie."));
                return nullptr;
            }
            if (std::find(edges.begin(), edges.end(), e) == edges.end()) edges.push_back(e);
        }
        return declaredModification({sheet},[&](BodyHistory &h){return extendSheet(*sheet,edges,distance,linear,&h);});
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Estensione non riuscita: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

ForgeBody forgeDraft(const ForgeBody &base, const QVector<EdgePoint> &points, const Vec3 &origin,
                     const Vec3 &direction, double angleDegrees, QString *error, bool constantRadius) {
    if (!base) { setError(error, QStringLiteral("Il corpo da sformare non ha geometria valida.")); return nullptr; }
    try {
        Box box;
        for (VertexId v : base->vertices()) box.add(base->vertex(v).point);
        std::vector<FaceId> faces;
        for (const EdgePoint &point : points) {
            const FaceId face = resolveFaceReference(*base, point, 1e-3 * std::max(1.0, box.diagonal()));
            if (!face.valid()) throw std::domain_error("una faccia scelta non esiste piu'");
            if (std::find(faces.begin(), faces.end(), face) == faces.end()) faces.push_back(face);
        }
        return declaredModification({base},[&](BodyHistory &h){
            const auto draft = constantRadius ? draftConstantRadius : draftFaces;
            return draft(*base,faces,origin,direction,angleDegrees*kPi/180.0,&h);
        });
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Sformo non riuscito: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

ForgeBody forgeThicken(const ForgeBody &base, const QVector<EdgePoint> &faces, double thickness, int side,
                       const Vec3 *direction, QString *error, BuildDiagnostic *diagnostic) {
    if (diagnostic) *diagnostic = {};
    if (!base) {
        setError(error, QStringLiteral("La superficie da ispessire non ha geometria valida."));
        return nullptr;
    }
    try {
        Box box;
        for (VertexId v : base->vertices()) box.add(base->vertex(v).point);
        const double reach = 1e-3 * std::max(1.0, box.diagonal());
        std::vector<FaceId> chosen;
        for (const EdgePoint &point : faces) {
            const FaceId f = resolveFaceReference(*base, point, reach);
            if (!f.valid()) {
                setError(error, QStringLiteral("Una delle facce scelte non esiste piu' nel corpo."));
                return nullptr;
            }
            if (std::find(chosen.begin(), chosen.end(), f) == chosen.end()) chosen.push_back(f);
        }
        ThickenOptions options;
        options.thickness = thickness;
        options.side = side == 1 ? ThickenSide::Backward : side == 2 ? ThickenSide::Both : ThickenSide::Forward;
        if (direction) {
            options.useDirection = true;
            options.direction = *direction;
        }
        return declaredModification({base},[&](BodyHistory &h){return thickenSheet(*base,chosen,options,&h);});
    } catch (const OffsetCurvatureError &failure) {
        reportCurvature(diagnostic, failure);
        setError(error, QStringLiteral("Spessore non riuscito: %1").arg(QString::fromUtf8(failure.what())));
    } catch (const ThickenCreaseError &failure) {
        if (diagnostic) {
            diagnostic->context = QStringLiteral("Spigolo vivo tra le facce da ispessire");
            appendDiagnosticCurve(*diagnostic, *failure.curve, failure.range);
        }
        setError(error, QStringLiteral("Spessore non riuscito: %1").arg(QString::fromUtf8(failure.what())));
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Spessore non riuscito: %1").arg(QString::fromUtf8(failure.what())));
    }
    return nullptr;
}

ForgeBody forgeShell(const ForgeBody &base, const QVector<EdgePoint> &points, double thickness, QString *error) {
    if (!base || base->isSheet()) {
        setError(error, QStringLiteral("Il guscio richiede un solido."));
        return nullptr;
    }
    if (!(thickness > 0.0)) {
        setError(error, QStringLiteral("Lo spessore del guscio deve essere maggiore di zero."));
        return nullptr;
    }
    try {
        Box box;
        for (VertexId v : base->vertices()) box.add(base->vertex(v).point);
        const double reach = 1e-3 * std::max(1.0, box.diagonal());
        std::vector<FaceId> removed;
        for (const EdgePoint &point : points) {
            const FaceId f = resolveFaceReference(*base, point, reach);
            if (!f.valid()) {
                setError(error, QStringLiteral("Una delle facce dell'apertura non esiste piu' nel corpo."));
                return nullptr;
            }
            if (std::find(removed.begin(), removed.end(), f) == removed.end()) removed.push_back(f);
        }
        return declaredModification({base},[&](BodyHistory &h){return shellBody(*base,removed,thickness,&h);});
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Guscio non riuscito: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

QVector<ForgeBody> forgeDeleteFacesSeparated(const ForgeBody &base, const QVector<EdgePoint> &points, QString *error) {
    QVector<ForgeBody> components;
    if (!base) {
        setError(error, QStringLiteral("Il corpo di partenza non ha geometria."));
        return components;
    }
    if (points.isEmpty()) {
        setError(error, QStringLiteral("Nessuna faccia da eliminare."));
        return components;
    }
    try {
        Box box;
        for (VertexId v : base->vertices()) box.add(base->vertex(v).point);
        const double reach = 1e-3 * std::max(1.0, box.diagonal());
        std::vector<FaceId> removed;
        for (const EdgePoint &point : points) {
            const FaceId f = resolveFaceReference(*base, point, reach);
            if (!f.valid()) {
                setError(error, QStringLiteral("Una delle facce scelte non esiste piu' nel corpo."));
                return components;
            }
            if (std::find(removed.begin(), removed.end(), f) == removed.end()) removed.push_back(f);
        }
        std::vector<FaceId> kept;
        for (FaceId f : base->faces())
            if (std::find(removed.begin(), removed.end(), f) == removed.end()) kept.push_back(f);
        if (kept.empty()) {
            setError(error, QStringLiteral("Non resta nessuna faccia: elimina il corpo invece delle facce."));
            return components;
        }
        // Due patch dello stesso supporto non devono conservare un bordo
        // puramente parametrico dopo la rimozione delle facce intermedie.
        const double cleanupTolerance = 1e-8 * std::max(1.0, box.diagonal());
        const auto extracted=declaredModification({base},[&](BodyHistory &h){return facesAsSheet(*base,kept,&h);});
        const auto result=declaredModification({extracted},[&](BodyHistory &h){return unifySameDomain(*extracted,cleanupTolerance,&h);});
        for(ShellId shell:result->shells()) {
            const auto &faces=result->shell(shell).faces;
            if(!faces.empty())components.append(declaredModification({result},[&](BodyHistory &h){return facesAsSheet(*result,faces,&h);}));
        }
        if (components.isEmpty()) setError(error, QStringLiteral("Non resta nessuna componente connessa."));
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Eliminazione delle facce non riuscita: %1").arg(QString::fromUtf8(failure.what())));
    }
    return components;
}

ForgeBody forgeDeleteFaces(const ForgeBody &base, const QVector<EdgePoint> &points, QString *error, int component) {
    const QVector<ForgeBody> separated = forgeDeleteFacesSeparated(base, points, error);
    if (separated.isEmpty()) return nullptr;
    if (component >= 0) {
        if (component < separated.size()) return separated.at(component);
        setError(error, QStringLiteral("La componente %1 non esiste piu' nel risultato.").arg(component + 1));
        return nullptr;
    }
    if (separated.size() == 1) return separated.first();
    std::vector<const Body *> bodies;
    bodies.reserve(std::size_t(separated.size()));
    for (const ForgeBody &part : separated) bodies.push_back(part.get());
    const std::vector<ForgeBody> operands(separated.begin(),separated.end());
    return declaredModification(operands,[&](BodyHistory &h){return sewSheets(bodies,0.0,false,&h).body;});
}

ForgeBody forgeOffsetFaces(const ForgeBody &base, const QVector<EdgePoint> &points, double distance, QString *error,
                           QString *summary, bool preserveSeams, BuildDiagnostic *diagnostic) {
    if (diagnostic) *diagnostic = {};
    if (!base) {
        setError(error, QStringLiteral("Il corpo di partenza non ha geometria."));
        return nullptr;
    }
    if (!std::isfinite(distance)) {
        setError(error, QStringLiteral("La distanza dell'offset deve essere finita."));
        return nullptr;
    }
    try {
        std::vector<FaceId> faces;
        if (points.isEmpty()) {
            faces = base->faces();
        } else {
            Box box;
            for (VertexId v : base->vertices()) box.add(base->vertex(v).point);
            const double reach = 1e-3 * std::max(1.0, box.diagonal());
            for (const EdgePoint &point : points) {
                const FaceId f = resolveFaceReference(*base, point, reach);
                if (!f.valid()) {
                    setError(error, QStringLiteral("Una delle facce scelte non esiste piu' nel corpo."));
                    return nullptr;
                }
                if (std::find(faces.begin(), faces.end(), f) == faces.end()) faces.push_back(f);
            }
        }
        // Distanza zero: estrazione esatta delle facce, con i bordi comuni
        // ancora condivisi. Nessuna approssimazione o rifilatura dell'offset.
        if (distance == 0.0) {
            Body copy = facesAsSheet(*base, faces);
            if (summary) *summary = QStringLiteral("%1 facce copiate").arg(faces.size());
            const ForgeBody result = Kernel::publishBody(std::move(copy));
            BodyHistory declared = makeHistory({base.get()}, *result);
            const auto built = result->faces();
            std::size_t next = 0;
            for (FaceId f : base->faces())
                if (std::find(faces.begin(), faces.end(), f) != faces.end()) {
                    if (next >= built.size()) throw std::logic_error("copia facce: mappa incoerente");
                    declared.declareOrigins(EntityKind::Face, built[next++].index, {{0, EntityKind::Face, f.index, HistoryRelation::Same}});
                }
            if (next != built.size()) throw std::logic_error("copia facce: mappa incompleta");
            registerDeclaredHistory(result, {base}, std::move(declared));
            return result;
        }
        OffsetResult result = offsetFaces(*base, faces, distance, linearResolution(), preserveSeams);
        if (summary) {
            *summary = result.shells == 1 ? QStringLiteral("una superficie cucita")
                                          : QStringLiteral("%1 superfici separate").arg(result.shells);
            if (result.sharpEdges > 0)
                *summary += QStringLiteral(" (%1 spigoli vivi tra le facce: li' le superfici a distanza si staccano)").arg(result.sharpEdges);
        }
        const ForgeBody geometry = Kernel::publishBody(std::move(result.body));
        registerDeclaredHistory(geometry, {base}, std::move(result.history));
        return geometry;
    } catch (const OffsetCurvatureError &failure) {
        reportCurvature(diagnostic, failure);
        setError(error, QStringLiteral("Offset non riuscito: %1").arg(QString::fromUtf8(failure.what())));
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Offset non riuscito: %1").arg(QString::fromUtf8(failure.what())));
    }
    return nullptr;
}

ForgeBody forgeSew(const QVector<ForgeBody> &sheets, double tolerance, bool solid, QString *error, QString *summary,
                  BuildDiagnostic *diagnostic) {
    if (diagnostic) *diagnostic = {};
    std::vector<const Body *> bodies;
    for (const ForgeBody &sheet : sheets) {
        if (!sheet) {
            setError(error, QStringLiteral("Una delle superfici non ha geometria."));
            return nullptr;
        }
        bodies.push_back(sheet.get());
    }
    if (bodies.empty()) {
        setError(error, QStringLiteral("Scegli le superfici da cucire."));
        return nullptr;
    }
    try {
        BodyHistory declared;
        const SewResult result=sewSheets(bodies,tolerance,solid,&declared);
        if (solid && !result.closed) {
            if (diagnostic && result.freeEdges > 0) {
                diagnostic->context = QStringLiteral("Bordi liberi dopo la cucitura (%1)").arg(result.freeEdges);
                for (EdgeId id : result.body.edges()) {
                    if (!result.body.isLaminar(id)) continue;
                    const Edge &edge = result.body.edge(id);
                    appendDiagnosticCurve(*diagnostic, *edge.curve, edge.range);
                }
            }
            setError(error, QStringLiteral("Le superfici non chiudono un volume: restano %1 bordi liberi. Disattiva \"Crea un solido\" "
                                           "per una superficie cucita, oppure chiudi i bordi aperti con altre superfici.").arg(result.freeEdges));
            return nullptr;
        }
        if (summary) {
            *summary = result.solid ? QStringLiteral("solido chiuso")
                                    : result.closed ? QStringLiteral("superficie chiusa")
                                                    : QStringLiteral("superficie con %1 bordi liberi").arg(result.freeEdges);
            if (result.shells > 1) *summary += QStringLiteral(", %1 parti non collegate").arg(result.shells);
        }
        const auto geometry=Kernel::publishBody(result.body);
        registerDeclaredHistory(geometry,std::vector<ForgeBody>(sheets.begin(),sheets.end()),std::move(declared));return geometry;
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Cucitura non riuscita: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

ForgeBody forgeBooleanWithHistory(const ForgeBody &first, const ForgeBody &second, Kernel::BooleanOperation operation) {
    Kernel::BodyHistory history;
    auto body = Kernel::booleanOperation(*first, *second, operation, {}, &history);
    const auto result = Kernel::publishBody(std::move(body));
    registerDeclaredHistory(result, {first, second}, std::move(history));
    return result;
}

ForgeBody forgeBoolean(const ForgeBody &first, const ForgeBody &second, ::BooleanOperation operation, QString *error) {
    if (!first || !second) {
        setError(error, QStringLiteral("Uno degli operandi non ha geometria valida."));
        return nullptr;
    }
    // Lamina con solido: il kernel tiene la parte della lamina dentro
    // (intersezione) o fuori (differenza) e rifiuta gli altri casi.
    try {
        const auto kind = Kernel::BooleanOperation(int(operation));
        ForgeBody geometry;
        try {
            geometry = forgeBooleanWithHistory(first, second, kind);
        } catch (const std::domain_error &) {
            if (operation != ::BooleanOperation::Union) throw;
            // L'unione e' commutativa, ma nei contatti tolleranti la scelta
            // della geometria condivisa puo' dipendere dall'ordine. Un solo
            // nuovo tentativo, con gli stessi budget e gli stessi controlli.
            // La genealogia registra l'ordine effettivo dei B-rep e viene
            // poi ricondotta agli operandi della feature tramite identita'.
            // OperationCancelled non e' intercettata da questo recupero.
            geometry = forgeBooleanWithHistory(second, first, kind);
        }
        if (geometry->faces().empty()) {
            setError(error, QStringLiteral("Il risultato dell'operazione e' vuoto: i due solidi non si sovrappongono."));
            return nullptr;
        }
        return geometry;
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("L'operazione booleana non e' riuscita: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

ForgeBody forgeImported(const QByteArray &data, QString *error) {
    try {
        if (data.startsWith("FBR1") || LinkedPart::linked(data)) {
            const auto start = LinkedPart::geometryOffset(data);
            auto result = Kernel::publishBody(Kernel::readBodyBinary(data.mid(start).toStdString()));
            registerImportedHistory(result);
            return result;
        }
        StepReadResult read = readStep(data.toStdString());
        if (read.bodies.empty()) {
            setError(error, QStringLiteral("Il corpo importato non contiene geometria."));
            return nullptr;
        }
        const auto body=Kernel::publishBody(std::move(read.bodies.front().body));
        registerImportedHistory(body);return body;
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Il corpo importato non si legge (%1).").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

static FaceId helixFaceReference(const Body &body, const EdgePoint &point) {
    Box box;
    for (VertexId v : body.vertices()) box.add(body.vertex(v).point);
    return resolveFaceReference(body, point, 1e-3 * std::max(1.0, box.diagonal()));
}

static bool forgeHelixBase(const Body &body, int source, const EdgePoint &point, HelixBase &base, QString *error,
                           FaceId targetFace = {}) {
    base = HelixBase();
    try {
        // Estensione lungo l'asse (dall'origine `from`) dei vertici e dei campioni degli edge della faccia.
        const auto axialRange = [&](FaceId f, const Vec3 &from, const Vec3 &axis, double &lo, double &hi) {
            lo = 1e300, hi = -1e300;
            for (LoopId l : body.face(f).loops)
                for (FinId fin : body.loopFins(l)) {
                    const Edge &e = body.edge(body.fin(fin).edge);
                    for (int i = 0; i <= 16; ++i) {
                        const double z = dot(e.curve->point(e.range.lo + e.range.length() * i / 16.0) - from, axis);
                        lo = std::min(lo, z), hi = std::max(hi, z);
                    }
                }
        };
        const auto circularAxis = [](const Surface &s, Vec3 &origin, Vec3 &axis) {
            if (s.type() == SurfaceType::Cylinder) {
                const Frame3 &f = static_cast<const CylindricalSurface &>(s).frame();
                origin = f.origin(), axis = f.zDir();
                return true;
            }
            if (s.type() == SurfaceType::Cone) {
                const Frame3 &f = static_cast<const ConicalSurface &>(s).frame();
                origin = f.origin(), axis = f.zDir();
                return true;
            }
            return false;
        };
        if (source == 1) {
            const EdgeId best = resolveEdgeReference(body, point, 1e300);
            if (!best.valid()) throw std::domain_error("nessuno spigolo");
            const Curve<3> *curve = body.edge(best).curve.get();
            while (curve->type() == CurveType::Trimmed) curve = static_cast<const TrimmedCurve<3> *>(curve)->basis().get();
            if (curve->type() != CurveType::Circle) {
                setError(error, QStringLiteral("Lo spigolo scelto non e' circolare."));
                return false;
            }
            const auto &circle = static_cast<const Circle<3> &>(*curve);
            base.origin = circle.center();
            base.axis = normalized(cross(circle.xAxis(), circle.yAxis()));
            base.radius = circle.radius();
            for (FinId fin : {body.edge(best).forward, body.edge(best).backward}) {
                if (!fin.valid()) continue;
                const FaceId f = body.finFace(fin);
                Vec3 origin, axis;
                if (!circularAxis(*body.face(f).surface, origin, axis)) continue;
                const Vec3 offset = base.origin - origin;
                if (norm(cross(axis, base.axis)) > 1e-9 || norm(offset - dot(offset, axis) * axis) > 1e-6) continue;
                double lo, hi;
                axialRange(f, base.origin, base.axis, lo, hi);
                if (std::fabs(lo) > std::fabs(hi)) base.axis = -base.axis, std::swap(lo, hi), lo = -lo, hi = -hi;
                base.length = std::fabs(hi) > std::fabs(lo) ? std::fabs(hi) : std::fabs(lo);
                break;
            }
        } else {
            const FaceId best = targetFace.valid() ? targetFace : helixFaceReference(body, point);
            if (!best.valid()) throw std::domain_error("il punto non sta su una faccia del corpo");
            const Surface &surface = *body.face(best).surface;
            Vec3 origin, axis;
            if (!circularAxis(surface, origin, axis)) {
                setError(error, QStringLiteral("La faccia scelta non e' cilindrica ne' conica."));
                return false;
            }
            double lo, hi;
            axialRange(best, origin, axis, lo, hi);
            base.origin = origin + lo * axis;
            base.axis = axis;
            base.length = hi - lo;
            if (surface.type() == SurfaceType::Cylinder) {
                base.radius = static_cast<const CylindricalSurface &>(surface).radius();
            } else {
                const auto &cone = static_cast<const ConicalSurface &>(surface);
                // Sul cono del kernel il raggio alla quota z lungo l'asse e' R + z tan(a).
                const double a = cone.semiAngle();
                base.radius = cone.referenceRadius() + lo * std::tan(a);
                base.hasTaper = true;
                base.taper = a;
                if (base.radius < 1e-9 && base.length > 0.0) {
                    base.origin = origin + hi * axis;
                    base.radius = cone.referenceRadius() + hi * std::tan(a);
                    base.axis = -axis;
                    base.taper = -a;
                }
            }
        }
        base.xRef = helixReference(base.axis);
        return true;
    } catch (const std::exception &failure) {
        setError(error, QString::fromUtf8(failure.what()));
        return false;
    }
}

ForgeCurve forgeBodyHelix(const Body &body, const HelixParameters &parameters, QString *error) {
    FaceId face;
    if (parameters.source == 2) {
        face = helixFaceReference(body, parameters.reference);
        if (!face.valid()) {
            setError(error, QStringLiteral("La faccia della base dell’elica non esiste più."));
            return nullptr;
        }
        const SurfaceType type = body.face(face).surface->type();
        if (type == SurfaceType::Revolution) {
            if (parameters.spiral) {
                setError(error, QStringLiteral("Scegli Elica per seguire la faccia di rivoluzione."));
                return nullptr;
            }
            const bool byTurns = parameters.mode == 1;
            const SurfaceHelixSpec spec{byTurns ? parameters.turns : parameters.pitch, byTurns,
                                        parameters.startAngle * kPi / 180.0, parameters.leftHanded, parameters.reverse};
            try {
                return std::make_shared<BSplineCurve<3>>(revolutionFaceHelix(body, face, spec));
            } catch (const OperationCancelled &) {
                throw;
            } catch (const std::exception &failure) {
                setError(error, QString::fromUtf8(failure.what()));
                return nullptr;
            }
        }
        if (type != SurfaceType::Cylinder && type != SurfaceType::Cone) {
            setError(error, QStringLiteral("Scegli una faccia cilindrica, conica o una fascia di rivoluzione."));
            return nullptr;
        }
    }
    HelixBase base;
    return forgeHelixBase(body, parameters.source, parameters.reference, base, error, face)
        ? helixCurve(parameters, base, error) : nullptr;
}

static bool resolveThreadBase(const Body &body, const EdgePoint &reference, ThreadFaceInfo &info,
                              HelixBase &base, QString *error) {
    info = {};
    try {
        const FaceId face = resolveFaceReference(body, reference, std::numeric_limits<double>::max());
        if (!face.valid()) throw std::domain_error("la faccia scelta non esiste piu'");
        const Face &data = body.face(face);
        if (data.surface && data.surface->type() == SurfaceType::Plane) {
            info.face = face.index;
            if (threadPlaneInfo(body,reference,info,base)) return true;
            setError(error,QStringLiteral("Scegli un punto interno alla faccia piana."));
            return false;
        }
        if (!data.surface || (data.surface->type() != SurfaceType::Cylinder && data.surface->type() != SurfaceType::Cone)) {
            setError(error, QStringLiteral("Scegli una faccia cilindrica o conica."));
            return false;
        }
        if (!forgeHelixBase(body, 2, reference, base, error, face)) return false;
        info.face=face.index;
        info.diameter = 2.0 * base.radius;
        info.length = base.length;
        info.taper = base.taper;
        info.conical = base.hasTaper;
        // La normale naturale di cilindro e cono punta radialmente all'esterno:
        // una faccia con verso opposto delimita quindi un foro.
        info.internal = !data.sense;
        return true;
    } catch (const std::exception &failure) {
        setError(error, QString::fromUtf8(failure.what()));
        return false;
    }
}

bool forgeThreadFaceInfo(const Body &body, const EdgePoint &reference, ThreadFaceInfo &info, QString *error) {
    HelixBase base;
    return resolveThreadBase(body,reference,info,base,error);
}

ForgeBody forgeThread(const ForgeBody &baseBody, const ThreadParameters &parameters, QString *error) {
    return forgeThread(baseBody,parameters,error,nullptr);
}

ForgeBody forgeThread(const ForgeBody &baseBody, const ThreadParameters &parameters, QString *error, const SketchObject *pointSketch,
                      QString *notice, int owner, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies) {
    if (wholeThreadSketch(parameters)) {
        setError(error,QStringLiteral("Risolvi prima i punti dello schizzo."));
        return nullptr;
    }
    if (!baseBody) {
        setError(error, QStringLiteral("Il corpo da filettare non ha geometria valida."));
        return nullptr;
    }
    if (baseBody->isSheet()) {
        setError(error, QStringLiteral("La filettatura richiede un solido."));
        return nullptr;
    }
    if (!(parameters.pitch > linearResolution()) || !std::isfinite(parameters.pitch)) {
        setError(error, QStringLiteral("Il passo della filettatura non e' valido."));
        return nullptr;
    }
    try {
        ThreadFaceInfo info;
        HelixBase base;
        if (parameters.throughHole && parameters.face.geometry != int(SurfaceType::Plane)) {
            if (!curvedThreadBase(*baseBody,parameters,info,base,error,owner,sketches,bodies)) return {};
            return drillThread(baseBody,info,base,parameters,nullptr,notice);
        }
        if (!resolveThreadBase(*baseBody, parameters.face, info, base, error)) return nullptr;
        if (info.planar) {
            if (parameters.legacySweep || !(parameters.holeDepth > 0 || parameters.throughHole))
                throw std::domain_error("scegli il centro del foro e la sua profondità");
            return drillThread(baseBody,info,base,parameters,pointSketch,notice);
        }
        if (parameters.holeDepth > 0 || parameters.throughHole)
            throw std::domain_error("il piano di foratura non è più disponibile");
        const bool taperedStandard = parameters.standard == 4 || parameters.standard == 5;
        if (taperedStandard && !info.conical) {
            setError(error, QStringLiteral("BSPT e NPT richiedono una faccia conica (conicita' nominale 1:16 sul diametro)."));
            return nullptr;
        }
        if (!taperedStandard && info.conical) {
            setError(error, QStringLiteral("Questo standard richiede una faccia cilindrica; per una faccia conica scegli BSPT o NPT."));
            return nullptr;
        }
        const double nominalTaper = std::atan(1.0 / 32.0);
        if (taperedStandard && std::fabs(std::fabs(info.taper) - nominalTaper) > 0.01) {
            setError(error, QStringLiteral("La conicita' della faccia non corrisponde a 1:16 sul diametro (BSPT/NPT)."));
            return nullptr;
        }

        double length = parameters.length > 0.0 ? parameters.length : base.length;
        if (!(length > linearResolution())) throw std::domain_error("lunghezza della faccia nulla");
        if (base.length > 0.0) length = std::min(length, base.length);
        double taper = base.hasTaper ? base.taper : 0.0;
        if (parameters.reverse) {
            base.origin = base.origin + base.length * base.axis;
            base.radius += base.length * std::tan(taper);
            base.axis = -base.axis;
            taper = -taper;
        }

        const double pitch = parameters.pitch;
        const double angle = (parameters.standard == 3 || parameters.standard == 4) ? 55.0
                           : parameters.standard == 6 ? 30.0
                           : parameters.standard == 7 ? 29.0 : 60.0;
        double depth = (parameters.standard == 3 || parameters.standard == 4) ? 0.6403 * pitch
                     : (parameters.standard == 6 || parameters.standard == 7) ? 0.5 * pitch
                     : (info.internal ? 0.54127 : 0.61343) * pitch;
        depth = std::min(depth, 0.45 * info.diameter);
        if (!(depth > linearResolution())) throw std::domain_error("profondita' del filetto nulla");

        const bool pilot = info.internal && parameters.standard == 0 && parameters.nominalDiameter > 0;
        if (pilot) {
            if (!std::isfinite(parameters.nominalDiameter) || !std::isfinite(parameters.manualPilot) || parameters.manualPilot < 0
                || parameters.pilotClass < 4 || parameters.pilotClass > 8)
                throw std::domain_error("diametro o classe del preforo non validi");
            const auto limits = threadPilot(parameters.nominalDiameter, pitch, parameters.pilotClass);
            if (!parameters.manualPilot && !limits.diameter)
                throw std::domain_error("passo o grado ISO non tabulato, imposta il diametro manuale");
            const double diameter = parameters.manualPilot > 0 ? parameters.manualPilot : limits.diameter;
            if (!(diameter > linearResolution() && diameter < parameters.nominalDiameter - linearResolution()))
                throw std::domain_error("scegli un preforo positivo e inferiore al diametro nominale");
            base.radius = diameter / 2;
            depth = (parameters.nominalDiameter - diameter) / 2;
            if (depth / std::sqrt(3.) >= 0.5 * pitch - linearResolution())
                throw std::domain_error("preforo troppo piccolo, le spire si sovrappongono");
        }
        if (!(length / pitch < std::numeric_limits<int>::max() / 64)) throw std::domain_error("numero di spire eccessivo");
        if ((!parameters.legacySweep || pilot) && !info.conical && parameters.standard <= 3) {
            const double half = depth * std::tan(0.5 * angle * kPi / 180.0);
            try {
                if (auto result = directThread(baseBody, info, base, parameters, length, depth, half, notice)) return result;
            } catch (const std::logic_error &) {
                // Il rifilo locale non e' riuscito. La booleana resta possibile
                // soltanto quando non deve ridimensionare anche il foro.
                if (pilot && std::abs(2 * base.radius - info.diameter) > linearResolution()) throw;
            }
        }
        if (pilot && std::abs(2 * base.radius - info.diameter) > linearResolution())
            throw std::domain_error("impossibile ricostruire il preforo al diametro richiesto. Verifica i bordi e la profondità del foro");

        // Per i filetti interni il tagliente oltrepassa le estremita', cosi'
        // non lascia una gola incompleta.  Su un filetto esterno, invece,
        // quell'eccedenza verrebbe unita al pezzo e produrrebbe due speroni
        // fuori dalla lunghezza richiesta.
        const double lead = info.internal ? 0.5 * pitch : 0.0;
        const Vec3 startOrigin = base.origin - lead * base.axis;
        const double startRadius = base.radius - lead * std::tan(taper);
        if (!(startRadius > depth * 0.1)) throw std::domain_error("raggio troppo piccolo per il passo scelto");
        HelixSpec spec;
        spec.frame = Frame3(startOrigin, base.axis, base.xRef);
        spec.radius = startRadius;
        spec.pitch = pitch;
        spec.turns = (length + 2.0 * lead) / pitch;
        spec.taper = taper;
        spec.leftHanded = parameters.leftHanded;
        auto helix = std::make_shared<const HelixCurve>(spec);
        const Vec3 start = helix->point(helix->domain().lo);
        const Vec3 tangent = normalized(helix->derivative(helix->domain().lo));
        const Vec3 radial = normalized(start - (startOrigin + dot(start - startOrigin, base.axis) * base.axis));
        // Il profilo metrico è quotato nella sezione assiale. Prolunga
        // gli stessi fianchi fino a sotto il preforo, senza restringerli
        // al passaggio sul diametro minore.
        const bool axial = info.internal && parameters.standard == 0 && !parameters.legacySweep;
        const Frame3 profileFrame(start, axial ? cross(base.axis,radial) : tangent, radial);

        std::vector<Vec2> polygon;
        double overlap = std::max(1.0e-5 * std::max(1.0, info.diameter), 0.04 * depth);
        if (axial) overlap = std::min(overlap,.5*(pitch*std::sqrt(3.)/2-depth));
        if (parameters.standard == 6 || parameters.standard == 7) {
            const double wide = 0.25 * pitch, narrow = 0.125 * pitch;
            polygon = {{-overlap, -wide}, {depth, -narrow}, {depth, narrow}, {-overlap, wide}};
        } else {
            const double half = axial ? (depth+overlap)/std::sqrt(3.)
                                      : std::min(0.45 * pitch, depth * std::tan(0.5 * angle * kPi / 180.0));
            polygon = {{-overlap, -half}, {depth, 0.0}, {-overlap, half}};
        }
        const Body cutter = sweptHelicalTool(helix, polygon, profileFrame);
        const auto tool=Kernel::publishBody(cutter);
        registerDeclaredHistory(tool,{baseBody},Kernel::detail::generatedFaces(*baseBody,*tool,{{0,EntityKind::Face,info.face,HistoryRelation::Generated}}));
        const auto result=forgeBooleanWithHistory(baseBody,tool,info.internal?Kernel::BooleanOperation::Subtract:Kernel::BooleanOperation::Unite);
        if (result->faces().empty()) throw std::domain_error("il filetto non interseca il corpo");
        return result;
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("La filettatura non e' riuscita: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

ForgeBody forgeSweep(const SketchObject &profileSketch, const std::vector<PathSegment> &path, int mode, QString *error, bool surface) {
    try {
        const std::vector<ProfileSegment> segments = forgeSketchSegments(profileSketch);
        if (segments.empty()) {
            setError(error, QStringLiteral("Il profilo dello sweep non contiene geometria."));
            return nullptr;
        }
        const Profile profile = buildProfile(segments, sketchConnectionTolerance());
        Frame3 frame;
        double height;
        forgeSketchFrame(profileSketch, 0.0, frame, height);
        const SweepOrientation orientation = mode == 1 ? SweepOrientation::Frenet : mode == 2 ? SweepOrientation::Fixed : SweepOrientation::MinimalTwist;
        if (surface) {
            // Lamina: i contorni (anche i fori) diventano tubi, le catene superfici.
            std::vector<ProfileLoop> loops;
            for (const ProfileRegion &region : profile.regions) {
                loops.push_back(region.outer);
                for (const ProfileLoop &hole : region.holes) loops.push_back(hole);
            }
            for (const ProfileLoop &chain : profile.chains) loops.push_back(chain);
            return declaredConstruction([&](FaceAliases &labels){return sweepSheet(frame, loops, path, orientation,&labels);});
        }
        if (!profile.regions.empty()) return declaredConstruction([&](FaceAliases &labels){return sweepRegions(frame, profile.regions, path, orientation,&labels);});
        return declaredConstruction([&](FaceAliases &labels){return sweepChains(frame, profile.chains, path, orientation,&labels);});
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Sweep non riuscito: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

// Sezione estratta: conserva le curve esatte e rifiuta una sezione non piana.
ForgeBody forgeSweep(const std::vector<PathSegment> &section, const std::vector<PathSegment> &inputPath, int mode, QString *error, bool surface) {
    try {
        if (section.empty() || inputPath.empty()) throw std::domain_error("scegli sezione e percorso");
        std::vector<Vec3> poles;
        Vec3 center;
        int count = 0;
        for (const auto &piece : section) {
            for (const auto &bezier : rationalBezierPieces(*piece.curve, piece.range))
                for (const auto &pole : bezier.poles()) poles.push_back(pole);
            for (int i = 0; i < 16; ++i) {
                center += piece.curve->point(piece.range.lo + piece.range.length() * i / 16.0);
                ++count;
            }
        }
        center /= double(count);
        auto path = alignPath(inputPath, center);
        const Vec3 origin = poles.front();
        Vec3 x, normal;
        double span = 0.0, area = 0.0;
        for (const auto &pole : poles) {
            const double length = norm(pole - origin);
            if (length > span) { span = length; x = pole - origin; }
        }
        if (span < 1e-9) throw std::domain_error("sezione degenere");
        x = normalized(x);
        for (const auto &pole : poles) {
            const Vec3 candidate = cross(x, pole - origin);
            if (norm(candidate) > area) { area = norm(candidate); normal = candidate; }
        }
        if (area < 1e-9 * std::max(1.0, span)) {
            const Vec3 tangent = normalized(path.front().curve->derivative(path.front().range.lo));
            normal = tangent - dot(tangent, x) * x;
            if (norm(normal) < 1e-9) throw std::domain_error("sezione parallela al percorso");
        }
        normal = normalized(normal);
        for (const auto &pole : poles)
            if (std::abs(dot(normal, pole - origin)) > 1e-6 * std::max(1.0, span))
                throw std::domain_error("la sezione deve essere piana; il percorso puo' essere 3D");
        const Frame3 frame(origin, normal, x);
        std::vector<ProfileSegment> segments;
        for (const auto &piece : section) {
            const auto image = planarImage(*piece.curve, piece.range, frame);
            if (!image.curve) throw std::domain_error("sezione degenere");
            segments.push_back({image.curve,image.range,int(segments.size())});
        }
        const Profile profile = buildProfile(segments, sketchConnectionTolerance());
        const SweepOrientation orientation = mode == 1 ? SweepOrientation::Frenet : mode == 2 ? SweepOrientation::Fixed : SweepOrientation::MinimalTwist;
        if (surface) {
            std::vector<ProfileLoop> loops = profile.chains;
            for (const auto &region : profile.regions) {
                loops.push_back(region.outer);
                for (const auto &hole : region.holes) loops.push_back(hole);
            }
            return declaredConstruction([&](FaceAliases &labels){return sweepSheet(frame, loops, path, orientation,&labels);});
        }
        if (!profile.regions.empty()) return declaredConstruction([&](FaceAliases &labels){return sweepRegions(frame, profile.regions, path, orientation,&labels);});
        return declaredConstruction([&](FaceAliases &labels){return sweepChains(frame, profile.chains, path, orientation,&labels);});
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Sweep non riuscito: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

static std::vector<LoftContact> loftContacts(const QVector<QPair<ForgeBody, EdgePoint>> &references) {
    std::vector<LoftContact> contacts;
    for (const auto &[body, reference] : references) {
        if (!body) throw std::domain_error("il corpo della faccia adiacente non esiste");
        Box box;
        for (VertexId vertex : body->vertices()) box.add(body->vertex(vertex).point);
        const FaceId face = resolveFaceReference(*body, reference, 1e-3 * std::max(1.0, box.diagonal()));
        if (!face.valid()) throw std::domain_error("una faccia adiacente non esiste piu'");
        contacts.push_back({body, face});
    }
    return contacts;
}

static void loftEndConditions(LoftOptions &options, int start, int end, double startInfluence, double endInfluence,
                             const QVector<QPair<ForgeBody, EdgePoint>> &startFaces,
                             const QVector<QPair<ForgeBody, EdgePoint>> &endFaces) {
    if (start < 0 || start > 3 || end < 0 || end > 3) throw std::domain_error("continuita' dei profili non valida");
    if ((start == 3 && startFaces.isEmpty()) || (end == 3 && endFaces.isEmpty()))
        throw std::domain_error("scegli le facce adiacenti per la tangenza al profilo");
    options.startContinuity = start == 3 ? 1 : start;
    options.endContinuity = end == 3 ? 1 : end;
    options.startInfluence = startInfluence;
    options.endInfluence = endInfluence;
    if (start == 3) options.startFaces = loftContacts(startFaces);
    if (end == 3) options.endFaces = loftContacts(endFaces);
}

ForgeBody forgeLoft(const QVector<SketchObject> &sketches, const QVector<SketchObject> &guideSketches, bool ruled,
                    int startContinuity, int endContinuity, int guideContinuity, double guideInfluence, double startInfluence,
                    double endInfluence, QString *error, bool surface,
                    const QVector<QPair<ForgeBody, EdgePoint>> &startFaces,
                    const QVector<QPair<ForgeBody, EdgePoint>> &endFaces,
                    const std::vector<LoftSection> &exactSections,
                    const std::vector<std::vector<PathSegment>> &exactGuides,
                    const std::vector<LoftGuideCondition> &guideConditions, bool startReverse, bool endReverse,
                    const QVector<LoftSectionCorrespondence> &correspondences, bool mergeTangentFaces,
                    const std::vector<LoftContact> &startPlanes, const std::vector<LoftContact> &endPlanes) {
    if (exactSections.empty() && sketches.size() < 2) {
        setError(error, QStringLiteral("Il loft richiede almeno due sezioni."));
        return nullptr;
    }
    try {
        std::vector<LoftSection> sections;
        int closedCount = 0;
        for (const SketchObject &sketch : sketches) {
            const Profile profile = buildProfile(forgeSketchSegments(sketch), sketchConnectionTolerance());
            LoftSection section;
            double height;
            forgeSketchFrame(sketch, 0.0, section.frame, height);
            if (profile.regions.size() == 1 && profile.regions.front().holes.empty() && profile.chains.empty()) {
                section.loop = profile.regions.front().outer;
                ++closedCount;
            } else if (profile.regions.empty() && profile.chains.size() == 1) {
                section.loop = profile.chains.front();
            } else {
                setError(error, QStringLiteral("Ogni sezione del loft (\"%1\") deve avere un solo contorno chiuso senza fori, o una sola catena.").arg(sketch.name));
                return nullptr;
            }
            sections.push_back(std::move(section));
        }
        if (!exactSections.empty()) {
            sections = exactSections;
            closedCount = 0;
            for (const auto &section : sections) {
                if (!section.path.empty()) {
                    const auto &a=section.path.front(), &b=section.path.back();
                    if (distance(a.curve->point(a.range.lo),b.curve->point(b.range.hi)) <= sketchConnectionTolerance()) ++closedCount;
                } else if (!section.loop.segments.empty()
                    && distance(section.loop.segments.front().start(),section.loop.segments.back().end()) <= sketchConnectionTolerance()) ++closedCount;
            }
        }
        const int pointCount=int(std::count_if(sections.begin(),sections.end(),[](const auto &s){return bool(s.point);}));
        if (closedCount != 0 && closedCount != int(sections.size())-pointCount) {
            setError(error, QStringLiteral("Le sezioni del loft devono essere tutte chiuse o tutte aperte."));
            return nullptr;
        }
        LoftOptions options;
        options.ruled = ruled;
        options.mergeTangentFaces = mergeTangentFaces;
        applyLoftCorrespondences(correspondences, sections, options);
        loftEndConditions(options, startContinuity==4?0:startContinuity, endContinuity==4?0:endContinuity,
                          startInfluence, endInfluence, startFaces, endFaces);
        if(startContinuity==4) {
            if(startPlanes.size()!=1)throw std::domain_error("scegli un piano tangente per la prima sezione");
            options.startContinuity=1;options.startFaces=startPlanes;
        }
        if(endContinuity==4) {
            if(endPlanes.size()!=1)throw std::domain_error("scegli un piano tangente per l'ultima sezione");
            options.endContinuity=1;options.endFaces=endPlanes;
        }
        options.startReverse = startReverse; options.endReverse = endReverse;
        options.guideConditions = guideConditions;
        options.guideContinuity = guideContinuity;
        options.guideInfluence = guideInfluence;
        options.startInfluence = startInfluence;
        options.endInfluence = endInfluence;
        for (const SketchObject &guide : guideSketches) {
            std::vector<PathSegment> path;
            QString pathError;
            if (!sketchPath(guide, path, &pathError)) {
                setError(error, QStringLiteral("Curva guida \"%1\" non valida: %2").arg(guide.name, pathError));
                return nullptr;
            }
            if (distance(path.front().curve->point(path.front().range.lo), path.back().curve->point(path.back().range.hi))
                <= sketchConnectionTolerance()) {
                setError(error, QStringLiteral("La curva guida \"%1\" deve essere una catena aperta.").arg(guide.name));
                return nullptr;
            }
            options.guides.push_back(std::move(path));
        }
        options.guides.insert(options.guides.end(),exactGuides.begin(),exactGuides.end());
        return declaredConstruction([&](FaceAliases &labels){return closedCount>0&&!surface?loftSolid(sections,options,&labels):loftSheet(sections,options,&labels);});
    } catch (const std::exception &failure) {
        QString detail = QString::fromUtf8(failure.what());
        const auto marker = [&](const QString &name) {
            const QString prefix = QStringLiteral("[[") + name + QStringLiteral("=");
            const int begin = detail.indexOf(prefix);
            if (begin < 0) return -1;
            const int end = detail.indexOf(QStringLiteral("]]"), begin);
            bool ok = false;
            const int value = end > begin ? detail.mid(begin + prefix.size(), end - begin - prefix.size()).toInt(&ok) : -1;
            return ok ? value : -1;
        };
        const int section = marker(QStringLiteral("loft-section"));
        const int guide = marker(QStringLiteral("loft-guide"));
        const QString sectionMarker = (section >= 0 ? QStringLiteral(" [[loft-section=%1]]").arg(section) : QString())
            + (guide >= 0 ? QStringLiteral(" [[loft-guide=%1]]").arg(guide) : QString());
        detail.remove(QRegularExpression(QStringLiteral("\\s*\\[\\[loft-(section|guide)=\\d+\\]\\]")));
        if (section >= 0 && section < sketches.size()) {
            const QString sectionName = sketches.at(section).name;
            const QString guideName = guide >= 0 && guide < guideSketches.size() ? guideSketches.at(guide).name : QStringLiteral("Guida %1").arg(guide + 1);
            if (detail.contains(QStringLiteral("non incontra una sezione")))
                detail = QStringLiteral("La curva guida \"%1\" non incontra la sezione \"%2\".%3").arg(guideName, sectionName, sectionMarker);
            else
                detail = QStringLiteral("%1 — sezione \"%2\".%3").arg(detail, sectionName, sectionMarker);
        }
        if (!(section >= 0 && section < sketches.size())) detail += sectionMarker;
        setError(error, QStringLiteral("Loft non riuscito: %1").arg(detail));
        return nullptr;
    }
}

QVector<int> loftGuideSequence(const ExtrusionObject &d) {
    const int total = d.loftGuides.size() + d.loftGuidePaths.size() + d.loftEdgeGuides.size();
    QVector<int> order = d.loftGuideOrder;
    if (order.isEmpty()) { for (int i = 0; i < total; ++i) order.append(i); return order; }
    if (order.size() != total) return {};
    QVector<bool> seen(total, false);
    for (int i : order) {
        if (i < 0 || i >= total || seen[i]) return {};
        seen[i] = true;
    }
    return order;
}

bool resolveLoftGuideProfileNormal(const ExtrusionObject &d, int guide, int owner,
    const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies, Vec3 &normal, QString *error) {
    const auto control = d.loftGuideCrossConditions.value(guide);
    if (control.mode != 1) return false;
    if (!control.references.isEmpty()) {
        ResolvedRef plane;
        QString reason;
        if (control.references.size() != 1
            || !resolveGeometryRef(control.references.front(), owner, sketches, bodies, plane, &reason) || !plane.hasPlane) {
            setError(error, QStringLiteral("Il riferimento deve essere un piano valido. %1").arg(reason).trimmed());
            return false;
        }
        normal = plane.direction;
        return true;
    }
    const int partial = guide - d.loftGuides.size();
    int sketch = -1;
    if (guide >= 0 && partial < 0) sketch = d.loftGuides.at(guide);
    else if (partial >= 0 && partial < d.loftGuidePaths.size()) sketch = d.loftGuidePaths.at(partial).sketch;
    else if (partial >= d.loftGuidePaths.size()) {
        const auto ref = d.loftEdgeGuides.value(partial - d.loftGuidePaths.size());
        if (ref.kind == 7) sketch = ref.index;
    }
    if (sketch < 0 || sketch >= sketches.size()) {
        setError(error, QStringLiteral("Scegli il piano del profilo per la curva 3D."));
        return false;
    }
    Frame3 frame;
    double height;
    forgeSketchFrame(sketches.at(sketch), 0.0, frame, height);
    normal = frame.zDir();
    return true;
}

ForgeBody forgeReferencedLoft(const ExtrusionObject &d, int owner, const QVector<SketchObject> &sketches,
                              const QVector<ExtrusionObject> &bodies, QString *error) {
    try {
    if(owner<0) owner=bodies.size();
    QVector<SketchObject> legacySections, guides;
    std::vector<LoftSection> sections;
    std::vector<std::vector<PathSegment>> edgeGuides;
    QVector<QPair<ForgeBody, EdgePoint>> faces[2];
    const auto getSketch = [&](int i) -> const SketchObject * {
        if (i < 0 || i >= sketches.size()) { setError(error,QStringLiteral("Uno schizzo del loft non esiste piu'.")); return nullptr; }
        return &sketches.at(i);
    };
    sections = resolveLoftSections(d,owner,sketches,bodies);
    for (int i : d.loftGuides) { const auto *s=getSketch(i); if (!s) return nullptr; guides.append(*s); }
    for (const auto &path : d.loftGuidePaths) {
        const auto *s=getSketch(path.sketch); if (!s) return nullptr;
        guides.append(sketchPathSubset(*s,path));
    }
    for (const auto &ref : d.loftEdgeGuides) {
        std::vector<PathSegment> path; QString reason;
        if (!geometryRefPath(ref,owner,sketches,bodies,path,&reason)) { setError(error,QStringLiteral("Guida: %1.").arg(reason)); return nullptr; }
        if (path.empty() || distance(path.front().curve->point(path.front().range.lo),path.back().curve->point(path.back().range.hi))<=sketchConnectionTolerance()) {
            setError(error,QStringLiteral("Una guida da bordo deve essere una catena aperta.")); return nullptr;
        }
        edgeGuides.push_back(std::move(path));
    }
    const auto conditionOrder = loftGuideSequence(d);
    const int guideCount = d.loftGuides.size() + d.loftGuidePaths.size() + d.loftEdgeGuides.size();
    if (conditionOrder.size() != guideCount || (!d.loftGuideContinuities.isEmpty() && d.loftGuideContinuities.size() != guideCount)
        || (!d.loftGuideInfluences.isEmpty() && d.loftGuideInfluences.size() != guideCount)
        || (!d.loftGuideCrossConditions.isEmpty() && d.loftGuideCrossConditions.size() != guideCount)) {
        setError(error, QStringLiteral("Le condizioni o l'ordine delle guide non sono validi.")); return nullptr;
    }
    std::vector<LoftGuideCondition> guideConditions;
    for (int index : conditionOrder) {
        LoftGuideCondition condition;
        condition.continuity = d.loftGuideContinuities.isEmpty() ? d.loftGuideContinuity : d.loftGuideContinuities[index];
        condition.influence = d.loftGuideInfluences.isEmpty() ? d.loftGuideInfluence : d.loftGuideInfluences[index];
        const auto control = d.loftGuideCrossConditions.value(index);
        condition.crossMode = control.mode; condition.reverse = control.reverse;
        if (control.mode == 1) {
            QString reason;
            if (!resolveLoftGuideProfileNormal(d, index, owner, sketches, bodies, condition.profileNormal, &reason)) {
                const int position = conditionOrder.indexOf(index);
                setError(error, QStringLiteral("Guida %1: %2 [[loft-guide=%3]]").arg(position + 1).arg(reason).arg(position));
                return nullptr;
            }
        } else if (control.mode == 2) {
            QVector<QPair<ForgeBody, EdgePoint>> contacts;
            for (const auto &ref : control.references) {
                int body = ref.index;
                if (ref.featureId) { body = -1; for (int j = 0; j < owner && j < bodies.size(); ++j)
                    if (bodies[j].featureId == ref.featureId) { body = j; break; } }
                if (ref.kind != 5 || body < 0 || body >= owner || body >= bodies.size() || !bodies[body].forgeBody) {
                    setError(error, QStringLiteral("Una faccia adiacente alla guida non esiste piu'.")); return nullptr;
                }
                contacts.append({bodies[body].forgeBody, ref.point});
            }
            condition.faces = loftContacts(contacts);
            if (condition.faces.empty()) { setError(error, QStringLiteral("Scegli le facce adiacenti alla guida.")); return nullptr; }
        } else if (control.mode != 0) { setError(error, QStringLiteral("Condizione trasversale della guida non valida.")); return nullptr; }
        guideConditions.push_back(std::move(condition));
    }
    if (!d.loftGuideOrder.isEmpty()) {
        const auto order = loftGuideSequence(d);
        if (order.size() != guides.size() + int(edgeGuides.size())) {
            setError(error,QStringLiteral("L’ordine delle guide non è valido.")); return nullptr;
        }
        std::vector<std::vector<PathSegment>> all;
        for (const auto &guide : guides) {
            std::vector<PathSegment> path; QString reason;
            if (!sketchPath(guide, path, &reason)) { setError(error,reason); return nullptr; }
            if (path.empty() || distance(path.front().curve->point(path.front().range.lo),path.back().curve->point(path.back().range.hi)) <= sketchConnectionTolerance()) {
                setError(error,QStringLiteral("Ogni guida deve essere una catena aperta.")); return nullptr;
            }
            all.push_back(std::move(path));
        }
        for (auto &path : edgeGuides) all.push_back(std::move(path));
        edgeGuides.clear();
        for (int index : order) edgeGuides.push_back(std::move(all[index]));
        guides.clear();
    }
    std::vector<LoftContact> planes[2];
    for (int side=0; side<2; ++side) {
        const int mode=side==0?d.loftStartContinuity:d.loftEndContinuity;
        if(mode==4) {
            const auto &refs=side==0?d.loftStartFaces:d.loftEndFaces;
            if(refs.size()!=1){setError(error,QStringLiteral("Scegli un piano tangente per la sezione."));return nullptr;}
            ResolvedRef resolved;QString reason;
            if(!resolveGeometryRef(refs.front(),owner,sketches,bodies,resolved,&reason)||!resolved.hasPlane) {
                setError(error,reason.isEmpty()?QStringLiteral("Il riferimento non e' un piano."):reason);return nullptr;
            }
            const Vec3 normal=resolved.direction;
            const Vec3 axis=std::fabs(normal.x())<0.8?Vec3(1,0,0):Vec3(0,1,0);
            LoftContact contact;contact.plane=Frame3(resolved.point,normal,axis-dot(axis,normal)*normal);
            planes[side].push_back(std::move(contact));continue;
        }
        if (mode!=3) continue;
        for (const auto &ref : side==0?d.loftStartFaces:d.loftEndFaces) {
            int i=ref.index;
            if (ref.featureId) { i=-1; for(int j=0;j<owner && j<bodies.size();++j) if(bodies.at(j).featureId==ref.featureId) {i=j;break;} }
            if (ref.kind!=5 || i<0 || i>=owner || i>=bodies.size() || !bodies.at(i).forgeBody) {
                setError(error,QStringLiteral("Una faccia tangente del loft non esiste piu'.")); return nullptr;
            }
            faces[side].append({bodies.at(i).forgeBody,ref.point});
        }
    }
        const auto result = forgeLoft(legacySections,guides,d.loftRuled,d.loftStartContinuity,d.loftEndContinuity,d.loftGuideContinuity,
                         d.loftGuideInfluence,d.loftStartInfluence,d.loftEndInfluence,error,d.loftSurface,faces[0],faces[1],sections,edgeGuides,guideConditions,d.loftStartReverse,d.loftEndReverse,d.loftCorrespondences,d.loftMergeTangentFaces,planes[0],planes[1]);
        if (!result && error) *error = namedLoftError(*error,d,sketches,bodies);
        return result;
    } catch (const std::exception &failure) { setError(error,namedLoftError(QString::fromUtf8(failure.what()),d,sketches,bodies)); return nullptr; }
}

ForgeBody forgeRuledSurface(const std::vector<PathSegment> &first, const std::vector<PathSegment> &second, QString *error,
                           int startContinuity, int endContinuity, double startInfluence, double endInfluence,
                           const QVector<QPair<ForgeBody, EdgePoint>> &startFaces,
                           const QVector<QPair<ForgeBody, EdgePoint>> &endFaces, bool startReverse, bool endReverse) {
    if (first.empty() || second.empty()) {
        setError(error, QStringLiteral("Scegli le due curve della superficie rigata."));
        return nullptr;
    }
    try {
        LoftOptions options;
        options.startReverse = startReverse; options.endReverse = endReverse;
        loftEndConditions(options, startContinuity, endContinuity, startInfluence, endInfluence, startFaces, endFaces);
        return declaredConstruction([&](FaceAliases &labels){return ruledSurface(first, second, options,&labels);});
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Superficie rigata non riuscita: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

ForgeBody forgeBoundarySurface(const std::vector<PathSegment> &segments, QString *error) {
    if (segments.empty()) {
        setError(error, QStringLiteral("Scegli le curve del contorno."));
        return nullptr;
    }
    try {
        return declaredConstruction([&](FaceAliases &labels){return boundarySheet(segments,scaledAccuracy(1e-9),&labels);});
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Superficie tra curve non riuscita: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

ForgeBody forgeFillSurface(const std::vector<PathSegment> &boundary, const std::vector<PathSegment> &guides,
                           const QVector<QPair<ForgeBody, EdgePoint>> &contacts, int continuity, double influence, double guideWeight,
                           QString *error, QString *notice, const QVector<double> &faceInfluences, int shapeFace, double shapeWeight, const QVector<int> &faceContinuities, bool boundaryPatch, const std::vector<Kernel::BoundaryProfile> &profiles) {
    if (boundary.empty() && contacts.size() != 3) {
        setError(error, QStringLiteral("Scegli le curve del contorno."));
        return nullptr;
    }
    try {
        if (!faceInfluences.isEmpty() && faceInfluences.size() != contacts.size()) {
            setError(error, QStringLiteral("Numero di influenze diverso dal numero di facce adiacenti.")); return nullptr;
        }
        if(!faceContinuities.isEmpty()&&faceContinuities.size()!=contacts.size()){setError(error,QStringLiteral("Numero di continuita diverso dai supporti."));return nullptr;}
        std::vector<FillContact> faces;
        for (const auto &[body, reference] : contacts) {
            if (!body) {
                setError(error, QStringLiteral("Il corpo di una faccia adiacente non ha geometria."));
                return nullptr;
            }
            Box box;
            for (VertexId v : body->vertices()) box.add(body->vertex(v).point);
            const FaceId face = resolveFaceReference(*body, reference, 1e-3 * std::max(1.0, box.diagonal()));
            if (!face.valid()) {
                setError(error, QStringLiteral("Una delle facce adiacenti non esiste piu'."));
                return nullptr;
            }
            faces.push_back({body, face, faceInfluences.isEmpty() ? -1.0 : faceInfluences[int(faces.size())],faceContinuities.isEmpty()?-1:faceContinuities[int(faces.size())]});
        }
        if (boundaryPatch && faces.empty() && guides.empty() && !profiles.empty()) {
            if (auto patch = boundaryFreePatch(boundary, profiles, scaledAccuracy(1e-9))) {
                if (notice) *notice = QStringLiteral("Tangenza G1 sui profili selezionati.");
                return declaredRoot(std::move(*patch), {{"patch"}});
            }
        }
        if (boundaryPatch && faces.size() == 1 && guides.empty()) {
            const auto &contact = faces.front();
            const int order = contact.continuity < 0 ? continuity : contact.continuity;
            const double strength = contact.influence < 0. ? influence : contact.influence;
            if (auto patch = boundaryContactPatch(boundary, *contact.body, contact.face, order, strength, scaledAccuracy(1e-9), profiles)) {
                if (notice) *notice = profiles.empty() ? QStringLiteral("Raccordo G%1 sul bordo della faccia adiacente.").arg(order)
                                                       : QStringLiteral("Raccordo Bézier con continuità per profilo.");
                return declaredRoot(std::move(*patch), {{"patch"}});
            }
        }
        FillOptions options;
        options.profiles = profiles;
        options.continuity = continuity;
        options.influence = influence;
        options.guideWeight = guideWeight;
        options.shapeContact = shapeFace; options.shapeWeight = shapeWeight;
        FillReport report;
        FaceAliases labels;
        Body result = fillSurface(boundary,guides,faces,options,&report,&labels);
        if (boundaryPatch && report.contactPieces == 0) {
            // Un G0 esplicito può disattivare l'ultimo contatto ereditato.
            if (!profiles.empty() && std::none_of(profiles.begin(), profiles.end(), [](const auto &p){ return p.continuity == 1; }))
                return forgeBoundarySurface(boundary, error);
            setError(error, QStringLiteral("Scegli una faccia adiacente che condivida un bordo del contorno."));
            return nullptr;
        }
        if (notice) {
            QStringList parts;
            parts << QStringLiteral("contorno entro %1 mm").arg(report.boundaryDeviation, 0, 'g', 2);
            if (!guides.empty() && guideWeight > 0.0) {
                parts << QStringLiteral("guide entro %1 mm").arg(report.guideDeviation, 0, 'g', 2);
                if (report.contactPieces > 0 && report.guideBlendDeviation > 0.0)
                    parts << QStringLiteral("%1 mm vicino ai bordi in tangenza").arg(report.guideBlendDeviation, 0, 'g', 2);
            }
            if (report.contactPieces > 0) {
                parts << QStringLiteral("tangenza entro %1°").arg(report.tangentAngle * 180.0 / kPi, 0, 'g', 2);
                if (report.curvaturePieces > 0) parts << QStringLiteral("scarto di curvatura trasversale %1 1/mm").arg(report.curvatureDeviation, 0, 'g', 2);
            } else if (!contacts.isEmpty() && continuity > 0) {
                parts << QStringLiteral("nessun tratto del contorno sta sul bordo delle facce adiacenti");
            }
            QString text = parts.join(QStringLiteral(", ")) + QStringLiteral(".");
            for (const std::string &note : report.notes) text += QStringLiteral("\n") + QString::fromUtf8(note.c_str());
            *notice = text;
        }
        return declaredRoot(std::move(result),std::move(labels));
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Superficie di riempimento non riuscita: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

QVector<EdgePoint> forgeFillContactFaces(const std::vector<PathSegment> &boundary, const Body &body) {
    QVector<EdgePoint> result;
    double scale = 1.0;
    for (const PathSegment &segment : boundary) scale = std::max(scale, norm(segment.curve->point(segment.range.lo)));
    const double tolerance = 1e-5 * scale;
    QVector<int> faces;
    for (EdgeId e : body.edges()) {
        if (!body.isLaminar(e)) continue;
        const Edge &edge = body.edge(e);
        const Vec3 mid = edge.curve->point(0.5 * (edge.range.lo + edge.range.hi));
        bool onBoundary = false;
        for (const PathSegment &segment : boundary)
            if (projectPoint(*segment.curve, mid, segment.range).distance <= tolerance) onBoundary = true;
        if (!onBoundary) continue;
        const FinId fin = edge.forward.valid() ? edge.forward : edge.backward;
        const FaceId face = body.loop(body.fin(fin).loop).face;
        if (faces.contains(face.index)) continue;
        faces.append(face.index);
        result.append(faceReference(body, face, mid));
    }
    return result;
}

ForgeBody forgePlanarSketch(const SketchObject &sketch, QString *error) {
    try {
        const std::vector<ProfileSegment> segments = forgeSketchSegments(sketch);
        const Profile profile = buildProfile(segments, sketchConnectionTolerance());
        if (profile.regions.empty()) {
            setError(error, QStringLiteral("Lo schizzo \"%1\" non ha contorni chiusi.").arg(sketch.name));
            return nullptr;
        }
        Frame3 frame;
        double height;
        forgeSketchFrame(sketch, 0.0, frame, height);
        return declaredConstruction([&](FaceAliases &labels){return planarSheet(frame, profile.regions,&labels);});
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Superficie planare non riuscita: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

ForgeBody forgePlanarCurves(const std::vector<PathSegment> &segments, QString *error) {
    if (segments.empty()) {
        setError(error, QStringLiteral("Scegli i bordi della superficie planare."));
        return nullptr;
    }
    try {
        // Contorni: tratti collegati per gli estremi (unione per componenti).
        Box box;
        std::vector<Vec3> ends;
        for (const PathSegment &segment : segments) {
            ends.push_back(segment.curve->point(segment.range.lo));
            ends.push_back(segment.curve->point(segment.range.hi));
            box.add(ends[ends.size() - 2]);
            box.add(ends.back());
        }
        const double tolerance = sketchConnectionTolerance() * std::max(1.0, box.diagonal());
        std::vector<int> parent(segments.size());
        for (size_t i = 0; i < parent.size(); ++i) parent[i] = int(i);
        const std::function<int(int)> root = [&](int i) { return parent[i] == i ? i : parent[i] = root(parent[i]); };
        for (size_t i = 0; i < segments.size(); ++i)
            for (size_t j = i + 1; j < segments.size(); ++j)
                for (int a = 0; a < 2; ++a)
                    for (int b = 0; b < 2; ++b)
                        if (distance(ends[2 * i + a], ends[2 * j + b]) <= tolerance) parent[root(int(i))] = root(int(j));
        std::map<int, std::vector<PathSegment>> groups;
        for (size_t i = 0; i < segments.size(); ++i) groups[root(int(i))].push_back(segments[i]);
        std::vector<std::vector<PathSegment>> loops;
        for (auto &group : groups) loops.push_back(std::move(group.second));
        return declaredConstruction([&](FaceAliases &labels){return planarSheet(loops,tolerance,&labels);});
    } catch (const std::exception &failure) {
        setError(error, QStringLiteral("Superficie planare non riuscita: %1").arg(QString::fromUtf8(failure.what())));
        return nullptr;
    }
}

static void tessellateFaces(const Body &body, int quality, BodyDisplay &display,
                             const std::vector<FaceId> &faces) {
    display = {};
    display.quality = quality;
    Box box;
    for (VertexId v : body.vertices()) box.add(body.vertex(v).point);
    for (EdgeId e : body.edgeIds()) {
        const Edge &edge = body.edge(e);
        if (edge.curve) box.add(curveBox(*edge.curve, edge.range));
    }
    display.rayIndex = std::make_shared<RayFaceIndex>(body);
    box.add(display.rayIndex->bounds);
    if (box.isEmpty()) return;
    const double diagonal = std::max(box.diagonal(), 1e-9);
    TessellationOptions options;
    options.deflection = meshDeflection(diagonal, quality);
    options.angle = quality <= 0 ? 0.5 : quality == 1 ? 0.25 : 0.1;
    options.faces = faces;
    // La luce speculare amplifica la variazione della normale interna.
    if (quality > 0) options.normalInterpolationAngle = .05 * options.angle;
    const std::unique_ptr<SurfaceBatchEvaluator> accelerator = makeTessellationAccelerator();
    options.accelerator = accelerator.get();
    Tessellation mesh = tessellateForDisplay(body, options);
    display.failedFaces = mesh.failedFaces;
    qsizetype points = 0, corners = 0;
    for (const auto &face : mesh.faces) {
        points += qsizetype(face.points.size());
        corners += 3 * qsizetype(face.triangles.size());
    }

    // Confronto sui conteggi reali. Nessuna saldatura geometrica fra facce.
    MeshBuffer<QVector3D> positions, normals;
    std::optional<DisplayIndices> indices;
    if (DisplayIndices::worthwhile(points, corners)) {
        const bool pages = DisplayIndices::usePages(quality, points, corners);
        positions.prepare(points, pages);
        normals.prepare(points, pages);
        indices.emplace(points, corners, pages);
    } else {
        display.vertices.reserve(corners);
        display.normals.reserve(corners);
    }
    display.triangleFaces.reserve(corners / 3);
    display.faceIds.reserve(mesh.faces.size());
    display.faceLabelPoints.reserve(mesh.faces.size());
    for (FaceMesh &face : mesh.faces) {
        const qsizetype base = positions.size();
        if (indices) {
            for (std::size_t k = 0; k < face.points.size(); ++k) {
                positions.append(toDisplay(face.points[k]));
                normals.append(toDisplay(face.normals[k]));
            }
        }
        Vec3 labelPoint;
        double largest = -1.0;
        for (const std::array<int, 3> &triangle : face.triangles) {
            if (indices) {
                if (!validDisplayTriangle({positions.at(base + triangle[0]), positions.at(base + triangle[1]),
                                           positions.at(base + triangle[2])})) continue;
                for (int i : triangle) indices->append(base + i);
                display.triangleFaces.append(face.face.index);
            } else if (!appendDisplayTriangle(display, face, triangle)) continue;
            const Vec3 &a = face.points[std::size_t(triangle[0])];
            const Vec3 &b = face.points[std::size_t(triangle[1])];
            const Vec3 &c = face.points[std::size_t(triangle[2])];
            const double size = squaredNorm(cross(b - a, c - a));
            if (size > largest) {
                largest = size;
                labelPoint = (a + b + c) / 3.0;
            }
        }
        if (largest >= 0.0) {
            display.faceIds.append(face.face.index);
            display.faceLabelPoints.append(toDisplay(labelPoint));
        }
        face = {}; // libera subito punti double, UV e triangoli già convertiti
    }
    const qsizetype accepted = 3 * display.triangleFaces.size();
    if (indices) {
        if (accepted < corners) indices->squeeze();
        auto order = std::make_shared<const DisplayIndices>(std::move(*indices));
        display.vertices = DisplayVectors(std::move(positions), order);
        display.normals = DisplayVectors(std::move(normals), order);
        if (!DisplayIndices::worthwhile(points, accepted)) {
            display.vertices.writable();
            display.normals.writable();
        }
    } else if (accepted < corners) {
        display.vertices.writable().squeeze();
        display.normals.writable().squeeze();
    }
    if (accepted < corners) display.triangleFaces.squeeze();
    display.edges.reserve(mesh.edges.size());
    display.edgeIds.reserve(mesh.edges.size());
    std::map<int, int> edgeDisplay;
    for (std::size_t e = 0; e < mesh.edges.size(); ++e) {
        const auto &topology=body.edge(mesh.edgeIds[e]);
        if(topology.forward.valid() && topology.backward.valid()
           && body.finFace(topology.forward)==body.finFace(topology.backward)) continue;
        const std::vector<Vec3> &edge = mesh.edges[e];
        QVector<QVector3D> polyline;
        polyline.reserve(edge.size());
        for (const Vec3 &point : edge) polyline.append(toDisplay(point));
        if (polyline.size() >= 2) {
            edgeDisplay[mesh.edgeIds[e].index] = int(display.edges.size());
            display.edges.append(polyline);
            display.edgeIds.append(mesh.edgeIds[e].index);
        }
    }
    const auto selected = faces.empty() ? body.faces() : faces;
    for (FaceId f : selected) {
        if (display.faceEdges.size() <= f.index) display.faceEdges.resize(f.index + 1);
        auto &indices = display.faceEdges[f.index];
        for (LoopId l : body.face(f).loops)
            for (FinId fin : body.finCycle(l)) {
                const auto found = edgeDisplay.find(body.fin(fin).edge.index);
                if (found != edgeDisplay.end() && !indices.contains(found->second)) indices.append(found->second);
            }
    }
}

void forgeTessellate(const Body &body, int quality, BodyDisplay &display) {
    RenderMetrics::tessellationStarted();
    tessellateFaces(body, quality, display, {});
}

// Le facce interpolate della TPMS sono già triangoli B-rep. Le altre
// facce mantengono la tassellazione e le normali dei propri supporti.
void forgeTessellateFacetedSolid(const Body &body, int quality, BodyDisplay &display) {
    RenderMetrics::tessellationStarted();
    struct Facet {
        FaceId face;
        std::array<VertexId, 3> vertices;
        Vec3 area, normal;
    };
    display = {};
    display.quality = quality;
    const auto faces = body.faces();
    const auto vertices = body.vertices();
    if (faces.empty() || vertices.empty()) return;
    std::vector<Facet> facets;
    std::vector<FaceId> exactFaces;
    facets.reserve(faces.size());
    std::vector<std::vector<std::size_t>> incident(vertices.back().index + 1);
    for (const FaceId id : faces) {
        if (id.index % 4096 == 0) cancellationPoint();
        const auto &face = body.face(id);
        const auto fins = face.loops.size() == 1 ? body.loopFins(face.loops.front()) : std::vector<FinId>{};
        const bool triangular = face.surface->type() == SurfaceType::Plane && fins.size() == 3
            && std::all_of(fins.begin(), fins.end(), [&](FinId fin) {
                const auto &curve = body.edge(body.fin(fin).edge).curve;
                return curve && curve->type() == CurveType::Line;
            });
        if (!triangular) {
            exactFaces.push_back(id);
            continue;
        }
        const std::array<VertexId, 3> triangle{body.finStart(fins[0]), body.finStart(fins[1]), body.finStart(fins[2])};
        const Vec3 &a = body.vertex(triangle[0]).point;
        const Vec3 area = cross(body.vertex(triangle[1]).point - a, body.vertex(triangle[2]).point - a);
        for (const VertexId vertex : triangle) incident[vertex.index].push_back(facets.size());
        facets.push_back({id, triangle, area, normalized(area)});
    }
    if (!exactFaces.empty()) tessellateFaces(body, quality, display, exactFaces);
    display.vertices.reserve(display.vertices.size() + 3 * qsizetype(facets.size()));
    display.normals.reserve(display.vertices.size() + 3 * qsizetype(facets.size()));
    display.triangleFaces.reserve(display.triangleFaces.size() + qsizetype(facets.size()));
    for (const auto &facet : facets) {
        if (display.triangleFaces.size() % 4096 == 0) cancellationPoint();
        std::array<QVector3D, 3> points, normals;
        for (int i = 0; i < 3; ++i) {
            const VertexId vertex = facet.vertices[i];
            Vec3 average;
            for (const auto neighbour : incident[vertex.index])
                if (dot(facet.normal, facets[neighbour].normal) > .75)
                    average += facets[neighbour].area;
            points[i] = toDisplay(body.vertex(vertex).point);
            normals[i] = toDisplay(normalized(average));
        }
        if (appendDisplayTriangle(display, facet.face.index, points, normals)) {
            display.faceIds.append(facet.face.index);
            display.faceLabelPoints.append((points[0] + points[1] + points[2]) / 3.f);
        }
    }
    if (!display.rayIndex) display.rayIndex = std::make_shared<RayFaceIndex>(body);
}

static void surfaceConstructionCurvesSerial(const Body &body, BodyDisplay &display, int divisions, bool allFaces,
                                            const QVector<int> &faceFilter) {
    divisions = std::clamp(divisions, 2, 12);
    Box bodyBox;
    for (VertexId vertex : body.vertices()) bodyBox.add(body.vertex(vertex).point);
    const double trimTolerance = std::max(1e-8, bodyBox.diagonal() * 1e-8);
    const int sideFaces = allFaces ? int(body.faces().size())
                                   : int(body.faces().size()) - (body.isSheet() ? 0 : 2); // i due coperchi del loft solido sono in fondo
    int facePosition = 0;
    for (FaceId face : body.faces()) {
        if (facePosition++ >= sideFaces) continue;
        if (!faceFilter.isEmpty() && !faceFilter.contains(face.index)) continue;
        const Surface &surface = *body.face(face).surface;
        if (surface.type() == SurfaceType::Plane) {
            if (body.face(face).loops.size() != 1) continue;
            const std::vector<FinId> fins = body.loopFins(body.face(face).loops.front());
            if (fins.size() != 4) continue;
            Vec3 corner[4];
            for (int k = 0; k < 4; ++k) corner[k] = body.vertex(body.finStart(fins[std::size_t(k)])).point;
            for (int line = 1; line < divisions; ++line) {
                const double t = double(line) / divisions;
                for (int family = 0; family < 2; ++family) {
                    const Vec3 a = family == 0 ? (1.0 - t) * corner[0] + t * corner[3] : (1.0 - t) * corner[0] + t * corner[1];
                    const Vec3 b = family == 0 ? (1.0 - t) * corner[1] + t * corner[2] : (1.0 - t) * corner[3] + t * corner[2];
                    display.constructionCurves.append({toDisplay(a), toDisplay(b)});
                }
            }
            continue;
        }
        if (!allFaces && surface.type() != SurfaceType::BSpline) continue;
        Interval u = surface.uDomain(), v = surface.vDomain();
        if (allFaces) {
            double uLo = std::numeric_limits<double>::infinity(), uHi = -uLo;
            double vLo = std::numeric_limits<double>::infinity(), vHi = -vLo;
            for (LoopId loop : body.face(face).loops)
                for (FinId fin : body.loopFins(loop)) {
                    const Edge &edge = body.edge(body.fin(fin).edge);
                    for (int sample = 0; sample <= 12; ++sample) {
                        const double t = edge.range.lo + edge.range.length() * sample / 12.0;
                        Vec2 uv;
                        if (body.fin(fin).pcurve) uv = body.fin(fin).pcurve->point(t);
                        else {
                            const SurfaceProjection projection = projectPoint(surface, edge.curve->point(t));
                            uv = Vec2(projection.u, projection.v);
                        }
                        uLo = std::min(uLo, uv.x()); uHi = std::max(uHi, uv.x());
                        vLo = std::min(vLo, uv.y()); vHi = std::max(vHi, uv.y());
                    }
                }
            if (std::isfinite(uLo) && uHi > uLo) u = {uLo, uHi};
            if (std::isfinite(vLo) && vHi > vLo) v = {vLo, vHi};
        }
        if (!std::isfinite(u.lo) || !std::isfinite(u.hi) || !std::isfinite(v.lo) || !std::isfinite(v.hi)) continue;
        // Un'isoparametrica appartiene alla superficie infinita/sottostante,
        // non necessariamente alla faccia trimmata. La si divide nei soli
        // intervalli interni al dominio topologico: sui raccordi cilindrici
        // evita che un arco di quarto venga disegnato come un cerchio intero.
        constexpr int samples = 96;
        const auto appendTrimmedSampled = [&](const std::function<Vec3(double)> &point) {
            const auto inside = [&](double t) {
                try {
                    return classifyPointOnFace(body, face, point(t), trimTolerance) != PointLocation::Outside;
                } catch (const std::exception &) {
                    return false;
                }
            };
            QVector<QVector3D> piece;
            double previousT = 0.0;
            bool previousInside = inside(previousT);
            if (previousInside) piece.append(toDisplay(point(previousT)));
            for (int sample = 1; sample <= samples; ++sample) {
                const double t = double(sample) / samples;
                const bool currentInside = inside(t);
                if (currentInside != previousInside) {
                    double outsideT = previousInside ? t : previousT;
                    double insideT = previousInside ? previousT : t;
                    for (int refinement = 0; refinement < 18; ++refinement) {
                        const double middle = 0.5 * (outsideT + insideT);
                        if (inside(middle)) insideT = middle;
                        else outsideT = middle;
                    }
                    const QVector3D boundary = toDisplay(point(0.5 * (outsideT + insideT)));
                    if (previousInside) {
                        piece.append(boundary);
                        if (piece.size() >= 2) display.constructionCurves.append(std::move(piece));
                        piece.clear();
                    } else {
                        piece.append(boundary);
                    }
                }
                if (currentInside) piece.append(toDisplay(point(t)));
                previousT = t;
                previousInside = currentInside;
            }
            if (piece.size() >= 2) display.constructionCurves.append(std::move(piece));
        };
        // Le intersezioni con i bordi UV dividono l'isoparametrica in
        // intervalli omogenei. Una sola classificazione per intervallo evita
        // 97 proiezioni sulla stessa superficie per ogni linea della griglia.
        struct Boundary {
            CurvePtr<2> curve;
            Interval range;
            Box bounds;
        };
        std::vector<Boundary> boundaries;
        bool hasPCurves = true;
        for (LoopId loop : body.face(face).loops)
            for (FinId fin : body.loopFins(loop)) {
                const auto &curve = body.fin(fin).pcurve;
                if (!curve) { hasPCurves = false; continue; }
                const auto range = body.edge(body.fin(fin).edge).range;
                try { boundaries.push_back({curve,range,curveBox(*embedCurve(curve,Frame3()),range)}); }
                catch(const std::exception &) { hasPCurves=false; }
            }
        const auto appendTrimmed = [&](int fixedAxis, double fixed, const Interval &varying) {
            const int along = 1-fixedAxis;
            const auto point = [&](double t) {
                Vec2 uv; uv[fixedAxis]=fixed; uv[along]=varying.lo+varying.length()*t;
                return surface.point(uv.x(),uv.y());
            };
            if (!hasPCurves) { appendTrimmedSampled(point); return; }
            QVector<QVector<QVector3D>> pieces;
            try {
                const double periods[2]={surface.isUPeriodic()?surface.uPeriod():0.0,
                                         surface.isVPeriodic()?surface.vPeriod():0.0};
                std::vector<double> cuts{0,1};
                const auto addCut = [&](double value) {
                    int first=0,last=0;
                    if (periods[along]>0) {
                        first=int(std::ceil((varying.lo-value)/periods[along]));
                        last=int(std::floor((varying.hi-value)/periods[along]));
                    }
                    for (int k=first;k<=last;++k) {
                        const double t=(value+k*periods[along]-varying.lo)/varying.length();
                        if(t>0 && t<1) cuts.push_back(t);
                    }
                };
                Vec2 normal; normal[fixedAxis]=1;
                for (const auto &boundary:boundaries) {
                    int first=0,last=0;
                    if (periods[fixedAxis]>0) {
                        first=int(std::ceil((boundary.bounds.lo[fixedAxis]-fixed)/periods[fixedAxis]));
                        last=int(std::floor((boundary.bounds.hi[fixedAxis]-fixed)/periods[fixedAxis]));
                    }
                    for(int k=first;k<=last;++k) {
                        const auto roots=planeRoots<2>(*boundary.curve,boundary.range,normal,
                                                      fixed+k*periods[fixedAxis],1e-14*(1+std::abs(fixed)));
                        for(double t:roots.parameters) addCut(boundary.curve->point(t)[along]);
                        for(const auto &overlap:roots.coincident) {
                            addCut(boundary.curve->point(overlap.lo)[along]);
                            addCut(boundary.curve->point(overlap.hi)[along]);
                        }
                    }
                }
                std::sort(cuts.begin(),cuts.end());
                cuts.erase(std::unique(cuts.begin(),cuts.end(),[](double a,double b){return std::abs(a-b)<1e-12;}),cuts.end());
                double start=-1;
                const auto appendPiece = [&](double low,double high) {
                    QVector<QVector3D> piece{toDisplay(point(low))};
                    // Stessa densita' della griglia precedente; estremi sul bordo
                    // esatto, anche per fori piu' stretti di un passo grafico.
                    for(int k=int(std::floor(low*samples))+1;k<samples && double(k)/samples<high;++k)
                        piece.append(toDisplay(point(double(k)/samples)));
                    piece.append(toDisplay(point(high)));
                    pieces.append(std::move(piece));
                };
                for(std::size_t i=1;i<cuts.size();++i) {
                    const bool inside=classifyPointOnFace(body,face,point(.5*(cuts[i-1]+cuts[i])),trimTolerance)!=PointLocation::Outside;
                    if(inside && start<0) start=cuts[i-1];
                    if(!inside && start>=0) { appendPiece(start,cuts[i-1]); start=-1; }
                }
                if(start>=0) appendPiece(start,cuts.back());
            } catch(const std::exception &) {
                appendTrimmedSampled(point);
                return;
            }
            display.constructionCurves+=pieces;
        };
        for (int line = 1; line < divisions; ++line)
            appendTrimmed(0,u.lo+u.length()*line/divisions,v);
        for (int line = 1; line < divisions; ++line)
            appendTrimmed(1,v.lo+v.length()*line/divisions,u);
    }
}

// Le U/V delle facce sono indipendenti. Prepara ogni gruppo in parallelo
// e riuniscilo nello stesso ordine topologico del percorso seriale.
void forgeSurfaceConstructionCurves(const Body &body, BodyDisplay &display, int divisions, bool allFaces,
                                    const QVector<int> &faceFilter) {
    const auto bodyFaces = body.faces();
    const int sideFaces = allFaces ? int(bodyFaces.size()) : int(bodyFaces.size()) - (body.isSheet() ? 0 : 2);
    std::vector<FaceId> faces;
    for (int i = 0; i < sideFaces; ++i)
        if (faceFilter.isEmpty() || faceFilter.contains(bodyFaces[std::size_t(i)].index)) faces.push_back(bodyFaces[std::size_t(i)]);
    if (faces.size() < 2 || parallelDepth != 0) {
        surfaceConstructionCurvesSerial(body, display, divisions, allFaces, faceFilter);
        return;
    }
    std::vector<BodyDisplay> pieces(faces.size());
    std::vector<std::exception_ptr> errors(faces.size());
    parallelFor(faces.size(), std::min(8u, threadCount(0)), [&](std::size_t i) {
        try {
            surfaceConstructionCurvesSerial(body, pieces[i], divisions, allFaces, {faces[i].index});
        } catch (...) {
            errors[i] = std::current_exception();
        }
    });
    for (const auto &error : errors) if (error) std::rethrow_exception(error);
    for (const BodyDisplay &piece : pieces) display.constructionCurves += piece.constructionCurves;
}


static void forgeLocalPreviewDisplay(const QVector<const Body *> &bases, const Body &result, int quality,
                                     BodyDisplay &display, int divisions, BodyDisplay *retainedDisplay = nullptr,
                                     const BodyDisplay *existingDisplay = nullptr) {
    display = {};
    display.quality = quality;
    if (retainedDisplay) {
        *retainedDisplay = {};
        retainedDisplay->quality = quality;
    }
    QVector<int> patchFaces;
    std::set<int> patchFaceSet, patchEdges;
    for (FaceId face : result.faces()) {
        const std::shared_ptr<const Surface> &surface = result.face(face).surface;
        bool existed = false;
        for (const Body *base : bases) {
            if (!base) continue;
            for (FaceId old : base->faces()) {
                const std::shared_ptr<const Surface> &candidate = base->face(old).surface;
                if (candidate == surface || (candidate && surface && sameStoredSurface(*candidate, *surface))) {
                    existed = true;
                    break;
                }
            }
            if (existed) break;
        }
        if (!existed) {
            patchFaces.append(face.index);
            patchFaceSet.insert(face.index);
            for (LoopId loop : result.face(face).loops)
                for (FinId fin : result.loopFins(loop)) {
                    const EdgeId id = result.fin(fin).edge;
                    const auto &edge = result.edge(id);
                    // La mesh di scena esclude le cuciture interne alla stessa faccia.
                    if (edge.forward.valid() && edge.backward.valid()
                        && result.finFace(edge.forward) == result.finFace(edge.backward)) continue;
                    patchEdges.insert(id.index);
                }
        }
    }
    if (patchFaces.isEmpty()) return;

    // In modifica la mesh dell'esatto stesso body e' gia' visualizzata.
    // Estrai la patch tramite gli ID topologici, senza proiezioni dei vertici
    // o nuova tassellazione. Cache vecchie senza ID usano il percorso normale.
    if (existingDisplay && existingDisplay->quality == quality
        && existingDisplay->vertices.size() % 3 == 0
        && existingDisplay->normals.size() == existingDisplay->vertices.size()
        && existingDisplay->triangleFaces.size() == existingDisplay->vertices.size() / 3
        && existingDisplay->edgeIds.size() == existingDisplay->edges.size()) {
        std::set<int> availableFaces(existingDisplay->triangleFaces.begin(), existingDisplay->triangleFaces.end());
        std::set<int> availableEdges(existingDisplay->edgeIds.begin(), existingDisplay->edgeIds.end());
        // Un taglio richiede anche la parte opaca. Con una vecchia cache
        // parziale non si devono perdere le facce conservate.
        const auto faces = result.faces();
        const bool complete = (!retainedDisplay || std::all_of(faces.begin(), faces.end(), [&](FaceId id) {
                return availableFaces.count(id.index) != 0;
            }))
            && std::includes(availableFaces.begin(), availableFaces.end(), patchFaceSet.begin(), patchFaceSet.end())
            && std::includes(availableEdges.begin(), availableEdges.end(), patchEdges.begin(), patchEdges.end());
        if (complete) {
            display.quality = existingDisplay->quality;
            for (qsizetype triangle = 0; triangle < existingDisplay->triangleFaces.size(); ++triangle) {
                const int face = existingDisplay->triangleFaces[triangle];
                auto *target = patchFaceSet.count(face) ? &display : retainedDisplay;
                if (!target) continue;
                const qsizetype first = 3 * triangle;
                appendDisplayTriangle(*target, face,
                    {existingDisplay->vertices[first], existingDisplay->vertices[first+1], existingDisplay->vertices[first+2]},
                    {existingDisplay->normals[first], existingDisplay->normals[first+1], existingDisplay->normals[first+2]});
            }
            for (qsizetype edge = 0; edge < existingDisplay->edgeIds.size(); ++edge) {
                const int id = existingDisplay->edgeIds[edge];
                auto *target = patchEdges.count(id) ? &display : retainedDisplay;
                if (!target) continue;
                target->edgeIds.append(id);
                target->edges.append(existingDisplay->edges[edge]);
            }
            forgeSurfaceConstructionCurves(result, display, divisions, true, patchFaces);
            return;
        }
    }

    Box box;
    for (VertexId vertex : result.vertices()) box.add(result.vertex(vertex).point);
    if (box.diagonal() <= linearResolution()) {
        // Una faccia di rivoluzione può avere un solo vertice topologico.
        for (EdgeId id : result.edges()) {
            const Edge &edge = result.edge(id);
            if (edge.curve) box.add(curveBox(*edge.curve, edge.range));
        }
    }
    const double diagonal = std::max(box.diagonal(), 1e-9);
    TessellationOptions options;
    options.deflection = meshDeflection(diagonal, quality);
    options.angle = quality <= 0 ? 0.5 : quality == 1 ? 0.25 : 0.1;
    if (!retainedDisplay) {
        options.faces.reserve(std::size_t(patchFaces.size()));
        for (int face : patchFaces) options.faces.push_back(FaceId(face));
    }
    const std::unique_ptr<SurfaceBatchEvaluator> accelerator = makeTessellationAccelerator();
    options.accelerator = accelerator.get();
    const Tessellation mesh = tessellate(result, options);
    for (const FaceMesh &face : mesh.faces) {
        BodyDisplay *target = patchFaceSet.count(face.face.index) ? &display : retainedDisplay;
        if (!target) continue;
        for (const std::array<int, 3> &triangle : face.triangles) appendDisplayTriangle(*target, face, triangle);
    }
    for (std::size_t edgeIndex = 0; edgeIndex < mesh.edges.size(); ++edgeIndex) {
        const auto &topology=result.edge(mesh.edgeIds[edgeIndex]);
        if(topology.forward.valid() && topology.backward.valid()
           && result.finFace(topology.forward)==result.finFace(topology.backward)) continue;
        BodyDisplay *target = patchEdges.count(mesh.edgeIds[edgeIndex].index) ? &display : retainedDisplay;
        if (!target) continue;
        QVector<QVector3D> polyline;
        for (const Vec3 &point : mesh.edges[edgeIndex]) polyline.append(toDisplay(point));
        if (polyline.size() >= 2) {
            target->edges.append(std::move(polyline));
            target->edgeIds.append(mesh.edgeIds[edgeIndex].index);
        }
    }
    forgeSurfaceConstructionCurves(result, display, divisions, true, patchFaces);
}

void forgeBlendPreviewDisplay(const Body &base, const Body &result, int quality, BodyDisplay &display, int divisions,
                             const BodyDisplay *existingDisplay) {
    forgeLocalPreviewDisplay({&base}, result, quality, display, divisions, nullptr, existingDisplay);
}

void forgeExtrusionPreviewDisplay(const QVector<ForgeBody> &bases, const Body &result, int quality,
                                  BodyDisplay &display, int divisions, BodyDisplay *retainedDisplay,
                                  const BodyDisplay *existingDisplay) {
    QVector<const Body *> raw;
    raw.reserve(bases.size());
    for (const ForgeBody &base : bases)
        if (base) raw.append(base.get());
    forgeLocalPreviewDisplay(raw, result, quality, display, divisions, retainedDisplay, existingDisplay);
}

void forgeWarmPickCaches(const Body &body) {
    for (FaceId face : body.faces())
        if (const auto *spline = dynamic_cast<const BSplineSurface *>(body.face(face).surface.get())) {
            spline->cachedPatchTree();
            spline->cachedSharpKnotLines();
        }
}

bool forgePickFace(const Body &body, const QVector3D &origin, const QVector3D &direction, FaceHit &hit, const Kernel::RayFaceIndex *index,
                   const Kernel::Interval *window) {
    try {
        double t = 0.0;
        FaceId f;
        if (!firstRayHit(body, Vec3(origin.x(), origin.y(), origin.z()), Vec3(direction.x(), direction.y(), direction.z()), 1e-7, t, &f, index, window)
            || !f.valid())
            return false;
        hit = {};
        hit.distance = t;
        hit.face = f.index;
        const Face &face = body.face(f);
        const Vec3 picked = Vec3(origin.x(), origin.y(), origin.z())
                          + t * Vec3(direction.x(), direction.y(), direction.z());
        for (int k = 0; k < 3; ++k) hit.point[k] = picked[k];
        if (face.surface->type() == SurfaceType::Plane) {
            const Frame3 &frame = static_cast<const Plane &>(*face.surface).frame();
            const Vec3 normal = face.sense ? frame.zDir() : -frame.zDir();
            const Vec3 projected = picked - dot(picked - frame.origin(), normal) * normal;
            hit.planar = true;
            for (int k = 0; k < 3; ++k) {
                hit.point[k] = projected[k];
                hit.normal[k] = normal[k];
            }
        }
        for (LoopId l : face.loops)
            for (FinId fin : body.loopFins(l)) {
                const Edge &edge = body.edge(body.fin(fin).edge);
                if (!edge.curve) continue;
                const Vec3 p = edge.curve->point(0.5 * (edge.range.lo + edge.range.hi));
                hit.edges.append(edgeReference(body, body.fin(fin).edge, p));
            }
        return true;
    } catch (const std::exception &) {
        return false;
    }
}

}

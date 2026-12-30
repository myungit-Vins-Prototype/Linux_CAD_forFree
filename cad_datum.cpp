#include "cad_datum.h"
#include "cad_measure.h"
#include "cad_element_names.h"
#include "cad_sketch_apparent.h"
#include "cad_sketch_refs.h"
#include "cad_sketch_reference_usage.h"
#include "cad_features.h"
#include "cad_spatial_sketch.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <limits>

#include "cad_curve_solver.h"
#include "cad_kernel.h"
#include "cad_topology_ref.h"
#include "fk_classify.h"
#include "fk_curve_ops.h"
#include "fk_sweep.h"
#include "fk_intersect.h"
#include "fk_curve_algo.h"
#include "fk_surface_algo.h"
#include "fk_topology.h"

namespace ForgeCad {
namespace {

using namespace Kernel;

void setError(QString *error, const QString &message) {
    if (error) *error = message;
}

// Curva del kernel proprio sull'intervallo.
bool nearestOnForgeCurve(const Curve<3> &curve, const Interval &range, const Vec3 &q, Vec3 &foot, Vec3 &tangent) {
    const CurveProjection<3> p = projectPoint(curve, q, range);
    const Vec3 d = curve.derivative(p.parameter);
    if (norm(d) < 1e-14) return false;
    foot = p.point;
    tangent = normalized(d);
    return true;
}

// Una retta come riferimento: anche una curva (con la tangente costante).
void setLine(ResolvedRef &r, const Vec3 &point, const Vec3 &direction) {
    r.hasLine = true;
    r.point = point;
    r.direction = normalized(direction);
}

bool topologyNameResolved(const EdgePoint &point, GeometryRefTopology topology,
                          const TopologyReferenceResolution &resolution, QString *error) {
    if (topology == GeometryRefTopology::Legacy || point.name.isEmpty()
        || resolution.method == TopologyResolutionMethod::Name) return true;
    setError(error, QStringLiteral("Il riferimento topologico «%1» non è più risolvibile in modo univoco.").arg(point.name));
    return false;
}

bool sketchReferenceResolved(const SketchObject &sketch, const ConstraintRef &ref,
                             GeometryRefTopology topology, QString *error) {
    if (topology == GeometryRefTopology::Legacy) return true;
    if (!sketch.supportError.isEmpty()) {
        setError(error, sketch.supportError);
        return false;
    }
    const auto missing = std::any_of(sketch.linkedReferences.cbegin(), sketch.linkedReferences.cend(),
                                     [](const auto &link) { return !link; });
    if (missing) {
        setError(error, QStringLiteral("Riferimento associativo mancante."));
        return false;
    }
    const auto failed = std::any_of(sketch.linkedReferences.cbegin(), sketch.linkedReferences.cend(),
                                    [](const auto &link) { return !link->error.isEmpty(); });
    if (!failed) {
        // Un errore del solver senza una sorgente identificata riguarda tutto lo schizzo.
        if (!sketch.referenceError.isEmpty()) {
            setError(error, sketch.referenceError);
            return false;
        }
        return true;
    }

    const int segmentCount = sketch.segments.size();
    const int entityCount = segmentCount + sketch.curves.size();
    const auto entityIndex = [&](const ConstraintRef &entity) {
        if (entity.kind == 0 && entity.element >= 0 && entity.element < segmentCount)
            return entity.element;
        if (entity.kind == 1 && entity.element >= 0 && entity.element < sketch.curves.size())
            return segmentCount + entity.element;
        return -1;
    };
    const int requested = entityIndex(ref);
    const auto affectsReference = [&](int index) {
        if (ref.kind != -1) return index == requested;
        return index < segmentCount ? !sketch.isConstructionSegment(index)
                                    : !sketch.curves.at(index - segmentCount).construction;
    };

    // Le entità della sorgente perduta restano disponibili per la riparazione.
    // Una costruzione non entra nel percorso, ma può determinarne un tratto tramite un vincolo.
    QVector<QString> errors(entityCount);
    QVector<bool> fixed(entityCount, false);
    QVector<int> pending;
    for (const auto &link : sketch.linkedReferences) {
        for (const auto &entity : link->entities) {
            const int index = entityIndex(entity);
            if (index < 0) continue;
            if (link->error.isEmpty()) {
                fixed[index] = true; // La posizione dipende dalla propria sorgente valida.
            } else if (errors.at(index).isEmpty()) {
                if (affectsReference(index)) {
                    setError(error, link->error);
                    return false;
                }
                errors[index] = link->error;
                pending.append(index);
            }
        }
    }
    if (pending.isEmpty() || sketch.geometricConstraints.isEmpty()) return true;

    QVector<QVector<int>> constraintEntities;
    QVector<QVector<int>> entityConstraints(entityCount);
    // Fissa deve confermare tutti i punti con cui il solver definisce
    // segmenti, cerchi, archi ed ellissi con centro e semiassi.
    const auto definingPoints = [&](int index) {
        if (index < segmentCount) return 2;
        const auto &curve = sketch.curves.at(index - segmentCount);
        int count = 0;
        if (curve.tool == DrawingTool::Circle) count = 2;
        if (curve.tool == DrawingTool::Arc || curve.tool == DrawingTool::Ellipse) count = 3;
        return curve.controlPoints.size() == count ? count : 0;
    };
    constexpr int mismatched = 0b1000;
    QVector<int> pointFixes(entityCount);
    for (const auto &constraint : sketch.geometricConstraints) {
        const auto &ref = constraint.first;
        if (constraint.type != ConstraintType::Fix || constraint.second.kind >= 0 || ref.point < -1) continue;
        const int index = entityIndex(ref);
        if (index < 0) continue;
        const bool segment = index < segmentCount;
        const int count = definingPoints(index);
        if (!count || ref.point >= count || constraint.positions.size() != (ref.point == -1 ? count : 1)) continue;
        const int first = std::max(0, ref.point);
        const int end = ref.point == -1 ? count : first + 1;
        for (int k = first; k < end; ++k) {
            const QPointF actual = segment ? (k == 0 ? sketch.segments.at(index).first : sketch.segments.at(index).second)
                                           : sketch.curves.at(ref.element).controlPoints.at(k);
            const QPointF saved = constraint.positions.at(k - first);
            pointFixes[index] |= actual.x() == saved.x() && actual.y() == saved.y() ? (1 << k) : mismatched;
        }
    }
    for (int i = 0; i < entityCount; ++i) {
        const int count = definingPoints(i);
        if (count && pointFixes.at(i) == (1 << count) - 1) fixed[i] = true;
    }

    for (const auto &constraint : sketch.geometricConstraints) {
        QVector<int> entities;
        for (const auto &operand : sketchConstraintReferences(constraint)) {
            const int index = entityIndex(operand);
            if (index < 0 || (fixed.at(index) && errors.at(index).isEmpty()) || entities.contains(index)) continue;
            entities.append(index);
        }
        if (entities.size() < 2) continue;
        const int c = constraintEntities.size();
        for (int index : entities) entityConstraints[index].append(c);
        constraintEntities.append(std::move(entities));
    }
    for (int cursor = 0; cursor < pending.size(); ++cursor) {
        const int index = pending.at(cursor);
        for (int c : entityConstraints.at(index)) {
            for (int neighbor : std::as_const(constraintEntities[c])) {
                if (!errors.at(neighbor).isEmpty()) continue;
                if (affectsReference(neighbor)) {
                    setError(error, errors.at(index));
                    return false;
                }
                errors[neighbor] = errors.at(index);
                pending.append(neighbor);
            }
            constraintEntities[c].clear();
        }
    }
    return true;
}

bool resolveForgeBody(const Body &body, int kind, const EdgePoint &reference, ResolvedRef &r, QString *error,
                      bool sketchSupport = false, GeometryRefTopology topology = GeometryRefTopology::Legacy,
                      const SketchFrame *previous = nullptr) {
    const Vec3 p(reference.x, reference.y, reference.z);
    if (kind == 3) {
        TopologyReferenceResolution resolution;
        const VertexId vertex = resolveVertexReference(body, reference, std::numeric_limits<double>::max(), ReferenceState::Same, &resolution);
        if (!topologyNameResolved(reference, topology, resolution, error)) return false;
        if (!vertex.valid()) return setError(error, QStringLiteral("il corpo non ha vertici")), false;
        r.point = body.vertex(vertex).point;
        r.hasPoint = true;
        return true;
    }
    if (kind == 4) {
        TopologyReferenceResolution resolution;
        const EdgeId best = resolveEdgeReference(body, reference, std::numeric_limits<double>::max(), ReferenceState::Same, &resolution);
        if (!topologyNameResolved(reference, topology, resolution, error)) return false;
        if (!best.valid()) return setError(error, resolution.warning), false;
        const Edge &edge = body.edge(best);
        const CurvePtr<3> curve = edge.curve;
        const Interval range = edge.range;
        const Curve<3> *basis = curve.get();
        while (basis->type() == CurveType::Trimmed) basis = static_cast<const TrimmedCurve<3> *>(basis)->basis().get();
        if (basis->type() == CurveType::Line) setLine(r, curve->point(range.lo), curve->derivative(range.lo));
        r.hasCurve = true;
        r.nearest = [curve, range](const Vec3 &q, Vec3 &foot, Vec3 &tangent) { return nearestOnForgeCurve(*curve, range, q, foot, tangent); };
        return true;
    }
    Box box;
    for (VertexId v : body.vertices()) box.add(body.vertex(v).point);
    const double tolerance = 1e-6 * std::max(1.0, box.diagonal());
    TopologyReferenceResolution resolution;
    FaceId best = resolveFaceReference(body, reference, 1e3 * tolerance, ReferenceState::Same, &resolution);
    // La parete interna di un guscio e il coperchio esterno possono
    // ereditare lo stesso nome. Per uno schizzo già appoggiato, il verso
    // salvato distingue i due lati anche se traslano oltre il vecchio punto.
    if (sketchSupport && reference.geometry == int(SurfaceType::Plane) && !reference.name.isEmpty()
        && (resolution.method == TopologyResolutionMethod::Ambiguous || (previous && best.valid()))) {
        const auto names = elementNamesOf(body);
        const auto faces = names ? names->find(EntityKind::Face, reference.name.toStdString()) : std::vector<int>{};
        std::optional<Vec3> normal;
        Vec3 projected;
        bool opposite = false;
        const auto samePlane = [&](int index) {
            const auto &face = body.face(FaceId(index));
            const auto *plane = dynamic_cast<const Plane *>(face.surface.get());
            if (!plane) return false;
            const auto &frame = plane->frame();
            const auto n = face.sense ? frame.zDir() : -frame.zDir();
            if (previous) {
                const auto &z = previous->normal;
                const Vec3 saved(z[0], z[1], z[2]);
                if (norm(saved + n) <= angularResolution()) {
                    opposite = true;
                    return true;
                }
                if (!(norm(saved - n) <= angularResolution())) return false;
            }
            if (!normal) {
                normal = n;
                projected = p - dot(p - frame.origin(), n) * n;
                return true;
            }
            return norm(*normal - n) <= angularResolution()
                && std::abs(dot(projected - frame.origin(), n)) <= linearResolution();
        };
        if (faces.size() > 1 && std::all_of(faces.begin(), faces.end(), samePlane) && normal) {
            auto moved = reference;
            moved.x = projected.x(); moved.y = projected.y(); moved.z = projected.z();
            best = resolveFaceReference(body, moved, 1e3 * tolerance, ReferenceState::Same, &resolution);
            if (opposite && best.valid() && resolution.method == TopologyResolutionMethod::Name) {
                const auto &face = body.face(best);
                const auto &axis = static_cast<const Plane &>(*face.surface).frame().zDir();
                if (norm(*normal - (face.sense ? axis : -axis)) > angularResolution()
                    || faceReference(body, best, projected).context != reference.context)
                    resolution.method = TopologyResolutionMethod::Ambiguous;
            }
        }
    }
    // Un appoggio nominato non puo' cambiare piano per un indice riusato
    // o per il ripiego geometrico. I documenti legacy senza nome conservano
    // la risoluzione storica fino a una scelta esplicita dell'appoggio.
    if (!topologyNameResolved(reference, topology, resolution, error)) return false;
    if (sketchSupport && !reference.name.isEmpty() && resolution.method != TopologyResolutionMethod::Name) {
        setError(error, QStringLiteral("La faccia di appoggio nominata \"%1\" non e' piu' risolvibile in modo univoco. Scegli nuovamente il piano.")
                        .arg(reference.name));
        return false;
    }
    if (!best.valid()) return setError(error, QStringLiteral("il punto non sta piu' su una faccia del corpo")), false;
    r.face = best.index;
    const Face &face = body.face(best);
    const Surface &surface = *face.surface;
    if (surface.type() == SurfaceType::Plane) {
        const Frame3 &frame = static_cast<const Plane &>(surface).frame();
        const Vec3 n = face.sense ? frame.zDir() : -frame.zDir();
        r.hasPlane = true;
        r.point = p - dot(p - frame.origin(), n) * n;
        r.direction = n;
        return true;
    }
    if (surface.type() == SurfaceType::Cylinder) {
        const Frame3 &f = static_cast<const CylindricalSurface &>(surface).frame();
        setLine(r, f.origin(), f.zDir());
        return true;
    }
    if (surface.type() == SurfaceType::Cone) {
        const Frame3 &f = static_cast<const ConicalSurface &>(surface).frame();
        setLine(r, f.origin(), f.zDir());
        return true;
    }
    // La faccia e' gia' risolta nella B-rep. Anche una superficie libera
    // puo' limitare un'estrusione o essere sezionata: non implica pero'
    // un piano, un asse, un punto o una curva per gli altri consumer.
    // I loro controlli hasPlane/hasLine/... restano intenzionalmente falsi.
    return true;
}

// Punto dello schizzo (coordinate del piano) indicato da un ConstraintRef.
bool sketchPoint(const SketchObject &sketch, const ConstraintRef &element, QPointF &point) {
    if (element.kind == 2 && element.element == 0) {
        point = QPointF(0, 0);
        return true;
    }
    if (element.kind == 0 && element.element >= 0 && element.element < sketch.segments.size() && (element.point == 0 || element.point == 1)) {
        const SketchSegment &s = sketch.segments.at(element.element);
        point = element.point == 0 ? s.first : s.second;
        return true;
    }
    if (element.kind == 1 && element.element >= 0 && element.element < sketch.curves.size() && element.point >= 0
        && element.point < sketch.curves.at(element.element).controlPoints.size()) {
        point = sketch.curves.at(element.element).controlPoints.at(element.point);
        return true;
    }
    return false;
}

Vec3 planeNormal(int plane) {
    // Come extrusionVector: la distanza positiva va lungo +Z, +Y, +X.
    return plane == 0 ? Vec3(0, 0, 1) : plane == 1 ? Vec3(0, 1, 0) : Vec3(1, 0, 0);
}

}  // namespace

// Corpo di un riferimento: dall'identita' persistente se c'e', altrimenti
// dall'indice; -1 se non esiste o non viene prima del proprietario.
int referenceBody(const GeometryRef &ref, int owner, const QVector<ExtrusionObject> &bodies) {
    int bodyIndex = ref.index;
    if (ref.featureId) {
        bodyIndex = -1;
        for (int candidate = 0; candidate < owner && candidate < bodies.size(); ++candidate)
            if (bodies.at(candidate).featureId == ref.featureId) { bodyIndex = candidate; break; }
    }
    return bodyIndex >= 0 && bodyIndex < owner && bodyIndex < bodies.size() ? bodyIndex : -1;
}

const QVector<DatumMode> &datumModes() {
    static const QVector<DatumMode> modes = [] {
        QVector<DatumMode> m(7);
        m[0] = {QStringLiteral("Parallelo a distanza"), {DatumRolePlane}, {QStringLiteral("Piano:")}, true, false, false};
        m[1] = {QStringLiteral("Per tre punti"), {DatumRolePoint, DatumRolePoint, DatumRolePoint},
                {QStringLiteral("Primo punto:"), QStringLiteral("Secondo punto:"), QStringLiteral("Terzo punto:")}, false, false, false};
        m[2] = {QStringLiteral("Normale a una curva in un punto"), {DatumRoleCurve, DatumRolePoint}, {QStringLiteral("Curva:"), QStringLiteral("Punto:")},
                false, false, true};
        m[3] = {QStringLiteral("Per una retta e un punto"), {DatumRoleLine, DatumRolePoint}, {QStringLiteral("Retta:"), QStringLiteral("Punto:")}, false,
                false, false};
        m[4] = {QStringLiteral("Parallelo a un piano per un punto"), {DatumRolePlane, DatumRolePoint}, {QStringLiteral("Piano:"), QStringLiteral("Punto:")},
                false, false, false};
        m[5] = {QStringLiteral("Per una retta, ad angolo da un piano"), {DatumRolePlane, DatumRoleLine},
                {QStringLiteral("Piano:"), QStringLiteral("Retta (asse di rotazione):")}, false, true, false};
        m[6] = {QStringLiteral("Piano medio tra due piani"), {DatumRolePlane, DatumRolePlane}, {QStringLiteral("Primo piano:"), QStringLiteral("Secondo piano:")},
                false, false, false};
        return m;
    }();
    return modes;
}

int geometryRefRoles(const GeometryRef &ref, const QVector<SketchObject> &sketches) {
    switch (ref.kind) {
    case 0: return DatumRolePoint;
    case 1: return DatumRolePlane | DatumRoleFace;
    case 2: return DatumRoleLine | DatumRoleCurve;
    case 3: return DatumRolePoint;
    case 4: return isDatumEdgePoint(ref) ? DatumRolePoint : DatumRoleLine | DatumRoleCurve;
    case 5: return DatumRolePlane | DatumRoleLine | DatumRoleFace;
    case 6: return DatumRolePoint;
    case 7: {
        const bool segment = ref.element.kind == 0;
        const bool valid = ref.index >= 0 && ref.index < sketches.size();
        return valid && segment ? DatumRoleLine | DatumRoleCurve : DatumRoleCurve;
    }
    case 8: return DatumRolePlane | DatumRoleFace;
    case 9: return DatumRoleCurve;
    case 10: return DatumRolePoint;
    default: return 0;
    }
}

bool resolveSketchSupport(const GeometryRef &ref, int owner, const QVector<SketchObject> &sketches,
                          const QVector<ExtrusionObject> &bodies, ResolvedRef &resolved, QString *error,
                          const SketchFrame *previous) {
    if (ref.kind != 5) return resolveGeometryRef(ref, owner, sketches, bodies, resolved, error);
    resolved = {};
    const int index = referenceBody(ref, owner, bodies);
    if (index < 0 || !bodies.at(index).forgeBody) {
        setError(error, QStringLiteral("Il corpo della faccia di appoggio non esiste piu' o non ha geometria."));
        return false;
    }
    try {
        return resolveForgeBody(*bodies.at(index).forgeBody, ref.kind, ref.point, resolved, error, true, GeometryRefTopology::Legacy, previous);
    } catch (const std::exception &failure) {
        setError(error, QString::fromUtf8(failure.what()));
        return false;
    }
}

bool resolveGeometryRef(const GeometryRef &ref, int owner, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies,
                        ResolvedRef &r, QString *error) {
    return resolveGeometryRef(ref, owner, sketches, bodies, r, error, GeometryRefTopology::Legacy);
}

bool resolveGeometryRef(const GeometryRef &ref, int owner, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies,
                        ResolvedRef &r, QString *error, GeometryRefTopology topology) {
    r = ResolvedRef();
    const Vec3 p(ref.point.x, ref.point.y, ref.point.z);
    try {
        switch (ref.kind) {
        case 0:
            r.hasPoint = true;
            r.point = Vec3(0, 0, 0);
            return true;
        case 1:
            if (ref.index < 0 || ref.index > 2) break;
            r.hasPlane = true;
            r.point = Vec3(0, 0, 0);
            r.direction = planeNormal(ref.index);
            return true;
        case 2: {
            if (ref.index < 0 || ref.index > 2) break;
            const Vec3 d = ref.index == 0 ? Vec3(1, 0, 0) : ref.index == 1 ? Vec3(0, 1, 0) : Vec3(0, 0, 1);
            setLine(r, Vec3(0, 0, 0), d);
            r.hasCurve = true;
            r.nearest = [d](const Vec3 &q, Vec3 &foot, Vec3 &tangent) {
                foot = dot(q, d) * d;
                tangent = d;
                return true;
            };
            return true;
        }
        case 3:
        case 4:
        case 5: {
            const int bodyIndex = referenceBody(ref, owner, bodies);
            if (bodyIndex < 0) {
                setError(error, QStringLiteral("il corpo del riferimento non esiste piu'"));
                return false;
            }
            const ExtrusionObject &body = bodies.at(bodyIndex);
            if (body.forgeBody && isDatumEdgePoint(ref)) {
                TopologyReferenceResolution resolution;
                const auto edge = resolveEdgeReference(*body.forgeBody, ref.point, std::numeric_limits<double>::max(),
                                                       ReferenceState::Same, &resolution);
                if (!topologyNameResolved(ref.point, GeometryRefTopology::RequireName, resolution, error)) return false;
                if (!edge.valid()) return setError(error, QStringLiteral("Spigolo del punto non disponibile.")), false;
                if (ref.element.kind == kDatumEdgeMidpoint) r.point = edgeMidpoint(*body.forgeBody, edge);
                else if (!edgeCenter(*body.forgeBody, edge, r.point))
                    return setError(error, QStringLiteral("Lo spigolo non ha più un centro.")), false;
                r.hasPoint = true;
                return true;
            }
            if (body.forgeBody) return resolveForgeBody(*body.forgeBody, ref.kind, ref.point, r, error, false, topology);
            setError(error, QStringLiteral("il corpo \"%1\" non ha geometria").arg(body.name));
            return false;
        }
        case 6:
        case 7: {
            const int sketchIndex = sketchReferenceSourceIndex(ref, sketches, bodies);
            if (sketchIndex < 0) {
                setError(error, QStringLiteral("lo schizzo del riferimento non esiste piu'"));
                return false;
            }
            const SketchObject &sketch = sketches.at(sketchIndex);
            if (!sketchReferenceResolved(sketch, ref.element, topology, error)) return false;
            if (sketch.datumPlane >= owner && owner >= 0) {
                setError(error, QStringLiteral("lo schizzo \"%1\" sta su questo piano o su uno successivo").arg(sketch.name));
                return false;
            }
            if (ref.kind == 6) {
                QPointF q;
                if (!sketchPoint(sketch, ref.element, q)) {
                    setError(error, QStringLiteral("il punto dello schizzo non esiste piu'"));
                    return false;
                }
                r.hasPoint = true;
                r.point = sketchToWorld(q, sketch);
                return true;
            }
            if (ref.element.kind == -1) {
                std::vector<PathSegment> path;
                if (!geometryRefPath(ref, owner, sketches, bodies, path, error)) return false;
                r.hasCurve = true;
                r.nearest = [path](const Vec3 &q, Vec3 &foot, Vec3 &tangent) {
                    double best = std::numeric_limits<double>::max(); bool found = false;
                    for (const auto &piece : path) {
                        Vec3 f,t;
                        if (nearestOnForgeCurve(*piece.curve,piece.range,q,f,t) && distance(f,q)<best)
                            best=distance(f,q), foot=f, tangent=t, found=true;
                    }
                    return found;
                };
                return true;
            }
            const Frame3 plane = sketchAxes(sketch);
            if (ref.element.kind == 0) {
                if (ref.element.element < 0 || ref.element.element >= sketch.segments.size()) break;
                const SketchSegment &s = sketch.segments.at(ref.element.element);
                const Vec3 a = sketchToWorld(s.first, sketch), b = sketchToWorld(s.second, sketch);
                if (distance(a, b) < 1e-12) break;
                setLine(r, a, b - a);
                r.hasCurve = true;
                const Vec3 d = normalized(b - a);
                const double length = distance(a, b);
                r.nearest = [a, d, length](const Vec3 &q, Vec3 &foot, Vec3 &tangent) {
                    foot = a + std::clamp(dot(q - a, d), 0.0, length) * d;
                    tangent = d;
                    return true;
                };
                return true;
            }
            if (ref.element.kind != 1 || ref.element.element < 0 || ref.element.element >= sketch.curves.size()) break;
            std::vector<PathSegment> curves;
            for (const ProfileSegment &piece : curveGeometry(sketch.curves.at(ref.element.element))) curves.push_back({embedCurve(piece.curve, plane), piece.range});
            if (curves.empty()) break;
            r.hasCurve = true;
            r.nearest = [curves](const Vec3 &q, Vec3 &foot, Vec3 &tangent) {
                double best = std::numeric_limits<double>::max();
                bool found = false;
                for (const PathSegment &c : curves) {
                    Vec3 f, t;
                    if (!nearestOnForgeCurve(*c.curve, c.range, q, f, t)) continue;
                    if (distance(f, q) < best) best = distance(f, q), foot = f, tangent = t, found = true;
                }
                return found;
            };
            return true;
        }
        case 8: {
            const int bodyIndex = referenceBody(ref, owner, bodies);
            if (bodyIndex < 0 || !bodies.at(bodyIndex).datumValid) {
                setError(error, QStringLiteral("il piano di costruzione del riferimento non esiste piu' o non e' valido"));
                return false;
            }
            const SketchFrame &f = bodies.at(bodyIndex).datumFrame;
            r.hasPlane = true;
            r.point = Vec3(f.origin[0], f.origin[1], f.origin[2]);
            r.direction = normalized(Vec3(f.normal[0], f.normal[1], f.normal[2]));
            return true;
        }
        case 9: {
            const int bodyIndex = referenceBody(ref, owner, bodies);
            if (bodyIndex < 0 || !bodies.at(bodyIndex).curve) {
                setError(error, QStringLiteral("la curva del riferimento non esiste piu'"));
                return false;
            }
            const ForgeCurve curve = bodyCurveForReference(bodies.at(bodyIndex), ref);
            if(!curve)return setError(error,QStringLiteral("il ramo della curva di riferimento non esiste piu': verificare le sorgenti")),false;
            r.hasCurve = true;
            r.nearest = [curve](const Vec3 &q, Vec3 &foot, Vec3 &tangent) { return nearestOnForgeCurve(*curve, curve->domain(), q, foot, tangent); };
            return true;
        }
        case 10: {
            const int bodyIndex = referenceBody(ref, owner, bodies);
            if (bodyIndex < 0 || !bodies.at(bodyIndex).curve) {
                setError(error, QStringLiteral("la curva del punto di riferimento non esiste piu'"));
                return false;
            }
            const ForgeCurve curve = bodyCurveForReference(bodies.at(bodyIndex), ref);
            if(!curve)return setError(error,QStringLiteral("il ramo della curva di riferimento non esiste piu': verificare le sorgenti")),false;
            const auto &body = bodies.at(bodyIndex);
            const bool curveEnd = ref.element.element == -1 && (ref.element.point == 0 || ref.element.point == 1);
            if (body.feature == BodyFeature::SpatialSketch && ref.point.geometry == kSpatialCurveReference && !curveEnd) {
                for (const auto &entity : body.spatialSketch.entities)
                    if (entity.id == ref.point.subshape && ref.element.element >= 0 && ref.element.element < entity.points.size()) {
                        const auto &p = entity.points.at(ref.element.element);
                        r.hasPoint = true;
                        r.point = Vec3(p.x, p.y, p.z);
                        return true;
                    }
                setError(error, QStringLiteral("il nodo dello schizzo 3D non esiste più"));
                return false;
            }
            const Interval domain = curve->domain();
            const double parameter = ref.element.point == 1 ? domain.hi : domain.lo;
            r.hasPoint = true;
            r.point = curve->point(parameter);
            return true;
        }
        default: break;
        }
    } catch (const std::exception &failure) {
        setError(error, QString::fromUtf8(failure.what()));
        return false;
    }
    setError(error, QStringLiteral("riferimento non valido"));
    return false;
}

ForgeCurve bodyCurveNear(const ExtrusionObject &body, const EdgePoint &point) {
    if(body.feature==BodyFeature::SpatialSketch && point.geometry==kSpatialCurveReference) {
        for(int i=0;i<body.spatialSketch.entities.size();++i)
            if(body.spatialSketch.entities[i].id==point.subshape)return body.curves.value(i);
        return {};
    }
    if (body.curves.size() <= 1) return body.curve;
    const Vec3 p(point.x, point.y, point.z);
    ForgeCurve best = body.curve;
    double distance = std::numeric_limits<double>::infinity();
    for (const ForgeCurve &curve : body.curves) {
        if (!curve) continue;
        const double d = projectPoint(*curve, p, curve->domain()).distance;
        if (d < distance) distance = d, best = curve;
    }
    return best;
}

ForgeCurve bodyCurveForReference(const ExtrusionObject &body,const GeometryRef &reference) {
    if(reference.point.name.startsWith(QStringLiteral("projection-branch-v1/"))) {
        const int component=body.curveReferenceKeys.indexOf(reference.point.name);
        return component>=0 ? body.curves.value(component) : ForgeCurve{};
    }
    return bodyCurveNear(body,reference.point);
}
void setCurveReferenceComponent(GeometryRef &reference,const ExtrusionObject &body,int component) {
    if(component<0 || component>=body.curves.size())return;
    if(body.curveReferenceKeys.size()==body.curves.size() && !body.curveReferenceKeys[component].isEmpty()) {
        reference.point.name=body.curveReferenceKeys[component];
        reference.element.kind=2;reference.element.element=component;
    }
    const auto &curve=body.curves[component];
    if(curve) {const auto d=curve->domain();const auto p=curve->point(d.lo+.5*d.length());reference.point.x=p.x();reference.point.y=p.y();reference.point.z=p.z();}
}

bool geometryRefPath(const GeometryRef &ref, int owner, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies,
                     std::vector<PathSegment> &segments, QString *error) {
    return geometryRefPath(ref, owner, sketches, bodies, segments, error, GeometryRefTopology::Legacy);
}

bool geometryRefPath(const GeometryRef &ref, int owner, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies,
                     std::vector<PathSegment> &segments, QString *error, GeometryRefTopology topology) {
    segments.clear();
    if (owner < 0) owner = int(bodies.size());
    try {
        if (ref.kind == 4 || ref.kind == 9) {
            const int bodyIndex = referenceBody(ref, owner, bodies);
            if (bodyIndex < 0) return setError(error, QStringLiteral("il corpo del riferimento non esiste piu'")), false;
            const ExtrusionObject &body = bodies.at(bodyIndex);
            if (ref.kind == 9) {
                if (!body.curve) return setError(error, QStringLiteral("la curva \"%1\" non e' valida").arg(body.name)), false;
                const ForgeCurve curve = bodyCurveForReference(body, ref);
                if(!curve)return setError(error,QStringLiteral("il ramo della curva di riferimento non esiste piu': verificare le sorgenti")),false;
                segments.push_back({curve, curve->domain()});
                return true;
            }
            if (!body.forgeBody) return setError(error, QStringLiteral("il corpo \"%1\" non ha geometria").arg(body.name)), false;
            TopologyReferenceResolution resolution;
            const auto attachment = topology == GeometryRefTopology::RequireNamedEndpoint
                ? EdgeAttachment::Endpoint : EdgeAttachment::OnEdge;
            const EdgeId edge = resolveEdgeReference(*body.forgeBody, ref.point, std::numeric_limits<double>::max(),
                                                     ReferenceState::Same, &resolution, attachment);
            if (!topologyNameResolved(ref.point, topology, resolution, error)) return false;
            if (!edge.valid()) return setError(error, QStringLiteral("lo spigolo non esiste piu' in \"%1\"").arg(body.name)), false;
            const Edge &e = body.forgeBody->edge(edge);
            segments.push_back({e.curve, e.range});
            return true;
        }
        if (ref.kind == 7) {
            const int sketchIndex = sketchReferenceSourceIndex(ref, sketches, bodies);
            if (sketchIndex < 0) return setError(error, QStringLiteral("lo schizzo del riferimento non esiste piu'")), false;
            const SketchObject &sketch = sketches.at(sketchIndex);
            if (!sketchReferenceResolved(sketch, ref.element, topology, error)) return false;
            if (sketch.datumPlane >= owner && owner >= 0)
                return setError(error, QStringLiteral("lo schizzo \"%1\" sta su un piano successivo").arg(sketch.name)), false;
            if (ref.element.kind == -1) return sketchPath(sketch, segments, error);
            if (ref.element.kind == 0) {
                if (ref.element.element < 0 || ref.element.element >= sketch.segments.size())
                    return setError(error, QStringLiteral("il segmento dello schizzo \"%1\" non esiste piu'").arg(sketch.name)), false;
                const SketchSegment &s = sketch.segments.at(ref.element.element);
                const Vec3 a = sketchToWorld(s.first, sketch), b = sketchToWorld(s.second, sketch);
                if (distance(a, b) < 1e-12) return setError(error, QStringLiteral("segmento di lunghezza nulla")), false;
                segments.push_back({std::make_shared<Line<3>>(a, b - a), Interval{0.0, distance(a, b)}});
                return true;
            }
            if (ref.element.kind != 1 || ref.element.element < 0 || ref.element.element >= sketch.curves.size())
                return setError(error, QStringLiteral("la curva dello schizzo \"%1\" non esiste piu'").arg(sketch.name)), false;
            const Frame3 plane = sketchAxes(sketch);
            for (const ProfileSegment &piece : curveGeometry(sketch.curves.at(ref.element.element)))
                segments.push_back({embedCurve(piece.curve, plane), piece.range});
            if (segments.empty()) return setError(error, QStringLiteral("la curva dello schizzo \"%1\" non ha geometria").arg(sketch.name)), false;
            return true;
        }
    } catch (const std::exception &failure) {
        segments.clear();
        setError(error, QString::fromUtf8(failure.what()));
        return false;
    }
    return setError(error, QStringLiteral("serve uno spigolo, un'entita' di uno schizzo o una curva")), false;
}

bool computeDatum(const DatumParameters &parameters, int index, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies,
                  SketchFrame &frame, QString *error, DatumHandle *handle) {
    const QVector<DatumMode> &modes = datumModes();
    if (parameters.mode < 0 || parameters.mode >= modes.size()) return setError(error, QStringLiteral("Modo del piano non valido.")), false;
    const DatumMode &mode = modes.at(parameters.mode);
    if (parameters.refs.size() < mode.roles.size()) return setError(error, QStringLiteral("Mancano dei riferimenti.")), false;
    QVector<ResolvedRef> refs(mode.roles.size());
    for (int k = 0; k < mode.roles.size(); ++k) {
        QString reason;
        if (!resolveGeometryRef(parameters.refs.at(k), index, sketches, bodies, refs[k], &reason))
            return setError(error, QStringLiteral("%1 %2.").arg(mode.labels.at(k), reason)), false;
        const int role = mode.roles.at(k);
        const bool ok = (role == DatumRolePlane && refs[k].hasPlane) || (role == DatumRolePoint && refs[k].hasPoint)
                     || (role == DatumRoleLine && refs[k].hasLine) || (role == DatumRoleCurve && refs[k].hasCurve);
        if (!ok) {
            const QString what = role == DatumRolePlane ? QStringLiteral("un piano") : role == DatumRolePoint ? QStringLiteral("un punto")
                               : role == DatumRoleLine  ? QStringLiteral("una retta (spigolo rettilineo, segmento, asse o faccia cilindrica)")
                                                        : QStringLiteral("una curva");
            return setError(error, QStringLiteral("%1 serve %2.").arg(mode.labels.at(k), what)), false;
        }
    }
    // Scala per le tolleranze: la distanza dei punti in gioco dall'origine.
    double scale = 1.0;
    for (const ResolvedRef &r : refs) scale = std::max(scale, norm(r.point));
    Vec3 n, c;
    switch (parameters.mode) {
    case 0: {
        n = refs[0].direction;
        double distance = parameters.distance;
        if (parameters.hasOffsetPoint()) {
            ResolvedRef point;
            QString reason;
            if (!resolveGeometryRef(parameters.refs.at(1), index, sketches, bodies, point, &reason,
                                    GeometryRefTopology::RequireName) || !point.hasPoint)
                return setError(error, QStringLiteral("Punto di distanza mancante. %1").arg(reason)), false;
            distance = dot(point.point - refs[0].point, n);
            if (parameters.oppositePoint) distance = -distance;
        }
        c = refs[0].point + distance * n;
        if (handle) *handle = {refs[0].point, n, {}, distance};
        break;
    }
    case 1: {
        const Vec3 a = refs[0].point, b = refs[1].point, d = refs[2].point;
        const Vec3 normal = cross(b - a, d - a);
        if (norm(normal) <= 1e-12 * scale * scale) return setError(error, QStringLiteral("I tre punti sono allineati (o coincidenti).")), false;
        n = normalized(normal);
        c = (a + b + d) / 3.0;
        break;
    }
    case 2: {
        Vec3 foot, tangent;
        if (!refs[0].nearest || !refs[0].nearest(refs[1].point, foot, tangent))
            return setError(error, QStringLiteral("Tangente della curva non definita in quel punto.")), false;
        n = tangent;
        c = parameters.onCurve ? foot : refs[1].point;
        break;
    }
    case 3: {
        const Vec3 d = refs[0].direction, v = refs[1].point - refs[0].point;
        const Vec3 w = v - dot(v, d) * d;
        if (norm(w) <= 1e-9 * scale) return setError(error, QStringLiteral("Il punto sta sulla retta: il piano non e' definito.")), false;
        n = normalized(cross(d, w));
        c = refs[0].point + dot(v, d) * d + 0.5 * w;
        break;
    }
    case 4:
        n = refs[0].direction;
        c = refs[1].point;
        break;
    case 5: {
        const Vec3 d = refs[1].direction, n0 = refs[0].direction;
        const Vec3 p = n0 - dot(n0, d) * d;
        if (norm(p) <= 1e-9) return setError(error, QStringLiteral("La retta e' perpendicolare al piano: l'angolo non e' definito.")), false;
        const Vec3 m = normalized(p);
        const double a = parameters.angle * M_PI / 180.0;
        n = std::cos(a) * m + std::sin(a) * cross(d, m);
        // Il centro: il punto della retta piu' vicino al punto del piano.
        c = refs[1].point + dot(refs[0].point - refs[1].point, d) * d;
        if (handle) *handle = {c, d, cross(d, m), 0.0};
        break;
    }
    case 6: {
        Vec3 n1 = refs[0].direction, n2 = refs[1].direction;
        if (dot(n1, n2) < 0.0) n2 = -n2;
        const double d1 = dot(n1, refs[0].point), d2 = dot(n2, refs[1].point);
        const Vec3 sum = n1 + n2;
        // Paralleli: il piano a meta'; altrimenti il bisettore (n1 + n2) . x = d1 + d2, che per piani quasi paralleli e' lo stesso.
        n = normalized(sum);
        const double offset = (d1 + d2) / norm(sum);
        const Vec3 middle = 0.5 * (refs[0].point + refs[1].point);
        c = middle - (dot(n, middle) - offset) * n;
        break;
    }
    default: return setError(error, QStringLiteral("Modo del piano non valido.")), false;
    }
    if (parameters.flip) n = -n;
    if (!(norm(n) > 0.5) || !std::isfinite(c.x()) || !std::isfinite(c.y()) || !std::isfinite(c.z()))
        return setError(error, QStringLiteral("Piano non definito.")), false;
    frame = faceSketchFrame(c, normalized(n));
    for (int k = 0; k < 3; ++k) frame.origin[k] = c[k];
    return true;
}

QString geometryRefText(const GeometryRef &ref, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies) {
    static const char *planes[] = {"XY", "XZ", "YZ"}, *axes[] = {"X", "Y", "Z"};
    const auto bodyName = [&](int i) {
        if (ref.featureId)
            for (const ExtrusionObject &body : bodies)
                if (body.featureId == ref.featureId) return body.name;
        return i >= 0 && i < bodies.size() ? bodies.at(i).name : QStringLiteral("?");
    };
    const auto sketchName = [&](int i) { return i >= 0 && i < sketches.size() ? sketches.at(i).name : QStringLiteral("?"); };
    if (isDatumEdgePoint(ref))
        return (ref.element.kind == kDatumEdgeCenter ? QStringLiteral("Centro dello spigolo di %1")
                                                     : QStringLiteral("Punto medio dello spigolo di %1")).arg(bodyName(ref.index));
    if (isSketchApparentReference(ref))
        return QStringLiteral("Contorno apparente della faccia F%1 di %2").arg(ref.point.subshape).arg(bodyName(ref.index));
    if (ref.kind == 11) return QStringLiteral("Sezione di %1").arg(
        ref.index >= 0 && ref.index < bodies.size() ? bodies[ref.index].name : QStringLiteral("corpo eliminato"));
    switch (ref.kind) {
    case 0: return QStringLiteral("Origine");
    case 1: return ref.index >= 0 && ref.index < 3 ? QStringLiteral("Piano %1").arg(QLatin1String(planes[ref.index])) : QStringLiteral("Piano");
    case 2: return ref.index >= 0 && ref.index < 3 ? QStringLiteral("Asse %1").arg(QLatin1String(axes[ref.index])) : QStringLiteral("Asse");
    case 3: return QStringLiteral("Vertice di %1").arg(bodyName(ref.index));
    case 4: return QStringLiteral("Spigolo di %1").arg(bodyName(ref.index));
    case 5: return QStringLiteral("Faccia di %1").arg(bodyName(ref.index));
    case 6:
        if (ref.element.kind == 2) return QStringLiteral("Origine di %1").arg(sketchName(ref.index));
        if (ref.element.kind == 1 && ref.index >= 0 && ref.index < sketches.size()) {
            const auto &curves = sketches.at(ref.index).curves;
            const int curve = ref.element.element;
            if (curve >= 0 && curve < curves.size() && curves.at(curve).tool == DrawingTool::Spline
                && ref.element.point >= 0 && ref.element.point < curves.at(curve).controlPoints.size())
                return QStringLiteral("Nodo %1 della spline %2 di %3")
                    .arg(ref.element.point + 1).arg(curve + 1).arg(sketchName(ref.index));
        }
        return QStringLiteral("Punto di %1").arg(sketchName(ref.index));
    case 7:
        if (ref.isSketchChain()) return QStringLiteral("%1 (%2 tratti)").arg(sketchName(ref.index)).arg(ref.sketchChain.size());
        if (ref.element.kind == -1) return QStringLiteral("%1 (schizzo intero)").arg(sketchName(ref.index));
        return (ref.element.kind == 0 ? QStringLiteral("Segmento %1 di %2") : QStringLiteral("Curva %1 di %2")).arg(ref.element.element + 1).arg(sketchName(ref.index));
    case 8: return bodyName(ref.index);
    case 9: return bodyName(ref.index);
    case 10:
        if (ref.point.geometry == kSpatialCurveReference && ref.element.element == kMissingSpatialNode)
            return QStringLiteral("Nodo mancante di %1").arg(bodyName(ref.index));
        if (ref.point.geometry == kSpatialCurveReference && ref.element.element >= 0)
            return QStringLiteral("Nodo %1 di %2").arg(ref.element.element + 1).arg(bodyName(ref.index));
        return QStringLiteral("%1 di %2").arg(ref.element.point == 1 ? QStringLiteral("Fine") : QStringLiteral("Inizio"), bodyName(ref.index));
    default: return QStringLiteral("(da scegliere)");
    }
}

}

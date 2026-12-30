#include "cad_sketch_refs.h"
#include "cad_sketch_apparent.h"
#include "fk_apparent_contour.h"
#include "cad_sketch_section_selection.h"
#include "fk_sketch_projection.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <limits>

#include "cad_constraints.h"
#include "cad_datum.h"
#include "cad_feature_dependencies.h"
#include "cad_curve_solver.h"
#include "cad_kernel.h"
#include "fk_boolean.h"
#include "fk_bspline.h"
#include "fk_bspline_surface.h"
#include "fk_classify.h"
#include "fk_curve_algo.h"
#include "fk_curve_ops.h"
#include "fk_helix.h"
#include "fk_helix_projection.h"
#include "fk_intersect.h"
#include "fk_nurbs.h"
#include "fk_precision.h"
#include "fk_offset.h"
#include "fk_sheet.h"
#include "fk_sew.h"
#include "cad_topology_ref.h"
#include "cad_element_names.h"

namespace ForgeCad {
namespace {

using namespace Kernel;

void appendSegment(SketchObject &sketch, const QPointF &a, const QPointF &b, bool construction) {
    sketch.segments.append({a, b});
    sketch.constraints.append(-1);
    sketch.segmentLengths.append(0.0);
    sketch.segmentAngles.append(-1.0);
    if (construction) sketch.constructionSegments.append(sketch.segments.size() - 1);
}

// Una curva vincolata al piano puo' terminare appena fuori per arrotondamento.
PlaneRoots<3> sketchContactRoots(const Curve<3> &curve, const Interval &range, const Frame3 &plane, double tolerance) {
    const Vec3 &normal = plane.zDir();
    const Vec3 &origin = plane.origin();
    auto roots = planeRoots<3>(curve, range, normal, dot(normal, origin), tolerance);
    for (double t : {range.lo, range.hi}) {
        if (std::any_of(roots.coincident.begin(), roots.coincident.end(),
                        [t](const Interval &span) { return span.contains(t); })) continue;
        const Vec3 point = curve.point(t);
        const double roundoff = 64 * std::numeric_limits<double>::epsilon() * std::max({1.0, norm(origin), norm(point)});
        if (std::fabs(dot(normal, point - origin)) > std::min(roundoff, tolerance)) continue;
        if (std::none_of(roots.parameters.begin(), roots.parameters.end(),
                         [&](double root) { return distance(point, curve.point(root)) <= roundoff; }))
            roots.parameters.push_back(t);
    }
    std::sort(roots.parameters.begin(), roots.parameters.end());
    return roots;
}

// Il solido sta tutto dalla parte n . (x - origin) <= tolerance? Certezza
// esatta, altrimenti falso (e si usa la booleana). Il massimo della funzione
// lineare h sul bordo del solido si raggiunge sul bordo di una faccia (i suoi
// edge: estremi e radici di h = tolerance dentro il tratto, esatte) o in un
// punto critico interno (normale della superficie parallela a n): piani,
// cilindri e superfici estruse non ne hanno di propri (lungo le rette della
// superficie h e' lineare, e la retta per un punto interno esce dalla faccia
// sul bordo); il cono ha il vertice; la sfera i due punti c +- r n; il toro
// quattro punti (o due cerchi se n e' parallelo all'asse). Un punto critico
// sopra la soglia che sta nella faccia rompe la condizione; un cerchio critico
// sopra la soglia non puo' toccare il bordo (che sta sotto) e si prova in un punto.
bool onOneSide(const Body &body, const Vec3 &origin, const Vec3 &n, double tolerance) {
    const auto height = [&](const Vec3 &p) { return dot(n, p - origin); };
    for (VertexId v : body.vertices())
        if (height(body.vertex(v).point) > tolerance) return false;
    for (EdgeId e : body.edges()) {
        const Edge &edge = body.edge(e);
        if (!edge.curve) continue;
        if (height(edge.curve->point(edge.range.lo)) > tolerance || height(edge.curve->point(edge.range.hi)) > tolerance) return false;
        const PlaneRoots<3> roots = planeRoots<3>(*edge.curve, edge.range, n, dot(n, origin) + tolerance, 1e-3 * tolerance);
        if (!roots.coincident.empty()) return false;
        const double margin = 1e-12 * std::max(1.0, edge.range.length());
        for (double t : roots.parameters)
            if (t > edge.range.lo + margin && t < edge.range.hi - margin) return false;
    }
    const auto inside = [&](FaceId f, const Vec3 &p) {
        return height(p) > tolerance && classifyPointOnFace(body, f, p, 1e-3 * tolerance) != PointLocation::Outside;
    };
    for (FaceId f : body.faces()) {
        const Surface &surface = *body.face(f).surface;
        switch (surface.type()) {
        case SurfaceType::Plane:
        case SurfaceType::Cylinder:
        case SurfaceType::Extrusion:
            break;
        case SurfaceType::Cone:
            if (height(static_cast<const ConicalSurface &>(surface).apex()) > tolerance) return false;
            break;
        case SurfaceType::Sphere: {
            const auto &sphere = static_cast<const SphericalSurface &>(surface);
            if (inside(f, sphere.frame().origin() + sphere.radius() * n)) return false;
            break;
        }
        case SurfaceType::Torus: {
            const auto &torus = static_cast<const ToroidalSurface &>(surface);
            const Frame3 &frame = torus.frame();
            const double R = torus.majorRadius(), r = torus.minorRadius();
            if (!(R > r)) return false;  // toro a fuso: punti singolari
            const Vec3 c = frame.origin(), a = frame.zDir();
            const double na = dot(n, a);
            if (std::fabs(na) >= 1.0 - 1e-12) {
                // Il cerchio piu' alto (v = +-pi/2), tutto dentro o tutto fuori: un suo punto.
                if (inside(f, c + R * frame.xDir() + (na > 0.0 ? r : -r) * a)) return false;
                break;
            }
            const Vec3 p = normalized(n - na * a);
            const double np = norm(n - na * a);
            for (double sigma : {1.0, -1.0})
                for (double s : {1.0, -1.0}) {
                    const double cosV = sigma * s * np, sinV = s * na;
                    if (inside(f, c + (R + r * cosV) * sigma * p + r * sinV * a)) return false;
                }
            break;
        }
        case SurfaceType::BSpline: {
            // Inviluppo convesso dei poli (pesi positivi): basta che i poli stiano sotto la soglia.
            const auto &spline = static_cast<const BSplineSurface &>(surface);
            for (int i = 0; i < spline.uPoleCount(); ++i)
                for (int j = 0; j < spline.vPoleCount(); ++j)
                    if (!(spline.weight(i, j) > 0.0) || height(spline.pole(i, j)) > tolerance) return false;
            break;
        }
        default:
            return false;  // rivoluzioni: non si sa dire in modo esatto
        }
    }
    return true;
}

// Bound traversal before any wrapper-delegated query or sampled fallback.
const Curve<3> &projectionBasis(const Curve<3> &curve) {
    const Curve<3> *basis = &curve;
    std::size_t depth = 0;
    while (basis->type() == CurveType::Trimmed || basis->type() == CurveType::Transformed) {
        cancellationPoint();
        if (++depth > 256)
            throw std::domain_error("proiezione curva: budget wrapper esaurito");
        if (basis->type() == CurveType::Trimmed)
            basis = static_cast<const TrimmedCurve<3> *>(basis)->basis().get();
        else
            basis = static_cast<const TransformedCurve *>(basis)->basis().get();
    }
    return *basis;
}

bool needsProjectionFit(const Curve<3> &curve) { return projectionBasis(curve).type() == CurveType::Other; }

const Curve<3> *basisOf(const Curve<3> *curve) {
    while (curve && curve->type() == CurveType::Trimmed) curve = static_cast<const TrimmedCurve<3> *>(curve)->basis().get();
    return curve;
}

}

QString sketchReferenceLabel(const GeometryRef &source, const QVector<SketchObject> &sketches,
                             const QVector<ExtrusionObject> &bodies) {
    GeometryRef ref=source;
    if (isBodyRef(ref) || isSketchRef(ref)) ref.index=sketchReferenceSourceIndex(ref,sketches,bodies);
    QString label=geometryRefText(ref,sketches,bodies);
    if (ref.kind>=3 && ref.kind<=5 && ref.point.subshape>=0) {
        const QString type=ref.kind==3?QStringLiteral("Vertice"):ref.kind==4?QStringLiteral("Spigolo"):QStringLiteral("Faccia");
        const QChar code=ref.kind==3?QChar('V'):ref.kind==4?QChar('E'):QChar('F');
        label.replace(type+QStringLiteral(" di "),type+QStringLiteral(" %1%2 di ").arg(code).arg(ref.point.subshape));
    }
    if (ref.featureId) label+=QStringLiteral(" [ID %1]").arg(ref.featureId);
    return label;
}

QString appendProjectedCurve(SketchObject &sketch, const CurvePtr<3> &curve, const Interval &range, bool construction, bool fixed,
                             QVector<SketchEntity> *created) {
    if (!curve || !(range.hi > range.lo)) return QStringLiteral("Curva non valida.");
    const Frame3 frame = sketchAxes(sketch);
    const auto local = [&](const Vec3 &p) {
        const Vec3 q = frame.toLocal(p);
        return QPointF(q.x(), q.y());
    };
    const int segmentsBefore = sketch.segments.size(), curvesBefore = sketch.curves.size();
    try {
        if (isImplicitSketchProjection(projectionBasis(*curve)))
            return QStringLiteral(
                "La curva proiettata implicita non puo' essere convertita in schizzo senza un'approssimazione NURBS esplicita.");
        const Curve<3> *basis = basisOf(curve.get());
        if (basis->type() == CurveType::Line) {
            const QPointF a = local(curve->point(range.lo)), b = local(curve->point(range.hi));
            if (std::hypot(b.x() - a.x(), b.y() - a.y()) <= sketchConnectionTolerance())
                return QStringLiteral("Lo spigolo e' perpendicolare al piano dello schizzo: la sua proiezione e' un punto.");
            appendSegment(sketch, a, b, construction);
        } else if (basis->type() == CurveType::Circle
                   && std::fabs(std::fabs(dot(normalized(cross(static_cast<const Circle<3> *>(basis)->xAxis(), static_cast<const Circle<3> *>(basis)->yAxis())),
                                              frame.zDir())) - 1.0) <= 1e-12) {
            // Cerchio in un piano parallelo: cerchio o arco (antiorario attorno alla normale dello schizzo).
            const auto *circle = static_cast<const Circle<3> *>(basis);
            const Vec3 axis = normalized(cross(circle->xAxis(), circle->yAxis()));
            CurveObject object;
            object.construction = construction;
            const QPointF center = local(circle->center());
            if (range.hi - range.lo >= kTwoPi - 1e-12) {
                object.tool = DrawingTool::Circle;
                object.controlPoints = {center, local(curve->point(range.lo))};
            } else {
                object.tool = DrawingTool::Arc;
                const QPointF start = local(curve->point(range.lo)), end = local(curve->point(range.hi));
                const bool counterClockwise = dot(axis, frame.zDir()) > 0.0;
                object.controlPoints = {center, counterClockwise ? start : end, counterClockwise ? end : start};
            }
            recalculateCurve(object);
            sketch.curves.append(object);
        } else {
            // B-spline razionale esatta (le eliche e le altre curve "Other" dalla loro B-spline).
            BSplineCurve<3> spline(1, {0.0, 0.0, 1.0, 1.0}, {Vec3(), Vec3(1, 0, 0)});
            if (const auto *helix = dynamic_cast<const HelixCurve *>(basis)) {
                // La proiezione e' affine: poli e nodi della B-spline
                // approssimata dell'elica possono essere proiettati senza
                // scomporla e ricomporla due volte in tratti di Bezier.
                const BSplineCurve<3> full = helixBSpline(*helix, linearResolution());
                if (std::fabs(range.lo - full.domain().lo) <= 1e-12
                    && std::fabs(range.hi - full.domain().hi) <= 1e-12) {
                    spline = full;
                } else {
                    spline = joinBezierPieces(standardBezierPieces(full, range));
                }
            } else if (needsProjectionFit(*curve)) {
                // A wrapped Helix retains its original analytic provenance.
                // Fit directly in sketch coordinates, then certify the actual
                // Qt controls after recalculateCurve, before publishing them.
                if (const auto projected = Kernel::detail::projectHelixCertified(curve, range, frame, linearResolution())) {
                    CurveObject object;
                    object.tool = DrawingTool::Converted;
                    object.construction = construction;
                    object.degree = projected->degree();
                    for (const Vec2 &p : projected->poles())
                        object.controlPoints.append(QPointF(p.x(), p.y()));
                    for (double k : projected->knots())
                        object.knots.append(k);
                    recalculateCurve(object);
                    const auto actual = curveGeometry(object);
                    if (!object.numericallyValid || actual.size() != 1 || actual.front().range.lo != range.lo ||
                        actual.front().range.hi != range.hi)
                        throw std::domain_error("proiezione elica: curva finale non valida");
                    Kernel::detail::requireHelixProjection(curve, range, frame, actual.front().curve, linearResolution());
                    sketch.curves.append(object);
                    // The sampled collinearity shortcut below is outside this
                    // certificate. Keep the certified Converted representation.
                    goto done;
                }
                // Le curve procedurali (ad esempio isoparametriche) non
                // hanno necessariamente una forma razionale: le approssima
                // il fitter adattivo, poi la proiezione affine dei poli.
                spline=*fitCurve([&](double t){return curve->point(t);},range,curve->breakpoints(range),linearResolution());
            } else {
                std::vector<BSplineCurve<3>> pieces = standardBezierPieces(*curve, range);
                int degree = 1;
                for (const BSplineCurve<3> &piece : pieces) degree = std::max(degree, piece.degree());
                bool sameDegree = true;
                for (const BSplineCurve<3> &piece : pieces) sameDegree = sameDegree && piece.degree() == degree;
                spline = joinBezierPieces(sameDegree ? pieces : standardBezierPieces(*curve, range, degree));
            }
            // Curva in un piano perpendicolare allo schizzo (i poli proiettati stanno
            // su una retta): la proiezione e' il segmento tra i punti estremi della curva lungo la retta.
            std::vector<QPointF> projected;
            for (const Vec3 &p : spline.poles()) projected.push_back(local(p));
            QPointF a = projected.front(), b = projected.front();
            double span = 0.0;
            // Due scansioni lineari bastano a scegliere una direzione:
            // non serve cercare la coppia piu' lontana fra tutti i poli.
            for (const QPointF &p : projected) {
                const double d=std::hypot(p.x()-a.x(),p.y()-a.y());
                if(d>span){span=d;b=p;}
            }
            a=b;span=0;
            for (const QPointF &p : projected) {
                const double d=std::hypot(p.x()-a.x(),p.y()-a.y());
                if(d>span){span=d;b=p;}
            }
            bool collinear = span > sketchConnectionTolerance();
            for (const QPointF &p : projected) {
                const QPointF d = b - a, r = p - a;
                collinear = collinear && std::fabs(d.x() * r.y() - d.y() * r.x()) / span <= 1e-9 * std::max(1.0, span);
            }
            if (collinear) {
                // Estremi di e . C(t) (e = la retta nel piano, in 3D): campioni e Newton sulle derivate esatte.
                const Vec3 e = normalized(frame.xDir() * ((b - a).x() / span) + frame.yDir() * ((b - a).y() / span));
                double lowest = std::numeric_limits<double>::max(), highest = -lowest;
                Vec3 low, high;
                std::vector<double> breaks = spline.breakpoints(spline.domain());
                for (std::size_t k = 0; k + 1 < breaks.size(); ++k)
                    for (int i = 0; i <= 32; ++i)
                        for (const double sign : {1.0, -1.0}) {
                            double t = breaks[k] + (breaks[k + 1] - breaks[k]) * i / 32.0;
                            for (int iteration = 0; iteration < 30; ++iteration) {
                                Vec3 d[3];
                                spline.evaluate(t, 2, d);
                                const double g = sign * dot(d[1], e), h = sign * dot(d[2], e);
                                if (!(h < 0.0)) break;  // cerca il massimo di sign * e . C
                                const double next = std::clamp(t - g / h, breaks[k], breaks[k + 1]);
                                if (std::fabs(next - t) <= 1e-15 * std::max(1.0, std::fabs(t))) break;
                                t = next;
                            }
                            const Vec3 p = spline.point(t);
                            const double v = dot(p, e);
                            if (v < lowest) lowest = v, low = p;
                            if (v > highest) highest = v, high = p;
                        }
                appendSegment(sketch, local(low), local(high), construction);
                goto done;
            }
            {
            CurveObject object;
            object.tool = DrawingTool::Converted;
            object.construction = construction;
            object.degree = spline.degree();
            for (const Vec3 &p : spline.poles()) object.controlPoints.append(local(p));
            for (double w : spline.weights()) object.weights.append(w);
            for (double k : spline.knots()) object.knots.append(k);
            recalculateCurve(object);
            if (!object.numericallyValid) return QStringLiteral("La proiezione della curva sul piano dello schizzo e' degenere.");
            sketch.curves.append(object);
            }
        }
    done:;
    } catch (const std::exception &failure) {
        return QStringLiteral("Proiezione non riuscita: %1").arg(QString::fromUtf8(failure.what()));
    }
    for (int i = segmentsBefore; i < sketch.segments.size(); ++i) {
        if (created) created->append({0, i});
        if (fixed) sketch.geometricConstraints.append(makeConstraint(sketch, ConstraintType::Fix, {{0, i, -1}}));
    }
    for (int i = curvesBefore; i < sketch.curves.size(); ++i) {
        if (created) created->append({1, i});
        if (fixed) sketch.geometricConstraints.append(makeConstraint(sketch, ConstraintType::Fix, {{1, i, -1}}));
    }
    return {};
}

QString appendSectionCurves(SketchObject &sketch, const Body &body, bool construction, bool fixed, QVector<SketchEntity> *created) {
    try {
        const Frame3 frame = sketchAxes(sketch);
        Box box;
        for (FaceId f : body.faces()) box.add(faceBox(body, f));
        const Vec3 middle = 0.5 * (box.lo + box.hi);
        const double half = 2.0 * std::max(1.0, box.diagonal()) + distance(frame.origin(), middle);
        if (body.isSheet()) {
            const Body plane = makePlaneSheet(frame, half);
            const auto curves = bodySectionCurves(plane, body);
            if (curves.empty()) return QStringLiteral("Il piano dello schizzo non interseca la superficie.");
            for (const auto &section : curves) {
                const QString error = appendProjectedCurve(sketch, section.curve, section.range, construction, fixed, created);
                if (!error.isEmpty()) return error;
            }
            return {};
        }
        // Piano d'appoggio (il solido tutto da una parte: lo schizzo su una sua
        // faccia piana): la sezione sono le facce piane che stanno nel piano, e le
        // curve i loro bordi, gli edge esatti del corpo (quelli tra due facce del
        // piano sono interni). Niente booleana, che con tutto il bordo sulla
        // lamina e' lenta.
        const Vec3 normal = frame.zDir();
        if (onOneSide(body, frame.origin(), normal, linearResolution()) || onOneSide(body, frame.origin(), -normal, linearResolution())) {
            std::vector<FaceId> onPlane;
            for (FaceId f : body.faces()) {
                const Surface &surface = *body.face(f).surface;
                if (surface.type() != SurfaceType::Plane) continue;
                const Frame3 &plane = static_cast<const Plane &>(surface).frame();
                if (norm(cross(plane.zDir(), normal)) <= 1e-12 && std::fabs(dot(plane.origin() - frame.origin(), normal)) <= linearResolution())
                    onPlane.push_back(f);
            }
            const auto inPlane = [&](FaceId f) { return std::find(onPlane.begin(), onPlane.end(), f) != onPlane.end(); };
            int count = 0;
            for (EdgeId e : body.edges()) {
                const Edge &edge = body.edge(e);
                if (!edge.curve || body.isLaminar(e) || inPlane(body.finFace(edge.forward)) == inPlane(body.finFace(edge.backward))) continue;
                const QString error = appendProjectedCurve(sketch, edge.curve, edge.range, construction, fixed, created);
                if (!error.isEmpty()) return error;
                ++count;
            }
            if (count == 0) return QStringLiteral("Il piano dello schizzo non taglia il solido.");
            return {};
        }
        // La parte del piano dentro il solido: i suoi bordi sono la sezione.
        const Body sheet = makePlaneSheet(frame, half);
        const Body inside = booleanOperation(sheet, body, Kernel::BooleanOperation::Intersect);
        int count = 0;
        for (EdgeId e : inside.edges()) {
            if (!inside.isLaminar(e)) continue;
            const Edge &edge = inside.edge(e);
            const QString error = appendProjectedCurve(sketch, edge.curve, edge.range, construction, fixed, created);
            if (!error.isEmpty()) return error;
            ++count;
        }
        if (count == 0) return QStringLiteral("Il piano dello schizzo non taglia il solido.");
    } catch (const std::exception &failure) {
        return QStringLiteral("Sezione non riuscita: %1").arg(QString::fromUtf8(failure.what()));
    }
    return {};
}

QString refreshSurfacePierce(const SketchObject &sketch, SketchConstraint &constraint,
                            const Body &body, const GeometryRef &surface, const QString &name) {
    auto data = std::make_shared<SketchPierceData>();
    data->surface = surface;
    data->name = name;
    const auto fail = [&](const QString &error) {
        data->error = error;
        constraint.pierce = data;
        return error;
    };
    try {
        if (surface.kind != 5) return fail(QStringLiteral("Scegli una faccia della superficie o del solido."));
        const FaceId face = resolveFaceReference(body, surface.point, 1e-6);
        if (!face.valid()) return fail(QStringLiteral("La faccia del vincolo Pierce non esiste piu'."));
        const Frame3 frame = sketchAxes(sketch);
        const Surface &geometry = *body.face(face).surface;
        if (geometry.type() == SurfaceType::Plane) {
            const Frame3 &plane = static_cast<const Plane &>(geometry).frame();
            if (norm(cross(plane.zDir(),frame.zDir())) <= 1e-12
                && std::fabs(dot(plane.origin()-frame.origin(),frame.zDir())) <= linearResolution())
                return fail(QStringLiteral("La faccia e' complanare allo schizzo: non definisce un'intersezione Pierce."));
        }
        SketchObject section;
        section.plane = sketch.plane;
        section.frame = sketch.frame;
        section.customFrame = sketch.customFrame;
        const Body sheet = facesAsSheet(body,{face});
        const QString error = appendSectionCurves(section,sheet,true,false);
        if (!error.isEmpty()) return fail(error);
        data->segments = std::move(section.segments);
        data->curves = std::move(section.curves);
        constraint.pierce = data;
        return {};
    } catch (const std::exception &error) {
        return fail(QStringLiteral("Pierce non riuscito: %1").arg(QString::fromUtf8(error.what())));
    }
}

QString refreshCurvePierce(const SketchObject &sketch,SketchConstraint &constraint,const GeometryRef &source,
    const QVector<SketchObject> &sketches,const QVector<ExtrusionObject> &bodies) {
    auto data=std::make_shared<SketchPierceData>();data->surface=source;
    const auto fail=[&](const QString &error){data->error=error;constraint.pierce=data;return error;};
    try {
        if(source.kind!=9)return fail(QStringLiteral("Scegli una curva 3D per il vincolo Pierce."));
        GeometryRef resolved=source;resolved.index=sketchReferenceSourceIndex(source,sketches,bodies);
        if(resolved.index<0 || bodies[resolved.index].suppressed || !bodies[resolved.index].error.isEmpty())
            return fail(QStringLiteral("La curva sorgente del vincolo Pierce non e' disponibile."));
        std::vector<PathSegment> pieces;QString error;
        if(!geometryRefPath(resolved,bodies.size(),sketches,bodies,pieces,&error))return fail(error);
        const auto frame=sketchAxes(sketch);
        for(const auto &piece:pieces) {
            const auto roots = sketchContactRoots(*piece.curve, piece.range, frame, 1e-9);
            if(!roots.coincident.empty())return fail(QStringLiteral("La curva e' complanare allo schizzo: Pierce richiede un'intersezione isolata."));
            for(double t:roots.parameters) {
                const auto p=frame.toLocal(piece.curve->point(t));const QPointF point(p.x(),p.y());
                data->segments.append({point,point});
            }
        }
        if(data->segments.isEmpty())return fail(QStringLiteral("La curva 3D non attraversa il piano dello schizzo."));
        data->name=bodies[resolved.index].name;
        constraint.pierce=data;return {};
    } catch(const std::exception &error) {return fail(QStringLiteral("Pierce sulla curva non riuscito: %1").arg(QString::fromUtf8(error.what())));}
}

QString appendProjectedSketchEntity(SketchObject &sketch, const SketchObject &source, SketchEntity entity,
                                    bool construction, QVector<SketchEntity> *created) {
    try {
        const Frame3 from = sketchAxes(source);
        std::vector<ProfileSegment> pieces;
        if (entity.kind == 0 && entity.index >= 0 && entity.index < source.segments.size()) {
            const SketchSegment &segment = source.segments.at(entity.index);
            const Vec2 a(segment.first.x(), segment.first.y()), b(segment.second.x(), segment.second.y());
            const double length = distance(a, b);
            if (length <= sketchConnectionTolerance()) return QStringLiteral("Il segmento sorgente e' un punto.");
            pieces.push_back({std::make_shared<Line<2>>(a, (b - a) / length), {0.0, length}});
        } else if (entity.kind == 1 && entity.index >= 0 && entity.index < source.curves.size()) {
            const auto geometry = curveGeometry(source.curves.at(entity.index));
            for (const auto &piece : geometry) pieces.push_back(piece);
        } else return QStringLiteral("Entita' dello schizzo sorgente non valida.");
        if (pieces.empty()) return QStringLiteral("La curva sorgente non contiene geometria utilizzabile.");
        SketchObject work = sketch;
        QVector<SketchEntity> made;
        for (const ProfileSegment &piece : pieces) {
            const QString error = appendProjectedCurve(work, embedCurve(piece.curve, from), piece.range,
                                                       construction, true, &made);
            if (!error.isEmpty()) return error;
        }
        sketch = std::move(work);
        if (created) *created += made;
        return {};
    } catch (const std::exception &failure) {
        return QStringLiteral("Proiezione dello schizzo non riuscita: %1").arg(QString::fromUtf8(failure.what()));
    }
}

QString appendSketchContactReferences(SketchObject &sketch, const SketchObject &source, QVector<SketchEntity> *created) {
    try {
        const Frame3 target = sketchAxes(sketch), from = sketchAxes(source);
        const Vec3 normal = target.zDir();
        const double offset = dot(normal, target.origin());
        const double scale = std::max({1.0, norm(target.origin()), norm(from.origin())});
        const double tolerance = 1e-8 * scale;
        const bool coplanar = norm(cross(normal, from.zDir())) <= 1e-10
                           && std::fabs(dot(normal, from.origin()) - offset) <= tolerance;
        int added = 0;
        const auto fixedPoint = [&](const Vec3 &world) {
            const Vec3 local = target.toLocal(world);
            const QPointF point(local.x(), local.y());
            for (int index : sketch.constructionSegments) {
                if (index < 0 || index >= sketch.segments.size()) continue;
                const SketchSegment &segment = sketch.segments.at(index);
                const auto gap = [](const QPointF &a, const QPointF &b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); };
                if (gap(segment.first, segment.second) <= sketchConnectionTolerance()
                    && gap(segment.first, point) <= sketchConnectionTolerance()) return;
            }
            const int index = int(sketch.segments.size());
            appendSegment(sketch, point, point, true);
            sketch.geometricConstraints.append(makeConstraint(sketch, ConstraintType::Fix, {{0, index, -1}}));
            if (created) created->append({0, index});
            ++added;
        };
        const auto addCurve = [&](const CurvePtr<3> &curve, const Interval &range) {
            if (coplanar) {
                QVector<SketchEntity> localCreated;
                const QString error = appendProjectedCurve(sketch, curve, range, true, true, &localCreated);
                if (!error.isEmpty()) throw std::domain_error(error.toStdString());
                if (created) *created += localCreated;
                added += localCreated.size();
                return;
            }
            const auto roots = sketchContactRoots(*curve, range, target, tolerance);
            for (const Interval &coincident : roots.coincident) {
                QVector<SketchEntity> localCreated;
                const QString error = appendProjectedCurve(sketch, curve, coincident, true, true, &localCreated);
                if (!error.isEmpty()) throw std::domain_error(error.toStdString());
                if (created) *created += localCreated;
                added += localCreated.size();
            }
            for (double parameter : roots.parameters) fixedPoint(curve->point(parameter));
        };
        for (int index = 0; index < source.segments.size(); ++index) {
            if (source.isConstructionSegment(index)) continue;
            const SketchSegment &segment = source.segments.at(index);
            const Vec3 a = from.toGlobal(Vec3(segment.first.x(), segment.first.y(), 0.0));
            const Vec3 b = from.toGlobal(Vec3(segment.second.x(), segment.second.y(), 0.0));
            const double length = distance(a, b);
            if (length <= sketchConnectionTolerance()) continue;
            addCurve(std::make_shared<Line<3>>(a, (b - a) / length), {0.0, length});
        }
        for (const CurveObject &object : source.curves) {
            if (object.construction) continue;
            for (const ProfileSegment &piece : curveGeometry(object)) addCurve(embedCurve(piece.curve, from), piece.range);
        }
        if (added == 0)
            return coplanar ? QStringLiteral("Lo schizzo non contiene entita' utilizzabili.")
                            : QStringLiteral("Lo schizzo non attraversa il piano attivo.");
        return {};
    } catch (const std::exception &failure) {
        return QStringLiteral("Contatti tra schizzi non riusciti: %1").arg(QString::fromUtf8(failure.what()));
    }
}

QString appendSketchContactReference(SketchObject &sketch, const SketchObject &source, SketchEntity entity,
                                     QVector<SketchEntity> *created) {
    SketchObject isolated = source;
    isolated.segments.clear();
    isolated.curves.clear();
    isolated.segmentSources = {};
    isolated.curveSources = {};
    isolated.constructionSegments.clear();
    isolated.geometricConstraints.clear();
    isolated.coincidentConstraints.clear();
    isolated.constraints.clear();
    isolated.segmentLengths.clear();
    if (entity.kind == 0 && entity.index >= 0 && entity.index < source.segments.size()) {
        isolated.segments.append(source.segments.at(entity.index));
    } else if (entity.kind == 1 && entity.index >= 0 && entity.index < source.curves.size()) {
        CurveObject curve = source.curves.at(entity.index);
        curve.construction = false;
        isolated.curves.append(std::move(curve));
    } else {
        return QStringLiteral("Entita' dello schizzo sorgente non valida.");
    }
    return appendSketchContactReferences(sketch, isolated, created);
}

}

namespace ForgeCad {
QString sketchPlaneReference(const SketchObject &sketch, const SketchFrame &plane, QPointF &point, QPointF &direction) {
    const auto frame = sketchAxes(sketch);
    const Kernel::Vec3 n(plane.normal[0], plane.normal[1], plane.normal[2]);
    const Kernel::Vec3 origin(plane.origin[0], plane.origin[1], plane.origin[2]);
    const double a = Kernel::dot(n, frame.xDir()), b = Kernel::dot(n, frame.yDir());
    const double c = Kernel::dot(n, frame.origin() - origin), squared = a * a + b * b;
    if (squared < 1e-20)
        return QStringLiteral("Il piano e' parallelo o coincidente con lo schizzo: non definisce una retta di riferimento.");
    point = QPointF(-a * c / squared, -b * c / squared);
    direction = QPointF(-b, a) / std::sqrt(squared);
    return {};
}
QString sketchAxisReference(const SketchObject &sketch, const Kernel::Vec3 &origin, const Kernel::Vec3 &axis,
                            QPointF &point, QPointF &direction) {
    const auto frame = sketchAxes(sketch);
    point = worldToSketch(origin, sketch);
    direction = QPointF(Kernel::dot(axis, frame.xDir()), Kernel::dot(axis, frame.yDir()));
    const double length = std::hypot(direction.x(), direction.y());
    if (length < 1e-10)
        return QStringLiteral("L'asse e' normale allo schizzo: la sua proiezione e' un punto, non una retta.");
    direction /= length;
    return {};
}
int sketchReferenceSourceIndex(const GeometryRef &ref, const QVector<SketchObject> &sketches,
                              const QVector<ExtrusionObject> &bodies) {
    if (isSketchRef(ref)) {
        if (ref.featureId) {
            for (int i = 0; i < sketches.size(); ++i) if (sketches[i].storyId == ref.featureId) return i;
            return -1;
        }
        return ref.index >= 0 && ref.index < sketches.size() ? ref.index : -1;
    }
    if (isBodyRef(ref)) {
        if (ref.featureId) {
            for (int i = 0; i < bodies.size(); ++i) if (bodies[i].featureId == ref.featureId) return i;
            return -1;
        }
        return ref.index >= 0 && ref.index < bodies.size() ? ref.index : -1;
    }
    return ref.index;
}

namespace {
bool sameSketchSource(const GeometryRef &a, const GeometryRef &b) {
    if(a.kind==9 && b.kind==9 && a.point.name.startsWith(QStringLiteral("projection-branch-v1/")) && b.point.name.startsWith(QStringLiteral("projection-branch-v1/")))
        return (a.featureId || b.featureId ? a.featureId==b.featureId : a.index==b.index) && a.point.name==b.point.name;

    return a.kind == b.kind && (a.featureId || b.featureId ? a.featureId == b.featureId : a.index == b.index)
        && a.element == b.element && a.point.subshape == b.point.subshape && a.point.name == b.point.name
        && (a.kind != 9 || (a.point.x == b.point.x && a.point.y == b.point.y && a.point.z == b.point.z));
}

QString projectReferencePath(SketchObject &target, const std::vector<PathSegment> &path, bool contact, bool construction) {
    const auto appendPoint = [&](const Vec3 &point) {
        const auto p = worldToSketch(point, target);
        for (const auto &segment : target.segments)
            if (segment.first == segment.second && std::hypot(p.x()-segment.first.x(),p.y()-segment.first.y()) <= sketchConnectionTolerance()) return;
        appendSegment(target, p, p, construction);
    };
    const Frame3 frame = sketchAxes(target);
    for (const auto &piece : path) {
        if (contact) {
            const auto roots = sketchContactRoots(*piece.curve, piece.range, frame, 1e-9);
            for (double t : roots.parameters) appendPoint(piece.curve->point(t));
        } else {
            if(isImplicitSketchProjection(*piece.curve)) {
                CurveObject exact;exact.tool=DrawingTool::Converted;exact.degree=0;exact.construction=construction;
                exact.referenceCurve=std::make_shared<SketchProjectionImage>(piece.curve,piece.range,frame);
                const auto a=exact.referenceCurve->point(piece.range.lo),b=exact.referenceCurve->point(piece.range.hi);
                exact.controlPoints={QPointF(a.x(),a.y()),QPointF(b.x(),b.y())};
                recalculateCurve(exact);
                if(!exact.numericallyValid)return QStringLiteral("La proiezione esatta della curva non e' risolvibile sul piano dello schizzo.");
                target.curves.append(std::move(exact));continue;
            }
            const QString error = appendProjectedCurve(target, piece.curve, piece.range, construction, false);
            if (!error.isEmpty()) {
                // Una retta normale al piano si proietta in un punto esatto.
                const Vec3 a = piece.curve->point(piece.range.lo), b = piece.curve->point(piece.range.hi);
                if (basisOf(piece.curve.get())->type() == CurveType::Line
                    && norm(cross(b - a, frame.zDir())) <= 1e-10 * std::max(1.0, norm(b - a))) appendPoint(a);
                else return error;
            }
        }
    }
    if (target.segments.isEmpty() && target.curves.isEmpty())
        return QStringLiteral("La curva non attraversa il piano dello schizzo.");
    return {};
}

void appendReferenceProjection(SketchObject &sketch, const SketchObject &projected, const GeometryRef &source,
                               bool contact, bool construction, double halfLength,
                               QVector<SketchEntity> *created = nullptr, bool visible = false, const QString &sourceLabel = {}) {
    auto data = std::make_shared<SketchLinkedReference>();
    data->sourceLabel = sourceLabel;
    data->source = source; data->contact = contact; data->construction = construction; data->visible = visible; data->halfLength = halfLength;
    for (const auto &segment : projected.segments) {
        const int index = sketch.segments.size();
        appendSegment(sketch, segment.first, segment.second, construction);
        data->entities.append({0, index, -1});
        if (created) created->append({0, index});
    }
    for (const auto &curve : projected.curves) {
        const int index = sketch.curves.size(); sketch.curves.append(curve);
        data->entities.append({1, index, -1});
        if (created) created->append({1, index});
    }
    sketch.linkedReferences.append(data);
}

QString projectLinkedReference(SketchObject &target, GeometryRef ref, bool contact, bool construction, double halfLength,
                               const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies) {
    try {
    if (isSketchRef(ref) || isBodyRef(ref)) {
        ref.index = sketchReferenceSourceIndex(ref, sketches, bodies);
        if (ref.index < 0) return QStringLiteral("La sorgente del riferimento associativo e' stata eliminata.");
        if (isBodyRef(ref) && (bodies[ref.index].suppressed || !bodies[ref.index].error.isEmpty()))
            return QStringLiteral("La sorgente del riferimento associativo non e' disponibile.");
        if (isSketchRef(ref) && (!sketches[ref.index].referenceError.isEmpty() || !sketches[ref.index].supportError.isEmpty()))
            return QStringLiteral("Lo schizzo sorgente ha riferimenti non risolti.");
    }
    if (isSketchApparentReference(ref)) {
        if (contact || ref.index < 0 || !bodies[ref.index].forgeBody)
            return QStringLiteral("La faccia del contorno apparente non e' disponibile.");
        const auto &body = *bodies[ref.index].forgeBody;
        const auto face = resolveFaceReference(body, ref.point, sketchConnectionTolerance());
        if (!face.valid()) return QStringLiteral("La faccia del contorno apparente non e' piu' risolvibile.");
        std::vector<PathSegment> path;
        for (const auto &span : faceApparentContours(body, face, sketchAxes(target).zDir(), sketchConnectionTolerance()))
            if (span.side == ref.element.element) path.push_back({span.curve, span.range});
        if (path.empty()) return QStringLiteral("Il contorno apparente non esiste piu' per questa faccia e direzione di proiezione.");
        return projectReferencePath(target, path, false, construction);
    }
    if (ref.kind == 11) {
        if (ref.index < 0 || !bodies[ref.index].forgeBody) return QStringLiteral("Il corpo della sezione associativa non e' disponibile.");
        return appendSectionCurves(target, *bodies[ref.index].forgeBody, construction, false);
    }
    ResolvedRef resolved;
    QString error;
    if (!resolveGeometryRef(ref, bodies.size(), sketches, bodies, resolved, &error))
        return error.isEmpty() ? QStringLiteral("Riferimento associativo non risolto.") : error;
    if (ref.kind == 5 && contact) {
        if (ref.index < 0 || !bodies[ref.index].forgeBody || resolved.face < 0)
            return QStringLiteral("La faccia della sezione associativa non e' disponibile.");
        const Body sheet = facesAsSheet(*bodies[ref.index].forgeBody, {FaceId(resolved.face)});
        return appendSectionCurves(target, sheet, construction, false);
    }
    const auto appendPoint = [&](const Vec3 &point) {
        const auto p = worldToSketch(point, target);
        for (const auto &segment : target.segments)
            if (segment.first == segment.second && std::hypot(p.x()-segment.first.x(),p.y()-segment.first.y()) <= sketchConnectionTolerance()) return;
        appendSegment(target, p, p, construction);
    };
    if (ref.kind == 0 || ref.kind == 3 || ref.kind == 6 || ref.kind == 10) {
        if (!resolved.hasPoint) return QStringLiteral("Il riferimento non definisce un punto.");
        appendPoint(resolved.point); return {};
    }
    if (ref.kind == 1 || ref.kind == 8 || ref.kind == 2 || (ref.kind == 5 && resolved.hasPlane)) {
        QPointF point, direction;
        if (resolved.hasPlane) {
            SketchFrame plane;
            for (int i = 0; i < 3; ++i) { plane.origin[i] = resolved.point[i]; plane.normal[i] = resolved.direction[i]; }
            error = sketchPlaneReference(target, plane, point, direction);
        } else if (resolved.hasLine) {
            error = sketchAxisReference(target, resolved.point, resolved.direction, point, direction);
            if (!error.isEmpty()) { appendPoint(resolved.point); return {}; }
        } else return QStringLiteral("Il riferimento non definisce un piano o un asse.");
        if (!error.isEmpty()) return error;
        appendSegment(target, point - halfLength * direction, point + halfLength * direction, construction);
        return {};
    }
    std::vector<PathSegment> path;
    if (!geometryRefPath(ref, bodies.size(), sketches, bodies, path, &error)) return error;
    return projectReferencePath(target, path, contact, construction);
    } catch (const std::exception &error) {
        return QStringLiteral("Riferimento associativo non risolto: %1").arg(QString::fromUtf8(error.what()));
    }
}
}

QString appendLinkedSketchReference(SketchObject &sketch, GeometryRef source,
                                   const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies,
                                   bool contact, bool construction, double halfLength, QVector<SketchEntity> *created, bool visible) {
    if (isSketchRef(source) || isBodyRef(source)) {
        source.index = sketchReferenceSourceIndex(source, sketches, bodies);
        if (source.index < 0) return QStringLiteral("Sorgente del riferimento mancante.");
        source.featureId = isSketchRef(source) ? sketches[source.index].storyId : bodies[source.index].featureId;
    }
    for (auto &link : sketch.linkedReferences)
        if (link && link->contact == contact && sameSketchSource(link->source, source)) {
            if (visible && link->error.isEmpty()) {
                auto data = std::make_shared<SketchLinkedReference>(*link);
                data->visible = true;
                data->construction = construction;
                for (const auto &entity : data->entities) {
                    if (entity.kind == 0) {
                        sketch.constructionSegments.removeAll(entity.element);
                        if (construction) sketch.constructionSegments.append(entity.element);
                        else sketch.symmetryAxes.removeAll(entity.element);
                    } else sketch.curves[entity.element].construction = construction;
                }
                link = std::move(data);
            }
            if (created) for (const auto &entity : link->entities) created->append({entity.kind, entity.element});
            return link->error;
        }
    SketchObject projected;
    projected.plane = sketch.plane; projected.frame = sketch.frame; projected.customFrame = sketch.customFrame;
    const QString error = projectLinkedReference(projected, source, contact, construction, halfLength, sketches, bodies);
    if (!error.isEmpty()) return error;
    if ((source.kind == 1 || source.kind == 2) && projected.segments.size() == 1 && projected.curves.isEmpty()) {
        const auto &next = projected.segments.front();
        const QPointF d = next.second - next.first;
        for (const auto &link : sketch.linkedReferences) if (link && (link->source.kind == 1 || link->source.kind == 2))
            for (const auto &entity : link->entities) if (entity.kind == 0) {
                const auto &old = sketch.segments[entity.element];
                const QPointF e = old.second - old.first, gap = old.first - next.first;
                const auto cross2 = [](const QPointF &a, const QPointF &b) { return a.x() * b.y() - a.y() * b.x(); };
                if (std::hypot(d.x(), d.y()) > 1e-10 && std::hypot(e.x(), e.y()) > 1e-10
                    && std::abs(cross2(d, e)) <= 1e-12 * std::hypot(d.x(), d.y()) * std::hypot(e.x(), e.y())
                    && std::abs(cross2(d, gap)) <= 1e-10 * std::hypot(d.x(), d.y())) {
                    if (created) created->append({0, entity.element});
                    return {};
                }
            }
    }
    appendReferenceProjection(sketch, projected, source, contact, construction, halfLength, created, visible,
                              sketchReferenceLabel(source, sketches, bodies));
    return {};
}

void appendBodySketchReferences(SketchObject &cache, int bodyIndex, const ExtrusionObject &body) {
    if (!body.forgeBody || body.suppressed || !body.error.isEmpty()) return;
    const Body &shape = *body.forgeBody;
    GeometryRef source; source.index = bodyIndex; source.featureId = body.featureId;
    // Gli ID vengono dallo stesso B-rep immutabile che stiamo proiettando.
    // Non risolvere migliaia di nomi appena creati: i nomi divisi possono
    // richiedere confronti globali. Restano sul link per refresh/persistenza.
    const auto label = [&](const GeometryRef &ref) {
        GeometryRef named=ref; named.index=0;
        return sketchReferenceLabel(named,{}, {body});
    };
    source.kind = 4;
    for (EdgeId edgeId : shape.edges()) {
        const Edge &edge = shape.edge(edgeId);
        if (!edge.curve) continue;
        source.point = edgeReference(shape, edgeId, edge.curve->point((edge.range.lo + edge.range.hi) * 0.5));
        const std::vector<PathSegment> path{{edge.curve, edge.range}};
        for (bool contact : {true, false}) {
            SketchObject projected; projected.plane = cache.plane; projected.frame = cache.frame; projected.customFrame = cache.customFrame;
            try {
                if (projectReferencePath(projected, path, contact, true).isEmpty())
                    appendReferenceProjection(cache, projected, source, contact, true, 100.0, nullptr, false, label(source));
            } catch (const std::exception &) {
                // Stesso isolamento per entita' della cache associativa ordinaria.
            }
        }
    }
    // I contorni apparenti sono generati dalla stessa geometria esatta,
    // dopo i bordi reali che mantengono la precedenza in caso di coincidenza.
    source.kind = 5;
    for (auto face : shape.faces()) {
        try {
            const auto contours = faceApparentContours(shape, face, sketchAxes(cache).zDir(), sketchConnectionTolerance());
            for (int side : {-1, 0, 1}) {
                std::vector<PathSegment> path;
                for (const auto &span : contours) if (span.side == side) path.push_back({span.curve, span.range});
                if (path.empty()) continue;
                source.element = {kSketchApparentFace, side, -1};
                source.point = faceReference(shape, face, path.front().curve->point(.5*(path.front().range.lo+path.front().range.hi)));
                SketchObject projected; projected.plane=cache.plane;projected.frame=cache.frame;projected.customFrame=cache.customFrame;
                if (projectReferencePath(projected,path,false,true).isEmpty())
                    appendReferenceProjection(cache,projected,source,false,true,100.0,nullptr,false,label(source));
            }
        } catch (const std::exception &) { /* faccia senza contorno esatto disponibile */ }
    }
    source.kind = 3; source.element = {};
    for (const EdgePoint &point : vertexReferences(shape)) {
        source.point = point;
        SketchObject projected;
        const auto p = worldToSketch(Vec3(point.x, point.y, point.z), cache);
        appendSegment(projected, p, p, true);
        appendReferenceProjection(cache, projected, source, false, true, 100.0, nullptr, false, label(source));
    }
}

namespace {
// Migrazione dei vecchi blocchi parziali: serve identita' dell'intera NURBS,
// non una distanza minima fra curve. Sorgente e piano sono gia' espliciti;
// grado, nodi, pesi e verso devono coincidere, i poli solo entro arrotondamento.
bool sameSectionCurve(const CurveObject &a, const CurveObject &b) {
    if (a.tool != DrawingTool::Converted || b.tool != a.tool || a.degree <= 0 || a.degree != b.degree
        || a.knots != b.knots || a.weights != b.weights || a.controlPoints.size() != b.controlPoints.size()) return false;
    double scale = 1.0;
    for (const auto *curve : {&a, &b}) for (const auto &p : curve->controlPoints) {
        if (!std::isfinite(p.x()) || !std::isfinite(p.y())) return false;
        scale = std::max(scale, std::hypot(p.x(), p.y()));
    }
    const double rounding = 64.0 * Kernel::kMachineEpsilon * scale;
    for (int i = 0; i < a.controlPoints.size(); ++i)
        if (std::hypot(a.controlPoints[i].x()-b.controlPoints[i].x(), a.controlPoints[i].y()-b.controlPoints[i].y()) > rounding) return false;
    return true;
}
// Nelle vecchie selezioni il punto in singola precisione non era
// necessariamente sulla curva. La proiezione salvata costituisce un
// secondo riferimento: deve coincidere interamente e senza duplicati.
// A parità di nodi e pesi positivi, l'errore dei poli limita quello
// dell'intera NURBS. Il box esclude anche le copie ad altre quote.
void migrateProjectedPick(SketchLinkedReference &link, const SketchObject &sketch,
                          const QVector<ExtrusionObject> &bodies) {
    auto &source = link.source;
    auto &p = source.point;
    if (source.kind != 4 || !source.featureId || link.entities.isEmpty()
        || !p.name.startsWith(QStringLiteral("E(")) || p.subshape < 0 || !isFinite(Vec3(p.x,p.y,p.z))
        || double(float(p.x)) != p.x || double(float(p.y)) != p.y || double(float(p.z)) != p.z) return;
    const int index = source.index;
    if (index < 0 || index >= bodies.size() || bodies[index].featureId != source.featureId
        || !bodies[index].forgeBody || bodies[index].suppressed || !bodies[index].error.isEmpty()) return;
    const auto &body = *bodies[index].forgeBody;
    const auto names = elementNamesOf(body);
    if (!names) return;
    const auto ids = names->find(EntityKind::Edge, p.name.toStdString());
    if (ids.size() < 2) return;
    // Un punto già esatto ha priorità anche dopo modifiche parametriche.
    for (int i : ids) {
        const auto &edge = body.edge(EdgeId(i));
        if (edge.curve && int(edge.curve->type()) == p.geometry &&
            projectPoint(*edge.curve, Vec3(p.x,p.y,p.z), edge.range).distance <= linearResolution()) return;
    }
    const auto matches = [&](const Edge &edge) {
        const auto box = curveBox(*edge.curve, edge.range).padded(linearResolution());
        const Vec3 point(p.x, p.y, p.z);
        for (int k = 0; k < 3; ++k)
            if (point[k] < float(box.lo[k]) || point[k] > float(box.hi[k])) return false;
        SketchObject projected;
        projected.plane = sketch.plane; projected.frame = sketch.frame; projected.customFrame = sketch.customFrame;
        const std::vector<PathSegment> path{{edge.curve,edge.range}};
        if (!projectReferencePath(projected,path,link.contact,link.construction).isEmpty()
            || projected.curves.size() + projected.segments.size() != link.entities.size()) return false;
        const auto close = [](const QPointF &a, const QPointF &b) {
            return std::hypot(a.x()-b.x(),a.y()-b.y()) <= linearResolution();
        };
        int segments = 0, curves = 0;
        for (const auto &entity : link.entities) {
            const int i = entity.element;
            if (entity.kind == 0) {
                if (i < 0 || i >= sketch.segments.size() || segments >= projected.segments.size()) return false;
                const auto &a = sketch.segments[i], &b = projected.segments[segments++];
                if (!close(a.first,b.first) || !close(a.second,b.second)) return false;
            } else {
                if (entity.kind != 1 || i < 0 || i >= sketch.curves.size() || curves >= projected.curves.size()) return false;
                const auto &a = sketch.curves[i], &b = projected.curves[curves++];
                if (a.tool != b.tool || (a.tool != DrawingTool::Converted && a.tool != DrawingTool::Arc
                    && a.tool != DrawingTool::Circle) || a.degree != b.degree || a.knots != b.knots
                    || a.weights != b.weights || a.referenceCurve || b.referenceCurve || a.controlPoints.isEmpty()
                    || a.controlPoints.size() != b.controlPoints.size()
                    || !std::equal(a.controlPoints.begin(),a.controlPoints.end(),b.controlPoints.begin(),close)) return false;
            }
        }
        return true;
    };
    EdgeId id;
    for (int i : ids) {
        const EdgeId candidate(i);
        const auto &item = body.edge(candidate);
        if (item.curve && int(item.curve->type()) == p.geometry && matches(item)) {
            if (id.valid()) return;
            id = candidate;
        }
    }
    if (!id.valid()) return;
    const auto &edge = body.edge(id);
    const auto mid = edge.curve->point((edge.range.lo + edge.range.hi)*0.5);
    EdgePoint witness = p;
    witness.subshape = id.index;
    witness.x = mid.x(); witness.y = mid.y(); witness.z = mid.z();
    TopologyReferenceResolution info;
    if (edgeReference(body,id,mid).context == p.context
        && resolveEdgeReference(body,witness,0,ReferenceState::Same,&info) == id
        && info.method == TopologyResolutionMethod::Name) p = witness;
}

void selectSectionBranches(SketchLinkedReference &link, const SketchObject &existing, SketchObject &projected,
                           const QVector<ExtrusionObject> &bodies) {
    if (link.source.kind != 11 || !link.error.isEmpty()) return;
    auto selection = SketchSectionSelection::read(link);
    const int owner = sketchReferenceSourceIndex(link.source, {}, bodies);
    const auto source = owner >= 0 && owner < bodies.size() ? bodies[owner].forgeBody : ForgeBody{};
    // Recupero legacy limitato al caso di due meridiani su una singola
    // lamina di rivoluzione. Non interpretare aggiunte topologiche generiche
    // come cancellazioni dell'utente nei file privi del selettore persistito.
    const bool legacyMeridian = source && source->isSheet() && source->faces().size() == 1
        && source->face(source->faces().front()).surface->type() == SurfaceType::Revolution
        && link.entities.size() == 1 && link.entities.front().kind == 1
        && projected.segments.isEmpty() && projected.curves.size() == 2;
    if (!selection.declared && link.source.point.name.isEmpty() && legacyMeridian) {
        QVector<int> entries;
        QSet<int> used;
        for (const auto &entity : link.entities) {
            int match = -1;
            if (entity.kind == 0 && entity.element >= 0 && entity.element < existing.segments.size()) {
                for (int i = 0; i < projected.segments.size(); ++i)
                    if (existing.segments[entity.element] == projected.segments[i]) {
                        if (match >= 0) return;
                        match = i;
                    }
            } else if (entity.kind == 1 && entity.element >= 0 && entity.element < existing.curves.size()) {
                for (int i = 0; i < projected.curves.size(); ++i)
                    if (sameSectionCurve(existing.curves[entity.element], projected.curves[i])) {
                        if (match >= 0) return;
                        match = projected.segments.size() + i;
                    }
            }
            if (match < 0 || used.contains(match)) return;
            used.insert(match); entries.append(match);
        }
        SketchSectionSelection::write(link, projected.segments.size(), projected.curves.size(), entries);
        selection = SketchSectionSelection::read(link);
    }
    if (!selection.declared) return;
    if (!selection.valid || selection.segments != projected.segments.size() || selection.curves != projected.curves.size()) {
        link.error = QStringLiteral("La topologia della sezione selezionata e' cambiata: selezionare nuovamente la sorgente.");
        return;
    }
    SketchObject selected;
    for (int entry : selection.entries) {
        if (entry < selection.segments) selected.segments.append(projected.segments[entry]);
        else selected.curves.append(projected.curves[entry-selection.segments]);
    }
    projected = std::move(selected);
}
}

QString refreshLinkedSketchReferences(SketchObject &sketch, const QVector<SketchObject> &sketches,
                                     const QVector<ExtrusionObject> &bodies) {
    sketch.referenceError.clear();
    for (auto &link : sketch.linkedReferences) {
        if (!link) { sketch.referenceError = QStringLiteral("Riferimento associativo mancante."); continue; }
        auto data = std::make_shared<SketchLinkedReference>(*link);
        if (data->sourceLabel.isEmpty())
            data->sourceLabel=sketchReferenceLabel(data->source,sketches,bodies);
        SketchObject projected;
        projected.plane = sketch.plane; projected.frame = sketch.frame; projected.customFrame = sketch.customFrame;
        try { migrateProjectedPick(*data, sketch, bodies); }
        catch (const std::exception &) { /* Lascia invariato il riferimento originale. */ }
        data->error = projectLinkedReference(projected, data->source, data->contact, data->construction, data->halfLength, sketches, bodies);
        selectSectionBranches(*data, sketch, projected, bodies);
        int s = 0, c = 0;
        for (const auto &entity : data->entities) {
            if (entity.kind == 0) {
                if (entity.element < 0 || entity.element >= sketch.segments.size() || s >= projected.segments.size()) break;
                ++s;
            } else {
                if (entity.element < 0 || entity.element >= sketch.curves.size() || c >= projected.curves.size()) break;
                const auto &old = sketch.curves[entity.element], &next = projected.curves[c];
                if (old.tool != next.tool || old.controlPoints.size() != next.controlPoints.size()) break;
                ++c;
            }
        }
        if (data->error.isEmpty() && (s + c != data->entities.size() || s != projected.segments.size() || c != projected.curves.size()))
            data->error = QStringLiteral("La topologia del riferimento e' cambiata: selezionare nuovamente la sorgente.");
        if (data->error.isEmpty()) {
            data->sourceLabel=sketchReferenceLabel(data->source,sketches,bodies);
            s = c = 0;
            for (const auto &entity : data->entities) {
                if (entity.kind == 0) sketch.segments[entity.element] = projected.segments[s++];
                else sketch.curves[entity.element] = projected.curves[c++];
            }
            data->source.index = sketchReferenceSourceIndex(data->source, sketches, bodies);
        } else {
            QStringList affected;
            for (int i=0;i<sketch.geometricConstraints.size();++i)
                for (const auto &entity:data->entities)
                    if (refersTo(sketch.geometricConstraints[i],entity.kind,entity.element)) {
                        affected.append(QStringLiteral("%1 (%2)").arg(i+1).arg(constraintName(sketch.geometricConstraints[i].type)));
                        break;
                    }
            data->error=QStringLiteral("%1: %2").arg(data->sourceLabel,data->error);
            if (!affected.isEmpty()) data->error+=QStringLiteral(" Vincoli: %1.").arg(affected.join(QStringLiteral(", ")));
            if (!sketch.referenceError.isEmpty()) sketch.referenceError+=QLatin1Char('\n');
            sketch.referenceError += data->error;
            for(const auto &entity:data->entities) if(entity.kind==1 && entity.element>=0 && entity.element<sketch.curves.size()) {
                auto &curve=sketch.curves[entity.element];
                if(curve.tool==DrawingTool::Converted && curve.degree==0) {curve.referenceCurve.reset();curve.samples.clear();curve.numericallyValid=false;}
            }
        }
        link = std::move(data);
    }
    refreshEdgeWitnesses(sketch,bodies);
    return sketch.referenceError;
}

}

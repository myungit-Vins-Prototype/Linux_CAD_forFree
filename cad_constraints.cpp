#include "cad_circular_dimension.h"
#include "cad_constraints.h"
#include "cad_ellipse.h"
#include "cad_sketch_edit.h"
#include "cad_sketch_offset.h"
#include "cad_sketch_section_selection.h"

#include <QHash>
#include <QMap>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <utility>

#include "cad_curve_solver.h"
#include "cad_kernel.h"
#include "fk_curve_algo.h"
#include "fk_constraint_linear.h"

namespace ForgeCad {
namespace {

constexpr double kPi = 3.14159265358979323846;

double length(const QPointF &p) { return std::hypot(p.x(), p.y()); }
double cross(const QPointF &a, const QPointF &b) { return a.x() * b.y() - a.y() * b.x(); }
double dot(const QPointF &a, const QPointF &b) { return a.x() * b.x() + a.y() * b.y(); }

// Forma geometrica di un riferimento.
enum class Shape { None, Point, Line, Circle, Ellipse, Curve };

bool centered(DrawingTool tool) {
    return tool == DrawingTool::Circle || tool == DrawingTool::Arc || tool == DrawingTool::Polygon || tool == DrawingTool::Ellipse;
}

// La spline ha le maniglie tangenti (una coppia per punto): sono punti dei vincoli.
bool splineHandles(const CurveObject &curve) {
    return curve.tool == DrawingTool::Spline && !curve.controlPoints.isEmpty() && curve.tangentHandles.size() == curve.controlPoints.size();
}

Shape shapeOf(const SketchObject &sketch, const ConstraintRef &ref) {
    if (ref.kind == 2) return ref.element == 0 ? Shape::Point : (ref.element == 1 || ref.element == 2) ? Shape::Line : Shape::None;
    if (ref.kind == 0) {
        if (ref.element < 0 || ref.element >= sketch.segments.size()) return Shape::None;
        return ref.point < 0 ? Shape::Line : ref.point <= 1 ? Shape::Point : Shape::None;
    }
    if (ref.kind != 1 || ref.element < 0 || ref.element >= sketch.curves.size()) return Shape::None;
    const CurveObject &curve = sketch.curves.at(ref.element);
    if (ref.point >= 0) {
        if (isHandlePoint(ref.point))
            return splineHandles(curve) && (ref.point - kHandlePoint) / 2 < curve.controlPoints.size() ? Shape::Point : Shape::None;
        return ref.point < curve.controlPoints.size() ? Shape::Point : Shape::None;
    }
    // La forma e' strutturale: la cache associativa si ricostruisce dopo la lettura.
    // curveGeometry/solveSketch rifiutano comunque un riferimento non risolto.
    switch (curve.tool) {
    case DrawingTool::Circle:
    case DrawingTool::Arc:
    case DrawingTool::Polygon: return curve.controlPoints.size() >= 2 ? Shape::Circle : Shape::None;
    case DrawingTool::Ellipse: return curve.controlPoints.size() >= 3 ? Shape::Ellipse : Shape::None;
    case DrawingTool::EllipseExtremes: return curve.controlPoints.size() == 4 ? Shape::Ellipse : Shape::None;
    default: return curve.controlPoints.size() >= 2 ? Shape::Curve : Shape::None;
    }
}

// Una maniglia resta un punto per coincidenza e distanze, ma offre anche
// la direzione dal nodo al punto maniglia per tangenze e quote angolari.
bool handleDirection(const SketchObject &sketch, const ConstraintRef &ref) {
    return ref.kind == 1 && isHandlePoint(ref.point) && shapeOf(sketch, ref) == Shape::Point;
}
bool directionReference(const SketchObject &sketch, const ConstraintRef &ref) {
    const Shape shape = shapeOf(sketch, ref);
    return shape == Shape::Line || shape == Shape::Curve || shape == Shape::Circle || shape == Shape::Ellipse
        || handleDirection(sketch, ref);
}

// Coordinate delle incognite in un vettore (x0, y0, x1, y1...): prima gli
// estremi dei segmenti, poi i punti di controllo delle curve (i "punti veri"),
// poi le maniglie delle spline come scarti dal loro punto (spostando il punto
// la maniglia lo segue), poi una coppia per ogni ripetizione (passo o angolo,
// secondo passo).
class System {
public:
    explicit System(const SketchObject &sketch) : sketch_(sketch) {
        for (const SketchSegment &segment : sketch.segments) {
            segmentBase_.append(int(x_.size()) / 2);
            x_ << segment.first.x() << segment.first.y() << segment.second.x() << segment.second.y();
        }
        for (const CurveObject &curve : sketch.curves) {
            curveBase_.append(int(x_.size()) / 2);
            for (const QPointF &p : curve.controlPoints) x_ << p.x() << p.y();
        }
        realPoints_ = pointCount();
        for (const CurveObject &curve : sketch.curves) {
            if (!splineHandles(curve)) {
                handleBase_.append(-1);
                continue;
            }
            handleBase_.append(pointCount());
            for (int k = 0; k < curve.controlPoints.size(); ++k) {
                const QPointF in = curve.tangentHandles.at(k).first - curve.controlPoints.at(k);
                const QPointF out = curve.tangentHandles.at(k).second - curve.controlPoints.at(k);
                x_ << in.x() << in.y() << out.x() << out.y();
            }
        }
        patternBase_.fill(-1, sketch.geometricConstraints.size());
        for (int i = 0; i < sketch.geometricConstraints.size(); ++i) {
            const SketchConstraint &c = sketch.geometricConstraints.at(i);
            if (c.type != ConstraintType::Pattern) continue;
            patternBase_[i] = pointCount();
            x_ << storedParameter(c.pattern) << c.pattern.spacing2;
        }
    }
    // Valore salvato della prima incognita di una ripetizione.
    static double storedParameter(const SketchPatternData &p) { return p.kind == 0 ? p.spacing : p.kind == 1 ? p.angle : 0.0; }

    QVector<double> &values() { return x_; }
    const QVector<double> &values() const { return x_; }
    int pointCount() const { return int(x_.size()) / 2; }
    int realPointCount() const { return realPoints_; }
    QPointF point(int index) const { return {x_.at(2 * index), x_.at(2 * index + 1)}; }

    // Indice del punto (-1: l'origine, una maniglia o un riferimento non valido).
    int pointIndex(const ConstraintRef &ref) const {
        if (ref.point < 0 || isHandlePoint(ref.point)) return -1;
        if (ref.kind == 0 && ref.element >= 0 && ref.element < segmentBase_.size() && ref.point <= 1) return segmentBase_.at(ref.element) + ref.point;
        if (ref.kind == 1 && ref.element >= 0 && ref.element < curveBase_.size() && ref.point < sketch_.curves.at(ref.element).controlPoints.size())
            return curveBase_.at(ref.element) + ref.point;
        return -1;
    }
    // Incognita dello scarto di una maniglia (-1 se il riferimento non e' una maniglia).
    int handleIndex(const ConstraintRef &ref) const {
        if (ref.kind != 1 || !isHandlePoint(ref.point) || ref.element < 0 || ref.element >= handleBase_.size()) return -1;
        const int base = handleBase_.at(ref.element), h = ref.point - kHandlePoint;
        if (base < 0 || h / 2 >= sketch_.curves.at(ref.element).controlPoints.size()) return -1;
        return base + h;
    }
    QPointF refPoint(const ConstraintRef &ref) const {
        const int h = handleIndex(ref);
        if (h >= 0) return point(curvePoint(ref.element, (ref.point - kHandlePoint) / 2)) + point(h);
        const int index = pointIndex(ref);
        return index >= 0 ? point(index) : QPointF(0.0, 0.0);
    }
    // Incognite da cui dipende un punto.
    void pointDependencies(const ConstraintRef &ref, QVector<int> &out) const {
        const int h = handleIndex(ref);
        if (h >= 0) {
            out << curvePoint(ref.element, (ref.point - kHandlePoint) / 2) << h;
            return;
        }
        const int index = pointIndex(ref);
        if (index >= 0) out.append(index);
    }
    // Punti di un'entita' (estremi del segmento; punti della curva, poi le
    // maniglie), o il punto stesso.
    QVector<ConstraintRef> entityPoints(const ConstraintRef &ref) const {
        QVector<ConstraintRef> points;
        if (ref.kind == 2) return points;
        if (ref.point >= 0) return {ref};
        if (ref.kind == 0 && ref.element >= 0 && ref.element < segmentBase_.size()) return {{0, ref.element, 0}, {0, ref.element, 1}};
        if (ref.kind == 1 && ref.element >= 0 && ref.element < curveBase_.size()) {
            const int n = sketch_.curves.at(ref.element).controlPoints.size();
            for (int k = 0; k < n; ++k) points.append({1, ref.element, k});
            if (handleBase_.at(ref.element) >= 0)
                for (int k = 0; k < n; ++k) points << ConstraintRef{1, ref.element, handlePoint(k, 0)} << ConstraintRef{1, ref.element, handlePoint(k, 1)};
        }
        return points;
    }
    int curvePoint(int curve, int k) const { return curveBase_.at(curve) + k; }
    int handleBase(int curve) const { return handleBase_.at(curve); }
    int patternBase(int constraint) const { return constraint >= 0 && constraint < patternBase_.size() ? patternBase_.at(constraint) : -1; }
    // Indice del vincolo nello schizzo (-1 se e' una copia).
    int constraintIndex(const SketchConstraint &c) const {
        const auto begin = reinterpret_cast<std::uintptr_t>(sketch_.geometricConstraints.constData());
        const auto at = reinterpret_cast<std::uintptr_t>(&c);
        if (at < begin || (at - begin) % sizeof(SketchConstraint) != 0) return -1;
        const std::uintptr_t index = (at - begin) / sizeof(SketchConstraint);
        return index < std::uintptr_t(sketch_.geometricConstraints.size()) ? int(index) : -1;
    }
    // Retta: segmento o asse del piano.
    void line(const ConstraintRef &ref, QPointF &a, QPointF &b) const {
        if (ref.kind == 2) {
            a = QPointF(0.0, 0.0);
            b = ref.element == 1 ? QPointF(1.0, 0.0) : QPointF(0.0, 1.0);
            return;
        }
        if (handleIndex(ref) >= 0) {
            a = point(curvePoint(ref.element, (ref.point - kHandlePoint) / 2));
            b = refPoint(ref);
            return;
        }
        a = point(segmentBase_.at(ref.element));
        b = point(segmentBase_.at(ref.element) + 1);
    }
    void circle(const ConstraintRef &ref, QPointF &center, double &radius) const {
        center = point(curvePoint(ref.element, 0));
        radius = length(point(curvePoint(ref.element, 1)) - center);
    }
    QPointF center(const ConstraintRef &ref) const {
        const QPointF first = point(curvePoint(ref.element, 0));
        return sketch_.curves.at(ref.element).tool == DrawingTool::EllipseExtremes
            ? 0.5 * first + 0.5 * point(curvePoint(ref.element, 1)) : first;
    }
    void centerDependencies(const ConstraintRef &ref, QVector<int> &out) const {
        out << curvePoint(ref.element, 0);
        if (sketch_.curves.at(ref.element).tool == DrawingTool::EllipseExtremes) out << curvePoint(ref.element, 1);
    }
    void ellipse(const ConstraintRef &ref, QPointF &center, QPointF &u, double &a, double &b) const {
        center = this->center(ref);
        const bool extremes = sketch_.curves.at(ref.element).tool == DrawingTool::EllipseExtremes;
        const QPointF major = point(curvePoint(ref.element, extremes ? 0 : 1)) - center;
        a = length(major);
        b = length(point(curvePoint(ref.element, 2)) - center);
        u = a > 0.0 ? major / a : QPointF(1.0, 0.0);
    }
    // Geometria esatta della curva con i valori attuali delle incognite.
    std::vector<Kernel::ProfileSegment> geometry(int curve) const {
        const CurveObject &source = sketch_.curves.at(curve);
        CurveObject object;
        object.tool = source.tool;
        object.weights = source.weights;
        object.sides = source.sides;
        object.knots = source.knots;
        object.degree = source.degree;
        object.referenceCurve = source.referenceCurve;
        const int n = source.controlPoints.size();
        for (int k = 0; k < n; ++k) object.controlPoints.append(point(curvePoint(curve, k)));
        if (handleBase_.at(curve) >= 0)
            for (int k = 0; k < n; ++k)
                object.tangentHandles.append({object.controlPoints.at(k) + point(handleBase_.at(curve) + 2 * k),
                                              object.controlPoints.at(k) + point(handleBase_.at(curve) + 2 * k + 1)});
        return curveGeometry(object);
    }
    // Incognite da cui dipende il riferimento.
    void dependencies(const ConstraintRef &ref, QVector<int> &out) const {
        for (const ConstraintRef &p : entityPoints(ref)) pointDependencies(p, out);
    }
    const SketchObject &sketch() const { return sketch_; }

private:
    const SketchObject &sketch_;
    QVector<double> x_;
    QVector<int> segmentBase_, curveBase_, handleBase_, patternBase_;
    int realPoints_ = 0;
};

double wrapAngle(double angle) {
    if (!std::isfinite(angle)) return std::numeric_limits<double>::quiet_NaN();
    angle = std::fmod(angle, 2.0 * kPi);
    if (angle > kPi) angle -= 2.0 * kPi;
    if (angle < -kPi) angle += 2.0 * kPi;
    return angle;
}

// Ridurre in gradi prima della conversione evita overflow anche a DBL_MAX.
double angleRadians(double degrees) { return std::fmod(degrees, 360.0) * (kPi / 180.0); }

// Direzioni delle due rette di una quota d'angolo nel suo settore (angleSides).
void sectorDirections(const SketchConstraint &c, QPointF &d, QPointF &e) {
    if (c.angleSides & 1) d = -d;
    if (c.angleSides & 2) e = -e;
}

double pointLineDistance(const QPointF &p, const QPointF &a, const QPointF &b) {
    const double l = length(b - a);
    return l > 0.0 ? cross(b - a, p - a) / l : length(p - a);
}

// Riferimenti ordinati: i punti prima (il vincolo li tratta in quest'ordine).
QVector<ConstraintRef> ordered(const SketchObject &sketch, QVector<ConstraintRef> refs) {
    std::stable_sort(refs.begin(), refs.end(), [&](const ConstraintRef &a, const ConstraintRef &b) {
        return int(shapeOf(sketch, a) == Shape::Point) > int(shapeOf(sketch, b) == Shape::Point);
    });
    return refs;
}

// Punto di contatto di una tangenza: un punto della prima entita' e uno della
// seconda uniti da un vincolo di coincidenza, entrambi sul cerchio o sulla
// retta (estremi dei segmenti, estremi degli archi, punto del raggio dei
// cerchi). Con il contatto la tangenza si scrive nel punto: la retta
// perpendicolare al raggio, o i due centri allineati con il punto. La forma
// senza contatto (distanza centro-retta uguale al raggio, distanza dei centri
// uguale alla somma o alla differenza dei raggi) insieme alla coincidenza nel
// punto di contatto e' degenere: se la retta gira attorno al punto la distanza
// cambia solo al secondo ordine, il Jacobiano perde rango (gradi di liberta'
// contati in piu') e il risolutore converge male.
struct TangentContact {
    bool found = false;
    ConstraintRef first, second;  // i punti coincidenti della prima e della seconda entita'
    bool mutual = false;
};

bool onTangentShape(const SketchObject &sketch, const ConstraintRef &point, const ConstraintRef &entity) {
    if (point.kind != entity.kind || point.element != entity.element || point.point < 0 || isHandlePoint(point.point)) return false;
    if (point.kind == 0) return point.point <= 1;
    if (point.kind != 1 || point.element < 0 || point.element >= sketch.curves.size()) return false;
    const CurveObject &curve = sketch.curves.at(point.element);
    const DrawingTool tool = curve.tool;
    const int n = curve.controlPoints.size();
    // Spline: in un suo punto qualsiasi (la tangente e' quella delle maniglie); NURBS: agli estremi.
    if (tool == DrawingTool::Spline) return splineHandles(curve) && point.point < n;
    if (tool == DrawingTool::Nurbs || tool == DrawingTool::Converted) return n >= 2 && (point.point == 0 || point.point == n - 1);
    return (tool == DrawingTool::Arc && (point.point == 1 || point.point == 2)) || (tool == DrawingTool::Circle && point.point == 1);
}

TangentContact tangentContact(const SketchObject &sketch, const SketchConstraint &c) {
    TangentContact contact;
    if (c.type != ConstraintType::Tangent) return contact;
    for (const SketchConstraint &k : sketch.geometricConstraints) {
        if (k.type != ConstraintType::Coincident) continue;
        if (onTangentShape(sketch, k.first, c.first) && onTangentShape(sketch, k.second, c.second)) {
            contact = {true, k.first, k.second};
            return contact;
        }
        if (onTangentShape(sketch, k.second, c.first) && onTangentShape(sketch, k.first, c.second)) {
            contact = {true, k.second, k.first};
            return contact;
        }
    }
    // Un estremo di segmento dichiarato sul cerchio è già il punto
    // comune. La sola distanza retta-centro non ne determina bene la
    // posizione lungo la tangente (errore di secondo ordine). Usare la
    // perpendicolarità al raggio nello stesso punto, come per Coincidente.
    const auto a = shapeOf(sketch, c.first), b = shapeOf(sketch, c.second);
    if ((a == Shape::Line && b == Shape::Circle) || (a == Shape::Circle && b == Shape::Line)) {
        const auto &line = a == Shape::Line ? c.first : c.second;
        const auto &circle = a == Shape::Line ? c.second : c.first;
        const auto tool = sketch.curves.at(circle.element).tool;
        if (line.kind == 0 && (tool == DrawingTool::Circle || tool == DrawingTool::Arc)) {
            ConstraintRef onCircle, onLine;
            for (const auto &k : sketch.geometricConstraints) {
                if (k.type != ConstraintType::PointOnCurve) continue;
                if (k.second == circle && onTangentShape(sketch, k.first, line)) onCircle = k.first;
                if (k.second == line && onTangentShape(sketch, k.first, circle)) onLine = k.first;
            }
            // Una retta tangente ha un unico punto in comune con il cerchio.
            // Se entrambi gli estremi sono dichiarati sul supporto opposto,
            // devono coincidere anche lungo la tangente.
            if (onCircle.kind >= 0 && onLine.kind >= 0)
                return a == Shape::Line ? TangentContact{true, onCircle, onLine, true}
                                        : TangentContact{true, onLine, onCircle, true};
            if (onCircle.kind >= 0) return {true, onCircle, onCircle};
        }
    }
    // La coincidenza e' transitiva: gli estremi possono condividere un punto
    // di costruzione senza un vincolo diretto fra le due entita'. Si segue
    // soltanto il grafo dei vincoli espliciti, mai la vicinanza geometrica.
    using PointKey = QPair<int, QPair<int, int>>;
    const auto key = [](const ConstraintRef &r) { return PointKey{r.kind, {r.element, r.point}}; };
    QHash<PointKey, QVector<ConstraintRef>> neighbors;
    struct Reached { ConstraintRef point, source; };
    QVector<Reached> pending;
    QSet<PointKey> visited;
    for (const SketchConstraint &k : sketch.geometricConstraints) {
        if (k.type != ConstraintType::Coincident || shapeOf(sketch, k.first) != Shape::Point
            || shapeOf(sketch, k.second) != Shape::Point) continue;
        neighbors[key(k.first)].append(k.second);
        neighbors[key(k.second)].append(k.first);
        for (const auto &point : {k.first, k.second})
            if (onTangentShape(sketch, point, c.first) && !visited.contains(key(point))) {
                visited.insert(key(point));
                pending.append({point, point});
            }
    }
    for (qsizetype i = 0; i < pending.size(); ++i) {
        const Reached reached = pending.at(i);
        if (onTangentShape(sketch, reached.point, c.second))
            return {true, reached.source, reached.point};
        const auto found = neighbors.constFind(key(reached.point));
        if (found == neighbors.cend()) continue;
        for (const auto &point : found.value()) if (!visited.contains(key(point))) {
            visited.insert(key(point));
            pending.append({point, reached.source});
        }
    }
    return contact;
}

// Tangente dell'entita' nel suo punto di contatto `at` (retta: la direzione;
// cerchio: normale al raggio; spline: le maniglie; NURBS: il primo o l'ultimo lato dei poli).
bool tangentAt(const System &s, const ConstraintRef &entity, const ConstraintRef &at, QPointF &tangent) {
    const SketchObject &sketch = s.sketch();
    switch (shapeOf(sketch, entity)) {
    case Shape::Line: {
        QPointF a, b;
        s.line(entity, a, b);
        tangent = b - a;
        return true;
    }
    case Shape::Circle: {
        QPointF center;
        double r;
        s.circle(entity, center, r);
        const QPointF radial = s.refPoint(at) - center;
        tangent = QPointF(-radial.y(), radial.x());
        return true;
    }
    case Shape::Curve: {
        const CurveObject &curve = sketch.curves.at(entity.element);
        const int n = curve.controlPoints.size(), k = at.point;
        if (k < 0 || k >= n) return false;
        const QPointF p = s.refPoint(at);
        if (curve.tool == DrawingTool::Spline && splineHandles(curve)) {
            const QPointF in = s.refPoint({1, entity.element, handlePoint(k, 0)}), out = s.refPoint({1, entity.element, handlePoint(k, 1)});
            tangent = k == 0 ? out - p : k == n - 1 ? p - in : out - in;
            return true;
        }
        if(curve.tool==DrawingTool::Converted && curve.degree==0 && curve.referenceCurve && (k==0 || k==n-1)) {
            const auto domain=curve.referenceCurve->domain();
            const auto d=curve.referenceCurve->derivative(k==0 ? domain.lo : domain.hi);
            tangent=QPointF(d.x(),d.y());return true;
        }
        if ((curve.tool == DrawingTool::Nurbs || curve.tool == DrawingTool::Converted) && n >= 2) {
            tangent = k == 0 ? s.refPoint({1, entity.element, 1}) - p : p - s.refPoint({1, entity.element, n - 2});
            return true;
        }
        return false;
    }
    default: return false;
    }
}

using Geometry = std::vector<Kernel::ProfileSegment>;

// Punto della curva piu' vicino a p e tangente li'.
bool curveFoot(const Geometry &geometry, const QPointF &p, QPointF &foot, QPointF &tangent) {
    double best = std::numeric_limits<double>::infinity();
    const Kernel::Vec2 q(p.x(), p.y());
    for (const Kernel::ProfileSegment &piece : geometry) {
        const Kernel::CurveProjection<2> projection = Kernel::projectPoint(*piece.curve, q, piece.range);
        if (!(projection.distance < best)) continue;
        best = projection.distance;
        foot = QPointF(projection.point.x(), projection.point.y());
        const Kernel::Vec2 d = piece.curve->derivative(projection.parameter);
        tangent = QPointF(d.x(), d.y());
    }
    return std::isfinite(best);
}

// Su una curva di riferimento usa la tangente nel piede del nodo della
// maniglia. La posizione del nodo si vincola separatamente (coincidenza/Pierce).
bool directionLines(const System &s, const SketchConstraint &c, QPointF &p0, QPointF &p1, QPointF &q0, QPointF &q1) {
    QPointF anchor;
    const auto &sketch = s.sketch();
    for (const auto &r : {c.first, c.second})
        if (handleDirection(sketch, r))
            anchor = s.refPoint({1, r.element, (r.point - kHandlePoint) / 2});
    const auto resolve = [&](const ConstraintRef &r, QPointF &a, QPointF &b) {
        if (shapeOf(sketch, r) == Shape::Line || handleDirection(sketch, r)) {
            s.line(r, a, b);
            return length(b - a) > 1e-12;
        }
        QPointF tangent;
        if (!curveFoot(s.geometry(r.element), anchor, a, tangent) || length(tangent) < 1e-12) return false;
        b = a + tangent / length(tangent);
        return true;
    };
    return resolve(c.first, p0, p1) && resolve(c.second, q0, q1);
}

// Distanza con segno di p dalla curva (positiva a sinistra della tangente nel piede).
double curveSignedDistance(const Geometry &geometry, const QPointF &p) {
    QPointF foot, tangent;
    if (!curveFoot(geometry, p, foot, tangent)) return 0.0;
    const double d = length(p - foot);
    return cross(tangent, p - foot) < 0.0 ? -d : d;
}

// Minimo su tutta la curva di phi(C(t)) (phi, phi', phi'' da C, C', C''):
// campioni per trovare i minimi locali, poi Newton su phi' = 0 (esatto).
template <class F>
double curveMinimum(const Geometry &geometry, const F &f) {
    double best = std::numeric_limits<double>::infinity();
    for (const Kernel::ProfileSegment &piece : geometry) {
        std::vector<double> breaks = piece.curve->breakpoints(piece.range);
        if (breaks.size() < 2) breaks = {piece.range.lo, piece.range.hi};
        const auto value = [&](double t, double *d1, double *d2) {
            Kernel::Vec2 c[3];
            piece.curve->evaluate(t, 2, c);
            double v = 0.0, a = 0.0, b = 0.0;
            f(QPointF(c[0].x(), c[0].y()), QPointF(c[1].x(), c[1].y()), QPointF(c[2].x(), c[2].y()), v, a, b);
            if (d1) *d1 = a;
            if (d2) *d2 = b;
            return v;
        };
        for (std::size_t span = 0; span + 1 < breaks.size(); ++span) {
            const double lo = breaks[span], hi = breaks[span + 1];
            if (!(hi > lo)) continue;
            constexpr int samples = 24;
            double v[samples + 1];
            for (int i = 0; i <= samples; ++i) {
                v[i] = value(lo + (hi - lo) * i / samples, nullptr, nullptr);
                best = std::min(best, v[i]);
            }
            for (int i = 0; i <= samples; ++i) {
                if ((i > 0 && v[i] > v[i - 1]) || (i < samples && v[i] > v[i + 1])) continue;
                double t = lo + (hi - lo) * i / samples;
                for (int iteration = 0; iteration < 40; ++iteration) {
                    double d1 = 0.0, d2 = 0.0;
                    value(t, &d1, &d2);
                    double step = d2 > 0.0 ? -d1 / d2 : (d1 > 0.0 ? -1.0 : 1.0) * (hi - lo) / (4.0 * samples);
                    const double next = std::clamp(t + step, lo, hi);
                    step = next - t;
                    t = next;
                    if (std::fabs(step) <= 1e-15 * std::max(1.0, std::fabs(t))) break;
                }
                best = std::min(best, value(t, nullptr, nullptr));
            }
        }
    }
    return best;
}

// Scarto della tangenza curva-retta senza punto di contatto: il minimo della
// distanza con segno side * cross(u, C - a) (zero quando la curva tocca la retta).
double curveLineGap(const Geometry &geometry, const QPointF &a, const QPointF &b, double side) {
    const double l = length(b - a);
    if (!(l > 0.0)) return 0.0;
    const QPointF u = (b - a) / l;
    return curveMinimum(geometry, [&](const QPointF &c, const QPointF &d, const QPointF &dd, double &v, double &v1, double &v2) {
        v = side * cross(u, c - a);
        v1 = side * cross(u, d);
        v2 = side * cross(u, dd);
    });
}

// Scarto della tangenza curva-cerchio: il minimo di side * (|C - c| - r).
double curveCircleGap(const Geometry &geometry, const QPointF &center, double r, double side) {
    return curveMinimum(geometry, [&](const QPointF &c, const QPointF &d, const QPointF &dd, double &v, double &v1, double &v2) {
        const QPointF w = c - center;
        const double l = std::max(length(w), 1e-300);
        v = side * (l - r);
        v1 = side * dot(w, d) / l;
        v2 = side * ((dot(d, d) + dot(w, dd)) / l - dot(w, d) * dot(w, d) / (l * l * l));
    });
}

// Movimento del piano p -> A p + t delle istanze di una ripetizione.
struct PlaneMotion {
    double a = 1.0, b = 0.0, c = 0.0, d = 1.0;
    QPointF t;
    QPointF apply(const QPointF &p) const { return QPointF(a * p.x() + b * p.y() + t.x(), c * p.x() + d * p.y() + t.y()); }
};

// Direzione unitaria di una ripetizione: la retta `ref` o l'angolo fisso.
QPointF patternDirection(const System &s, const ConstraintRef &ref, double degrees) {
    if (ref.kind >= 0) {
        QPointF a, b;
        s.line(ref, a, b);
        const double l = length(b - a);
        return l > 0.0 ? (b - a) / l : QPointF(1.0, 0.0);
    }
    const double angle = angleRadians(degrees);
    return QPointF(std::cos(angle), std::sin(angle));
}

// Passo angolare (gradi) di una ripetizione circolare con angolo `angle`
// (la regola del giro intero viene dal valore salvato: niente salti nelle derivate).
double patternStep(const SketchPatternData &p, double angle) {
    if (!p.spread) return angle;
    const bool fullTurn = std::fabs(std::fabs(p.angle) - 360.0) < 1e-9;
    return fullTurn ? angle / p.count : angle / std::max(1, p.count - 1);
}

// Movimenti delle istanze con i parametri (passo/angolo, secondo passo) dati.
QVector<PlaneMotion> patternMotions(const System &s, const SketchPatternData &p, double first, double second) {
    QVector<PlaneMotion> motions;
    if (p.kind == 0) {
        const QPointF u = patternDirection(s, p.direction, p.directionAngle), w = patternDirection(s, p.direction2, p.directionAngle2);
        for (int j = 0; j < std::max(1, p.count2); ++j)
            for (int i = 0; i < p.count; ++i) {
                if (i == 0 && j == 0) continue;
                PlaneMotion m;
                m.t = i * first * u + j * second * w;
                motions.append(m);
            }
    } else if (p.kind == 1) {
        const QPointF center = p.center.kind >= 0 ? s.refPoint(p.center) : p.centerPoint;
        const double step = angleRadians(patternStep(p, first));
        for (int i = 1; i < p.count; ++i) {
            PlaneMotion m;
            const double cs = std::cos(i * step), sn = std::sin(i * step);
            m.a = cs, m.b = -sn, m.c = sn, m.d = cs;
            m.t = center - QPointF(cs * center.x() - sn * center.y(), sn * center.x() + cs * center.y());
            motions.append(m);
        }
    } else {
        QPointF point = p.axisPoint, direction = p.axisDirection;
        if (p.axis.kind >= 0) {
            QPointF b;
            s.line(p.axis, point, b);
            direction = b - point;
        }
        const double l = length(direction);
        const double ux = l > 0.0 ? direction.x() / l : 0.0, uy = l > 0.0 ? direction.y() / l : 1.0;
        PlaneMotion m;
        m.a = 2 * ux * ux - 1, m.b = 2 * ux * uy, m.c = 2 * ux * uy, m.d = 2 * uy * uy - 1;
        m.t = point - QPointF(m.a * point.x() + m.b * point.y(), m.c * point.x() + m.d * point.y());
        motions.append(m);
    }
    return motions;
}

// Punto della sorgente che corrisponde al punto k della copia (nello specchio
// gli archi si scambiano inizio e fine: restano antiorari).
int mirroredPoint(const SketchObject &sketch, const ConstraintRef &source, int k, bool mirror) {
    if (!mirror || source.kind != 1) return k;
    if (sketch.curves.at(source.element).tool == DrawingTool::Arc && (k == 1 || k == 2)) return 3 - k;
    return k;
}

// Equazioni della ripetizione: ogni punto delle copie e' il movimento del
// punto della sorgente; le quote fissano i parametri.
void patternEquations(const System &s, const SketchConstraint &c, QVector<double> &out) {
    const SketchPatternData &p = c.pattern;
    const int base = s.patternBase(s.constraintIndex(c));
    const double first = base >= 0 ? s.point(base).x() : System::storedParameter(p);
    const double second = base >= 0 ? s.point(base).y() : p.spacing2;
    const QVector<PlaneMotion> motions = patternMotions(s, p, first, second);
    const int sources = p.sources.size();
    for (int m = 0; m < motions.size(); ++m)
        for (int j = 0; j < sources; ++j) {
            const int index = m * sources + j;
            if (index >= p.copies.size() || p.copies.at(index).kind < 0) continue;
            const QVector<ConstraintRef> from = s.entityPoints(p.sources.at(j)), to = s.entityPoints(p.copies.at(index));
            if (from.size() != to.size()) continue;
            for (int k = 0; k < to.size(); ++k) {
                const QPointF d = s.refPoint(to.at(k)) - motions.at(m).apply(s.refPoint(from.at(mirroredPoint(s.sketch(), p.sources.at(j), k, p.kind == 2))));
                out << d.x() << d.y();
            }
        }
    if (base < 0) return;
    if (p.kind == 2 || p.dimensioned) out << first - System::storedParameter(p);
    if (p.kind != 0 || p.count2 <= 1 || p.dimensioned2) out << second - p.spacing2;
}

void patternDependencies(const System &s, const SketchConstraint &c, QVector<int> &out) {
    const SketchPatternData &p = c.pattern;
    for (const ConstraintRef &ref : p.sources) s.dependencies(ref, out);
    for (const ConstraintRef &ref : p.copies)
        if (ref.kind >= 0) s.dependencies(ref, out);
    for (const ConstraintRef &ref : {p.direction, p.direction2, p.axis})
        if (ref.kind >= 0) s.dependencies(ref, out);
    if (p.center.kind >= 0) s.pointDependencies(p.center, out);
    const int base = s.patternBase(s.constraintIndex(c));
    if (base >= 0) out.append(base);
}

// La ripetizione e' ben formata: sorgenti e copie valide e dello stesso tipo, riferimenti validi.
bool patternWellFormed(const SketchObject &sketch, const SketchPatternData &p) {
    if (p.kind < 0 || p.kind > 2 || p.sources.isEmpty()) return false;
    if (p.kind == 0 && (p.count < 1 || p.count2 < 1 || p.count * p.count2 < 2)) return false;
    if (p.kind == 1 && p.count < 2) return false;
    if (p.copies.size() != p.instances() * p.sources.size()) return false;
    const auto entity = [&](const ConstraintRef &r) {
        if (r.point >= 0) return false;
        if (r.kind == 0) return r.element >= 0 && r.element < sketch.segments.size();
        return r.kind == 1 && r.element >= 0 && r.element < sketch.curves.size();
    };
    for (int j = 0; j < p.sources.size(); ++j) {
        if (!entity(p.sources.at(j))) return false;
        for (int m = 0; m < p.instances(); ++m) {
            const ConstraintRef &copy = p.copies.at(m * p.sources.size() + j);
            if (copy.kind < 0) continue;
            if (!entity(copy) || copy.kind != p.sources.at(j).kind) return false;
            if (copy.kind == 1) {
                const CurveObject &a = sketch.curves.at(copy.element), &b = sketch.curves.at(p.sources.at(j).element);
                if (a.tool != b.tool || a.controlPoints.size() != b.controlPoints.size() || splineHandles(a) != splineHandles(b)) return false;
            }
        }
    }
    const auto line = [&](const ConstraintRef &r) { return r.kind < 0 || shapeOf(sketch, r) == Shape::Line; };
    if (p.kind == 0 && (!line(p.direction) || (p.count2 > 1 && !line(p.direction2)))) return false;
    if (p.kind == 1 && p.center.kind >= 0 && shapeOf(sketch, p.center) != Shape::Point) return false;
    if (p.kind == 2 && !line(p.axis)) return false;
    return true;
}

bool circularExtremumRefs(const SketchObject &sketch, const SketchConstraint &c) {
    const auto circular = [&](const ConstraintRef &ref) {
        if (shapeOf(sketch, ref) != Shape::Circle) return false;
        const auto &curve = sketch.curves.at(ref.element);
        return (curve.tool == DrawingTool::Circle && curve.controlPoints.size() >= 2)
            || (curve.tool == DrawingTool::Arc && curve.controlPoints.size() >= 3);
    };
    const bool firstCircular = circular(c.first), secondCircular = circular(c.second);
    if (firstCircular == secondCircular) return false;
    const auto &circle = firstCircular ? c.first : c.second;
    const auto &reference = firstCircular ? c.second : c.first;
    const auto shape = shapeOf(sketch, reference);
    if (reference.kind == circle.kind && reference.element == circle.element) return false;
    if (isLinkedSketchEntity(sketch, circle.kind, circle.element)
        && (reference.kind == 2 || isLinkedSketchEntity(sketch, reference.kind, reference.element))) return false;
    return shape == Shape::Point || shape == Shape::Line;
}

struct CircularMeasure {
    double positive = 0.0, negative = 0.0;

    double gap(int side = 0) const {
        return side > 0 ? positive : side < 0 ? negative : std::max(positive, negative);
    }
};

bool circularExtremumPoints(const System &system, const SketchConstraint &c, QPointF &point, QPointF &referencePoint,
                            CircularMeasure *measure = nullptr) {
    const auto &sketch = system.sketch();
    const auto &circle = shapeOf(sketch, c.first) == Shape::Circle ? c.first : c.second;
    const auto &reference = &circle == &c.first ? c.second : c.first;
    const bool linear = shapeOf(sketch, reference) == Shape::Line;
    QPointF center, start, end, normal;
    double radius;
    system.circle(circle, center, radius);
    if (!(radius > 0.0)) return false;
    start = system.refPoint({1, circle.element, 1});
    const bool arc = sketch.curves.at(circle.element).tool == DrawingTool::Arc;
    end = arc ? system.refPoint({1, circle.element, 2}) : start;
    const auto bearing = [&](QPointF p) { return std::atan2(p.y()-center.y(), p.x()-center.x()); };
    const double begin = bearing(start), endAngle = bearing(end);
    const auto positive = [](double a) { return a < 0.0 ? a + 2.0*kPi : a; };
    double sweep = positive(endAngle - begin);
    if (sweep < 1e-12 && endAngle <= begin + 1e-12) sweep = 2.0*kPi;
    if (arc) end = center + radius * QPointF(std::cos(endAngle), std::sin(endAngle));
    if (linear) {
        QPointF tail;
        system.line(reference, referencePoint, tail);
        const QPointF delta = tail - referencePoint;
        const double size = length(delta);
        if (!(size > 0.0)) return false;
        normal = QPointF(-delta.y(), delta.x()) / size;
    } else referencePoint = system.refPoint(reference);
    using T = ConstraintType;
    const bool minimum = minimumCircularDimension(c.type);
    const bool horizontal = c.type == T::MaximumHorizontalDistance || c.type == T::MinimumHorizontalDistance;
    const bool vertical = c.type == T::MaximumVerticalDistance || c.type == T::MinimumVerticalDistance;
    const QPointF axis = horizontal ? QPointF(1,0) : vertical ? QPointF(0,1) : QPointF();
    const QPointF projection = linear ? normal : axis;
    const QPointF direction = projection.isNull() ? center-referencePoint : projection;
    const auto onArc = [&](QPointF p) { return !arc || positive(bearing(p)-begin) <= sweep + 1e-12; };
    const auto signedProjection = [&](QPointF p) { return dot(p-referencePoint, projection); };
    if (measure && minimum && !projection.isNull()) {
        const QPointF low = circularDistanceExtremum(center, radius, start, end, direction, onArc, signedProjection, true);
        const QPointF high = circularDistanceExtremum(center, radius, start, end, direction, onArc, signedProjection, false);
        const double component = linear && !axis.isNull() ? std::abs(dot(normal, axis)) : 1.0;
        *measure = {component * signedProjection(low), -component * signedProjection(high)};
        return true;
    }
    const auto score = [&](QPointF p) {
        return projection.isNull() ? length(p-referencePoint) : std::abs(signedProjection(p));
    };
    const std::optional<double> targetProjection = projection.isNull() ? std::nullopt
        : std::optional<double>(-signedProjection(center));
    point = circularDistanceExtremum(center, radius, start, end, direction, onArc, score, minimum, targetProjection);
    if (linear) referencePoint = point - dot(point-referencePoint, normal) * normal;
    if (measure) {
        const QPointF delta = point-referencePoint;
        const double value = horizontal ? std::abs(delta.x()) : vertical ? std::abs(delta.y()) : length(delta);
        *measure = {value, value};
    }
    return true;
}

// Le equazioni di lunghezza sono espresse nelle coordinate del sistema.
void equations(const System &s, const SketchConstraint &c, QVector<double> &out, const TangentContact *contact = nullptr,
               int separationSide = 0) {
    const SketchObject &sketch = s.sketch();
    const Shape a = shapeOf(sketch, c.first), b = shapeOf(sketch, c.second);
    const auto lineOf = [&](const ConstraintRef &ref, QPointF &p, QPointF &q) { s.line(ref, p, q); };
    switch (c.type) {
    case ConstraintType::Coincident: {
        const QPointF d = s.refPoint(c.first) - s.refPoint(c.second);
        out << d.x() << d.y();
        return;
    }
    case ConstraintType::Horizontal:
    case ConstraintType::Vertical: {
        QPointF p, q;
        if (a == Shape::Line) lineOf(c.first, p, q);
        else {
            p = s.refPoint(c.first);
            q = s.refPoint(c.second);
        }
        out << (c.type == ConstraintType::Horizontal ? q.y() - p.y() : q.x() - p.x());
        return;
    }
    case ConstraintType::Parallel:
    case ConstraintType::Perpendicular:
    case ConstraintType::Collinear: {
        QPointF p0, p1, q0, q1;
        lineOf(c.first, p0, p1);
        lineOf(c.second, q0, q1);
        const QPointF d = p1 - p0, e = q1 - q0;
        const double le = std::max(length(e), 1e-300), ld = std::max(length(d), 1e-300);
        if (c.type == ConstraintType::Perpendicular) {
            out << dot(d, e) / le;
            return;
        }
        if (c.type == ConstraintType::Parallel) {
            out << cross(d, e) / le;
            return;
        }
        out << cross(d, q0 - p0) / ld << cross(d, q1 - p0) / ld;
        return;
    }
    case ConstraintType::Equal: {
        if (a == Shape::Line) {
            QPointF p0, p1, q0, q1;
            lineOf(c.first, p0, p1);
            lineOf(c.second, q0, q1);
            out << length(p1 - p0) - length(q1 - q0);
        } else {
            QPointF c1, c2;
            double r1, r2;
            s.circle(c.first, c1, r1);
            s.circle(c.second, c2, r2);
            out << r1 - r2;
        }
        return;
    }
    case ConstraintType::Concentric: {
        const QPointF d = s.center(c.first) - s.center(c.second);
        out << d.x() << d.y();
        return;
    }
    case ConstraintType::Quadrant: {
        QPointF center;
        double r;
        s.circle(c.second, center, r);
        const QPointF directions[] = {{1,0},{0,1},{-1,0},{0,-1}};
        const QPointF target = center + r * directions[int(c.value)];
        const QPointF d = s.refPoint(c.first) - target;
        out << d.x() << d.y();
        if (sketch.curves.at(c.second.element).tool == DrawingTool::Arc)
            out << curveSignedDistance(s.geometry(c.second.element), target);
        return;
    }
    case ConstraintType::Midpoint: {
        QPointF p0, p1;
        lineOf(c.second, p0, p1);
        const QPointF d = s.refPoint(c.first) - 0.5 * (p0 + p1);
        out << d.x() << d.y();
        return;
    }
    case ConstraintType::Pierce: {
        const QPointF point = s.refPoint(c.first);
        QPointF foot;
        double best = std::numeric_limits<double>::infinity();
        for (const auto &segment : c.pierce->segments) {
            const QPointF direction = segment.second-segment.first;
            const double size = dot(direction,direction);
            const double t = size>0 ? std::clamp(dot(point-segment.first,direction)/size,0.0,1.0) : 0;
            const QPointF candidate = segment.first+t*direction;
            const double gap = length(point-candidate);
            if (gap<best) { best=gap; foot=candidate; }
        }
        for (const auto &curve : c.pierce->curves) {
            QPointF candidate,tangent;
            if (curveFoot(curveGeometry(curve),point,candidate,tangent) && length(point-candidate)<best) {
                best=length(point-candidate); foot=candidate;
            }
        }
        // Due componenti, rango uno all'interno del tratto e due agli estremi:
        // il punto non puo' continuare sulla superficie oltre il bordo rifilato.
        const QPointF residual = point-foot;
        out << residual.x() << residual.y();
        return;
    }
    case ConstraintType::PointOnCurve: {
        const QPointF p = s.refPoint(c.first);
        // Taglia salva value = 1 per rispettare il tratto effettivamente intersecato.
        if (c.value == 1.0) {
            QPointF foot;
            if (b == Shape::Line) {
                QPointF q0, q1;
                lineOf(c.second, q0, q1);
                const QPointF d = q1 - q0;
                const double squared = dot(d, d);
                foot = squared > 0.0 ? q0 + std::clamp(dot(p - q0, d) / squared, 0.0, 1.0) * d : q0;
            } else {
                QPointF tangent;
                if (!curveFoot(s.geometry(c.second.element), p, foot, tangent)) {
                    out << 1.0 << 1.0;
                    return;
                }
            }
            const QPointF residual = p - foot;
            out << residual.x() << residual.y();
        } else if (b == Shape::Line) {
            QPointF q0, q1;
            lineOf(c.second, q0, q1);
            out << pointLineDistance(p, q0, q1);
        } else if (b == Shape::Circle) {
            QPointF center;
            double r;
            s.circle(c.second, center, r);
            out << length(p - center) - r;
        } else if (b == Shape::Ellipse) {
            QPointF center, u;
            double ea, eb;
            s.ellipse(c.second, center, u, ea, eb);
            const QPointF r = p - center;
            const double x = dot(r, u), y = cross(u, r);
            if (ea > 0.0 && eb > 0.0) out << (std::hypot(x / ea, y / eb) - 1.0) * std::min(ea, eb);
            else out << length(r);
        } else if (b == Shape::Curve) {
            out << curveSignedDistance(s.geometry(c.second.element), p);
        }
        return;
    }
    case ConstraintType::Tangent: {
        if (handleDirection(sketch, c.first) || handleDirection(sketch, c.second)) {
            QPointF p0, p1, q0, q1;
            if (!directionLines(s, c, p0, p1, q0, q1)) { out << 1.0; return; }
            const QPointF d = p1 - p0, e = q1 - q0;
            const double angle = std::atan2(cross(d, e), dot(d, e));
            out << wrapAngle(angle - (c.value < 0 ? kPi : 0.0));
            return;
        }
        const TangentContact found = contact ? *contact : tangentContact(sketch, c);
        if (a == Shape::Curve || b == Shape::Curve) {
            if (found.found) {
                // Nel punto di contatto le due tangenti sono parallele.
                QPointF t1, t2;
                if (tangentAt(s, c.first, found.first, t1) && tangentAt(s, c.second, found.second, t2))
                    out << cross(t1, t2) / std::max(length(t2), 1e-300);
                else
                    out << 0.0;
                return;
            }
            // Senza contatto: la curva tocca la retta o il cerchio dalla parte scelta (value = +1 o -1).
            const bool curveFirst = a == Shape::Curve;
            const ConstraintRef &curveRef = curveFirst ? c.first : c.second, &otherRef = curveFirst ? c.second : c.first;
            const Shape other = curveFirst ? b : a;
            const double side = c.value < 0.0 ? -1.0 : 1.0;
            if (other == Shape::Line) {
                QPointF q0, q1;
                lineOf(otherRef, q0, q1);
                out << curveLineGap(s.geometry(curveRef.element), q0, q1, side);
            } else if (other == Shape::Circle) {
                QPointF center;
                double r;
                s.circle(otherRef, center, r);
                out << curveCircleGap(s.geometry(curveRef.element), center, r, side);
            } else {
                out << 0.0;
            }
            return;
        }
        if (found.found && (a == Shape::Line || b == Shape::Line)) {
            const bool lineFirst = a == Shape::Line;
            QPointF q0, q1, center;
            double r;
            lineOf(lineFirst ? c.first : c.second, q0, q1);
            s.circle(lineFirst ? c.second : c.first, center, r);
            const QPointF d = q1 - q0, touch = s.refPoint(lineFirst ? found.second : found.first);
            out << dot(d, center - touch) / std::max(length(d), 1e-300);
            if (found.mutual) {
                const auto other = s.refPoint(lineFirst ? found.first : found.second);
                out << dot(d, other - touch) / std::max(length(d), 1e-300);
            }
            return;
        }
        if (found.found) {
            QPointF c1, c2;
            double r1, r2;
            s.circle(c.first, c1, r1);
            s.circle(c.second, c2, r2);
            const QPointF touch = s.refPoint(found.first);
            out << cross(c1 - touch, c2 - touch) / std::max(length(c1 - touch), 1e-300);
            return;
        }
        if (a == Shape::Line || b == Shape::Line) {
            const ConstraintRef &lineRef = a == Shape::Line ? c.first : c.second, &circleRef = a == Shape::Line ? c.second : c.first;
            QPointF q0, q1, center;
            double r;
            lineOf(lineRef, q0, q1);
            s.circle(circleRef, center, r);
            out << std::fabs(pointLineDistance(center, q0, q1)) - r;
        } else {
            QPointF c1, c2;
            double r1, r2;
            s.circle(c.first, c1, r1);
            s.circle(c.second, c2, r2);
            const double d = length(c1 - c2);
            out << (c.value > 0.5 ? d - std::fabs(r1 - r2) : d - (r1 + r2));
        }
        return;
    }
    case ConstraintType::Fix: {
        const QVector<ConstraintRef> points = s.entityPoints(c.first);
        for (int k = 0; k < points.size() && k < c.positions.size(); ++k) {
            const QPointF d = s.refPoint(points.at(k)) - c.positions.at(k);
            out << d.x() << d.y();
        }
        return;
    }
    case ConstraintType::MaximumDistance:
    case ConstraintType::MaximumHorizontalDistance:
    case ConstraintType::MaximumVerticalDistance:
    case ConstraintType::MinimumDistance:
    case ConstraintType::MinimumHorizontalDistance:
    case ConstraintType::MinimumVerticalDistance: {
        QPointF p, q;
        CircularMeasure measure;
        if (!circularExtremumPoints(s, c, p, q, &measure)) {
            out << std::numeric_limits<double>::infinity();
            return;
        }
        const double gap = measure.gap(separationSide);
        out << (c.value > 0.0 ? gap : std::max(0.0, gap)) - c.value;
        return;
    }
    case ConstraintType::HorizontalDistance:
    case ConstraintType::VerticalDistance: {
        QPointF p, q;
        if (b == Shape::None) {
            lineOf(c.first, p, q);
        } else {
            p = s.refPoint(c.first);
            q = s.refPoint(c.second);
        }
        const QPointF d = q - p;
        out << std::fabs(c.type == ConstraintType::HorizontalDistance ? d.x() : d.y()) - c.value;
        return;
    }
    case ConstraintType::Distance: {
        if (b == Shape::None) {  // lunghezza del segmento
            QPointF p0, p1;
            lineOf(c.first, p0, p1);
            out << length(p1 - p0) - c.value;
        } else if (a == Shape::Point && b == Shape::Point) {
            out << length(s.refPoint(c.first) - s.refPoint(c.second)) - c.value;
        } else if (a == Shape::Point && b == Shape::Line) {
            QPointF q0, q1;
            lineOf(c.second, q0, q1);
            out << std::fabs(pointLineDistance(s.refPoint(c.first), q0, q1)) - c.value;
        } else if (a == Shape::Point && b == Shape::Curve) {
            out << std::fabs(curveSignedDistance(s.geometry(c.second.element), s.refPoint(c.first))) - c.value;
        } else {  // due rette: distanza del primo estremo della seconda dalla prima
            QPointF p0, p1, q0, q1;
            lineOf(c.first, p0, p1);
            lineOf(c.second, q0, q1);
            out << std::fabs(pointLineDistance(q0, p0, p1)) - c.value;
        }
        return;
    }
    case ConstraintType::Angle: {
        QPointF p0, p1, q0, q1;
        if (!directionLines(s, c, p0, p1, q0, q1)) { out << 1.0; return; }
        QPointF d = p1 - p0, e = q1 - q0;
        sectorDirections(c, d, e);
        const double angle = std::atan2(cross(d, e), dot(d, e));
        const double scale = 0.5 * ((c.first.kind == 2 ? 0.0 : length(d)) + (c.second.kind == 2 ? 0.0 : length(e)));
        out << wrapAngle(angle - angleRadians(c.value)) * std::max(scale, 1e-3);
        return;
    }
    case ConstraintType::Radius:
    case ConstraintType::Diameter: {
        QPointF center;
        double r;
        s.circle(c.first, center, r);
        out << (c.type == ConstraintType::Radius ? r : 2.0 * r) - c.value;
        return;
    }
    case ConstraintType::Offset: return; // geometria governata dalla rigenerazione
    case ConstraintType::Pattern:
        patternEquations(s, c, out);
        return;
    case ConstraintType::Symmetric: {
        QPointF a0, a1;
        s.line(c.third, a0, a1);
        const double l = std::max(length(a1 - a0), 1e-300);
        const QPointF u = (a1 - a0) / l;
        // Due punti simmetrici: la congiungente normale all'asse, il punto medio sull'asse.
        const auto pair = [&](const QPointF &p, const QPointF &q) { out << dot(q - p, u) << cross(u, 0.5 * (p + q) - a0); };
        if (a == Shape::Point) {
            pair(s.refPoint(c.first), s.refPoint(c.second));
        } else if (a == Shape::Line) {
            QPointF p0, p1, q0, q1;
            lineOf(c.first, p0, p1);
            lineOf(c.second, q0, q1);
            if (c.value > 0.5) std::swap(q0, q1);
            pair(p0, q0);
            pair(p1, q1);
        } else {
            QPointF c1, c2;
            double r1, r2;
            s.circle(c.first, c1, r1);
            s.circle(c.second, c2, r2);
            pair(c1, c2);
            out << r1 - r2;
        }
        return;
    }
    case ConstraintType::AxisRadius:
    case ConstraintType::AxisDiameter: {
        QPointF q0, q1, p = s.refPoint(c.first);
        lineOf(c.second, q0, q1);
        if (a == Shape::Line) {
            QPointF p1;
            lineOf(c.first, p, p1);
        }
        out << (c.type == ConstraintType::AxisDiameter ? 2.0 : 1.0) * std::fabs(pointLineDistance(p, q0, q1)) - c.value;
        return;
    }
    }
}

// Il vincolo e' ben formato per lo schizzo (riferimenti validi e delle forme giuste).
bool wellFormed(const SketchObject &sketch, const SketchConstraint &c) {
    if (circularExtremumDimension(c.type)) return circularExtremumRefs(sketch, c);
    if (c.type == ConstraintType::Pierce)
        return shapeOf(sketch,c.first)==Shape::Point && c.first.kind!=2 && c.second.kind<0
            && c.pierce && (c.pierce->surface.kind==5 || c.pierce->surface.kind==9) && c.pierce->error.isEmpty()
            && (!c.pierce->segments.isEmpty() || !c.pierce->curves.isEmpty());
    if (c.type == ConstraintType::Offset) return validSketchOffset(sketch,c);
    if (c.type == ConstraintType::Pattern) return patternWellFormed(sketch, c.pattern);
    const Shape a = shapeOf(sketch, c.first), b = shapeOf(sketch, c.second);
    if (a == Shape::None) return false;
    if (c.second.kind >= 0 && b == Shape::None) return false;
    if (c.type == ConstraintType::Quadrant)
        return a == Shape::Point && b == Shape::Circle && c.second.kind == 1
            && !(c.first.kind == c.second.kind && c.first.element == c.second.element)
            && std::isfinite(c.value) && c.value >= 0 && c.value <= 3 && c.value == std::floor(c.value);
    if (c.type == ConstraintType::Symmetric)
        return shapeOf(sketch, c.third) == Shape::Line && a == b && (a == Shape::Point || a == Shape::Line || a == Shape::Circle) && c.first != c.second
            && !(a == Shape::Line && (c.first == c.third || c.second == c.third));
    const QVector<ConstraintType> allowed = applicableConstraints(sketch, c.second.kind >= 0 ? QVector<ConstraintRef>{c.first, c.second}
                                                                                          : QVector<ConstraintRef>{c.first});
    return allowed.contains(c.type);
}

// Equazioni implicite delle curve.
void implicitEquations(const System &s, int curve, QVector<double> &out) {
    const CurveObject &object = s.sketch().curves.at(curve);
    if (object.tool == DrawingTool::Arc && object.controlPoints.size() >= 3) {
        const QPointF c = s.point(s.curvePoint(curve, 0));
        out << length(s.point(s.curvePoint(curve, 2)) - c) - length(s.point(s.curvePoint(curve, 1)) - c);
    } else if (object.tool == DrawingTool::EllipseExtremes && object.controlPoints.size() == 4) {
        const QPointF a0 = s.point(s.curvePoint(curve, 0)), a1 = s.point(s.curvePoint(curve, 1));
        const QPointF b0 = s.point(s.curvePoint(curve, 2)), b1 = s.point(s.curvePoint(curve, 3));
        const QPointF d = (0.5 * a0 + 0.5 * a1) - (0.5 * b0 + 0.5 * b1);
        const QPointF a = 0.5 * a0 - 0.5 * a1, b = 0.5 * b0 - 0.5 * b1;
        out << d.x() << d.y() << dot(a / std::max(length(a), 1e-300), b);
    } else if (object.tool == DrawingTool::Ellipse && object.controlPoints.size() >= 3) {
        const QPointF c = s.point(s.curvePoint(curve, 0)), u = s.point(s.curvePoint(curve, 1)) - c;
        out << dot(u, s.point(s.curvePoint(curve, 2)) - c) / std::max(length(u), 1e-300);
    }
}

void implicitDependencies(const System &s, int curve, QVector<int> &out) {
    const CurveObject &object = s.sketch().curves.at(curve);
    if ((object.tool == DrawingTool::Arc || object.tool == DrawingTool::Ellipse) && object.controlPoints.size() >= 3)
        out << s.curvePoint(curve, 0) << s.curvePoint(curve, 1) << s.curvePoint(curve, 2);
    else if (object.tool == DrawingTool::EllipseExtremes && object.controlPoints.size() == 4)
        for (int k = 0; k < 4; ++k) out << s.curvePoint(curve, k);
}

QString curveName(const CurveObject &curve) {
    switch (curve.tool) {
    case DrawingTool::Point: return QStringLiteral("Punto");
    case DrawingTool::Circle: return QStringLiteral("Cerchio");
    case DrawingTool::Arc: return QStringLiteral("Arco");
    case DrawingTool::Polygon: return QStringLiteral("Poligono");
    case DrawingTool::Ellipse: return QStringLiteral("Ellisse");
    case DrawingTool::EllipseExtremes: return QStringLiteral("Ellisse per estremi");
    case DrawingTool::Nurbs: return QStringLiteral("NURBS");
    case DrawingTool::Converted: return QStringLiteral("Curva derivata");
    default: return QStringLiteral("Spline");
    }
}

}

namespace {

// Ruoli di una simmetria tra tre riferimenti: due entita' della stessa forma
// (punti, segmenti, cerchi o archi) e la retta. Tra tre rette l'asse e'
// quello di simmetria, poi una linea di costruzione, poi un asse del piano,
// altrimenti l'ultima scelta.
bool symmetryRoles(const SketchObject &sketch, const QVector<ConstraintRef> &refs, ConstraintRef &a, ConstraintRef &b, ConstraintRef &axis) {
    if (refs.size() != 3) return false;
    int chosen = -1, best = -1;
    for (int k = 0; k < 3; ++k) {
        const ConstraintRef &r = refs.at(k);
        if (shapeOf(sketch, r) != Shape::Line) continue;
        int score = 1;
        if (r.kind == 2) score = 2;
        if (r.kind == 0 && sketch.isConstructionSegment(r.element)) score = 3;
        if (r.kind == 0 && sketch.symmetryAxes.contains(r.element)) score = 4;
        if (score >= best) best = score, chosen = k;
    }
    if (chosen < 0) return false;
    axis = refs.at(chosen);
    QVector<ConstraintRef> others;
    for (int k = 0; k < 3; ++k)
        if (k != chosen) others.append(refs.at(k));
    a = others.at(0);
    b = others.at(1);
    const Shape sa = shapeOf(sketch, a), sb = shapeOf(sketch, b);
    if (sa != sb || a == b || a.kind == 2 || b.kind == 2) return false;
    return sa == Shape::Point || (sa == Shape::Line && a.kind == 0 && b.kind == 0) || sa == Shape::Circle;
}

}

namespace {

bool finitePoint(const QPointF &p) { return std::isfinite(p.x()) && std::isfinite(p.y()); }

template <class Values> bool finiteNumbers(const Values &values) {
    return std::all_of(std::begin(values), std::end(values), [](double v) { return std::isfinite(v); });
}

template <class Segments> bool finiteSegments(const Segments &values) {
    for (const auto &v : values) if (!finitePoint(v.first) || !finitePoint(v.second)) return false;
    return true;
}

template <class Curves> bool finiteCurves(const Curves &values) {
    for (const auto &v : values) {
        for (const auto &p : v.controlPoints) if (!finitePoint(p)) return false;
        if (!finiteSegments(v.tangentHandles) || !finiteNumbers(v.weights) || !finiteNumbers(v.knots)) return false;
    }
    return true;
}

bool finiteConstraintNumbers(const SketchConstraint &c) {
    if (!std::isfinite(c.value) || !finitePoint(c.placement)) return false;
    for (const auto &p : c.positions) if (!finitePoint(p)) return false;
    if (c.type == ConstraintType::Pattern) {
        const auto &p = c.pattern;
        for (double value : {p.spacing, p.spacing2, p.angle, p.directionAngle, p.directionAngle2})
            if (!std::isfinite(value)) return false;
        if (!finitePoint(p.centerPoint) || !finitePoint(p.axisPoint) || !finitePoint(p.axisDirection)) return false;
    }
    return !c.pierce || (finiteSegments(c.pierce->segments) && finiteCurves(c.pierce->curves));
}

bool finiteSketchGeometry(const SketchObject &sketch) {
    return finiteSegments(sketch.segments) && finiteCurves(sketch.curves)
        && finiteNumbers(sketch.segmentLengths) && finiteNumbers(sketch.segmentAngles)
        && finiteNumbers(sketch.frame.origin) && finiteNumbers(sketch.frame.xAxis) && finiteNumbers(sketch.frame.normal);
}

}

bool finiteSketchNumbers(const SketchObject &sketch) {
    return finiteSketchGeometry(sketch) && std::all_of(sketch.geometricConstraints.begin(), sketch.geometricConstraints.end(), finiteConstraintNumbers);
}

QString constraintName(ConstraintType type) {
    switch (type) {
    case ConstraintType::Coincident: return QStringLiteral("Coincidente");
    case ConstraintType::Horizontal: return QStringLiteral("Orizzontale");
    case ConstraintType::Vertical: return QStringLiteral("Verticale");
    case ConstraintType::Parallel: return QStringLiteral("Parallelo");
    case ConstraintType::Perpendicular: return QStringLiteral("Perpendicolare");
    case ConstraintType::Collinear: return QStringLiteral("Collineare");
    case ConstraintType::Tangent: return QStringLiteral("Tangente");
    case ConstraintType::Equal: return QStringLiteral("Uguale");
    case ConstraintType::Concentric: return QStringLiteral("Concentrico");
    case ConstraintType::Quadrant: return QStringLiteral("Quadrante");
    case ConstraintType::Midpoint: return QStringLiteral("Punto medio");
    case ConstraintType::Pierce: return QStringLiteral("Pierce su curva o superficie");
    case ConstraintType::PointOnCurve: return QStringLiteral("Punto sull'entita'");
    case ConstraintType::Fix: return QStringLiteral("Fisso");
    case ConstraintType::Distance: return QStringLiteral("Distanza");
    case ConstraintType::Angle: return QStringLiteral("Angolo");
    case ConstraintType::Radius: return QStringLiteral("Raggio");
    case ConstraintType::Diameter: return QStringLiteral("Diametro");
    case ConstraintType::Offset: return QStringLiteral("Offset");
    case ConstraintType::Pattern: return QStringLiteral("Ripetizione");
    case ConstraintType::Symmetric: return QStringLiteral("Simmetrico");
    case ConstraintType::AxisRadius: return QStringLiteral("Raggio dall'asse");
    case ConstraintType::AxisDiameter: return QStringLiteral("Diametro dall'asse");
    case ConstraintType::MaximumDistance: return QStringLiteral("Distanza massima");
    case ConstraintType::MaximumHorizontalDistance: return QStringLiteral("Distanza massima orizzontale");
    case ConstraintType::MaximumVerticalDistance: return QStringLiteral("Distanza massima verticale");
    case ConstraintType::MinimumDistance: return QStringLiteral("Distanza minima");
    case ConstraintType::MinimumHorizontalDistance: return QStringLiteral("Distanza minima orizzontale");
    case ConstraintType::MinimumVerticalDistance: return QStringLiteral("Distanza minima verticale");
    case ConstraintType::HorizontalDistance: return QStringLiteral("Distanza orizzontale");
    case ConstraintType::VerticalDistance: return QStringLiteral("Distanza verticale");
    }
    return {};
}

QString constraintSymbol(ConstraintType type) {
    switch (type) {
    case ConstraintType::Coincident: return QStringLiteral("●");
    case ConstraintType::Horizontal: return QStringLiteral("H");
    case ConstraintType::Vertical: return QStringLiteral("V");
    case ConstraintType::Parallel: return QStringLiteral("∥");
    case ConstraintType::Perpendicular: return QStringLiteral("⟂");
    case ConstraintType::Collinear: return QStringLiteral("≡");
    case ConstraintType::Tangent: return QStringLiteral("T");
    case ConstraintType::Equal: return QStringLiteral("=");
    case ConstraintType::Concentric: return QStringLiteral("◎");
    case ConstraintType::Quadrant: return QStringLiteral("Q");
    case ConstraintType::Midpoint: return QStringLiteral("M");
    case ConstraintType::Pierce: return QStringLiteral("P");
    case ConstraintType::PointOnCurve: return QStringLiteral("∈");
    case ConstraintType::Fix: return QStringLiteral("⚓");
    case ConstraintType::Distance: return QStringLiteral("↔");
    case ConstraintType::Angle: return QStringLiteral("∠");
    case ConstraintType::Radius: return QStringLiteral("R");
    case ConstraintType::Diameter: return QStringLiteral("⌀");
    case ConstraintType::Offset: return QStringLiteral("↔");
    case ConstraintType::Pattern: return QStringLiteral("⁂");
    case ConstraintType::Symmetric: return QStringLiteral("⇹");
    case ConstraintType::AxisRadius: return QStringLiteral("R");
    case ConstraintType::AxisDiameter: return QStringLiteral("⌀");
    case ConstraintType::MaximumDistance: return QStringLiteral("↔");
    case ConstraintType::MaximumHorizontalDistance: return QStringLiteral("⟷");
    case ConstraintType::MaximumVerticalDistance: return QStringLiteral("↕");
    case ConstraintType::MinimumDistance: return QStringLiteral("↔");
    case ConstraintType::MinimumHorizontalDistance: return QStringLiteral("⟷");
    case ConstraintType::MinimumVerticalDistance: return QStringLiteral("↕");
    case ConstraintType::HorizontalDistance: return QStringLiteral("⟷");
    case ConstraintType::VerticalDistance: return QStringLiteral("↕");
    }
    return {};
}

bool isDimension(ConstraintType type) {
    if (circularExtremumDimension(type)) return true;
    return type == ConstraintType::Offset || type == ConstraintType::Distance || type == ConstraintType::Angle || type == ConstraintType::Radius || type == ConstraintType::Diameter
        || type == ConstraintType::AxisRadius || type == ConstraintType::AxisDiameter || type == ConstraintType::HorizontalDistance
        || type == ConstraintType::VerticalDistance;
}

bool isAxisReference(const SketchObject &sketch, const ConstraintRef &ref) {
    if (ref.point >= 0) return false;
    if (ref.kind == 2) return ref.element == 1 || ref.element == 2;
    return ref.kind == 0 && ref.element >= 0 && ref.element < sketch.segments.size()
        && (sketch.isConstructionSegment(ref.element) || sketch.symmetryAxes.contains(ref.element));
}

QString describeRef(const SketchObject &sketch, const ConstraintRef &ref) {
    for (const auto &link:sketch.linkedReferences) if (link)
        for (const auto &entity:link->entities)
            if (entity.kind==ref.kind && entity.element==ref.element && !link->sourceLabel.isEmpty()) {
                QString role;
                if (ref.kind==1 && ref.point==0 && ref.element>=0 && ref.element<sketch.curves.size()
                    && centered(sketch.curves[ref.element].tool)) role=QStringLiteral("Centro · ");
                else if (ref.point>=0) role=QStringLiteral("Punto %1 · ").arg(ref.point+1);
                return (link->error.isEmpty()?QString():QStringLiteral("⚠ ROTTO · "))+role+link->sourceLabel;
            }
    if (ref.kind == 2) return ref.element == 0 ? QStringLiteral("Origine") : ref.element == 1 ? QStringLiteral("Asse X") : QStringLiteral("Asse Y");
    if (ref.kind == 0) {
        const QString name = QStringLiteral("segmento %1").arg(ref.element + 1);
        if (ref.point < 0) return QStringLiteral("Segmento %1").arg(ref.element + 1);
        return (ref.point == 0 ? QStringLiteral("inizio del ") : QStringLiteral("fine del ")) + name;
    }
    if (ref.kind == 1 && ref.element >= 0 && ref.element < sketch.curves.size()) {
        const CurveObject &curve = sketch.curves.at(ref.element);
        const QString name = curveName(curve) + QStringLiteral(" %1").arg(ref.element + 1);
        if (ref.point < 0) return name;
        if (isHandlePoint(ref.point)) {
            const int h = ref.point - kHandlePoint;
            return (h % 2 == 0 ? QStringLiteral("maniglia entrante del punto %1 di ") : QStringLiteral("maniglia uscente del punto %1 di ")).arg(h / 2 + 1) + name;
        }
        if (ref.point == 0 && centered(curve.tool)) return QStringLiteral("centro di ") + name;
        return QStringLiteral("punto %1 di ").arg(ref.point + 1) + name;
    }
    return QStringLiteral("?");
}

QString patternSummary(const SketchPatternData &p) {
    const QString free = QStringLiteral(" (libero)");
    switch (p.kind) {
    case 0: {
        QString text = QStringLiteral("%1 × %2").arg(p.count).arg(p.spacing, 0, 'f', 3) + (p.dimensioned ? QString() : free);
        if (p.count2 > 1) text += QStringLiteral(", %1 × %2").arg(p.count2).arg(p.spacing2, 0, 'f', 3) + (p.dimensioned2 ? QString() : free);
        return text;
    }
    case 1: return QStringLiteral("%1 × %2°%3").arg(p.count).arg(p.angle, 0, 'f', 2).arg(p.spread ? QStringLiteral(" totali") : QString()) + (p.dimensioned ? QString() : free);
    default: return QStringLiteral("specchio");
    }
}

QString describeConstraint(const SketchObject &sketch, const SketchConstraint &c) {
    if (c.type == ConstraintType::Pattern) {
        const QString kind = c.pattern.kind == 0 ? QStringLiteral("lineare") : c.pattern.kind == 1 ? QStringLiteral("circolare") : QString();
        return constraintSymbol(c.type) + QLatin1Char(' ') + constraintName(c.type) + (kind.isEmpty() ? QString() : QLatin1Char(' ') + kind)
            + QStringLiteral(": ") + patternSummary(c.pattern) + QStringLiteral(" (%1 entita')").arg(c.pattern.sources.size());
    }
    QString text = constraintSymbol(c.type) + QLatin1Char(' ') + constraintName(c.type) + QStringLiteral(": ") + describeRef(sketch, c.first);
    if (c.second.kind >= 0) text += QStringLiteral(" · ") + describeRef(sketch, c.second);
    if (c.type==ConstraintType::Pierce && c.pierce) {
        text += QStringLiteral(" · ")+c.pierce->name;
        if (!c.pierce->error.isEmpty()) text += QStringLiteral(" — ")+c.pierce->error;
    }
    if (c.third.kind >= 0) text += QStringLiteral(" rispetto a ") + describeRef(sketch, c.third);
    if (c.type == ConstraintType::Quadrant) text += QStringLiteral(" (%1°)").arg(c.value * 90.0);
    if (c.type == ConstraintType::Angle) text += QStringLiteral(" = %1°").arg(c.value, 0, 'f', 4);
    else if (isDimension(c.type)) text += QStringLiteral(" = %1").arg(c.value, 0, 'f', 4);
    return text;
}

QVector<ConstraintType> applicableConstraints(const SketchObject &sketch, const QVector<ConstraintRef> &input) {
    using T = ConstraintType;
    if (!input.isEmpty() && std::all_of(input.begin(), input.end(), [&](const auto &ref) {
        return ref.kind == 2 || isLinkedSketchEntity(sketch, ref.kind, ref.element);
    })) return {};
    const QVector<ConstraintRef> refs = ordered(sketch, input);
    if (refs.size() == 3) {
        ConstraintRef a, b, axis;
        return symmetryRoles(sketch, input, a, b, axis) ? QVector<T>{T::Symmetric} : QVector<T>{};
    }
    if (refs.isEmpty() || refs.size() > 2) return {};
    const Shape a = shapeOf(sketch, refs.at(0));
    if (a == Shape::None) return {};
    if (refs.size() == 1) {
        if (refs.at(0).kind == 2) return {};
        switch (a) {
        case Shape::Point: return {T::Fix,T::Pierce};
        case Shape::Line:
            if (refs.at(0).kind == 0) return {T::Horizontal, T::Vertical, T::Distance, T::HorizontalDistance, T::VerticalDistance, T::Fix};
            return {T::Horizontal, T::Vertical, T::Distance, T::Fix};
        case Shape::Circle: return {T::Radius, T::Diameter, T::Fix};
        default: return {T::Fix};
        }
    }
    const Shape b = shapeOf(sketch, refs.at(1));
    if (b == Shape::None || refs.at(0) == refs.at(1)) return {};
    if (refs.at(0).kind == 2 && refs.at(1).kind == 2) return {};
    // Gli estremi distinti di una spline possono coincidere per chiuderla;
    // sugli altri punti della stessa entita' si evita una degenerazione.
    const bool sameEntity = refs.at(0).kind == refs.at(1).kind && refs.at(0).element == refs.at(1).element && refs.at(0).kind != 2;
    if ((handleDirection(sketch, refs.at(0)) || handleDirection(sketch, refs.at(1)))
        && directionReference(sketch, refs.at(0)) && directionReference(sketch, refs.at(1))) {
        if (sameEntity && (a != Shape::Point || b != Shape::Point)) return {};
        QVector<T> result{T::Tangent, T::Angle};
        // Conserva i vincoli dei punti quando entrambe sono maniglie.
        if (a == Shape::Point && b == Shape::Point)
            result << T::Horizontal << T::Vertical << T::Distance << T::HorizontalDistance << T::VerticalDistance;
        else if (b == Shape::Line) {
            result << T::PointOnCurve << T::Distance;
            if (refs.at(1).kind == 0) result << T::Midpoint;
            if (isAxisReference(sketch, refs.at(1))) result << T::AxisRadius << T::AxisDiameter;
        } else {
            result << T::PointOnCurve;
            if (b == Shape::Circle && !curveQuadrants(sketch.curves.at(refs.at(1).element)).isEmpty()) result << T::Quadrant;
        }
        if (a == Shape::Point && b == Shape::Point && !sameEntity) result << T::Coincident;
        return result;
    }
    if (a == Shape::Point && b == Shape::Point) {
        if (sameEntity && refs.at(0).kind == 1) {
            const auto &curve = sketch.curves.at(refs.at(0).element);
            const int last = int(curve.controlPoints.size()) - 1;
            if (curve.tool == DrawingTool::Spline && last > 1
                && ((refs.at(0).point == 0 && refs.at(1).point == last)
                    || (refs.at(1).point == 0 && refs.at(0).point == last)))
                return {T::Coincident, T::Horizontal, T::Vertical, T::Distance, T::HorizontalDistance, T::VerticalDistance};
        }
        if (sameEntity) return {T::Horizontal, T::Vertical, T::Distance, T::HorizontalDistance, T::VerticalDistance};
        return {T::Coincident, T::Horizontal, T::Vertical, T::Distance, T::HorizontalDistance, T::VerticalDistance};
    }
    if (a == Shape::Point) {
        if (sameEntity) return {};
        if (b == Shape::Curve) return {T::PointOnCurve, T::Distance};
        if (b == Shape::Line) {
            QVector<T> result{T::PointOnCurve, T::Distance};
            if (refs.at(1).kind == 0) result.insert(1, T::Midpoint);
            if (isAxisReference(sketch, refs.at(1))) result << T::AxisRadius << T::AxisDiameter;
            return result;
        }
        if (b == Shape::Circle) {
            if (!curveQuadrants(sketch.curves.at(refs.at(1).element)).isEmpty()) return {T::PointOnCurve, T::Quadrant};
            return {T::PointOnCurve};
        }
        if (b == Shape::Ellipse) return {T::PointOnCurve};
        return {};
    }
    if (a == Shape::Line && b == Shape::Line) {
        QVector<T> result{T::Parallel, T::Perpendicular, T::Collinear};
        if (refs.at(0).kind == 0 && refs.at(1).kind == 0) result << T::Equal;
        result << T::Angle << T::Distance;
        // Un segmento e un asse: raggio e diametro (il segmento parallelo all'asse).
        if (isAxisReference(sketch, refs.at(0)) != isAxisReference(sketch, refs.at(1)) && (refs.at(0).kind == 0 || refs.at(1).kind == 0))
            result << T::AxisRadius << T::AxisDiameter;
        return result;
    }
    if ((a == Shape::Line && b == Shape::Circle) || (a == Shape::Circle && b == Shape::Line)) return {T::Tangent};
    // Spline e NURBS: tangenti a rette e cerchi (nel punto comune o dove la
    // toccano), tra loro solo in un punto comune.
    if ((a == Shape::Curve && (b == Shape::Line || b == Shape::Circle)) || (b == Shape::Curve && (a == Shape::Line || a == Shape::Circle))) return {T::Tangent};
    if (a == Shape::Curve && b == Shape::Curve) {
        SketchConstraint probe;
        probe.type = T::Tangent;
        probe.first = refs.at(0);
        probe.second = refs.at(1);
        if (tangentContact(sketch, probe).found) return {T::Tangent};
        return {};
    }
    if (a == Shape::Circle && b == Shape::Circle) return {T::Concentric, T::Equal, T::Tangent};
    if ((a == Shape::Circle || a == Shape::Ellipse) && (b == Shape::Circle || b == Shape::Ellipse)) return {T::Concentric};
    return {};
}

SketchConstraint makeConstraint(const SketchObject &sketch, ConstraintType type, const QVector<ConstraintRef> &input) {
    if (type == ConstraintType::Symmetric) {
        SketchConstraint c;
        c.type = type;
        if (!symmetryRoles(sketch, input, c.first, c.second, c.third)) return c;
        // Segmenti: gli estremi si accoppiano come stanno ora (il riflesso piu' vicino).
        if (shapeOf(sketch, c.first) == Shape::Line) {
            const System s(sketch);
            QPointF a0, a1, p0, p1, q0, q1;
            s.line(c.third, a0, a1);
            s.line(c.first, p0, p1);
            s.line(c.second, q0, q1);
            const QPointF u = (a1 - a0) / std::max(length(a1 - a0), 1e-300);
            const auto mirror = [&](const QPointF &p) {
                const QPointF r = p - a0;
                return a0 + 2.0 * dot(r, u) * u - r;
            };
            c.value = length(mirror(p0) - q0) + length(mirror(p1) - q1) <= length(mirror(p0) - q1) + length(mirror(p1) - q0) ? 0.0 : 1.0;
        }
        return c;
    }
    const QVector<ConstraintRef> refs = ordered(sketch, input);
    SketchConstraint c;
    c.type = type;
    c.first = refs.value(0);
    if (refs.size() > 1) c.second = refs.at(1);
    // La retta dei vincoli tra un segmento e un asse va per prima (l'asse e' il riferimento).
    if (c.second.kind >= 0 && c.first.kind == 2 && c.second.kind != 2 && shapeOf(sketch, c.first) == shapeOf(sketch, c.second)) std::swap(c.first, c.second);
    // Quote dall'asse: l'asse va per secondo.
    if ((type == ConstraintType::AxisRadius || type == ConstraintType::AxisDiameter) && isAxisReference(sketch, c.first) && !isAxisReference(sketch, c.second))
        std::swap(c.first, c.second);
    if (type == ConstraintType::Quadrant) {
        const System s(sketch);
        double best = std::numeric_limits<double>::infinity();
        for (const auto &q : curveQuadrants(sketch.curves.at(c.second.element))) {
            const double distance = length(s.refPoint(c.first) - q.second);
            if (distance < best) { best = distance; c.value = q.first; }
        }
    } else if (type == ConstraintType::Tangent && (handleDirection(sketch, c.first) || handleDirection(sketch, c.second))) {
        const System s(sketch);
        QPointF p0, p1, q0, q1;
        if (directionLines(s, c, p0, p1, q0, q1))
            c.value = dot(p1 - p0, q1 - q0) < 0 ? -1.0 : 1.0;
    } else if (type == ConstraintType::Fix) {
        const System s(sketch);
        for (const ConstraintRef &point : s.entityPoints(c.first)) c.positions.append(s.refPoint(point));
    } else if (type == ConstraintType::Tangent && shapeOf(sketch, c.first) == Shape::Circle && shapeOf(sketch, c.second) == Shape::Circle) {
        const System s(sketch);
        QPointF c1, c2;
        double r1, r2;
        s.circle(c.first, c1, r1);
        s.circle(c.second, c2, r2);
        c.value = length(c1 - c2) < std::max(r1, r2) ? 1.0 : 0.0;
    } else if (type == ConstraintType::Tangent && (shapeOf(sketch, c.first) == Shape::Curve || shapeOf(sketch, c.second) == Shape::Curve)
               && !handleDirection(sketch, c.first) && !handleDirection(sketch, c.second)
               && !tangentContact(sketch, c).found) {
        // Da che parte della retta o del cerchio sta la curva: quella dove e' piu' vicina.
        const System s(sketch);
        const bool curveFirst = shapeOf(sketch, c.first) == Shape::Curve;
        const ConstraintRef &curveRef = curveFirst ? c.first : c.second, &otherRef = curveFirst ? c.second : c.first;
        const Geometry geometry = s.geometry(curveRef.element);
        double plus = 0.0, minus = 0.0;
        if (shapeOf(sketch, otherRef) == Shape::Line) {
            QPointF q0, q1;
            s.line(otherRef, q0, q1);
            plus = curveLineGap(geometry, q0, q1, 1.0);
            minus = curveLineGap(geometry, q0, q1, -1.0);
        } else {
            QPointF center;
            double r;
            s.circle(otherRef, center, r);
            plus = curveCircleGap(geometry, center, r, 1.0);
            minus = curveCircleGap(geometry, center, r, -1.0);
        }
        c.value = std::fabs(plus) <= std::fabs(minus) ? 1.0 : -1.0;
    } else if (isDimension(type) && (!circularExtremumDimension(type) || circularExtremumRefs(sketch, c))) {
        c.value = currentMeasure(sketch, c);
    }
    return c;
}

double currentMeasure(const SketchObject &sketch, const SketchConstraint &constraint) {
    if(constraint.type==ConstraintType::Offset) return constraint.value;
    if (constraint.type == ConstraintType::Pattern) return System::storedParameter(constraint.pattern);
    SketchConstraint probe = constraint;
    probe.value = 0.0;
    const System s(sketch);
    QVector<double> r;
    equations(s, probe, r);
    if (r.isEmpty()) return 0.0;
    if (constraint.type == ConstraintType::Angle) {
        QPointF p0, p1, q0, q1;
        if (!directionLines(s, constraint, p0, p1, q0, q1)) return 0.0;
        QPointF d = p1 - p0, e = q1 - q0;
        sectorDirections(constraint, d, e);
        return std::atan2(cross(d, e), dot(d, e)) * 180.0 / kPi;
    }
    return r.first();  // residuo con valore 0 = la misura
}

bool angleDirections(const SketchObject &sketch, const SketchConstraint &constraint, QPointF &vertex, QPointF &d, QPointF &e) {
    QPointF p0, p1, q0, q1;
    if (constraint.type != ConstraintType::Angle || !constraintLines(sketch, constraint, p0, p1, q0, q1)) return false;
    d = p1 - p0;
    e = q1 - q0;
    if (handleDirection(sketch, constraint.first)) {
        // L'angolo tra direzioni si legge dal nodo della maniglia. La direzione
        // di riferimento si trasla qui anche quando le due rette sono parallele.
        vertex = p0;
    } else if (handleDirection(sketch, constraint.second)) {
        vertex = q0;
    } else {
        const double denominator = cross(d, e);
        if (std::fabs(denominator) <= 1e-12 * length(d) * length(e)) return false;
        vertex = p0 + d * (cross(q0 - p0, e) / denominator);
    }
    sectorDirections(constraint, d, e);
    return true;
}

bool chooseAngleSector(const SketchObject &sketch, SketchConstraint &constraint, const QPointF &cursor) {
    QPointF vertex, d, e;
    SketchConstraint probe = constraint;
    probe.angleSides = 0;
    if (!angleDirections(sketch, probe, vertex, d, e)) return false;
    // Alla sovrapposizione delle due direzioni, il cursore non distingue
    // il settore nullo dal supplementare: conserva quello della quota.
    if (std::fabs(cross(d, e)) <= 1e-12 * length(d) * length(e)) return true;
    const QPointF v = cursor - vertex;
    if (length(v) <= 1e-12 * std::max(length(d), length(e))) return false;
    // Il settore che contiene il puntatore: tra le direzioni +-d e +-e che
    // comprendono v nell'angolo minore (sotto i 180 gradi).
    for (int sides = 0; sides < 4; ++sides) {
        const QPointF a = (sides & 1) ? -d : d, b = (sides & 2) ? -e : e;
        const double sector = std::atan2(cross(a, b), dot(a, b));
        const double toCursor = std::atan2(cross(a, v), dot(a, v));
        if (sector * toCursor >= 0.0 && std::fabs(toCursor) <= std::fabs(sector)) {
            if (constraint.angleSides != sides) {
                constraint.angleSides = sides;
                constraint.value = currentMeasure(sketch, constraint);
            }
            return true;
        }
    }
    return false;
}

static double constraintErrorWithSystem(const SketchObject &sketch, const SketchConstraint &constraint,
                                        const System &s) {
    if (!finiteConstraintNumbers(constraint)) return std::numeric_limits<double>::infinity();
    if(constraint.type==ConstraintType::Offset) {
        SketchObject expected=sketch;expected.geometricConstraints={constraint};
        if(!refreshSketchOffsets(expected).isEmpty() || !finiteSketchNumbers(expected)) return std::numeric_limits<double>::infinity();
        double worst=0;
        for(const auto &r:constraint.offset.copies) {
            if(r.kind==0) {
                worst=std::max({worst,length(sketch.segments[r.element].first-expected.segments[r.element].first),
                    length(sketch.segments[r.element].second-expected.segments[r.element].second)});
            } else {
                const auto &a=sketch.curves[r.element], &b=expected.curves[r.element];
                if(a.controlPoints.size()!=b.controlPoints.size() || a.knots!=b.knots) return std::numeric_limits<double>::infinity();
                for(int k=0;k<a.controlPoints.size();++k) worst=std::max(worst,length(a.controlPoints[k]-b.controlPoints[k]));
            }
        }
        return worst;
    }
    if (!wellFormed(sketch, constraint)) return constraint.type==ConstraintType::Pierce ? std::numeric_limits<double>::infinity() : 0.0;
    QVector<double> r;
    equations(s, constraint, r);
    double worst = 0.0;
    for (double v : r) {
        if (!std::isfinite(v)) return std::numeric_limits<double>::infinity();
        worst = std::max(worst, std::fabs(v));
    }
    return worst;
}

double constraintError(const SketchObject &sketch, const SketchConstraint &constraint) {
    if (!finiteSketchGeometry(sketch)) return std::numeric_limits<double>::infinity();
    return constraintErrorWithSystem(sketch, constraint, System(sketch));
}

QVector<double> constraintErrors(const SketchObject &sketch, const QVector<int> &indices) {
    if (indices.isEmpty()) return {};
    const double invalid = std::numeric_limits<double>::infinity();
    if (!finiteSketchGeometry(sketch)) return QVector<double>(indices.size(), invalid);
    const System system(sketch);
    QVector<double> errors;
    errors.reserve(indices.size());
    for (int i : indices)
        errors.append(i < 0 || i >= sketch.geometricConstraints.size() ? invalid
            : constraintErrorWithSystem(sketch, sketch.geometricConstraints.at(i), system));
    return errors;
}

bool refersTo(const SketchConstraint &c, int kind, int element) {
    if(c.type==ConstraintType::Offset) {
        for(const auto *refs:{&c.offset.sources,&c.offset.copies}) for(const auto &r:*refs)
            if(r.kind==kind && r.element==element) return true;
        return false;
    }
    if (c.type == ConstraintType::Pattern) {
        for (const QVector<ConstraintRef> *refs : {&c.pattern.sources, &c.pattern.copies})
            for (const ConstraintRef &r : *refs)
                if (r.kind == kind && r.element == element) return true;
        return false;
    }
    return (c.first.kind == kind && c.first.element == element) || (c.second.kind == kind && c.second.element == element)
        || (c.third.kind == kind && c.third.element == element);
}

bool refPoint(const SketchObject &sketch, const ConstraintRef &ref, QPointF &point) {
    if (ref.kind == 2 && ref.element == 0) {
        point = QPointF(0.0, 0.0);
        return true;
    }
    if (shapeOf(sketch, ref) != Shape::Point) return false;
    point = System(sketch).refPoint(ref);
    return true;
}

static QVector<ConstraintAnchor> anchorsFor(const SketchObject &sketch, const SketchConstraint &c, const System &s) {
    QVector<ConstraintAnchor> result;
    if (!wellFormed(sketch, c)) return result;
    const auto anchorOf = [&](const ConstraintRef &ref) {
        ConstraintAnchor anchor;
        switch (shapeOf(sketch, ref)) {
        case Shape::Point:
            anchor.point = s.refPoint(ref);
            anchor.onPoint = true;
            break;
        case Shape::Line: {
            QPointF a, b;
            s.line(ref, a, b);
            anchor.point = 0.5 * (a + b);
            anchor.direction = b - a;
            break;
        }
        case Shape::Circle: {
            QPointF center;
            double r;
            s.circle(ref, center, r);
            const CurveObject &curve = sketch.curves.at(ref.element);
            double angle = kPi / 4.0;
            if (curve.tool == DrawingTool::Arc && curve.controlPoints.size() >= 3) {
                const QPointF p = curve.controlPoints.at(1) - center, q = curve.controlPoints.at(2) - center;
                double a0 = std::atan2(p.y(), p.x()), a1 = std::atan2(q.y(), q.x());
                while (a1 <= a0) a1 += 2.0 * kPi;
                angle = 0.5 * (a0 + a1);
            }
            anchor.point = center + r * QPointF(std::cos(angle), std::sin(angle));
            anchor.direction = QPointF(-std::sin(angle), std::cos(angle));
            break;
        }
        case Shape::Ellipse: {
            QPointF center, u;
            double a, b;
            s.ellipse(ref, center, u, a, b);
            anchor.point = center + a * u;
            anchor.direction = QPointF(-u.y(), u.x());
            break;
        }
        case Shape::Curve: {
            const QVector<QPointF> &samples = sketch.curves.at(ref.element).samples;
            if (samples.size() >= 2) {
                const int m = samples.size() / 2;
                anchor.point = samples.at(m);
                anchor.direction = samples.at(std::min(m + 1, int(samples.size()) - 1)) - samples.at(std::max(m - 1, 0));
            }
            break;
        }
        case Shape::None: break;
        }
        return anchor;
    };
    if (c.type == ConstraintType::Pattern) {
        // Un simbolo solo, accanto alla prima entita' ripetuta.
        if (!c.pattern.sources.isEmpty()) result.append(anchorOf(c.pattern.sources.first()));
        return result;
    }
    if (c.first.kind != 2) result.append(anchorOf(c.first));
    // La coincidenza ha un solo simbolo (i punti stanno nello stesso posto).
    if (c.second.kind >= 0 && c.second.kind != 2 && c.type != ConstraintType::Coincident) result.append(anchorOf(c.second));
    if (result.isEmpty() && c.second.kind >= 0) result.append(anchorOf(c.second));
    return result;
}

QVector<ConstraintAnchor> constraintAnchors(const SketchObject &sketch, const SketchConstraint &c) {
    return anchorsFor(sketch, c, System(sketch));
}

QVector<QVector<ConstraintAnchor>> constraintAnchorGroups(const SketchObject &sketch) {
    QVector<QVector<ConstraintAnchor>> groups;
    if (sketch.geometricConstraints.isEmpty()) return groups;
    const System system(sketch);
    groups.reserve(sketch.geometricConstraints.size());
    for (const auto &constraint : sketch.geometricConstraints)
        groups.append(anchorsFor(sketch, constraint, system));
    return groups;
}

namespace {

// Blocco di equazioni: residui e punti da cui dipendono.
struct Block {
    std::function<void(QVector<double> &)> evaluate;
    QVector<int> points;
    Kernel::ConstraintLinear::Rows linearDerivatives;
    bool dragTarget = false;
};

void pointDerivative(const System &system,const ConstraintRef &ref,int axis,double factor,
                     Kernel::ConstraintLinear::Row &row) {
    QVector<int> points;system.pointDependencies(ref,points);
    for(int point:points)row.push_back({2*point+axis,factor});
}

void lineDerivative(const System &system,const ConstraintRef &ref,int endpoint,int axis,double factor,
                    Kernel::ConstraintLinear::Row &row) {
    if(ref.kind==2)return;
    if(system.handleIndex(ref)>=0) {
        const ConstraintRef point=endpoint?ref:ConstraintRef{1,ref.element,(ref.point-kHandlePoint)/2};
        pointDerivative(system,point,axis,factor,row);
    } else pointDerivative(system,{0,ref.element,endpoint},axis,factor,row);
}

void centerDerivative(const System &system, const ConstraintRef &ref, int axis, double factor,
                      Kernel::ConstraintLinear::Row &row) {
    const bool extremes = system.sketch().curves.at(ref.element).tool == DrawingTool::EllipseExtremes;
    pointDerivative(system, {1, ref.element, 0}, axis, extremes ? 0.5 * factor : factor, row);
    if (extremes) pointDerivative(system, {1, ref.element, 1}, axis, 0.5 * factor, row);
}

Kernel::ConstraintLinear::Rows linearDerivatives(const System &system,const SketchConstraint &c) {
    using namespace Kernel::ConstraintLinear;
    Rows rows;
    switch(c.type) {
    case ConstraintType::Coincident:
    case ConstraintType::Concentric:
    case ConstraintType::Midpoint:
        rows.resize(2);
        for(int axis=0;axis<2;++axis) {
            if(c.type==ConstraintType::Concentric) {
                centerDerivative(system,c.first,axis,1,rows[axis]);
                centerDerivative(system,c.second,axis,-1,rows[axis]);
            } else {
                pointDerivative(system,c.first,axis,1,rows[axis]);
                if(c.type==ConstraintType::Coincident)pointDerivative(system,c.second,axis,-1,rows[axis]);
                else for(int endpoint=0;endpoint<2;++endpoint)lineDerivative(system,c.second,endpoint,axis,-.5,rows[axis]);
            }
        }
        break;
    case ConstraintType::Horizontal:
    case ConstraintType::Vertical: {
        rows.resize(1);const int axis=c.type==ConstraintType::Horizontal?1:0;
        if(shapeOf(system.sketch(),c.first)==Shape::Line) {
            lineDerivative(system,c.first,0,axis,-1,rows[0]);
            lineDerivative(system,c.first,1,axis,1,rows[0]);
        } else {
            pointDerivative(system,c.first,axis,-1,rows[0]);pointDerivative(system,c.second,axis,1,rows[0]);
        }
        break;
    }
    default:break;
    }
    return rows;
}

double sketchScale(const System &system) {
    double lo[2] = {1e300, 1e300}, hi[2] = {-1e300, -1e300};
    for (int i = 0; i < system.realPointCount(); ++i) {
        const QPointF p = system.point(i);
        lo[0] = std::min(lo[0], p.x());
        lo[1] = std::min(lo[1], p.y());
        hi[0] = std::max(hi[0], p.x());
        hi[1] = std::max(hi[1], p.y());
    }
    return system.realPointCount() ? std::max(1.0, std::hypot(hi[0] - lo[0], hi[1] - lo[1])) : 1.0;
}

// Equazioni dei vincoli validi, implicite delle curve e dei bersagli. Con
// `gauges` anche le equazioni che tolgono le liberta' senza effetto sulla
// geometria (il punto del raggio di un cerchio puo' girare): solo per contare
// i gradi di liberta'.
// Un Fix su un punto ordinario o su un'intera entita' determina direttamente
// le sue coordinate. Un Fix sulla singola maniglia e' invece un'equazione
// sulla somma punto + scarto della maniglia e deve restare nel Jacobiano.
bool directFix(const SketchConstraint &constraint) {
    return constraint.type == ConstraintType::Fix
        && !(constraint.first.kind == 1 && isHandlePoint(constraint.first.point));
}

// Curve derivate (Converted: bordi copiati, copie di offset e loro tratti):
// B-spline esatte con molti poli, che non sono gradi di liberta'. Sono rigide:
// i poli restano dove sono e non entrano nel Jacobiano; gli altri punti si
// adattano a loro (estremi coincidenti, punti sulla curva). Fanno eccezione le
// copie di una ripetizione, determinate dalla ripetizione stessa.
QSet<int> rigidCurvePoints(const System &system, const SketchObject &sketch) {
    QSet<int> copies;
    for (const SketchConstraint &c : sketch.geometricConstraints)
        if (c.type == ConstraintType::Pattern)
            for (const ConstraintRef &r : c.pattern.copies)
                if (r.kind == 1) copies.insert(r.element);
    QSet<int> points;
    for (int curve = 0; curve < sketch.curves.size(); ++curve) {
        if (sketch.curves.at(curve).tool != DrawingTool::Converted || copies.contains(curve)) continue;
        for (int k = 0; k < sketch.curves.at(curve).controlPoints.size(); ++k) {
            const int point = system.curvePoint(curve, k);
            if (point >= 0) points.insert(point);
        }
    }
    return points;
}

QVector<Block> buildBlocks(const System &system, const SketchObject &sketch, const QVector<PointTarget> &targets,
                           bool gauges, QVector<TangentContact> *mutual = nullptr) {
    QVector<const SketchConstraint *> active;
    for (const SketchConstraint &c : sketch.geometricConstraints)
        if (wellFormed(sketch, c)) active.append(&c);
    QVector<Block> blocks;
    blocks.reserve(active.size() + targets.size());
    for (const SketchConstraint *c : active) {
        if (directFix(*c)) continue;
        Block block;
        if (c->type == ConstraintType::Pattern) {
            patternDependencies(system, *c, block.points);
            block.evaluate = [&system, c](QVector<double> &out) { patternEquations(system, *c, out); };
            blocks.append(std::move(block));
            continue;
        }
        system.dependencies(c->first, block.points);
        system.dependencies(c->second, block.points);
        system.dependencies(c->third, block.points);
        if (c->type == ConstraintType::Concentric) {
            block.points.clear();
            system.centerDependencies(c->first, block.points);
            system.centerDependencies(c->second, block.points);
        }
        const TangentContact contact = tangentContact(sketch, *c);
        if (contact.mutual) {
            if (mutual) mutual->append(contact);
            system.pointDependencies(contact.first, block.points);
            system.pointDependencies(contact.second, block.points);
        }
        int separationSide = 0;
        if (minimumCircularDimension(c->type) && c->value > 0.0) {
            QPointF p, q;
            CircularMeasure measure;
            // Durante una modifica da un'intersezione, mantieni il lato più
            // vicino anche durante le perturbazioni del Jacobiano. In caso
            // simmetrico le due direzioni altrimenti si annullano.
            if (circularExtremumPoints(system, *c, p, q, &measure) && measure.gap() <= 0.0
                && (measure.positive < 0.0 || measure.negative < 0.0))
                separationSide = measure.positive >= measure.negative ? 1 : -1;
        }
        block.evaluate = [&system, c, contact, separationSide](QVector<double> &out) {
            equations(system, *c, out, &contact, separationSide);
        };
        block.linearDerivatives=linearDerivatives(system,*c);
        blocks.append(std::move(block));
    }
    // I legami di origine non sono vincoli utente. Una stella di n−1
    // relazioni determina il supporto senza vincolare gli estremi liberi.
    // Analisi del rango, trascinamento e modifica quote usano gli stessi blocchi.
    for (const auto &group : sketch.supportGroups) {
        if (group.members.size() < 2) continue;
        const ConstraintRef first{group.kind, group.members.front(), -1};
        for (int i = 1; i < group.members.size(); ++i) {
            const ConstraintRef second{group.kind, group.members.at(i), -1};
            const auto relate = [&](ConstraintType type) {
                SketchConstraint c;
                c.type = type;
                c.first = first;
                c.second = second;
                if (!wellFormed(sketch, c)) return;
                Block block;
                if (type == ConstraintType::Concentric) {
                    system.centerDependencies(first, block.points);
                    system.centerDependencies(second, block.points);
                } else {
                    system.dependencies(first, block.points);
                    system.dependencies(second, block.points);
                }
                block.evaluate = [&system, type, first, second](QVector<double> &out) {
                    SketchConstraint link;
                    link.type = type;
                    link.first = first;
                    link.second = second;
                    equations(system, link, out);
                };
                block.linearDerivatives = linearDerivatives(system, c);
                blocks.append(std::move(block));
            };
            if (group.kind == 0) relate(ConstraintType::Collinear);
            else {
                relate(ConstraintType::Concentric);
                relate(ConstraintType::Equal);
            }
        }
    }
    for (int curve = 0; curve < sketch.curves.size(); ++curve) {
        Block block;
        implicitDependencies(system, curve, block.points);
        if (block.points.isEmpty()) continue;
        block.evaluate = [&system, curve](QVector<double> &out) { implicitEquations(system, curve, out); };
        blocks.append(std::move(block));
    }
    // La chiusura di una spline duplicata negli estremi resta un solo nodo,
    // anche quando una quota o il solver sposta uno dei due riferimenti.
    for(int curve=0;curve<sketch.curves.size();++curve){
        const auto &object=sketch.curves[curve];const int last=int(object.controlPoints.size())-1;
        if(object.tool!=DrawingTool::Spline||last<2||length(object.controlPoints.first()-object.controlPoints.last())>sketchConnectionTolerance())continue;
        const int firstPoint=system.curvePoint(curve,0),lastPoint=system.curvePoint(curve,last);
        Block join;join.points={firstPoint,lastPoint};join.evaluate=[&system,firstPoint,lastPoint](QVector<double> &out){const auto d=system.point(firstPoint)-system.point(lastPoint);out<<d.x()<<d.y();};blocks.append(join);
        const int base=system.handleBase(curve);
        const auto firstTangent=base>=0?system.point(base+1):QPointF(),lastTangent=base>=0?system.point(base+2*last):QPointF();
        const bool joinedTangent=std::abs(cross(firstTangent,lastTangent))<=1e-9*std::max({length(firstTangent),length(lastTangent),1e-9})&&dot(firstTangent,lastTangent)<=0;
        if(base>=0&&object.tangentLinked.value(0)&&object.tangentLinked.value(last)&&joinedTangent){
            const int firstOut=base+1,lastIn=base+2*last;
            Block tangent;tangent.points={firstOut,lastIn};tangent.evaluate=[&system,firstOut,lastIn](QVector<double> &out){const auto a=system.point(firstOut),b=system.point(lastIn);out<<cross(a,b)/std::max({length(a),length(b),1e-9});};blocks.append(tangent);
        }
    }
    // Una coppia di maniglie collegata definisce una sola tangente: i due
    // vettori restano collineari. Il verso opposto e' mantenuto dalla
    // manipolazione grafica; l'equazione lo conserva durante la soluzione di
    // quote e degli altri vincoli.
    for (int curve = 0; curve < sketch.curves.size(); ++curve) {
        const CurveObject &object = sketch.curves.at(curve);
        const int base = system.handleBase(curve);
        if (base < 0) continue;
        for (int point = 0; point < object.controlPoints.size(); ++point) {
            if (!object.tangentLinked.value(point)) continue;
            Block block;
            block.points << base + 2 * point << base + 2 * point + 1;
            block.evaluate = [&system, base, point](QVector<double> &out) {
                const QPointF in = system.point(base + 2 * point), away = system.point(base + 2 * point + 1);
                out << cross(in, away) / std::max({length(in), length(away), 1e-9});
            };
            blocks.append(std::move(block));
        }
    }
    for (const PointTarget &target : targets) {
        Block block;
        block.dragTarget = true;
        system.pointDependencies(target.point, block.points);
        if (block.points.isEmpty()) continue;
        const QPointF goal = target.position;
        const ConstraintRef point = target.point;
        block.evaluate = [&system, point, goal](QVector<double> &out) {
            const QPointF d = system.refPoint(point) - goal;
            out << d.x() << d.y();
        };
        block.linearDerivatives.resize(2);
        for(int axis=0;axis<2;++axis)pointDerivative(system,point,axis,1,block.linearDerivatives[axis]);
        blocks.append(std::move(block));
    }
    if (gauges) {
        // Le copie delle ripetizioni sono determinate dalla ripetizione: niente
        // "gauge" (fisserebbero anche la rotazione della loro sorgente o dello specchio).
        QSet<int> copies;
        for (const SketchConstraint *c : active)
            if (c->type == ConstraintType::Pattern)
                for (const ConstraintRef &r : c->pattern.copies)
                    if (r.kind == 1) copies.insert(r.element);
        for (int curve = 0; curve < sketch.curves.size(); ++curve) {
            const CurveObject &object = sketch.curves.at(curve);
            if (object.tool != DrawingTool::Circle || object.controlPoints.size() < 2 || copies.contains(curve)) continue;
            bool used = false;
            for (const SketchConstraint *c : active)
                used = used || (c->first == ConstraintRef{1, curve, 1}) || (c->second == ConstraintRef{1, curve, 1});
            if (used) continue;
            // L'angolo del punto del raggio attorno al centro resta quello attuale.
            const QPointF r0 = object.controlPoints.at(1) - object.controlPoints.at(0);
            const QPointF u = length(r0) > 0.0 ? r0 / length(r0) : QPointF(1.0, 0.0);
            Block block;
            block.points << system.curvePoint(curve, 0) << system.curvePoint(curve, 1);
            block.evaluate = [&system, curve, u](QVector<double> &out) {
                out << cross(u, system.point(system.curvePoint(curve, 1)) - system.point(system.curvePoint(curve, 0)));
            };
            blocks.append(std::move(block));
        }
        // Le maniglie delle spline che nessun vincolo usa restano dove sono:
        // non sono gradi di liberta' (come in SolidWorks, finche' non si vincolano).
        QSet<QPair<int, int>> usedHandles;  // (curva, indice della maniglia)
        for (const SketchConstraint *c : active) {
            for (const ConstraintRef &r : {c->first, c->second})
                if (r.kind == 1 && isHandlePoint(r.point)) usedHandles.insert({r.element, r.point - kHandlePoint});
            if (c->type == ConstraintType::Tangent) {
                const TangentContact contact = tangentContact(sketch, *c);
                if (!contact.found) continue;
                for (const ConstraintRef &r : {contact.first, contact.second})
                    if (r.kind == 1 && splineHandles(sketch.curves.at(r.element)))
                        usedHandles << QPair<int, int>{r.element, 2 * r.point} << QPair<int, int>{r.element, 2 * r.point + 1};
            }
        }
        // Un vincolo direzionale libera anche la maniglia opposta collegata:
        // fissarla come gauge impedirebbe di ruotare la tangente comune.
        const auto explicitlyUsed = usedHandles;
        for (const auto &h : explicitlyUsed)
            if (sketch.curves.at(h.first).tangentLinked.value(h.second / 2))
                usedHandles.insert({h.first, h.second ^ 1});
        for (int curve = 0; curve < sketch.curves.size(); ++curve) {
            const int base = system.handleBase(curve);
            if (base < 0 || copies.contains(curve)) continue;
            for (int h = 0; h < 2 * sketch.curves.at(curve).controlPoints.size(); ++h) {
                if (usedHandles.contains({curve, h})) continue;
                const QPointF current = system.point(base + h);
                Block block;
                block.points << base + h;
                block.evaluate = [&system, base, h, current](QVector<double> &out) {
                    const QPointF d = system.point(base + h) - current;
                    out << d.x() << d.y();
                };
                blocks.append(std::move(block));
            }
        }
    }
    for (Block &block : blocks) {
        std::sort(block.points.begin(), block.points.end());
        block.points.erase(std::unique(block.points.begin(), block.points.end()), block.points.end());
    }
    return blocks;
}

// Jacobiano (m x n, per righe) per differenze centrali, blocco per blocco.
QVector<double> jacobian(const QVector<Block> &blocks, QVector<double> &x, int m, double step,
                         const QVector<int> *columns = nullptr, int freeCount = 0) {
    const int n = columns ? freeCount : int(x.size());
    QVector<double> J(m * n, 0.0);
    int row = 0;
    QVector<double> base, plus, minus;
    for (const Block &block : blocks) {
        base.clear();
        block.evaluate(base);
        for (int point : block.points)
            for (int axis = 0; axis < 2; ++axis) {
                const int column = 2 * point + axis;
                const int targetColumn = columns ? columns->at(column) : column;
                if (targetColumn < 0) continue;
                const double saved = x[column];
                x[column] = saved + step;
                plus.clear();
                block.evaluate(plus);
                x[column] = saved - step;
                minus.clear();
                block.evaluate(minus);
                x[column] = saved;
                for (int k = 0; k < base.size(); ++k) J[(row + k) * n + targetColumn] = (plus.at(k) - minus.at(k)) / (2.0 * step);
            }
        row += base.size();
    }
    return J;
}

// Le colonne sono gia' ordinate nei blocchi. Si conservano solo le derivate
// non nulle: nessuna matrice globale m*n, nessun confronto fra righe disgiunte.
Kernel::ConstraintLinear::Rows sparseJacobian(const QVector<Block> &blocks, QVector<double> &x,
                                             int m, double step, const QVector<int> &columns) {
    Kernel::ConstraintLinear::Rows rows{std::size_t(m)};
    int row = 0;
    QVector<double> base, plus, minus;
    for (const Block &block : blocks) {
        base.clear(); block.evaluate(base);
        if(block.linearDerivatives.size()==std::size_t(base.size()) && !block.linearDerivatives.empty()) {
            for(std::size_t k=0;k<block.linearDerivatives.size();++k) {
                auto &output=rows[std::size_t(row)+k];
                output.reserve(block.linearDerivatives[k].size());
                for(const auto &entry:block.linearDerivatives[k]) {
                    const int mapped=columns.at(entry.column);
                    if(mapped>=0)output.push_back({mapped,entry.value});
                }
                std::sort(output.begin(),output.end(),[](const auto &a,const auto &b){return a.column<b.column;});
                // Compatta nella stessa memoria, con lo stesso ordine di somma.
                std::size_t count = 0;
                for (const auto &entry : output) {
                    if (count && output[count - 1].column == entry.column) output[count - 1].value += entry.value;
                    else output[count++] = entry;
                }
                output.resize(count);
                output.erase(std::remove_if(output.begin(), output.end(), [](const auto &entry) {
                    return entry.value == 0;
                }), output.end());
            }
            row+=base.size();continue;
        }
        // Prenota solo per blocchi locali piccoli. Una ripetizione puo'
        // invece avere molte colonne ma pochissimi coefficienti per riga.
        if (block.points.size() <= 8)
            for (int k = 0; k < base.size(); ++k)
                rows[std::size_t(row + k)].reserve(2 * block.points.size());
        for (int point : block.points)
            for (int axis = 0; axis < 2; ++axis) {
                const int column = 2 * point + axis, target = columns.at(column);
                if (target < 0) continue;
                const double saved = x[column];
                x[column] = saved + step; plus.clear(); block.evaluate(plus);
                x[column] = saved - step; minus.clear(); block.evaluate(minus);
                x[column] = saved;
                for (int k = 0; k < base.size(); ++k) {
                    const double value = (plus.at(k) - minus.at(k)) / (2.0 * step);
                    if (value != 0) rows[std::size_t(row+k)].push_back({target,value});
                }
            }
        row += base.size();
    }
    return rows;
}

}

bool dimensionPoints(const SketchObject &sketch, const SketchConstraint &c, QPointF &p, QPointF &q) {
    if(c.type==ConstraintType::Offset && validSketchOffset(sketch,c)) {
        // Freccia fra il punto medio della prima copia e la sua sorgente
        // piu' vicina; i giunti non spostano la quota sugli estremi tagliati.
        const auto r=c.offset.copies.first();
        if(r.kind==0) q=0.5*(sketch.segments[r.element].first+sketch.segments[r.element].second);
        else {
            const auto g=curveGeometry(sketch.curves[r.element]);
            if(g.empty()) return false;
            const auto v=g.front().curve->point(0.5*(g.front().range.lo+g.front().range.hi));q=QPointF(v.x(),v.y());
        }
        double best=std::numeric_limits<double>::infinity();
        for(const auto &source:c.offset.sources) {
            if(source.kind==0) {
                const auto &line=sketch.segments[source.element];
                const QPointF direction=line.second-line.first;
                const double squared=dot(direction,direction);
                const QPointF candidate=squared>0 ? line.first+direction*(dot(q-line.first,direction)/squared) : line.first;
                const double d=length(candidate-q);if(d<best){best=d;p=candidate;}
            } else for(const auto &g:curveGeometry(sketch.curves[source.element])) {
                const auto hit=Kernel::projectPoint(*g.curve,Kernel::Vec2(q.x(),q.y()),g.range);
                if(hit.distance<best){best=hit.distance;p=QPointF(hit.point.x(),hit.point.y());}
            }
        }
        return std::isfinite(best);
    }
    if (circularExtremumDimension(c.type))
        return wellFormed(sketch, c) && circularExtremumPoints(System(sketch), c, p, q);
    const bool axial = c.type == ConstraintType::AxisRadius || c.type == ConstraintType::AxisDiameter;
    const bool projected = c.type == ConstraintType::HorizontalDistance || c.type == ConstraintType::VerticalDistance;
    if ((c.type != ConstraintType::Distance && !axial && !projected) || !wellFormed(sketch, c)) return false;
    const System s(sketch);
    const Shape a = shapeOf(sketch, c.first), b = shapeOf(sketch, c.second);
    if (projected) {
        // I due punti veri: la quota si disegna lungo X o Y dello schizzo.
        if (b == Shape::None) {
            s.line(c.first, p, q);
        } else {
            p = s.refPoint(c.first);
            q = s.refPoint(c.second);
        }
        return true;
    }
    if (axial) {
        // Dal punto al piede sull'asse (raggio) o al suo simmetrico (diametro).
        QPointF l0, l1, p1;
        s.line(c.second, l0, l1);
        if (a == Shape::Line) s.line(c.first, p, p1);
        else p = s.refPoint(c.first);
        const QPointF d = l1 - l0;
        const double l2 = dot(d, d);
        const QPointF foot = l2 > 0.0 ? l0 + d * (dot(p - l0, d) / l2) : l0;
        q = c.type == ConstraintType::AxisRadius ? foot : 2.0 * foot - p;
        return true;
    }
    if (a == Shape::Point && b == Shape::Curve) {
        QPointF tangent;
        p = s.refPoint(c.first);
        return curveFoot(s.geometry(c.second.element), p, q, tangent);
    }
    const auto foot = [](const QPointF &x, const QPointF &l0, const QPointF &l1) {
        const QPointF d = l1 - l0;
        const double l2 = dot(d, d);
        return l2 > 0.0 ? l0 + d * (dot(x - l0, d) / l2) : l0;
    };
    if (b == Shape::None) {
        s.line(c.first, p, q);
    } else if (a == Shape::Point && b == Shape::Point) {
        p = s.refPoint(c.first);
        q = s.refPoint(c.second);
    } else if (a == Shape::Point && b == Shape::Line) {
        QPointF l0, l1;
        s.line(c.second, l0, l1);
        p = s.refPoint(c.first);
        q = foot(p, l0, l1);
    } else {
        QPointF l0, l1, m0, m1;
        s.line(c.first, l0, l1);
        s.line(c.second, m0, m1);
        p = m0;
        q = foot(m0, l0, l1);
    }
    return true;
}

bool constraintLines(const SketchObject &sketch, const SketchConstraint &c, QPointF &p0, QPointF &p1, QPointF &q0, QPointF &q1) {
    if (!wellFormed(sketch, c) || !directionReference(sketch, c.first) || !directionReference(sketch, c.second)) return false;
    const System s(sketch);
    return directionLines(s, c, p0, p1, q0, q1);
}

bool circleOf(const SketchObject &sketch, const ConstraintRef &ref, QPointF &center, double &radius) {
    if (shapeOf(sketch, ref) != Shape::Circle) return false;
    // Stessi due punti di System::circle, senza parametrizzare l'intero
    // schizzo per ogni singola quota radiale.
    const auto &points = sketch.curves.at(ref.element).controlPoints;
    center = points.at(0);
    radius = length(points.at(1) - center);
    return true;
}

SketchAnalysis analyzeSketch(const SketchObject &sketch) {
    if(std::any_of(sketch.geometricConstraints.begin(),sketch.geometricConstraints.end(),[](const auto &c){return c.type==ConstraintType::Offset;})) {
        SketchObject fixed=sketch;fixed.geometricConstraints.clear();
        for(const auto &c:sketch.geometricConstraints) {
            if(c.type!=ConstraintType::Offset) fixed.geometricConstraints.append(c);
            else if(validSketchOffset(sketch,c)) for(const auto &r:c.offset.copies)
                fixed.geometricConstraints.append(makeConstraint(fixed,ConstraintType::Fix,{r}));
        }
        return analyzeSketch(fixed);
    }
    SketchAnalysis analysis;
    analysis.segmentDefined.fill(false, sketch.segments.size());
    analysis.curveDefined.fill(false, sketch.curves.size());
    System system(sketch);
    const int n = system.values().size();
    analysis.variables = n;
    if (n == 0) return analysis;
    const double step = 1e-6 * sketchScale(system);
    // I riferimenti convertiti possono contenere migliaia di poli e sono
    // fissati per definizione. Espandere il loro Fix in altrettante righe e
    // applicare Gram-Schmidt a una matrice quadrata rendeva la conversione
    // apparentemente interminabile. Le coordinate fissate si marcano qui in
    // modo diretto e si escludono dal Jacobiano degli altri vincoli.
    QSet<int> fixedPoints;
    for (const SketchConstraint &constraint : sketch.geometricConstraints) {
        if (!directFix(constraint) || !wellFormed(sketch, constraint)) continue;
        for (const ConstraintRef &point : system.entityPoints(constraint.first)) {
            QVector<int> dependencies;
            system.pointDependencies(point, dependencies);
            for (int dependency : dependencies) fixedPoints.insert(dependency);
        }
    }
    for (const auto &link : sketch.linkedReferences) if (link)
        for (const auto &entity : link->entities) {
            QVector<int> points; system.dependencies(entity, points);
            for (int point : points) fixedPoints.insert(point);
        }
    for (const auto &division : sketch.divisions)
        for (int i : division.parts) {
            QVector<int> points;
            system.dependencies({division.kind, i, -1}, points);
            for (int point : points) fixedPoints.insert(point);
        }
    fixedPoints.unite(rigidCurvePoints(system, sketch));
    const QVector<Block> blocks = buildBlocks(system, sketch, {}, true);
    QVector<double> r;
    for (const Block &block : blocks) block.evaluate(r);
    const int m = r.size();
    QVector<double> &x = const_cast<QVector<double> &>(system.values());
    QVector<int> columns(n, -1);
    for (int k = 0; k < n; ++k)
        if (!fixedPoints.contains(k / 2)) columns[k] = k;
    // Non perturbare le coordinate fisse: azzerarle dopo le differenze
    // finite calcolava comunque migliaia di proiezioni su curve copiate.
    QVector<bool> determined(n, false);
    if(qEnvironmentVariableIntValue("FORGECAD_SOLVER_DENSE")==1) {
        QVector<double> J = jacobian(blocks, x, m, step, &columns, n);
        // Base ortonormale dello spazio delle righe (Gram-Schmidt modificato, due
        // passate): la sua dimensione e' il rango; una coordinata e' determinata se
        // il suo versore sta nello spazio delle righe (norma della sua proiezione 1).
        double largest = 0.0;
        for (double v : J) largest = std::max(largest, std::fabs(v));
        QVector<QVector<double>> basis;
        for (int i = 0; i < m; ++i) {
            QVector<double> v(n);
            for (int k = 0; k < n; ++k) v[k] = J[i * n + k];
            double original = 0.0;
            for (double c : v) original += c * c;
            original = std::sqrt(original);
            if (!(original > 1e-12 * std::max(largest, 1e-300))) continue;
            for (int pass = 0; pass < 2; ++pass)
                for (const QVector<double> &b : basis) {
                    double d = 0.0;
                    for (int k = 0; k < n; ++k) d += b[k] * v[k];
                    for (int k = 0; k < n; ++k) v[k] -= d * b[k];
                }
            double remaining = 0.0;
            for (double c : v) remaining += c * c;
            remaining = std::sqrt(remaining);
            if (remaining <= 1e-8 * original) continue;
            for (double &c : v) c /= remaining;
            basis.append(v);
        }
        analysis.rank = 2 * fixedPoints.size() + basis.size();
        analysis.degreesOfFreedom = n - analysis.rank;
        for (int point : fixedPoints) determined[2 * point] = determined[2 * point + 1] = true;
        for (int k = 0; k < n; ++k) {
            double projection = 0.0;
            for (const QVector<double> &b : basis) projection += b[k] * b[k];
            determined[k] = determined[k] || projection >= 1.0 - 1e-6;
        }
    } else {
        const auto rows=sparseJacobian(blocks,x,m,step,columns);
        const auto space=Kernel::ConstraintLinear::rowSpace(rows,n);
        analysis.rank=2*fixedPoints.size()+space.rank;
        analysis.degreesOfFreedom=n-analysis.rank;
        for(int k=0;k<n;++k)determined[k]=fixedPoints.contains(k/2)||space.projection[k]>=1.0-1e-6;
    }
    const auto pointDefined = [&](int index) { return determined[2 * index] && determined[2 * index + 1]; };
    for (int i = 0; i < sketch.segments.size(); ++i)
        analysis.segmentDefined[i] = pointDefined(system.pointIndex({0, i, 0})) && pointDefined(system.pointIndex({0, i, 1}));
    for (int c = 0; c < sketch.curves.size(); ++c) {
        bool all = !sketch.curves.at(c).controlPoints.isEmpty();
        for (int k = 0; k < sketch.curves.at(c).controlPoints.size(); ++k) all = all && pointDefined(system.curvePoint(c, k));
        if (system.handleBase(c) >= 0)
            for (int h = 0; h < 2 * sketch.curves.at(c).controlPoints.size(); ++h) all = all && pointDefined(system.handleBase(c) + h);
        analysis.curveDefined[c] = all;
    }
    return analysis;
}

// Due tangenti a un arco dagli estremi vincolati. Se un estremo giace
// sulla retta tangente, il vincolo distanza-centro meno raggio ha una
// radice doppia. Può essere già sotto il residuo d'arresto con un errore
// angolare ancora visibile. Provare l'intersezione delle due normali,
// senza aggiungere coincidenze o cambiare le equazioni del sistema.
static bool refineArcTangencies(const SketchObject &sketch, System &system, const QSet<int> &fixed,
                                const QVector<Block> &blocks, double tolerance) {
    bool changed = false;
    QMap<int, QVector<ConstraintRef>> tangents;
    for (const auto &c : sketch.geometricConstraints) {
        if (c.type != ConstraintType::Tangent || !wellFormed(sketch, c)) continue;
        const auto &arc = c.first.kind == 1 ? c.first : c.second;
        const auto &line = c.first.kind == 1 ? c.second : c.first;
        if (arc.kind == 1 && arc.point == -1 && line.kind == 0 && line.point == -1
            && sketch.curves.at(arc.element).tool == DrawingTool::Arc)
            tangents[arc.element].append(line);
    }
    for (auto it = tangents.cbegin(); it != tangents.cend(); ++it) {
        const int arc = it.key();
        const int index = system.curvePoint(arc, 0);
        if (it->size() != 2 || fixed.contains(index) || sketch.curves[arc].controlPoints.size() != 3) continue;
        bool locked[2]{};
        bool protectedArc = false;
        for (const auto &c : sketch.geometricConstraints) {
            if (!refersTo(c, 1, arc)) continue;
            const bool first = c.first.kind == 1 && c.first.element == arc;
            const auto &p = first ? c.first : c.second;
            const auto &other = first ? c.second : c.first;
            if (c.type == ConstraintType::Coincident && (p.point == 1 || p.point == 2))
                locked[p.point - 1] |= wellFormed(sketch, c) && fixed.contains(system.pointIndex(other));
            else if (c.type != ConstraintType::Tangent && !(c.type == ConstraintType::PointOnCurve && p.point == 0))
                protectedArc = true;
        }
        if (protectedArc || !locked[0] || !locked[1]) continue;
        const QPointF ends[2]{system.point(system.curvePoint(arc, 1)), system.point(system.curvePoint(arc, 2))};
        const QPointF old = system.point(index);
        const double radius = length(old - ends[0]);
        if (!(radius > tolerance)) continue;
        QPointF direction[2];
        bool seen[2]{};
        for (const auto &line : *it) {
            QPointF a, b;
            system.line(line, a, b);
            const double size = length(b - a);
            if (!(size > tolerance)) continue;
            const QPointF d = (b - a) / size;
            const double gap = std::abs(std::abs(cross(old - a, d)) - radius);
            // Chiedere che l'incidenza sia già più precisa del residuo
            // della tangenza. Un contatto interno distinto resta libero.
            const bool first = std::abs(cross(ends[0] - a, d)) < gap;
            const bool second = std::abs(cross(ends[1] - a, d)) < gap;
            if (first == second || !(gap <= tolerance)) continue;
            const int end = second ? 1 : 0;
            direction[end] = d;
            seen[end] = true;
        }
        if (!seen[0] || !seen[1]) continue;
        const double det = cross(direction[0], direction[1]);
        if (det == 0.) continue;
        const auto &u = direction[0];
        const QPointF center = ends[0] + QPointF(-u.y(), u.x()) * (dot(ends[1] - ends[0], direction[1]) / det);
        // Il piede può scostarsi di sqrt((R+tol)^2 - R^2) dal contatto.
        // Escludere intersezioni lontane fra normali quasi parallele.
        if (!(length(center - old) <= std::sqrt(tolerance * (2 * radius + tolerance))) ||
            !(std::abs(length(center - ends[0]) - length(center - ends[1])) <= tolerance)) continue;
        const auto error = [&] {
            QVector<double> values;
            for (const auto &block : blocks) if (block.points.contains(index)) block.evaluate(values);
            double res = 0.;
            for (double v : values) {
                if (!std::isfinite(v)) return std::numeric_limits<double>::infinity();
                res = std::max(res, std::abs(v));
            }
            return res;
        };
        auto &x = system.values();
        const double before = error();
        x[2 * index] = center.x(); x[2 * index + 1] = center.y();
        if (error() < before) changed = true;
        else {
            x[2 * index] = old.x(); x[2 * index + 1] = old.y();
        }
    }
    return changed;
}

static SolveResult solveSketchGeometry(SketchObject &sketch, const QVector<PointTarget> &targets) {
    SolveResult result;
    const auto nonFinite = [&] {
        result.ok = false;
        result.residual = std::numeric_limits<double>::infinity();
        result.error = QStringLiteral("Lo schizzo contiene valori numerici non finiti o il calcolo non e' rappresentabile.");
        return result;
    };
    if (!finiteSketchNumbers(sketch)) return nonFinite();
    for (const auto &target : targets)
        if (!std::isfinite(target.position.x()) || !std::isfinite(target.position.y())) return nonFinite();
    for (int i = 0; i < sketch.curves.size(); ++i) {
        const auto &curve = sketch.curves.at(i);
        if (curve.tool != DrawingTool::Converted || curve.degree != 0 || curve.referenceCurve) continue;
        result.ok = false;
        result.error = QStringLiteral("Il riferimento esatto dello schizzo deve essere rigenerato dalla sorgente.");
        result.diagnosticRefs = {{1, i, -1}};
        result.diagnosticContext = QStringLiteral("Ultima geometria disponibile del riferimento convertito.");
        return result;
    }
    for (const auto &link : sketch.linkedReferences) if (!link || !link->error.isEmpty()) {
        SolveResult result; result.ok = false;
        result.error = link ? link->error : QStringLiteral("Riferimento associativo mancante.");
        if (link) {
            result.diagnosticRefs = link->entities;
            result.diagnosticContext = link->sourceLabel.isEmpty()
                ? QStringLiteral("Ultima geometria disponibile del riferimento associativo.")
                : QStringLiteral("Ultima geometria disponibile del riferimento %1.").arg(link->sourceLabel);
        }
        return result;
    }
    for (const auto &constraint : sketch.geometricConstraints)
        if (constraint.type==ConstraintType::Pierce && !wellFormed(sketch,constraint)) {
            SolveResult result; result.ok=false;
            result.error=constraint.pierce && !constraint.pierce->error.isEmpty() ? constraint.pierce->error
                : QStringLiteral("Il vincolo Pierce non ha un riferimento di superficie valido.");
            result.diagnosticRefs = {constraint.first};
            result.diagnosticContext = constraint.pierce && !constraint.pierce->name.isEmpty()
                ? QStringLiteral("Punto dello schizzo vincolato da Pierce a %1.").arg(constraint.pierce->name)
                : QStringLiteral("Punto dello schizzo del vincolo Pierce.");
            return result;
        }
    if(std::any_of(sketch.geometricConstraints.begin(),sketch.geometricConstraints.end(),[](const auto &c){return c.type==ConstraintType::Offset;})) {
        SketchObject work=sketch;
        SolveResult result;
        for(int pass=0;pass<8;++pass) {
            const QString error=refreshSketchOffsets(work);
            if(!error.isEmpty()){result.ok=false;result.error=error;return result;}
            auto constraints=work.geometricConstraints;
            work.geometricConstraints.clear();
            for(const auto &c:constraints) if(c.type!=ConstraintType::Offset) work.geometricConstraints.append(c);
            const int ordinary=work.geometricConstraints.size();
            for(const auto &c:constraints) if(c.type==ConstraintType::Offset)
                for(const auto &r:c.offset.copies) work.geometricConstraints.append(makeConstraint(work,ConstraintType::Fix,{r}));
            result=solveSketchGeometry(work,targets);
            if (!result.ok && pass == 0 && targets.isEmpty()) {
                // Dopo lo spostamento di una sorgente associativa le copie
                // rigide descrivono ancora il profilo precedente. Ricavare
                // una stima delle sole sorgenti prima di rifare l'offset.
                SketchObject seed = work;
                const auto usesCopy = [&](const SketchConstraint &constraint) {
                    for (const auto &offset : constraints) if (offset.type == ConstraintType::Offset)
                        for (const auto &copy : offset.offset.copies)
                            if (refersTo(constraint, copy.kind, copy.element)) return true;
                    return false;
                };
                seed.geometricConstraints.clear();
                for (const auto &constraint : work.geometricConstraints)
                    if (!usesCopy(constraint)) seed.geometricConstraints.append(constraint);
                if (!solveSketchGeometry(seed, {}).ok) return result;
                seed.geometricConstraints = constraints;
                work = std::move(seed);
                continue; // Soltanto un passo completo può accettare il risultato.
            }
            if(!result.ok) return result;
            int at=0;
            for(auto &c:constraints) if(c.type!=ConstraintType::Offset && at<ordinary) c=work.geometricConstraints[at++];
            work.geometricConstraints=constraints;
            SketchObject updated=work;
            const auto refreshed=refreshSketchOffsets(updated);
            if(!refreshed.isEmpty()){result.ok=false;result.error=refreshed;return result;}
            bool changed=false;
            for(const auto &c:constraints) if(c.type==ConstraintType::Offset) for(const auto &r:c.offset.copies) {
                if(r.kind==0) changed=changed || work.segments[r.element].first!=updated.segments[r.element].first
                    || work.segments[r.element].second!=updated.segments[r.element].second;
                else changed=changed || work.curves[r.element].controlPoints!=updated.curves[r.element].controlPoints
                    || work.curves[r.element].knots!=updated.curves[r.element].knots;
            }
            if(!changed){sketch=work;return result;}
            work=updated;
        }
        result.ok=false;result.error=QStringLiteral("I vincoli collegati all'offset non convergono.");return result;
    }
    System system(sketch);
    if (system.values().isEmpty()) return result;
    const double scale = sketchScale(system);
    const double tolerance = 1e-13 * scale, step = 1e-6 * scale;
    if (!std::isfinite(scale) || !std::isfinite(step)) return nonFinite();
    QVector<double> &x = system.values();
    if (!finiteNumbers(x)) return nonFinite();
    const QVector<double> original = x;
    const auto conflict = [&] {
        result.ok = false;
        result.error = QStringLiteral("I vincoli non si possono soddisfare insieme (sono in conflitto).");
        return result;
    };
    // I Fix determinano direttamente le coordinate: non sono migliaia di
    // equazioni da fattorizzare quando si aggiunge una sola linea. Prima i
    // punti, poi gli scarti delle maniglie rispetto ai punti gia' fissati.
    QSet<int> fixed;
    for (bool handles : {false, true}) {
        for (const SketchConstraint &constraint : sketch.geometricConstraints) {
            if (!directFix(constraint) || !wellFormed(sketch, constraint)) continue;
            const auto points = system.entityPoints(constraint.first);
            for (int k = 0; k < points.size() && k < constraint.positions.size(); ++k) {
                const ConstraintRef &ref = points.at(k);
                if (isHandlePoint(ref.point) != handles) continue;
                const int point = handles ? system.handleIndex(ref) : system.pointIndex(ref);
                if (point < 0) continue;
                QPointF goal = constraint.positions.at(k);
                if (handles) goal -= system.point(system.curvePoint(ref.element, (ref.point - kHandlePoint) / 2));
                if (fixed.contains(point) && length(system.point(point) - goal) > 1e-9 * scale) {
                    result.diagnosticRefs = {ref};
                    result.diagnosticContext = QStringLiteral("Due vincoli Fissa prescrivono posizioni diverse per lo stesso punto.");
                    return conflict();
                }
                x[2 * point] = goal.x(); x[2 * point + 1] = goal.y();
                fixed.insert(point);
            }
        }
    }
    if (!finiteNumbers(x)) return nonFinite();
    // Le cache associative sono dati della sorgente: nessuna incognita libera
    // e nessuna equazione Fix salvata nel documento.
    for (const auto &link : sketch.linkedReferences) if (link)
        for (const auto &entity : link->entities) {
            QVector<int> points; system.dependencies(entity, points);
            for (int point : points) fixed.insert(point);
        }
    // I tratti divisi seguono la sorgente anche quando un altro elemento
    // è vincolato a un punto di taglio.
    for (const auto &division : sketch.divisions)
        for (int i : division.parts) {
            QVector<int> points;
            system.dependencies({division.kind, i, -1}, points);
            for (int point : points) fixed.insert(point);
        }
    // Le curve derivate restano nella posizione attuale (rigide).
    QSet<int> rigid;
    for (int point : rigidCurvePoints(system, sketch))
        if (!fixed.contains(point)) { fixed.insert(point); rigid.insert(point); }
    QVector<int> freeColumns, columnMap(x.size(), -1);
    for (int k = 0; k < x.size(); ++k)
        if (!fixed.contains(k / 2)) { columnMap[k] = int(freeColumns.size()); freeColumns.append(k); }
    const int n = int(freeColumns.size());
    QVector<Block> blocks;
    QVector<TangentContact> mutual;
    auto all = buildBlocks(system, sketch, targets, false, &mutual);
    blocks.reserve(all.size());
    for (Block &block : all) {
        bool variable = false, touchesRigid = false;
        for (int point : block.points) {
            variable = variable || !fixed.contains(point);
            touchesRigid = touchesRigid || rigid.contains(point);
        }
        if (variable) blocks.append(std::move(block));
        // Un vincolo tra curve rigide non si puo' correggere muovendo altro:
        // resta com'e' (non soddisfatto lo mostra la finestra Vincoli) e non
        // impedisce di modificare il resto dello schizzo.
        else if (touchesRigid && !block.dragTarget) continue;
        else {
            QVector<double> values; block.evaluate(values);
            for (double value : values) {
                if (!std::isfinite(value)) return nonFinite();
                if (std::fabs(value) > 1e-9 * scale) return conflict();
            }
        }
    }
    const auto residuals = [&](QVector<double> &r) {
        r.clear();
        for (const Block &block : blocks) block.evaluate(r);
    };
    const auto norm = [](const QVector<double> &r) {
        double worst = 0.0;
        for (double v : r) {
            if (!std::isfinite(v)) return std::numeric_limits<double>::infinity();
            worst = std::max(worst, std::fabs(v));
        }
        return worst;
    };
    QVector<double> r;
    residuals(r);
    // Se basta riportare gli estremi liberi degli archi sul punto di
    // tangenza già determinato, evitare un passo globale su profili con
    // gradi di libertà residui. Accettare solo dopo la verifica completa.
    if (!mutual.isEmpty() && targets.isEmpty() && norm(r) > tolerance) {
        const auto before = x;
        bool moved = false;
        for (const auto &contact : std::as_const(mutual)) {
            const bool lineFirst = contact.first.kind == 0;
            const auto &arc = lineFirst ? contact.second : contact.first;
            const int index = system.pointIndex(arc);
            if (fixed.contains(index)) continue;
            const auto p = system.refPoint(lineFirst ? contact.first : contact.second);
            const double radius = length(p - system.point(system.curvePoint(arc.element, 0)));
            if (length(p - system.point(index)) > std::sqrt(tolerance * (2 * radius + tolerance))) continue;
            x[2 * index] = p.x();
            x[2 * index + 1] = p.y();
            moved = true;
        }
        if (moved) {
            QVector<double> trial;
            residuals(trial);
            if (norm(trial) <= tolerance) r = std::move(trial);
            else x = before;
        }
    }
    const int m = r.size();
    for (int iteration = 0; iteration < 100; ++iteration) {
        result.iterations = iteration;
        const double current = norm(r);
        if (!std::isfinite(current)) return nonFinite();
        if (current <= tolerance) {
            result.residual = current;
            break;
        }
        QVector<double> dx(n, 0.0);
        if (qEnvironmentVariableIntValue("FORGECAD_SOLVER_DENSE") == 1) {
            const QVector<double> J = jacobian(blocks, x, m, step, &columnMap, n);
            if (!finiteNumbers(J)) return nonFinite();
            // Passo di norma minima: dx = -J^T (J J^T + mu I)^-1 r.
            QVector<double> A(m * m, 0.0);
            double trace = 0.0;
            for (int i = 0; i < m; ++i)
                for (int j = i; j < m; ++j) {
                    double sum = 0.0;
                    for (int k = 0; k < n; ++k) sum += J[i * n + k] * J[j * n + k];
                    A[i * m + j] = A[j * m + i] = sum;
                    if (i == j) trace += sum;
                }
            if (!finiteNumbers(A) || !std::isfinite(trace)) return nonFinite();
            const double mu = 1e-12 * std::max(trace / std::max(m, 1), 1e-300);
            for (int i = 0; i < m; ++i) A[i * m + i] += mu;
            // Cholesky (A e' simmetrica definita positiva grazie a mu).
            QVector<double> L(m * m, 0.0);
            bool factored = true;
            for (int i = 0; i < m && factored; ++i)
                for (int j = 0; j <= i; ++j) {
                    double sum = A[i * m + j];
                    for (int k = 0; k < j; ++k) sum -= L[i * m + k] * L[j * m + k];
                    if (i == j) {
                        if (!(sum > 0.0)) {
                            factored = false;
                            break;
                        }
                        L[i * m + i] = std::sqrt(sum);
                    } else {
                        L[i * m + j] = sum / L[j * m + j];
                    }
                }
            if (!factored) break;
            QVector<double> y(m), z(m);
            for (int i = 0; i < m; ++i) {
                double sum = r[i];
                for (int k = 0; k < i; ++k) sum -= L[i * m + k] * y[k];
                y[i] = sum / L[i * m + i];
            }
            for (int i = m - 1; i >= 0; --i) {
                double sum = y[i];
                for (int k = i + 1; k < m; ++k) sum -= L[k * m + i] * z[k];
                z[i] = sum / L[i * m + i];
            }
            for (int k = 0; k < n; ++k) {
                double sum = 0.0;
                for (int i = 0; i < m; ++i) sum += J[i * n + k] * z[i];
                dx[k] = -sum;
            }
        } else {
            const auto rows = sparseJacobian(blocks, x, m, step, columnMap);
            for (const auto &row : rows) for (const auto &entry : row)
                if (!std::isfinite(entry.value)) return nonFinite();
            std::vector<double> delta;
            if (!Kernel::ConstraintLinear::minimumNormStep(rows, r.constData(), n, delta)) break;
            std::copy(delta.begin(), delta.end(), dx.begin());
        }
        if (!finiteNumbers(dx)) return nonFinite();
        // Ricerca lineare: il passo si dimezza finche' lo scarto non scende.
        const QVector<double> before = x;
        double lambda = 1.0;
        bool improved = false;
        QVector<double> trial;
        for (int attempt = 0; attempt < 12; ++attempt) {
            for (int k = 0; k < n; ++k) x[freeColumns[k]] = before[freeColumns[k]] + lambda * dx[k];
            if (!finiteNumbers(x)) return nonFinite();
            residuals(trial);
            if (!finiteNumbers(trial)) return nonFinite();
            if (norm(trial) < current) {
                improved = true;
                break;
            }
            lambda *= 0.5;
        }
        if (!improved) {
            x = before;
            break;
        }
        r = trial;
        result.residual = norm(r);
    }
    if (targets.isEmpty() && norm(r) <= tolerance &&
        refineArcTangencies(sketch, system, fixed, blocks, tolerance)) residuals(r);
    result.residual = norm(r);
    if (!std::isfinite(result.residual) || !finiteNumbers(x)) return nonFinite();
    if (result.residual > 1e-9 * scale) {
        x = original;
        result.ok = false;
        result.error = QStringLiteral("I vincoli non si possono soddisfare insieme (sono in conflitto).");
        return result;
    }
    SketchObject solved = sketch;
    // I punti nuovi nello schizzo; le maniglie delle spline con i loro scarti.
    for (int i = 0; i < solved.segments.size(); ++i) {
        const int base = system.pointIndex({0, i, 0});
        solved.segments[i].first = system.point(base);
        solved.segments[i].second = system.point(base + 1);
    }
    for (int curve = 0; curve < solved.curves.size(); ++curve) {
        CurveObject &object = solved.curves[curve];
        const int handles = system.handleBase(curve);
        for (int k = 0; k < object.controlPoints.size(); ++k) {
            const QPointF moved = system.point(system.curvePoint(curve, k));
            if (handles >= 0) {
                object.tangentHandles[k].first = moved + system.point(handles + 2 * k);
                object.tangentHandles[k].second = moved + system.point(handles + 2 * k + 1);
            } else if (k < object.tangentHandles.size()) {
                const QPointF delta = moved - object.controlPoints.at(k);
                object.tangentHandles[k].first += delta;
                object.tangentHandles[k].second += delta;
            }
            object.controlPoints[k] = moved;
        }
    }
    // I parametri liberi delle ripetizioni (passo, angolo) dove li ha portati il risolutore.
    for (int i = 0; i < solved.geometricConstraints.size(); ++i) {
        const int base = system.patternBase(i);
        if (base < 0) continue;
        SketchPatternData &p = solved.geometricConstraints[i].pattern;
        const QPointF value = system.point(base);
        if (!p.dimensioned && p.kind == 0) p.spacing = value.x();
        if (!p.dimensioned && p.kind == 1) p.angle = value.x();
        if (!p.dimensioned2 && p.kind == 0) p.spacing2 = value.y();
    }
    if (!finiteSketchNumbers(solved)) return nonFinite();
    for (const auto &object : solved.curves) {
        if (object.tool != DrawingTool::EllipseExtremes) continue;
        QPointF center, axisA, axisB;
        if (!ellipseAxes(object, center, axisA, axisB)) {
            result.ok = false;
            result.error = QStringLiteral("L'ellisse per estremi risulta degenere o supera la precisione del documento.");
            return result;
        }
    }
    sketch = std::move(solved);
    return result;
}

SolveResult solveSketch(SketchObject &sketch, const QVector<PointTarget> &targets) {
    if (!sketch.supportGroups.isEmpty() && !validSketchSupportGroups(sketch)) {
        SolveResult error;
        error.ok = false;
        error.error = QStringLiteral("Legame non valido fra tratti dello schizzo o più quote di raggio o diametro sullo stesso cerchio.");
        return error;
    }
    if (sketch.divisions.isEmpty()) return solveSketchGeometry(sketch, targets);
    SketchObject work = sketch;
    SolveResult result;
    result.error = refreshSketchDivisions(work);
    if (!result.error.isEmpty()) { result.ok = false; return result; }
    // Una quota può spostare la sorgente. Al passaggio successivo anche
    // gli elementi vincolati ai tagli seguono le nuove posizioni.
    for (int pass = 0; pass < 8; ++pass) {
        result = solveSketchGeometry(work, targets);
        if (!result.ok) return result;
        bool changed = false;
        result.error = refreshSketchDivisions(work, &changed);
        if (!result.error.isEmpty()) { result.ok = false; return result; }
        if (!changed) {
            sketch = std::move(work);
            return result;
        }
    }
    result.ok = false;
    result.error = QStringLiteral("I vincoli collegati alla divisione non convergono.");
    return result;
}

void migrateLegacyConstraints(SketchObject &sketch) {
    for (int i = 0; i < sketch.segments.size(); ++i) {
        const int code = sketch.constraints.value(i, -1);
        if (code == 1 || code == 2) {
            SketchConstraint c;
            c.type = code == 1 ? ConstraintType::Horizontal : ConstraintType::Vertical;
            c.first = {0, i, -1};
            sketch.geometricConstraints.append(c);
        }
        if (sketch.segmentLengths.value(i, 0.0) > 0.0) {
            SketchConstraint c;
            c.type = ConstraintType::Distance;
            c.first = {0, i, -1};
            c.value = sketch.segmentLengths.at(i);
            sketch.geometricConstraints.append(c);
        }
        if (sketch.segmentAngles.value(i, -1.0) >= 0.0 && code != 1 && code != 2) {
            SketchConstraint c;
            c.type = ConstraintType::Angle;
            c.first = {0, i, -1};
            c.second = {2, 1, -1};
            c.value = -sketch.segmentAngles.at(i);  // dall'asse X al segmento
            c.value = currentMeasure(sketch, c);
            sketch.geometricConstraints.append(c);
        }
    }
    for (const CoincidentConstraint &old : sketch.coincidentConstraints) {
        SketchConstraint c;
        c.type = ConstraintType::Coincident;
        c.first = {old.firstKind, old.firstElement, old.firstPoint};
        c.second = {old.secondKind, old.secondElement, old.secondPoint};
        sketch.geometricConstraints.append(c);
    }
    sketch.coincidentConstraints.clear();
    for (int i = 0; i < sketch.segments.size(); ++i) {
        if (i < sketch.constraints.size()) sketch.constraints[i] = -1;
        if (i < sketch.segmentLengths.size()) sketch.segmentLengths[i] = 0.0;
        if (i < sketch.segmentAngles.size()) sketch.segmentAngles[i] = -1.0;
    }
    // Via i vincoli non validi e quelli ripetuti.
    QVector<SketchConstraint> kept;
    for (const SketchConstraint &c : sketch.geometricConstraints) {
        if (!wellFormed(sketch, c) && !(c.type==ConstraintType::Pierce && shapeOf(sketch,c.first)==Shape::Point)) continue;
        bool duplicate = false;
        for (const SketchConstraint &k : kept)
            duplicate = duplicate || (k.type == c.type && ((k.first == c.first && k.second == c.second) || (k.first == c.second && k.second == c.first))
                && (c.type!=ConstraintType::Pierce || (c.pierce && k.pierce && c.pierce->surface.featureId==k.pierce->surface.featureId
                    && c.pierce->surface.point.subshape==k.pierce->surface.point.subshape)));
        if (!duplicate) kept.append(c);
    }
    sketch.geometricConstraints = kept;
}

void remapConstraints(SketchObject &sketch, const QVector<int> &segmentMap, const QVector<int> &curveMap) {
    const auto remap = [&](ConstraintRef &ref) {
        if (ref.kind == 0 && !segmentMap.isEmpty()) {
            if (ref.element < 0 || ref.element >= segmentMap.size() || segmentMap.at(ref.element) < 0) return false;
            ref.element = segmentMap.at(ref.element);
        } else if (ref.kind == 1 && !curveMap.isEmpty()) {
            if (ref.element < 0 || ref.element >= curveMap.size() || curveMap.at(ref.element) < 0) return false;
            ref.element = curveMap.at(ref.element);
        }
        return true;
    };
    QVector<SketchConstraint> kept;
    for (SketchConstraint c : sketch.geometricConstraints) {
        if(c.type==ConstraintType::Offset) {
            bool valid=true;
            for(auto &r:c.offset.sources) valid=remap(r) && valid;
            for(auto &r:c.offset.copies) valid=remap(r) && valid;
            if(!valid) continue;
            c.first=c.offset.sources.first();c.second=c.offset.copies.first();
            kept.append(c);continue;
        }
        if (c.type == ConstraintType::Pattern) {
            // Senza una sorgente o un riferimento la ripetizione sparisce (le
            // copie restano entita' libere); una copia eliminata esce dalla ripetizione.
            SketchPatternData &p = c.pattern;
            bool valid = true;
            for (ConstraintRef &r : p.sources) valid = valid && remap(r);
            for (ConstraintRef *r : {&p.direction, &p.direction2, &p.axis, &p.center})
                if (r->kind >= 0 && r->kind != 2) valid = valid && remap(*r);
            if (!valid) continue;
            for (ConstraintRef &r : p.copies)
                if (r.kind >= 0 && !remap(r)) r = ConstraintRef();
            c.first = p.sources.first();
            kept.append(c);
            continue;
        }
        if (!remap(c.first)) continue;
        if (c.second.kind >= 0 && !remap(c.second)) continue;
        if (c.third.kind >= 0 && !remap(c.third)) continue;
        kept.append(c);
    }
    sketch.geometricConstraints = kept;
    QVector<std::shared_ptr<const SketchLinkedReference>> links;
    for (const auto &link : sketch.linkedReferences) if (link) {
        auto data = std::make_shared<SketchLinkedReference>(*link);
        QVector<ConstraintRef> entities;
        QVector<int> positions;
        for (int i = 0; i < data->entities.size(); ++i) {
            auto entity = data->entities[i];
            if (remap(entity)) { entities.append(entity); positions.append(i); }
        }
        SketchSectionSelection::retain(*data, positions);
        if (!entities.isEmpty()) { data->entities = entities; links.append(data); }
    }
    sketch.linkedReferences = links;
    if (links.isEmpty()) sketch.referenceError.clear();
}

}

#include "fk_cap_offset.h"
#include "fk_intersect.h"
#include "fk_bezier_range.h"
#include "fk_precision.h"
#include "fk_sketch_projection.h"

#include "fk_curve_surface.h"
#include "fk_nurbs.h"
#include "fk_transform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <stdexcept>

#include "fk_cancel.h"
#include "fk_bernstein.h"
#include "fk_bspline.h"
#include "fk_curve_algo.h"
#include "fk_surface_algo.h"
#include "fk_surface_curve_bounds.h"

namespace ForgeCad::Kernel {

// --- Box ---------------------------------------------------------------------

void Box::add(const Vec3 &p) {
    for (int i = 0; i < 3; ++i) {
        lo[i] = std::min(lo[i], p[i]);
        hi[i] = std::max(hi[i], p[i]);
    }
}

void Box::add(const Box &other) {
    if (other.isEmpty()) return;
    add(other.lo);
    add(other.hi);
}

Box Box::padded(double margin) const {
    if (isEmpty()) return *this;
    Box result = *this;
    for (int i = 0; i < 3; ++i) {
        result.lo[i] -= margin;
        result.hi[i] += margin;
    }
    return result;
}

bool Box::overlaps(const Box &other) const {
    if (isEmpty() || other.isEmpty()) return false;
    for (int i = 0; i < 3; ++i)
        if (lo[i] > other.hi[i] || other.lo[i] > hi[i]) return false;
    return true;
}

Box curveBox(const Curve<3> &curve, const Interval &range) {
    Box box;
    switch (curve.type()) {
    case CurveType::Line:
        box.add(curve.point(range.lo));
        box.add(curve.point(range.hi));
        return box;
    case CurveType::Circle: {
        const auto &c = static_cast<const Circle<3> &>(curve);
        return Box{c.center(), c.center()}.padded(c.radius());
    }
    case CurveType::Ellipse: {
        const auto &e = static_cast<const Ellipse<3> &>(curve);
        return Box{e.center(), e.center()}.padded(std::max(e.xRadius(), e.yRadius()));
    }
    case CurveType::BSpline: {
        const auto &spline=static_cast<const BSplineCurve<3> &>(curve);const auto domain=spline.domain();
        if(range.lo==range.hi){box.add(spline.point(range.lo));return box;}
        if(range.lo>=domain.lo&&range.hi<=domain.hi&&(range.lo>domain.lo||range.hi<domain.hi)) {
            detail::visitBezierRange(spline, range, [&](const auto &piece) {
                for (const auto &pole : piece.poles()) box.add(pole);
            });
        } else for(const auto &pole:spline.poles())box.add(pole);
        return box;
    }
    case CurveType::Trimmed:
        return curveBox(*static_cast<const TrimmedCurve<3> &>(curve).basis(), range);
    case CurveType::Transformed: {
        const auto &t = static_cast<const TransformedCurve &>(curve);
        const Box base = curveBox(*t.basis(), range);
        for (int corner = 0; corner < 8; ++corner)
            box.add(t.transform().applyToPoint(Vec3(corner & 1 ? base.hi.x() : base.lo.x(), corner & 2 ? base.hi.y() : base.lo.y(),
                                                    corner & 4 ? base.hi.z() : base.lo.z())));
        return box;
    }
    default:
        for (int i = 0; i <= 64; ++i) box.add(curve.point(range.lo + range.length() * i / 64.0));
        return box.padded(0.05 * box.diagonal());
    }
}

// --- Radici di n . C(t) = offset ----------------------------------------------

namespace {

// Fuori dall'inviluppo dei coefficienti non ci sono radici o quasi-contatti.
bool outsideBernsteinHull(const std::vector<double> &coefficients, double valueTolerance) {
    if (coefficients.empty()) return false;
    const auto bounds = std::minmax_element(coefficients.begin(), coefficients.end());
    const double magnitude = std::max(std::fabs(*bounds.first), std::fabs(*bounds.second));
    const double margin = std::max(valueTolerance, 64 * std::numeric_limits<double>::epsilon() * magnitude);
    return *bounds.first > margin || *bounds.second < -margin;
}

// Radici del polinomio piu' i punti in cui tocca lo zero senza attraversarlo
// (tangenze: radici doppie che l'isolamento per cambi di segno puo' perdere
// per un arrotondamento): minimi di |p| entro valueTolerance.
std::vector<double> rootsAndTouchings(const BernsteinPolynomial &p, double valueTolerance) {
    // Stesso filtro anche prima di costruire il polinomio: nessuna allocazione
    // per le pezze lontane attraversate dalle scansioni delle sezioni.
    if (outsideBernsteinHull(p.coefficients(), valueTolerance)) return {};
    std::vector<double> result = p.roots();
    if (p.degree() >= 2)
        for (double s : p.derivative().roots())
            if (std::fabs(p.evaluate(s)) <= valueTolerance) result.push_back(s);
    return result;
}

void addInRange(std::vector<double> &out, double t, const Interval &range) {
    const double slack = 1e-12 * std::max({1.0, std::fabs(range.lo), std::fabs(range.hi)});
    if (t >= range.lo - slack && t <= range.hi + slack) out.push_back(range.clamp(t));
}

// Radici di c0 + a cos t + b sin t = 0 (coniche).
template <int N>
void trigRoots(double c0, double projectionError, double a, double b, const Interval &range, double tolerance, PlaneRoots<N> &out) {
    const double amplitude = std::hypot(a, b);
    if (amplitude <= tolerance) {
        if (std::fabs(c0) <= tolerance) out.coincident.push_back(range);
        return;
    }
    // Una tangenza arrotondata per difetto genera due radici separate
    // di ordine sqrt(epsilon). Correggere solo l'errore di arrotondamento,
    // senza fondere le secanti vicine entro la tolleranza geometrica.
    const double roundoff = 64.0 * std::numeric_limits<double>::epsilon() * std::max(1.0, amplitude)
                          + projectionError;
    const double k = std::abs(std::abs(c0) - amplitude) <= std::min(tolerance, roundoff)
        ? std::copysign(1., -c0) : -c0 / amplitude;
    if (std::fabs(c0) > amplitude + tolerance) return;  // entro la tolleranza: tangenza
    const double phase = std::atan2(b, a), alpha = std::acos(std::clamp(k, -1.0, 1.0));
    for (double base : {phase - alpha, phase + alpha}) {
        const double first = base + kTwoPi * std::ceil((range.lo - base) / kTwoPi - 1e-12);
        for (double t = first; t <= range.hi + 1e-12; t += kTwoPi) addInRange(out.parameters, t, range);
        if (alpha < 1e-12) break;  // radice doppia (tangenza)
    }
}

template <int N>
void rootsOf(const Curve<N> &curve, const Interval &range, const Vec<N> &n, double offset, double tolerance, PlaneRoots<N> &out) {
    if constexpr(N==3) {
        if(isImplicitSketchProjection(curve)) {out=sketchProjectionPlaneRoots(curve,range,n,offset,tolerance);return;}
    } else if constexpr(N==2) {
        if(const auto *image=dynamic_cast<const SketchProjectionImage *>(&curve)) {out=sketchProjectionImageRoots(*image,range,n,offset,tolerance);return;}
    }

    switch (curve.type()) {
    case CurveType::Line: {
        const auto &line = static_cast<const Line<N> &>(curve);
        const double a = dot(n, line.direction()), b = dot(n, line.origin()) - offset;
        if (std::fabs(a) <= 1e-14 * norm(n)) {
            if (std::fabs(b) <= tolerance) out.coincident.push_back(range);
            return;
        }
        addInRange(out.parameters, -b / a, range);
        return;
    }
    case CurveType::Circle: {
        const auto &c = static_cast<const Circle<N> &>(curve);
        // L'errore dei prodotti scalari precede la sottrazione.
        const double error = (N+1)*kMachineEpsilon*(norm(n)*norm(c.center())+std::abs(offset));
        trigRoots(dot(n, c.center()) - offset, error, c.radius() * dot(n, c.xAxis()), c.radius() * dot(n, c.yAxis()), range, tolerance, out);
        return;
    }
    case CurveType::Ellipse: {
        const auto &e = static_cast<const Ellipse<N> &>(curve);
        // L'errore dei prodotti scalari precede la sottrazione.
        const double error = (N+1)*kMachineEpsilon*(norm(n)*norm(e.center())+std::abs(offset));
        trigRoots(dot(n, e.center()) - offset, error, e.xRadius() * dot(n, e.xAxis()), e.yRadius() * dot(n, e.yAxis()), range,
                  tolerance, out);
        return;
    }
    case CurveType::BSpline: {
        const auto &spline = static_cast<const BSplineCurve<N> &>(curve);
        // Pesi positivi: anche la NURBS e' contenuta nell'inviluppo dei poli.
        // Rifiuta il tratto intero prima di visitare tutti i suoi Bezier. Il
        // margine conserva sia i coincidenti sia i quasi-contatti razionali
        // accettati da rootsAndTouchings, inclusi normali non unitarie.
        // Con la gerarchia dei tratti gia' pronta fa lo stesso la sua radice.
        const auto *boxes = spline.readySegmentBoxes();
        if (!boxes) {
            double low = 1e300, high = -1e300, magnitude = std::fabs(offset);
            double minWeight = 1e300, maxWeight = 0.0;
            for (int j = 0; j < spline.poleCount(); ++j) {
                const double projection = dot(n, spline.poles()[j]);
                low = std::min(low, projection - offset);
                high = std::max(high, projection - offset);
                magnitude = std::max(magnitude, std::fabs(projection));
                minWeight = std::min(minWeight, spline.weight(j));
                maxWeight = std::max(maxWeight, spline.weight(j));
            }
            const double margin = std::max(tolerance, 0.1 * tolerance * (maxWeight / minWeight) * norm(n))
                + 64 * std::numeric_limits<double>::epsilon() * magnitude;
            if (low > margin || high < -margin) return;
        }
        std::vector<double> coefficients;
        coefficients.reserve(std::size_t(spline.degree()+1));
        const auto segmentRoots = [&](const BSplineCurve<N> &segment) {
            const Interval dom = segment.domain();
            if (dom.hi < range.lo || dom.lo > range.hi) return;
            coefficients.clear();
            bool onPlane = true;
            double largestWeight = 0.0;
            for (int j = 0; j < segment.poleCount(); ++j) {
                const double value = dot(n, segment.poles()[j]) - offset;
                onPlane = onPlane && std::fabs(value) <= tolerance;
                coefficients.push_back(segment.weight(j) * value);
                largestWeight = std::max(largestWeight, segment.weight(j));
            }
            if (onPlane) {
                out.coincident.push_back({std::max(dom.lo, range.lo), std::min(dom.hi, range.hi)});
                return;
            }
            const double valueTolerance=0.1*tolerance*largestWeight*norm(n);
            if (outsideBernsteinHull(coefficients,valueTolerance)) return;
            for (double s : rootsAndTouchings(BernsteinPolynomial(coefficients), valueTolerance))
                addInRange(out.parameters, dom.lo + s * dom.length(), range);
        };
        // Poche campate: il giro diretto costa meno della gerarchia.
        if (!boxes && spline.poleCount() < 48) {
            const auto segments = spline.cachedBezierSegments();
            for (const BSplineCurve<N> &segment : *segments) segmentRoots(segment);
            return;
        }
        if (!boxes) boxes = &spline.segmentBoxes();
        // Esclude un gruppo solo con un margine piu' largo di quello dei
        // singoli tratti: radici, tangenze e coincidenze restano le stesse.
        const double ratio = boxes->maxWeight / boxes->minWeight;
        const double reach = std::max(tolerance, tolerance * ratio * norm(n));
        using Tree = SegmentBoxTree<N>;
        const auto keep = [&](const typename Tree::Block &block, bool *open) {
            double low[Tree::kWidth], high[Tree::kWidth], magnitude[Tree::kWidth];
            for (std::size_t k = 0; k < Tree::kWidth; ++k) {
                low[k] = high[k] = -offset;
                magnitude[k] = std::fabs(offset);
            }
            for (int axis = 0; axis < N; ++axis) {
                if (n[axis] == 0.0) continue;
                const double *lo = n[axis] > 0.0 ? block.lo[axis] : block.hi[axis];
                const double *hi = n[axis] > 0.0 ? block.hi[axis] : block.lo[axis];
                for (std::size_t k = 0; k < Tree::kWidth; ++k) {
                    const double a = n[axis] * lo[k], b = n[axis] * hi[k];
                    low[k] += a;
                    high[k] += b;
                    magnitude[k] += std::fabs(a) + std::fabs(b);
                }
            }
            for (std::size_t k = 0; k < Tree::kWidth; ++k) {
                const double margin = reach + 256 * std::numeric_limits<double>::epsilon() * ratio * magnitude[k];
                open[k] = !(low[k] > margin || high[k] < -margin);
            }
        };
        const auto &segments = *boxes->segments;
        const auto first = std::partition_point(segments.begin(), segments.end(),
            [&](const BSplineCurve<N> &s) { return s.domain().hi < range.lo; });
        const auto last = std::partition_point(first, segments.end(),
            [&](const BSplineCurve<N> &s) { return !(s.domain().lo > range.hi); });
        boxes->forEach(std::size_t(first - segments.begin()), std::size_t(last - segments.begin()), keep,
            [&](std::size_t i) { segmentRoots(segments[i]); return true; });
        return;
    }
    case CurveType::Trimmed: {
        const auto &trimmed = static_cast<const TrimmedCurve<N> &>(curve);
        rootsOf(*trimmed.basis(), range, n, offset, tolerance, out);
        return;
    }
    case CurveType::Transformed:
        if constexpr (N == 3) {
            // n . (M B + t0) = offset  <=>  (M^T n) . B = offset - n . t0
            const auto &transformed = static_cast<const TransformedCurve &>(curve);
            const Transform3 &m = transformed.transform();
            Vec3 nt;
            for (int j = 0; j < 3; ++j)
                for (int i = 0; i < 3; ++i) nt[j] += m.matrix(i, j) * n[i];
            rootsOf(*transformed.basis(), range, nt, offset - dot(n, m.translationPart()), tolerance, out);
            return;
        }
        break;
    default:
        break;
    }
    throw std::domain_error("planeRoots: tipo di curva non gestito");
}

}

template <int N>
PlaneRoots<N> planeRoots(const Curve<N> &curve, const Interval &range, const Vec<N> &normal, double offset, double tolerance) {
    PlaneRoots<N> out;
    rootsOf(curve, range, normal, offset, tolerance, out);
    std::sort(out.parameters.begin(), out.parameters.end());
    std::vector<double> unique;
    // Radici nello stesso punto (entro la tolleranza): una sola, la piu' vicina al piano.
    auto residual = [&](double t) { return std::fabs(dot(normal, curve.point(t)) - offset); };
    for (double t : out.parameters) {
        if (!unique.empty() && (t - unique.back() <= 1e-12 * std::max(1.0, std::fabs(t))
                                || distance(curve.point(t), curve.point(unique.back())) <= tolerance)) {
            if (residual(t) < residual(unique.back())) unique.back() = t;
            continue;
        }
        unique.push_back(t);
    }
    out.parameters = std::move(unique);
    // Le radici dentro un tratto coincidente non sono isolate.
    out.parameters.erase(std::remove_if(out.parameters.begin(), out.parameters.end(), [&](double t) {
        for (const Interval &piece : out.coincident)
            if (t > piece.lo && t < piece.hi) return true;
        return false;
    }), out.parameters.end());
    return out;
}

template PlaneRoots<2> planeRoots<2>(const Curve<2> &, const Interval &, const Vec2 &, double, double);
template PlaneRoots<3> planeRoots<3>(const Curve<3> &, const Interval &, const Vec3 &, double, double);

// --- Curva con curva nel piano ---------------------------------------------------

namespace {

const Curve<2> &unwrap(const Curve<2> &curve) {
    const Curve<2> *c = &curve;
    while (c->type() == CurveType::Trimmed) c = static_cast<const TrimmedCurve<2> *>(c)->basis().get();
    return *c;
}

bool isConic(const Curve<2> &c) { return c.type() == CurveType::Circle || c.type() == CurveType::Ellipse; }

struct ConicData {
    Vec2 center, x, y;
    double rx, ry;
};

ConicData conicData(const Curve<2> &c) {
    if (c.type() == CurveType::Circle) {
        const auto &circle = static_cast<const Circle<2> &>(c);
        return {circle.center(), circle.xAxis(), circle.yAxis(), circle.radius(), circle.radius()};
    }
    const auto &e = static_cast<const Ellipse<2> &>(c);
    return {e.center(), e.xAxis(), e.yAxis(), e.xRadius(), e.yRadius()};
}

// Parametro angolare del punto sulla conica, riportato nel tratto (o falso).
bool angleIn(const ConicData &q, const Vec2 &p, const Interval &range, double &angle) {
    const Vec2 d = p - q.center;
    const double theta = std::atan2(dot(d, q.y) / q.ry, dot(d, q.x) / q.rx);
    const double slack = 1e-9;
    angle = theta + kTwoPi * std::ceil((range.lo - slack - theta) / kTwoPi);
    if (angle > range.hi + slack) return false;
    angle = range.clamp(angle);
    return true;
}

std::vector<BSplineCurve<2>> bezierPieces(const BSplineCurve<2> &spline, const Interval &range) {
    std::vector<BSplineCurve<2>> pieces;
    const auto segments = spline.cachedBezierSegments();
    for (BSplineCurve<2> segment : *segments) {
        Interval dom = segment.domain();
        if (dom.hi <= range.lo || dom.lo >= range.hi) continue;
        if (dom.lo < range.lo) {
            segment = segment.insertKnot(range.lo, segment.degree()).bezierSegments().back();
            dom = segment.domain();
        }
        if (dom.hi > range.hi) segment = segment.insertKnot(range.hi, segment.degree()).bezierSegments().front();
        pieces.push_back(std::move(segment));
    }
    return pieces;
}

// Tratti razionali (di Bezier) di una curva: B-spline, oppure conica come
// NURBS quadratica esatta.
std::vector<BSplineCurve<2>> rationalPieces(const Curve<2> &curve, const Interval &range) {
    const Curve<2> &c = unwrap(curve);
    if (c.type() == CurveType::BSpline) return bezierPieces(static_cast<const BSplineCurve<2> &>(c), range);
    if (c.type() == CurveType::Circle) return toBSpline(static_cast<const Circle<2> &>(c), range.lo, range.hi).bezierSegments();
    if (c.type() == CurveType::Ellipse) return toBSpline(static_cast<const Ellipse<2> &>(c), range.lo, range.hi).bezierSegments();
    throw std::domain_error("intersectCurves: tipo di curva non gestito");
}

// I doppioni si tolgono alla fine (vedi intersectCurves).
void addPoint(CurveCurveIntersection &out, const CurveCurvePoint &p, double) { out.points.push_back(p); }

// Parametro di un punto (che sta sulla curva) nel tratto.
bool parameterOn(const Curve<2> &curve, const Interval &range, const Vec2 &p, double tolerance, double &t) {
    const Curve<2> &c = unwrap(curve);
    if (isConic(c)) return angleIn(conicData(c), p, range, t);
    const CurveProjection<2> projection = projectPoint(curve, p, range);
    t = projection.parameter;
    return projection.distance <= tolerance;
}

void lineCase(const Line<2> &line, const Interval &lineRange, const Curve<2> &other, const Interval &otherRange, bool swapped,
              double tolerance, CurveCurveIntersection &out) {
    const Vec2 n = perpendicular(line.direction());
    const PlaneRoots<2> roots = planeRoots<2>(other, otherRange, n, dot(n, line.origin()), tolerance);
    auto push = [&](double s, double t, const Vec2 &p) {
        addPoint(out, swapped ? CurveCurvePoint{t, s, p} : CurveCurvePoint{s, t, p}, tolerance);
    };
    for (double t : roots.parameters) {
        const Vec2 p = other.point(t);
        const double s = dot(p - line.origin(), line.direction());
        if (lineRange.contains(s, tolerance)) push(lineRange.clamp(s), t, p);
    }
    for (const Interval &piece : roots.coincident) {
        // Tratto comune: gli estremi dell'uno che stanno sull'altro.
        std::vector<Vec2> candidates{other.point(piece.lo), other.point(piece.hi)};
        if (lineRange.isFinite()) {
            candidates.push_back(line.point(lineRange.lo));
            candidates.push_back(line.point(lineRange.hi));
        }
        for (const Vec2 &p : candidates) {
            const double s = dot(p - line.origin(), line.direction());
            double t;
            if (!lineRange.contains(s, tolerance) || !parameterOn(other, piece, p, tolerance, t)) continue;
            out.overlap = true;
            push(lineRange.clamp(s), t, p);
        }
    }
}

void conicCase(const Curve<2> &conic, const Interval &conicRange, const Curve<2> &other, const Interval &otherRange, bool swapped,
               double tolerance, CurveCurveIntersection &out) {
    const ConicData q = conicData(unwrap(conic));
    auto push = [&](double s, double t, const Vec2 &p) {
        addPoint(out, swapped ? CurveCurvePoint{t, s, p} : CurveCurvePoint{s, t, p}, tolerance);
    };
    const Curve<2> &o = unwrap(other);
    if (isConic(o)) {
        const ConicData r = conicData(o);
        const bool sameShape = distance(q.center, r.center) <= tolerance
            && ((std::fabs(q.rx - r.rx) <= tolerance && std::fabs(q.ry - r.ry) <= tolerance
                 && (std::fabs(q.rx - q.ry) <= tolerance || std::fabs(std::fabs(dot(q.x, r.x)) - 1.0) <= 1e-9)));
        if (sameShape) {
            // Stessa conica: gli estremi di un tratto che stanno sull'altro.
            for (const Vec2 &p : {conic.point(conicRange.lo), conic.point(conicRange.hi), other.point(otherRange.lo),
                                  other.point(otherRange.hi)}) {
                double s, t;
                if (angleIn(q, p, conicRange, s) && angleIn(r, p, otherRange, t)) {
                    out.overlap = true;
                    push(s, t, p);
                }
            }
            return;
        }
    }
    // The rational representation can round an endpoint root outside [0, 1].
    // Test the original bounded curves there with the same geometric tolerance.
    for (double t : {otherRange.lo, otherRange.hi}) {
        if (!std::isfinite(t)) continue;
        const Vec2 p = other.point(t);
        double s;
        if (angleIn(q, p, conicRange, s) && distance(conic.point(s), p) <= tolerance)
            push(s, t, p);
    }
    for (const BSplineCurve<2> &piece : rationalPieces(other, otherRange)) {
        // Equazione implicita della conica sui poli omogenei: grado 2p.
        std::vector<double> xs, ys, ws;
        for (int j = 0; j < piece.poleCount(); ++j) {
            const Vec2 d = piece.poles()[j] - q.center;
            const double w = piece.weight(j);
            xs.push_back(w * dot(d, q.x) / q.rx);
            ys.push_back(w * dot(d, q.y) / q.ry);
            ws.push_back(w);
        }
        const BernsteinPolynomial x(xs), y(ys), w(ws);
        const BernsteinPolynomial f = x * x + y * y - w * w;
        const Interval dom = piece.domain();
        // Vicino alla conica f ~ 2 w^2 d / r: la tolleranza sulla distanza d.
        const double largestWeight = *std::max_element(ws.begin(), ws.end());
        const double valueTolerance = 0.2 * tolerance * largestWeight * largestWeight / std::min(q.rx, q.ry);
        for (double sRoot : rootsAndTouchings(f, valueTolerance)) {
            const Vec2 p = piece.point(dom.lo + sRoot * dom.length());
            double s, t;
            if (!angleIn(q, p, conicRange, s)) continue;
            if (o.type() == CurveType::BSpline) {
                t = otherRange.clamp(dom.lo + sRoot * dom.length());
            } else if (!parameterOn(other, otherRange, p, tolerance, t)) {
                continue;
            }
            push(s, t, p);
        }
    }
}

// Newton su A(s) = B(t) a partire da (s, t).
bool newtonIntersection(const Curve<2> &a, const Interval &ra, const Curve<2> &b, const Interval &rb, double &s, double &t,
                        double tolerance) {
    for (int iteration = 0; iteration < 40; ++iteration) {
        Vec2 da[2], db[2];
        a.evaluate(s, 1, da);
        b.evaluate(t, 1, db);
        const Vec2 f = da[0] - db[0];
        const double det = cross(da[1], Vec2(-db[1].x(), -db[1].y()));
        if (std::fabs(det) < 1e-300) break;
        // [A' -B'] (ds, dt) = -f
        const double ds = cross(-f, -db[1]) / det, dt = cross(da[1], -f) / det;
        s = ra.clamp(s + ds);
        t = rb.clamp(t + dt);
        if (std::fabs(ds) + std::fabs(dt) <= 1e-15 * (1.0 + std::fabs(s) + std::fabs(t))) break;
    }
    return distance(a.point(s), b.point(t)) <= tolerance;
}

struct Box2 {
    Vec2 lo{1e300, 1e300}, hi{-1e300, -1e300};
    void add(const Vec2 &p) {
        for (int i = 0; i < 2; ++i) {
            lo[i] = std::min(lo[i], p[i]);
            hi[i] = std::max(hi[i], p[i]);
        }
    }
    double diagonal() const { return distance(lo, hi); }
    bool overlaps(const Box2 &o, double margin) const {
        for (int i = 0; i < 2; ++i)
            if (lo[i] > o.hi[i] + margin || o.lo[i] > hi[i] + margin) return false;
        return true;
    }
};

Box2 polesBox(const BSplineCurve<2> &piece) {
    Box2 box;
    for (const Vec2 &p : piece.poles()) box.add(p);
    return box;
}

// Gerarchia locale dei box dei poli. Le foglie mantengono l'ordine dei
// parametri: si scartano solo coppie che subdivide scarterebbe al primo
// controllo, senza cambiare l'ordine di Newton o l'unione dei risultati.
class PieceBoxTree {
    struct Node {
        Box2 box;
        std::size_t begin = 0, end = 0;
        int left = -1, right = -1;
    };
    std::vector<Box2> boxes_;
    std::vector<Node> nodes_;

    int build(std::size_t begin, std::size_t end) {
        cancellationPoint();
        const int index = int(nodes_.size());
        nodes_.push_back({Box2(), begin, end});
        if (end - begin <= 8) {
            for (std::size_t i = begin; i < end; ++i) {
                nodes_[index].box.add(boxes_[i].lo);
                nodes_[index].box.add(boxes_[i].hi);
            }
        } else {
            const std::size_t middle = begin + (end - begin) / 2;
            const int left = build(begin, middle), right = build(middle, end);
            nodes_[index].left = left;
            nodes_[index].right = right;
            for (int child : {left, right}) {
                nodes_[index].box.add(nodes_[child].box.lo);
                nodes_[index].box.add(nodes_[child].box.hi);
            }
        }
        return index;
    }

    void query(int index, const Box2 &box, double tolerance, std::vector<std::size_t> &out) const {
        cancellationPoint();
        const Node &node = nodes_[index];
        if (!box.overlaps(node.box, tolerance)) return;
        if (node.left < 0) {
            for (std::size_t i = node.begin; i < node.end; ++i)
                if (box.overlaps(boxes_[i], tolerance)) out.push_back(i);
        } else {
            query(node.left, box, tolerance, out);
            query(node.right, box, tolerance, out);
        }
    }

public:
    explicit PieceBoxTree(const std::vector<BSplineCurve<2>> &pieces) {
        if (pieces.size() < 16) return;
        boxes_.reserve(pieces.size());
        for (const auto &piece : pieces) {
            cancellationPoint();
            boxes_.push_back(polesBox(piece));
        }
        nodes_.reserve(2 * pieces.size());
        build(0, pieces.size());
    }
    bool empty() const { return nodes_.empty(); }
    void overlapping(const Box2 &box, double tolerance, std::vector<std::size_t> &out) const {
        out.clear();
        query(0, box, tolerance, out);
    }
};

std::pair<BSplineCurve<2>, BSplineCurve<2>> halves(const BSplineCurve<2> &piece) {
    const Interval dom = piece.domain();
    const std::vector<BSplineCurve<2>> parts = piece.insertKnot(0.5 * (dom.lo + dom.hi), piece.degree()).bezierSegments();
    return {parts.front(), parts.back()};
}

// Suddivisione delle pezze di Bezier finche' i box dei poli (che contengono
// la curva) si separano o diventano piccoli; poi Newton sulle curve originali.
void subdivide(const Curve<2> &a, const Interval &ra, const Curve<2> &b, const Interval &rb, const BSplineCurve<2> &pa,
               const BSplineCurve<2> &pb, int depth, double scale, double tolerance, CurveCurveIntersection &out, int &leaves) {
    const Box2 boxA = polesBox(pa), boxB = polesBox(pb);
    if (!boxA.overlaps(boxB, tolerance)) return;
    // Intorno a un estremo comune, box piccoli rispetto alla tolleranza
    // restano sovrapposti per il margine anche senza un tratto comune.
    // Non suddividerli oltre un quarto del budget: Newton conserva lo
    // stesso controllo del residuo e non si cambia la tolleranza accettata.
    const double terminalSize = std::max(1e-6 * scale, 0.25 * tolerance);
    if ((boxA.diagonal() <= terminalSize && boxB.diagonal() <= terminalSize) || depth >= 60) {
        if (++leaves > 4000) throw std::domain_error("intersectCurves: curve sovrapposte non gestite");
        double s = 0.5 * (pa.domain().lo + pa.domain().hi), t = 0.5 * (pb.domain().lo + pb.domain().hi);
        if (newtonIntersection(a, ra, b, rb, s, t, tolerance)) addPoint(out, {s, t, a.point(s)}, tolerance);
        return;
    }
    if (boxA.diagonal() >= boxB.diagonal()) {
        const auto [left, right] = halves(pa);
        subdivide(a, ra, b, rb, left, pb, depth + 1, scale, tolerance, out, leaves);
        subdivide(a, ra, b, rb, right, pb, depth + 1, scale, tolerance, out, leaves);
    } else {
        const auto [left, right] = halves(pb);
        subdivide(a, ra, b, rb, pa, left, depth + 1, scale, tolerance, out, leaves);
        subdivide(a, ra, b, rb, pa, right, depth + 1, scale, tolerance, out, leaves);
    }
}

bool proveSplineOverlap(const BSplineCurve<2> &a, const Interval &piece, const BSplineCurve<2> &b,
                        const Interval &bRange, double tolerance, double overlapTolerance, int &proofs) {
    if (proofs <= 0) return false;
    const Vec2 first = a.point(piece.lo), last = a.point(piece.hi);
    using detail::SplineOverlapMap;
    const auto prove = [&](const BSplineCurve<2> &source, Interval range,
                           const BSplineCurve<2> &target, double t0, double t1,
                           const SplineOverlapMap &map) {
        if (proofs <= 0) return false;
        --proofs;
        return detail::splineOverlapBound(source, range.lo, range.hi, target, t0, t1,
                                          overlapTolerance, 2. * tolerance, map);
    };
    const auto tryNonlinear = [&](const BSplineCurve<2> &source, Interval range,
                                  const BSplineCurve<2> &target, double t0, double t1, bool allowProjective) {
        if (proofs <= 0) return false;
        // Le proiezioni propongono la mappa. Il certificato confronta
        // comunque le curve lungo tutto l'intervallo.
        struct Correspondence { double source, target; };
        const auto projectPair = [&](double fraction) -> std::optional<Correspondence> {
            const double s = range.lo + fraction * range.length();
            if (!(range.lo < s && s < range.hi)) return std::nullopt;
            const auto projected = projectPoint(target, source.point(s), {std::min(t0, t1), std::max(t0, t1)});
            if (!(std::min(t0, t1) < projected.parameter && projected.parameter < std::max(t0, t1)))
                return std::nullopt;
            return Correspondence{s, projected.parameter};
        };
        const auto middle = projectPair(.5);
        if (middle) {
            const double left = middle->target - t0;
            const double right = t1 - middle->target;
            if (allowProjective) {
                const double scale = (left / right) * ((range.hi - middle->source) / (middle->source - range.lo));
                if (scale > 0. && std::isfinite(scale) && scale != 1. &&
                    prove(source, range, target, t0, t1, detail::ProjectiveSplineOverlapMap{scale})) return true;
            }
            const double x = (middle->source - range.lo) / range.length();
            const double q = left / (t1 - t0);
            const double curvature = (q - x) / (x * (1. - x));
            if (curvature != 0. && std::fabs(curvature) <= 1. &&
                prove(source, range, target, t0, t1,
                      detail::PolynomialSplineOverlapMap{{0., .5 * (1. + curvature), 1.}})) return true;
        }
        const auto tryPolynomial = [&](int degree) {
            if (proofs <= 0) return false;
            constexpr int maxInterior = detail::maxSplineOverlapCurveDegree - 1;
            const int interior = degree - 1;
            std::array<std::array<double, maxInterior + 1>, maxInterior> system{};
            for (int row = 0; row < interior; ++row) {
                const int index = row + 1;
                const auto sample = index * 2 == degree ? middle : projectPair(double(index) / degree);
                if (!sample) return false;
                const double x = (sample->source - range.lo) / range.length();
                if (!(0. < x && x < 1.)) return false;
                const double q = (sample->target - t0) / (t1 - t0);
                system[row][interior] = q - std::pow(x, degree); // Last control is 1.
                double weight = std::pow(1. - x, degree);
                for (int col = 1; col < degree; ++col) {
                    weight *= (double(degree - col + 1) / col) * (x / (1. - x));
                    system[row][col - 1] = weight;
                }
            }
            // The small interpolating system only proposes coefficients.
            // Partial pivoting avoids amplifying cancellation before certification.
            for (int col = 0; col < interior; ++col) {
                int pivot = col;
                for (int row = col + 1; row < interior; ++row)
                    if (std::fabs(system[row][col]) > std::fabs(system[pivot][col])) pivot = row;
                const double divisor = system[pivot][col];
                if (divisor == 0. || !std::isfinite(divisor)) return false;
                std::swap(system[col], system[pivot]);
                for (int row = col + 1; row < interior; ++row) {
                    const double factor = system[row][col] / divisor;
                    for (int k = col + 1; k <= interior; ++k)
                        system[row][k] = std::fma(-factor, system[col][k], system[row][k]);
                }
            }
            std::vector<double> controls(degree + 1, 0.);
            for (int row = interior - 1; row >= 0; --row) {
                double value = system[row][interior];
                for (int col = row + 1; col < interior; ++col)
                    value = std::fma(-system[row][col], controls[col + 1], value);
                controls[row + 1] = value / system[row][row];
            }
            controls.back() = 1.;
            for (int i = 1; i <= degree; ++i)
                if (!(controls[i - 1] <= controls[i])) return false;
            return prove(source, range, target, t0, t1, detail::PolynomialSplineOverlapMap{std::move(controls)});
        };
        // Keep the existing low-degree proposals. Higher degrees are useful
        // only up to the source degree for an exact polynomial pullback of a
        // nonconstant target, and within the residual's composition limit.
        const int degreeLimit = std::min(std::max(8, source.degree()),
            detail::splineOverlapMapDegreeLimit(source.degree(), target.degree()));
        for (int degree = 3; degree <= degreeLimit && proofs > 0; ++degree)
            if (tryPolynomial(degree)) return true;
        return false;
    };
    const auto tryCorrespondence = [&](double b0, double b1) {
        if (b0 == b1) return false;
        if (prove(a, piece, b, b0, b1, detail::ProjectiveSplineOverlapMap{1.}) ||
            tryNonlinear(a, piece, b, b0, b1, true)) return true;
        // La mappa polinomiale puo' esistere in un solo verso;
        // si prova anche scambiando sorgente e destinazione.
        return b0 < b1 ? tryNonlinear(b, {b0, b1}, a, piece.lo, piece.hi, false) :
                         tryNonlinear(b, {b1, b0}, a, piece.hi, piece.lo, false);
    };

    const auto begin = projectPoint(b, first, bRange), end = projectPoint(b, last, bRange);
    if (begin.distance <= tolerance && end.distance <= tolerance &&
        tryCorrespondence(begin.parameter, end.parameter)) return true;

    // Sulla giuntura di una curva chiusa entrambe le proiezioni possono
    // restituire lo stesso parametro. I due estremi di B propongono i
    // due versi, sempre soggetti alla stessa prova continua.
    if (proofs <= 0 || distance(first, last) > tolerance) return false;
    const Vec2 low = b.point(bRange.lo), high = b.point(bRange.hi);
    return (distance(first, low) <= tolerance && distance(last, high) <= tolerance &&
            tryCorrespondence(bRange.lo, bRange.hi)) ||
           (distance(first, high) <= tolerance && distance(last, low) <= tolerance &&
            tryCorrespondence(bRange.hi, bRange.lo));
}

}

static CurveCurveIntersection intersectCurvesImpl(const Curve<2> &a, const Interval &aRange,
                                                   const Curve<2> &b, const Interval &bRange,
                                                   double tolerance, bool distinctParameters,
                                                   LoopCurveIntersection *strict, double overlapTolerance) {
    CurveCurveIntersection out;
    const Curve<2> &ua = unwrap(a), &ub = unwrap(b);
    if (ua.type() == CurveType::Line) {
        lineCase(static_cast<const Line<2> &>(ua), aRange, b, bRange, false, tolerance, out);
    } else if (ub.type() == CurveType::Line) {
        lineCase(static_cast<const Line<2> &>(ub), bRange, a, aRange, true, tolerance, out);
    } else if (isConic(ua)) {
        conicCase(a, aRange, b, bRange, false, tolerance, out);
    } else if (isConic(ub)) {
        conicCase(b, bRange, a, aRange, true, tolerance, out);
    } else if (ua.type() == CurveType::BSpline && ub.type() == CurveType::BSpline) {
        // Tratti comuni (due B-spline con un pezzo in comune, per esempio il
        // bordo di una faccia e la sezione di un fianco estruso dalla stessa
        // curva): se ne tengono gli estremi e la suddivisione lavora sul resto.
        // Due tratti polinomiali (o razionali) che coincidono su un intervallo
        // coincidono su tutto il tratto: un tratto comune finisce in un
        // estremo o in un nodo di una delle due curve. Si provano prima gli
        // estremi; se la suddivisione non si esaurisce (curve sovrapposte in
        // un tratto che finisce in un nodo) anche i nodi.
        int overlapProofs = 32;
        for (int attempt = 0; attempt < 2; ++attempt) {
        out = CurveCurveIntersection();
        if (strict) strict->unresolvedOverlap = false;
        std::vector<double> candidates{aRange.lo, aRange.hi};
        std::vector<double> ends{bRange.lo, bRange.hi};
        if (attempt == 1) {
            for (double knot : a.breakpoints(aRange)) candidates.push_back(knot);
            for (double knot : b.breakpoints(bRange)) ends.push_back(knot);
        }
        for (double end : ends) {
            const CurveProjection<2> projection = projectPoint(a, b.point(end), aRange);
            if (projection.distance <= tolerance) candidates.push_back(projection.parameter);
        }
        std::sort(candidates.begin(), candidates.end());
        std::vector<Interval> common;
        for (std::size_t i = 0; i + 1 < candidates.size(); ++i) {
            const double s0 = candidates[i], s1 = candidates[i + 1];
            if (s1 - s0 <= 1e-12 * (1.0 + std::fabs(s0) + std::fabs(s1))) continue;
            bool on = true;
            for (int j = 1; j <= 9 && on; ++j) on = projectPoint(b, a.point(s0 + (s1 - s0) * j / 10.0), bRange).distance <= tolerance;
            if (!on) continue;
            if (!common.empty() && common.back().hi >= s0) common.back().hi = s1;
            else common.push_back({s0, s1});
        }
        std::vector<Interval> rest;
        double start = aRange.lo;
        std::vector<double> commonEnds;
        for (const Interval &piece : common) {
            if (strict) {
                if (proveSplineOverlap(static_cast<const BSplineCurve<2> &>(ua), piece,
                                       static_cast<const BSplineCurve<2> &>(ub), bRange,
                                       tolerance, overlapTolerance, overlapProofs)) {
                    strict->overlapPoint = a.point(piece.lo + .5 * piece.length());
                    out.overlap = true;
                    return out;
                }
                strict->unresolvedOverlap = true;
            } else {
                out.overlap = true;
                for (double s : {piece.lo, piece.hi}) {
                    const Vec2 p = a.point(s);
                    addPoint(out, {s, projectPoint(b, p, bRange).parameter, p}, tolerance);
                    commonEnds.push_back(s);
                }
            }
            if (piece.lo > start) rest.push_back({start, piece.lo});
            start = piece.hi;
        }
        if (start < aRange.hi) rest.push_back({start, aRange.hi});
        const std::vector<BSplineCurve<2>> piecesB = bezierPieces(static_cast<const BSplineCurve<2> &>(ub), bRange);
        const PieceBoxTree pieceBoxesB(piecesB);
        std::vector<std::size_t> overlapping;
        int leaves = 0;
        try {
        for (const Interval &part : rest) {
            const std::vector<BSplineCurve<2>> piecesA = bezierPieces(static_cast<const BSplineCurve<2> &>(ua), part);
            Box2 all;
            for (const auto &piece : piecesA)
                for (const Vec2 &p : piece.poles()) all.add(p);
            for (const auto &piece : piecesB)
                for (const Vec2 &p : piece.poles()) all.add(p);
            const double scale = std::max(all.diagonal(), 1e-300);
            for (const auto &pa : piecesA) {
                if (pieceBoxesB.empty()) {
                    for (const auto &pb : piecesB) subdivide(a, part, b, bRange, pa, pb, 0, scale, tolerance, out, leaves);
                } else {
                    pieceBoxesB.overlapping(polesBox(pa), tolerance, overlapping);
                    for (std::size_t index : overlapping)
                        subdivide(a, part, b, bRange, pa, piecesB[index], 0, scale, tolerance, out, leaves);
                }
            }
        }
        } catch (const std::domain_error &) {
            if (attempt == 1) throw;
            continue;
        }
        // Estremi dei tratti che stanno sull'altra curva (contatti agli estremi,
        // che Newton puo' trovare solo al limite del tratto).
        for (int side = 0; side < 2; ++side)
            for (double end : {side ? bRange.lo : aRange.lo, side ? bRange.hi : aRange.hi}) {
                const Curve<2> &self = side ? b : a, &otherCurve = side ? a : b;
                const Interval &otherRange = side ? aRange : bRange;
                const Vec2 p = self.point(end);
                const CurveProjection<2> projection = projectPoint(otherCurve, p, otherRange);
                if (projection.distance <= tolerance)
                    addPoint(out, side ? CurveCurvePoint{projection.parameter, end, p} : CurveCurvePoint{end, projection.parameter, p},
                             tolerance);
            }
        // Punti vicini uniti da un arco che resta entro la tolleranza
        // dall'altra curva: e' un solo contatto tangente (Newton si ferma in
        // punti diversi della zona di contatto), o la separazione tangente
        // all'estremo di un tratto comune, che resta il rappresentante.
        if (out.points.size() > 1) {
            std::sort(out.points.begin(), out.points.end(), [](const CurveCurvePoint &x, const CurveCurvePoint &y) { return x.s < y.s; });
            auto isEnd = [&](double s) {
                for (double e : commonEnds)
                    if (std::fabs(e - s) <= 1e-12 * (1.0 + std::fabs(e))) return true;
                return false;
            };
            std::vector<CurveCurvePoint> merged{out.points.front()};
            for (std::size_t i = 1; i < out.points.size(); ++i) {
                const CurveCurvePoint &p = out.points[i];
                CurveCurvePoint &q = merged.back();
                bool same = distance(p.point, q.point) <= 1e-2 * std::max(1.0, aRange.length()) && p.s > q.s;
                for (int j = 1; j <= 7 && same; ++j)
                    same = projectPoint(b, a.point(q.s + (p.s - q.s) * j / 8.0), bRange).distance <= tolerance;
                // Tra due estremi di tratti comuni c'e' un tratto comune (o
                // niente): restano entrambi.
                if (same && isEnd(p.s) && isEnd(q.s)) same = false;
                if (!same) merged.push_back(p);
                else if (isEnd(p.s)) q = p;
            }
            out.points = std::move(merged);
        }
        break;
        }
    } else {
        throw std::domain_error("intersectCurves: tipo di curva non gestito");
    }
    // Stesso punto: un doppione, a meno che (distinctParameters) i parametri
    // sulla prima curva siano diversi.
    const double gap = 1e-6 * std::max(1.0, aRange.isFinite() ? aRange.length() : 1.0);
    std::vector<CurveCurvePoint> unique;
    for (const CurveCurvePoint &p : out.points) {
        bool duplicate = false;
        for (const CurveCurvePoint &q : unique)
            duplicate = duplicate || (distance(p.point, q.point) <= tolerance && (!distinctParameters || std::fabs(p.s - q.s) <= gap));
        if (!duplicate) unique.push_back(p);
    }
    out.points = std::move(unique);
    std::sort(out.points.begin(), out.points.end(), [](const CurveCurvePoint &x, const CurveCurvePoint &y) { return x.s < y.s; });
    return out;
}

CurveCurveIntersection intersectCurves(const Curve<2> &a, const Interval &aRange, const Curve<2> &b, const Interval &bRange,
                                       double tolerance, bool distinctParameters) {
    return intersectCurvesImpl(a, aRange, b, bRange, tolerance, distinctParameters, nullptr, 0.);
}

LoopCurveIntersection intersectCurvesForLoopCheck(const Curve<2> &a, const Interval &aRange,
                                                 const Curve<2> &b, const Interval &bRange,
                                                 double tolerance, double overlapTolerance) {
    LoopCurveIntersection result;
    result.hits = intersectCurvesImpl(a, aRange, b, bRange, tolerance, false, &result, overlapTolerance);
    return result;
}

// --- Piano con superficie -------------------------------------------------------

// Tratto della retta dentro il box (metodo delle lastre).
bool clipLineToBox(const Vec3 &origin, const Vec3 &direction, const Box &box, Interval &range) {
    double lo = -1e300, hi = 1e300;
    for (int i = 0; i < 3; ++i) {
        if (std::fabs(direction[i]) < 1e-300) {
            if (origin[i] < box.lo[i] || origin[i] > box.hi[i]) return false;
            continue;
        }
        double a = (box.lo[i] - origin[i]) / direction[i], b = (box.hi[i] - origin[i]) / direction[i];
        if (a > b) std::swap(a, b);
        lo = std::max(lo, a);
        hi = std::min(hi, b);
    }
    if (!(lo < hi)) return false;
    range = {lo, hi};
    return true;
}

namespace {

void addLine(PlaneSurfaceIntersection &out, const Vec3 &point, const Vec3 &direction, const Box &bounds, bool tangent = false) {
    auto line = std::make_shared<Line<3>>(point, direction);
    Interval range;
    if (!clipLineToBox(line->origin(), line->direction(), bounds, range)) return;
    (tangent ? out.tangentCurves : out.curves).push_back(line);
    (tangent ? out.tangentRanges : out.ranges).push_back(range);
}

// La curva passa da un lato all'altro del piano nella radice u?
bool crossesPlane(const Curve<3> &curve, const Interval &domain, double u, const Vec3 &n, double offset) {
    const double delta = 1e-5 * (domain.isFinite() ? domain.length() : 1.0);
    if (!curve.isPeriodic() && (u - delta < domain.lo || u + delta > domain.hi)) return false;
    return (dot(n, curve.point(u - delta)) - offset) * (dot(n, curve.point(u + delta)) - offset) < 0.0;
}

// Proiezione obliqua sul piano lungo D applicata a una curva (mappa affine:
// il tipo NURBS e' conservato; le coniche passano per la NURBS esatta).
CurvePtr<3> obliqueImage(const Curve<3> &curve, const Interval &range, const Vec3 &n, double offset, const Vec3 &d, Interval &outRange) {
    const double nd = dot(n, d);
    auto map = [&](const Vec3 &x) { return x + ((offset - dot(n, x)) / nd) * d; };
    auto mapSpline = [&](const BSplineCurve<3> &spline) {
        std::vector<Vec3> poles;
        for (const Vec3 &pole : spline.poles()) poles.push_back(map(pole));
        return std::make_shared<BSplineCurve<3>>(spline.degree(), spline.knots(), std::move(poles), spline.weights());
    };
    switch (curve.type()) {
    case CurveType::Line: {
        const auto &line = static_cast<const Line<3> &>(curve);
        const Vec3 a = map(line.point(range.lo)), b = map(line.point(range.hi));
        outRange = {0.0, distance(a, b)};
        return std::make_shared<Line<3>>(a, b - a);
    }
    case CurveType::Circle: {
        auto spline = mapSpline(toBSpline(static_cast<const Circle<3> &>(curve), range.lo, range.hi));
        outRange = spline->domain();
        return spline;
    }
    case CurveType::Ellipse: {
        auto spline = mapSpline(toBSpline(static_cast<const Ellipse<3> &>(curve), range.lo, range.hi));
        outRange = spline->domain();
        return spline;
    }
    case CurveType::BSpline: {
        auto spline = mapSpline(static_cast<const BSplineCurve<3> &>(curve));
        outRange = range;
        return spline;
    }
    case CurveType::Trimmed:
        return obliqueImage(*static_cast<const TrimmedCurve<3> &>(curve).basis(), range, n, offset, d, outRange);
    default:
        throw std::domain_error("intersectPlaneSurface: curva base dell'estrusione non gestita");
    }
}

}

bool revolutionMeridianAngle(const Plane &plane, const RevolutionSurface &surface, double tolerance, double &angle) {
    const Vec3 n = plane.frame().zDir(), a = surface.axisDirection(), origin = surface.axisPoint();
    const double axial = std::fabs(dot(n, a));
    const double offset = std::fabs(dot(n, origin - plane.frame().origin()));
    if (axial > angularResolution() || offset > tolerance || !surface.vDomain().isFinite()) return false;
    for (auto curve = surface.meridian();;) {
        if (curve->type() == CurveType::Trimmed) curve = static_cast<const TrimmedCurve<3> &>(*curve).basis();
        else if (curve->type() == CurveType::Transformed) {
            const auto &placed = static_cast<const TransformedCurve &>(*curve);
            if (!placed.transform().isSimilarity()) return false;
            curve = placed.basis();
        } else break;
    }
    // I poli Bezier certificano il piano dell'intero meridiano, anche NURBS
    // trasformati/rifilati: nessuna deduzione da campioni o mesh.
    const auto pieces = rationalBezierPieces(*surface.meridian(), surface.vDomain());
    Vec3 radial;
    double radius = 0.0, extent = 0.0;
    for (const auto &piece : pieces) for (const Vec3 &p : piece.poles()) {
        const Vec3 w = p - origin, r = w - dot(w, a) * a;
        extent = std::max(extent, norm(w));
        if (norm(r) > radius) { radius = norm(r); radial = r; }
    }
    if (radius <= linearResolution() || offset + axial * extent > tolerance) return false;
    radial = radial / radius;
    const Vec3 side = cross(a, radial);
    double deviation = 0.0;
    for (const auto &piece : pieces) for (const Vec3 &p : piece.poles())
        deviation = std::max(deviation, std::fabs(dot(p - origin, side)));
    if (deviation > linearResolution() || deviation + offset + axial * extent > tolerance) return false;
    const Vec3 target = normalized(cross(n, a));
    angle = std::atan2(dot(a, cross(radial, target)), dot(radial, target));
    return true;
}

PlaneSurfaceIntersection intersectPlaneSurface(const Plane &plane, const Surface &surface, const Box &bounds, double tolerance) {
    PlaneSurfaceIntersection out;
    const Vec3 n = plane.frame().zDir(), p0 = plane.frame().origin();
    const double offset = dot(n, p0);
    switch (surface.type()) {
    case SurfaceType::Plane: {
        const Frame3 &other = static_cast<const Plane &>(surface).frame();
        const Vec3 m = other.zDir();
        const Vec3 d = cross(n, m);
        const double sine = norm(d);
        // Quasi paralleli: se dentro la regione i due piani si scostano meno
        // della tolleranza sono lo stesso piano (i piani equivalenti delle
        // B-spline hanno la normale giusta solo all'ultimo bit); altrimenti la
        // retta comune sarebbe lontanissima o non finita.
        const Vec3 extent = bounds.hi - bounds.lo;
        const double size = isFinite(extent) ? norm(extent) : 1.0;
        if (sine <= 1e-12 || sine * size <= tolerance) {
            if (std::fabs(dot(n, other.origin()) - offset) <= tolerance) out.coincident = true;
            return out;
        }
        // Punto comune: combinazione di n e m.
        const double c1 = offset, c2 = dot(m, other.origin()), nm = dot(n, m), det = sine * sine;
        const Vec3 point = ((c1 - c2 * nm) / det) * n + ((c2 - c1 * nm) / det) * m;
        addLine(out, point, d / sine, bounds);
        return out;
    }
    case SurfaceType::Cylinder: {
        const auto &cylinder = static_cast<const CylindricalSurface &>(surface);
        const Frame3 &f = cylinder.frame();
        const Vec3 a = f.zDir(), c = f.origin();
        const double r = cylinder.radius(), na = dot(n, a);
        const Vec3 extent = bounds.hi - bounds.lo;
        const double size = isFinite(extent) ? norm(extent) : 1.0;
        if (std::fabs(na) <= 1e-12 || std::fabs(na) * size <= tolerance) {
            // Piano parallelo all'asse: 0, 1 (tangente) o 2 generatrici.
            const double delta = dot(n, c) - offset;
            if (std::fabs(delta) > r + tolerance) return out;
            if (std::fabs(std::fabs(delta) - r) <= tolerance) {
                out.tangent = true;
                addLine(out, c - delta * n, a, bounds, true);
                return out;
            }
            const Vec3 foot = c - delta * n, m = normalized(cross(a, n));
            const double half = std::sqrt(r * r - delta * delta);
            addLine(out, foot + half * m, a, bounds);
            addLine(out, foot - half * m, a, bounds);
            return out;
        }
        const Vec3 center = c + ((offset - dot(n, c)) / na) * a;
        if (std::fabs(na) >= 1.0 - 1e-15) {
            // Sezione retta: cerchio con gli assi del cilindro (u = t).
            out.curves.push_back(std::make_shared<Circle<3>>(center, f.xDir(), f.yDir(), r));
            out.ranges.push_back({0.0, kTwoPi});
            return out;
        }
        // Sezione obliqua: ellisse E(t) = C + r cos t (e - k a) + r sin t m, con
        // m = a x n / |a x n|, e = m x a, k = (n.e)/(n.a).
        const Vec3 m = normalized(cross(a, n)), e = cross(m, a);
        const double k = dot(n, e) / na;
        const Vec3 major = r * (e - k * a);
        const double majorRadius = norm(major);
        out.curves.push_back(std::make_shared<Ellipse<3>>(center, major / majorRadius, m, majorRadius, r));
        out.ranges.push_back({0.0, kTwoPi});
        return out;
    }
    case SurfaceType::Sphere: {
        const auto &sphere = static_cast<const SphericalSurface &>(surface);
        const Vec3 c = sphere.frame().origin();
        const double R = sphere.radius(), delta = dot(n, c) - offset;
        if (std::fabs(delta) > R + tolerance) return out;
        if (std::fabs(std::fabs(delta) - R) <= tolerance) {
            out.tangent = true;
            return out;
        }
        out.curves.push_back(std::make_shared<Circle<3>>(c - delta * n, plane.frame().xDir(), plane.frame().yDir(),
                                                         std::sqrt(R * R - delta * delta)));
        out.ranges.push_back({0.0, kTwoPi});
        return out;
    }
    case SurfaceType::Extrusion: {
        const auto &extrusion = static_cast<const ExtrusionSurface &>(surface);
        const Vec3 d = extrusion.direction();
        const Curve<3> &base = *extrusion.curve();
        const Interval domain = base.domain();
        const double nd = dot(n, d);
        if (std::fabs(nd) <= 1e-12) {
            // Piano parallelo alla direzione: generatrici nei punti in cui la
            // curva base attraversa il piano.
            const PlaneRoots<3> roots = planeRoots<3>(base, domain, n, offset, tolerance);
            if (!roots.coincident.empty()) {
                out.coincident = true;
                return out;
            }
            for (double u : roots.parameters) {
                // Tangenza della curva base al piano: generatrice di tangenza,
                // a meno che la curva attraversi comunque il piano (flesso).
                if (std::fabs(dot(n, base.derivative(u))) <= 1e-9 * norm(base.derivative(u)) && !crossesPlane(base, domain, u, n, offset)) {
                    out.tangent = true;
                    addLine(out, base.point(u), d, bounds, true);
                    continue;
                }
                if (base.isPeriodic() || extrusion.isUPeriodic()) {
                    // Sulle curve chiuse lo stesso punto puo' comparire a inizio e fine.
                    bool duplicate = false;
                    for (const CurvePtr<3> &curve : out.curves)
                        duplicate = duplicate || distance(static_cast<const Line<3> &>(*curve).origin(), base.point(u)) <= tolerance;
                    if (duplicate) continue;
                }
                auto line = std::make_shared<Line<3>>(base.point(u), d);
                Interval range;
                if (clipLineToBox(line->origin(), line->direction(), bounds, range)) {
                    out.curves.push_back(line);
                    out.ranges.push_back(range);
                }
            }
            return out;
        }
        Interval range;
        out.curves.push_back(obliqueImage(base, domain, n, offset, d, range));
        out.ranges.push_back(range);
        return out;
    }
    case SurfaceType::Revolution: {
        const auto &revolution = static_cast<const RevolutionSurface &>(surface);
        double angle = 0.0;
        if (!revolutionMeridianAngle(plane, revolution, tolerance, angle))
            throw std::domain_error("intersectPlaneSurface: sezione di rivoluzione non meridiana");
        for (double u : {angle, angle + kPi}) {
            auto meridian = revolution.meridian();
            auto placement = Transform3::rotation(revolution.axisPoint(), revolution.axisDirection(), u);
            // Materializza la rotazione nei poli/assi: le SP-curve planari
            // richiedono curve concrete e lo stesso parametro del meridiano.
            for (;;) {
                if (meridian->type() == CurveType::Trimmed)
                    meridian = static_cast<const TrimmedCurve<3> &>(*meridian).basis();
                else if (meridian->type() == CurveType::Transformed) {
                    const auto &placed = static_cast<const TransformedCurve &>(*meridian);
                    placement = placement * placed.transform(); meridian = placed.basis();
                } else break;
            }
            double parameterScale = 1.0;
            out.curves.push_back(transformCurve(meridian, placement, &parameterScale));
            const auto domain = revolution.vDomain();
            out.ranges.push_back({parameterScale * domain.lo, parameterScale * domain.hi});
        }
        return out;
    }
    case SurfaceType::Torus: {
        const auto &torus = static_cast<const ToroidalSurface &>(surface);
        const auto &frame = torus.frame();
        // Solo il piano per l'asse: una sezione spostata o obliqua non e' un cerchio.
        if (std::fabs(dot(n, frame.zDir())) > 1e-14
            || std::fabs(dot(n, frame.origin() - p0)) > 1e-12 * std::max({1.0, torus.majorRadius(), torus.minorRadius()}))
            throw std::domain_error("intersectPlaneSurface: sezione toroidale non meridiana");
        const auto radial = normalized(cross(n, frame.zDir()));
        for (double side : {-1.0, 1.0}) {
            out.curves.push_back(std::make_shared<Circle<3>>(frame.origin() + side * torus.majorRadius() * radial,
                                                            radial, frame.zDir(), torus.minorRadius()));
            out.ranges.push_back({0.0, kTwoPi});
        }
        return out;
    }
    case SurfaceType::Cone: {
        // Solo i casi con curve esatte semplici: piano per il vertice
        // (generatrici) e piano perpendicolare all'asse (cerchio). Le altre
        // sezioni coniche passano dal marching.
        const auto &cone = static_cast<const ConicalSurface &>(surface);
        const Frame3 &f = cone.frame();
        const Vec3 apex = cone.apex();
        const double sa = std::sin(cone.semiAngle()), ca = std::cos(cone.semiAngle());
        if (std::fabs(dot(n, apex) - offset) <= tolerance) {
            // n . g(u) = 0 con g(u) = sin a (cos u X + sin u Y) + cos a Z: la
            // retta vertice + t g(u) sta sul cono (le due falde).
            const double A = sa * dot(n, f.xDir()), B = sa * dot(n, f.yDir()), C = ca * dot(n, f.zDir());
            const double R = std::hypot(A, B);
            if (R <= std::fabs(C) * (1.0 - 1e-12)) {
                out.tangent = true;  // contatto nel solo vertice
                return out;
            }
            auto generatrix = [&](double u) { return sa * (std::cos(u) * f.xDir() + std::sin(u) * f.yDir()) + ca * f.zDir(); };
            const double phi = std::atan2(B, A), cosine = std::max(-1.0, std::min(1.0, -C / R));
            if (std::fabs(cosine) >= 1.0 - 1e-12) {
                out.tangent = true;
                addLine(out, apex, generatrix(phi + (cosine > 0.0 ? 0.0 : kPi)), bounds, true);
                return out;
            }
            const double half = std::acos(cosine);
            addLine(out, apex, generatrix(phi + half), bounds);
            addLine(out, apex, generatrix(phi - half), bounds);
            return out;
        }
        const double na = dot(n, f.zDir());
        if (std::fabs(na) >= 1.0 - 1e-15) {
            const double v = (offset - dot(n, f.origin())) / (na * ca);  // quota lungo la generatrice
            const double radius = cone.referenceRadius() + v * sa;
            if (std::fabs(radius) <= tolerance) {
                out.tangent = true;
                return out;
            }
            out.curves.push_back(std::make_shared<Circle<3>>(f.origin() + v * ca * f.zDir(), f.xDir(), f.yDir(), std::fabs(radius)));
            out.ranges.push_back({0.0, kTwoPi});
            return out;
        }
        throw std::domain_error("intersectPlaneSurface: sezione conica non gestita");
    }
    default:
        throw std::domain_error("intersectPlaneSurface: superficie non gestita");
    }
}

// --- Retta con superficie ----------------------------------------------------------

std::vector<double> intersectLineSurface(const Vec3 &origin, const Vec3 &direction, const Surface &surface, bool &grazing,
                                         double tolerance) {
    grazing = false;
    std::vector<double> result;
    auto quadratic = [&](double a, double b, double c) {
        // a t^2 + b t + c = 0, con a > 0.
        const double disc = b * b - 4.0 * a * c;
        const double scale = b * b + std::fabs(4.0 * a * c);
        if (disc < -1e-12 * scale) return;
        if (disc <= 1e-12 * scale) {
            grazing = true;
            return;
        }
        const double root = std::sqrt(disc), q = -0.5 * (b + (b >= 0.0 ? root : -root));
        result.push_back(q / a);
        result.push_back(c / q);
    };
    switch (surface.type()) {
    case SurfaceType::Plane: {
        const Frame3 &f = static_cast<const Plane &>(surface).frame();
        const double nd = dot(f.zDir(), direction), dist = dot(f.zDir(), f.origin() - origin);
        if (std::fabs(nd) <= 1e-9) {
            grazing = std::fabs(dist) <= tolerance;
            return result;
        }
        result.push_back(dist / nd);
        break;
    }
    case SurfaceType::Cylinder: {
        const auto &cylinder = static_cast<const CylindricalSurface &>(surface);
        const Vec3 a = cylinder.frame().zDir(), w = origin - cylinder.frame().origin();
        const Vec3 wp = w - dot(w, a) * a, dp = direction - dot(direction, a) * a;
        const double r = cylinder.radius();
        if (squaredNorm(dp) <= 1e-18) {
            grazing = std::fabs(norm(wp) - r) <= tolerance;
            return result;
        }
        quadratic(squaredNorm(dp), 2.0 * dot(wp, dp), squaredNorm(wp) - r * r);
        break;
    }
    case SurfaceType::Cone: {
        // La forma tan(a)^2*z^2 perde le radici quando il cono e' quasi
        // piano. Centrare il parametro sul piano del vertice e usare sin/cos
        // mantiene la quadratica ben scalata, anche con falde vicinissime.
        // Non fondere le due radici: solo il ritaglio della faccia decide
        // quale falda appartiene al solido.
        const auto &cone = static_cast<const ConicalSurface &>(surface);
        const Vec3 w = cone.frame().toLocal(origin), d = cone.frame().directionToLocal(direction);
        const long double sn = std::sin(cone.semiAngle()), cs = std::cos(cone.semiAngle());
        const long double ox = w.x(), oy = w.y(), oz = static_cast<long double>(w.z()) + cone.referenceRadius() * cs / sn;
        const long double dx = d.x(), dy = d.y(), dz = d.z();
        // Un cono quasi cilindrico ha il vertice molto lontano: in quel
        // caso conservare l'origine evita una nuova cancellazione delle radici.
        const bool nearFlat = std::fabs(sn) > 0.5L, apexPlane = nearFlat && std::fabs(dz) > 0.25L;
        const long double shift = !nearFlat ? 0.L : apexPlane ? -oz / dz : -(ox*dx + oy*dy + oz*dz);
        const long double x = ox + shift*dx, y = oy + shift*dy, z = apexPlane ? 0.L : oz + shift*dz;
        const long double a = cs*cs*(dx*dx+dy*dy)-sn*sn*dz*dz;
        const long double b = 2*(cs*cs*(x*dx+y*dy)-sn*sn*z*dz);
        const long double c = cs*cs*(x*x+y*y)-sn*sn*z*z;
        const long double eps = 64 * std::numeric_limits<double>::epsilon();
        const long double aScale = cs*cs*(dx*dx+dy*dy)+sn*sn*dz*dz;
        const long double bScale = 2*(cs*cs*(std::fabs(x*dx)+std::fabs(y*dy))+sn*sn*std::fabs(z*dz));
        const long double cScale = cs*cs*(x*x+y*y)+sn*sn*z*z;
        if (std::fabs(a) <= eps*aScale) {
            if (std::fabs(b) > eps*bScale) result.push_back(double(shift-c/b));
            else grazing = std::fabs(std::fabs(cs)*std::hypot(ox,oy)-std::fabs(sn*oz)) <= tolerance;
            break;
        }
        const long double disc = std::fma(b,b,-4*a*c), error = eps*(bScale*bScale+4*aScale*cScale);
        if (disc < -error) break;
        if (disc <= error) { grazing = true; break; }
        const long double root = std::sqrt(disc), q = -0.5L*(b+std::copysign(root,b));
        result.push_back(double(shift+q/a)); result.push_back(double(shift+c/q));
        break;
    }
    case SurfaceType::Sphere: {
        const auto &sphere = static_cast<const SphericalSurface &>(surface);
        const Vec3 w = origin - sphere.frame().origin();
        quadratic(1.0, 2.0 * dot(w, direction), squaredNorm(w) - sphere.radius() * sphere.radius());
        break;
    }
    case SurfaceType::Extrusion: {
        // Piano per la retta parallelo a D: la retta incontra la superficie
        // nei punti in cui la curva base attraversa quel piano.
        const auto &extrusion = static_cast<const ExtrusionSurface &>(surface);
        const Vec3 d = extrusion.direction();
        const Vec3 normal = cross(direction, d);
        const double length = norm(normal);
        if (length <= 1e-9) {
            grazing = true;
            return result;
        }
        const Vec3 unit = normal / length;
        const Curve<3> &base = *extrusion.curve();
        const PlaneRoots<3> roots = planeRoots<3>(base, base.domain(), unit, dot(unit, origin), tolerance);
        if (!roots.coincident.empty()) {
            grazing = true;
            return result;
        }
        std::vector<Vec3> accepted;  // su una curva chiusa inizio e fine sono lo stesso punto
        for (double u : roots.parameters) {
            Vec3 c[2];
            base.evaluate(u, 1, c);
            bool duplicate = false;
            for (const Vec3 &q : accepted) duplicate = duplicate || distance(q, c[0]) <= tolerance;
            if (duplicate) continue;
            accepted.push_back(c[0]);
            if (std::fabs(dot(unit, c[1])) <= 1e-9 * norm(c[1])) grazing = true;
            // C(u) + v D = origin + t direction: minimi quadrati su (t, v).
            const Vec3 rhs = c[0] - origin;
            const double a12 = -dot(direction, d), det = 1.0 - a12 * a12;
            const double b1 = dot(direction, rhs), b2 = -dot(d, rhs);
            result.push_back((b1 - a12 * b2) / det);
        }
        break;
    }
    default: {
        // Cono, toro, rivoluzione, B-spline: il tratto di retta nel box della
        // superficie (per il cono illimitato, la sfera che contiene la parte
        // di interesse non e' nota: si usa l'equazione implicita sulla retta
        // limitata a un intervallo molto ampio).
        Interval range{-1e6, 1e6};
        if (surface.type() != SurfaceType::Cone) {
            Box box;
            if (surface.type() == SurfaceType::Torus) {
                const auto &torus = static_cast<const ToroidalSurface &>(surface);
                box.add(torus.frame().origin());
                box = box.padded(torus.majorRadius() + torus.minorRadius());
            } else if (surface.type() == SurfaceType::CapOffset) {
                const auto &cap = static_cast<const CapOffsetSurface &>(surface);
                box = cap.patchBounds(*cap.basis());
            } else {
                const BSplineSurface nurbs = toBSplineSurface(surface, surface.uDomain(), surface.vDomain());
                for (int i = 0; i < nurbs.uPoleCount(); ++i)
                    for (int j = 0; j < nurbs.vPoleCount(); ++j) box.add(nurbs.pole(i, j));
            }
            if (!clipLineToBox(origin, direction, box.padded(10.0 * tolerance), range)) return result;
        } else {
            const double far = 1e3 * std::max(1.0, norm(origin - static_cast<const ConicalSurface &>(surface).apex()));
            range = {-far, far};
        }
        const Line<3> line(origin, direction);
        bool touching = false;
        const CurveSurfaceIntersection hits = hasImplicitEquation(surface)
                                                  ? implicitCurveSurface(line, range, surface, tolerance, &touching)
                                                  : numericCurveSurface(line, range, surface, tolerance, &touching);
        grazing = touching || !hits.coincident.empty();
        for (double t : hits.parameters) {
            // Tangenza anche se la retta e' quasi tangente nel punto.
            try {
                const SurfaceProjection projection = projectPoint(surface, line.point(t));
                if (std::fabs(dot(surface.normal(projection.u, projection.v), direction)) <= 1e-9) grazing = true;
            } catch (const std::domain_error &) {
                grazing = true;  // punto singolare (vertice del cono, polo)
            }
            result.push_back(t);
        }
        break;
    }
    }
    std::sort(result.begin(), result.end());
    return result;
}


// --- Cilindri generalizzati e curva con superficie ------------------------------------

bool generalizedCylinder(const Surface &surface, GeneralizedCylinder &out) {
    if (surface.type() == SurfaceType::Cylinder) {
        const auto &cylinder = static_cast<const CylindricalSurface &>(surface);
        const Frame3 &f = cylinder.frame();
        out.profile = std::make_shared<Circle<3>>(f.origin(), f.xDir(), f.yDir(), cylinder.radius());
        out.domain = {0.0, kTwoPi};
        out.direction = f.zDir();
        out.periodic = true;
        return true;
    }
    if (surface.type() == SurfaceType::Extrusion) {
        const auto &extrusion = static_cast<const ExtrusionSurface &>(surface);
        out.profile = extrusion.curve();
        out.domain = extrusion.uDomain();
        out.direction = extrusion.direction();
        out.periodic = extrusion.isUPeriodic();
        return true;
    }
    return false;
}

PlanarImage planarImage(const Curve<3> &curve, const Interval &range, const Frame3 &frame) {
    PlanarImage out;
    auto local = [&](const Vec3 &p) {
        const Vec3 q = frame.toLocal(p);
        return Vec2(q.x(), q.y());
    };
    auto localDirection = [&](const Vec3 &d) {
        const Vec3 q = frame.directionToLocal(d);
        return Vec2(q.x(), q.y());
    };
    auto mapSpline = [&](const BSplineCurve<3> &spline) {
        std::vector<Vec2> poles;
        for (const Vec3 &pole : spline.poles()) poles.push_back(local(pole));
        return std::make_shared<BSplineCurve<2>>(spline.degree(), spline.knots(), std::move(poles), spline.weights());
    };
    switch (curve.type()) {
    case CurveType::Line: {
        const auto &line = static_cast<const Line<3> &>(curve);
        const Vec2 direction = localDirection(line.direction());
        const double k = norm(direction);
        if (k <= 1e-12) {
            out.point = local(line.origin());
            out.range = range;
            out.toCurve = [](double t) { return t; };
            return out;
        }
        out.curve = std::make_shared<Line<2>>(local(line.origin()), direction / k);
        out.range = {range.lo * k, range.hi * k};
        out.toCurve = [k](double s) { return s / k; };
        return out;
    }
    case CurveType::Circle:
    case CurveType::Ellipse: {
        Vec3 center, x, y;
        double rx, ry;
        if (curve.type() == CurveType::Circle) {
            const auto &c = static_cast<const Circle<3> &>(curve);
            center = c.center(), x = c.xAxis(), y = c.yAxis(), rx = ry = c.radius();
        } else {
            const auto &e = static_cast<const Ellipse<3> &>(curve);
            center = e.center(), x = e.xAxis(), y = e.yAxis(), rx = e.xRadius(), ry = e.yRadius();
        }
        if (std::fabs(dot(cross(x, y), frame.zDir())) >= 1.0 - 1e-12) {
            // Conica in un piano parallelo: resta una conica, stesso parametro.
            const Vec2 c2 = local(center), x2 = localDirection(x), y2 = localDirection(y);
            if (curve.type() == CurveType::Circle) out.curve = std::make_shared<Circle<2>>(c2, x2, y2, rx);
            else out.curve = std::make_shared<Ellipse<2>>(c2, x2, y2, rx, ry);
            out.range = range;
            out.toCurve = [](double t) { return t; };
            return out;
        }
        auto spline = std::make_shared<BSplineCurve<3>>(
            curve.type() == CurveType::Circle ? toBSpline(static_cast<const Circle<3> &>(curve), range.lo, range.hi)
                                              : toBSpline(static_cast<const Ellipse<3> &>(curve), range.lo, range.hi));
        out.curve = mapSpline(*spline);
        out.range = spline->domain();
        // Il parametro NURBS non e' l'angolo: lo si ricava dal punto 3D.
        out.toCurve = [spline, center, x, y, rx, ry, range](double s) {
            const Vec3 d = spline->point(s) - center;
            const double theta = std::atan2(dot(d, y) / ry, dot(d, x) / rx);
            return range.clamp(theta + kTwoPi * std::ceil((range.lo - 1e-9 - theta) / kTwoPi));
        };
        return out;
    }
    case CurveType::BSpline:
        out.curve = mapSpline(static_cast<const BSplineCurve<3> &>(curve));
        out.range = range;
        out.toCurve = [](double t) { return t; };
        return out;
    case CurveType::Trimmed:
        return planarImage(*static_cast<const TrimmedCurve<3> &>(curve).basis(), range, frame);
    case CurveType::Transformed: {
        // Componi la posa con la vista prima di trasformare i poli: arrotondarli
        // in coordinate mondo può perdere componenti piccole della curva locale.
        const auto &transformed = static_cast<const TransformedCurve &>(curve);
        const Transform3 relative = Transform3::translation(-frame.origin()) * transformed.transform();
        const Transform3 viewAxes = Transform3::fromFrame(
            Frame3::fromAxes({}, frame.xDir(), frame.yDir(), frame.zDir())).inverted();
        double scale = 1.0;
        const auto mapped = transformCurve(transformed.basis(), viewAxes * relative, &scale);
        out = planarImage(*mapped, {range.lo * scale, range.hi * scale}, Frame3{});
        const auto toCurve = out.toCurve;
        out.toCurve = [toCurve, scale](double t) { return toCurve(t) / scale; };
        return out;
    }
    default:
        throw std::domain_error("planarImage: tipo di curva non gestito");
    }
}

Frame3 normalFrame(const Vec3 &direction, const Vec3 &origin) {
    int smallest = 0;
    for (int i = 1; i < 3; ++i)
        if (std::fabs(direction[i]) < std::fabs(direction[smallest])) smallest = i;
    Vec3 reference;
    reference[smallest] = 1.0;
    return Frame3(origin, direction, reference);
}

CurveSurfaceIntersection intersectCurveSurface(const Curve<3> &curve, const Interval &range, const Surface &surface,
                                               double tolerance) {
    CurveSurfaceIntersection out;
    if (surface.type() == SurfaceType::Plane) {
        const Frame3 &f = static_cast<const Plane &>(surface).frame();
        const PlaneRoots<3> roots = planeRoots<3>(curve, range, f.zDir(), dot(f.zDir(), f.origin()), tolerance);
        out.parameters = roots.parameters;
        out.coincident = roots.coincident;
        return out;
    }
    if (hasImplicitEquation(surface)) return implicitCurveSurface(curve, range, surface, tolerance);
    GeneralizedCylinder cylinder;
    if (!generalizedCylinder(surface, cylinder)) return numericCurveSurface(curve, range, surface, tolerance);
    // Un punto sta sulla superficie se la sua proiezione lungo D sta sulla sezione.
    const Frame3 frame = normalFrame(cylinder.direction, cylinder.profile->point(cylinder.domain.lo));
    const PlanarImage image = planarImage(curve, range, frame);
    const PlanarImage section = planarImage(*cylinder.profile, cylinder.domain, frame);
    if (!image.curve) {
        if (projectPoint(*section.curve, image.point, section.range).distance <= tolerance) out.coincident.push_back(range);
        return out;
    }
    // La proiezione puo' sovrapporre punti diversi della curva (un cerchio in
    // un piano parallelo a D si proietta in un segmento percorso due volte).
    const CurveCurveIntersection hits = intersectCurves(*image.curve, image.range, *section.curve, section.range, tolerance, true);
    for (const CurveCurvePoint &p : hits.points) out.parameters.push_back(range.clamp(image.toCurve(p.s)));
    std::sort(out.parameters.begin(), out.parameters.end());
    if (hits.overlap) {
        // Tratti comuni: tra due parametri consecutivi, se il punto medio sta sulla superficie.
        std::vector<double> ends{range.lo};
        ends.insert(ends.end(), out.parameters.begin(), out.parameters.end());
        ends.push_back(range.hi);
        for (std::size_t i = 0; i + 1 < ends.size(); ++i) {
            if (ends[i + 1] - ends[i] <= 1e-12 * std::max(1.0, range.length())) continue;
            const Vec3 middle = curve.point(0.5 * (ends[i] + ends[i + 1]));
            if (projectPoint(*section.curve, Vec2(frame.toLocal(middle).x(), frame.toLocal(middle).y()), section.range).distance <= tolerance)
                out.coincident.push_back({ends[i], ends[i + 1]});
        }
        out.parameters.erase(std::remove_if(out.parameters.begin(), out.parameters.end(), [&](double t) {
            for (const Interval &piece : out.coincident)
                if (t > piece.lo && t < piece.hi) return true;
            return false;
        }), out.parameters.end());
    }
    return out;
}

}

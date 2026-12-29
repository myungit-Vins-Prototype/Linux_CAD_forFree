#include "cad_sketch_edit.h"

#include <QHash>
#include <QSet>

#include "cad_constraints.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

#include "cad_curve_solver.h"
#include "cad_kernel.h"
#include "fk_curve.h"
#include "fk_curve_algo.h"
#include "fk_intersect.h"
#include "fk_bspline.h"
#include "fk_nurbs.h"

namespace ForgeCad {
namespace {

double connectionTolerance() { return sketchConnectionTolerance(); }
constexpr double kIntersectionTolerance = 1.e-9;
constexpr double kTwoPi = 2.0 * M_PI;

double length(const QPointF &p) { return std::hypot(p.x(), p.y()); }
double distance(const QPointF &a, const QPointF &b) { return length(b - a); }
double cross(const QPointF &a, const QPointF &b) { return a.x() * b.y() - a.y() * b.x(); }
Kernel::Vec2 toVec(const QPointF &p) { return Kernel::Vec2(p.x(), p.y()); }
QPointF toPoint(const Kernel::Vec2 &p) { return QPointF(p.x(), p.y()); }

// Angolo riportato in [base, base + 2 pi).
double wrapAngle(double angle, double base) {
    double a = std::fmod(angle - base, kTwoPi);
    if (a < 0.0) a += kTwoPi;
    return base + a;
}

enum class Shape { Segment, Arc, Circle, Ellipse, Nurbs, Spline, Other };

// Geometria esatta di un'entita' nel suo parametro naturale: lunghezza
// d'arco sul segmento (da `start`), angolo su archi e cerchi, parametro
// della B-spline (un'unita' per tratto di Bezier) sulle spline.
struct Geometry {
    Shape shape = Shape::Other;
    Kernel::CurvePtr<2> basis;
    double first = 0.0, last = 0.0;
    QPointF start, end;
    QPointF center;
    double radius = 0.0;

    bool valid() const { return basis != nullptr; }
    bool closed() const { return shape == Shape::Circle || shape == Shape::Ellipse; }
    QPointF value(double t) const { return toPoint(basis->point(t)); }
    // Agli estremi i punti dell'entita', non ricalcolati.
    QPointF point(double t) const {
        if (!closed() && t == first) return start;
        if (!closed() && t == last) return end;
        return value(t);
    }
    Kernel::ProfileSegment bounded() const { return {basis, {first, last}}; }
};

Geometry geometryOf(const SketchObject &sketch, SketchEntity entity) {
    Geometry g;
    try {
        if (entity.kind == 0 && entity.index >= 0 && entity.index < sketch.segments.size()) {
            const SketchSegment &segment = sketch.segments.at(entity.index);
            const double l = distance(segment.first, segment.second);
            if (l <= connectionTolerance()) return g;
            const QPointF u = (segment.second - segment.first) / l;
            g.shape = Shape::Segment;
            g.basis = std::make_shared<Kernel::Line<2>>(toVec(segment.first), toVec(u));
            g.first = 0.0;
            g.last = l;
            g.start = segment.first;
            g.end = segment.second;
            return g;
        }
        if (entity.kind != 1 || entity.index < 0 || entity.index >= sketch.curves.size()) return g;
        const CurveObject &curve = sketch.curves.at(entity.index);
        if (curve.tool == DrawingTool::Arc && curve.controlPoints.size() >= 3) {
            // Come curveGeometry: raggio dal punto iniziale, angolo finale dal terzo punto, verso antiorario.
            const QPointF center = curve.controlPoints.at(0), start = curve.controlPoints.at(1), end = curve.controlPoints.at(2);
            const double r = distance(center, start);
            if (r <= connectionTolerance() || distance(center, end) <= connectionTolerance()) return g;
            const double a0 = std::atan2(start.y() - center.y(), start.x() - center.x());
            double a1 = std::atan2(end.y() - center.y(), end.x() - center.x());
            while (a1 <= a0 + 1e-12) a1 += kTwoPi;
            g.shape = Shape::Arc;
            g.basis = std::make_shared<Kernel::Circle<2>>(Kernel::makeCircle(toVec(center), r));
            g.first = a0;
            g.last = a1;
            g.center = center;
            g.radius = r;
            g.start = start;
            g.end = g.value(a1);
            return g;
        }
        if (curve.tool == DrawingTool::Circle && curve.controlPoints.size() >= 2) {
            const QPointF center = curve.controlPoints.at(0);
            const double r = distance(center, curve.controlPoints.at(1));
            if (r <= connectionTolerance()) return g;
            g.shape = Shape::Circle;
            g.basis = std::make_shared<Kernel::Circle<2>>(Kernel::makeCircle(toVec(center), r));
            g.first = 0.0;
            g.last = kTwoPi;
            g.center = center;
            g.radius = r;
            return g;
        }
        const bool ellipse = curve.tool == DrawingTool::Ellipse || curve.tool == DrawingTool::EllipseExtremes;
        if (ellipse || curve.tool == DrawingTool::Nurbs || curve.tool == DrawingTool::Converted) {
            const auto pieces = curveGeometry(curve);
            if (pieces.size() != 1 || (!ellipse && pieces.front().curve->type() != Kernel::CurveType::BSpline)) return g;
            g.shape = ellipse ? Shape::Ellipse : Shape::Nurbs;
            g.basis = pieces.front().curve;
            g.first = pieces.front().range.lo;
            g.last = pieces.front().range.hi;
            g.start = g.value(g.first);
            g.end = g.value(g.last);
            return g;
        }
        if (curve.tool == DrawingTool::Spline) {
            const std::vector<Kernel::ProfileSegment> pieces = curveGeometry(curve);
            if (pieces.size() != 1) return g;
            g.shape = Shape::Spline;
            g.basis = pieces.front().curve;
            g.first = 0.0;
            g.last = double(curve.controlPoints.size() - 1);
            g.start = curve.controlPoints.front();
            g.end = curve.controlPoints.back();
            return g;
        }
    } catch (const std::exception &) {
        return {};
    }
    return g;
}

struct CuttingEdge {
    SketchEntity entity;
    Kernel::ProfileSegment span;
};

// Bordi di taglio: tutte le altre entita' (anche di costruzione).
std::vector<CuttingEdge> cutters(const SketchObject &sketch, SketchEntity except) {
    std::vector<CuttingEdge> result;
    for (int index = 0; index < sketch.segments.size(); ++index) {
        if (except.kind == 0 && except.index == index) continue;
        const SketchSegment &segment = sketch.segments.at(index);
        const double l = distance(segment.first, segment.second);
        if (l <= connectionTolerance()) continue;
        result.push_back({{0, index}, {std::make_shared<Kernel::Line<2>>(
            toVec(segment.first), toVec(segment.second - segment.first)), {0.0, l}}});
    }
    for (int index = 0; index < sketch.curves.size(); ++index) {
        if (except.kind == 1 && except.index == index) continue;
        for (Kernel::ProfileSegment &curve : curveGeometry(sketch.curves.at(index)))
            result.push_back({{1, index}, std::move(curve)});
    }
    return result;
}

// Parametro di un punto dell'entita' (per rette e cerchi in forma chiusa).
double parameterOf(const Geometry &g, const QPointF &p, double curveParameter) {
    switch (g.shape) {
    case Shape::Segment: {
        const QPointF u = (g.end - g.start) / distance(g.start, g.end);
        return std::clamp(QPointF::dotProduct(p - g.start, u), g.first, g.last);
    }
    case Shape::Arc:
    case Shape::Circle:
        return wrapAngle(std::atan2(p.y() - g.center.y(), p.x() - g.center.x()), g.first);
    default:
        return std::clamp(curveParameter, g.first, g.last);
    }
}

struct Crossing {
    double parameter;
    SketchEntity cutter;
};

// Intersezioni ordinate e deduplicate, con l'identità dell'entità raggiunta.
QVector<Crossing> crossings(const Geometry &g, const std::vector<CuttingEdge> &others,
                            const QHash<int, double> &lineContacts = {}) {
    QVector<Crossing> hits;
    const Kernel::ProfileSegment curve = g.bounded();
    for (const CuttingEdge &other : others) {
        if (other.entity.kind == 0) {
            const auto contact = lineContacts.constFind(other.entity.index);
            if (contact != lineContacts.cend()) {
                // Il vincolo definisce una radice doppia. Due radici
                // numeriche ai suoi lati non delimitano un nuovo tratto.
                if (contact.value() <= g.last) hits.append({contact.value(), other.entity});
                continue;
            }
        }
        try {
            const auto result = Kernel::intersectCurves(*curve.curve, curve.range, *other.span.curve, other.span.range, kIntersectionTolerance);
            for (const auto &point : result.points)
                hits.append(Crossing{parameterOf(g, toPoint(point.point), point.s), other.entity});
        } catch (const std::exception &) {
        }
    }
    std::stable_sort(hits.begin(), hits.end(), [](const Crossing &a, const Crossing &b) { return a.parameter < b.parameter; });
    QVector<Crossing> unique;
    for (const Crossing &hit : hits) {
        const QPointF p = g.value(hit.parameter);
        if (!g.closed() && (distance(p, g.start) <= connectionTolerance() || distance(p, g.end) <= connectionTolerance())) continue;
        if (!unique.isEmpty() && distance(g.value(unique.back().parameter), p) <= connectionTolerance()) continue;
        unique.append(hit);
    }
    if (g.closed() && unique.size() > 1 &&
        distance(g.value(unique.front().parameter), g.value(unique.back().parameter)) <= connectionTolerance()) unique.removeLast();
    return unique;
}

// Parametro del punto dell'entita' piu' vicino a `p`.
double project(const Geometry &g, const QPointF &p) {
    switch (g.shape) {
    case Shape::Segment:
        return parameterOf(g, p, 0.0);
    case Shape::Circle:
        return parameterOf(g, p, 0.0);
    case Shape::Arc: {
        const double t = parameterOf(g, p, 0.0);
        if (t <= g.last) return t;
        // Fuori dall'arco: l'estremo angolarmente piu' vicino.
        return t - g.last < g.first + kTwoPi - t ? g.last : g.first;
    }
    default: {
        double best = distance(p, g.start) <= distance(p, g.end) ? g.first : g.last;
        double bestDistance = std::min(distance(p, g.start), distance(p, g.end));
        try {
            const Kernel::CurveProjection<2> projection = Kernel::projectPoint(*g.basis, toVec(p), {g.first, g.last});
            if (projection.distance < bestDistance) best = projection.parameter;
        } catch (const std::exception &) {
        }
        return best;
    }
    }
}

// Tratto [a, b] di [0, 1] di una Bezier cubica, esatto (de Casteljau). Le
// combinazioni (1 - t) p + t q danno i punti estremi esatti per t = 0 e 1.
using Bezier = std::array<QPointF, 4>;

QPointF mix(const QPointF &p, const QPointF &q, double t) { return (1.0 - t) * p + t * q; }

void splitBezier(const Bezier &p, double t, Bezier &left, Bezier &right) {
    const QPointF p01 = mix(p[0], p[1], t), p12 = mix(p[1], p[2], t), p23 = mix(p[2], p[3], t);
    const QPointF p012 = mix(p01, p12, t), p123 = mix(p12, p23, t);
    const QPointF p0123 = mix(p012, p123, t);
    left = {p[0], p01, p012, p0123};
    right = {p0123, p123, p23, p[3]};
}

Bezier bezierPart(const Bezier &p, double a, double b) {
    Bezier left = p, right, unused;
    if (b < 1.0) splitBezier(p, b, left, unused);
    if (a <= 0.0) return left;
    splitBezier(left, a / b, unused, right);
    return right;
}

// Tratto [lo, hi] (parametri della B-spline) di una spline dello schizzo: i
// tratti di Bezier che lo coprono, ristretti. Stessa curva, stesso tipo.
CurveObject splineRange(const CurveObject &curve, double lo, double hi, QVector<double> &knots) {
    const int pieces = curve.controlPoints.size() - 1;
    QVector<Bezier> parts;
    for (int k = std::max(0, int(std::floor(lo))); k < pieces && double(k) < hi; ++k) {
        const double a = std::max(lo - k, 0.0), b = std::min(hi - k, 1.0);
        if (b - a <= 1e-12) continue;
        const Bezier bezier{curve.controlPoints.at(k), curve.tangentHandles.at(k).second,
                            curve.tangentHandles.at(k + 1).first, curve.controlPoints.at(k + 1)};
        parts.append(bezierPart(bezier, a, b));
        if (knots.isEmpty()) knots.append(std::max(lo, double(k)));
        knots.append(std::min(hi, double(k + 1)));
    }
    CurveObject result;
    result.tool = DrawingTool::Spline;
    result.construction = curve.construction;
    for (int k = 0; k < parts.size(); ++k) {
        const Bezier &part = parts.at(k);
        const QPointF in = k == 0 ? 2.0 * part[0] - part[1] : parts.at(k - 1)[2];
        result.controlPoints.append(part[0]);
        result.tangentHandles.append({in, part[1]});
    }
    if (!parts.isEmpty()) {
        const Bezier &part = parts.back();
        result.controlPoints.append(part[3]);
        result.tangentHandles.append({part[2], 2.0 * part[3] - part[2]});
    }
    return result;
}

// Un tratto di un'entita' come entita' nuova dello stesso tipo (un cerchio
// o un arco danno un arco).
struct Piece {
    bool segment = true;
    SketchSegment line;
    CurveObject curve;
    double lo = 0.0, hi = 0.0;
    QVector<double> knots, scales;
};

Piece pieceOf(const SketchObject &sketch, SketchEntity entity, const Geometry &g, double lo, double hi) {
    Piece piece;
    piece.lo = lo;
    piece.hi = hi;
    piece.knots = {lo, hi};
    if (g.shape == Shape::Segment) {
        piece.line = {g.point(lo), g.point(hi)};
        return piece;
    }
    piece.segment = false;
    const CurveObject &source = sketch.curves.at(entity.index);
    if (g.shape == Shape::Spline) {
        piece.knots.clear();
        piece.curve = splineRange(source, lo, hi, piece.knots);
        return piece;
    }
    if (g.shape == Shape::Ellipse || g.shape == Shape::Nurbs) {
        // Conica razionale esatta; nei tagli successivi si rifilano i poli
        // omogenei senza approssimare l'arco con una spline polinomiale.
        Kernel::BSplineCurve<2> spline = g.shape == Shape::Ellipse
            ? Kernel::toBSpline(static_cast<const Kernel::Ellipse<2>&>(*g.basis), lo, hi)
            : static_cast<const Kernel::BSplineCurve<2>&>(*g.basis);
        std::vector<Kernel::Vec3> poles;
        for (const auto &p : spline.poles()) poles.emplace_back(p.x(), p.y(), 0.0);
        const Kernel::BSplineCurve<3> lifted(spline.degree(), spline.knots(), poles, spline.weights());
        std::vector<double> scales;
        const auto spans = Kernel::standardBezierPieces(lifted,
            g.shape == Shape::Ellipse ? spline.domain() : Kernel::Interval{lo, hi}, 0, &scales);
        const auto trimmed = Kernel::joinBezierPieces(spans);
        piece.knots = {spans.front().domain().lo};
        for (const auto &span : spans) piece.knots.append(span.domain().hi);
        piece.scales = QVector<double>(scales.cbegin(), scales.cend());
        // Il tratto di una curva derivata resta una curva derivata (poli nascosti).
        piece.curve.tool = source.tool == DrawingTool::Converted ? DrawingTool::Converted : DrawingTool::Nurbs;
        piece.curve.construction = source.construction;
        piece.curve.degree = trimmed.degree();
        for (const auto &p : trimmed.poles()) piece.curve.controlPoints.append(QPointF(p.x(), p.y()));
        for (double w : trimmed.weights()) piece.curve.weights.append(w);
        for (double t : trimmed.knots()) piece.curve.knots.append(t);
        return piece;
    }
    piece.curve.tool = DrawingTool::Arc;
    piece.curve.construction = source.construction;
    piece.curve.controlPoints = {g.center, g.point(lo), g.point(hi)};
    return piece;
}

// Punto `point` di un'entita' come nei vincoli di coincidenza.
bool constraintPoint(const SketchObject &sketch, int kind, int element, int point, QPointF &out) {
    if (kind == 0) {
        if (element < 0 || element >= sketch.segments.size() || point < 0 || point > 1) return false;
        out = point == 0 ? sketch.segments.at(element).first : sketch.segments.at(element).second;
        return true;
    }
    if (element < 0 || element >= sketch.curves.size()) return false;
    const QVector<QPointF> &points = sketch.curves.at(element).controlPoints;
    if (point < 0 || point >= points.size()) return false;
    out = points.at(point);
    return true;
}

// Estremi di un'entita' (indici nei vincoli di coincidenza).
QVector<int> endPoints(const SketchObject &sketch, SketchEntity entity) {
    if (entity.kind == 0) return {0, 1};
    const CurveObject &curve = sketch.curves.at(entity.index);
    if (curve.tool == DrawingTool::Arc) return {1, 2};
    if ((curve.tool == DrawingTool::Spline || curve.tool == DrawingTool::Nurbs || curve.tool == DrawingTool::Converted) && curve.controlPoints.size() >= 2)
        return {0, int(curve.controlPoints.size()) - 1};
    return {};
}

void lostConstraint(QString *warning, const SketchConstraint &c) {
    if (!warning) return;
    QString text = constraintName(c.type);
    if (isDimension(c.type)) text += QStringLiteral(" (%1)").arg(c.value, 0, 'g', 12);
    if (warning->isEmpty()) *warning = QStringLiteral("Vincoli rimossi: ");
    else *warning += QStringLiteral(", ");
    *warning += text;
}

int supportIndex(const SketchObject &sketch, SketchEntity e) {
    for (int i = 0; i < sketch.supportGroups.size(); ++i) {
        const auto &group = sketch.supportGroups.at(i);
        if (group.kind == e.kind && group.members.contains(e.index)) return i;
    }
    return -1;
}

bool supportMember(const SketchObject &sketch, SketchEntity e) {
    if (e.index < 0 || (e.kind != 0 && e.kind != 1) || sketch.isDivisionPart(e.kind, e.index)
        || isLinkedSketchEntity(sketch, e.kind, e.index)) return false;
    if (e.kind == 0) return e.index < sketch.segments.size();
    return e.index < sketch.curves.size() && sketch.curves.at(e.index).tool == DrawingTool::Arc
        && sketch.curves.at(e.index).controlPoints.size() == 3;
}

// Solo proprietà del supporto. Gli estremi, la lunghezza di un tratto e i
// contatti limitati non identificano un altro punto dopo la cancellazione.
void transferSupport(SketchObject &sketch, int kind, int source, int destination) {
    using T = ConstraintType;
    const auto belongs = [&](const ConstraintRef &r) { return r.kind == kind && r.element == source; };
    for (auto &c : sketch.geometricConstraints) {
        const auto transfer = [&](ConstraintRef &r, int side) {
            if (!belongs(r)) return;
            if (r.point >= 0) {
                if (kind == 1 && r.point == 0) r.element = destination;
                return;
            }
            if (kind == 1) {
                if (c.type != T::Radius && c.type != T::Diameter && c.type != T::Tangent && c.type != T::Concentric
                    && c.type != T::Equal && !(c.type == T::PointOnCurve && c.value == 0.)
                    && !circularExtremumDimension(c.type)) return;
            } else {
                if (c.type == T::Angle) {
                    const auto &a = sketch.segments.at(source), &b = sketch.segments.at(destination);
                    if (QPointF::dotProduct(a.second - a.first, b.second - b.first) < 0.) c.angleSides ^= side;
                } else if (c.type != T::Horizontal && c.type != T::Vertical && c.type != T::Parallel
                        && c.type != T::Perpendicular && c.type != T::Collinear && c.type != T::Tangent
                        && c.type != T::AxisRadius && c.type != T::AxisDiameter
                        && !(c.type == T::Distance && c.second.kind >= 0)
                        && !(c.type == T::PointOnCurve && c.value == 0.)
                        && !(c.type == T::Symmetric && side == 0)) return;
            }
            r.element = destination;
        };
        transfer(c.first, 1);
        transfer(c.second, 2);
        transfer(c.third, 0);
        if (c.type == T::Pattern) {
            transfer(c.pattern.center, 0);
            if (kind == 0)
                for (auto *r : {&c.pattern.direction, &c.pattern.direction2, &c.pattern.axis})
                    if (belongs(*r)) r->element = destination;
        }
    }
}

void compactSupportGroups(SketchObject &sketch, const QVector<int> &segments, const QVector<int> &curves) {
    for (auto it = sketch.supportGroups.begin(); it != sketch.supportGroups.end();) {
        const auto &map = it->kind ? curves : segments;
        auto &members = it->members;
        const auto next = std::find_if(members.cbegin(), members.cend(), [&](int i) { return map.value(i, -1) >= 0; });
        if (next != members.cend())
            for (int i : std::as_const(members))
                if (map.value(i, -1) < 0) transferSupport(sketch, it->kind, i, *next);
        for (auto &i : members) i = map.value(i, -1);
        members.removeAll(-1);
        if (members.size() < 2) it = sketch.supportGroups.erase(it);
        else ++it;
    }
}

// Vincoli delle entita' toccate: restano quelli ancora soddisfatti (per
// esempio un segmento accorciato resta orizzontale); si aggiungono le
// coincidenze dei loro estremi con i punti delle altre entita'.
void refreshCoincidences(SketchObject &sketch, const QVector<SketchEntity> &touched, QString *warning = nullptr) {
    auto isTouched = [&](const ConstraintRef &r) {
        for (const SketchEntity &e : touched)
            if (e.kind == r.kind && e.index == r.element) return true;
        return false;
    };
    QVector<SketchConstraint> kept;
    for (const SketchConstraint &c : sketch.geometricConstraints) {
        if ((isTouched(c.first) || isTouched(c.second)) && constraintError(sketch, c) > connectionTolerance()) {
            lostConstraint(warning, c);
            continue;
        }
        kept.append(c);
    }
    auto exists = [&](const ConstraintRef &a, const ConstraintRef &b) {
        for (const SketchConstraint &k : kept)
            if (k.type == ConstraintType::Coincident && ((k.first == a && k.second == b) || (k.first == b && k.second == a))) return true;
        return false;
    };
    for (const SketchEntity &entity : touched) {
        for (int end : endPoints(sketch, entity)) {
            QPointF p;
            if (!constraintPoint(sketch, entity.kind, entity.index, end, p)) continue;
            const ConstraintRef here{entity.kind, entity.index, end};
            auto add = [&](const ConstraintRef &other) {
                if (exists(here, other)) return;
                SketchConstraint c;
                c.type = ConstraintType::Coincident;
                c.first = here;
                c.second = other;
                kept.append(c);
            };
            for (int other = 0; other < sketch.segments.size(); ++other) {
                if (entity.kind == 0 && other == entity.index) continue;
                for (int k = 0; k < 2; ++k) {
                    const QPointF q = k == 0 ? sketch.segments.at(other).first : sketch.segments.at(other).second;
                    if (distance(p, q) <= connectionTolerance()) add({0, other, k});
                }
            }
            for (int other = 0; other < sketch.curves.size(); ++other) {
                if (entity.kind == 1 && other == entity.index) continue;
                const QVector<QPointF> &points = sketch.curves.at(other).controlPoints;
                // I poli interni di NURBS e curve derivate non sono punti della curva.
                const auto tool = sketch.curves.at(other).tool;
                const bool controlPolygon = tool == DrawingTool::Converted || tool == DrawingTool::Nurbs;
                for (int k = 0; k < points.size(); ++k)
                    if ((!controlPolygon || k == 0 || k == points.size() - 1) && distance(p, points.at(k)) <= connectionTolerance()) add({1, other, k});
            }
        }
    }
    sketch.geometricConstraints = kept;
}

void appendSegment(SketchObject &sketch, const SketchSegment &segment, int constraint, double angle, bool construction) {
    // Gli schizzi senza dati storici possono avere vettori più corti.
    const auto count = sketch.segments.size();
    sketch.constraints.resize(count, -1);
    sketch.segmentLengths.resize(count, 0.);
    sketch.segmentAngles.resize(count, -1.);
    sketch.segments.append(segment);
    sketch.constraints.append(constraint);
    sketch.segmentLengths.append(0.0);
    sketch.segmentAngles.append(angle);
    if (construction) sketch.constructionSegments.append(sketch.segments.size() - 1);
}

// L'entita' sostituita dai suoi tratti (il primo al suo posto, gli altri in
// fondo) o eliminata se non ce ne sono. Restituisce la mappa dei segmenti.
void mapRetainedPoints(SketchPointRemap &map, SketchEntity target, const Geometry &geometry,
                       const CurveObject &original, const Piece &piece) {
    const auto set = [&](int from, int to) { map.points[from] = {target.kind, target.index, to}; };
    if (geometry.shape == Shape::Ellipse) return;
    if (geometry.shape == Shape::Spline) {
        if (piece.knots.isEmpty()) return;
        const double lower = piece.knots.front(), upper = piece.knots.back();
        const int first = int(std::ceil(lower));
        const int last = int(std::floor(upper));
        for (int node = first; node <= last; ++node) {
            const int newNode = node - int(std::floor(lower));
            set(node, newNode);
            // Le maniglie della campata toccata da un taglio cambiano lunghezza.
            if (node > 0 && node - 1 >= lower)
                map.handles[2 * node] = {target.kind, target.index, handlePoint(newNode, 0)};
            if (node + 1 < original.controlPoints.size() && node + 1 <= upper)
                map.handles[2 * node + 1] = {target.kind, target.index, handlePoint(newNode, 1)};
        }
        return;
    }
    if ((geometry.shape == Shape::Arc || geometry.shape == Shape::Circle) && !map.points[0].isPoint()) set(0, 0);
    if (geometry.closed()) return;
    const int first = geometry.shape == Shape::Arc ? 1 : 0;
    const int oldLast = target.kind == 0 ? 1 : int(original.controlPoints.size()) - 1;
    const int newLast = target.kind == 0 ? 1 : int(piece.curve.controlPoints.size()) - 1;
    // Un polo terminale di una NURBS non bloccata ai nodi estremi non è
    // necessariamente l'estremo della curva.
    if (piece.lo == geometry.first && (geometry.shape != Shape::Nurbs || original.controlPoints.front() == geometry.start))
        set(first, first);
    if (piece.hi == geometry.last && (geometry.shape != Shape::Nurbs || original.controlPoints.back() == geometry.end))
        set(oldLast, newLast);
}

// Il lato conserva la sua identità nel poligono anche quando diventa più
// segmenti. I limiti dei frammenti sono frazioni del singolo lato originario.
void replacePolygonSide(SketchPointRemap &map, SketchEntity side, QVector<SketchPathFragment> fragments,
                        double length, const QVector<int> &segmentMap = {}) {
    const auto original = std::find_if(map.path.cbegin(), map.path.cend(), [&](const auto &fragment) {
        return fragment.entity.index == side.index;
    });
    const int part = original->sourcePart;
    map.path.removeAt(original - map.path.cbegin());
    for (auto &fragment : fragments) {
        fragment.sourcePart = part;
        for (double &knot : fragment.knots) knot /= length;
    }
    if (!segmentMap.isEmpty()) {
        for (auto &fragment : map.path) fragment.entity.index = segmentMap.at(fragment.entity.index);
        map.points[1].element = segmentMap.at(map.points.at(1).element);
    }
    map.path += fragments;
}

QVector<int> replaceWithPieces(SketchObject &sketch, SketchEntity entity, const Geometry &geometry,
                               const QVector<Piece> &pieces, QVector<SketchEntity> &touched, SketchEditResult &result,
                               QVector<int> *curveMap) {
    if (pieces.isEmpty()) {
        QSet<int> segments, curves;
        (entity.kind == 0 ? segments : curves).insert(entity.index);
        auto segmentMap = removeSketchEntities(sketch, segments, curves, curveMap, &result.warning);
        if (result.pointMap.pathEdited)
            replacePolygonSide(result.pointMap, entity, {}, geometry.last, segmentMap);
        return segmentMap;
    }
    const CurveObject original = entity.kind == 1 ? sketch.curves.at(entity.index) : CurveObject{};
    // Su retta e cerchio il primo intervallo conservato eredita lo slot
    // e la sorgente di profilo. Gli altri ricevono ID distinti in coda.
    const bool shared = geometry.shape == Shape::Segment || geometry.shape == Shape::Arc || geometry.shape == Shape::Circle;
    if (!shared && (pieces.size() > 1 || (entity.kind == 1 && original.tool != pieces.front().curve.tool))) {
        auto &sources = entity.kind == 0 ? sketch.segmentSources : sketch.curveSources;
        sources.materialize(entity.kind == 0 ? sketch.segments.size() : sketch.curves.size());
        sources.ids[entity.index] = sources.next++;
    }
    SketchPointRemap pointMap;
    pointMap.source = entity;
    pointMap.pathEdited = true;
    pointMap.sourcePeriodic = geometry.closed();
    pointMap.sourceEllipse = geometry.shape == Shape::Ellipse;
    pointMap.sourceKnots = {geometry.first, geometry.last};
    if (const auto *basis = dynamic_cast<const Kernel::BSplineCurve<2> *>(geometry.basis.get())) {
        const auto breaks = basis->breakpoints({geometry.first,geometry.last});
        pointMap.sourceKnots = QVector<double>(breaks.cbegin(), breaks.cend());
        pointMap.sourcePolyline = basis->degree() == 1 && basis->poleCount() > 2;
    }
    pointMap.points.resize(entity.kind == 0 ? 2 : original.controlPoints.size());
    if (geometry.shape == Shape::Spline) pointMap.handles.resize(2 * original.controlPoints.size());
    const bool replacesPoles = geometry.shape == Shape::Ellipse || geometry.shape == Shape::Nurbs;
    for (int k = 0; k < pieces.size(); ++k) {
        const Piece &piece = pieces.at(k);
        if (piece.segment) {
            if (k == 0) {
                sketch.segments[entity.index] = piece.line;
                // La lunghezza e' cambiata: la quota non vale piu'.
                if (entity.index < sketch.segmentLengths.size()) sketch.segmentLengths[entity.index] = 0.0;
                touched.append(entity);
            } else {
                appendSegment(sketch, piece.line, -1, -1., sketch.isConstructionSegment(entity.index));
                const int created = int(sketch.segments.size()) - 1;
                touched.append({0, created});
            }
        } else if (k == 0) {
            sketch.curves[entity.index] = piece.curve;
            touched.append(entity);
        } else {
            sketch.curves.append(piece.curve);
            touched.append({1, int(sketch.curves.size()) - 1});
        }
    }
    for (int k = 0; k < pieces.size(); ++k) {
        const auto &piece = pieces.at(k);
        pointMap.path.append({touched.at(k), piece.knots, piece.scales,
                              piece.curve.degree == 1 && piece.curve.controlPoints.size() > 2});
        mapRetainedPoints(pointMap, touched.at(k), geometry, original, piece);
        if (geometry.closed()) break; // Un centro comune resta sul pezzo riutilizzato.
    }
    if (shared && touched.size() == 2) {
        auto &sources = entity.kind ? sketch.curveSources : sketch.segmentSources;
        sources.materialize(entity.kind ? sketch.curves.size() : sketch.segments.size());
        sources.splits.append({sources.id(entity.index), sources.id(touched.back().index)});
        const int group = supportIndex(sketch, entity);
        if (group < 0) sketch.supportGroups.append(SketchSupportGroup{entity.kind, {entity.index, touched.back().index}});
        else sketch.supportGroups[group].members.append(touched.back().index);
    }
    const ConstraintRef oldSupport{entity.kind, entity.index, -1};
    const auto remap = [&](ConstraintRef &ref) {
        if (!pointMap.appliesTo(ref)) return !replacesPoles || ref != oldSupport;
        ref = pointMap.destination(ref.point);
        return ref.element >= 0;
    };
    QVector<SketchConstraint> kept;
    for (auto constraint : sketch.geometricConstraints) {
        if (!remap(constraint.first) || !remap(constraint.second) || !remap(constraint.third)) {
            lostConstraint(&result.warning, constraint);
            continue;
        }
        if (constraint.type == ConstraintType::Offset
            && (!std::all_of(constraint.offset.sources.begin(), constraint.offset.sources.end(), remap)
                || !std::all_of(constraint.offset.copies.begin(), constraint.offset.copies.end(), remap))) {
            lostConstraint(&result.warning, constraint);
            continue;
        }
        if (constraint.type == ConstraintType::Pattern
            && (!remap(constraint.pattern.center) || !remap(constraint.pattern.axis)
                || !remap(constraint.pattern.direction) || !remap(constraint.pattern.direction2))) {
            lostConstraint(&result.warning, constraint);
            continue;
        }
        if (constraint.type == ConstraintType::PointOnCurve && constraint.second == oldSupport && touched.size() == 2
            && constraintError(sketch, constraint) > connectionTolerance()) {
            auto candidate = constraint;
            candidate.second.element = touched.back().index;
            if (constraintError(sketch, candidate) <= connectionTolerance()) constraint.second = candidate.second;
        }
        kept.append(std::move(constraint));
    }
    sketch.geometricConstraints = std::move(kept);
    if (result.pointMap.pathEdited) replacePolygonSide(result.pointMap, entity, std::move(pointMap.path), geometry.last);
    else result.pointMap = std::move(pointMap);
    return {};
}

// Un poligono si scompone nei suoi lati (segmenti uniti agli estremi);
// l'entita' diventa il lato piu' vicino a `pick`.
QString explodePolygon(SketchObject &sketch, SketchEntity &entity, const QPointF &pick, SketchEditResult *edit = nullptr) {
    if (entity.kind != 1 || entity.index < 0 || entity.index >= sketch.curves.size()) return {};
    const CurveObject curve = sketch.curves.at(entity.index);
    if (curve.tool != DrawingTool::Polygon) return {};
    const std::vector<Kernel::ProfileSegment> sides = curveGeometry(curve);
    if (sides.empty()) return QStringLiteral("Il poligono non e' valido.");
    const int firstNew = sketch.segments.size();
    QVector<SketchEntity> touched;
    for (const Kernel::ProfileSegment &side : sides) {
        const QPointF a = toPoint(side.start()), b = toPoint(side.end());
        appendSegment(sketch, {a, b}, -1, -1.0, curve.construction);
        touched.append({0, int(sketch.segments.size()) - 1});
    }
    // Estremi dei lati consecutivi esattamente uguali.
    for (int k = firstNew; k < sketch.segments.size(); ++k) {
        const int next = k + 1 < sketch.segments.size() ? k + 1 : firstNew;
        sketch.segments[next].first = sketch.segments.at(k).second;
    }
    const SketchEntity polygon = entity;
    removeSketchEntities(sketch, {}, {entity.index}, edit ? &edit->curveMap : nullptr);
    refreshCoincidences(sketch, touched);
    double best = std::numeric_limits<double>::max();
    for (int k = firstNew; k < sketch.segments.size(); ++k) {
        const SketchSegment &s = sketch.segments.at(k);
        const QPointF d = s.second - s.first;
        const double t = std::clamp(QPointF::dotProduct(pick - s.first, d) / QPointF::dotProduct(d, d), 0.0, 1.0);
        const double dist = distance(pick, s.first + t * d);
        if (dist < best) {
            best = dist;
            entity = {0, k};
        }
    }
    if (edit) {
        auto &map = edit->pointMap;
        map.source = polygon;
        map.pathEdited = true;
        map.sourceKnots = {0., 1.};
        map.points.resize(curve.controlPoints.size());
        const int lastNew = int(sketch.segments.size()) - 1;
        // Il primo vertice appartiene anche al lato adiacente. Scegli
        // quello che l'operazione non sta per modificare.
        map.points[1] = entity.index == firstNew ? ConstraintRef{0,lastNew,1} : ConstraintRef{0,firstNew,0};
        for (int k = firstNew; k <= lastNew; ++k)
            map.path.append({{0,k}, {0.,1.}, {}, false, k-firstNew});
    }
    return {};
}

QString unsupported(const SketchObject &sketch, SketchEntity entity, const QString &operation) {
    if (entity.kind == 1 && entity.index >= 0 && entity.index < sketch.curves.size() && sketch.curves.at(entity.index).tool == DrawingTool::Nurbs)
        return QStringLiteral("%1: NURBS non valida.").arg(operation);
    if (entity.kind == 1 && entity.index >= 0 && entity.index < sketch.curves.size() && sketch.curves.at(entity.index).tool == DrawingTool::Converted)
        return QStringLiteral("%1: curva derivata non valida.").arg(operation);
    if (entity.kind == 1 && entity.index >= 0 && entity.index < sketch.curves.size()
        && (sketch.curves.at(entity.index).tool == DrawingTool::Ellipse || sketch.curves.at(entity.index).tool == DrawingTool::EllipseExtremes))
        return QStringLiteral("%1: ellisse non valida.").arg(operation);
    return QStringLiteral("%1: entita' non valida.").arg(operation);
}

// Compone vecchio -> intermedio -> nuovo, senza includere le entità
// aggiunte nel frattempo. Una mappa vuota rappresenta l'identità.
QVector<int> composeEntityMaps(const QVector<int> &first, const QVector<int> &second, int originalCount) {
    if (first.isEmpty() && second.isEmpty()) return {};
    QVector<int> result;
    result.reserve(originalCount);
    for (int i = 0; i < originalCount; ++i) {
        const int intermediate = first.isEmpty() ? i : first.value(i, -1);
        result.append(intermediate < 0 || second.isEmpty() ? intermediate : second.value(intermediate, -1));
    }
    return result;
}

// Il vecchio risolutore poteva lasciare l'estremo appena corto o
// lungo sulla tangente pur soddisfacendo entrambe le distanze. Risolvere
// sulla copia solo quando il punto di contatto esplicito lo richiede.
// Anteprima e conferma devono usare la stessa geometria.
QString trimContacts(SketchObject &work, SketchEntity entity, Geometry &g, QHash<int, double> &contacts) {
    if (g.shape != Shape::Circle && g.shape != Shape::Arc) return {};
    const ConstraintRef circle{entity.kind, entity.index, -1};
    QHash<int, int> lines;
    for (const auto &c : std::as_const(work.geometricConstraints)) {
        if (c.type != ConstraintType::Tangent) continue;
        const auto &line = c.first == circle ? c.second : c.first;
        if ((c.first == circle || c.second == circle) && line.kind == 0 && line.point < 0
            && line.element >= 0 && line.element < work.segments.size())
            lines.insert(line.element, -1);
    }
    if (lines.isEmpty()) return {};
    for (const auto &c : std::as_const(work.geometricConstraints)) {
        if (c.type != ConstraintType::PointOnCurve || !(c.second == circle) || c.first.kind != 0
            || c.first.point < 0 || c.first.point > 1) continue;
        auto it = lines.find(c.first.element);
        if (it != lines.end()) it.value() = c.first.point;
    }
    for (int pass = 0; pass < 2; ++pass) {
        contacts.clear();
        bool resolve = false;
        for (auto it = lines.cbegin(); it != lines.cend(); ++it) {
            const auto &line = work.segments.at(it.key());
            const double length = distance(line.first, line.second);
            if (length <= connectionTolerance()) {
                if (it.value() >= 0) return QStringLiteral("Taglia: segmento tangente di lunghezza nulla.");
                continue;
            }
            const auto u = (line.second - line.first) / length;
            const double t = QPointF::dotProduct(g.center - line.first, u);
            const auto foot = line.first + t * u;
            const double gap = std::abs(distance(foot, g.center) - g.radius);
            if (it.value() >= 0) {
                const auto end = it.value() ? line.second : line.first;
                if (gap > connectionTolerance() || std::abs(distance(end, g.center) - g.radius) > connectionTolerance())
                    return QStringLiteral("Taglia: verificare i vincoli di tangenza sul cerchio o sull'arco.");
                if (distance(foot, end) > connectionTolerance()) {
                    resolve = true;
                    break;
                }
            } else if (t < 0. || t > length || gap > kIntersectionTolerance) {
                // Una tangenza fra supporti non prolunga il segmento.
                continue;
            }
            contacts.insert(it.key(), parameterOf(g, foot, 0.));
        }
        if (!resolve) return {};
        if (pass) break;
        const auto solved = solveSketch(work);
        if (!solved.ok) return solved.error.isEmpty() ? QStringLiteral("Taglia: tangenza non risolta.") : solved.error;
        g = geometryOf(work, entity);
        if (!g.valid()) break;
    }
    return QStringLiteral("Taglia: il punto vincolato non coincide con la tangenza.");
}

// Tratto che il taglio toglie (sul cerchio hi puo' superare 2 pi).
struct TrimSpan {
    Crossing lo, hi;
    bool all = false;
};

TrimSpan trimSpan(const SketchObject &sketch, SketchEntity entity, const Geometry &g, const QPointF &pick,
                  const QHash<int, double> &contacts) {
    const auto hits = crossings(g, cutters(sketch, entity), contacts);
    const double t = project(g, pick);
    TrimSpan span{{g.first, {}}, {g.last, {}}};
    if (g.closed()) {
        if (hits.size() < 2) {
            span.all = true;
            return span;
        }
        span.lo = hits.back();
        span.lo.parameter -= kTwoPi;
        span.hi = hits.front();
    }
    for (const Crossing &hit : hits) {
        // Il clic esatto su un incrocio seleziona il tratto nel verso crescente.
        if (hit.parameter <= t) span.lo = hit;
        else {
            span.hi = hit;
            break;
        }
    }
    if (g.closed() && span.hi.parameter < span.lo.parameter) span.hi.parameter += kTwoPi;
    span.all = !g.closed() && span.lo.cutter.kind < 0 && span.hi.cutter.kind < 0;
    return span;
}

// Trimming changes the shape of this member independently of its instances.
void detachTrimmedPatternMember(SketchObject &sketch, SketchEntity entity, QString &warning) {
    const ConstraintRef ref{entity.kind, entity.index, -1};
    auto &constraints = sketch.geometricConstraints;
    for (auto it = constraints.begin(); it != constraints.end();) {
        if (it->type != ConstraintType::Pattern) { ++it; continue; }
        auto &pattern = it->pattern;
        const auto sources = pattern.sources.size();
        const auto source = pattern.sources.indexOf(ref);
        if (source < 0 && !pattern.copies.contains(ref)) { ++it; continue; }
        lostConstraint(&warning, *it);
        if (source >= 0) {
            for (auto i = pattern.copies.size(); i > 0; --i)
                if ((i - 1) % sources == source) pattern.copies.removeAt(i - 1);
            pattern.sources.removeAt(source);
        } else {
            for (auto &copy : pattern.copies)
                if (copy == ref) copy = {};
        }
        if (pattern.sources.isEmpty() || std::none_of(pattern.copies.begin(), pattern.copies.end(),
                                                       [](const ConstraintRef &copy) { return copy.kind >= 0; })) {
            it = constraints.erase(it);
        } else {
            it->first = pattern.sources.front();
            ++it;
        }
    }
}

void constrainTrimContact(SketchObject &sketch, SketchEntity piece, bool start, SketchEntity cutter) {
    if (cutter.kind < 0) return;
    const auto ends = endPoints(sketch, piece);
    if (ends.isEmpty()) return;
    const ConstraintRef point{piece.kind, piece.index, start ? ends.front() : ends.back()};
    const ConstraintRef entity{cutter.kind, cutter.index, -1};
    const auto isCutter = [&](const ConstraintRef &ref) { return ref.kind == entity.kind && ref.element == entity.element; };
    for (SketchConstraint &c : sketch.geometricConstraints) {
        if (c.type == ConstraintType::Coincident &&
            ((c.first == point && isCutter(c.second)) || (c.second == point && isCutter(c.first)))) return;
        if (c.type == ConstraintType::PointOnCurve && c.first == point && c.second == entity) {
            c.value = 1.0; // Contatto sulla geometria limitata dell'entità.
            return;
        }
    }
    SketchConstraint c;
    c.type = ConstraintType::PointOnCurve;
    c.first = point;
    c.second = entity;
    c.value = 1.0;
    sketch.geometricConstraints.append(c);
}

// Il rapporto più vicino può arrotondare il parametro al lato sbagliato.
std::optional<double> splineKnotFraction(int node, int spans) {
    const double position = double(node) / spans;
    const double parameter = position * spans;
    if (parameter == node) return position;
    const double adjacent = std::nextafter(position, parameter < node ? 1. : 0.);
    if (adjacent * spans == node) return adjacent;
    return {};
}

// Una spline libera ha una Bezier per coppia di nodi consecutivi. I poli
// di una NURBS generica non hanno questa corrispondenza con le campate.
bool remapSplineBridgeEnd(const SketchPointRemap &map, SpatialBridgeEnd &end, bool leftAtInterior,
                          SketchSplineBridgeKnot *knot) {
    const int oldSpans = int(map.points.size()) - 1;
    if (oldSpans < 1 || end.piece != 0 || !(end.position >= 0. && end.position <= 1.)) return false;
    const double t = knot ? knot->sourceParameter : end.position * oldSpans;
    if (!(t >= 0. && t <= oldSpans)) return false;
    const int node = int(t);
    const bool atNode = t == node;
    if (atNode && !end.tangent) {
        const auto &target = map.points.at(node);
        if (target.element < 0) return false;
        if (knot) {
            knot->destination = target;
        } else if (const auto position = splineKnotFraction(target.point, map.destinationSplineSpans)) {
            end.position = *position;
        } else {
            // Il riferimento puntuale conserva l'identità anche quando
            // nessuna frazione in double riproduce il parametro del nodo.
            end.source.kind = 6;
            end.source.element = target;
            end.position = 0.;
        }
        return true;
    }
    const bool left = t == oldSpans || leftAtInterior;
    int span = node;
    if (atNode && left && span > 0) --span;
    const auto &a = map.points.at(span), &b = map.points.at(span + 1);
    if (a.element < 0 || b.element < 0 || b.point != a.point + 1) return false;
    if (atNode) {
        if (knot) {
            knot->destination = map.points.at(node);
            return true;
        }
        const int mapped = node == span ? a.point : b.point;
        // Il riferimento diretto valuta a destra ai nodi interni e a sinistra
        // all'ultimo. Un vecchio estremo non può prendere l'altra tangente.
        if (end.position == 1. && !leftAtInterior && mapped < map.destinationSplineSpans) return false;
        const auto position = splineKnotFraction(mapped, map.destinationSplineSpans);
        if (!position) return false;
        end.position = *position;
    } else if (knot) {
        knot->destination = a;
        knot->fraction = t - span;
    } else {
        const double first = a.point, last = b.point;
        // Sia la traslazione del parametro sia la normalizzazione possono
        // arrotondare un punto interno fino al nodo che delimita la campata.
        const double parameter = std::clamp(first + (t - span),
                                           std::nextafter(first, last), std::nextafter(last, first));
        const double spans = map.destinationSplineSpans;
        double fraction = parameter / spans;
        const double decoded = fraction * spans;
        if (decoded <= first) fraction = std::nextafter(fraction, 1.);
        else if (decoded >= last) fraction = std::nextafter(fraction, 0.);
        const double finalParameter = fraction * spans;
        if (finalParameter <= first || finalParameter >= last) return false;
        end.position = fraction;
    }
    return true;
}

}

bool SketchPointRemap::remapBridgeEnd(SpatialBridgeEnd &end, bool leftAtInterior,
                                    SketchSplineBridgeKnot *knot) const {
    auto &ref = end.source.element;
    if (!pathEdited || end.source.kind != 7 || ref.point >= 0) return false;
    auto firstFragment = path.cbegin(), lastFragment = path.cend();
    if (source.kind < 0) {
        firstFragment = std::find_if(firstFragment, lastFragment, [&](const SketchPathFragment &fragment) {
            return fragment.entity.kind == ref.kind && fragment.entity.index == ref.element;
        });
        if (firstFragment == lastFragment) return false;
        lastFragment = firstFragment + 1;
    } else if (ref.kind != source.kind || ref.element != source.index) return false;

    if (destinationSplineSpans > 0) {
        if (!remapSplineBridgeEnd(*this, end, leftAtInterior, knot)) ref.element = -1;
        return true;
    }

    const bool sourceSides = !path.isEmpty() && path.front().sourcePart >= 0;
    const qsizetype start = sourcePolyline ? end.piece : 0;
    const qsizetype finish = sourcePolyline ? start + 1 : sourceKnots.size() - 1;
    if (start >= 0 && finish > start && finish < sourceKnots.size() &&
        (sourceSides || sourcePolyline || end.piece == 0) && end.position >= 0. && end.position <= 1.) {
        const bool atEnd = end.position == 1.;
        const bool left = atEnd || (end.position > 0. && leftAtInterior);
        const double first = sourceKnots.at(start), last = sourceKnots.at(finish);
        const double parameter = atEnd ? last : std::fma(end.position, last-first, first);
        const bool knot = end.tangent && parameter > sourceKnots.front() && parameter < sourceKnots.back()
            && std::binary_search(sourceKnots.cbegin(), sourceKnots.cend(), parameter);
        // Al punto di divisione conserva il verso da cui il ponte valutava
        // le derivate. Su un nodo nativo un cambio del lato non è equivalente.
        for (bool sameSide : {true,false}) {
            if (!sameSide && knot) break;
            for (double t : {parameter, sourcePeriodic ? parameter + kTwoPi : parameter}) {
                for (auto it = firstFragment; it != lastFragment; ++it) {
                    const auto &fragment = *it;
                    if (sourceSides && fragment.sourcePart != end.piece) continue;
                    const auto &breaks = fragment.knots;
                    if (breaks.size()<2 || t<breaks.front() || t>breaks.back()) continue;
                    if (sameSide && ((left && t==breaks.front()) || (!left && t==breaks.back()))) continue;
                    const auto bound = left ? std::lower_bound(breaks.cbegin(), breaks.cend(), t)
                                            : std::upper_bound(breaks.cbegin(), breaks.cend(), t);
                    const int cell = std::clamp(int(bound - breaks.cbegin()) - 1, 0, int(breaks.size()) - 2);
                    const double a = breaks.at(cell), b = breaks.at(cell + 1);
                    double fraction = (t-a)/(b-a);
                    if (sourceEllipse && fraction>0. && fraction<1.) {
                        // La quadratica razionale della conica usa il
                        // parametro della corda fra i due angoli dimezzati.
                        const double from = std::sin((t-a)*.5), to = std::sin((b-t)*.5);
                        fraction = from/(from+to);
                    }
                    const double c = fragment.scales.value(cell,1.);
                    if (!(c>0.) || !std::isfinite(c)) continue;
                    if (fraction>0. && fraction<1.) fraction /= std::fma(c,1.-fraction,fraction);
                    ref.kind = fragment.entity.kind;
                    ref.element = fragment.entity.index;
                    end.piece = fragment.separateSpans ? cell : 0;
                    end.position = fragment.separateSpans ? fraction : (cell+fraction)/(breaks.size()-1);
                    return true;
                }
                if (!sourcePeriodic) break;
            }
        }
    }
    ref.element = -1;
    return true;
}

bool validSketchSupportGroups(const SketchObject &sketch) {
    if (sketch.supportGroups.isEmpty()) return true;
    QSet<int> seen[2];
    QHash<int, int> radial;
    for (const auto &c : sketch.geometricConstraints)
        if ((c.type == ConstraintType::Radius || c.type == ConstraintType::Diameter) && c.first.kind == 1)
            ++radial[c.first.element];
    for (const auto &group : sketch.supportGroups) {
        if (group.members.size() < 2) return false;
        int dimensions = 0;
        for (int index : group.members) {
            if (!supportMember(sketch, {group.kind, index}) || seen[group.kind].contains(index)) return false;
            seen[group.kind].insert(index);
            if (group.kind == 1) dimensions += radial.value(index);
            if (dimensions > 1) return false;
        }
    }
    return true;
}

bool sketchSupportLinked(const SketchObject &sketch, SketchEntity entity) {
    return supportIndex(sketch, entity) >= 0;
}

QVector<SketchSupportCandidate> sketchSupportCandidates(const SketchObject &sketch, SketchEntity entity, double tolerance) {
    QVector<SketchSupportCandidate> result;
    if (!supportMember(sketch, entity) || !std::isfinite(tolerance)) return result;
    if (tolerance <= 0.) tolerance = kSketchSupportProposalTolerance;
    const auto g = geometryOf(sketch, entity);
    if (!g.valid()) return result;
    const int own = supportIndex(sketch, entity);
    const int count = entity.kind ? sketch.curves.size() : sketch.segments.size();
    for (int i = 0; i < count; ++i) {
        SketchSupportCandidate proposal;
        proposal.entity = {entity.kind, i};
        if (i == entity.index || !supportMember(sketch, proposal.entity)
            || (own >= 0 && sketch.supportGroups.at(own).members.contains(i))) continue;
        const auto other = geometryOf(sketch, proposal.entity);
        if (!other.valid()) continue;
        if (entity.kind == 1) {
            proposal.centerGap = distance(g.center, other.center);
            proposal.radiusGap = std::abs(g.radius - other.radius);
            if (!(proposal.centerGap <= tolerance && proposal.radiusGap <= tolerance)) continue;
        } else {
            // Le distanze reciproche dei quattro estremi coprono anche
            // il caso di segmenti molto corti e di versi opposti.
            const auto u = (g.end - g.start) / g.last, v = (other.end - other.start) / other.last;
            proposal.lineGap = std::max({std::abs(cross(u, other.start - g.start)), std::abs(cross(u, other.end - g.start)),
                                         std::abs(cross(v, g.start - other.start)), std::abs(cross(v, g.end - other.start))});
            proposal.angleGapDegrees = std::atan2(std::abs(cross(u,v)), std::abs(QPointF::dotProduct(u,v))) * 180. / M_PI;
            // Controllare anche lo scarto di direzione su almeno un
            // millimetro: due segmenti microscopici possono incrociarsi.
            if (!(proposal.lineGap <= tolerance && std::abs(cross(u,v)) <= tolerance)) continue;
        }
        result.append(proposal);
    }
    // Un gruppo candidato si presenta sempre per intero. La conferma
    // deve riguardare tutti e soli i tratti di cui sono visibili gli scarti.
    QSet<int> accepted;
    for (const auto &candidate : std::as_const(result)) accepted.insert(candidate.entity.index);
    for (const auto &group : sketch.supportGroups)
        if (group.kind == entity.kind && std::any_of(group.members.begin(), group.members.end(),
                [&](int i) { return !accepted.contains(i); }))
            for (int i : group.members) accepted.remove(i);
    result.removeIf([&](const auto &candidate) { return !accepted.contains(candidate.entity.index); });
    return result;
}

SketchEditResult unlinkSketchSupport(SketchObject &sketch, SketchEntity entity) {
    const int index = supportIndex(sketch, entity);
    if (index < 0 || !validSketchSupportGroups(sketch))
        return {QStringLiteral("Il tratto non appartiene a un supporto condiviso valido."), {}};
    auto &group = sketch.supportGroups[index];
    group.members.removeOne(entity.index);
    transferSupport(sketch, entity.kind, entity.index, group.members.front());
    if (group.members.size() == 1) sketch.supportGroups.removeAt(index);
    return {};
}

SketchEditResult linkSketchSupport(SketchObject &sketch, SketchEntity entity, const QVector<SketchEntity> &others,
                                   double tolerance) {
    const auto candidates = sketchSupportCandidates(sketch, entity, tolerance);
    if (others.isEmpty() || !validSketchSupportGroups(sketch))
        return {QStringLiteral("Selezionare almeno un tratto da ricollegare."), {}};
    QSet<int> selected;
    for (const auto &e : others) selected.insert(e.index);
    for (const auto &group : sketch.supportGroups) {
        if (group.kind != entity.kind) continue;
        const auto count = std::count_if(group.members.begin(), group.members.end(), [&](int i) { return selected.contains(i); });
        if (count && count != group.members.size())
            return {QStringLiteral("Confermare tutti i membri del gruppo da ricollegare."), {}};
    }
    SketchObject work = sketch;
    SketchSupportGroup merged{entity.kind, {}};
    const auto merge = [&](SketchEntity e) {
        const int index = supportIndex(work, e);
        if (index >= 0) merged.members += work.supportGroups.takeAt(index).members;
        else if (!merged.members.contains(e.index)) merged.members.append(e.index);
    };
    merge(entity);
    for (const auto &e : others) {
        if (e.kind != entity.kind || std::none_of(candidates.begin(), candidates.end(),
                [&](const auto &candidate) { return candidate.entity.index == e.index; }))
            return {QStringLiteral("I tratti non hanno un supporto compatibile entro la soglia proposta."), {}};
        merge(e);
    }
    work.supportGroups.append(merged);
    if (!validSketchSupportGroups(work))
        return {QStringLiteral("Più quote di raggio o diametro sui tratti scelti. Conservare una sola quota prima di ricollegare."), {}};
    const auto solved = solveSketch(work);
    if (!solved.ok) return {solved.error, {}};
    sketch = std::move(work);
    return {};
}

QVector<int> removeSketchEntities(SketchObject &sketch, const QSet<int> &selectedSegments, const QSet<int> &selectedCurves,
                                  QVector<int> *removedCurveMap, QString *warning) {
    auto segments = selectedSegments, curves = selectedCurves;
    // Un'eliminazione esplicita agisce su tutta la divisione. Il cambio di
    // numero ha già tolto dalla relazione i soli indici da ritirare.
    for (const auto &d : std::as_const(sketch.divisions)) {
        auto &removed = d.kind ? curves : segments;
        if (removed.contains(d.source) || std::any_of(d.parts.begin(), d.parts.end(), [&](int i) { return removed.contains(i); })) {
            removed.insert(d.source);
            for (int i : d.parts) removed.insert(i);
        }
    }
    auto remap = [](const QSet<int> &removed, int count) {
        QVector<int> map(count, -1);
        int next = 0;
        for (int index = 0; index < count; ++index)
            if (!removed.contains(index)) map[index] = next++;
        return map;
    };
    const QVector<int> segmentMap = remap(segments, sketch.segments.size()), curveMap = remap(curves, sketch.curves.size());
    compactSupportGroups(sketch, segmentMap, curveMap);
    if (warning) {
        const auto removed = [&](const ConstraintRef &r) {
            return (r.kind == 0 && segments.contains(r.element)) || (r.kind == 1 && curves.contains(r.element));
        };
        for (const auto &c : std::as_const(sketch.geometricConstraints))
            if (removed(c.first) || removed(c.second) || removed(c.third)) lostConstraint(warning, c);
    }
    auto compact = [](auto &array, const QVector<int> &map) {
        std::remove_reference_t<decltype(array)> kept;
        for (int index = 0; index < array.size(); ++index)
            if (index < map.size() && map.at(index) >= 0) kept.append(array.at(index));
        array = kept;
    };
    if (segmentMap.contains(-1)) {
        sketch.segmentSources.materialize(sketch.segments.size());
        compact(sketch.segmentSources.ids, segmentMap);
    }
    if (curveMap.contains(-1)) {
        sketch.curveSources.materialize(sketch.curves.size());
        compact(sketch.curveSources.ids, curveMap);
    }
    compact(sketch.segments, segmentMap);
    compact(sketch.constraints, segmentMap);
    compact(sketch.segmentLengths, segmentMap);
    compact(sketch.segmentAngles, segmentMap);
    compact(sketch.curves, curveMap);
    QVector<int> construction;
    for (int index : sketch.constructionSegments)
        if (index >= 0 && index < segmentMap.size() && segmentMap.at(index) >= 0) construction.append(segmentMap.at(index));
    sketch.constructionSegments = construction;
    QVector<int> axes;
    for (int index : sketch.symmetryAxes)
        if (index >= 0 && index < segmentMap.size() && segmentMap.at(index) >= 0) axes.append(segmentMap.at(index));
    sketch.symmetryAxes = axes;
    for (auto it = sketch.divisions.begin(); it != sketch.divisions.end();) {
        const auto &map = it->kind ? curveMap : segmentMap;
        it->source = map.value(it->source, -1);
        if (it->source < 0) it = sketch.divisions.erase(it);
        else {
            for (int &index : it->parts) index = map.at(index);
            ++it;
        }
    }
    remapConstraints(sketch, segmentMap, curveMap);
    if (removedCurveMap) *removedCurveMap = curves.isEmpty() ? QVector<int>() : curveMap;
    return segmentMap;
}

SketchEditResult trimSketchEntity(SketchObject &sketch, SketchEntity entity, const QPointF &pick) {
    SketchObject work = sketch;
    SketchEditResult result;
    result.error = explodePolygon(work, entity, pick, &result);
    if (!result.error.isEmpty()) return result;
    Geometry g = geometryOf(work, entity);
    if (!g.valid()) return {unsupported(work, entity, QStringLiteral("Taglia")), {}};
    QHash<int, double> contacts;
    result.error = trimContacts(work, entity, g, contacts);
    if (!result.error.isEmpty()) return result;
    const TrimSpan span = trimSpan(work, entity, g, pick, contacts);
    QVector<Piece> pieces;
    if (!span.all) {
        if (g.closed()) {
            pieces.append(pieceOf(work, entity, g, span.hi.parameter, span.lo.parameter + kTwoPi));
        } else {
            if (span.lo.cutter.kind >= 0) pieces.append(pieceOf(work, entity, g, g.first, span.lo.parameter));
            if (span.hi.cutter.kind >= 0) pieces.append(pieceOf(work, entity, g, span.hi.parameter, g.last));
        }
    }
    if (!pieces.isEmpty()) detachTrimmedPatternMember(work, entity, result.warning);
    QVector<SketchEntity> touched;
    QVector<int> removedCurveMap;
    result.segmentMap = composeEntityMaps({}, replaceWithPieces(work, entity, g, pieces, touched, result, &removedCurveMap), sketch.segments.size());
    result.curveMap = composeEntityMaps(result.curveMap, removedCurveMap, sketch.curves.size());
    refreshCoincidences(work, touched, &result.warning);
    if (!touched.isEmpty()) {
        if (g.closed()) {
            constrainTrimContact(work, touched.front(), true, span.hi.cutter);
            constrainTrimContact(work, touched.front(), false, span.lo.cutter);
        } else {
            constrainTrimContact(work, touched.front(), false, span.lo.cutter);
            constrainTrimContact(work, touched.back(), true, span.hi.cutter);
        }
    }
    sketch = work;
    return result;
}

QVector<QPointF> trimPreview(const SketchObject &sketch, SketchEntity entity, const QPointF &pick) {
    SketchObject work = sketch;
    if (!explodePolygon(work, entity, pick).isEmpty()) return {};
    Geometry g = geometryOf(work, entity);
    QHash<int, double> contacts;
    if (!g.valid() || !trimContacts(work, entity, g, contacts).isEmpty()) return {};
    const TrimSpan span = trimSpan(work, entity, g, pick, contacts);
    QVector<QPointF> samples;
    const int count = g.shape == Shape::Segment ? 1 : 64;
    const double lo = span.lo.parameter, hi = span.hi.parameter;
    for (int k = 0; k <= count; ++k) samples.append(g.value(lo + (hi - lo) * double(k) / double(count)));
    return samples;
}

// Limiti del nuovo tratto espressi nella frazione nativa del tratto originale.
// I punti di controllo mantengono lo slot, gli attacchi interni cambiano frazione.
static void appendResizedEntity(SketchPointRemap &map, SketchEntity entity, double newFirst, double newLast) {
    map.pathEdited = true;
    map.sourceKnots = {0., 1.};
    map.path.append({entity, {newFirst, newLast}, {}, false});
}

SketchEditResult extendSketchEntity(SketchObject &sketch, SketchEntity entity, const QPointF &pick) {
    SketchObject work = sketch;
    SketchEditResult result;
    result.error = explodePolygon(work, entity, pick, &result);
    if (!result.error.isEmpty()) return result;
    const Geometry g = geometryOf(work, entity);
    if (!g.valid()) return {unsupported(work, entity, QStringLiteral("Estendi")), {}};
    if (g.closed() || g.shape == Shape::Spline || g.shape == Shape::Nurbs)
        return {QStringLiteral("Estendi: si estendono solo segmenti e archi."), {}};
    const bool atEnd = distance(pick, g.end) < distance(pick, g.start);
    const auto others = cutters(work, entity);
    double newFirst = 0., newLast = 1.;
    if (g.shape == Shape::Segment) {
        const QPointF origin = atEnd ? g.end : g.start;
        const QPointF direction = (atEnd ? g.end - g.start : g.start - g.end) / (g.last - g.first);
        Geometry ray;
        ray.shape = Shape::Segment;
        ray.basis = std::make_shared<Kernel::Line<2>>(toVec(origin), toVec(direction));
        ray.first = 0.0;
        ray.last = 2.0e6;  // oltre il size box (1 km)
        ray.start = origin;
        ray.end = ray.value(ray.last);
        const auto params = crossings(ray, others);
        if (params.isEmpty()) return {QStringLiteral("Estendi: nessuna entita' da raggiungere in quella direzione."), {}};
        const QPointF target = origin + params.front().parameter * direction;
        const double extra = params.front().parameter / (g.last - g.first);
        if (atEnd) newLast += extra;
        else newFirst -= extra;
        SketchSegment &segment = work.segments[entity.index];
        (atEnd ? segment.second : segment.first) = target;
        if (entity.index < work.segmentLengths.size()) work.segmentLengths[entity.index] = 0.0;
    } else {
        Geometry circle = g;
        circle.shape = Shape::Circle;
        circle.first = 0.0;
        circle.last = kTwoPi;
        const auto params = crossings(circle, others);
        const double gap = kTwoPi - (g.last - g.first);
        const double tiny = connectionTolerance() / g.radius;
        double best = gap - tiny;
        bool found = false;
        for (const Crossing &hit : params) {
            const double angle = hit.parameter;
            const double delta = atEnd ? wrapAngle(angle - g.last, 0.0) : wrapAngle(g.first - angle, 0.0);
            if (delta > tiny && delta < best) {
                best = delta;
                found = true;
            }
        }
        if (!found) return {QStringLiteral("Estendi: nessuna entita' da raggiungere lungo l'arco."), {}};
        CurveObject &arc = work.curves[entity.index];
        const double extra = best / (g.last - g.first);
        if (atEnd) newLast += extra;
        else newFirst -= extra;
        if (atEnd) arc.controlPoints[2] = g.value(g.last + best);
        else arc.controlPoints[1] = g.value(g.first - best);
    }
    if (result.pointMap.pathEdited)
        replacePolygonSide(result.pointMap, entity, {{entity, {newFirst, newLast}, {}, false}}, 1.);
    else
        appendResizedEntity(result.pointMap, entity, newFirst, newLast);
    refreshCoincidences(work, {entity});
    sketch = work;
    return result;
}

namespace {

// Inverte la lunghezza solo nella campata che contiene il taglio. Newton
// rimane racchiuso fra i due estremi anche in presenza di tangenti nulle.
double lengthParameter(const Geometry &g, double a, double b, double spanLength, double target, double tolerance) {
    if (target <= tolerance) return a;
    if (spanLength - target <= tolerance) return b;
    double lo = a, hi = b;
    double t = std::fma(target / spanLength, b - a, a);
    for (int step = 0; step < 100 && lo < t && t < hi; ++step) {
        const double residual = Kernel::arcLength(*g.basis, {a, t}, tolerance * 0.1) - target;
        if (std::abs(residual) <= tolerance) return t;
        if (residual < 0.) lo = t;
        else hi = t;
        const double speed = Kernel::norm(g.basis->derivative(t));
        const double next = speed > 0. ? t - residual / speed : t;
        t = lo < next && next < hi ? next : lo + (hi - lo) * 0.5;
    }
    throw std::domain_error("Divisione non risolvibile alla precisione richiesta");
}

// L'anteprima e la modifica usano gli stessi limiti nel parametro nativo.
// Le lunghezze cumulative evitano di integrare ogni volta l'intera curva.
SketchDivisionPreview equalLengthCuts(const SketchObject &sketch, SketchEntity entity, int parts,
                                      Geometry &g, QVector<double> &bounds) {
    SketchDivisionPreview result;
    if (parts < 2 || parts > kMaxSketchDivisionParts) {
        result.error = QStringLiteral("Scegli da 2 a %1 parti.").arg(kMaxSketchDivisionParts);
        return result;
    }
    if (isLinkedSketchEntity(sketch, entity.kind, entity.index)) {
        result.error = QStringLiteral("Il riferimento associativo si modifica dalla geometria sorgente.");
        return result;
    }
    g = geometryOf(sketch, entity);
    if (!g.valid() || g.shape == Shape::Ellipse) {
        result.error = QStringLiteral("Scegli un segmento, un cerchio, un arco, una spline o una NURBS validi.");
        return result;
    }
    try {
        double start = g.first;
        if (g.shape == Shape::Circle) {
            const QPointF radius = sketch.curves.at(entity.index).controlPoints.at(1) - g.center;
            start = wrapAngle(std::atan2(radius.y(), radius.x()), 0.);
        }
        const double range = g.last - g.first;
        const bool variable = g.shape == Shape::Spline || g.shape == Shape::Nurbs;
        const double tolerance = Kernel::linearResolution() * 0.001;
        std::vector<double> knots, lengths;
        double total = g.shape == Shape::Segment ? range : range * g.radius;
        if (variable) {
            knots = g.basis->breakpoints({g.first, g.last});
            lengths.push_back(0.);
            for (std::size_t k = 1; k < knots.size(); ++k) {
                const double span = Kernel::arcLength(*g.basis, {knots[k-1], knots[k]}, tolerance / knots.size());
                lengths.push_back(lengths.back() + span);
            }
            total = lengths.back();
        }
        result.partLength = total / parts;
        const QString tooSmall = QStringLiteral("Parti troppo piccole per lo schizzo. Riduci il numero di parti.");
        if (!std::isfinite(total) || result.partLength <= connectionTolerance()) {
            result.error = tooSmall;
            return result;
        }
        bounds.append(start);
        QPointF previous = g.point(start);
        for (int i = 1; i <= parts; ++i) {
            double t = i == parts ? start + range : std::fma(double(i) / parts, range, start);
            if (variable && i < parts) {
                const double target = total * (double(i) / parts);
                const auto k = std::lower_bound(lengths.begin() + 1, lengths.end(), target) - lengths.begin();
                t = lengthParameter(g, knots[k-1], knots[k], lengths[k] - lengths[k-1], target - lengths[k-1], tolerance);
            }
            if (i == parts && !g.closed()) t = g.last;
            const QPointF point = g.point(t);
            if (!(t > bounds.back()) || !(distance(point, previous) > connectionTolerance())) {
                result.error = tooSmall;
                result.cuts.clear();
                return result;
            }
            if (g.closed() || i > 1) result.cuts.append(previous);
            bounds.append(t);
            previous = point;
        }
    } catch (const std::exception &) {
        result.error = QStringLiteral("Impossibile calcolare i tagli alla precisione richiesta.");
        result.cuts.clear();
    }
    return result;
}

}

SketchDivisionPreview previewSketchDivision(const SketchObject &sketch, SketchEntity entity, int parts) {
    Geometry g;
    QVector<double> bounds;
    if (const auto *d = sketch.divisionFor(entity.kind, entity.index)) entity.index = d->source;
    return equalLengthCuts(sketch, entity, parts, g, bounds);
}

static QString divisionPieces(const SketchObject &sketch, SketchEntity entity, int parts, QVector<Piece> &pieces) {
    Geometry g;
    QVector<double> bounds;
    const auto division = equalLengthCuts(sketch, entity, parts, g, bounds);
    if (!division.error.isEmpty()) return division.error;
    pieces.reserve(parts);
    try {
        for (int i = 0; i < parts; ++i) {
            Piece piece = pieceOf(sketch, entity, g, bounds[i], bounds[i+1]);
            if (!piece.segment && piece.curve.controlPoints.size() < 2)
                return QStringLiteral("Tratto di curva non valido.");
            if (g.shape == Shape::Circle) {
                const auto &seam = sketch.curves.at(entity.index).controlPoints.at(1);
                if (i == 0) piece.curve.controlPoints[1] = seam;
                if (i == parts - 1) piece.curve.controlPoints[2] = seam;
            } else if (g.shape == Shape::Spline || g.shape == Shape::Nurbs) {
                if (i) {
                    const auto &joint = pieces.back().curve.controlPoints.back();
                    if (distance(joint, piece.curve.controlPoints.front()) > Kernel::linearResolution())
                        return QStringLiteral("La curva non è continua al taglio.");
                    piece.curve.controlPoints[0] = joint;
                }
                // Controlla il tratto effettivamente ricostruito, anche dopo
                // la riparametrizzazione razionale delle campate NURBS.
                const auto shape = curveGeometry(piece.curve);
                if (shape.size() != 1 || std::abs(Kernel::arcLength(*shape.front().curve, shape.front().range)
                                                  - division.partLength) > Kernel::linearResolution())
                    return QStringLiteral("Lunghezza del tratto fuori dalla precisione richiesta.");
            }
            pieces.append(std::move(piece));
        }
    } catch (const std::exception &) {
        return QStringLiteral("Impossibile separare i tratti della curva.");
    }
    return {};
}

bool validSketchDivisions(const SketchObject &sketch) {
    QSet<int> used[2];
    for (const auto &d : sketch.divisions) {
        if ((d.kind != 0 && d.kind != 1) || d.parts.size() < 2 || d.parts.size() > kMaxSketchDivisionParts) return false;
        const auto accept = [&](int i) {
            if (i < 0 || i >= (d.kind ? sketch.curves.size() : sketch.segments.size())
                || used[d.kind].contains(i) || isLinkedSketchEntity(sketch, d.kind, i)) return false;
            used[d.kind].insert(i);
            return true;
        };
        if (!accept(d.source)) return false;
        const auto auxiliary = [&](int i) {
            return d.kind ? sketch.curves.at(i).construction : sketch.isConstructionSegment(i);
        };
        if (!auxiliary(d.source)) return false;
        for (int i : d.parts) if (!accept(i) || auxiliary(i) != auxiliary(d.parts.front())) return false;
        if (d.kind) {
            auto tool = sketch.curves.at(d.source).tool;
            if (tool == DrawingTool::Circle) tool = DrawingTool::Arc;
            if (tool != DrawingTool::Arc && tool != DrawingTool::Spline && tool != DrawingTool::Nurbs
                && tool != DrawingTool::Converted) return false;
            for (int i : d.parts) if (sketch.curves.at(i).tool != tool) return false;
        }
    }
    return true;
}

// Il taglio resta lo stesso estremo anche se passa da una campata
// all'altra e il numero di poli del tratto cambia.
static void replaceDivisionCurve(SketchObject &sketch, int index, CurveObject curve) {
    const int oldLast = int(sketch.curves.at(index).controlPoints.size()) - 1;
    const int newLast = int(curve.controlPoints.size()) - 1;
    if (oldLast != newLast) {
        for (auto &constraint : sketch.geometricConstraints)
            for (auto *ref : {&constraint.first, &constraint.second, &constraint.third})
                if (ref->kind == 1 && ref->element == index && ref->point == oldLast) ref->point = newLast;
    }
    sketch.curves[index] = std::move(curve);
}

QString refreshSketchDivisions(SketchObject &sketch, bool *changed) {
    if (changed) *changed = false;
    if (sketch.divisions.isEmpty()) return {};
    if (!validSketchDivisions(sketch)) return QStringLiteral("Riferimenti della divisione non validi.");
    SketchObject work = sketch;
    bool modified = false;
    for (const auto &d : sketch.divisions) {
        QVector<Piece> pieces;
        const auto error = divisionPieces(sketch, {d.kind, d.source}, d.parts.size(), pieces);
        if (!error.isEmpty()) return error;
        for (int k = 0; k < d.parts.size(); ++k) {
            const int index = d.parts[k];
            if (d.kind == 0) {
                if (sketch.segments.at(index) == pieces[k].line) continue;
                work.segments[index] = pieces[k].line;
            } else {
                const auto &old = sketch.curves.at(index);
                auto &next = pieces[k].curve;
                if (old.controlPoints == next.controlPoints && old.tangentHandles == next.tangentHandles
                    && old.weights == next.weights && old.knots == next.knots && old.degree == next.degree) continue;
                next.construction = old.construction;
                replaceDivisionCurve(work, index, std::move(next));
            }
            modified = true;
        }
    }
    if (modified) sketch = std::move(work);
    if (changed) *changed = modified;
    return {};
}

SketchEditResult divideSketchEntity(SketchObject &sketch, SketchEntity entity, int parts, QVector<SketchEntity> *created) {
    if (!validSketchDivisions(sketch)) return {QStringLiteral("Riferimenti della divisione non validi."), {}};
    const auto *existing = sketch.divisionFor(entity.kind, entity.index);
    if (existing) entity.index = existing->source;
    QVector<Piece> pieces;
    const auto error = divisionPieces(sketch, entity, parts, pieces);
    if (!error.isEmpty()) return {error, {}};

    SketchObject work = sketch;
    SketchEditResult result;
    const auto construction = [&](int index) {
        return entity.kind ? sketch.curves.at(index).construction : sketch.isConstructionSegment(index);
    };
    const bool auxiliary = construction(existing ? existing->parts.front() : entity.index);
    const int slot = existing ? int(existing - sketch.divisions.constData()) : int(work.divisions.size());
    if (!existing) {
        work.divisions.append(SketchDivision{entity.kind, entity.index, {}});
        if (entity.kind) work.curves[entity.index].construction = true;
        else if (!auxiliary) work.constructionSegments.append(entity.index);
    }
    // Conserva l'identità dei tratti superstiti e compatta una sola volta
    // quelli in eccesso. La sorgente mantiene quote, poli e riferimenti.
    if (work.divisions.at(slot).parts.size() > parts) {
        QSet<int> segments, curves;
        auto &indices = work.divisions[slot].parts;
        while (indices.size() > parts) (entity.kind ? curves : segments).insert(indices.takeLast());
        result.segmentMap = removeSketchEntities(work, segments, curves, &result.curveMap);
    }
    auto &d = work.divisions[slot];
    for (int i = 0; i < parts; ++i) {
        const bool append = i >= d.parts.size();
        if (d.kind) {
            auto &curve = pieces[i].curve;
            curve.construction = auxiliary;
            if (append) {
                d.parts.append(work.curves.size());
                work.curves.append(std::move(curve));
            } else replaceDivisionCurve(work, d.parts[i], std::move(curve));
        } else if (append) {
            d.parts.append(work.segments.size());
            appendSegment(work, pieces[i].line, -1, -1., auxiliary);
        } else work.segments[d.parts[i]] = pieces[i].line;
    }
    if (created) *created = {{d.kind, d.source}};
    sketch = std::move(work);
    return result;
}

SketchEditResult splitSketchEntity(SketchObject &sketch, SketchEntity entity, const QPointF &point, double snapTolerance) {
    SketchObject work = sketch;
    SketchEditResult result;
    result.error = explodePolygon(work, entity, point, &result);
    if (!result.error.isEmpty()) return result;
    const Geometry g = geometryOf(work, entity);
    if (!g.valid()) return {unsupported(work, entity, QStringLiteral("Spezza")), {}};
    double t = project(g, point);
    // Aggancio alle intersezioni e al punto medio dei segmenti.
    auto snaps = crossings(g, cutters(work, entity));
    if (g.shape == Shape::Segment) snaps.append(Crossing{0.5 * (g.first + g.last), {}});
    double bestDistance = snapTolerance;
    const QPointF projected = g.value(t);
    for (const Crossing &snap : snaps) {
        const double d = distance(g.value(snap.parameter), projected);
        if (d <= bestDistance) {
            bestDistance = d;
            t = snap.parameter;
        }
    }
    QVector<Piece> pieces;
    if (g.closed()) {
        pieces.append(pieceOf(work, entity, g, t, t + kTwoPi));
    } else {
        const QPointF p = g.value(t);
        if (distance(p, g.start) <= connectionTolerance() || distance(p, g.end) <= connectionTolerance())
            return {QStringLiteral("Spezza: il punto e' un estremo dell'entita'."), {}};
        pieces.append(pieceOf(work, entity, g, g.first, t));
        pieces.append(pieceOf(work, entity, g, t, g.last));
        // I due tratti si toccano esattamente nello stesso punto.
        if (pieces[0].segment) pieces[1].line.first = pieces[0].line.second;
        else if (g.shape == Shape::Arc) pieces[1].curve.controlPoints[1] = pieces[0].curve.controlPoints[2];
        else pieces[1].curve.controlPoints[0] = pieces[0].curve.controlPoints.back();
    }
    detachTrimmedPatternMember(work, entity, result.warning);
    QVector<SketchEntity> touched;
    QVector<int> removedCurveMap;
    result.segmentMap = composeEntityMaps({}, replaceWithPieces(work, entity, g, pieces, touched, result, &removedCurveMap), sketch.segments.size());
    result.curveMap = composeEntityMaps(result.curveMap, removedCurveMap, sketch.curves.size());
    refreshCoincidences(work, touched, &result.warning);
    sketch = work;
    return result;
}

SketchEditResult blendSketchSegments(SketchObject &sketch, int first, const QPointF &pickFirst, int second,
                                     const QPointF &pickSecond, double size, bool chamfer) {
    const QString operation = chamfer ? QStringLiteral("Smusso") : QStringLiteral("Raccordo");
    if (first == second || first < 0 || second < 0 || first >= sketch.segments.size() || second >= sketch.segments.size())
        return {QStringLiteral("%1: scegli due segmenti diversi.").arg(operation), {}};
    if (!(size > 0.0)) return {QStringLiteral("%1: la misura deve essere positiva.").arg(operation), {}};
    SketchObject work = sketch;
    const SketchSegment a = work.segments.at(first), b = work.segments.at(second);
    const QPointF da = a.second - a.first, db = b.second - b.first;
    const double la = length(da), lb = length(db);
    if (la <= connectionTolerance() || lb <= connectionTolerance()) return {QStringLiteral("%1: segmento degenere.").arg(operation), {}};
    const double denominator = cross(da, db);
    if (std::abs(denominator) <= 1e-12 * la * lb) return {QStringLiteral("%1: i segmenti sono paralleli.").arg(operation), {}};
    // Spigolo: punto comune alle due rette (parametri ta, tb in [0, 1] sui segmenti).
    const QPointF r = b.first - a.first;
    const double ta = cross(r, db) / denominator, tb = cross(r, da) / denominator;
    QPointF corner = a.first + ta * da;
    // Se gli estremi coincidono gia' lo spigolo e' quel punto, esatto.
    for (const QPointF &p : {a.first, a.second})
        for (const QPointF &q : {b.first, b.second})
            if (distance(p, q) <= connectionTolerance() && distance(p, corner) <= 10.0 * connectionTolerance()) corner = p;
    // Parte da tenere: dalla parte del punto scelto rispetto allo spigolo.
    const double pa = QPointF::dotProduct(pickFirst - a.first, da) / (la * la);
    const double pb = QPointF::dotProduct(pickSecond - b.first, db) / (lb * lb);
    const bool keepEndA = pa > ta, keepEndB = pb > tb;
    const QPointF ua = (keepEndA ? da : -da) / la, ub = (keepEndB ? db : -db) / lb;
    const double availableA = (keepEndA ? 1.0 - ta : ta) * la, availableB = (keepEndB ? 1.0 - tb : tb) * lb;
    const double cosine = std::clamp(QPointF::dotProduct(ua, ub), -1.0, 1.0);
    const double half = 0.5 * std::acos(cosine);
    if (half <= 1e-9 || half >= M_PI_2 - 1e-9) return {QStringLiteral("%1: i segmenti sono allineati.").arg(operation), {}};
    const double d = chamfer ? size : size / std::tan(half);
    if (d >= availableA - connectionTolerance() || d >= availableB - connectionTolerance())
        return {QStringLiteral("%1: la misura e' troppo grande per questi segmenti (tangenza a %2).").arg(operation).arg(d), {}};
    const QPointF tangentA = corner + d * ua, tangentB = corner + d * ub;
    (keepEndA ? work.segments[first].first : work.segments[first].second) = tangentA;
    (keepEndB ? work.segments[second].first : work.segments[second].second) = tangentB;
    if (first < work.segmentLengths.size()) work.segmentLengths[first] = 0.0;
    if (second < work.segmentLengths.size()) work.segmentLengths[second] = 0.0;
    const bool construction = work.isConstructionSegment(first) && work.isConstructionSegment(second);
    QVector<SketchEntity> touched{{0, first}, {0, second}};
    if (chamfer) {
        appendSegment(work, {tangentA, tangentB}, -1, -1.0, construction);
        touched.append({0, int(work.segments.size()) - 1});
    } else {
        const QPointF bisector = (ua + ub) / length(ua + ub);
        const QPointF center = corner + (size / std::sin(half)) * bisector;
        CurveObject arc;
        arc.tool = DrawingTool::Arc;
        arc.construction = construction;
        // Verso antiorario: l'arco (meno di mezzo giro) va da un punto di tangenza all'altro.
        const bool forward = cross(tangentA - center, tangentB - center) > 0.0;
        arc.controlPoints = {center, forward ? tangentA : tangentB, forward ? tangentB : tangentA};
        work.curves.append(arc);
        touched.append({1, int(work.curves.size()) - 1});
    }
    refreshCoincidences(work, touched);
    const auto addConstraint = [&](ConstraintType type, ConstraintRef firstRef, ConstraintRef secondRef = {}, double value = 0.0) {
        SketchConstraint constraint;
        constraint.type = type;
        constraint.first = firstRef;
        constraint.second = secondRef;
        constraint.value = value;
        work.geometricConstraints.append(constraint);
    };
    if (chamfer) {
        const int bevel = int(work.segments.size()) - 1;
        const int legA = bevel + 1, legB = bevel + 2;
        appendSegment(work, {corner, tangentA}, -1, -1.0, true);
        appendSegment(work, {corner, tangentB}, -1, -1.0, true);
        // I prolungamenti individuano lo spigolo virtuale sulle rette di supporto.
        // Una sola quota governa entrambi gli arretramenti, a qualsiasi angolo.
        addConstraint(ConstraintType::Coincident, {0, legA, 0}, {0, legB, 0});
        addConstraint(ConstraintType::Coincident, {0, legA, 1}, {0, bevel, 0});
        addConstraint(ConstraintType::Coincident, {0, legB, 1}, {0, bevel, 1});
        addConstraint(ConstraintType::PointOnCurve, {0, legA, 0}, {0, first, -1});
        addConstraint(ConstraintType::PointOnCurve, {0, legB, 0}, {0, second, -1});
        addConstraint(ConstraintType::Equal, {0, legA, -1}, {0, legB, -1});
        addConstraint(ConstraintType::Distance, {0, legA, -1}, {}, size);
    } else {
        const ConstraintRef arc{1, int(work.curves.size()) - 1, -1};
        addConstraint(ConstraintType::Tangent, {0, first, -1}, arc);
        addConstraint(ConstraintType::Tangent, {0, second, -1}, arc);
        addConstraint(ConstraintType::Radius, arc, {}, size);
    }
    SketchEditResult result;
    const double cutA = QPointF::dotProduct(tangentA - a.first, da / la) / la;
    const double cutB = QPointF::dotProduct(tangentB - b.first, db / lb) / lb;
    appendResizedEntity(result.pointMap, {0,first}, keepEndA ? cutA : 0., keepEndA ? 1. : cutA);
    appendResizedEntity(result.pointMap, {0,second}, keepEndB ? cutB : 0., keepEndB ? 1. : cutB);
    sketch = work;
    return result;
}

bool sketchCornerAt(const SketchObject &sketch, const QPointF &point, double tolerance, int &first, QPointF &pickFirst,
                    int &second, QPointF &pickSecond) {
    double best = tolerance;
    bool found = false;
    for (int i = 0; i < sketch.segments.size(); ++i) {
        for (int end = 0; end < 2; ++end) {
            const QPointF vertex = end == 0 ? sketch.segments.at(i).first : sketch.segments.at(i).second;
            const double d = distance(point, vertex);
            if (d > best) continue;
            // Segmenti con un estremo nel vertice: devono essere esattamente due.
            QVector<QPair<int, QPointF>> incident, profile;
            for (int j = 0; j < sketch.segments.size(); ++j) {
                const SketchSegment &s = sketch.segments.at(j);
                if (distance(s.first, s.second) <= connectionTolerance()) continue;
                if (distance(s.first, vertex) <= connectionTolerance()) incident.append({j, s.second});
                else if (distance(s.second, vertex) <= connectionTolerance()) incident.append({j, s.first});
                else continue;
                if (!sketch.isConstructionSegment(j)) profile.append(incident.last());
            }
            // I prolungamenti di costruzione di uno smusso non alterano lo spigolo del profilo.
            if (profile.size() == 2) incident = profile;
            if (incident.size() != 2) continue;
            best = d;
            found = true;
            first = incident.at(0).first;
            pickFirst = incident.at(0).second;
            second = incident.at(1).first;
            pickSecond = incident.at(1).second;
        }
    }
    return found;
}

namespace {

// Movimento del piano p -> A p + t (rotazione, traslazione o simmetria).
struct PlaneMap {
    double a = 1.0, b = 0.0, c = 0.0, d = 1.0;
    QPointF t;
    bool mirror = false;
    QPointF apply(const QPointF &p) const { return QPointF(a * p.x() + b * p.y() + t.x(), c * p.x() + d * p.y() + t.y()); }
};

PlaneMap translationMap(const QPointF &offset) {
    PlaneMap m;
    m.t = offset;
    return m;
}

PlaneMap rotationMap(const QPointF &center, double angle) {
    PlaneMap m;
    const double cs = std::cos(angle), sn = std::sin(angle);
    m.a = cs, m.b = -sn, m.c = sn, m.d = cs;
    m.t = center - QPointF(cs * center.x() - sn * center.y(), sn * center.x() + cs * center.y());
    return m;
}

PlaneMap mirrorMap(const QPointF &point, const QPointF &direction) {
    PlaneMap m;
    const double l = length(direction);
    const double ux = direction.x() / l, uy = direction.y() / l;
    // Riflessione rispetto alla retta: 2 u u^T - I.
    m.a = 2 * ux * ux - 1, m.b = 2 * ux * uy, m.c = 2 * ux * uy, m.d = 2 * uy * uy - 1;
    m.t = point - QPointF(m.a * point.x() + m.b * point.y(), m.c * point.x() + m.d * point.y());
    m.mirror = true;
    return m;
}

CurveObject mappedCurve(const CurveObject &curve, const PlaneMap &m) {
    CurveObject copy = curve;
    for (QPointF &p : copy.controlPoints) p = m.apply(p);
    for (QPair<QPointF, QPointF> &h : copy.tangentHandles) h = qMakePair(m.apply(h.first), m.apply(h.second));
    // Nello specchio l'arco (antiorario dall'inizio alla fine) si scambia gli estremi.
    if (m.mirror && curve.tool == DrawingTool::Arc && copy.controlPoints.size() >= 3) std::swap(copy.controlPoints[1], copy.controlPoints[2]);
    copy.samples.clear();
    return copy;
}

// Le entita' valide della scelta, senza ripetizioni.
QVector<SketchEntity> validEntities(const SketchObject &sketch, const QVector<SketchEntity> &entities) {
    QVector<SketchEntity> selected;
    for (const SketchEntity &e : entities) {
        const bool valid = (e.kind == 0 && e.index >= 0 && e.index < sketch.segments.size()) || (e.kind == 1 && e.index >= 0 && e.index < sketch.curves.size());
        bool seen = false;
        for (const SketchEntity &s2 : selected) seen = seen || (s2.kind == e.kind && s2.index == e.index);
        if (valid && !seen) selected.append(e);
    }
    return selected;
}

bool isEntityOf(const QVector<SketchEntity> &entities, const ConstraintRef &r) {
    for (const SketchEntity &e : entities)
        if (e.kind == r.kind && e.index == r.element) return true;
    return false;
}

// Vincoli da copiare con le entita': solo tra entita' copiate e invarianti per
// il movimento (non i fissi, ne' orizzontale/verticale se si ruota, ne' gli
// angoli nello specchio).
QVector<SketchConstraint> copiableConstraints(const SketchObject &sketch, const QVector<SketchEntity> &selected, bool rotates, bool mirror) {
    QVector<SketchConstraint> copied;
    for (const SketchConstraint &c : sketch.geometricConstraints) {
        if (!isEntityOf(selected, c.first) || (c.second.kind >= 0 && !isEntityOf(selected, c.second))) continue;
        if (c.type == ConstraintType::Fix || c.type == ConstraintType::Pattern) continue;
        if (rotates && (c.type == ConstraintType::Horizontal || c.type == ConstraintType::Vertical)) continue;
        if (mirror && c.type == ConstraintType::Angle) continue;
        copied.append(c);
    }
    return copied;
}

// Copie delle entita' `selected` di `sketch` per ogni movimento di `maps`,
// aggiunte in fondo a `work` con i vincoli `copied` rinumerati. Restituisce le copie.
QVector<SketchEntity> appendMappedCopies(SketchObject &work, const SketchObject &sketch, const QVector<SketchEntity> &selected,
                                         const QVector<PlaneMap> &maps, const QVector<SketchConstraint> &copied, bool rotates) {
    QVector<SketchEntity> touched;
    for (const PlaneMap &m : maps) {
        QVector<QPair<SketchEntity, SketchEntity>> remap;
        for (const SketchEntity &e : selected) {
            SketchEntity n;
            if (e.kind == 0) {
                const SketchSegment &segment = sketch.segments.at(e.index);
                // I codici H/V valgono ancora solo per le traslazioni.
                const int code = rotates ? -1 : sketch.constraints.value(e.index, -1);
                appendSegment(work, {m.apply(segment.first), m.apply(segment.second)}, code == 1 || code == 2 ? code : -1, -1.0,
                              sketch.isConstructionSegment(e.index));
                n = {0, int(work.segments.size()) - 1};
            } else {
                work.curves.append(mappedCurve(sketch.curves.at(e.index), m));
                n = {1, int(work.curves.size()) - 1};
            }
            remap.append({e, n});
            touched.append(n);
        }
        const auto mapped = [&](ConstraintRef r) {
            for (const auto &[from, to] : remap)
                if (from.kind == r.kind && from.index == r.element) {
                    r.element = to.index;
                    break;
                }
            return r;
        };
        for (SketchConstraint c : copied) {
            c.first = mapped(c.first);
            if (c.second.kind >= 0) c.second = mapped(c.second);
            c.placed = false;  // le quote delle copie nella posizione di default
            work.geometricConstraints.append(c);
        }
    }
    return touched;
}

}

SketchEditResult patternSketchEntities(SketchObject &sketch, const QVector<SketchEntity> &entities, const SketchPattern &pattern,
                                       QVector<SketchEntity> *created) {
    SketchEditResult result;
    const QVector<SketchEntity> selected = validEntities(sketch, entities);
    if (selected.isEmpty()) return {QStringLiteral("Ripetizione: scegli prima le entita' da ripetere."), {}};
    QVector<PlaneMap> maps;
    bool rotates = false;
    switch (pattern.kind) {
    case 0: {
        const double l1 = length(pattern.direction), l2 = length(pattern.direction2);
        if (pattern.count < 1 || pattern.count2 < 1 || pattern.count * pattern.count2 < 2)
            return {QStringLiteral("Ripetizione: servono almeno due istanze."), {}};
        if (!(l1 > 0.0) || (pattern.count2 > 1 && !(l2 > 0.0))) return {QStringLiteral("Ripetizione: direzione nulla."), {}};
        if (!(std::fabs(pattern.spacing) > connectionTolerance()) || (pattern.count2 > 1 && !(std::fabs(pattern.spacing2) > connectionTolerance())))
            return {QStringLiteral("Ripetizione: il passo deve essere diverso da zero."), {}};
        const QPointF u = pattern.direction / l1, w = pattern.count2 > 1 ? pattern.direction2 / l2 : QPointF();
        for (int j = 0; j < pattern.count2; ++j)
            for (int i = 0; i < pattern.count; ++i)
                if (i > 0 || j > 0) maps.append(translationMap(i * pattern.spacing * u + j * pattern.spacing2 * w));
        break;
    }
    case 1: {
        if (pattern.count < 2) return {QStringLiteral("Ripetizione: servono almeno due istanze."), {}};
        double step = pattern.angle;
        if (pattern.spread) step = std::fabs(std::fabs(pattern.angle) - 360.0) < 1e-9 ? pattern.angle / pattern.count : pattern.angle / (pattern.count - 1);
        if (!(std::fabs(step) > 1e-9)) return {QStringLiteral("Ripetizione: l'angolo deve essere diverso da zero."), {}};
        for (int i = 1; i < pattern.count; ++i) maps.append(rotationMap(pattern.center, i * step * M_PI / 180.0));
        rotates = true;
        break;
    }
    case 2:
        if (!(length(pattern.axisDirection) > 0.0)) return {QStringLiteral("Specchio: la retta di simmetria non e' valida."), {}};
        maps.append(mirrorMap(pattern.axisPoint, pattern.axisDirection));
        rotates = true;
        break;
    default:
        return {QStringLiteral("Ripetizione: tipo non valido."), {}};
    }
    if (maps.size() > 1000) return {QStringLiteral("Ripetizione: troppe istanze (al massimo 1000)."), {}};

    SketchObject work = sketch;
    // Nella ripetizione parametrica niente vincoli copiati: le copie sono gia' determinate.
    const QVector<SketchConstraint> copied = pattern.parametric ? QVector<SketchConstraint>() : copiableConstraints(sketch, selected, rotates, pattern.kind == 2);
    const QVector<SketchEntity> touched = appendMappedCopies(work, sketch, selected, maps, copied, rotates);
    if (pattern.parametric) {
        SketchConstraint c;
        c.type = ConstraintType::Pattern;
        SketchPatternData &data = c.pattern;
        data.kind = pattern.kind;
        for (const SketchEntity &e : selected) data.sources.append({e.kind, e.index, -1});
        for (const SketchEntity &e : touched) data.copies.append({e.kind, e.index, -1});
        data.count = pattern.count;
        data.count2 = pattern.kind == 0 ? std::max(1, pattern.count2) : 1;
        data.spacing = pattern.spacing;
        data.spacing2 = pattern.spacing2;
        data.angle = pattern.angle;
        data.spread = pattern.spread;
        data.dimensioned = data.dimensioned2 = pattern.dimensioned;
        // Direzioni: dalla retta di riferimento (con il suo verso: un verso
        // opposto diventa un passo negativo) o come angolo fisso.
        const auto direction = [&](const ConstraintRef &ref, const QPointF &d, ConstraintRef &out, double &degrees, double &spacing) {
            degrees = std::atan2(d.y(), d.x()) * 180.0 / M_PI;
            out = ConstraintRef();
            QPointF a, b;
            if (ref.kind == 2 && (ref.element == 1 || ref.element == 2)) {
                a = QPointF(0, 0);
                b = ref.element == 1 ? QPointF(1, 0) : QPointF(0, 1);
            } else if (ref.kind == 0 && ref.element >= 0 && ref.element < sketch.segments.size()) {
                a = sketch.segments.at(ref.element).first;
                b = sketch.segments.at(ref.element).second;
            } else {
                return;
            }
            if (!(length(b - a) > 0.0)) return;
            out = ref;
            if ((b - a).x() * d.x() + (b - a).y() * d.y() < 0.0) spacing = -spacing;
        };
        direction(pattern.directionRef, pattern.direction, data.direction, data.directionAngle, data.spacing);
        direction(pattern.direction2Ref, pattern.direction2, data.direction2, data.directionAngle2, data.spacing2);
        data.center = pattern.centerRef;
        data.centerPoint = pattern.center;
        data.axis = pattern.axisRef;
        data.axisPoint = pattern.axisPoint;
        data.axisDirection = pattern.axisDirection;
        c.first = data.sources.first();
        work.geometricConstraints.append(c);
    }
    refreshCoincidences(work, touched);
    sketch = work;
    if (created) *created = touched;
    return result;
}

SketchEditResult moveSketchEntities(SketchObject &sketch, const QVector<SketchEntity> &entities, const SketchMove &move,
                                    QVector<SketchEntity> *created) {
    const QVector<SketchEntity> selected = validEntities(sketch, entities);
    if (selected.isEmpty()) return {QStringLiteral("Sposta: scegli prima le entita'."), {}};
    if (!std::isfinite(move.angle) || !std::isfinite(move.translation.x()) || !std::isfinite(move.translation.y()))
        return {QStringLiteral("Sposta: valori non validi."), {}};
    const bool rotates = std::fabs(std::remainder(move.angle, 360.0)) > 1e-12;
    PlaneMap m = rotationMap(move.center, move.angle * M_PI / 180.0);  // prima la rotazione, poi la traslazione
    m.t += move.translation;
    if (!rotates && !(length(move.translation) > 0.0) && !move.copy) return {QStringLiteral("Sposta: indica uno spostamento o una rotazione."), {}};
    SketchObject work = sketch;
    QVector<SketchEntity> touched;
    if (move.copy) {
        touched = appendMappedCopies(work, sketch, selected, {m}, copiableConstraints(sketch, selected, rotates, false), rotates);
    } else {
        // Le entita' stesse: quelle ancorate dove erano (vincoli verso le altre
        // entita', fissi, orizzontali/verticali dopo una rotazione) perdono i
        // vincoli che non valgono piu' (refreshCoincidences).
        for (const SketchEntity &e : selected) {
            if (e.kind == 0) {
                SketchSegment &segment = work.segments[e.index];
                segment = {m.apply(segment.first), m.apply(segment.second)};
                if (rotates) {
                    work.constraints[e.index] = -1;
                    work.segmentAngles[e.index] = -1.0;
                }
            } else {
                work.curves[e.index] = mappedCurve(work.curves.at(e.index), m);
            }
            touched.append(e);
        }
        // Le quote delle entita' spostate si spostano con loro.
        for (SketchConstraint &c : work.geometricConstraints)
            if (c.placed && isEntityOf(selected, c.first) && (c.second.kind < 0 || isEntityOf(selected, c.second))) c.placement = m.apply(c.placement);
    }
    refreshCoincidences(work, touched);
    sketch = work;
    if (created) *created = touched;
    return {};
}

SketchEditResult editSketchPattern(SketchObject &sketch, int constraint, const SketchPatternData &values) {
    if (constraint < 0 || constraint >= sketch.geometricConstraints.size() || sketch.geometricConstraints.at(constraint).type != ConstraintType::Pattern)
        return {QStringLiteral("La ripetizione non esiste piu'."), {}};
    const SketchPatternData old = sketch.geometricConstraints.at(constraint).pattern;
    SketchPatternData next = old;
    next.count = values.count;
    next.count2 = old.kind == 0 ? std::max(1, values.count2) : 1;
    next.spacing = values.spacing;
    next.spacing2 = values.spacing2;
    next.angle = values.angle;
    next.spread = values.spread;
    next.dimensioned = values.dimensioned;
    next.dimensioned2 = values.dimensioned2;
    if (next.kind == 0 && (next.count < 1 || next.count * next.count2 < 2)) return {QStringLiteral("Ripetizione: servono almeno due istanze."), {}};
    if (next.kind == 1 && next.count < 2) return {QStringLiteral("Ripetizione: servono almeno due istanze."), {}};
    if (next.kind == 0 && (!(std::fabs(next.spacing) > connectionTolerance()) || (next.count2 > 1 && !(std::fabs(next.spacing2) > connectionTolerance()))))
        return {QStringLiteral("Ripetizione: il passo deve essere diverso da zero."), {}};
    if (next.instances() > 1000) return {QStringLiteral("Ripetizione: troppe istanze (al massimo 1000)."), {}};
    if (next.instances() == old.instances() && next.count == old.count) {
        sketch.geometricConstraints[constraint].pattern = next;
        return {};
    }
    // Istanze diverse: via le copie vecchie (e il vincolo), poi la ripetizione
    // rifatta dalle stesse sorgenti con i riferimenti rinumerati.
    SketchObject work = sketch;
    work.geometricConstraints.removeAt(constraint);
    QSet<int> segments, curves;
    for (const ConstraintRef &copy : old.copies)
        if (copy.kind == 0) segments.insert(copy.element);
        else if (copy.kind == 1) curves.insert(copy.element);
    QVector<int> curveMap;
    const QVector<int> segmentMap = removeSketchEntities(work, segments, curves, &curveMap);
    const auto remap = [&](ConstraintRef r) {
        if (r.kind == 0) r.element = segmentMap.value(r.element, -1);
        else if (r.kind == 1 && !curveMap.isEmpty()) r.element = curveMap.value(r.element, -1);
        return r;
    };
    ForgeCad::SketchPattern pattern;
    pattern.kind = next.kind;
    pattern.count = next.count;
    pattern.count2 = next.count2;
    pattern.spacing = next.spacing;
    pattern.spacing2 = next.spacing2;
    pattern.angle = next.angle;
    pattern.spread = next.spread;
    pattern.parametric = true;
    pattern.dimensioned = next.dimensioned;
    // Direzioni e riferimenti attuali (le rette danno la loro direzione: il segno sta nel passo).
    const auto lineDirection = [&](const ConstraintRef &ref, double degrees, ConstraintRef &out) {
        out = ref.kind >= 0 ? remap(ref) : ref;
        if (out.kind == 0 && out.element >= 0 && out.element < work.segments.size())
            return work.segments.at(out.element).second - work.segments.at(out.element).first;
        if (out.kind == 2) return out.element == 1 ? QPointF(1, 0) : QPointF(0, 1);
        out = ConstraintRef();
        return QPointF(std::cos(degrees * M_PI / 180.0), std::sin(degrees * M_PI / 180.0));
    };
    pattern.direction = lineDirection(old.direction, old.directionAngle, pattern.directionRef);
    pattern.direction2 = lineDirection(old.direction2, old.directionAngle2, pattern.direction2Ref);
    pattern.center = old.centerPoint;
    pattern.centerRef = old.center.kind >= 0 ? remap(old.center) : old.center;
    if (pattern.centerRef.kind >= 0) {
        QPointF c;
        if (pattern.centerRef.kind == 2) c = QPointF(0, 0);
        else if (pattern.centerRef.kind == 0 && pattern.centerRef.element >= 0) c = pattern.centerRef.point == 0 ? work.segments.at(pattern.centerRef.element).first
                                                                                                            : work.segments.at(pattern.centerRef.element).second;
        else if (pattern.centerRef.kind == 1 && pattern.centerRef.element >= 0) c = work.curves.at(pattern.centerRef.element).controlPoints.value(pattern.centerRef.point);
        pattern.center = c;
    }
    pattern.axisPoint = old.axisPoint;
    pattern.axisDirection = old.axisDirection;
    pattern.axisRef = old.axis.kind >= 0 ? remap(old.axis) : old.axis;
    if (pattern.axisRef.kind == 0 && pattern.axisRef.element >= 0) {
        pattern.axisPoint = work.segments.at(pattern.axisRef.element).first;
        pattern.axisDirection = work.segments.at(pattern.axisRef.element).second - pattern.axisPoint;
    } else if (pattern.axisRef.kind == 2) {
        pattern.axisPoint = QPointF(0, 0);
        pattern.axisDirection = pattern.axisRef.element == 1 ? QPointF(1, 0) : QPointF(0, 1);
    }
    QVector<SketchEntity> sources;
    for (const ConstraintRef &r : old.sources) {
        const ConstraintRef m = remap(r);
        if (m.element < 0) return {QStringLiteral("La ripetizione non e' valida (entita' di partenza mancanti)."), {}};
        sources.append({m.kind, m.element});
    }
    // Il passo con il suo segno vale gia' lungo la retta: la direzione data e' quella della retta.
    SketchEditResult result = patternSketchEntities(work, sources, pattern);
    if (!result.error.isEmpty()) return result;
    // Il vincolo nuovo e' in fondo: con il segno del passo di prima.
    work.geometricConstraints.last().parameterId = sketch.geometricConstraints.at(constraint).parameterId;
    SketchPatternData &created = work.geometricConstraints.last().pattern;
    created.spacing = next.spacing;
    created.spacing2 = next.spacing2;
    created.dimensioned2 = next.dimensioned2;
    created.directionAngle = old.directionAngle;
    created.directionAngle2 = old.directionAngle2;
    result.segmentMap = composeEntityMaps(segmentMap, result.segmentMap, sketch.segments.size());
    result.curveMap = composeEntityMaps(curveMap, result.curveMap, sketch.curves.size());
    // Le copie delle celle sopravvissute mantengono lo stesso tratto sorgente.
    // L'indice lineare della cella cambia quando cambia la larghezza della griglia.
    const auto columns = old.sources.size();
    if (columns && columns == created.sources.size()) {
        const int oldWidth = old.kind == 2 ? 2 : old.count;
        const int newWidth = next.kind == 2 ? 2 : next.count;
        for (qsizetype slot = 0; oldWidth > 0 && slot < old.copies.size(); ++slot) {
            const qsizetype instance = slot / columns + 1;
            const auto row = instance / oldWidth, column = instance % oldWidth;
            if (column >= newWidth || row >= next.count2) continue;
            const auto moved = created.copies.value((row * newWidth + column - 1) * columns + slot % columns);
            const auto &prior = old.copies.at(slot);
            if (prior.kind != moved.kind || (prior.kind != 0 && prior.kind != 1)
                || prior.element < 0 || moved.element < 0) continue;
            auto &map = prior.kind == 0 ? result.segmentMap : result.curveMap;
            if (prior.element >= map.size() || map.at(prior.element) >= 0) continue;
            const auto &oldSources = prior.kind == 0 ? sketch.segmentSources : sketch.curveSources;
            auto &newSources = prior.kind == 0 ? work.segmentSources : work.curveSources;
            const auto size = prior.kind == 0 ? work.segments.size() : work.curves.size();
            newSources.materialize(size);
            newSources.ids[moved.element] = oldSources.id(prior.element);
            map[prior.element] = moved.element;
        }
    }
    sketch = work;
    return result;
}

bool scaleSketchForFirstDimension(SketchObject &sketch, SketchConstraint &dimension, const QPointF &preferredCenter) {
    const auto isLength = [](ConstraintType type) {
        return isDimension(type) && type != ConstraintType::Angle;
    };
    if (!isLength(dimension.type) || dimension.type == ConstraintType::Offset
        || !std::isfinite(dimension.value) || dimension.value <= 0.0
        || !finiteSketchNumbers(sketch))
        return false;
    for (double length : sketch.segmentLengths)
        if (length > 0.0) return false;
    QSet<int> linkedSegments, linkedCurves;
    for (const auto &link : sketch.linkedReferences) {
        if (!link || !link->error.isEmpty()) return false;
        for (const ConstraintRef &ref : link->entities) {
            if (ref.element < 0) return false;
            if (ref.kind == 0 && ref.element < sketch.segments.size()) linkedSegments.insert(ref.element);
            else if (ref.kind == 1 && ref.element < sketch.curves.size()) linkedCurves.insert(ref.element);
            else return false;
        }
    }
    const auto isLinked = [&](const ConstraintRef &ref) {
        return (ref.kind == 0 && linkedSegments.contains(ref.element))
            || (ref.kind == 1 && linkedCurves.contains(ref.element));
    };
    for (int i = 0; i < sketch.curves.size(); ++i) {
        const auto &curve = sketch.curves.at(i);
        if (!linkedCurves.contains(i) && (curve.referenceCurve || (curve.tool == DrawingTool::Converted && curve.degree == 0)))
            return false;
    }

    const auto usesPlane = [](const SketchConstraint &constraint) {
        return constraint.first.kind == 2 || constraint.second.kind == 2 || constraint.third.kind == 2;
    };
    const auto samePoint = [](const QPointF &a, const QPointF &b) {
        return a.x() == b.x() && a.y() == b.y();
    };
    bool keepOrigin = usesPlane(dimension);
    bool hasFixedPoint = false;
    QPointF fixedPoint;
    const auto anchorAt = [&](const QPointF &position) {
        if (hasFixedPoint && !samePoint(position, fixedPoint)) return false;
        hasFixedPoint = true;
        fixedPoint = position;
        return true;
    };
    for (const CoincidentConstraint &constraint : sketch.coincidentConstraints)
        keepOrigin = keepOrigin || constraint.firstKind == 2 || constraint.secondKind == 2;
    for (const SketchConstraint &constraint : sketch.geometricConstraints) {
        if (isLength(constraint.type) || constraint.type == ConstraintType::Pierce) return false;
        // Un asse usato solo per la direzione non impone il centro dell'omotetia.
        if (constraint.type != ConstraintType::Angle && constraint.type != ConstraintType::Parallel
            && constraint.type != ConstraintType::Perpendicular)
            keepOrigin = keepOrigin || usesPlane(constraint);
        if (constraint.type == ConstraintType::Pattern) {
            const SketchPatternData &pattern = constraint.pattern;
            if (pattern.kind == 0) {
                if (pattern.dimensioned || (pattern.count2 > 1 && pattern.dimensioned2)) return false;
            } else if (pattern.kind == 1) {
                keepOrigin = keepOrigin || pattern.center.kind == 2;
            } else if (pattern.kind == 2) {
                keepOrigin = keepOrigin || pattern.axis.kind == 2;
            }
        } else if (constraint.type == ConstraintType::Fix && !isLinked(constraint.first)) {
            if (constraint.positions.isEmpty()) return false;
            for (const QPointF &position : constraint.positions)
                if (!anchorAt(position)) return false;
        } else if (constraint.type == ConstraintType::Coincident && isLinked(constraint.first) != isLinked(constraint.second)) {
            QPointF position;
            const auto &external = isLinked(constraint.first) ? constraint.first : constraint.second;
            if (refPoint(sketch, external, position) && !anchorAt(position)) return false;
        } else if (constraint.type == ConstraintType::Midpoint && !isLinked(constraint.first)
                   && constraint.second.kind == 0 && isLinked(constraint.second)) {
            const auto &line = sketch.segments.at(constraint.second.element);
            if (!anchorAt(0.5 * line.first + 0.5 * line.second)) return false;
        }
    }
    if (keepOrigin && hasFixedPoint && !samePoint(fixedPoint, QPointF())) return false;
    QPointF center = sketch.linkedReferences.isEmpty() ? preferredCenter : QPointF();
    if (keepOrigin) center = QPointF();
    else if (hasFixedPoint) center = fixedPoint;

    const double measured = currentMeasure(sketch, dimension);
    if (!std::isfinite(measured) || measured <= 0.0) return false;
    const double factor = dimension.value / measured;
    if (!std::isfinite(factor) || factor <= 0.0 || factor == 1.0) return false;

    const auto scaled = [center, factor](const QPointF &point) {
        return QPointF(std::fma(factor, point.x() - center.x(), center.x()),
                       std::fma(factor, point.y() - center.y(), center.y()));
    };
    SketchObject work = sketch;
    // Le entità proiettate sono cache della sorgente. Solo la geometria locale cambia scala.
    for (int i = 0; i < work.segments.size(); ++i) {
        if (linkedSegments.contains(i)) continue;
        auto &segment = work.segments[i];
        segment.first = scaled(segment.first);
        segment.second = scaled(segment.second);
    }
    for (int i = 0; i < work.curves.size(); ++i) {
        if (linkedCurves.contains(i)) continue;
        auto &curve = work.curves[i];
        for (QPointF &point : curve.controlPoints) point = scaled(point);
        for (auto &handles : curve.tangentHandles) {
            handles.first = scaled(handles.first);
            handles.second = scaled(handles.second);
        }
        for (QPointF &sample : curve.samples) {
            sample = scaled(sample);
            if (!std::isfinite(sample.x()) || !std::isfinite(sample.y())) return false;
        }
    }
    for (SketchConstraint &constraint : work.geometricConstraints) {
        if (constraint.placed) constraint.placement = scaled(constraint.placement);
        if (constraint.type != ConstraintType::Pattern) continue;
        auto &pattern = constraint.pattern;
        if (pattern.kind == 0) {
            pattern.spacing *= factor;
            if (pattern.count2 > 1) pattern.spacing2 *= factor;
        } else if (pattern.kind == 1) {
            pattern.centerPoint = scaled(pattern.centerPoint);
        } else if (pattern.kind == 2) {
            pattern.axisPoint = scaled(pattern.axisPoint);
        }
    }
    if (!finiteSketchNumbers(work)) return false;
    // Una proiezione fissa può restare incidente anche dopo l'omotetia (es. la base
    // su un piano standard). Verifica i vincoli misti prima di pubblicare la copia.
    if (!sketch.linkedReferences.isEmpty()) {
        for (const auto &constraint : work.geometricConstraints) {
            if ((isLinked(constraint.first) || isLinked(constraint.second) || isLinked(constraint.third)
                 || constraint.type == ConstraintType::Pattern)
                && constraintError(work, constraint) > sketchConnectionTolerance())
                return false;
        }
    }
    const double scaledMeasure = currentMeasure(work, dimension);
    if (!std::isfinite(scaledMeasure) || scaledMeasure <= 0.0
        || std::abs(scaledMeasure - dimension.value) > sketchConnectionTolerance())
        return false;
    const QPointF placement = dimension.placed ? scaled(dimension.placement) : dimension.placement;
    if (!std::isfinite(placement.x()) || !std::isfinite(placement.y())) return false;
    sketch = std::move(work);
    dimension.placement = placement;
    return true;
}

}

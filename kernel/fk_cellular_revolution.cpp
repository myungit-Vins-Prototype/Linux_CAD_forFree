#include "fk_cellular_revolution.h"

#include "fk_body_check.h"
#include "fk_cancel.h"
#include "fk_precision.h"
#include "fk_bspline_surface.h"
#include "fk_curve.h"
#include "fk_nurbs.h"
#include "fk_boolean.h"
#include "fk_classify_uv.h"
#include "fk_parallel.h"
#include "fk_revolve.h"
#include "fk_sweep.h"
#include "fk_transform.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace ForgeCad::Kernel {
namespace {

using Poly = std::vector<long double>;
using H = std::array<long double, 4>;
constexpr int angularDegree = 4;
constexpr int maxMeridianDegree = 5;
constexpr int maxCellsPerLevel = 144;
constexpr double layerStep = .34;
constexpr Interval unit{0, 1};

long double choose(int a, int b) {
    long double c = 1;
    for (int k = 1; k <= b; k++)
        c = c * (a + 1 - k) / k;
    return c;
}

Poly mul(const Poly &a, const Poly &b) {
    const int p = int(a.size()) - 1, q = int(b.size()) - 1;
    Poly c(p + q + 1);
    for (int i = 0; i <= p; i++)
        for (int j = 0; j <= q; j++)
            c[i + j] += a[i] * b[j] * choose(p, i) * choose(q, j) / choose(p + q, i + j);
    return c;
}

Poly elevated(const Poly &p, int degree) {
    return mul(p, Poly(degree + 2 - p.size(), 1));
}

std::pair<Poly, Poly> split(Poly net, long double t) {
    Poly left(net.size()), right(net.size());
    const int degree = int(net.size()) - 1;
    left[0] = net.front();
    right[degree] = net.back();
    for (int i = 1; i <= degree; ++i) {
        for (int j = 0; j <= degree - i; ++j)
            net[j] = (1 - t) * net[j] + t * net[j + 1];
        left[i] = net.front();
        right[degree - i] = net[degree - i];
    }
    return {std::move(left), std::move(right)};
}

Poly restrictTo(const Poly &net, double lo, double hi) {
    Poly prefix = hi == 1 ? net : split(net, hi).first;
    return lo == 0 ? prefix : split(std::move(prefix), lo / hi).second;
}

// Una parte positiva dell'inviluppo Bernstein certifica tutto l'intervallo.
bool boundedBelow(const Poly &net, long double bound, int depth = 12) {
    if (net.front() < bound || net.back() < bound)
        return false;
    if (*std::min_element(net.begin(), net.end()) >= bound)
        return true;
    if (depth == 0)
        return false;
    const auto [left, right] = split(net, .5L);
    return boundedBelow(left, bound, depth - 1) && boundedBelow(right, bound, depth - 1);
}

Poly determinant(const Poly &x, const Poly &y) {
    const auto derivative = [](const Poly &p) {
        Poly d(p.size() - 1);
        for (std::size_t i = 0; i < d.size(); ++i)
            d[i] = d.size() * (p[i + 1] - p[i]);
        return d;
    };
    auto result = mul(x, derivative(y));
    const auto other = mul(y, derivative(x));
    for (std::size_t i = 0; i < result.size(); ++i)
        result[i] -= other[i];
    return result;
}
std::vector<double> knots(int degree) {
    std::vector<double> k(degree + 1, 0.);
    k.insert(k.end(), degree + 1, 1.);
    return k;
}

struct Arc {
    Poly c, s, w;
};
Arc arc(double a, double b) {
    const double m = (a + b) / 2;
    return {{std::cos(a), std::cos(m), std::cos(b)},
            {std::sin(a), std::sin(m), std::sin(b)},
            {1, std::cos((b - a) / 2), 1}};
}

struct Segment {
    Vec2 a, b;
    double circleRadius = 0;
    double axialCenter = 0;
    Arc spline{};
    double radialCenter = 0;

    bool isSpline() const { return !spline.w.empty(); }
    Vec2 splinePole(std::size_t i) const {
        return {double(spline.c[i] / spline.w[i]), double(spline.s[i] / spline.w[i])};
    }

    double angle(Vec2 p) const { return std::atan2(p.y() - axialCenter, p.x() - radialCenter); }
    double sweep() const { return std::remainder(angle(b) - angle(a), kTwoPi); }
    Vec2 at(double t) const {
        if (isSpline()) {
            const long double w = split(spline.w, t).first.back();
            return {double(split(spline.c, t).first.back() / w), double(split(spline.s, t).first.back() / w)};
        }
        if (circleRadius == 0)
            return a + t * (b - a);
        const double v = angle(a) + t * sweep();
        return {radialCenter + circleRadius * std::cos(v), axialCenter + circleRadius * std::sin(v)};
    }
    double length() const {
        if (!isSpline())
            return circleRadius > 0 ? circleRadius * std::abs(sweep()) : distance(a, b);
        double length = 0.;
        for (std::size_t i = 1; i < spline.w.size(); ++i)
            length += distance(splinePole(i - 1), splinePole(i));
        return length;
    }
    double atRadius(double radius) const {
        if (isSpline()) {
            const bool rising = a.x() < b.x();
            if (!(radius > std::min(a.x(), b.x()) && radius < std::max(a.x(), b.x())))
                return -1;
            double lo = 0., hi = 1.;
            for (int i = 0; i < 53; ++i) {
                const double mid = (lo + hi) / 2.;
                if ((at(mid).x() < radius) == rising)
                    lo = mid;
                else
                    hi = mid;
            }
            return (lo + hi) / 2.;
        }
        if (circleRadius == 0)
            return (radius - a.x()) / (b.x() - a.x());
        const double v = std::acos((radius - radialCenter) / circleRadius);
        const double angleOnArc = std::copysign(v, std::sin(angle(a) + .5 * sweep()));
        return std::remainder(angleOnArc - angle(a), kTwoPi) / sweep();
    }
    Arc span(double lo, double hi) const {
        if (isSpline())
            return {restrictTo(spline.c, lo, hi), restrictTo(spline.s, lo, hi), restrictTo(spline.w, lo, hi)};
        if (circleRadius == 0) {
            const Vec2 p = at(lo), q = at(hi), mid = (p + q) * .5;
            return {{p.x(), mid.x(), q.x()}, {p.y(), mid.y(), q.y()}, {1, 1, 1}};
        }
        const double start = angle(a), delta = sweep();
        auto t = arc(start + delta * lo, start + delta * hi);
        for (int i = 0; i < 3; i++) {
            t.c[i] = radialCenter * t.w[i] + circleRadius * t.c[i];
            t.s[i] = axialCenter * t.w[i] + circleRadius * t.s[i];
        }
        return t;
    }
};

struct Meridian {
    Frame3 frame;
    std::vector<Segment> profile;
    double radius = 0;
    double length = 0;
    double portLimit = 0;
};

[[noreturn]] void unsupportedMeridian() {
    throw std::invalid_argument("Celle a più livelli: serve un solido di rivoluzione completo con meridiano "
                                "chiuso sull’asse e livelli separabili.");
}

std::optional<Frame3> surfaceAxis(const Surface &s) {
    switch (s.type()) {
    case SurfaceType::Cylinder:
        return static_cast<const CylindricalSurface &>(s).frame();
    case SurfaceType::Cone:
        return static_cast<const ConicalSurface &>(s).frame();
    case SurfaceType::Sphere:
        return static_cast<const SphericalSurface &>(s).frame();
    case SurfaceType::Torus:
        return static_cast<const ToroidalSurface &>(s).frame();
    case SurfaceType::Revolution: {
        const auto &r = static_cast<const RevolutionSurface &>(s);
        const Vec3 axis = r.axisDirection();
        const Vec3 radial = std::abs(axis.x()) < .9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
        return Frame3(r.axisPoint(), axis, radial);
    }
    default:
        return std::nullopt;
    }
}

struct Ring {
    Vec2 point;
    double direction;
};

Ring ringOnAxis(const Body &body, LoopId loop, const Frame3 &frame, double tol) {
    const auto &l = body.loop(loop);
    if (l.isolatedVertex.valid()) {
        const auto p = frame.toLocal(body.vertex(l.isolatedVertex).point);
        if (std::hypot(p.x(), p.y()) > tol)
            unsupportedMeridian();
        return {{0, p.z()}, 0};
    }
    const auto fins = body.loopFins(loop);
    Ring result{};
    double angle = 0;
    for (const auto fin : fins) {
        const auto &data = body.fin(fin);
        const auto &e = body.edge(data.edge);
        const Curve<3> *curve = e.curve.get();
        while (curve && curve->type() == CurveType::Trimmed)
            curve = static_cast<const TrimmedCurve<3> *>(curve)->basis().get();
        if (!curve || curve->type() != CurveType::Circle)
            unsupportedMeridian();
        const auto &circle = static_cast<const Circle<3> &>(*curve);
        const auto c = frame.toLocal(circle.center());
        if (std::hypot(c.x(), c.y()) > tol ||
            norm(cross(cross(circle.xAxis(), circle.yAxis()), frame.zDir())) > 1e-8)
            unsupportedMeridian();
        const Vec2 circlePoint{circle.radius(), c.z()};
        const double t = .5 * (e.range.lo + e.range.hi);
        const Vec3 point = e.curve->point(t) - circle.center();
        const double orientation =
            dot(cross(point, e.curve->derivative(t)), frame.zDir()) * (data.sense ? 1.0 : -1.0);
        if (angle == 0)
            result = {circlePoint, orientation};
        else if (distance(circlePoint, result.point) > tol || orientation * result.direction <= 0)
            unsupportedMeridian();
        angle += e.range.length();
    }
    if (std::abs(angle - kTwoPi) > 1e-7)
        unsupportedMeridian();
    return result;
}

// Two complete circular trims bound the active meridian. Test the
// interior in the native face so complementary periodic arcs are not
// mistaken for the cap. Each retained half is monotone in axial height.
void appendToroidalMeridian(const Body &body, FaceId face, const ToroidalSurface &torus,
                            const Frame3 &frame, std::vector<Ring> rings, double tol,
                            std::vector<Segment> &parts) {
    if (rings.size() != 2 || rings[0].point.x() <= tol || rings[1].point.x() <= tol)
        unsupportedMeridian();
    if (rings[0].point.y() > rings[1].point.y())
        std::swap(rings[0], rings[1]);
    const Vec2 a = rings[0].point, b = rings[1].point;
    const Vec2 center{torus.majorRadius(), frame.toLocal(torus.frame().origin()).z()};
    const double radius = torus.minorRadius();
    if (b.y() - a.y() <= tol || std::abs(distance(a, center) - radius) > tol ||
        std::abs(distance(b, center) - radius) > tol)
        unsupportedMeridian();

    const double direction = dot(frame.zDir(), torus.frame().zDir()) > 0. ? 1. : -1.;
    const FaceParameterClassifier classifier(body, face, tol);
    for (double side : {1., -1.}) {
        if (side * (a.x() - center.x()) < -tol || side * (b.x() - center.x()) < -tol)
            continue;
        const auto angle = [&](Vec2 p) {
            const double half = std::atan2(p.y() - center.y(), std::max(0., side * (p.x() - center.x())));
            return side > 0. ? half : kPi - half;
        };
        const double v0 = angle(a), v1 = angle(b);
        constexpr double longitude = .7;
        if (classifier.classify({longitude, direction * v0}) != PointLocation::Boundary ||
            classifier.classify({longitude, direction * v1}) != PointLocation::Boundary ||
            classifier.classify({longitude, direction * (v0 + .5 * (v1 - v0))}) != PointLocation::Inside)
            continue;

        // Split at the radial extremum. The exact circular spans then
        // have monotone radius as well as height, including near the axis.
        const bool passesEquator = a.y() < center.y() && b.y() > center.y();
        const Vec2 equator{center.x() + side * radius, center.y()};
        if (passesEquator && equator.x() <= tol)
            continue;
        const auto append = [&](Vec2 from, Vec2 to) {
            parts.push_back({from, to, radius, center.y(), {}, center.x()});
        };
        if (passesEquator) {
            append(a, equator);
            append(equator, b);
        } else {
            append(a, b);
        }
        return;
    }
    unsupportedMeridian();
}

void appendSplineMeridian(const RevolutionSurface &surface, const Frame3 &frame,
                          const std::vector<Ring> &rings, double tol, std::vector<Segment> &parts) {
    const auto domain = surface.vDomain();
    if (!domain.isFinite() || domain.length() <= 0. || surface.isVPeriodic())
        unsupportedMeridian();
    const Vec3 first = frame.toLocal(surface.meridian()->point(domain.lo));
    const Vec3 last = frame.toLocal(surface.meridian()->point(domain.hi));
    const auto ringPoint = [](const Vec3 &p) { return Vec2{std::hypot(p.x(), p.y()), p.z()}; };
    const Vec2 start = ringPoint(first), end = ringPoint(last);
    const auto matches = [&](const Vec2 &p) {
        return std::count_if(rings.begin(), rings.end(), [&](const Ring &r) {
            return distance(p, r.point) <= tol;
        }) == 1;
    };
    // La faccia intera ha per limiti i cerchi alle estremità del dominio.
    // Una rivoluzione nativa può omettere il loop al polo sull'asse.
    const std::size_t missing = std::size_t(rings.size() < 2 && start.x() <= tol && !matches(start)) +
                                std::size_t(rings.size() < 2 && end.x() <= tol && !matches(end));
    if (rings.size() + missing != 2 ||
        (start.x() > tol && !matches(start)) || (end.x() > tol && !matches(end)) ||
        std::any_of(rings.begin(), rings.end(), [&](const Ring &r) {
            return distance(start, r.point) > tol && distance(end, r.point) > tol;
        }))
        unsupportedMeridian();

    const auto pieces = rationalBezierPieces(*surface.meridian(), domain);
    Vec2 direction;
    for (const auto &piece : pieces)
        for (const auto &p : piece.poles()) {
            const Vec3 local = frame.toLocal(p);
            const Vec2 a{local.x(), local.y()};
            if (norm(a) > norm(direction))
                direction = a;
        }
    if (norm(direction) <= tol)
        unsupportedMeridian();
    direction = normalized(direction);
    const auto begin = parts.size();
    for (const auto &piece : pieces) {
        if (piece.degree() < 1 || piece.degree() > maxMeridianDegree)
            throw std::invalid_argument("Celle a più livelli: meridiano spline oltre il grado 5.");
        long double maxWeight = 0.;
        for (int i = 0; i <= piece.degree(); ++i)
            maxWeight = std::max(maxWeight, (long double)piece.weight(i));
        Arc net;
        for (int i = 0; i <= piece.degree(); ++i) {
            const Vec3 p = frame.toLocal(piece.poles()[i]);
            const Vec2 radial{p.x(), p.y()};
            const double r = dot(radial, direction);
            const long double w = piece.weight(i) / maxWeight;
            if (!(w > 0.) || !std::isfinite(w) || r < -tol ||
                norm(radial - r * direction) > tol)
                unsupportedMeridian();
            net.c.push_back(std::max(0., r) * w);
            net.s.push_back(p.z() * w);
            net.w.push_back(w);
        }
        Segment segment;
        segment.spline = std::move(net);
        segment.a = segment.splinePole(0);
        segment.b = segment.splinePole(segment.spline.w.size() - 1);
        parts.push_back(std::move(segment));
    }
    if (parts.size() == begin)
        unsupportedMeridian();
    if (parts.size() == begin + 1 && start.x() <= tol && end.x() <= tol) {
        const auto whole = std::move(parts.back());
        parts.pop_back();
        const Vec2 middle = whole.at(.5);
        parts.push_back({whole.a, middle, 0, 0, whole.span(0, .5)});
        parts.push_back({middle, whole.b, 0, 0, whole.span(.5, 1)});
    }
}

Meridian extractMeridian(const Body &source) {
    if (source.isSheet() || source.shells().size() != 1 || source.faces().empty())
        unsupportedMeridian();
    std::optional<Frame3> frame;
    for (auto id : source.faces()) {
        const auto &f = source.face(id);
        if (!f.surface)
            unsupportedMeridian();
        if (auto candidate = surfaceAxis(*f.surface)) {
            frame = candidate;
            if (f.surface->type() != SurfaceType::Sphere)
                break;
        }
    }
    if (!frame)
        unsupportedMeridian();

    const double tol = 8 * booleanConnectionTolerance();
    std::vector<Segment> parts;
    bool curvedMeridian = false;
    for (auto id : source.faces()) {
        const auto &face = source.face(id);
        if (!face.surface)
            unsupportedMeridian();
        const auto &s = *face.surface;
        if (auto axis = surfaceAxis(s)) {
            const auto o = frame->toLocal(axis->origin());
            if (std::hypot(o.x(), o.y()) > tol ||
                (s.type() != SurfaceType::Sphere && norm(cross(axis->zDir(), frame->zDir())) > 1e-8))
                unsupportedMeridian();
        } else if (s.type() != SurfaceType::Plane)
            unsupportedMeridian();
        std::vector<Ring> boundary;
        const bool fullSphere = s.type() == SurfaceType::Sphere && source.counts().faces == 1 &&
                                face.loops.size() == 1 &&
                                source.loop(face.loops.front()).isolatedVertex.valid();
        // La sfera intera nativa ha un vertice di appoggio isolato,
        // anche all'equatore. Non e' un limite del meridiano.
        if (!fullSphere)
            for (auto loop : face.loops)
                boundary.push_back(ringOnAxis(source, loop, *frame, tol));

        if (s.type() == SurfaceType::Plane) {
            const auto &plane = static_cast<const Plane &>(s);
            if (boundary.size() != 1 || boundary[0].point.x() <= tol ||
                norm(cross(plane.frame().zDir(), frame->zDir())) > 1e-8)
                unsupportedMeridian();
            const Vec2 point = boundary[0].point, pole{0, point.y()};
            const bool upper = dot(plane.frame().zDir(), frame->zDir()) * (face.sense ? 1.0 : -1.0) > 0;
            parts.push_back(upper ? Segment{point, pole} : Segment{pole, point});
        } else if (s.type() == SurfaceType::Sphere) {
            const auto &sphere = static_cast<const SphericalSurface &>(s);
            const double radius = sphere.radius(), center = frame->toLocal(sphere.frame().origin()).z();
            if (boundary.empty())
                boundary = {{{0, center - radius}, 0}, {{0, center + radius}, 0}};
            else if (boundary.size() == 1 && boundary[0].point.x() > tol)
                boundary.push_back({{0, center + (boundary[0].direction > 0 ? radius : -radius)}, 0});
            if (boundary.size() != 2)
                unsupportedMeridian();
            if (boundary[0].point.y() > boundary[1].point.y())
                std::swap(boundary[0], boundary[1]);
            const Vec2 a = boundary[0].point, b = boundary[1].point, eq{radius, center};
            if (std::abs(distance(a, {0, center}) - radius) > tol ||
                std::abs(distance(b, {0, center}) - radius) > tol || a.y() >= b.y())
                unsupportedMeridian();
            if (a.y() < center - tol && b.y() > center + tol) {
                parts.push_back({a, eq, radius, center});
                parts.push_back({eq, b, radius, center});
            } else
                parts.push_back({a, b, radius, center});
        } else if (s.type() == SurfaceType::Torus) {
            appendToroidalMeridian(source, id, static_cast<const ToroidalSurface &>(s), *frame,
                                    std::move(boundary), tol, parts);
            curvedMeridian = true;
        } else if (s.type() == SurfaceType::Revolution) {
            appendSplineMeridian(static_cast<const RevolutionSurface &>(s), *frame, boundary, tol, parts);
            curvedMeridian = true;
        } else {
            if (boundary.size() != 2)
                unsupportedMeridian();
            auto a = boundary[0].point, b = boundary[1].point;
            if (a.y() > b.y())
                std::swap(a, b);
            if (a.y() >= b.y())
                unsupportedMeridian();
            parts.push_back({a, b});
        }
    }
    double lowerPole = std::numeric_limits<double>::infinity();
    double upperPole = -lowerPole;
    for (const auto &part : parts) {
        for (const auto &end : {part.a, part.b}) {
            if (end.x() <= tol) {
                lowerPole = std::min(lowerPole, end.y());
                upperPole = std::max(upperPole, end.y());
            }
        }
    }
    if (parts.size() < 2 || upperPole - lowerPole <= tol)
        unsupportedMeridian();
    const double mid = .5 * (lowerPole + upperPole);
    const auto polarAngle = [mid](const Vec2 &p) { return std::atan2(p.y() - mid, p.x()); };
    // Una campata spline può tornare indietro in quota. L’ordine delle
    // fasce è dato dall’angolo rispetto al centro dei gusci omotetici.
    for (auto &part : parts) {
        if (part.isSpline() && polarAngle(part.a) > polarAngle(part.b)) {
            std::swap(part.a, part.b);
            std::reverse(part.spline.c.begin(), part.spline.c.end());
            std::reverse(part.spline.s.begin(), part.spline.s.end());
            std::reverse(part.spline.w.begin(), part.spline.w.end());
        }
    }
    std::sort(parts.begin(), parts.end(), [&](const Segment &a, const Segment &b) {
        return polarAngle(a.a) < polarAngle(b.a);
    });
    if (parts.front().a.x() > tol || parts.back().b.x() > tol)
        unsupportedMeridian();
    Meridian result{Frame3(frame->origin() + mid * frame->zDir(), frame->zDir(), frame->xDir()), {}, 0, 0};
    bool descending = false;
    for (auto &part : parts) {
        part.a[1] -= mid;
        part.b[1] -= mid;
        part.axialCenter -= mid;
        if (!result.profile.empty() && distance(result.profile.back().b, part.a) > tol)
            unsupportedMeridian();
        const double dr = part.b.x() - part.a.x();
        const double partLength = part.length();
        if ((!curvedMeridian && descending && dr > tol) || partLength <= tol)
            unsupportedMeridian();
        if (dr < -tol)
            descending = true;
        if (part.isSpline()) {
            auto &spline = part.spline;
            for (std::size_t i = 0; i < spline.w.size(); ++i)
                spline.s[i] -= mid * spline.w[i];
            // R Z' - Z R' non cambia segno dividendo per W².
            // La monotonia polare separa i gusci omotetici anche lungo i rientri.
            if (!boundedBelow(determinant(spline.c, spline.s), tol * tol))
                unsupportedMeridian();
            if ((part.a.x() <= tol && !boundedBelow(determinant(spline.w, spline.c), 0.)) ||
                (part.b.x() <= tol && !boundedBelow(determinant(spline.c, spline.w), 0.)))
                unsupportedMeridian();
            for (std::size_t i = 0; i < spline.w.size(); ++i)
                result.radius = std::max(result.radius, part.splinePole(i).x());
        } else if (part.radialCenter > 0.) {
            const auto arc = part.span(0., 1.);
            if (!boundedBelow(determinant(arc.c, arc.s), tol * tol))
                unsupportedMeridian();
        } else {
            const double turn =
                part.circleRadius > 0
                    ? part.circleRadius + std::min(part.axialCenter * std::sin(part.angle(part.a)),
                                                   part.axialCenter * std::sin(part.angle(part.b)))
                    : part.a.x() * part.b.y() - part.a.y() * part.b.x();
            if (!(turn > tol))
                unsupportedMeridian();
        }
        result.radius = std::max({result.radius, part.a.x(), part.b.x()});
        result.length += partLength;
        result.profile.push_back(part);
    }
    if (result.radius <= tol || result.profile.front().b.x() <= tol || result.profile.back().a.x() <= tol)
        unsupportedMeridian();
    // Sezioni interne non toccano l'asse. I due tratti terminali
    // servono anche a ricavare le gole del condotto centrale.
    for (std::size_t i = 1; i < result.profile.size(); i++)
        if (result.profile[i].a.x() <= tol)
            unsupportedMeridian();
    result.portLimit = .058 * result.radius;
    const auto limitPort = [&](double r) {
        if (r > tol)
            result.portLimit = std::min(result.portLimit, .24 * r);
    };
    for (const auto &part : result.profile) {
        limitPort(part.a.x());
        limitPort(part.b.x());
        for (std::size_t i = 1; i + 1 < part.spline.w.size(); ++i) {
            const double r = part.splinePole(i).x();
            // Un polo iniziale sull'asse può ripetersi in una campata terminale.
            if (r <= tol && part.a.x() > tol && part.b.x() > tol)
                unsupportedMeridian();
            limitPort(r);
        }
    }
    return result;
}

struct Band {
    Arc meridian;
    double minRadius;
};

std::vector<int> subdivisions(const Meridian &m, double pitch) {
    std::vector<int> counts;
    int total = 0;
    for (std::size_t i = 0; i < m.profile.size(); i++) {
        const auto &part = m.profile[i];
        const double wanted = std::ceil(part.length() / pitch);
        if (wanted > 30 || !std::isfinite(wanted))
            throw std::domain_error("Celle a più livelli: aumenta il passo del meridiano.");
        const int minimum = i == 0 || i + 1 == m.profile.size() ? 2 : 1;
        const int count = std::max(minimum, int(wanted));
        total += count;
        if (total > 30)
            throw std::domain_error(
                "Celle a più livelli: il meridiano richiede troppe fasce al passo scelto.");
        counts.push_back(count);
    }
    return counts;
}

std::vector<Band> bands(const Meridian &m, const std::vector<int> &rows, double port) {
    std::vector<Band> result;
    for (std::size_t i = 0; i < m.profile.size(); i++) {
        const auto &part = m.profile[i];
        const double from = i == 0 ? part.atRadius(port) : 0;
        const double to = i + 1 == m.profile.size() ? part.atRadius(port) : 1;
        if (!(from < to && from >= 0 && to <= 1))
            throw std::domain_error("Celle a più livelli: apertura assiale fuori dal meridiano.");
        for (int j = 0; j < rows[i]; j++) {
            const double a = from + (to - from) * j / rows[i], b = from + (to - from) * (j + 1) / rows[i];
            auto meridian = part.span(a, b);
            double minRadius = std::min(part.at(a).x(), part.at(b).x());
            if (part.isSpline())
                for (std::size_t k = 0; k < meridian.w.size(); ++k)
                    minRadius = std::min(minRadius, double(meridian.c[k] / meridian.w[k]));
            if (!(minRadius >= port - booleanConnectionTolerance()))
                throw std::domain_error("Celle a più livelli: il condotto assiale interseca il meridiano.");
            result.push_back({std::move(meridian), minRadius});
        }
    }
    return result;
}

Vec3 point(H a) {
    return {double(a[0] / a[3]), double(a[1] / a[3]), double(a[2] / a[3])};
}

struct Patch {
    static constexpr int uDegree = angularDegree;
    int vDegree;
    std::array<std::vector<H>, uDegree + 1> h;

    Patch(const Arc &angle, const Band &band, double radius, double depth)
        : vDegree(int(band.meridian.w.size()) + 1) {
        const auto cx = elevated(angle.c, uDegree), sy = elevated(angle.s, uDegree),
                   wa = elevated(angle.w, uDegree);
        const auto cr = elevated(band.meridian.c, vDegree), zz = elevated(band.meridian.s, vDegree),
                   wb = elevated(band.meridian.w, vDegree);
        const Poly basis{0, 1, 0};
        const auto cxb = mul(angle.c, basis), syb = mul(angle.s, basis), wab = mul(angle.w, basis);
        const auto crb = mul(band.meridian.c, basis), zzb = mul(band.meridian.s, basis);
        for (int i = 0; i <= uDegree; ++i) {
            h[i].resize(vDegree + 1);
            for (int j = 0; j <= vDegree; ++j)
                h[i][j] = {radius * cx[i] * cr[j] - 4 * depth * cxb[i] * crb[j],
                           radius * sy[i] * cr[j] - 4 * depth * syb[i] * crb[j],
                           radius * wa[i] * zz[j] - 4 * depth * wab[i] * zzb[j], wa[i] * wb[j]};
        }
    }

    SurfacePtr surface(const Frame3 &frame) const {
        std::vector<Vec3> poles;
        std::vector<double> w;
        for (const auto &row : h)
            for (auto p : row) {
                poles.push_back(frame.toGlobal(point(p)));
                w.push_back(double(p[3]));
            }
        return std::make_shared<BSplineSurface>(uDegree, vDegree, knots(uDegree), knots(vDegree),
                                                uDegree + 1, vDegree + 1, std::move(poles), std::move(w));
    }

    std::vector<H> edge(bool alongU, int side) const {
        std::vector<H> out;
        const int degree = alongU ? uDegree : vDegree;
        for (int k = 0; k <= degree; ++k)
            out.push_back(alongU ? h[k][side * vDegree] : h[side * uDegree][k]);
        return out;
    }

    std::vector<H> lift(const std::array<Vec2, 3> &uv) const {
        const Poly w{1, std::sqrt(.5L), 1};
        Poly u, v, um, vm;
        for (int i = 0; i < 3; i++) {
            u.push_back(w[i] * uv[i].x());
            v.push_back(w[i] * uv[i].y());
            um.push_back(w[i] * (1 - uv[i].x()));
            vm.push_back(w[i] * (1 - uv[i].y()));
        }
        const auto bern = [](const Poly &a, const Poly &b, int n) {
            std::vector<Poly> ap(n + 1), bp(n + 1), out(n + 1);
            ap[0] = {1};
            bp[0] = {1};
            for (int i = 1; i <= n; i++) {
                ap[i] = mul(ap[i - 1], a);
                bp[i] = mul(bp[i - 1], b);
            }
            for (int i = 0; i <= n; i++) {
                out[i] = mul(ap[i], bp[n - i]);
                for (auto &value : out[i])
                    value *= choose(n, i);
            }
            return out;
        };
        const auto bu = bern(u, um, uDegree), bv = bern(v, vm, vDegree);
        std::vector<H> result(2 * (uDegree + vDegree) + 1, H{});
        for (int i = 0; i <= uDegree; ++i)
            for (int j = 0; j <= vDegree; ++j) {
                const auto term = mul(bu[i], bv[j]);
                for (std::size_t k = 0; k < term.size(); k++)
                    for (int dim = 0; dim < 4; dim++)
                        result[k][dim] += h[i][j][dim] * term[k];
            }
        return result;
    }
};

using Fin = Body::BuildFin;
std::vector<Fin> flipped(std::vector<Fin> f) {
    std::reverse(f.begin(), f.end());
    for (auto &i : f)
        i.sense = !i.sense;
    return f;
}
CurvePtr<2> uvLine(Vec2 a, Vec2 b) {
    return std::make_shared<BSplineCurve<2>>(1, knots(1), std::vector<Vec2>{a, b});
}

struct Skin {
    std::vector<Patch> patches;
    std::vector<int> supports;
    std::vector<int> bottom, top;
    bool out;
};
struct Layer {
    Skin out, inside;
};

struct Design {
    Meridian meridian;
    std::vector<int> rows;
    RevolvedCellularParameters parameters;
    int sectors;
    double port;
};

// Accoda componenti già disgiunte o estrae le specifiche di montaggio da
// una booleana valida. Gli indici del Body possono avere slot cancellati.
std::map<int, int> appendTopology(const Body &part, std::vector<Vec3> &points,
                                  std::vector<Body::BuildEdge> &edges,
                                  std::vector<Body::BuildFace> &faces,
                                  std::vector<double> &tolerances) {
    std::map<int, int> vertices, edgeIds, faceIds;
    const auto vertexIndex = [&](VertexId id) {
        const auto [it, added] = vertices.try_emplace(id.index, points.size());
        if (added) {
            points.push_back(part.vertex(id).point);
            tolerances.push_back(part.vertex(id).tolerance);
        }
        return it->second;
    };
    for (auto id : part.edges()) {
        cancellationPoint();
        const auto &e = part.edge(id);
        edgeIds[id.index] = int(edges.size());
        edges.push_back({vertexIndex(part.edgeStart(id)), vertexIndex(part.edgeEnd(id)),
                         e.curve, e.range, e.tolerance});
    }
    for (auto id : part.faces()) {
        cancellationPoint();
        faceIds[id.index] = int(faces.size());
        const auto &face = part.face(id);
        auto &output = faces.emplace_back(Body::BuildFace{face.surface, face.sense, {}});
        for (auto loop : face.loops) {
            const auto fins = part.loopFins(loop);
            if (fins.empty())
                continue;
            auto &out = output.loops.emplace_back();
            for (auto fin : fins) {
                const auto &f = part.fin(fin);
                out.push_back({edgeIds.at(f.edge.index), f.sense, f.pcurve, f.pcurveTolerance});
            }
        }
    }
    return faceIds;
}

void restoreVertexTolerances(Body &body, const std::vector<double> &tolerances) {
    for (std::size_t i = 0; i < tolerances.size(); ++i)
        body.vertex(VertexId(int(i))).tolerance = tolerances[i];
}

Body railCompound(const std::vector<Body> &parts) {
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::vector<double> tolerances;
    for (const Body &part : parts)
        appendTopology(part, points, edges, faces, tolerances);
    auto body = Body::build(points, edges, faces);
    restoreVertexTolerances(body, tolerances);
    return body;
}

PathSegment railPath(const Segment &part, double lo, double hi, const Frame3 &frame) {
    if (part.circleRadius > 0) {
        const double delta = part.sweep(), sense = delta > 0. ? 1. : -1.;
        const double a = sense * part.angle(part.a);
        auto circle = std::make_shared<Circle<3>>(frame.toGlobal({part.radialCenter, 0., part.axialCenter}),
                                                  frame.xDir(), sense * frame.zDir(), part.circleRadius);
        return {std::move(circle), {a + lo * std::abs(delta), a + hi * std::abs(delta)}};
    }
    const Vec2 a = part.at(lo), b = part.at(hi);
    const Vec3 A = frame.toGlobal({a.x(),0.,a.y()}), B = frame.toGlobal({b.x(),0.,b.y()});
    if (!part.isSpline())
        return {std::make_shared<Line<3>>(A, B-A), {0., distance(A,B)}};
    const auto piece = part.span(lo, hi);
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (std::size_t i = 0; i < piece.w.size(); ++i) {
        poles.push_back(frame.toGlobal({double(piece.c[i]/piece.w[i]),0.,double(piece.s[i]/piece.w[i])}));
        weights.push_back(double(piece.w[i]));
    }
    const int degree = int(poles.size()) - 1;
    return {std::make_shared<BSplineCurve<3>>(degree, knots(degree), std::move(poles), std::move(weights)), unit};
}

Body addExternalTubes(const Body &base, const Design &design) {
    const auto &m = design.meridian;
    const auto &frame = m.frame;
    const double r = design.parameters.seamDiameter / 2.;
    const double clearance = 8. * booleanConnectionTolerance();
    const double radialLimit = (r + clearance) / std::sin(kPi / design.sectors);
    const double terminalRadius = std::max(design.port + .5 * r, radialLimit);
    const double collarRadius = std::max(design.port + r, terminalRadius + .25 * r);
    std::array<double, 2> collarHeights;
    for (std::size_t i = 0; i < collarHeights.size(); ++i) {
        const auto &end = i == 0 ? m.profile.front() : m.profile.back();
        const double t = end.atRadius(collarRadius);
        if (!(t > 0. && t < 1.))
            throw std::invalid_argument("Celle a più livelli: diametro troppo grande per gli anelli del condotto.");
        // Il leggero incasso evita il contatto tangente con il bordo delle
        // teste delle costole. Il raggio interno non invade il condotto.
        collarHeights[i] = end.at(t).y() + (i == 0 ? .25 : -.25) * r;
    }
    const auto rings = bands(m, design.rows, design.port);
    std::vector<Vec2> centers;
    std::vector<Body> across;
    for (std::size_t j = 1; j < rings.size(); ++j) {
        const auto &net = rings[j].meridian;
        const Vec2 p{double(net.c.front()/net.w.front()), double(net.s.front()/net.w.front())};
        if (p.x() <= r + clearance || std::any_of(centers.begin(), centers.end(),
            [&](const Vec2 &q) { return distance(p,q) <= 2*r + clearance; }))
            throw std::invalid_argument("Celle a più livelli: anelli troppo vicini per il diametro delle costole.");
        centers.push_back(p);
        across.push_back(makeTorus(Frame3(frame.toGlobal({0.,0.,p.y()}),frame.zDir(),frame.xDir()), p.x(), r));
    }
    std::vector<std::vector<PathSegment>> paths;
    for (std::size_t i = 0; i < m.profile.size(); ++i) {
        const auto &part = m.profile[i];
        const double lo = i == 0 ? part.atRadius(terminalRadius) : 0.;
        const double hi = i + 1 == m.profile.size() ? part.atRadius(terminalRadius) : 1.;
        if (!(lo >= 0. && lo < hi && hi <= 1.))
            throw std::invalid_argument("Celle a più livelli: diametro troppo grande presso il condotto.");
        const auto span = part.span(lo,hi);
        for (std::size_t a = 0; a < span.w.size(); ++a)
            if (span.c[a] < (radialLimit - clearance/4.) * span.w[a])
                throw std::invalid_argument("Celle a più livelli: il diametro fa sovrapporre le costole longitudinali.");
        auto path = railPath(part, lo, hi, frame);
        const Vec3 t = normalized(path.curve->derivative(path.range.lo));
        if (paths.empty() || distance(t, normalized(paths.back().back().curve->derivative(paths.back().back().range.hi))) > 1e-8)
            paths.emplace_back();
        paths.back().push_back(std::move(path));
    }
    auto circle = std::make_shared<Circle<2>>(makeCircle(Vec2{}, r));
    ProfileRegion profile;
    profile.outer.segments = {{circle, {0.,kTwoPi}}};
    BooleanOptions options;
    options.threads = std::min(8u, threadCount(0));
    options.unifySameDomain = false;
    std::vector<Body> masters(paths.size());
    std::vector<std::size_t> analytic, spline;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        const auto &path = paths[i];
        const bool curved = std::any_of(path.begin(), path.end(), [](const PathSegment &segment) {
            return segment.curve->type() == CurveType::BSpline;
        });
        (curved ? spline : analytic).push_back(i);
    }
    parallelFor(paths.size(), options.threads, [&](std::size_t i) {
        const auto &path = paths[i];
        const auto &first = path.front();
        Frame3 axes(first.curve->point(first.range.lo), first.curve->derivative(first.range.lo), frame.yDir());
        masters[i] = sweepRegions(axes, {profile}, path);
    });
    const auto addRailGroup = [&](Body &body, std::size_t index) {
        const Body &seed = masters[index];
        std::vector<Body> parts;
        for (int i = 0; i < design.sectors; ++i)
            parts.push_back(i == 0 ? seed : transformBody(seed, Transform3::rotation(
                frame.origin(), frame.zDir(), kTwoPi * i / design.sectors)));
        body = booleanOperation(body, railCompound(parts), BooleanOperation::Unite, options);
    };
    const auto addCollars = [&](Body &body) {
        for (double z : collarHeights) {
            const Frame3 collarFrame(frame.toGlobal({0., 0., z}), frame.zDir(), frame.xDir());
            const auto collar = makeTorus(collarFrame, collarRadius, r);
            body = booleanOperation(collar, body, BooleanOperation::Unite, options);
        }
    };
    if (!analytic.empty() && !spline.empty()) {
        try {
            // Le intersezioni delle testate sono locali. Chiudile quando il
            // guscio ha già gli anelli U e le costole analitiche, prima del
            // rifilo delle costole spline che attraversano più fasce.
            Body joined = booleanOperation(railCompound(across), base, BooleanOperation::Unite, options);
            for (std::size_t i : analytic)
                addRailGroup(joined, i);
            addCollars(joined);
            for (std::size_t i : spline)
                addRailGroup(joined, i);
            return joined;
        } catch (const std::domain_error &) {
            // Un ordine diverso può conservare altri contatti validi sui
            // profili misti. Riparti dai medesimi operandi originali.
        }
    }
    Body grid = railCompound(across);
    for (std::size_t i = 0; i < masters.size(); ++i)
        addRailGroup(grid, i);
    Body joined = booleanOperation(grid, base, BooleanOperation::Unite, options);
    addCollars(joined);
    return joined;
}

class Cellular {
    Design design;
    int bandsCount;
    std::vector<Vec3> vertices;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::map<std::pair<int, int>, int> tubeSides;

    struct RimBoundary {
        CurvePtr<2> curve;
        Interval range;
        std::optional<Box> bounds;
    };
    struct RimFace {
        int index;
        FaceParameterClassifier trim;
        std::vector<RimBoundary> boundary;
    };
    Body joinedBody;
    std::map<int, std::vector<RimFace>> rimFaces;
    std::vector<double> savedTolerances;

    int node(Vec3 p) {
        vertices.push_back(design.meridian.frame.toGlobal(p));
        return int(vertices.size()) - 1;
    }

    int edge(int v, int w, const std::vector<H> &net) {
        std::vector<Vec3> points;
        std::vector<double> weights;
        for (const auto &p : net) {
            points.push_back(design.meridian.frame.toGlobal(point(p)));
            weights.push_back(double(p[3]));
        }
        const int degree = int(net.size()) - 1;
        edges.push_back(
            {v, w,
             std::make_shared<BSplineCurve<3>>(degree, knots(degree), std::move(points), std::move(weights)),
             unit, 0.});
        return int(edges.size()) - 1;
    }

    int side(int v, int w, double w1, double w2) {
        auto [it, inserted] = tubeSides.try_emplace({v, w}, int(edges.size()));
        if (inserted)
            edges.push_back(
                {v, w,
                 std::make_shared<BSplineCurve<3>>(1, knots(1), std::vector<Vec3>{vertices[v], vertices[w]},
                                                   std::vector<double>{w1, w2}),
                 unit, 0.});
        return it->second;
    }

    void tube(int a, int b, bool forward) {
        const int a0 = edges[a].start, a1 = edges[a].end, b0 = edges[b].start, b1 = edges[b].end;
        const auto &A = static_cast<const BSplineCurve<3> &>(*edges[a].curve),
                   &B = static_cast<const BSplineCurve<3> &>(*edges[b].curve);
        if (A.degree() != B.degree())
            throw std::runtime_error("gradi non compatibili");
        std::vector<Vec3> p;
        std::vector<double> w;
        for (std::size_t i = 0; i < A.poles().size(); i++) {
            p.push_back(A.poles()[i]);
            p.push_back(B.poles()[i]);
            w.push_back(A.weights()[i]);
            w.push_back(B.weights()[i]);
        }
        const auto surf = std::make_shared<BSplineSurface>(A.degree(), 1, knots(A.degree()), knots(1),
                                                           A.poles().size(), 2, std::move(p), std::move(w));
        const int right = side(a1, b1, A.weights().back(), B.weights().back());
        const int left = side(a0, b0, A.weights().front(), B.weights().front());
        std::vector<Fin> f{{a, true, uvLine({0, 0}, {1, 0}), 0},
                           {right, true, uvLine({1, 0}, {1, 1}), 0},
                           {b, false, uvLine({0, 1}, {1, 1}), 0},
                           {left, false, uvLine({0, 0}, {0, 1}), 0}};
        faces.push_back({surf, forward, {forward ? f : flipped(std::move(f))}});
    }

    void tubes(const std::vector<int> &a, const std::vector<int> &b, bool forward) {
        for (std::size_t i = 0; i < a.size(); i++)
            tube(a[i], b[i], forward);
    }

    Skin skin(double scale, double depth, double port, bool out, double axialClearance = 0.) {
        const auto rings = bands(design.meridian, design.rows, port);
        const int N = design.sectors;
        Skin s;
        s.out = out;
        const auto id = [N](int j, int i) { return j * N + i % N; };
        for (int j = 0; j < bandsCount; j++) {
            cancellationPoint();
            const double safeDepth =
                axialClearance > 0
                    ? std::max(0., std::min(depth, scale - axialClearance / rings[j].minRadius))
                    : depth;
            for (int i = 0; i < N; i++)
                s.patches.emplace_back(arc(kTwoPi * i / N, kTwoPi * (i + 1) / N), rings[j], scale, safeDepth);
        }
        std::vector<int> corner, outU, outV;
        for (int j = 0; j <= bandsCount; j++)
            for (int i = 0; i < N; i++) {
                const auto &p = s.patches[id(std::min(j, bandsCount - 1), i)];
                corner.push_back(node(point(p.h[0][j == bandsCount ? p.vDegree : 0])));
            }
        for (int j = 0; j <= bandsCount; j++)
            for (int i = 0; i < N; i++) {
                const auto &p = s.patches[id(std::min(j, bandsCount - 1), i)];
                outU.push_back(
                    edge(corner[id(j, i)], corner[id(j, i + 1)], p.edge(true, j == bandsCount ? 1 : 0)));
                if (j < bandsCount)
                    outV.push_back(edge(corner[id(j, i)], corner[id(j + 1, i)], p.edge(false, 0)));
            }
        for (int j = 0; j < bandsCount; j++)
            for (int i = 0; i < N; i++) {
                std::vector<Fin> f{{outU[id(j, i)], true, uvLine({0, 0}, {1, 0}), 0},
                                   {outV[id(j, i + 1)], true, uvLine({1, 0}, {1, 1}), 0},
                                   {outU[id(j + 1, i)], false, uvLine({0, 1}, {1, 1}), 0},
                                   {outV[id(j, i)], false, uvLine({0, 0}, {0, 1}), 0}};
                s.supports.push_back(int(faces.size()));
                faces.push_back({s.patches[id(j, i)].surface(design.meridian.frame),
                                 out, {out ? f : flipped(std::move(f))}});
            }
        s.bottom.assign(outU.begin(), outU.begin() + N);
        s.top.assign(outU.end() - N, outU.end());
        return s;
    }

    int openingSupport(const Skin &skin, int k, Vec2 center, Vec2 r) const {
        const int support = skin.supports[k];
        if (design.parameters.seamDiameter == 0.)
            return support;
        const Ellipse<2> ellipse(center, {1, 0}, {0, 1}, r.x(), r.y());
        constexpr double uvTolerance = 1e-10;
        const Box box = Box{{center.x() - r.x(), center.y() - r.y(), 0.},
                            {center.x() + r.x(), center.y() + r.y(), 0.}}.padded(2 * uvTolerance);
        for (const auto &candidate : rimFaces.at(support)) {
            if (candidate.trim.classify(center + Vec2{r.x(), 0.}) != PointLocation::Inside)
                continue;
            bool clear = true;
            for (const auto &edge : candidate.boundary) {
                if (edge.bounds && !edge.bounds->overlaps(box))
                    continue;
                try {
                    const auto hit = intersectCurvesForLoopCheck(ellipse, ellipse.domain(), *edge.curve,
                                                                 edge.range, uvTolerance, uvTolerance);
                    if (!hit.hits.points.empty() || hit.hits.overlap || hit.overlapPoint || hit.unresolvedOverlap) {
                        clear = false;
                        break;
                    }
                } catch (const std::logic_error &) {
                    clear = false;
                    break;
                }
            }
            if (clear) return candidate.index;
        }
        return -1;
    }

    std::vector<int> opening(const Skin &skin, int k, int support, Vec2 center, Vec2 r) {
        const std::array<Vec2, 4> ray{Vec2{r.x(), 0}, Vec2{0, r.y()}, Vec2{-r.x(), 0}, Vec2{0, -r.y()}};
        std::array<std::vector<H>, 4> curve;
        std::array<int, 4> corner;
        std::vector<Fin> loop;
        std::vector<int> parts;
        for (int i = 0; i < 4; i++) {
            const Vec2 a = ray[i], b = ray[(i + 1) % 4];
            const std::array<Vec2, 3> uv{center + a, center + a + b, center + b};
            curve[i] = skin.patches[k].lift(uv);
            corner[i] = node(point(curve[i].front()));
        }
        for (int i = 0; i < 4; i++) {
            const Vec2 a = ray[i], b = ray[(i + 1) % 4];
            const auto pc = std::make_shared<BSplineCurve<2>>(
                2, knots(2), std::vector<Vec2>{center + a, center + a + b, center + b},
                std::vector<double>{1, std::sqrt(.5), 1});
            const int e = edge(corner[i], corner[(i + 1) % 4], curve[i]);
            parts.push_back(e);
            loop.push_back({e, true, pc, 0});
        }
        faces[support].loops.push_back(skin.out ? flipped(std::move(loop)) : std::move(loop));
        return parts;
    }

    void uniteRibs(const std::vector<Layer> &layers) {
        const auto raw = Body::build(vertices, edges, faces);
        try {
            joinedBody = addExternalTubes(raw, design);
        } catch (const std::domain_error &error) {
            throw RevolvedCellularAssemblyError(error.what());
        }
        std::map<const Surface *, std::vector<FaceId>> newFaces;
        for (auto id : joinedBody.faces())
            newFaces[joinedBody.face(id).surface.get()].push_back(id);
        std::map<int,std::vector<FaceId>> candidates;
        for (const auto &layer : layers)
            for (const auto *skin : {&layer.out, &layer.inside})
                for (auto index : skin->supports)
                    candidates.emplace(index, newFaces[faces[index].surface.get()]);
        vertices.clear();
        edges.clear();
        faces.clear();
        tubeSides.clear();
        const auto faceIndices = appendTopology(joinedBody, vertices, edges, faces, savedTolerances);
        for (const auto &[index, ids] : candidates) {
            auto &out = rimFaces[index];
            for (FaceId id : ids) {
                RimFace candidate{faceIndices.at(id.index), FaceParameterClassifier(joinedBody, id, booleanConnectionTolerance()), {}};
                for (LoopId l : joinedBody.face(id).loops)
                    for (FinId f : joinedBody.loopFins(l)) {
                        const auto &fin = joinedBody.fin(f);
                        if (!fin.pcurve)
                            throw std::domain_error("Una costola ha lasciato una giunzione senza SP-curve.");
                        const auto range = joinedBody.edge(fin.edge).range;
                        candidate.boundary.push_back({fin.pcurve, range, conservativePCurveBox(fin.pcurve, range)});
                    }
                out.push_back(std::move(candidate));
            }
        }
    }

  public:
    explicit Cellular(Design d) : design(std::move(d)), bandsCount(0) {
        for (int count : design.rows)
            bandsCount += count;
    }

    Body build() {
        const auto &q = design.parameters;
        const double w = q.wall / design.meridian.radius, d = q.depth / design.meridian.radius;
        std::vector<Layer> layer;
        for (int l = 0; l < q.levels; l++) {
            cancellationPoint();
            const bool core = l == q.levels - 1;
            const double scale = 1. - layerStep * l;
            const double port = design.port;
            layer.push_back({skin(scale, d * scale, port, true, core ? scale * port : 0.),
                             skin(scale - w, d * scale, core ? 3 * port : port, false,
                                  core ? (scale - w) * 3 * port : 0.)});
            const auto &L = layer.back();
            if (core) {
                tubes(L.out.bottom, L.out.top, false);
                tubes(L.inside.bottom, L.inside.top, true);
            } else {
                tubes(L.out.bottom, L.inside.bottom, false);
                tubes(L.out.top, L.inside.top, true);
            }
        }
        // Unisci la rete ai supporti interi. Dopo il rifilo inserisci
        // soltanto i pori le cui aperture stanno ancora sulle due pareti.
        if (q.seamDiameter > 0.)
            uniteRibs(layer);
        const int cells = bandsCount * design.sectors;
        const double poreRadius = q.pore / (2 * q.pitch);
        for (int k = 0; k < cells; k++) {
            cancellationPoint();
            const bool boundary = k / design.sectors == 0 || k / design.sectors == bandsCount - 1;
            int link = -1;
            if (!boundary && q.levels >= 2 && (k % 4 == 0))
                link = 0;
            if (!boundary && q.levels >= 3 && (k % 4 == 2))
                link = 1;
            if (link >= 0) {
                auto &a = layer[link];
                auto &b = layer[link + 1];
                const Vec2 center{.5, .5}, bore{.049, .045}, outer{.124, .113};
                const int aOut = openingSupport(a.out, k, center, bore), bIn = openingSupport(b.inside, k, center, bore);
                const int aIn = openingSupport(a.inside, k, center, outer), bOut = openingSupport(b.out, k, center, outer);
                if (aOut >= 0 && bIn >= 0 && aIn >= 0 && bOut >= 0) {
                    tubes(opening(a.out, k, aOut, center, bore), opening(b.inside, k, bIn, center, bore), true);
                    tubes(opening(a.inside, k, aIn, center, outer), opening(b.out, k, bOut, center, outer), false);
                } else {
                    link = -1;
                }
            }
            for (int l = 0; l < q.levels; l++) {
                const auto &L = layer[l];
                const int width = l == 0 ? 5 : 4 - l;
                for (int j = 0; j < width; j++)
                    for (int i = 0; i < width; i++) {
                        const double phase = 13.681 * i + 21.683 * j + std::sin(k * 3.921) * 2.12;
                        const Vec2 center{.17 + .66 * (i + .5 * (j % 2)) / (width - .5) +
                                              .011 * std::sin(phase),
                                          .18 + .64 * (j + .5) / width + .011 * std::cos(phase * 1.53)};
                        if (link >= 0 && (link == l || link + 1 == l) && norm(center - Vec2{.5, .5}) < .225)
                            continue;
                        if (boundary && ((k / design.sectors == 0 && center.y() < .27) ||
                                         (k / design.sectors == bandsCount - 1 && center.y() > .73)))
                            continue;
                        const double f = .91 + .115 * std::sin(phase * 2.7 + .3);
                        const Vec2 r{poreRadius * f, poreRadius * f};
                        const int ext = openingSupport(L.out, k, center, r), in = openingSupport(L.inside, k, center, r);
                        if (ext >= 0 && in >= 0)
                            tubes(opening(L.out, k, ext, center, r), opening(L.inside, k, in, center, r), true);

                    }
            }
        }
        auto result = Body::build(vertices, edges, faces);
        restoreVertexTolerances(result, savedTolerances);
        return result;
    }
};

} // namespace

void validateRevolvedCellularParameters(const RevolvedCellularParameters &p) {
    for (const double q : {p.pitch, p.wall, p.depth, p.pore})
        if (!std::isfinite(q) || q <= 8 * booleanConnectionTolerance() || q > kSizeBox)
            throw std::invalid_argument(
                "Celle a più livelli: le quote devono essere positive e risolvibili.");
    if (!std::isfinite(p.seamDiameter) || p.seamDiameter < 0. ||
        (p.seamDiameter > 0. && p.seamDiameter <= 8 * booleanConnectionTolerance()) ||
        p.seamDiameter > .16 * p.pitch)
        throw std::invalid_argument("Celle a più livelli: il diametro delle costole deve essere risolvibile "
                                    "e al massimo il 16% del passo.");
    if ((p.levels != 2 && p.levels != 3) || p.pore > .105 * p.pitch)
        throw std::invalid_argument("Celle a più livelli: scegli 2 o 3 livelli e un diametro nominale dei "
                                    "pori entro il 10,5% del passo.");
}

RevolvedCellularBendingEstimate estimateRevolvedCellularBending(
    const Body &source, const RevolvedCellularParameters &p) {
    validateRevolvedCellularParameters(p);
    const auto meridian = extractMeridian(source);
    if (p.wall > .12 * meridian.radius)
        throw std::invalid_argument("Celle a più livelli: spessore oltre il limite dei livelli.");
    // L’angolo del meridiano cresce: la quota zero si attraversa una sola volta.
    const auto part = std::find_if(meridian.profile.begin(), meridian.profile.end(),
                                   [](const Segment &span) { return span.b.y() >= 0.; });
    double lo = 0., hi = 1.;
    for (int step = 0; step < 53; ++step) {
        const double mid = (lo + hi) / 2.;
        if (part->at(mid).y() < 0.)
            lo = mid;
        else
            hi = mid;
    }
    const double radius = part->at((lo + hi) / 2.).x();
    const double relativeWall = p.wall / meridian.radius;
    double fraction = 0.;
    for (int layer = 0; layer < p.levels; ++layer) {
        const double outer = 1. - layerStep * layer;
        const double inner = outer - relativeWall;
        fraction += relativeWall * (outer + inner) * (outer * outer + inner * inner);
    }
    const double moment = .25 * kPi * std::pow(radius, 4) * fraction;
    RevolvedCellularBendingEstimate estimate{moment, moment / radius, fraction,
                                             {meridian.profile.front().a}};
    // Campiona anche i segmenti diritti: il disegno li deforma lungo l'asse.
    constexpr int samplesPerSpan = 24;
    estimate.meridianProfile.reserve(1 + samplesPerSpan * meridian.profile.size());
    for (const auto &span : meridian.profile) {
        for (int i = 1; i < samplesPerSpan; ++i)
            estimate.meridianProfile.push_back(span.at(double(i) / samplesPerSpan));
        estimate.meridianProfile.push_back(span.b);
    }
    return estimate;
}

RevolvedCellularParameters suggestRevolvedCellular(const Body &source) {
    const auto m = extractMeridian(source);
    double pitch = std::max(.60 * m.radius, m.length / 18.);
    for (int attempt = 0; attempt < 8; ++attempt) {
        const auto rows = subdivisions(m, pitch);
        const int sectors = std::max(6, int(std::lround(kTwoPi * m.radius / pitch)));
        int bands = 0;
        for (int count : rows)
            bands += count;
        if (bands * sectors <= maxCellsPerLevel)
            return {pitch, .052 * m.radius, .14 * m.radius, .078 * pitch, 3};
        pitch *= 1.16;
    }
    throw std::domain_error("Celle a più livelli: il meridiano contiene troppe fasce.");
}

Body revolvedCellularSolid(const Body &source, const RevolvedCellularParameters &p) {
    validateRevolvedCellularParameters(p);
    auto m = extractMeridian(source);
    if (p.wall > .12 * m.radius || p.depth > .20 * m.radius)
        throw std::invalid_argument(
            "Celle a più livelli: riduci spessore o profondità per lasciare spazio tra i livelli.");
    if (p.seamDiameter > 0. && .5 * p.seamDiameter >= layerStep * m.radius - p.wall - p.depth)
        throw std::invalid_argument("Celle a più livelli: riduci il diametro delle costole per separare i livelli.");
    const auto rows = subdivisions(m, p.pitch);
    const double wanted = kTwoPi * m.radius / p.pitch;
    if (wanted > 40.)
        throw std::domain_error("Celle a più livelli: aumenta il passo circonferenziale.");
    const int sectors = std::max(6, int(std::lround(wanted)));
    int bandCount = 0;
    for (int count : rows)
        bandCount += count;
    if (bandCount * sectors > maxCellsPerLevel)
        throw std::domain_error(
            "Celle a più livelli: aumenta il passo, il limite è di 144 celle per livello.");
    const double port = m.portLimit;
    if (port <= 20 * booleanConnectionTolerance())
        unsupportedMeridian();
    Cellular builder({std::move(m), rows, p, sectors, port});
    auto body = builder.build();
    const auto issues = checkBody(body, {true, true});
    if (!issues.empty())
        throw std::domain_error("Celle a più livelli: " + issues.front().message);
    if (body.shells().size() != 1 || body.isSheet())
        throw std::domain_error("Celle a più livelli: la struttura deve formare un unico solido.");
    return body;
}
} // namespace ForgeCad::Kernel

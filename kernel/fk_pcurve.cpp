#include "fk_pcurve.h"
#include "fk_pcurve_checks.h"

#include <algorithm>
#include <atomic>
#include <functional>
#include <cmath>
#include <exception>
#include <limits>

#include "fk_bspline.h"
#include "fk_bspline_surface.h"
#include "fk_parallel_ranges.h"
#include "fk_surface_algo.h"

namespace ForgeCad::Kernel {
namespace {

double modelScale(const Curve<3> &curve, const Interval &range) {
    return std::max({1.0, norm(curve.point(range.lo)), norm(curve.point(range.hi))});
}

// Curva nel sistema del piano: S(u, v) = O + u X + v Y, quindi (u, v) sono
// le coordinate locali x, y. Mappa affine: ogni tipo resta del suo tipo.
CurvePtr<2> planarCurve(const Frame3 &frame, const CurvePtr<3> &curve) {
    auto point = [&](const Vec3 &p) {
        const Vec3 local = frame.toLocal(p);
        return Vec2(local.x(), local.y());
    };
    auto direction = [&](const Vec3 &d) {
        const Vec3 local = frame.directionToLocal(d);
        return Vec2(local.x(), local.y());
    };
    try {
        switch (curve->type()) {
        case CurveType::Line: {
            const auto &line = static_cast<const Line<3> &>(*curve);
            return std::make_shared<Line<2>>(point(line.origin()), direction(line.direction()));
        }
        case CurveType::Circle: {
            const auto &circle = static_cast<const Circle<3> &>(*curve);
            return std::make_shared<Circle<2>>(point(circle.center()), direction(circle.xAxis()), direction(circle.yAxis()),
                                               circle.radius());
        }
        case CurveType::Ellipse: {
            const auto &ellipse = static_cast<const Ellipse<3> &>(*curve);
            return std::make_shared<Ellipse<2>>(point(ellipse.center()), direction(ellipse.xAxis()),
                                                direction(ellipse.yAxis()), ellipse.xRadius(), ellipse.yRadius());
        }
        case CurveType::BSpline: {
            const auto &spline = static_cast<const BSplineCurve<3> &>(*curve);
            std::vector<Vec2> poles;
            for (const Vec3 &pole : spline.poles()) poles.push_back(point(pole));
            return std::make_shared<BSplineCurve<2>>(spline.degree(), spline.knots(), std::move(poles), spline.weights());
        }
        case CurveType::Trimmed: {
            const auto &trimmed = static_cast<const TrimmedCurve<3> &>(*curve);
            const CurvePtr<2> basis = planarCurve(frame, trimmed.basis());
            if (!basis) return nullptr;
            return std::make_shared<TrimmedCurve<2>>(basis, trimmed.domain().lo, trimmed.domain().hi);
        }
        default:
            return nullptr;
        }
    } catch (const std::exception &) {
        return nullptr;  // curva perpendicolare al piano (direzione nulla) e simili
    }
}

// Lato degenere di una B-spline: una fila di poli al bordo del dominio tutta
// nello stesso punto (CATIA chiude cosi' le pezze triangolari negli angoli dei
// raccordi). Sul lato u = value (uFixed) Sv e' nulla e v non e' determinato
// dal punto; sul lato v = value lo stesso per u.
struct DegenerateSide {
    Vec3 point;
    bool uFixed = true;
    double value = 0.0;
};

std::vector<DegenerateSide> degenerateSides(const Surface &surface) {
    std::vector<DegenerateSide> sides;
    if (surface.type() != SurfaceType::BSpline) return sides;
    const auto &spline = static_cast<const BSplineSurface &>(surface);
    const int nu = spline.uPoleCount(), nv = spline.vPoleCount();
    const auto collapsed = [&](int i0, int j0, int di, int dj, int count) {
        const Vec3 &first = spline.pole(i0, j0);
        const double tolerance = 1e-12 * std::max(1.0, norm(first));
        for (int k = 1; k < count; ++k)
            if (distance(spline.pole(i0 + k * di, j0 + k * dj), first) > tolerance) return false;
        return true;
    };
    if (collapsed(0, 0, 0, 1, nv)) sides.push_back({spline.pole(0, 0), true, spline.uDomain().lo});
    if (collapsed(nu - 1, 0, 0, 1, nv)) sides.push_back({spline.pole(nu - 1, 0), true, spline.uDomain().hi});
    if (collapsed(0, 0, 1, 0, nu)) sides.push_back({spline.pole(0, 0), false, spline.vDomain().lo});
    if (collapsed(0, nv - 1, 1, 0, nu)) sides.push_back({spline.pole(0, nv - 1), false, spline.vDomain().hi});
    return sides;
}

int sideIndex(const std::vector<DegenerateSide> &sides, const Vec3 &p, double tolerance) {
    for (std::size_t i = 0; i < sides.size(); ++i)
        if (distance(sides[i].point, p) <= tolerance) return int(i);
    return -1;
}

// Estremo nel punto di un lato degenere: il parametro lungo il lato vale il
// limite lungo la curva (dai due campioni vicini), l'altro e' quello del lato.
Vec2 degenerateEnd(const DegenerateSide &side, const Vec2 &near, const Vec2 &next) {
    return side.uFixed ? Vec2(side.value, 2.0 * near[1] - next[1]) : Vec2(2.0 * near[0] - next[0], side.value);
}

// Parametri di tratti successivi della curva, continui sulle superfici
// periodiche: si parte dal punto centrale (proiezione globale, senza
// l'ambiguita' degli estremi di una curva chiusa) e si prosegue con Newton.
bool sampleParameters(const Surface &surface, const Curve<3> &curve, const std::vector<double> &ts, double tolerance,
                      double scale, std::vector<Vec2> &uvs, bool affineOnly = false,
                      detail::RangeTeam *team = nullptr, std::size_t owner = 0) {
    const std::size_t count = ts.size(), middle = count / 2;
    uvs.assign(count, Vec2());
    const SurfaceProjection start = projectPoint(surface, curve.point(ts[middle]));
    if (!(start.distance <= tolerance)) return false;
    uvs[middle] = Vec2(start.u, start.v);
    // Se la prova affine finale passasse, ogni campione avrebbe
    // errore <= 1e-6 volte la distanza fra gli estremi UV. Rispetto
    // alla corda di due campioni interni il limite è quindi doppio.
    // Impiega un maggiorante prudente solo su domini finiti senza
    // svolgimenti o estrapolazioni agli estremi.
    double bound = std::numeric_limits<double>::infinity();
    if (affineOnly && count >= 129 && surface.type() == SurfaceType::BSpline &&
        !surface.isUPeriodic() && !surface.isVPeriodic() && degenerateSides(surface).empty()) {
        const auto u = surface.uDomain(), v = surface.vDomain();
        const double magnitude = std::max({1., std::abs(u.lo), std::abs(u.hi), std::abs(v.lo), std::abs(v.hi)});
        const double diagonal = std::hypot(u.length(), v.length());
        if (magnitude < 1e140 && diagonal > 0. && ts.back() - ts.front() > 1e-140 && ts.back() - ts.front() < 1e140)
            bound = 4e-6 * diagonal + 1024 * kMachineEpsilon * magnitude;
    }
    const auto forward = [&] {
        for (std::size_t i = middle + 1; i < count; ++i) {
            uvs[i] = uvs[i - 1];
            if (!invertPoint(surface, curve.point(ts[i]), uvs[i], tolerance, scale)) return false;
            if (std::isfinite(bound) && (i-middle) % 16 == 0 && i+1 < count && ts[i] > ts[middle]) {
                const auto m = middle + (i-middle)/2;
                const double t = (ts[m] - ts[middle]) / (ts[i] - ts[middle]);
                if (t >= 0. && t <= 1. && distance(uvs[m], uvs[middle] + t*(uvs[i]-uvs[middle])) > bound)
                    return false;
            }
        }
        return true;
    };
    const auto backward = [&] {
        for (std::size_t i = middle; i-- > 0;) {
            uvs[i] = uvs[i + 1];
            if (!invertPoint(surface, curve.point(ts[i]), uvs[i], tolerance, scale)) return false;
        }
        return true;
    };
    // Le due catene di Newton leggono lo stesso punto centrale.
    // In ciascuna direzione si mantiene il seme del vicino precedente.
    if (team && count >= 257 && dynamic_cast<const BSplineSurface *>(&surface) &&
        dynamic_cast<const BSplineCurve<3> *>(&curve)) {
        bool ok[2]{};
        team->share(owner, 2, 1, [&](std::size_t i, std::size_t) { ok[i] = i ? backward() : forward(); });
        if (!ok[0] || !ok[1]) return false;
    } else if (!forward() || !backward()) return false;
    // Estremi in un polo (sfera, vertice del cono): u vale il limite lungo la curva.
    if (count >= 3) {
        const std::vector<SurfacePole> poles = surfacePoles(surface);
        const int first = poleIndex(poles, curve.point(ts.front()), tolerance), last = poleIndex(poles, curve.point(ts.back()), tolerance);
        if (first >= 0) uvs.front() = Vec2(2.0 * uvs[1][0] - uvs[2][0], poles[first].v);
        if (last >= 0) uvs.back() = Vec2(2.0 * uvs[count - 2][0] - uvs[count - 3][0], poles[last].v);
        const std::vector<DegenerateSide> sides = degenerateSides(surface);
        const int firstSide = sideIndex(sides, curve.point(ts.front()), tolerance), lastSide = sideIndex(sides, curve.point(ts.back()), tolerance);
        if (firstSide >= 0) uvs.front() = degenerateEnd(sides[std::size_t(firstSide)], uvs[1], uvs[2]);
        if (lastSide >= 0) uvs.back() = degenerateEnd(sides[std::size_t(lastSide)], uvs[count - 2], uvs[count - 3]);
    }
    return true;
}

std::vector<double> sampleParametersOf(const Curve<3> &curve, const Interval &range, int perSpan) {
    std::vector<double> ts;
    const std::vector<double> breaks = curve.breakpoints(range);
    for (std::size_t i = 0; i + 1 < breaks.size(); ++i)
        for (int j = 0; j < perSpan; ++j) ts.push_back(breaks[i] + (breaks[i + 1] - breaks[i]) * j / perSpan);
    ts.push_back(breaks.back());
    return ts;
}

// Porta u(range.lo) (e v, se periodico) nel dominio di base.
Vec2 baseShift(const Surface &surface, const Vec2 &start) {
    Vec2 shift;
    if (surface.isUPeriodic()) {
        const double lo = surface.uDomain().lo, period = surface.uPeriod();
        shift[0] = -period * std::floor((start[0] - lo) / period + 1e-12);
    }
    if (surface.isVPeriodic()) {
        const double lo = surface.vDomain().lo, period = surface.vPeriod();
        shift[1] = -period * std::floor((start[1] - lo) / period + 1e-12);
    }
    return shift;
}

// Derivata dell'SP-curve da C' = Su u' + Sv v'.
bool pcurveDerivative(const Surface &surface, const Vec2 &uv, const Vec3 &tangent, Vec2 &derivative) {
    Vec3 d[4];
    surface.evaluate(uv[0], uv[1], 1, d);
    const Vec3 &su = d[Surface::derivativeIndex(1, 0, 1)], &sv = d[Surface::derivativeIndex(0, 1, 1)];
    const double a = dot(su, su), b = dot(su, sv), c = dot(sv, sv), det = a * c - b * b;
    if (!(det > 1e-20 * a * c) || !(a > 0.0)) return false;  // punto singolare (polo)
    const double ru = dot(su, tangent), rv = dot(sv, tangent);
    derivative = Vec2((c * ru - b * rv) / det, (a * rv - b * ru) / det);
    return isFinite(derivative);
}

// Vicino al lato degenere di una B-spline la derivata lungo il lato tende a
// zero e il parametro lungo il lato, diviso per quella, amplifica lo scarto
// della curva dalla superficie (gli edge tolleranti dei file): la derivata
// diventa enorme e l'Hermite esce dal dominio. Minimi quadrati smorzati: il
// parametro lungo il lato si muove poco, e in 3D li' conta poco.
bool dampedPCurveDerivative(const Surface &surface, const Vec2 &uv, const Vec3 &tangent, Vec2 &derivative) {
    Vec3 d[4];
    surface.evaluate(uv[0], uv[1], 1, d);
    const Vec3 &su = d[Surface::derivativeIndex(1, 0, 1)], &sv = d[Surface::derivativeIndex(0, 1, 1)];
    const double a = dot(su, su), c = dot(sv, sv), largest = std::max(a, c);
    if (!(std::min(a, c) < 1e-4 * largest)) return pcurveDerivative(surface, uv, tangent, derivative);
    const double lambda = 1e-6 * largest, A = a + lambda, B = dot(su, sv), C = c + lambda, det = A * C - B * B;
    const double ru = dot(su, tangent), rv = dot(sv, tangent);
    derivative = Vec2((C * ru - B * rv) / det, (A * rv - B * ru) / det);
    return isFinite(derivative);
}

struct HermiteNode {
    double t;
    Vec2 uv, derivative;
};

Vec2 hermite(const HermiteNode &a, const HermiteNode &b, double t) {
    const double h = b.t - a.t, s = (t - a.t) / h, s2 = s * s, s3 = s2 * s;
    return (2 * s3 - 3 * s2 + 1) * a.uv + (s3 - 2 * s2 + s) * h * a.derivative + (-2 * s3 + 3 * s2) * b.uv
         + (s3 - s2) * h * b.derivative;
}

class Fitter {
public:
    static constexpr int limit = 16384;
    Fitter(const Surface &surface, const Curve<3> &curve, const Interval &range, double tolerance, double scale)
        : surface_(surface), curve_(curve), range_(range), tolerance_(tolerance), scale_(scale), poles_(surfacePoles(surface)),
          sides_(degenerateSides(surface)) {}

    bool node(double t, Vec2 uv, HermiteNode &out, bool recoverPole = true) const {
        Vec3 c[2];
        curve_.evaluate(t, 1, c);
        // A regular point inside the fitting tolerance of a pole still
        // has its own UV and derivatives. Snap only within roundoff.
        const double poleTolerance = std::min(tolerance_, 64.0 * kMachineEpsilon * scale_);
        const int pole = poleIndex(poles_, c[0], poleTolerance);
        if (pole >= 0) {
            if (!recoverPole) return false;
            // Cerca un punto regolare da cui ricavare la derivata. Se il
            // campione cade ancora sul polo aumenta il passo, con un solo
            // livello di ricorsione anche sugli edge STEP quasi degeneri.
            const bool forward = t < 0.5 * (range_.lo + range_.hi);
            const double available = forward ? range_.hi - t : t - range_.lo;
            double step = 1e-7 * range_.length();
            for (int attempt = 0; attempt < 24; ++attempt, step *= 2.0) {
                const double travel = std::min(step, 0.5 * available);
                const double inside = t + (forward ? travel : -travel);
                if (inside == t) return false;
                HermiteNode near;
                if (node(inside, uv, near, false)) {
                    // At an endpoint the limit comes from the adjacent
                    // regular branch, including its periodic representative.
                    const bool endpoint = t == range_.lo || t == range_.hi;
                    const double u = endpoint ? near.uv.x() + (t - inside) * near.derivative.x() : uv.x();
                    out = {t, Vec2(u, poles_[pole].v), near.derivative};
                    return true;
                }
                if (travel == 0.5 * available) break;
            }
            return false;
        }
        const int side = sideIndex(sides_, c[0], tolerance_);
        if (side >= 0) {
            // Nel punto del lato degenere vale la stima (il limite lungo la curva).
            const DegenerateSide &s = sides_[std::size_t(side)];
            out = {t, s.uFixed ? Vec2(s.value, uv[1]) : Vec2(uv[0], s.value), Vec2()};
            return dampedPCurveDerivative(surface_, out.uv, c[1], out.derivative);
        }
        bool nearPole = false;
        for (const SurfacePole &p : poles_) nearPole = nearPole || distance(p.point, c[0]) <= 1e-3 * scale_;
        if (nearPole) {
            // Vicino a un polo Newton si ferma sul bordo del dominio (entro la
            // tolleranza ma non sul punto): proiezione, con u vicino alla stima.
            const SurfaceProjection projection = projectPoint(surface_, c[0]);
            if (!std::isfinite(projection.distance) || !(projection.distance <= tolerance_)) return false;
            Vec2 exact(projection.u, projection.v);
            if (surface_.isUPeriodic()) {
                const double period = surface_.uPeriod();
                exact[0] += period * std::round((uv[0] - exact[0]) / period);
            }
            if (!isFinite(exact)) return false;
            // L'aggiunta di molti periodi puo' perdere parte dell'angolo in double.
            if (exact.x() != projection.u) {
                const double gap = distance(surface_.point(exact.x(), exact.y()), c[0]);
                if (!std::isfinite(gap) || !(gap <= tolerance_)) return false;
            }
            uv = exact;
        } else if (!invertPoint(surface_, c[0], uv, tolerance_, scale_)) {
            return false;
        }
        out = {t, uv, Vec2()};
        if (!sides_.empty()) return dampedPCurveDerivative(surface_, uv, c[1], out.derivative);
        return pcurveDerivative(surface_, uv, c[1], out.derivative);
    }

    // Infittisce [a, b] finche' l'Hermite cubica sta entro meta' tolleranza.
    // Una curva che sta sulla superficie solo entro la tolleranza (edge
    // tolleranti dei file) se ne scosta di d(t): li' conta la distanza dal
    // punto della superficie piu' vicino alla curva, entro max(tol/2 - d, tol/4)
    // (lo scarto totale resta sotto la tolleranza se d <= 2/3 tol).
    bool refine(const HermiteNode &a, const HermiteNode &b, int depth, std::vector<HermiteNode> &out) const {
        cancellationPoint();
        if (budget_.fetch_sub(1, std::memory_order_relaxed) <= 0) return false;
        // Nodi separati da un ulp: il campione intermedio coincide con un
        // estremo e l'Hermite sul tratto nullo sarebbe 0/0.
        if (!(b.t > a.t)) {
            out.push_back(b);
            return true;
        }
        double worst = 0.0;
        bool close = true;
        for (double s : {0.1, 0.25, 0.4, 0.5, 0.6, 0.75, 0.9}) {
            const double t = a.t + (b.t - a.t) * s;
            const Vec2 uv = hermite(a, b, t);
            const Vec3 onSurface = surface_.point(uv[0], uv[1]), c = curve_.point(t);
            const double gap = distance(onSurface, c);
            worst = std::max(worst, gap);
            // Oltre il limite la cubica deve comunque essere suddivisa.
            if (gap > tolerance_) break;
            if (!close || gap <= 0.5 * tolerance_) continue;
            Vec2 foot = uv;
            if (!invertPoint(surface_, c, foot, tolerance_, scale_)) {
                close = false;
                continue;
            }
            const Vec3 nearest = surface_.point(foot[0], foot[1]);
            const double offset = distance(nearest, c);
            close = distance(onSurface, nearest) <= std::max(0.5 * tolerance_ - offset, 0.25 * tolerance_);
        }
        if (worst <= 0.5 * tolerance_ || (close && worst <= tolerance_)) {
            out.push_back(b);
            return true;
        }
        if (depth >= 24) return false;
        const double tm = 0.5 * (a.t + b.t);
        HermiteNode m;
        if (!node(tm, hermite(a, b, tm), m)) return false;
        return refine(a, m, depth + 1, out) && refine(m, b, depth + 1, out);
    }

private:
    const Surface &surface_;
    const Curve<3> &curve_;
    Interval range_;
    double tolerance_, scale_;
    std::vector<SurfacePole> poles_;
    std::vector<DegenerateSide> sides_;
    // Il limite di profondita' da solo consente milioni di suddivisioni.
    // Sui lati degeneri le derivate smorzate possono impedire la convergenza
    // cubica: limita il lavoro dell'intera curva e passa al ripiego lineare.
    mutable std::atomic<int> budget_{limit};
};

}

double pcurveDeviation(const Surface &surface, const Curve<3> &curve, const Curve<2> &pcurve, const Interval &range,
                       int samples) {
    return detail::measurePCurve(surface, curve, pcurve, range, samples, nullptr, 0);
}

double detail::measurePCurve(const Surface &surface, const Curve<3> &curve, const Curve<2> &pcurve,
                             const Interval &range, int samples, RangeTeam *team, std::size_t owner) {
    cancellationPoint();
    const double invalid = std::numeric_limits<double>::infinity();
    if (samples <= 0 || !range.isFinite() || !(range.lo < range.hi) || !std::isfinite(range.length()))
        return invalid;
    std::vector<double> breaks = curve.breakpoints(range);
    const std::vector<double> more = pcurve.breakpoints(range);
    breaks.insert(breaks.end(), more.begin(), more.end());
    // NaN non deve raggiungere il confronto dell'ordinamento.
    for (double t : breaks) {
        cancellationPoint();
        if (!std::isfinite(t) || t < range.lo || t > range.hi) return invalid;
    }
    std::sort(breaks.begin(), breaks.end());
    breaks.erase(std::unique(breaks.begin(), breaks.end()), breaks.end());
    if (breaks.size() < 2 || breaks.front() != range.lo || breaks.back() != range.hi) return invalid;
    const bool native = dynamic_cast<const BSplineSurface *>(&surface) &&
                        dynamic_cast<const BSplineCurve<3> *>(&curve) && dynamic_cast<const BSplineCurve<2> *>(&pcurve);
    const auto measure = [&](std::size_t first, std::size_t last) {
        double previous = invalid;
        double worst = 0.0;
        for (std::size_t i = first; i < last; ++i) {
            if (!std::isfinite(breaks[i + 1] - breaks[i])) return invalid;
            for (int j = 0;; ++j) {
                cancellationPoint();
                const double t = breaks[i] + (breaks[i + 1] - breaks[i]) * j / samples;
                if (!std::isfinite(t)) return invalid;
                // Il calcolo del passo può arrotondare diversamente i
                // due estremi. Riusa la misura solo a parametro identico.
                if (native && j == 0 && t == previous && std::signbit(t) == std::signbit(previous)) continue;
                if (j == samples) previous = t;
                const Vec2 uv = pcurve.point(t);
                if (!isFinite(uv)) return invalid;
                const Vec3 onSurface = surface.point(uv[0], uv[1]), point = curve.point(t);
                if (!isFinite(onSurface) || !isFinite(point)) return invalid;
                const double gap = distance(onSurface, point);
                if (!std::isfinite(gap)) return invalid;
                worst = std::max(worst, gap);
                if (j == samples) break; // Non incrementare INT_MAX.
            }
        }
        return worst;
    };
    // Le lunghe curve di rifilo sbilanciano il lavoro tra gli edge.
    // Il massimo non dipende dal raggruppamento. Anche i due estremi
    // di ogni intervallo sono calcolati con la formula originale.
    const std::size_t spans = breaks.size() - 1;
    if (spans < 512 || (!team && parallelDepth && RebuildScope::reserved() == 1) ||
        !dynamic_cast<const BSplineSurface *>(&surface)) {
        const double result = measure(0, spans);
        cancellationPoint();
        return result;
    }
    constexpr std::size_t grain = 128;
    const auto count = 1 + (spans - 1) / grain;
    std::vector<double> maxima(count);
    const auto block = [&](std::size_t i) {
        maxima[i] = measure(i * grain, std::min(spans, (i + 1) * grain));
    };
    if (team)
        team->share(owner, count, 1, [&](std::size_t i, std::size_t) { block(i); });
    else
        parallelFor(count, std::min(threadCount(0), RangeTeam::maxWorkers), block, RebuildScope::reserved());
    cancellationPoint();
    return *std::max_element(maxima.begin(), maxima.end());
}

CurvePtr<2> exactPCurve(const Surface &surface, const CurvePtr<3> &curve, const Interval &range, double tolerance) {
    if (!curve || !range.isFinite() || !(range.lo < range.hi)) return nullptr;
    // Su una direttrice autointersecante l'inversione puntuale può
    // scegliere un'altra visita al nodo. Una traslazione lungo l'asse
    // con la stessa base e gli stessi pesi conserva invece il parametro.
    if (auto ext = dynamic_cast<const ExtrusionSurface *>(&surface); ext && !ext->isUPeriodic()) {
        const auto *a = dynamic_cast<const BSplineCurve<3> *>(ext->curve().get());
        const auto *b = dynamic_cast<const BSplineCurve<3> *>(curve.get());
        if (a && b && a->degree() == b->degree() && a->knots() == b->knots() && a->domain().contains(range.lo) &&
            a->domain().contains(range.hi)) {
            double h = dot(b->poles().front() - a->poles().front(), ext->direction());
            bool translated = std::isfinite(h);
            for (int i = 0; i < a->poleCount() && translated; i++)
                translated =
                    a->weight(i) == b->weight(i) &&
                    distance(a->poles()[i] + h * ext->direction(), b->poles()[i]) <=
                        std::min(tolerance, 64 * kMachineEpsilon * std::max({1., norm(a->poles()[i]), norm(b->poles()[i])}));
            if (translated) {
                auto line = std::make_shared<Line<2>>(Vec2(0, h), Vec2(1, 0));
                double error = pcurveDeviation(surface, *curve, *line, range);
                if (std::isfinite(error) && error <= tolerance) return line;
            }
        }
    }
    CurvePtr<2> candidate;
    if (surface.type() == SurfaceType::Plane) {
        candidate = planarCurve(static_cast<const Plane &>(surface).frame(), curve);
    } else {
        // Ipotesi affine: p(t) = p(lo) + (t - lo) (p(hi) - p(lo)) / (hi - lo).
        const double scale = modelScale(*curve, range);
        std::vector<Vec2> uvs;
        const std::vector<double> ts = sampleParametersOf(*curve, range, 8);
        if (!sampleParameters(surface, *curve, ts, tolerance, scale, uvs, true)) return nullptr;
        const Vec2 shift = baseShift(surface, uvs.front());
        const Vec2 lo = uvs.front() + shift, hi = uvs.back() + shift;
        const Vec2 slope = (hi - lo) / range.length();
        // Scarto preliminare sui campioni, nello spazio dei parametri.
        const double extent = std::max(norm(hi - lo), 1e-300);
        for (std::size_t i = 0; i < ts.size(); ++i)
            if (distance(uvs[i] + shift, lo + (ts[i] - range.lo) * slope) > 1e-6 * extent) return nullptr;
        if (std::fabs(norm(slope) - 1.0) <= 1e-12) {
            const auto line = std::make_shared<Line<2>>(lo - range.lo * slope, slope);
            const double measured = pcurveDeviation(surface, *curve, *line, range);
            if (std::isfinite(measured) && measured <= tolerance) return line;
        }
        // An affine segment anchored on the trim preserves its phase when the
        // origin of the equivalent unit line suffers cancellation.
        candidate = std::make_shared<BSplineCurve<2>>(1, std::vector<double>{range.lo, range.lo, range.hi, range.hi},
                                                      std::vector<Vec2>{lo, hi});
    }
    if (!candidate) return nullptr;
    const double measured = pcurveDeviation(surface, *curve, *candidate, range);
    if (!std::isfinite(measured) || !(measured <= tolerance)) return nullptr;
    return candidate;
}

namespace {

CurvePtr<2> fitHermitePCurve(const Surface &surface, const CurvePtr<3> &curve, const Interval &range,
                             double tolerance, double residualCap, double *deviation, double scale,
                             const std::vector<double> &ts, const std::vector<Vec2> &uvs,
                             detail::RangeTeam *team, std::size_t owner) {
    const Vec2 shift = baseShift(surface, uvs.front());

    const Fitter fitter(surface, *curve, range, tolerance, scale);
    std::vector<HermiteNode> nodes(1);
    if (!fitter.node(ts[0], uvs[0], nodes[0])) return nullptr;
    // I semi UV sono già stati trasportati in ordine. Il raffinamento
    // dipende solo dai due estremi originali e condivide il budget globale.
    const auto fit = [&](std::size_t first, std::size_t last, std::vector<HermiteNode> &out) {
        HermiteNode previous = nodes.front();
        if (first && !fitter.node(ts[first], uvs[first], previous)) return false;
        for (auto i = first + 1; i <= last; ++i) {
            HermiteNode next;
            if (!fitter.node(ts[i], uvs[i], next) || !fitter.refine(previous, next, 0, out)) return false;
            previous = next;
        }
        return true;
    };
    constexpr std::size_t grain = 64;
    const auto spans = ts.size() - 1;
    if (team && spans >= 4 * grain && spans <= Fitter::limit &&
        dynamic_cast<const BSplineSurface *>(&surface) && dynamic_cast<const BSplineCurve<3> *>(curve.get())) {
        std::vector<std::vector<HermiteNode>> blocks((spans + grain - 1) / grain);
        team->share(owner, blocks.size(), 1, [&](std::size_t i, std::size_t) {
            auto &block = blocks[i];
            block.reserve(grain);
            if (!fit(i * grain, std::min(spans, (i + 1) * grain), block)) block.clear();
        });
        std::size_t total = 1;
        for (const auto &block : blocks) {
            if (block.empty()) return nullptr;
            total += block.size();
        }
        nodes.reserve(total);
        for (const auto &block : blocks) nodes.insert(nodes.end(), block.begin(), block.end());
    } else if (!fit(0, spans, nodes)) return nullptr;

    // Nodi con lo stesso parametro (infittimento fino all'arrotondamento): uno solo.
    std::size_t kept = 1;
    for (std::size_t i = 1; i < nodes.size(); ++i) {
        if (!(nodes[i].t > nodes[kept - 1].t)) continue;
        if (i != kept) nodes[kept] = nodes[i];
        ++kept;
    }
    nodes.resize(kept);
    if (nodes.size() < 2) return nullptr;
    // Tratti di Bezier cubici; nodi interni di molteplicita' 3 (C1 perche'
    // le derivate nei nodi sono le stesse a sinistra e a destra).
    std::vector<double> knots(4, nodes.front().t);
    std::vector<Vec2> poles;
    // Un tratto aggiunge tre poli e tre nodi (quattro nell'ultimo).
    poles.reserve(3 * nodes.size() - 2);
    knots.reserve(3 * nodes.size() + 2);
    poles.push_back(nodes.front().uv + shift);
    for (std::size_t i = 0; i + 1 < nodes.size(); ++i) {
        const HermiteNode &a = nodes[i], &b = nodes[i + 1];
        const double h = b.t - a.t;
        poles.push_back(a.uv + shift + (h / 3.0) * a.derivative);
        poles.push_back(b.uv + shift - (h / 3.0) * b.derivative);
        poles.push_back(b.uv + shift);
        knots.insert(knots.end(), i + 2 == nodes.size() ? 4 : 3, b.t);
    }
    auto fitted = std::make_shared<BSplineCurve<2>>(3, std::move(knots), std::move(poles));
    const double measured = detail::measurePCurve(surface, *curve, *fitted, range, detail::PCurveChecks::fitSamples, team, owner);
    if (!std::isfinite(measured) || !(measured <= residualCap)) return nullptr;
    if (deviation) *deviation = measured;
    return fitted;
}


// Ripiego: SP-curve lineare a tratti (grado 1), infittita finche' lo scarto
// 3D sta entro la tolleranza. Segue anche gli angoli della corrispondenza
// t -> (u, v) (micro-pieghe ai nodi delle superfici approssimate), dove
// l'Hermite C1 non converge. Dove la superficie si ripiega su se stessa per
// pochi centesimi di micron (offset dalla parte concava di un micro-salto di
// normale) la corrispondenza salta: un salto isolato fino a 50 volte la
// tolleranza si accetta e lo scarto misurato diventa la tolleranza
// dichiarata dell'SP-curve. I lati degeneri B-spline sono gestiti dai limiti
// parametrici degli estremi in sampleParameters, senza usare derivate.
// Restano esclusi i poli delle superfici analitiche.
CurvePtr<2> fitLinearPCurve(const Surface &surface, const CurvePtr<3> &curve, const Interval &range,
                             double tolerance, double residualCap, double *deviation, double scale,
                             const std::vector<double> &ts, const std::vector<Vec2> &uvs,
                             detail::RangeTeam *team, std::size_t owner) {
    std::vector<double> nodesT{ts.front()};
    std::vector<Vec2> nodesUv{uvs.front()};
    std::size_t budget = 200000;
    const std::function<bool(double, Vec2, double, Vec2, int)> refine = [&](double ta, Vec2 a, double tb, Vec2 b, int depth) {
        cancellationPoint();
        if (budget == 0) return false;
        --budget;
        double worst = 0.0;
        bool close = true;
        for (double s : {0.25, 0.5, 0.75}) {
            const Vec2 uv = a + s * (b - a);
            const Vec3 onSurface = surface.point(uv[0], uv[1]), point = curve->point(ta + s * (tb - ta));
            const double gap = distance(onSurface, point);
            worst = std::max(worst, gap);
            // Al livello terminale serve invece il massimo completo
            // anche sopra la tolleranza, per il controllo del residuo.
            if (depth < 40 && gap > tolerance) break;
            if (!close || gap <= 0.5 * tolerance) continue;
            Vec2 foot = uv;
            if (!invertPoint(surface, point, foot, tolerance, scale)) {
                close = false;
                continue;
            }
            const Vec3 nearest = surface.point(foot[0], foot[1]);
            const double offset = distance(nearest, point);
            close = distance(onSurface, nearest) <= std::max(0.5 * tolerance - offset, 0.25 * tolerance);
        }
        if (worst <= 0.5 * tolerance || (close && worst <= tolerance) || depth >= 40) {
            if (worst > 50.0 * tolerance) return false;
            nodesT.push_back(tb);
            nodesUv.push_back(b);
            return true;
        }
        const double tm = 0.5 * (ta + tb);
        Vec2 m = 0.5 * (a + b);
        if (!invertPoint(surface, curve->point(tm), m, tolerance, scale)) return false;
        return refine(ta, a, tm, m, depth + 1) && refine(tm, m, tb, b, depth + 1);
    };
    for (std::size_t i = 1; i < ts.size(); ++i)
        if (!refine(ts[i - 1], uvs[i - 1], ts[i], uvs[i], 0)) return nullptr;
    const Vec2 shift = baseShift(surface, nodesUv.front());
    std::vector<double> knots;
    knots.reserve(nodesT.size() + 2);
    knots.push_back(nodesT.front());
    std::vector<Vec2> poles;
    poles.reserve(nodesUv.size());
    for (std::size_t i = 0; i < nodesT.size(); ++i) {
        if (i > 0 && !(nodesT[i] > nodesT[i - 1])) continue;
        knots.push_back(nodesT[i]);
        poles.push_back(nodesUv[i] + shift);
    }
    knots.push_back(nodesT.back());
    if (poles.size() < 2) return nullptr;
    auto fitted = std::make_shared<BSplineCurve<2>>(1, std::move(knots), std::move(poles));
    const double measured = detail::measurePCurve(surface, *curve, *fitted, range, detail::PCurveChecks::fitSamples, team, owner);
    if (!std::isfinite(measured) || !(measured <= 50.0 * residualCap)) return nullptr;
    if (deviation) *deviation = measured;
    return fitted;
}

}

static CurvePtr<2> fitInTeam(const Surface &surface, const CurvePtr<3> &curve, const Interval &range, double tolerance,
                             double *deviation, detail::RangeTeam *team, std::size_t owner) {
    // Un tetto infinito sul residuo non e' una tolleranza numerica
    // per l'inversione o per distinguere i punti regolari dai poli.
    const double fitTolerance = tolerance == std::numeric_limits<double>::infinity() ? pCurveTolerance() : tolerance;
    if (!curve || !range.isFinite() || !(range.lo < range.hi)) return nullptr;
    // I due fit partono dalla stessa inversione a quattro suddivisioni.
    // Nessuno dei due modifica la sequenza di parametri iniziale.
    const double scale = modelScale(*curve, range);
    const auto ts = sampleParametersOf(*curve, range, 4);
    std::vector<Vec2> uvs;
    if (!sampleParameters(surface, *curve, ts, fitTolerance, scale, uvs, false, team, owner)) return nullptr;
    if (auto fitted = fitHermitePCurve(surface, curve, range, fitTolerance, tolerance, deviation, scale, ts, uvs, team, owner))
        return fitted;
    if (!surfacePoles(surface).empty()) return nullptr;
    return fitLinearPCurve(surface, curve, range, fitTolerance, tolerance, deviation, scale, ts, uvs, team, owner);
}

bool detail::touchesDegenerateSide(const Surface &surface, const Edge &edge) {
    const auto sides = degenerateSides(surface);
    if (sides.empty() || !edge.curve) return false;
    const double tolerance = std::max(linearResolution(), edge.tolerance);
    return sideIndex(sides, edge.curve->point(edge.range.lo), tolerance) >= 0 ||
           sideIndex(sides, edge.curve->point(edge.range.hi), tolerance) >= 0;
}

CurvePtr<2> fitPCurve(const Surface &surface, const CurvePtr<3> &curve, const Interval &range, double tolerance, double *deviation) {
    return fitInTeam(surface, curve, range, tolerance, deviation, nullptr, 0);
}

int computePCurves(Body &body, double tolerance) {
    return detail::PCurveChecks::compute(body, tolerance, nullptr);
}

int detail::PCurveChecks::compute(Body &body, double tolerance, PCurveChecks *checks) {
    return computeForFaces(body, tolerance, checks, nullptr);
}

int detail::PCurveChecks::computeForFaces(Body &body, double tolerance, PCurveChecks *checks,
                                          const std::vector<FaceId> *faces) {
    if (checks) {
        checks->fits_.clear();
        checks->source_ = &body;
        checks->precision_ = linearResolution();
    }
    // Le fin sono indipendenti: si calcolano in parallelo (curve e superfici
    // si leggono soltanto) e si assegnano dopo, nell'ordine.
    struct Job {
        FinId fin;
        SurfacePtr surface;
        CurvePtr<2> pcurve;
        double pcurveTolerance = 0.0;
    };
    std::vector<Job> jobs;
    for (FaceId f : body.faceIds()) {
        if (faces && std::find(faces->begin(), faces->end(), f) == faces->end()) continue;
        const SurfacePtr surface = body.face(f).surface;
        if (!surface) continue;
        for (LoopId l : body.face(f).loops)
            for (FinId finId : body.finCycle(l))
                if (!body.fin(finId).pcurve) jobs.push_back({finId, surface, nullptr, 0.0});
    }
    const Body &source = body;
    std::vector<std::exception_ptr> failures(jobs.size());
    const auto computeOne = [&](std::size_t k, RangeTeam *team, std::size_t owner) {
        Job &job = jobs[k];
        const Edge &edge = source.edge(source.fin(job.fin).edge);
        // A raggio residuo piccolo l'errore angolare viene amplificato.
        // Sulla giunzione G1 cono/parallela ricostruire entrambe le
        // SP-curve con il budget più stretto usato per il tracciamento.
        const auto other=source.otherFin(job.fin);
        const auto type=job.surface->type();
        bool capJoint=false;
        if (other.valid() && (type==SurfaceType::Cone || type==SurfaceType::CapOffset)) {
            const auto &adj=source.face(source.finFace(other)).surface;
            capJoint=adj && adj->type()==(type==SurfaceType::Cone ? SurfaceType::CapOffset : SurfaceType::Cone);
        }
        const double edgeTolerance = capJoint ? std::min(linearResolution(),marchingFitTolerance()) :
                                               std::max(linearResolution(), edge.tolerance);
        if (CurvePtr<2> exact = exactPCurve(*job.surface, edge.curve, edge.range, edgeTolerance)) {
            job.pcurve = std::move(exact);
            job.pcurveTolerance = 0.0;
            return;
        }
        double deviation = 0.0;
        if (CurvePtr<2> fitted = fitInTeam(*job.surface, edge.curve, edge.range, capJoint ? edgeTolerance : std::max(tolerance, edgeTolerance), &deviation, team, owner)) {
            job.pcurve = std::move(fitted);
            job.pcurveTolerance = std::max(deviation, std::numeric_limits<double>::min());
        }
    };
    const auto compute = [&](std::size_t k, RangeTeam *team, std::size_t owner) {
        try {
            computeOne(k, team, owner);
        } catch (...) {
            failures[k] = std::current_exception();  // si rilancia dopo, come in sequenza
        }
    };
    unsigned workers = 1;
    if (jobs.size() >= 64) {
        workers = threadCount(0);
    } else if (jobs.size() >= 4) {
        // Il fit su una superficie libera costa anche con poche fin.
        // Limita il lancio ai supporti onerosi e non moltiplica i piccoli lotti.
        const auto splines = std::count_if(jobs.begin(), jobs.end(), [](const Job &job) {
            return job.surface->type() == SurfaceType::BSpline;
        });
        // Anche una singola pezza a quattro lati può richiedere
        // decine di migliaia di tratti UV per lato.
        if (splines >= 4) workers = std::min({threadCount(0), 12u, unsigned(splines)});
    }
    // Avvia prima i fit più lunghi. Gli indici di pubblicazione e
    // delle eccezioni restano quelli delle fin del corpo.
    std::vector<std::pair<int, std::size_t>> order;
    order.reserve(jobs.size());
    for (std::size_t i = 0; i < jobs.size(); ++i) {
        const auto &edge = source.edge(source.fin(jobs[i].fin).edge);
        const auto *curve = dynamic_cast<const BSplineCurve<3> *>(edge.curve.get());
        order.emplace_back(curve ? -curve->poleCount() : 0, i);
    }
    if (workers > 1) std::sort(order.begin(), order.end());
    RangeTeam::run(jobs.size(), workers, workers, [&](std::size_t i, RangeTeam *team, std::size_t owner) {
        compute(order[i].second, team, owner);
    }, RebuildScope::reserved());
    for (const std::exception_ptr &failure : failures)
        if (failure) std::rethrow_exception(failure);
    int missing = 0;
    for (Job &job : jobs) {
        if (!job.pcurve) {
            ++missing;
            continue;
        }
        Fin &fin = body.fin(job.fin);
        fin.pcurve = std::move(job.pcurve);
        fin.pcurveTolerance = job.pcurveTolerance;
        if (!checks || !(job.pcurveTolerance > 0.)) continue;
        // Conserva una sola misura per fit costoso. Le curve brevi si
        // controllano direttamente, senza allocare una voce per ogni fin.
        const auto *spline = dynamic_cast<const BSplineCurve<2> *>(fin.pcurve.get());
        const Edge &edge = body.edge(fin.edge);
        if (!spline || spline->poleCount() < 256 ||
            job.pcurveTolerance > std::max(linearResolution(), edge.tolerance)) continue;
        const Face &face = body.face(body.finFace(job.fin));
        checks->fits_.emplace(job.fin.index, Fit{job.surface, edge.curve, fin.pcurve, edge.range,
            job.pcurveTolerance, face.sense, fin.sense});
    }
    return missing;
}

bool detail::PCurveChecks::covers(const Body &body, FinId id) const {
    if (source_ != &body || precision_ != linearResolution()) return false;
    const auto found = fits_.find(id.index);
    if (found == fits_.end()) return false;
    const Fit &fit = found->second;
    const Fin &fin = body.fin(id);
    const Face &face = body.face(body.finFace(id));
    const Edge &edge = body.edge(fin.edge);
    return face.surface == fit.surface && face.sense == fit.faceSense && fin.sense == fit.finSense &&
           edge.curve == fit.curve && edge.range.lo == fit.range.lo && edge.range.hi == fit.range.hi &&
           fin.pcurve == fit.pcurve && fin.pcurveTolerance == fit.deviation &&
           // Il raccordo puo' aver aggiornato il budget dopo il fit.
           // Confronta la misura col limite attuale, come nel controllo completo.
           fit.deviation <= std::max(linearResolution(), edge.tolerance);
}

std::vector<LoopPoleWalk> loopPoleWalks(const Body &body, LoopId loop, double tolerance) {
    const Face &face = body.face(body.loop(loop).face);
    const Surface &surface = *face.surface;
    if (!surface.isUPeriodic()) return {};
    const std::vector<SurfacePole> poles = surfacePoles(surface);
    if (poles.empty()) return {};
    const std::vector<FinId> fins = body.loopFins(loop);
    std::vector<LoopPoleWalk> walks;
    for (std::size_t i = 0; i < fins.size(); ++i) {
        const Fin &a = body.fin(fins[i]), &b = body.fin(fins[(i + 1) % fins.size()]);
        if (!a.pcurve || !b.pcurve) continue;
        const Edge &ea = body.edge(a.edge), &eb = body.edge(b.edge);
        const double aEnd = a.sense ? ea.range.hi : ea.range.lo, aStart = a.sense ? ea.range.lo : ea.range.hi;
        const double bStart = b.sense ? eb.range.lo : eb.range.hi;
        const int pole = poleIndex(poles, ea.curve->point(aEnd), std::max(tolerance, 10.0 * ea.tolerance));
        if (pole < 0) continue;
        const double from = a.pcurve->point(aEnd)[0];
        const bool top = a.pcurve->point(aEnd + (aStart - aEnd) * 1e-3)[1] < poles[pole].v;
        const double bEnd = b.sense ? eb.range.hi : eb.range.lo;
        const double fromNear = a.pcurve->point(aEnd + (aStart - aEnd) * 0.02)[0], toNear = b.pcurve->point(bStart + (bEnd - bStart) * 0.02)[0];
        const double to = poleWalk(from, b.pcurve->point(bStart)[0], surface.uPeriod(), top, face.sense, fromNear, toNear);
        walks.push_back({poles[pole].v, from, to, (i + 1) % fins.size()});
    }
    return walks;
}

}

#include "fk_profile.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <limits>

#include "fk_bspline.h"
#include "fk_curve_ops.h"
#include "fk_parallel.h"
#include "fk_pcurve_checks.h"
#include "fk_quadrature.h"

namespace ForgeCad::Kernel {
namespace {

double areaIntegral(const Curve<2> &curve, double a, double b) {
    // La differenza x*y' - y*x' puo' essere quasi nulla anche con
    // termini grandi. Il valore assoluto del risultato non misura
    // l'arrotondamento dei due prodotti: usa la quadratura che segue
    // anche la loro grandezza e riconosce la stagnazione numerica.
    const auto integrand = [&curve](double t) {
        Vec2 d[2];
        curve.evaluate(t, 1, d);
        detail::Evaluation<1> result;
        result.value[0] = cross(d[0], d[1]);
        result.magnitude[0] = std::abs(d[0].x()*d[1].y()) + std::abs(d[0].y()*d[1].x());
        return result;
    };
    return detail::adaptiveIntegral<1>(integrand, a, b,
        detail::Values<1>{1.0e-13}, 50.0*std::numeric_limits<double>::epsilon(), 0).value[0];
}

}

ProfileSegment reversed(const ProfileSegment &segment) {
    return {reversedCurve<2>(segment.curve), {-segment.range.hi, -segment.range.lo},
            segment.source, !segment.reversedFromSource};
}

ProfileLoop reversed(const ProfileLoop &loop) {
    ProfileLoop result;
    for (auto it = loop.segments.rbegin(); it != loop.segments.rend(); ++it) result.segments.push_back(reversed(*it));
    return result;
}

double signedArea(const ProfileLoop &loop) {
    double twice = 0.0;
    for (const ProfileSegment &segment : loop.segments) {
        const Curve<2> &curve = *segment.curve;
        const auto breaks = curve.breakpoints(segment.range);
        const auto integral = [&](std::size_t k) {
            const double a = breaks[k-1], b = breaks[k];
            // Se la sottrazione perde almeno metà della mantissa, i nodi
            // della quadratura possono coincidere con gli estremi. Trasla
            // il parametro del solo tratto attivo, senza spostare i poli.
            if (curve.type() == CurveType::BSpline &&
                b - a <= std::sqrt(std::numeric_limits<double>::epsilon()) * std::max(std::abs(a), std::abs(b))) {
                const auto &spline = static_cast<const BSplineCurve<2> &>(curve);
                const int p = spline.degree(), first = spline.findSpan(a) - p;
                const auto knots = spline.knots().begin() + first;
                const auto poles = spline.poles().begin() + first;
                std::vector<double> local(knots, knots + 2 * (p + 1)), weights;
                for (double &t : local) t -= a;
                if (spline.isRational()) {
                    const auto w = spline.weights().begin() + first;
                    weights.assign(w, w + p + 1);
                }
                const BSplineCurve<2> span(p, std::move(local), std::vector<Vec2>(poles, poles + p + 1),
                                           std::move(weights));
                return areaIntegral(span, 0., b - a);
            }
            return areaIntegral(curve, a, b);
        };
        // Su un rifilo lungo ripartisci le sole quadrature. La somma segue
        // gli stessi intervalli e lo stesso ordine del calcolo seriale.
        constexpr std::size_t block = 64;
        if (breaks.size() > 8 * block && curve.type() == CurveType::BSpline &&
            (parallelDepth == 0 || (parallelDepth == 1 && detail::RebuildScope::reserved() > 1))) {
            std::vector<double> terms(breaks.size());
            parallelFor((breaks.size() - 2) / block + 1, std::min(threadCount(0), 8u), [&](std::size_t i) {
                const auto end = std::min(breaks.size(), (i + 1) * block + 1);
                for (std::size_t k = i * block + 1; k < end; ++k)
                    if (breaks[k] > breaks[k-1]) terms[k] = integral(k);
            }, detail::RebuildScope::reserved());
            for (std::size_t k = 1; k < breaks.size(); ++k)
                if (breaks[k] > breaks[k-1]) twice += terms[k];
        } else {
            for (std::size_t k = 1; k < breaks.size(); ++k)
                if (breaks[k] > breaks[k-1]) twice += integral(k);
        }
    }
    return 0.5 * twice;
}

double area(const ProfileRegion &region) {
    double result = signedArea(region.outer);
    for (const ProfileLoop &hole : region.holes) result += signedArea(hole);  // negative
    return result;
}

int windingNumber(const ProfileLoop &loop, const Vec2 &p) {
    double angle = 0.0;
    for (const ProfileSegment &segment : loop.segments) {
        const Curve<2> &curve = *segment.curve;
        // Con il punto vicino alla curva r = C - p perde cifre e l'integrando
        // e' rumoroso: la grandezza dei termini fissa l'arrotondamento, senza
        // cercare una precisione che i double non hanno.
        const auto integrand = [&curve, &p](double t) {
            Vec2 d[2];
            curve.evaluate(t, 1, d);
            const Vec2 r = d[0] - p;
            detail::Evaluation<1> result;
            result.value[0] = cross(r, d[1]) / squaredNorm(r);
            result.magnitude[0] = ((std::abs(d[0].x()) + std::abs(p.x())) * std::abs(d[1].y())
                                   + (std::abs(d[0].y()) + std::abs(p.y())) * std::abs(d[1].x())) / squaredNorm(r);
            return result;
        };
        const std::vector<double> breaks = curve.breakpoints(segment.range);
        for (std::size_t i = 0; i + 1 < breaks.size(); ++i)
            if (breaks[i + 1] > breaks[i])
                angle += detail::adaptiveIntegral<1>(integrand, breaks[i], breaks[i + 1], detail::Values<1>{1.0e-6},
                                                     50.0 * std::numeric_limits<double>::epsilon(), 0).value[0];
    }
    return int(std::lround(angle / kTwoPi));
}

Profile buildProfile(const std::vector<ProfileSegment> &segments, double tolerance) {
    Profile profile;
    std::vector<ProfileLoop> loops;
    std::vector<bool> used(segments.size(), false);
    for (std::size_t i = 0; i < segments.size(); ++i) {
        if (used[i]) continue;
        used[i] = true;
        ProfileLoop chain{{segments[i]}};
        const Vec2 chainStart = segments[i].start();
        Vec2 current = segments[i].end();
        bool closed = distance(current, chainStart) <= tolerance;
        while (!closed) {
            bool extended = false;
            for (std::size_t j = 0; j < segments.size() && !extended; ++j) {
                if (used[j]) continue;
                if (distance(segments[j].start(), current) <= tolerance) {
                    chain.segments.push_back(segments[j]);
                } else if (distance(segments[j].end(), current) <= tolerance) {
                    chain.segments.push_back(reversed(segments[j]));
                } else {
                    continue;
                }
                used[j] = extended = true;
                current = chain.segments.back().end();
            }
            if (!extended) break;
            closed = distance(current, chainStart) <= tolerance;
        }
        if (closed) {
            loops.push_back(std::move(chain));
            continue;
        }
        // Catena aperta: si prolunga anche all'indietro dal primo tratto.
        Vec2 head = chainStart;
        for (bool extended = true; extended;) {
            extended = false;
            for (std::size_t j = 0; j < segments.size() && !extended; ++j) {
                if (used[j]) continue;
                if (distance(segments[j].end(), head) <= tolerance) {
                    chain.segments.insert(chain.segments.begin(), segments[j]);
                } else if (distance(segments[j].start(), head) <= tolerance) {
                    chain.segments.insert(chain.segments.begin(), reversed(segments[j]));
                } else {
                    continue;
                }
                used[j] = extended = true;
                head = chain.segments.front().start();
            }
        }
        ++profile.openChains;
        profile.chains.push_back(std::move(chain));
    }

    // Annidamento: dal loop piu' grande al piu' piccolo; il genitore e' il
    // contenitore piu' piccolo.
    std::vector<double> areas;
    for (const ProfileLoop &loop : loops) areas.push_back(signedArea(loop));
    std::vector<std::size_t> order(loops.size());
    std::iota(order.begin(), order.end(), 0);
    order.erase(std::remove_if(order.begin(), order.end(),
                               [&](std::size_t i) { return std::fabs(areas[i]) <= tolerance * tolerance; }),
                order.end());
    std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return std::fabs(areas[a]) > std::fabs(areas[b]); });
    std::vector<int> depth(loops.size(), 0), parent(loops.size(), -1);
    for (std::size_t k = 0; k < order.size(); ++k) {
        const std::size_t inner = order[k];
        const Vec2 probe = loops[inner].segments.front().start();
        for (std::size_t m = 0; m < k; ++m) {
            const std::size_t outer = order[m];
            if (windingNumber(loops[outer], probe) != 0) {
                ++depth[inner];
                parent[inner] = int(outer);
            }
        }
    }
    auto oriented = [&](std::size_t i, bool counterClockwise) {
        return (areas[i] > 0.0) == counterClockwise ? loops[i] : reversed(loops[i]);
    };
    for (std::size_t outer : order) {
        if (depth[outer] % 2 != 0) continue;
        ProfileRegion region;
        region.outer = oriented(outer, true);
        for (std::size_t hole : order)
            if (parent[hole] == int(outer) && depth[hole] == depth[outer] + 1) region.holes.push_back(oriented(hole, false));
        profile.regions.push_back(std::move(region));
    }
    return profile;
}

}

// Gerarchia dei box dei tratti, prove intervallari e radici di Bernstein: gli
// stessi risultati della visita completa, su curve lunghe costruite in memoria.
#include "fk_bernstein.h"
#include "fk_bspline.h"
#include "fk_curve_algo.h"
#include "fk_intersect.h"
#include "fk_mapping_work.h"
#include "fk_published_cache.h"
#include "fk_surface_bound_math.h"
#include "fk_bspline_surface.h"
#include "fk_surface_algo.h"
#include "fk_surface_distance.h"
#include "fk_test.h"

#include <cstring>
#include <memory>
#include <random>
#include <stdexcept>
#include <thread>

using namespace ForgeCad::Kernel;

namespace {

// Contorno lungo e stretto con molti nodi doppi o semplici, anche razionale.
template <int N>
BSplineCurve<N> longCurve(std::mt19937 &rng, int poles, bool rational) {
    std::uniform_real_distribution<double> unit(0., 1.);
    std::vector<Vec<N>> points(poles);
    std::vector<double> weights;
    for (int i = 0; i < poles; ++i) {
        const double a = 6. * kPi * i / (poles - 1);
        points[i][0] = (10. + a) * std::cos(a) + .05 * unit(rng);
        points[i][1] = (10. + a) * std::sin(a) + .05 * unit(rng);
        if constexpr (N == 3) points[i][2] = .3 * a + .05 * unit(rng);
        if (rational) weights.push_back(.4 + 2. * unit(rng));
    }
    std::vector<double> knots(4, 0.);
    double t = 0.;
    while (int(knots.size()) < poles) {
        t += .2 + unit(rng);
        knots.push_back(t);
        if (unit(rng) < .3 && int(knots.size()) < poles) knots.push_back(t);
    }
    knots.insert(knots.end(), 4, t + 1.);
    return BSplineCurve<N>(3, knots, points, weights);
}

// Ogni tratto da solo resta sotto la soglia della gerarchia.
template <int N>
double nearestBySegments(const BSplineCurve<N> &curve, const Vec<N> &p, const Interval &range) {
    double best = std::numeric_limits<double>::infinity();
    for (const auto &segment : curve.bezierSegments()) {
        const Interval d = segment.domain(), local{std::max(d.lo, range.lo), std::min(d.hi, range.hi)};
        if (local.lo <= local.hi) best = std::min(best, projectPoint(segment, p, local).distance);
    }
    return best;
}

template <int N>
void checkNearest(unsigned seed, bool rational) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> unit(0., 1.), noise(-1., 1.);
    const auto curve = longCurve<N>(rng, 420, rational);
    const Interval domain = curve.domain();
    for (int k = 0; k < 160; ++k) {
        Vec<N> p = curve.point(domain.lo + unit(rng) * domain.length());
        const double offset = k % 4 == 0 ? 0. : k % 4 == 1 ? 1e-7 : k % 4 == 2 ? .3 : 9.;
        for (int axis = 0; axis < N; ++axis) p[axis] += offset * noise(rng);
        Interval range = domain;
        if (k % 3) {
            range.lo += unit(rng) * .6 * domain.length();
            range.hi = range.lo + (k % 3 == 1 ? .3 : .002) * domain.length();
        }
        const double reference = nearestBySegments(curve, p, range);
        const double found = projectPoint(curve, p, range).distance;
        FK_CHECK_NEAR(found, reference, 1e-9);
        // La decisione e' quella della proiezione completa, non solo vicina.
        for (double limit : {found, std::nextafter(found, 0.), found + 1e-9, .5 * found, 2. * found, 1e-7, .3})
            FK_CHECK(curveWithin(curve, p, range, limit) == (found <= limit));
    }
}

template <int N>
void checkPlaneRoots(unsigned seed, bool rational) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<double> unit(0., 1.), noise(-1., 1.);
    const auto curve = longCurve<N>(rng, 300, rational);
    const Interval domain = curve.domain();
    for (int k = 0; k < 60; ++k) {
        Vec<N> normal;
        for (int axis = 0; axis < N; ++axis) normal[axis] = k % 5 ? noise(rng) : axis == k % N;
        normal = (k % 7 ? 1. : 100.) * normal;
        const double offset = dot(normal, curve.point(domain.lo + unit(rng) * domain.length())) + (k % 4 ? 0. : 5.);
        Interval range = domain;
        if (k % 3) range = {domain.lo + .2 * unit(rng) * domain.length(), domain.hi - .3 * unit(rng) * domain.length()};
        const auto roots = planeRoots(curve, range, normal, offset, 1e-9).parameters;
        std::vector<double> reference;
        for (const auto &segment : curve.bezierSegments()) {
            const Interval d = segment.domain(), local{std::max(d.lo, range.lo), std::min(d.hi, range.hi)};
            if (!(local.lo < local.hi)) continue;
            for (double t : planeRoots(segment, local, normal, offset, 1e-9).parameters) reference.push_back(t);
        }
        const auto near = [](const std::vector<double> &values, double t) {
            for (double value : values) if (std::fabs(value - t) <= 1e-7) return true;
            return false;
        };
        for (double t : roots) FK_CHECK(near(reference, t));
        for (double t : reference) FK_CHECK(near(roots, t));
        // Nessun cambio di segno senza radice.
        double last = range.lo, before = dot(normal, curve.point(last)) - offset;
        for (int i = 1; i <= 2000; ++i) {
            const double t = range.lo + range.length() * i / 2000., value = dot(normal, curve.point(t)) - offset;
            if (before * value < 0.) {
                bool inside = false;
                for (double root : roots) inside = inside || (root >= last - 1e-9 && root <= t + 1e-9);
                FK_CHECK(inside);
            }
            last = t;
            before = value;
        }
    }
}

namespace bounds = ForgeCad::Kernel::detail::surface_bounds;
using bounds::I;
// Definizioni di riferimento: ogni caso scritto per esteso, con nextafter.
I widened(double lo, double hi) {
    if (!std::isfinite(lo) || !std::isfinite(hi) || lo > hi) return bounds::whole();
    return {std::nextafter(lo, -bounds::infinity), std::nextafter(hi, bounds::infinity)};
}
I extremes(const std::array<double, 4> &values) {
    for (double value : values) if (!std::isfinite(value)) return bounds::whole();
    return widened(*std::min_element(values.begin(), values.end()), *std::max_element(values.begin(), values.end()));
}
I referenceSum(I a, I b) {
    if (!bounds::finite(a) || !bounds::finite(b)) return bounds::whole();
    if (bounds::exact(a, 0)) return b;
    if (bounds::exact(b, 0)) return a;
    if (a.lo == a.hi && b.lo == b.hi && a.lo == -b.lo) return I(0);
    return widened(a.lo + b.lo, a.hi + b.hi);
}
I referenceDifference(I a, I b) {
    if (!bounds::finite(a) || !bounds::finite(b)) return bounds::whole();
    if (bounds::exact(b, 0)) return a;
    if (a.lo == a.hi && b.lo == b.hi && a.lo == b.lo) return I(0);
    if (bounds::exact(a, 0)) return {-b.hi, -b.lo};
    return widened(a.lo - b.hi, a.hi - b.lo);
}
I referenceProduct(I a, I b) {
    if (!bounds::finite(a) || !bounds::finite(b)) return bounds::whole();
    if (bounds::exact(a, 0) || bounds::exact(b, 0)) return I(0);
    if (bounds::exact(a, 1)) return b;
    if (bounds::exact(b, 1)) return a;
    if (bounds::exact(a, -1)) return {-b.hi, -b.lo};
    if (bounds::exact(b, -1)) return {-a.hi, -a.lo};
    return extremes({a.lo * b.lo, a.lo * b.hi, a.hi * b.lo, a.hi * b.hi});
}
I referenceQuotient(I a, I b) {
    if (!bounds::finite(a) || !bounds::finite(b) || !(b.lo > 0)) return bounds::whole();
    if (bounds::exact(a, 0)) return I(0);
    if (bounds::exact(b, 1)) return a;
    return extremes({a.lo / b.lo, a.lo / b.hi, a.hi / b.lo, a.hi / b.hi});
}
// Uguali come valori: +0 e -0 sono lo stesso estremo.
bool same(I a, I b) { return a.lo == b.lo && a.hi == b.hi; }

}

FK_TEST(LongCurveProjectionMatchesSegments) {
    checkNearest<2>(11, false);
    checkNearest<2>(12, true);
    checkNearest<3>(13, false);
    checkNearest<3>(14, true);
}

FK_TEST(LongCurvePlaneRootsMatchSegments) {
    checkPlaneRoots<2>(21, false);
    checkPlaneRoots<2>(22, true);
    checkPlaneRoots<3>(23, false);
    checkPlaneRoots<3>(24, true);
}

FK_TEST(SegmentBoxesEncloseEverySegment) {
    std::mt19937 rng(31);
    for (int poles : {4, 5, 11, 12, 40, 300, 1500}) {
        const auto curve = longCurve<3>(rng, poles, poles % 2);
        const auto &boxes = curve.segmentBoxes();
        const auto segments = curve.bezierSegments();
        FK_CHECK(boxes.count == segments.size());
        for (std::size_t i = 0; i < segments.size(); ++i) {
            std::size_t index = i;
            for (const auto &level : boxes.levels) {
                const auto &block = level[index / 8];
                for (const auto &pole : segments[i].poles())
                    for (int axis = 0; axis < 3; ++axis)
                        FK_CHECK(block.lo[axis][index % 8] <= pole[axis] && pole[axis] <= block.hi[axis][index % 8]);
                index /= 8;
            }
        }
        // Visita in ordine e solo dentro l'intervallo richiesto.
        std::vector<std::size_t> seen;
        const std::size_t first = segments.size() / 3, last = segments.size() - segments.size() / 4;
        boxes.forEach(first, last, [](const auto &, bool *open) { std::fill_n(open, 8, true); },
                      [&](std::size_t i) { seen.push_back(i); return true; });
        FK_CHECK(seen.size() == last - first);
        for (std::size_t i = 0; i < seen.size(); ++i) FK_CHECK(seen[i] == first + i);
    }
}

FK_TEST(PublishedCacheIsSharedAndReleased) {
    auto alive = std::make_shared<int>(7);
    {
        detail::PublishedCache<std::shared_ptr<int>> cache;
        FK_CHECK(cache.get() == nullptr);
        std::vector<const std::shared_ptr<int> *> seen(8);
        std::vector<std::thread> threads;
        for (int k = 0; k < 8; ++k)
            threads.emplace_back([&, k] {
                seen[k] = cache.publish(alive);
                detail::PublishedCache<std::shared_ptr<int>> copy(cache);
                if (copy.get() != seen[k]) seen[k] = nullptr;
            });
        for (auto &thread : threads) thread.join();
        for (const auto *value : seen) FK_CHECK(value && value == cache.get());
        FK_CHECK(alive.use_count() == 2);
        detail::PublishedCache<std::shared_ptr<int>> moved(std::move(cache)), assigned;
        FK_CHECK(cache.get() == nullptr && moved.get());
        assigned = moved;
        assigned = assigned;
        FK_CHECK(assigned.get() == moved.get());
        cache = std::move(moved);
        FK_CHECK(cache.get() == assigned.get());
    }
    FK_CHECK(alive.use_count() == 1);
    // Una copia modificata non deve rispondere con i box della curva originale.
    std::mt19937 rng(5);
    auto a = longCurve<2>(rng, 100, false);
    const auto b = longCurve<2>(rng, 60, false);
    a.segmentBoxes();
    a = b;
    FK_CHECK(a.segmentBoxes().count == b.bezierSegments().size());
}

FK_TEST(SharedMemoAndOrderedErrors) {
    detail::SharedMemo<2, int> memo(64);
    int value = 0;
    FK_CHECK(!memo.find({0., 1.}, value));
    memo.store({0., 1.}, 5);
    FK_CHECK(memo.find({-0., 1.}, value) && value == 5);
    for (int i = 0; i < 5000; ++i) memo.store({double(i), 2.}, i);
    for (int i = 0; i < 5000; ++i)
        if (memo.find({double(i), 2.}, value)) FK_CHECK(value == i);
    // Con ogni numero di worker vince l'errore di indice piu' basso.
    for (unsigned threads : {1u, 2u, 8u}) {
        std::vector<int> done(400);
        std::string message;
        detail::RangeTeam::run(1, threads, 1, [&](std::size_t, detail::RangeTeam *team, std::size_t owner) {
            try {
                detail::MappingWork{team, owner}.share(done.size(), 3, [&](std::size_t i) {
                    if (i == 57 || i == 58 || i == 300) throw std::domain_error("errore " + std::to_string(i));
                    done[i] = 1;
                });
            } catch (const std::domain_error &e) { message = e.what(); }
        });
        FK_CHECK(message == "errore 57");
        for (int i = 0; i < 57; ++i) FK_CHECK(done[i] == 1);
        bool cancelled = false;
        try {
            detail::RangeTeam::run(1, threads, 1, [&](std::size_t, detail::RangeTeam *team, std::size_t owner) {
                detail::MappingWork{team, owner}.share(100, 1, [&](std::size_t i) { if (i == 9) throw OperationCancelled(); });
            });
        } catch (const OperationCancelled &) { cancelled = true; }
        FK_CHECK(cancelled);
    }
}

FK_TEST(IntervalOperationsKeepTheirBounds) {
    std::mt19937_64 rng(41);
    const double infinity = bounds::infinity, special[] = {0., -0., 1., -1., infinity, -infinity,
        std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::denorm_min(),
        -std::numeric_limits<double>::denorm_min(), std::numeric_limits<double>::max(),
        -std::numeric_limits<double>::max(), std::numeric_limits<double>::min(), .5, -2., 1e-200, 1e200};
    const auto draw = [&] {
        const auto kind = rng() % 4;
        if (kind == 0) return special[rng() % std::size(special)];
        if (kind == 1) {
            const std::uint64_t bits = rng();
            double value;
            std::memcpy(&value, &bits, sizeof(value));
            return value;
        }
        return std::ldexp(double(std::int64_t(rng())), int(rng() % 12) - 66);
    };
    const auto interval = [&] {
        I value(draw(), draw());
        if (rng() % 8 && value.lo > value.hi) std::swap(value.lo, value.hi);
        if (rng() % 6 == 0) value.hi = value.lo;
        return value;
    };
    int different = 0;
    for (int i = 0; i < 1000000; ++i) {
        const I a = interval(), b = interval();
        different += !same(a + b, referenceSum(a, b)) + !same(a - b, referenceDifference(a, b))
            + !same(a * b, referenceProduct(a, b)) + !same(a / b, referenceQuotient(a, b));
    }
    FK_CHECK(different == 0);
    // Elevazione: gli stessi pesi calcolati al volo, anche oltre la tabella.
    for (std::size_t degree : {3u, 11u, 20u, 40u}) {
        bounds::P values{I(1. / 3.), I(-2.7), I(.1, .2)};
        std::vector<I> expected(values.begin(), values.end());
        while (expected.size() <= degree) {
            const auto n = expected.size();
            expected.push_back(expected.back());
            for (std::size_t i = n - 1; i > 0; --i) {
                const I t = I(double(i)) / I(double(n));
                expected[i] = expected[i - 1] * t + expected[i] * (I(1) - t);
            }
        }
        const auto raised = bounds::elevated(values, degree);
        FK_CHECK(raised.size() == expected.size());
        for (std::size_t i = 0; i < raised.size(); ++i) FK_CHECK(same(raised[i], expected[i]));
    }
}

FK_TEST(IntervalPolynomialKeepsValues) {
    using bounds::P;
    for (std::size_t count : {0u, 1u, 12u, 13u, 60u}) {
        P a;
        for (std::size_t i = 0; i < count; ++i) a.push_back(I(double(i)));
        const auto intact = [&](const P &p) {
            bool ok = p.size() == count && p.empty() == !count;
            for (std::size_t i = 0; i < p.size(); ++i) ok = ok && p[i].lo == double(i);
            return ok;
        };
        P copy(a), wide(50, I(9.)), narrow{I(3.)};
        FK_CHECK(intact(a) && intact(copy));
        wide = a;
        narrow = a;
        FK_CHECK(intact(wide) && intact(narrow));
        P moved(std::move(copy));
        FK_CHECK(intact(moved) && copy.empty());
        P target(30, I(1.));
        target = std::move(moved);
        FK_CHECK(intact(target) && moved.empty());
        moved = target; // riusabile dopo lo spostamento
        target = static_cast<const P &>(target);
        FK_CHECK(intact(moved) && intact(target));
    }
}

FK_TEST(BernsteinRootsOfEveryDegree) {
    std::mt19937 rng(51);
    std::uniform_real_distribution<double> unit(0., 1.);
    for (int degree = 1; degree <= 9; ++degree)
        for (int trial = 0; trial < 60; ++trial) {
            // Prodotto di fattori lineari con radici note e separate.
            BernsteinPolynomial p({trial % 2 ? 1. : -1.});
            std::vector<double> expected;
            for (int k = 0; k < degree; ++k) {
                const double root = (k + .2 + .6 * unit(rng)) / degree;
                expected.push_back(root);
                p = p * BernsteinPolynomial({-root, 1. - root});
            }
            const auto roots = p.roots(1e-13);
            FK_CHECK(roots.size() == expected.size());
            for (std::size_t i = 0; i < std::min(roots.size(), expected.size()); ++i)
                FK_CHECK_NEAR(roots[i], expected[i], degree <= 6 ? 1e-9 : 1e-6);
        }
}

FK_TEST(SurfaceDecisionMatchesProjection) {
    std::mt19937 rng(61);
    std::uniform_real_distribution<double> unit(0., 1.), noise(-1., 1.);
    for (int shape = 0; shape < 6; ++shape) {
        const int nu = shape < 2 ? 4 : 14, nv = shape < 2 ? 5 : 22;
        const auto knots = [](int poles, bool crease) {
            std::vector<double> values(4, 0.);
            for (int i = 1; i < poles - 3; ++i) values.push_back(i);
            values.insert(values.end(), 4, poles - 3.);
            // Nodo triplo interno: una piega C0 al posto di due nodi semplici.
            if (crease) values[8] = values[9] = values[10];
            return values;
        };
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i < nu; ++i)
            for (int j = 0; j < nv; ++j) {
                poles.emplace_back(2. * i + .3 * noise(rng), 1.5 * j + .3 * noise(rng), std::sin(.7 * i) + std::cos(.5 * j) + .4 * noise(rng));
                if (shape % 2) weights.push_back(.3 + 2. * unit(rng));
            }
        const BSplineSurface surface(3, 3, knots(nu, false), knots(nv, shape >= 4), nu, nv, poles, weights);
        const Interval u = surface.uDomain(), v = surface.vDomain();
        int inside = 0, outside = 0;
        for (int k = 0; k < 250; ++k) {
            Vec3 p = surface.point(u.lo + unit(rng) * u.length(), v.lo + unit(rng) * v.length());
            const double offset = k % 5 == 0 ? 0. : std::pow(10., -8. + 9. * unit(rng));
            for (int axis = 0; axis < 3; ++axis) p[axis] += offset * noise(rng);
            const auto projection = projectPoint(surface, p);
            const double d = projection.distance;
            for (double limit : {1e-7, 1e-4, .05, 3., d, std::nextafter(d, 0.), d * (1. + 1e-13), d * (1. - 1e-13), .999 * d}) {
                SurfaceProjection found;
                const bool within = projectPointWithin(surface, p, limit, found);
                FK_CHECK(within == (d <= limit));
                if (within) FK_CHECK(found.u == projection.u && found.v == projection.v && found.distance == d);
                (within ? inside : outside)++;
                Vec2 hint(NAN, NAN), expected(NAN, NAN);
                const bool same = surfaceWithinTolerance(surface, p, limit, &hint);
                FK_CHECK(same == (surfaceDeviationAboveTolerance(surface, p, limit, &expected) == 0.));
                if (same) FK_CHECK(hint.x() == expected.x() && hint.y() == expected.y());
            }
        }
        FK_CHECK(inside > 200 && outside > 200);
    }
    // Superfici con proiezione in forma chiusa: stessa regola.
    const SphericalSurface sphere(Frame3(), 2.);
    SurfaceProjection found;
    FK_CHECK(projectPointWithin(sphere, Vec3(0, 0, 3.), 1.0000001, found) && !projectPointWithin(sphere, Vec3(0, 0, 3.), .99, found));
    FK_CHECK_THROWS(surfaceWithinTolerance(sphere, Vec3(NAN, 0, 0), 1e-7));
    FK_CHECK_THROWS(surfaceWithinTolerance(sphere, Vec3(), -1.));
}

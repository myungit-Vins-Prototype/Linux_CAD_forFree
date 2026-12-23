#include "fk_primitives.h"
#include "fk_pcurve_checks.h"
#include "fk_mass.h"
#include "fk_surface_bound_math.h"
#include "fk_surface_curve_bounds.h"
#include "fk_bspline.h"
#include "fk_bspline_surface.h"
#include "fk_cancel.h"
#include "fk_test.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <vector>

using namespace ForgeCad::Kernel;
namespace {
using detail::SurfaceCurveBoundStatus;
std::vector<double> cubicKnots(const std::vector<double> &breaks) {
    std::vector<double> knots(4, breaks.front());
    for (size_t i = 1; i + 1 < breaks.size(); ++i)
        knots.insert(knots.end(), 3, breaks[i]);
    knots.insert(knots.end(), 4, breaks.back());
    return knots;
}
std::vector<double> linearControls(const std::vector<double> &breaks) {
    std::vector<double> controls{breaks.front()};
    for (size_t i = 1; i < breaks.size(); ++i)
        for (int j = 1; j <= 3; ++j)
            controls.push_back(breaks[i - 1] + (breaks[i] - breaks[i - 1]) * j / 3.0);
    return controls;
}
std::shared_ptr<BSplineSurface> tensor(const std::vector<double> &u = {0, 1},
                                     const std::vector<double> &v = {0, 1}, bool bilinear = false,
                                     double weight = 0) {
    const auto us = linearControls(u), vs = linearControls(v);
    std::vector<Vec3> poles;
    for (double x : us) for (double y : vs) poles.emplace_back(x, y, bilinear ? x * y : 0);
    return std::make_shared<BSplineSurface>(3, 3, cubicKnots(u), cubicKnots(v), int(us.size()), int(vs.size()),
        poles, weight ? std::vector<double>(poles.size(), weight) : std::vector<double>{});
}
std::shared_ptr<BSplineCurve<2>> cubicUV(std::vector<Vec2> poles = {{0, 0}, {.125, .25}, {.75, .5}, {1, 1}},
                                      Interval domain = {0, 1}, double weight = 0) {
    return std::make_shared<BSplineCurve<2>>(3,
        std::vector<double>{domain.lo, domain.lo, domain.lo, domain.lo, domain.hi, domain.hi, domain.hi, domain.hi},
        poles, weight ? std::vector<double>(poles.size(), weight) : std::vector<double>{});
}
std::shared_ptr<BSplineCurve<3>> planarEdge(const BSplineCurve<2> &uv, double weight = 0) {
    std::vector<Vec3> poles;
    for (const auto &p : uv.poles()) poles.emplace_back(p.x(), p.y(), 0);
    return std::make_shared<BSplineCurve<3>>(3, uv.knots(), poles,
        weight ? std::vector<double>(poles.size(), weight) : std::vector<double>{});
}
void certified(const CurvePtr<3> &edge, const SurfacePtr &surface, const CurvePtr<2> &uv,
               Interval range = {0, 1}, double budget = 1e-8) {
    const auto result = detail::surfaceCurveResidualBound(edge, surface, uv, range, budget);
    FK_CHECK(result.status == SurfaceCurveBoundStatus::Certified);
    FK_CHECK(std::isfinite(result.upperBound) && result.upperBound >= 0 && result.upperBound <= budget);
}
void failed(const CurvePtr<3> &edge, const SurfacePtr &surface, const CurvePtr<2> &uv,
            Interval range = {0, 1}, double budget = 1e-8) {
    FK_CHECK(detail::surfaceCurveResidualBound(edge, surface, uv, range, budget).status == SurfaceCurveBoundStatus::Failed);
}
void unsupported(const CurvePtr<3> &edge, const SurfacePtr &surface, const CurvePtr<2> &uv) {
    FK_CHECK(detail::surfaceCurveResidualBound(edge, surface, uv, {0, 1}, 1e-8).status == SurfaceCurveBoundStatus::Unsupported);
}
std::shared_ptr<BSplineCurve<3>> diagonalEdge(const std::vector<double> &breaks = {0, 1}) {
    std::vector<Vec3> poles;
    for (double t : linearControls(breaks)) poles.emplace_back(t, t, 0);
    return std::make_shared<BSplineCurve<3>>(3, cubicKnots(breaks), poles);
}
std::shared_ptr<BSplineCurve<2>> diagonalUV() {
    return std::make_shared<BSplineCurve<2>>(1, std::vector<double>{0, 0, 1, 1}, std::vector<Vec2>{{0, 0}, {1, 1}});
}
std::shared_ptr<BSplineSurface> narrowCarrier(double a, double b, double amplitude, bool variesV = false) {
    const double u[]{0., .5 * a, a, .5 * (a + b), b, .5 * (b + 1.), 1.};
    std::vector<Vec3> poles;
    for (int i = 0; i < 7; ++i)
        for (double v : {0., .5, 1.})
            poles.emplace_back(u[i], v, i == 3 ? 2. * amplitude * (variesV ? v : 1.) : 0.);
    return std::make_shared<BSplineSurface>(2, 2,
        std::vector<double>{0., 0., 0., a, a, b, b, 1., 1., 1.},
        std::vector<double>{0., 0., 0., 1., 1., 1.}, 7, 3, std::move(poles));
}
}

FK_TEST(NonIsoResidualCubicUVOnOriginalTensorPlane) {
    auto uv = cubicUV();
    certified(planarEdge(*uv), tensor(), uv);
}
FK_TEST(NonIsoResidualHigherDegreeUVWithRationalEdge) {
    // Rational x = t/(2-t) and constant y=.25 for both original curves.
    const auto edge = std::make_shared<BSplineCurve<3>>(3, cubicKnots({0, 1}),
        std::vector<Vec3>{{0., .25, 0.}, {.2, .25, 0.}, {.5, .25, 0.}, {1., .25, 0.}},
        std::vector<double>{6., 5., 4., 3.});
    const auto support = tensor();
    for (int degree : {2, 4, 5, 6, 7}) {
        std::vector<double> knots(degree + 1, 0.);
        knots.insert(knots.end(), degree + 1, 1.);
        std::vector<Vec2> poles;
        std::vector<double> weights;
        for (int i = 0; i <= degree; ++i) {
            weights.push_back(2. * degree - i);
            poles.emplace_back(i / weights.back(), .25);
        }
        const auto uv = std::make_shared<BSplineCurve<2>>(degree, knots, poles, weights);
        if (degree == 7) {
            unsupported(edge, support, uv);
            continue;
        }
        certified(edge, support, uv);
        poles[1][1] += .0001;
        failed(edge, support, std::make_shared<BSplineCurve<2>>(degree, knots, poles, weights));
    }
}
FK_TEST(NonIsoResidualBilinearCarrierAndNativeLineUV) {
    auto uv = std::make_shared<Line<2>>(Vec2(0, 0), Vec2(1, 1));
    const auto d = uv->direction();
    auto edge = std::make_shared<BSplineCurve<3>>(3, cubicKnots({0, 1}),
        std::vector<Vec3>{{0, 0, 0}, {d.x()/3, d.y()/3, 0},
            {2*d.x()/3, 2*d.y()/3, d.x()*d.y()/3}, {d.x(), d.y(), d.x()*d.y()}});
    certified(edge, tensor({0, 1}, {0, 1}, true), uv);
}
FK_TEST(NonIsoResidualCommonPartitionAcrossEdgeUVAndCarrierKnots) {
    auto uv = std::make_shared<BSplineCurve<2>>(1, std::vector<double>{0, 0, .7, 1, 1},
        std::vector<Vec2>{{0, 0}, {.7, .7}, {1, 1}});
    auto edge = diagonalEdge({0, .3, 1});
    certified(edge, tensor({0, .5, 1}, {0, .5, 1}), uv, {.125, .875});
    certified(edge, tensor({0, .5, 1}, {0, .5, 1}), uv,
        {std::nextafter(.5, 0), std::nextafter(.5, 1)});
}
FK_TEST(NonIsoResidualNonUnitDomainSubrangeAndCorrelatedReversal) {
    auto uv = cubicUV({{-2, 7.5}, {-1, 8}, {2, 9}, {4, 10.5}}, {-2, 3});
    auto support = tensor({-3, 5}, {7, 11});
    certified(planarEdge(*uv), support, uv, {-1.75, 2.125});
    auto poles = uv->poles(); std::reverse(poles.begin(), poles.end());
    auto reversedUV = cubicUV(poles, {-2, 3});
    certified(planarEdge(*reversedUV), support, reversedUV, {-1.75, 2.125});
    failed(planarEdge(*uv), support, reversedUV, {-1.75, 2.125});
}
FK_TEST(NonIsoResidualConstantOriginalWeightsRemainPolynomial) {
    auto uv = cubicUV({{0, 0}, {.125, .25}, {.75, .5}, {1, 1}}, {0, 1}, 3);
    certified(planarEdge(*uv, .25), tensor({0, 1}, {0, 1}, false, 2), uv);
}
FK_TEST(NonIsoResidualHiddenEdgePeakIsNotAContinuousProof) {
    const std::vector<double> breaks{0, .201, .202, .203, 1};
    std::vector<Vec3> poles;
    for (size_t span = 0; span + 1 < breaks.size(); ++span)
        for (int j = span ? 1 : 0; j <= 3; ++j) {
            const double t = breaks[span] + (breaks[span + 1] - breaks[span]) * j / 3.0;
            const double z = span == 1 ? (j >= 2 ? 1 : 0) : span == 2 ? (j <= 1 ? 1 : 0) : 0;
            poles.emplace_back(t, t, z);
        }
    auto edge = std::make_shared<BSplineCurve<3>>(3, cubicKnots(breaks), poles);
    auto uv = diagonalUV();
    auto support = tensor();
    certified(diagonalEdge(), tensor(), uv);
    for (double t : {0., .25, .5, .75, 1.}) {
        const auto q = uv->point(t);
        FK_CHECK(norm(edge->point(t) - support->point(q.x(), q.y())) < 1e-12);
    }
    FK_CHECK(edge->point(.202).z() > .9);
    failed(edge, support, uv);
}
FK_TEST(NonIsoResidualHiddenCarrierCellPeakIsRejected) {
    const std::vector<double> breaks{0, .201, .202, .203, 1};
    const auto us = linearControls(breaks);
    std::vector<double> zs{0};
    for (size_t span = 0; span + 1 < breaks.size(); ++span)
        for (int j = 1; j <= 3; ++j)
            zs.push_back(span == 1 ? (j >= 2 ? 1 : 0) : span == 2 ? (j <= 1 ? 1 : 0) : 0);
    std::vector<Vec3> poles;
    for (size_t i = 0; i < us.size(); ++i)
        for (double v : {0., 1.0/3, 2.0/3, 1.}) poles.emplace_back(us[i], v, zs[i]);
    auto support = std::make_shared<BSplineSurface>(3, 3, cubicKnots(breaks), cubicKnots({0, 1}), int(us.size()), 4, poles);
    auto uv = diagonalUV();
    auto edge = diagonalEdge();
    certified(diagonalEdge(), tensor(), uv);
    for (double t : {0., .25, .5, .75, 1.}) {
        const auto q = uv->point(t);
        FK_CHECK(norm(edge->point(t) - support->point(q.x(), q.y())) < 1e-12);
    }
    const auto witness = uv->point(.202);
    FK_CHECK(norm(edge->point(.202) - support->point(witness.x(), witness.y())) > .9);
    failed(edge, support, uv);
}
FK_TEST(NonIsoResidualVeryNarrowCarrierCellWithAffineTrace) {
    constexpr double a = .375, width = 0x1p-36, b = a + width, budget = 1e-6;
    const auto good = narrowCarrier(a, b, 0x1p-24), bad = narrowCarrier(a, b, 4. * budget);
    for (bool reversed : {false, true}) {
        const double first = reversed ? 1. : 0., last = 1. - first;
        const auto uv = std::make_shared<BSplineCurve<2>>(1, std::vector<double>{0., 0., 1., 1.},
            std::vector<Vec2>{{first, first}, {last, last}});
        for (bool rational : {false, true}) {
            // X=t with W=1+t in the rational cubic case.
            const auto progression = rational ? std::array<double, 4>{0., .25, .6, 1.}
                                               : std::array<double, 4>{0., 1. / 3., 2. / 3., 1.};
            std::vector<Vec3> poles;
            for (double t : progression) {
                const double u = first + (last - first) * t;
                poles.emplace_back(u, u, 0.);
            }
            const auto edge = std::make_shared<BSplineCurve<3>>(3, cubicKnots({0., 1.}), std::move(poles),
                rational ? std::vector<double>{1., 4. / 3., 5. / 3., 2.} : std::vector<double>{});
            certified(edge, good, uv, {0., 1.}, budget);
            for (double t : {0., .25, .5, .75, 1.}) {
                const auto p = uv->point(t);
                FK_CHECK(distance(edge->point(t), bad->point(p.x(), p.y())) < budget);
            }
            const double center = a + .5 * width;
            FK_CHECK(bad->point(center, center).z() > budget);
            failed(edge, bad, uv, {0., 1.}, budget);
        }
    }
}
FK_TEST(NonIsoResidualNarrowCarrierCellWithCurvedTrace) {
    constexpr double a = .390625, width = 0x1p-36, b = a + width, budget = 1e-6;
    const auto support = narrowCarrier(a, b, 0x1p-24);
    const auto bad = narrowCarrier(a, b, 4. * budget);
    const auto badOnSecondVisit = narrowCarrier(a, b, 2. * budget, true);
    enum class Trace { Polynomial, DoubleCrossing, Rational };
    for (const auto trace : {Trace::Polynomial, Trace::DoubleCrossing, Trace::Rational}) {
        const bool doubleCrossing = trace == Trace::DoubleCrossing;
        for (bool reversed : {false, true}) {
            // u=t^2 or u=3t(1-t) when the weights are constant.
            std::vector<Vec2> poles{{0., 0.}, {doubleCrossing ? 1. : 0., 1. / 3.},
                {doubleCrossing ? 1. : 1. / 3., 2. / 3.}, {doubleCrossing ? 0. : 1., 1.}};
            auto weights = trace == Trace::Rational ? std::vector<double>{1., 2., 4., 8.}
                                                     : std::vector<double>{};
            if (reversed) {
                std::reverse(poles.begin(), poles.end());
                std::reverse(weights.begin(), weights.end());
            }
            std::vector<Vec3> edgePoles;
            for (const auto p : poles) edgePoles.emplace_back(p.x(), p.y(), 0.);
            const auto uv = std::make_shared<BSplineCurve<2>>(3, cubicKnots({0., 1.}), poles, weights);
            const auto edge = std::make_shared<BSplineCurve<3>>(3, cubicKnots({0., 1.}), edgePoles, weights);
            certified(edge, support, uv, {0., 1.}, budget);

            const auto incompatible = doubleCrossing ? badOnSecondVisit : bad;
            const auto residualAt = [&](double t) {
                const auto p = uv->point(reversed ? 1. - t : t);
                return distance(edge->point(reversed ? 1. - t : t), incompatible->point(p.x(), p.y()));
            };
            for (double t : {0., .25, .5, .75, 1.}) FK_CHECK(residualAt(t) < budget);
            const double center = a + .5 * width;
            if (doubleCrossing) {
                const double root = std::sqrt(1. - 4. * center / 3.);
                FK_CHECK(residualAt(.5 * (1. - root)) < budget);
                FK_CHECK(residualAt(.5 * (1. + root)) > budget);
            } else {
                FK_CHECK(incompatible->point(center, .5).z() > budget);
            }
            failed(edge, incompatible, uv, {0., 1.}, budget);
        }
    }
}
FK_TEST(NonIsoResidualUVLeavesDomainBetweenThreeMatchingSamples) {
    auto uv = cubicUV({{0, 0}, {13.0/3, 1.0/3}, {-10.0/3, 2.0/3}, {1, 1}});
    auto support = tensor();
    auto edge = planarEdge(*uv);
    for (double t : {0., .5, 1.}) FK_CHECK(uv->point(t).x() >= -1e-14 && uv->point(t).x() <= 1 + 1e-14);
    FK_CHECK(uv->point(.25).x() > 1.3);
    failed(edge, support, uv);
}
FK_TEST(NonIsoResidualInvalidInputsFailClosed) {
    auto uv = cubicUV(); auto edge = planarEdge(*uv); auto support = tensor();
    const double nan = std::numeric_limits<double>::quiet_NaN(), inf = std::numeric_limits<double>::infinity();
    failed({}, support, uv); failed(edge, {}, uv); failed(edge, support, {});
    for (double budget : {0., -1., nan, inf}) failed(edge, support, uv, {0, 1}, budget);
    for (Interval range : {Interval{0, 0}, Interval{1, 0}, Interval{nan, 1}, Interval{0, inf}, Interval{-.01, 1}, Interval{0, 1.01}})
        failed(edge, support, uv, range);
}
FK_TEST(NonIsoResidualCurveAndCarrierGapsFailValidTrimsCertify) {
    auto uv = cubicUV(); auto edge = planarEdge(*uv); auto support = tensor();
    failed(std::make_shared<BSplineCurve<3>>(3, edge->knots(), edge->poles(), std::vector<double>{1, .25, 1, 1}), support, uv);
    failed(edge, support, std::make_shared<BSplineCurve<2>>(3, uv->knots(), uv->poles(), std::vector<double>{1, .25, 1, 1}));
    std::vector<double> weights(16, 1); weights[5] = .25;
    std::vector<Vec3> surfacePoles;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) surfacePoles.push_back(support->pole(i, j));
    failed(edge, std::make_shared<BSplineSurface>(3, 3, cubicKnots({0, 1}), cubicKnots({0, 1}), 4, 4,
        surfacePoles, weights), uv);
    certified(std::make_shared<TrimmedCurve<3>>(edge, 0, 1), support, uv, {0, 1});
    certified(edge, support, std::make_shared<TrimmedCurve<2>>(uv, 0, 1), {0, 1});
    certified(edge, std::make_shared<BSplineSurface>(support, Transform3()), uv, {0, 1});
    unsupported(edge, std::make_shared<Plane>(Frame3()), uv);
}
FK_TEST(NonIsoResidualCancellationPropagates) {
    auto uv = cubicUV(); auto edge = planarEdge(*uv); auto support = tensor();
    auto token = std::make_shared<std::atomic<bool>>(true); CancellationScope scope(token);
    bool cancelled = false;
    try { (void)detail::surfaceCurveResidualBound(edge, support, uv, {0, 1}, 1e-8); }
    catch (const OperationCancelled &) { cancelled = true; }
    FK_CHECK(cancelled);
}

FK_TEST(NonIsoResidualFixedInputResourceLimitFailsClosed) {
    // A valid polynomial input beyond the declared fixed 100000-control guard.
    std::vector<double> breaks;
    for (int i = 0; i <= 33334; ++i) breaks.push_back(double(i) / 33334);
    auto edge = diagonalEdge(breaks);
    FK_CHECK(edge->poleCount() > 100000);
    failed(edge, tensor(), diagonalUV());
}

FK_TEST(NonIsoResidualUnclampedOriginalCubicKnots) {
    auto uv = std::make_shared<BSplineCurve<2>>(3,
        std::vector<double>{-3, -2, -1, 0, .375, .75, 1, 2, 3, 4},
        std::vector<Vec2>{{.1, .2}, {.2, .1}, {.3, .4}, {.5, .7}, {.7, .6}, {.9, .8}});
    certified(planarEdge(*uv), tensor(), uv, {0, 1});
}

FK_TEST(SplineOverlapPolynomialAcrossTargetSpans) {
    // The target changes direction at q=1/8, where q(t)=t^3 meets
    // the interior knot t=1/2 in the source.
    const auto knots = cubicKnots({0., .5, 1.});
    const std::vector<Vec2> poles{{0, 0}, {0, 0}, {0, 0}, {1, 2}, {1, 3}, {1, 5}, {1, 9}};
    const BSplineCurve<2> source(3, knots, poles);
    const detail::PolynomialSplineOverlapMap map{{0., 0., 0., 1.}};
    constexpr double tolerance = 1e-8;
    for (bool reversed : {false, true}) {
        const BSplineCurve<2> target(1,
            reversed ? std::vector<double>{2., 2., 9., 10., 10.} : std::vector<double>{2., 2., 3., 10., 10.},
            reversed ? std::vector<Vec2>{{1, 9}, {1, 2}, {0, 0}} : std::vector<Vec2>{{0, 0}, {1, 2}, {1, 9}});
        const double b0 = reversed ? 10. : 2., b1 = reversed ? 2. : 10.;
        FK_CHECK(detail::splineOverlapBound(source, 0., 1., target, b0, b1, tolerance, tolerance, map));
        auto perturbed = poles;
        perturbed[5] = {1.001, 5};
        const BSplineCurve<2> different(3, knots, perturbed);
        FK_CHECK(!detail::splineOverlapBound(different, 0., 1., target, b0, b1, tolerance, tolerance, map));
    }
}

FK_TEST(SplineOverlapPolynomialWithDifferentBernsteinDegrees) {
    const BSplineCurve<2> target(1, {0., 0., 1., 1.}, {{0., 0.}, {1., 2.}});
    constexpr int sourceDegree = 20;
    constexpr double tolerance = 1.e-8;
    std::vector<double> knots(2 * (sourceDegree + 1), 1.);
    std::fill_n(knots.begin(), sourceDegree + 1, 0.);
    // Degree elevation of A(t)=(t^19,2t^19) to degree 20 gives
    // different Bernstein degrees for the two polynomial operands.
    std::vector<Vec2> poles(sourceDegree + 1);
    poles[19] = {.05, .1};
    poles[20] = {1., 2.};
    const BSplineCurve<2> source(sourceDegree, knots, poles);
    detail::PolynomialSplineOverlapMap map{std::vector<double>(20, 0.)};
    map.bernstein.back() = 1.;
    FK_CHECK(detail::splineOverlapBound(source, 0., 1., target, 0., 1., tolerance, tolerance, map));
    poles[10][1] += .01;
    const BSplineCurve<2> perturbed(sourceDegree, knots, poles);
    FK_CHECK(!detail::splineOverlapBound(perturbed, 0., 1., target, 0., 1., tolerance, tolerance, map));
    // Both operands now have degree 20, with no denominator products.
    poles[10] = poles[19] = {};
    map.bernstein.insert(map.bernstein.begin(), 0.);
    const BSplineCurve<2> overDegree(sourceDegree, knots, poles);
    FK_CHECK(detail::splineOverlapBound(overDegree, 0., 1., target, 0., 1., tolerance, tolerance, map));
}

FK_TEST(SplineOverlapRationalAtAndBeyondDegree78) {
    // The rational target is an elevated linear NURBS. With q(t)=t^26
    // the target representation has degree 52 and the residual degree 78.
    const BSplineCurve<2> target(2, {0., 0., 0., 1., 1., 1.},
        {{0., 0.}, {2./3., 4./3.}, {1., 2.}}, {1., 1.5, 2.});
    constexpr int degree = 26;
    constexpr double tolerance = 1.e-8;
    std::vector<double> knots(2 * (degree + 1), 1.);
    std::fill_n(knots.begin(), degree + 1, 0.);
    std::vector<Vec2> poles(degree + 1);
    poles.back() = {1., 2.};
    std::vector<double> weights(degree + 1, 1.);
    weights.back() = 2.;
    const BSplineCurve<2> source(degree, knots, poles, weights);
    detail::PolynomialSplineOverlapMap map{std::vector<double>(degree + 1, 0.)};
    map.bernstein.back() = 1.;
    FK_CHECK(detail::splineOverlapBound(source, 0., 1., target, 0., 1., tolerance, tolerance, map));
    poles[degree - 1][1] = .001;
    const BSplineCurve<2> different(degree, knots, poles, weights);
    FK_CHECK(!detail::splineOverlapBound(different, 0., 1., target, 0., 1., tolerance, tolerance, map));
    // The same map elevated one degree requires a residual of degree 80.
    map.bernstein.insert(map.bernstein.end() - 1, 1. / (degree + 1));
    FK_CHECK(detail::splineOverlapBound(source, 0., 1., target, 0., 1., tolerance, tolerance, map));
}

FK_TEST(SplineOverlapRationalAtWideCompositionLimit) {
    // The homogeneous target is (2*q, 2*q^2, 1+q^2), with q=t^15.
    // Degree elevation gives a source of degree 33 and target of degree 9.
    // The residual at these degrees is 33 + 9*15 = 168.
    constexpr int mapDegree = 15;
    constexpr double tolerance = 1.e-8;
    const auto curve = [](int degree, int exponent, bool reversed, double displacement = 0.) {
        const auto monomial = [](int degree, int index, int power) {
            if (index < power) return 0.;
            double coefficient = 1.;
            for (int j = 0; j < power; ++j) coefficient *= double(index - j) / (degree - j);
            return coefficient;
        };
        std::vector<double> knots(2 * (degree + 1), 1.);
        std::fill_n(knots.begin(), degree + 1, 0.);
        std::vector<Vec2> poles;
        std::vector<double> weights;
        for (int i = 0; i <= degree; ++i) {
            const int index = reversed ? degree - i : i;
            const double q = monomial(degree, index, exponent);
            const double qSquared = monomial(degree, index, 2 * exponent);
            const double weight = 1. + qSquared;
            poles.emplace_back(2. * q / weight, 2. * qSquared / weight);
            weights.push_back(weight);
        }
        poles[degree / 2][1] += displacement;
        return BSplineCurve<2>(degree, knots, poles, weights);
    };
    const auto source = curve(33, mapDegree, false);
    const auto perturbed = curve(33, mapDegree, false, .001);
    FK_CHECK(distance(source.point(.5), perturbed.point(.5)) > tolerance);
    detail::PolynomialSplineOverlapMap map{std::vector<double>(mapDegree + 1, 0.)};
    map.bernstein.back() = 1.;
    for (bool reversed : {false, true}) {
        const auto target = curve(9, 1, reversed);
        const auto overLimit = curve(10, 1, reversed);
        const double b0 = reversed ? 1. : 0., b1 = reversed ? 0. : 1.;
        FK_CHECK(detail::splineOverlapBound(source, 0., 1., target, b0, b1, tolerance, tolerance, map));
        FK_CHECK(!detail::splineOverlapBound(perturbed, 0., 1., target, b0, b1, tolerance, tolerance, map));
        FK_CHECK(!detail::splineOverlapBound(source, 0., 1., overLimit, b0, b1, tolerance, tolerance, map));
    }
    // Equal degree-168 limits do not imply equal work. The higher target
    // degree requires many more operations in the Cox basis construction.
    const detail::PolynomialSplineOverlapMap shorterMap{{0., 0., 0., 0., 1.}};
    const auto otherSource = curve(36, 4, false);
    const auto lowWorkTarget = curve(2, 1, false);
    const auto highWorkTarget = curve(33, 1, false);
    FK_CHECK(detail::splineOverlapBound(otherSource, 0., 1., lowWorkTarget, 0., 1., tolerance, tolerance, shorterMap));
    FK_CHECK(!detail::splineOverlapBound(otherSource, 0., 1., highWorkTarget, 0., 1., tolerance, tolerance, shorterMap));
}

FK_TEST(SplineOverlapPolynomialAcrossManyTargetSpans) {
    // q(t)=t² maps the dyadic source cuts to exactly representable target
    // knots. The slope alternates, so each pair of adjoining spans matters.
    constexpr int fineSpans = 1024;
    constexpr int spanCount = 4096 + fineSpans / 2;
    constexpr double tolerance = 1e-8;
    const detail::PolynomialSplineOverlapMap map{{0., 0., 1.}};
    std::vector<double> sourceKnots(3, 0.), targetKnots(2, 0.);
    std::vector<Vec2> sourcePoles{{0., 0.}}, targetPoles{{0., 0.}};
    const auto cut = [](int i) { return i <= fineSpans ? i / 8192. : (i - fineSpans / 2) / 4096.; };
    for (int i = 0; i < spanCount; ++i) {
        const double a = cut(i), b = cut(i + 1);
        const double y = targetPoles.back().y();
        const double slope = i % 2 == 0 ? 1. : 2.;
        sourcePoles.emplace_back(a * b, y + slope * (a * b - a * a));
        sourcePoles.emplace_back(b * b, y + slope * (b * b - a * a));
        targetPoles.push_back(sourcePoles.back());
        sourceKnots.insert(sourceKnots.end(), 2, b);
        targetKnots.push_back(b * b);
    }
    sourceKnots.push_back(1.);
    targetKnots.push_back(1.);
    const BSplineCurve<2> source(2, sourceKnots, sourcePoles);
    for (bool reverse : {false, true}) {
        if (reverse) {
            std::reverse(targetKnots.begin(), targetKnots.end());
            for (double &knot : targetKnots) knot = 1. - knot;
            std::reverse(targetPoles.begin(), targetPoles.end());
        }
        const BSplineCurve<2> target(1, targetKnots, targetPoles);
        const double b0 = reverse ? 1. : 0., b1 = reverse ? 0. : 1.;
        FK_CHECK(detail::splineOverlapBound(source, 0., 1., target, b0, b1, tolerance, tolerance, map));
        auto displaced = sourcePoles;
        displaced[2 * spanCount - 1][1] += .001;
        const BSplineCurve<2> different(2, sourceKnots, displaced);
        FK_CHECK(!detail::splineOverlapBound(different, 0., 1., target, b0, b1, tolerance, tolerance, map));
    }
}

FK_TEST(SplineOverlapPolynomialAcrossCurvedTargetSpans) {
    // The target is quadratic on each cell. Its curvature alternates,
    // and q=t² gives a quartic source with corresponding dyadic knots.
    constexpr int fineSpans = 1304;
    constexpr int spanCount = 2048 + fineSpans / 2;
    constexpr double tolerance = 1e-8;
    const detail::PolynomialSplineOverlapMap map{{0., 0., 1.}};
    const auto cut = [](int i) { return i <= fineSpans ? i / 4096. : (i - fineSpans / 2) / 2048.; };
    std::vector<double> sourceKnots(5, 0.), targetKnots(3, 0.);
    std::vector<Vec2> sourcePoles{{0., 0.}}, targetPoles{{0., 0.}};
    for (int i = 0; i < spanCount; ++i) {
        const double a = cut(i), b = cut(i + 1);
        const double aa = a * a, ab = a * b, bb = b * b;
        const double bend = i % 2 == 0 ? -128. : 128.;
        const double middle = (aa + bb) / 2.;
        // y(q) = q + bend * (q-aa) * (bb-q).
        targetPoles.emplace_back(middle, middle + bend * (bb - aa) * (bb - aa) / 2.);
        targetPoles.emplace_back(bb, bb);
        // Interior Bernstein coefficients of t² (elevated to degree 4) and t⁴.
        const double square[] = {(aa + ab) / 2., (aa + 4. * ab + bb) / 6., (ab + bb) / 2.};
        const double fourth[] = {aa * ab, aa * bb, ab * bb};
        for (int j = 0; j < 3; ++j)
            sourcePoles.emplace_back(square[j], square[j] + bend * ((aa + bb) * square[j] - fourth[j] - aa * bb));
        sourcePoles.emplace_back(bb, bb);
        sourceKnots.insert(sourceKnots.end(), 4, b);
        targetKnots.insert(targetKnots.end(), 2, bb);
    }
    sourceKnots.push_back(1.);
    targetKnots.push_back(1.);
    const BSplineCurve<2> source(4, sourceKnots, sourcePoles);
    sourcePoles[4 * spanCount - 1][1] += .001;
    const BSplineCurve<2> different(4, sourceKnots, sourcePoles);
    for (bool reverse : {false, true}) {
        if (reverse) {
            std::reverse(targetKnots.begin(), targetKnots.end());
            for (double &knot : targetKnots) knot = 1. - knot;
            std::reverse(targetPoles.begin(), targetPoles.end());
        }
        const BSplineCurve<2> target(2, targetKnots, targetPoles);
        const double b0 = reverse ? 1. : 0., b1 = reverse ? 0. : 1.;
        FK_CHECK(detail::splineOverlapBound(source, 0., 1., target, b0, b1, tolerance, tolerance, map));
        FK_CHECK(!detail::splineOverlapBound(different, 0., 1., target, b0, b1, tolerance, tolerance, map));
    }
}

FK_TEST(SplineOverlapPolynomialAcrossUnpairedTargetKnots) {
    // The source and target have equal span counts, but the middle
    // source knot maps to 1/4 while the target knot is at 3/8.
    const BSplineCurve<2> source(2, {0., 0., 0., .5, .5, 1., 1., 1.},
        {{0., 0.}, {0., 0.}, {.25, .5}, {.5, 1.}, {1., 2.}});
    const BSplineCurve<2> target(1, {0., 0., .375, 1., 1.},
        {{0., 0.}, {.375, .75}, {1., 2.}});
    const detail::PolynomialSplineOverlapMap map{{0., 0., 1.}};
    constexpr double tolerance = 1e-8;
    FK_CHECK(detail::splineOverlapBound(source, 0., 1., target, 0., 1., tolerance, tolerance, map));
}

FK_TEST(BernsteinOutwardAdjacentDouble) {
    using Limits = std::numeric_limits<double>;
    for (double value : {0., -0., Limits::denorm_min(), -Limits::denorm_min(), Limits::min(), -Limits::min(),
                         .25, -.25, Limits::max(), -Limits::max()}) {
        const auto interval = detail::surface_bounds::outward(value, value);
        const double lo = std::nextafter(value, -Limits::infinity()), hi = std::nextafter(value, Limits::infinity());
        FK_CHECK(interval.lo == lo && std::signbit(interval.lo) == std::signbit(lo));
        FK_CHECK(interval.hi == hi && std::signbit(interval.hi) == std::signbit(hi));
    }
}

FK_TEST(BernsteinShellCertificatesFollowLiveGeometry) {
    Body box = makeBox(Frame3(), 1., 1., 1.);
    detail::AssemblyGaps gaps;
    detail::RebuildScope scope(gaps, 1);
    for (auto id : box.faces()) {
        auto &face = box.face(id);
        const auto *plane = dynamic_cast<const Plane *>(face.surface.get());
        if (!plane || plane->frame().zDir().z() != 1.) continue;
        face.surface = std::make_shared<BSplineSurface>(tensor(), Transform3::translation({0., 0., 1.}));
        const auto fins = box.loopFins(face.loops.front());
        for (auto fid : fins) {
            auto &fin = box.fin(fid);
            auto &edge = box.edge(fin.edge);
            std::vector<Vec2> uv;
            for (int i = 0; i <= 3; ++i) {
                const auto p = edge.curve->point(edge.range.lo + edge.range.length() * i / 3.);
                uv.emplace_back(p.x(), p.y());
            }
            const auto trim = cubicUV(uv, edge.range);
            fin.pcurve = trim;
            fin.pcurveTolerance = 3e-8;
            std::vector<Vec3> xyz;
            for (const Vec2 &p : uv) xyz.emplace_back(p.x(), p.y(), 1.);
            edge.curve = std::make_shared<BSplineCurve<3>>(3, trim->knots(), xyz);
        }
        const auto measure = [&](double budget) {
            FK_CHECK_NEAR(detail::shellSignedVolume(box, box.shells().front(), budget), 1., 1e-10);
        };
        measure(1e-6);
        FK_CHECK(gaps.trimBounds.size() == fins.size());
        const auto &fin = box.fin(fins.front());
        auto &edge = box.edge(fin.edge);
        const auto &entry = gaps.trimBounds.at(fin.pcurve.get());
        FK_CHECK(entry.edge.lock() == edge.curve && entry.gap <= 1e-6);
        // Il controllo non deve trattenere una geometria scartata. A
        // parità di intervallo e di UV occorre certificare la nuova curva.
        edge.curve = std::make_shared<BSplineCurve<3>>(static_cast<const BSplineCurve<3> &>(*edge.curve));
        FK_CHECK(entry.edge.expired());
        measure(1e-5);
        FK_CHECK(entry.edge.lock() == edge.curve && entry.gap <= 1e-5);
        return;
    }
    FK_CHECK(false);
}

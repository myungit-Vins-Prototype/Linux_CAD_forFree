#include "fk_surface_curve_bounds.h"
#include "fk_sheet_join_validation.h"
#include "fk_bspline.h"
#include "fk_bspline_surface.h"
#include "fk_body_io.h"
#include "fk_cancel.h"
#include "fk_test.h"
#include "fk_predicates.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <vector>

using namespace ForgeCad::Kernel;
namespace {
using detail::SurfaceCurveBoundStatus;
constexpr double cap = 8e-8;
const std::vector<double> cubicKnots{0, 0, 0, 0, 1, 1, 1, 1};
const std::vector<double> peakWeights{1, 1, 1e8, 1e8};
std::vector<double> knots(int degree, Interval domain = {0, 1}) {
    std::vector<double> result(degree + 1, domain.lo);
    result.insert(result.end(), degree + 1, domain.hi);
    return result;
}
// Degree elevation of the fixture's homogeneous Bernstein controls, before
// conversion back to original Euclidean IEEE controls. No production extractor.
std::shared_ptr<BSplineCurve<3>> cubicEdge(std::vector<Vec3> poles, std::vector<double> weights,
    Interval domain = {0, 1}, Transform3 pose = Transform3()) {
    for (size_t i = 0; i < poles.size(); ++i) poles[i] *= weights[i];
    while (poles.size() < 4) {
        std::vector<Vec3> elevated(poles.size() + 1);
        std::vector<double> w(weights.size() + 1);
        elevated.front() = poles.front(); elevated.back() = poles.back();
        w.front() = weights.front(); w.back() = weights.back();
        for (size_t i = 1; i < poles.size(); ++i) {
            const double a = double(i) / poles.size();
            elevated[i] = a * poles[i - 1] + (1 - a) * poles[i];
            w[i] = a * weights[i - 1] + (1 - a) * weights[i];
        }
        poles = std::move(elevated); weights = std::move(w);
    }
    for (size_t i = 0; i < poles.size(); ++i) poles[i] = pose.applyToPoint(poles[i] / weights[i]);
    return std::make_shared<BSplineCurve<3>>(3, knots(3, domain), poles, weights);
}
std::shared_ptr<BSplineCurve<3>> embedded(const BSplineCurve<2> &q, Transform3 pose = Transform3()) {
    std::vector<Vec3> poles; std::vector<double> weights;
    for (int i = 0; i < q.poleCount(); ++i) {
        poles.emplace_back(q.poles()[i].x(), q.poles()[i].y(), 0);
        weights.push_back(q.weight(i));
    }
    return cubicEdge(poles, weights, q.domain(), pose);
}
std::shared_ptr<BSplineSurface> carrier(bool nonlinear = false, bool rational = false,
    bool split = false, int degreeV = 2, double weightGauge = 1) {
    const std::vector<double> ku = split ? std::vector<double>{0, 0, 0, .5, .5, 1, 1, 1} : knots(2);
    const int nu = split ? 5 : 3;
    const double x[]{0, 1. / 3, 1}, w[]{2, 1.5, 1};
    std::vector<Vec3> poles; std::vector<double> weights;
    for (int i = 0; i < nu; ++i) for (int j = 0; j <= degreeV; ++j) {
        poles.emplace_back(rational ? x[i] : double(i) / (nu - 1), double(j) / degreeV,
            nonlinear && i == 2 ? 1 : 0);
        weights.push_back(weightGauge * (rational ? w[i] : 1));
    }
    return std::make_shared<BSplineSurface>(2, degreeV, ku, knots(degreeV), nu, degreeV + 1, poles, weights);
}
std::shared_ptr<BSplineCurve<2>> cubicUV(bool reverse = false, Interval domain = {0, 1}) {
    std::vector<Vec2> poles{{0, .1}, {.2, .6}, {.8, .3}, {1, .9}};
    std::vector<double> weights{1, 2, 1, 4};
    if (reverse) { std::reverse(poles.begin(), poles.end()); std::reverse(weights.begin(), weights.end()); }
    return std::make_shared<BSplineCurve<2>>(3, knots(3, domain), poles, weights);
}
std::shared_ptr<BSplineCurve<2>> peakUV(bool peak) {
    return std::make_shared<BSplineCurve<2>>(3, cubicKnots,
        std::vector<Vec2>{{0, 0}, {1. / 3, peak ? .01 : 0}, {2. / 3, 0}, {1, 0}}, peakWeights);
}
void expect(const CurvePtr<3> &e, const SurfacePtr &s, const CurvePtr<2> &q,
    SurfaceCurveBoundStatus status, Interval range = {0, 1}) {
    const auto result = detail::surfaceCurveResidualBound(e, s, q, range, cap);
    FK_CHECK(result.status == status);
    if (status == SurfaceCurveBoundStatus::Certified)
        FK_CHECK(std::isfinite(result.upperBound) && result.upperBound >= 0 && result.upperBound <= cap);
}
Body sheet(bool peak) {
    const std::vector<Vec3> points{{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}};
    const auto bottom = embedded(*peakUV(false));
    const std::vector<Body::BuildEdge> edges{{0, 1, bottom, {0, 1}, cap},
        {1, 2, std::make_shared<Line<3>>(points[1], Vec3(0, 1, 0)), {0, 1}, cap},
        {3, 2, std::make_shared<Line<3>>(points[3], Vec3(1, 0, 0)), {0, 1}, cap},
        {0, 3, std::make_shared<Line<3>>(points[0], Vec3(0, 1, 0)), {0, 1}, cap}};
    Body::BuildFace face; face.surface = carrier();
    face.loops = {{{0, true, peakUV(peak), 3e-10},
                   {1, true, std::make_shared<Line<2>>(Vec2(1, 0), Vec2(0, 1)), 0},
                   {2, false, std::make_shared<Line<2>>(Vec2(0, 1), Vec2(1, 0)), 0},
                   {3, false, std::make_shared<Line<2>>(Vec2(0, 0), Vec2(0, 1)), 0}}};
    return Body::buildSheet(points, edges, {face});
}
}

FK_TEST(RationalPCurveLinearAndCubicMatchOriginalParameter) {
    const auto linear = std::make_shared<BSplineCurve<2>>(1, knots(1),
        std::vector<Vec2>{{.1, .2}, {.9, .8}}, std::vector<double>{1, 4});
    const auto cubic = cubicUV();
    for (const auto &q : {linear, cubic}) {
        const auto polynomial = std::make_shared<BSplineCurve<2>>(q->degree(), q->knots(), q->poles());
        FK_CHECK(norm(q->point(.5) - polynomial->point(.5)) > .01);
        expect(embedded(*q), carrier(), q, SurfaceCurveBoundStatus::Certified);
    }
}

FK_TEST(RationalPCurvePolynomialCarrierNeedsDenominatorPower) {
    const auto q = std::make_shared<BSplineCurve<2>>(1, knots(1),
        std::vector<Vec2>{{0, .25}, {1, .25}}, std::vector<double>{2, 1});
    // Q_u=t/(2-t); E=(Q_u,.25,Q_u^2) has degree-two homogeneous controls.
    expect(cubicEdge({{0, .25, 0}, {.5, .25, 0}, {1, .25, 1}}, {4, 2, 1}),
        carrier(true), q, SurfaceCurveBoundStatus::Certified);
    const auto reciprocal = std::make_shared<BSplineCurve<2>>(1, knots(1),
        std::vector<Vec2>{{.5, 0}, {1, 0}}, std::vector<double>{2, 1});
    expect(embedded(*reciprocal), carrier(), reciprocal, SurfaceCurveBoundStatus::Certified);
    // Here U=1,D=2-t. The homogeneous tensor numerator is D^3, while
    // the denominator is D^4 even though the ORIGINAL carrier is polynomial.
    // Omitting that denominator could incorrectly certify this wrong E=D^3.
    const auto wrong = std::make_shared<BSplineCurve<3>>(3, cubicKnots,
        std::vector<Vec3>{{8, 0, 0}, {4, 0, 0}, {2, 0, 0}, {1, 0, 0}});
    FK_CHECK(norm(wrong->point(0) - Vec3(reciprocal->point(0).x(), 0, 0)) > 7);
    expect(wrong, carrier(), reciprocal, SurfaceCurveBoundStatus::Failed);
}

FK_TEST(RationalPCurveRationalCarrierAndPlacementKeepAllDenominators) {
    const auto pose = Transform3::translation(Vec3(2, -3, 4)) * Transform3::scaling(Vec3(), -1.25);
    for (int power : {-100, 0, 100}) {
        const double gauge = std::ldexp(1., power);
        const auto q = std::make_shared<BSplineCurve<2>>(1, knots(1),
            std::vector<Vec2>{{0, .25}, {1, .25}}, std::vector<double>{2 * gauge, gauge});
        // S_u=u/(2-u) and Q_u=t/(2-t), hence E_x=t/(4-3t).
        expect(cubicEdge({{0, .25, 0}, {1, .25, 0}}, {4, 1}, {0, 1}, pose),
            std::make_shared<BSplineSurface>(carrier(false, true, false, 3, 1 / gauge), pose), q,
            SurfaceCurveBoundStatus::Certified);
    }
}

FK_TEST(RationalPCurveTrimReverseAndCarrierCellCrossings) {
    const auto q = cubicUV(false, {-2, 3}), reverse = cubicUV(true, {-2, 3});
    expect(embedded(*q), carrier(false, false, true), q, SurfaceCurveBoundStatus::Certified, {-2, 3});
    expect(embedded(*reverse), carrier(false, false, true), reverse, SurfaceCurveBoundStatus::Certified, {-1.75, 2.125});
    expect(embedded(*q), carrier(false, false, true), reverse, SurfaceCurveBoundStatus::Failed, {-1.75, 2.125});
}

FK_TEST(RationalPCurveHiddenPeakIsNotAContinuousSampleProof) {
    const auto s = carrier(); const auto flat = peakUV(false), peak = peakUV(true);
    const auto e = embedded(*flat);
    expect(e, s, flat, SurfaceCurveBoundStatus::Certified);
    // The grid documents aliasing only; rejection is the production bound.
    for (int i = 0; i <= 32; ++i) {
        const double t = i / 32.; const auto p = peak->point(t);
        FK_CHECK(norm(e->point(t) - s->point(p.x(), p.y())) < cap);
    }
    const double t = 1 / std::sqrt(3e8); const auto p = peak->point(t);
    FK_CHECK(norm(e->point(t) - s->point(p.x(), p.y())) > 10 * cap);
    expect(e, s, peak, SurfaceCurveBoundStatus::Failed);
}

FK_TEST(RationalPCurveProjectiveReparameterizationWithLargeWeightRange) {
    const std::vector<Vec2> poles{{.0625, .125}, {.25, .25}, {.625, .625}, {.9375, .875}};
    const std::vector<double> originalWeights{1., 1., 1., 2.};
    const BSplineCurve<2> original(3, cubicKnots, poles, originalWeights);
    constexpr int shift = 40;
    const double r = std::ldexp(1., shift);
    auto weights = originalWeights;
    // Multiplying the i-th weight by r^i maps t to r*t/(1-t+r*t).
    for (int i = 0; i <= 3; ++i) weights[i] = std::ldexp(weights[i], shift * i);
    const auto q = std::make_shared<BSplineCurve<2>>(3, cubicKnots, poles, weights);
    for (double t : {0., .25 / r, 1. / r, 4. / r, .25, .75, 1.})
        FK_CHECK(norm(q->point(t) - original.point(r * t / (1. - t + r * t))) < 1e-13);

    const auto e = embedded(*q);
    const auto s = carrier(false, false, true, 3);
    expect(e, s, q, SurfaceCurveBoundStatus::Certified);

    auto perturbedPoles = poles;
    perturbedPoles[1][1] += .01;
    const auto bad = std::make_shared<BSplineCurve<2>>(3, cubicKnots, perturbedPoles, weights);
    const auto residual = [&](double t) {
        const auto uv = bad->point(t);
        return norm(e->point(t) - s->point(uv.x(), uv.y()));
    };
    for (double t : {0., .25, .5, .75, 1.}) FK_CHECK(residual(t) < cap);
    FK_CHECK(residual(1. / r) > 10 * cap);
    expect(e, s, bad, SurfaceCurveBoundStatus::Failed);
}

FK_TEST(RationalPCurveDifferentCarrierSpansNearEitherEndpoint) {
    constexpr double seam = .125, start = .0625;
    const auto support = [](double amplitude) {
        const std::vector<double> uKnots{0., 0., 0., seam, seam, 1., 1., 1.};
        // z=A*(seam-u)*(u-start) on the first span, and z=0 on the second.
        const double z[]{-amplitude * seam * start, .5 * amplitude * seam * (seam - start), 0., 0., 0.};
        const double u[]{0., .5 * seam, seam, .5 * (seam + 1.), 1.};
        std::vector<Vec3> poles;
        for (int i = 0; i < 5; ++i)
            for (double v : {0., .5, 1.}) poles.emplace_back(u[i], v, z[i]);
        return std::make_shared<BSplineSurface>(2, 2, uKnots, knots(2), 5, 3, poles);
    };
    constexpr double amplitude = 0x1p-15;
    FK_CHECK(amplitude * (seam - start) * (seam - start) / 4. < .5 * cap);
    const auto valid = support(amplitude), bad = support(8. * amplitude);
    constexpr double near = 0x1p-44;
    std::vector<Vec2> poles{{start, .125}, {.25, .25}, {.625, .625}, {.9375, .875}};
    std::vector<double> weights{1., 0x1p40, 0x1p80, 0x1p121};
    for (bool reversed : {false, true}) {
        if (reversed) {
            std::reverse(poles.begin(), poles.end());
            std::reverse(weights.begin(), weights.end());
        }
        const auto q = std::make_shared<BSplineCurve<2>>(3, cubicKnots, poles, weights);
        const auto e = embedded(*q);
        expect(e, valid, q, SurfaceCurveBoundStatus::Certified);

        const auto residual = [&](double t) {
            const auto uv = q->point(t);
            return norm(e->point(t) - bad->point(uv.x(), uv.y()));
        };
        for (double t : {0., .25, .5, .75, 1.}) FK_CHECK(residual(t) < cap);
        FK_CHECK(residual(reversed ? 1. - near : near) > cap);
        expect(e, bad, q, SurfaceCurveBoundStatus::Failed);
    }
}

FK_TEST(RationalPCurveLedgerSinglePlannedFinRejectsBeforeAssign) {
    auto good = sheet(false); const auto goodEdge = good.edges().front(); const auto &e = good.edge(goodEdge);
    const auto records = detail::certifySheetJoins(good, {{0, 0, cap, e.curve, e.range}}, {goodEdge});
    FK_CHECK(records.size() == 1);
    const auto fin = good.loopFins(good.face(good.faces().front()).loops.front()).front();
    FK_CHECK(good.fin(fin).pcurveTolerance == cap);
    auto bad = sheet(true); const auto id = bad.edges().front(); const auto before = writeBodyBinary(bad);
    const auto curve = bad.edge(id).curve;
    const auto support = bad.face(bad.faces().front()).surface;
    const auto range = bad.edge(id).range;
    bool rejected = false;
    try { detail::certifySheetJoins(bad, {{0, 0, cap, curve, range}}, {id}); }
    catch (const std::domain_error &) { rejected = true; }
    FK_CHECK(rejected);
    // Only the first planned incidence is tested, not multi-plan transactions.
    FK_CHECK(writeBodyBinary(bad) == before);
    FK_CHECK(bad.edge(id).curve == curve && bad.face(bad.faces().front()).surface == support);
}

FK_TEST(RationalPCurveDomainWrappersAndCancellationStayExplicit) {
    const auto q = std::make_shared<BSplineCurve<2>>(1, knots(1),
        std::vector<Vec2>{{0, .25}, {1.01, .25}}, std::vector<double>{1, 2});
    expect(embedded(*q), carrier(), q, SurfaceCurveBoundStatus::Failed);
    const auto inside = cubicUV(); const auto e = embedded(*inside);
    expect(e, carrier(), std::make_shared<TrimmedCurve<2>>(inside, 0, 1), SurfaceCurveBoundStatus::Certified);
    const auto token = std::make_shared<std::atomic<bool>>(true); CancellationScope scope(token);
    bool cancelled = false;
    try { (void)detail::surfaceCurveResidualBound(e, carrier(), inside, {0, 1}, cap); }
    catch (const OperationCancelled &) { cancelled = true; }
    FK_CHECK(cancelled);
}

FK_TEST(RationalPCurveHighDegreeBicubicPhysicalCrossProducts) {
    std::vector<Vec3> carrierPoles;
    std::vector<double> carrierWeights;
    // The full bicubic net represents (2u, v, uv(u-v)) / (1+u).
    // Along the diagonal its restriction is a projective transform
    // of the trace, independently of the production composition.
    for (int i = 0; i <= 3; ++i) {
        const double u = i / 3., uSquared = i * (i - 1) / 6.;
        for (int j = 0; j <= 3; ++j) {
            const double v = j / 3., vSquared = j * (j - 1) / 6.;
            const double weight = 1. + u;
            carrierWeights.push_back(weight);
            carrierPoles.emplace_back(2. * u / weight, v / weight,
                                      (uSquared * v - u * vSquared) / weight);
        }
    }
    const auto support = std::make_shared<BSplineSurface>(3, 3, cubicKnots, cubicKnots, 4, 4,
                                                          carrierPoles, carrierWeights);
    using EdgeDegree = detail::SurfaceCurveEdgeDegree;
    const std::array policies{EdgeDegree::CubicQuarticOrSextic, EdgeDegree::CubicQuarticSexticOrOctic,
                              EdgeDegree::CubicQuarticSexticOcticOrDecic, EdgeDegree::Sewing};
    for (int degree : {6, 8, 10, 12}) {
        const auto enabled = policies.at((degree - 6) / 2);
        std::vector<Vec2> uvPoles;
        std::vector<Vec3> edgePoles;
        std::vector<double> uvWeights, edgeWeights;
        for (int i = 0; i <= degree; ++i) {
            const double u = .125 + .75 * i / degree;
            const double weight = i == degree / 2 ? 1.5 : 1.;
            uvPoles.emplace_back(u, u);
            uvWeights.push_back(weight);
            edgePoles.emplace_back(2. * u / (1. + u), u / (1. + u), 0.);
            edgeWeights.push_back(weight * (1. + u));
        }
        const auto q = std::make_shared<BSplineCurve<2>>(degree, knots(degree), uvPoles, uvWeights);
        const auto edge = std::make_shared<BSplineCurve<3>>(degree, knots(degree), edgePoles, edgeWeights);
        const auto unrestricted = detail::surfaceCurveResidualBound(edge, support, q, {0, 1}, cap);
        FK_CHECK(unrestricted.status == SurfaceCurveBoundStatus::Unsupported);
        if (degree >= 10) {
            const auto previousPolicy = policies.at((degree - 8) / 2);
            const auto unsupported = detail::surfaceCurveResidualBound(edge, support, q, {0, 1}, cap, previousPolicy);
            FK_CHECK(unsupported.status == SurfaceCurveBoundStatus::Unsupported);
        }
        const auto certified = detail::surfaceCurveResidualBound(edge, support, q, {0, 1}, cap, enabled);
        FK_CHECK(certified.status == SurfaceCurveBoundStatus::Certified);
        FK_CHECK(std::isfinite(certified.upperBound) && certified.upperBound >= 0. && certified.upperBound <= cap);

        // An interior pole changes the residual without moving the ends
        // or their tangents. Use the same original weights for the negative.
        edgePoles[degree / 2][2] = .01;
        const auto perturbed = std::make_shared<BSplineCurve<3>>(degree, knots(degree), edgePoles, edgeWeights);
        const auto rejected = detail::surfaceCurveResidualBound(perturbed, support, q, {0, 1}, cap, enabled);
        FK_CHECK(rejected.status == SurfaceCurveBoundStatus::Failed);
        FK_CHECK(!std::isfinite(rejected.upperBound));
    }
}

FK_TEST(PolynomialPCurveVariableRationalEdgeWeightWithinWorkBudget) {
    constexpr int degree = 10;
    constexpr int spans = 8;
    constexpr double budget = 1e-7;
    std::vector<Vec2> tracePoles;
    for (int i = 0; i <= degree; ++i) tracePoles.emplace_back(double(i) / degree, 0.);
    const auto trace = std::make_shared<BSplineCurve<2>>(degree, knots(degree), std::move(tracePoles));

    std::vector<Vec3> carrierPoles;
    std::vector<double> carrierWeights;
    for (int i = 0; i <= 3; ++i)
        for (int j = 0; j <= 3; ++j) {
            carrierPoles.emplace_back(i / 3., j / 3., 0.);
            carrierWeights.push_back(j + 1.);
        }
    const auto support = std::make_shared<BSplineSurface>(3, 3, cubicKnots, cubicKnots, 4, 4,
        std::move(carrierPoles), std::move(carrierWeights));

    std::vector<double> edgeKnots(degree + 1, 0.);
    std::vector<double> weights;
    std::vector<Vec3> poles;
    for (int span = 0; span < spans; ++span) {
        const double first = double(span) / spans, last = double(span + 1) / spans;
        const double delta = last - first;
        const double initialWeight = span % 2 ? 256. : 1.;
        const double weightDelta = span % 2 ? -255. : 255.;
        edgeKnots.insert(edgeKnots.end(), span + 1 == spans ? degree + 1 : degree, last);
        // The x numerator is (first + delta*t) * (initialWeight + weightDelta*t).
        for (int i = span == 0 ? 0 : 1; i <= degree; ++i) {
            const double t = double(i) / degree;
            const double weight = initialWeight + weightDelta * t;
            const double numerator = first * initialWeight + (first * weightDelta + delta * initialWeight) * t +
                delta * weightDelta * i * (i - 1) / (degree * (degree - 1.));
            weights.push_back(weight);
            poles.emplace_back(numerator / weight, 0., 4e-8);
        }
    }
    const auto edge = std::make_shared<BSplineCurve<3>>(degree, edgeKnots, poles, weights);
    const auto policy = detail::SurfaceCurveEdgeDegree::CubicQuarticSexticOcticOrDecic;
    const auto bound = detail::surfaceCurveResidualBound(edge, support, trace, {0, 1}, budget, policy);
    FK_CHECK(bound.status == SurfaceCurveBoundStatus::Certified);
    FK_CHECK(bound.upperBound >= 4e-8 && bound.upperBound <= budget);
    for (auto &pole : poles) pole[2] = 1.01e-7;
    const auto displaced = std::make_shared<BSplineCurve<3>>(degree, edgeKnots, poles, weights);
    const auto rejected = detail::surfaceCurveResidualBound(displaced, support, trace, {0, 1}, budget, policy);
    FK_CHECK(rejected.status == SurfaceCurveBoundStatus::Failed);
}

FK_TEST(RationalPCurveHighDegreeExactCellExclusion) {
    for (int degree : {10, 12}) {
        std::vector<Vec2> poles;
        std::vector<double> weights;
        std::vector<double> activeKnots(degree, 0.);
        activeKnots.insert(activeKnots.end(), degree, 1.);
        for (int i = 0; i <= degree; ++i) {
            poles.emplace_back(i / 16., 0.);
            weights.push_back(i % 2 ? 2. : 1.);
        }
        const auto side = [&](Interval range, double limit) {
            return detail::exactRationalSplineRangeSide(poles.data(), weights.data(), poles.size(),
                activeKnots.data(), range, 0, limit);
        };
        FK_CHECK(side({.5, .625}, .125) == 1);
        FK_CHECK(side({0., .125}, .25) == -1);
        FK_CHECK(side({0., .125}, 0.) == 0);
        // The exact same controls in a different homogeneous scale.
        for (double &weight : weights) weight = std::scalbn(weight, -900);
        FK_CHECK(side({.5, .625}, .125) == 1);
        FK_CHECK(side({0., .125}, .25) == -1);
        FK_CHECK(side({0., .125}, 0.) == 0);
    }
}

#include "fk_surface_curve_bounds.h"
#include "fk_bspline.h"
#include "fk_bspline_surface.h"
#include "fk_cancel.h"
#include "fk_test.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <vector>

using namespace ForgeCad::Kernel;
namespace {
using detail::SurfaceCurveBoundStatus;
struct WeightedAxis {
    std::vector<double> knots, poles, weights;
};
WeightedAxis axis(int degree, const std::vector<double> &breaks, const std::vector<double> &weights) {
    WeightedAxis result;
    result.knots.assign(degree + 1, breaks.front());
    for (size_t k = 1; k + 1 < breaks.size(); ++k) result.knots.insert(result.knots.end(), degree, breaks[k]);
    result.knots.insert(result.knots.end(), degree + 1, breaks.back());
    for (size_t k = 1; k < breaks.size(); ++k) {
        const double a = breaks[k - 1], d = breaks[k] - a, w = weights[k - 1], dw = weights[k] - w;
        for (int i = k == 1 ? 0 : 1; i <= degree; ++i) {
            const double denominator = w + dw * i / degree;
            const double numerator = a * w + (a * dw + d * w) * i / degree
                + d * dw * i * (i - 1) / (degree * (degree - 1));
            result.weights.push_back(denominator);
            result.poles.push_back(numerator / denominator);
        }
    }
    return result;
}
std::shared_ptr<BSplineSurface> identityCarrier(int pu, int pv,
    const std::vector<double> &ub = {0, 1}, const std::vector<double> &uw = {1, 3},
    const std::vector<double> &vb = {0, 1}, const std::vector<double> &vw = {1, 2},
    double weightScale = 1, double scale = 1, Vec3 shift = Vec3()) {
    // Homogeneous Hx=u*W, Hy=v*W, W=Wu(u)*Wv(v). The resulting
    // original IEEE controls are the fixture; no rounded extraction is used.
    const auto u = axis(pu, ub, uw), v = axis(pv, vb, vw);
    std::vector<Vec3> poles; std::vector<double> weights;
    for (size_t i = 0; i < u.poles.size(); ++i) for (size_t j = 0; j < v.poles.size(); ++j) {
        poles.push_back(shift + scale * Vec3(u.poles[i], v.poles[j], 0));
        weights.push_back(weightScale * u.weights[i] * v.weights[j]);
    }
    return std::make_shared<BSplineSurface>(pu, pv, u.knots, v.knots, int(u.poles.size()), int(v.poles.size()), poles, weights);
}
std::shared_ptr<BSplineCurve<2>> mapUV(Interval domain = {0, 1}) {
    return std::make_shared<BSplineCurve<2>>(3,
        std::vector<double>{domain.lo, domain.lo, domain.lo, domain.lo, domain.hi, domain.hi, domain.hi, domain.hi},
        std::vector<Vec2>{{0, .1}, {.2, .8}, {.8, .2}, {1, .9}});
}
std::shared_ptr<BSplineCurve<3>> mappedEdge(const BSplineCurve<2> &uv, double scale = 1, Vec3 shift = Vec3()) {
    std::vector<Vec3> poles;
    for (const auto &q : uv.poles()) poles.push_back(shift + scale * Vec3(q.x(), q.y(), 0));
    return std::make_shared<BSplineCurve<3>>(3, uv.knots(), poles, uv.weights());
}
void expect(const CurvePtr<3> &e, const SurfacePtr &s, const CurvePtr<2> &q,
            SurfaceCurveBoundStatus status, Interval range = {0, 1}, double budget = 1e-8) {
    const auto result = detail::surfaceCurveResidualBound(e, s, q, range, budget);
    FK_CHECK(result.status == status);
    if (status == SurfaceCurveBoundStatus::Certified)
        FK_CHECK(std::isfinite(result.upperBound) && result.upperBound >= 0 && result.upperBound <= budget);
}
}

FK_TEST(RationalCarrierNativeQuadraticCubicAndMixedIdentity) {
    auto uv = mapUV(); auto edge = mappedEdge(*uv);
    for (int pu : {2, 3}) for (int pv : {2, 3})
        expect(edge, identityCarrier(pu, pv), uv, SurfaceCurveBoundStatus::Certified);
}
FK_TEST(RationalCarrierCellExtrapolatedDenominatorMayBeNegative) {
    auto uv = std::make_shared<BSplineCurve<2>>(1, std::vector<double>{0, 0, 1, 1}, std::vector<Vec2>{{0, .25}, {1, .75}});
    auto edge = std::make_shared<BSplineCurve<3>>(3, std::vector<double>{0, 0, 0, 0, 1, 1, 1, 1},
        std::vector<Vec3>{{0, .25, 0}, {1.0/3, 5.0/12, 0}, {2.0/3, 7.0/12, 0}, {1, .75, 0}});
    // First-cell W=10-18u and last-cell W=18u-8 extrapolate to -8
    // across the full range. On their own closed cells all weights >=1.
    FK_CHECK(10 + (1 - 10) * 2 < 0);
    for (int degree : {2, 3})
        expect(edge, identityCarrier(degree, degree, {0, .5, 1}, {10, 1, 10}, {0, 1}, {1, 1}), uv,
            SurfaceCurveBoundStatus::Certified);
}
FK_TEST(RationalCarrierWeightGaugeAndPhysicalScale) {
    for (double weights : {std::ldexp(1., -200), 1., std::ldexp(1., 200)})
        for (double scale : {.01, 1000.}) {
            const Vec3 shift(2 * scale, -3 * scale, 5 * scale);
            auto uv = mapUV();
            expect(mappedEdge(*uv, scale, shift), identityCarrier(2, 3, {0, 1}, {1, 3}, {0, 1}, {1, 2}, weights, scale, shift),
                uv, SurfaceCurveBoundStatus::Certified, {0, 1}, 1e-8 * std::max(1., scale));
        }
}
FK_TEST(RationalCarrierNonUnitDomainTrimAndCorrelatedReverse) {
    auto support = identityCarrier(2, 3, {-3, 5}, {1, 3}, {7, 11}, {1, 2});
    auto uv = std::make_shared<BSplineCurve<2>>(3, std::vector<double>{-2,-2,-2,-2,3,3,3,3},
        std::vector<Vec2>{{-2,7.5},{-1,8},{2,9},{4,10.5}});
    expect(mappedEdge(*uv), support, uv, SurfaceCurveBoundStatus::Certified, {-1.75,2.125});
    auto poles = uv->poles(); std::reverse(poles.begin(), poles.end());
    auto reversed = std::make_shared<BSplineCurve<2>>(3, uv->knots(), poles);
    expect(mappedEdge(*reversed), support, reversed, SurfaceCurveBoundStatus::Certified, {-1.75,2.125});
    expect(mappedEdge(*uv), support, reversed, SurfaceCurveBoundStatus::Failed, {-1.75,2.125});
}
FK_TEST(RationalCarrierChangedWeightIsRecognizedGap) {
    const std::vector<double> knots{0,0,0,0,1,1,1,1};
    std::vector<Vec3> poles; for (int i=0;i<4;++i) for (int j=0;j<4;++j) poles.emplace_back(i/3.,j/3.,0);
    auto uv = mapUV(); auto edge = mappedEdge(*uv);
    expect(edge, std::make_shared<BSplineSurface>(3,3,knots,knots,4,4,poles), uv, SurfaceCurveBoundStatus::Certified);
    std::vector<double> weights(16,1); weights[5]=.25;
    expect(edge, std::make_shared<BSplineSurface>(3,3,knots,knots,4,4,poles,weights), uv, SurfaceCurveBoundStatus::Failed);
}
FK_TEST(RationalCarrierUVOutsideOriginalDomainFails) {
    auto uv = std::make_shared<BSplineCurve<2>>(3, std::vector<double>{0,0,0,0,1,1,1,1},
        std::vector<Vec2>{{0,0},{13./3,1./3},{-10./3,2./3},{1,1}});
    expect(mappedEdge(*uv), identityCarrier(2,3), uv, SurfaceCurveBoundStatus::Failed);
}
FK_TEST(RationalCarrierCancellationPropagates) {
    auto uv = mapUV(); auto edge = mappedEdge(*uv); auto surface = identityCarrier(2,3);
    auto token = std::make_shared<std::atomic<bool>>(true); CancellationScope scope(token);
    bool cancelled = false;
    try { (void)detail::surfaceCurveResidualBound(edge,surface,uv,{0,1},1e-8); }
    catch (const OperationCancelled &) { cancelled = true; }
    FK_CHECK(cancelled);
}

FK_TEST(RationalCarrierHiddenKnotCellPeakFailsContinuously) {
    const std::vector<double> breaks{0, .201, .202, .203, 1};
    auto source = identityCarrier(3, 3, breaks, {1, 1.25, 1.5, 1.25, 1});
    auto uv = std::make_shared<BSplineCurve<2>>(1, std::vector<double>{0,0,1,1}, std::vector<Vec2>{{0,0},{1,1}});
    auto edge = std::make_shared<BSplineCurve<3>>(3, std::vector<double>{0,0,0,0,1,1,1,1},
        std::vector<Vec3>{{0,0,0},{1./3,1./3,0},{2./3,2./3,0},{1,1,0}});
    expect(edge, source, uv, SurfaceCurveBoundStatus::Certified);
    std::vector<Vec3> poles; std::vector<double> weights;
    for (int i=0;i<source->uPoleCount();++i) for (int j=0;j<source->vPoleCount();++j) {
        auto point=source->pole(i,j); if (i==6) point[2]=1;
        poles.push_back(point); weights.push_back(source->weight(i,j));
    }
    auto peak=std::make_shared<BSplineSurface>(3,3,source->uKnots(),source->vKnots(),source->uPoleCount(),source->vPoleCount(),poles,weights);
    // These samples only demonstrate aliasing. The provider must reject the
    // whole range; the node witness is exported separately for exact audit.
    for (double t : {0.,.25,.5,.75,1.}) {
        const auto q=uv->point(t);
        FK_CHECK(norm(edge->point(t)-peak->point(q.x(),q.y()))<1e-12);
    }
    expect(edge, peak, uv, SurfaceCurveBoundStatus::Failed);
}
FK_TEST(RationalCarrierFixedOriginalScalarLimitFailsClosed) {
    std::vector<double> breaks, weights;
    for (int i=0;i<=41667;++i) {
        breaks.push_back(double(i)/41667);
        weights.push_back(1+double(i)/41667);
    }
    auto surface=identityCarrier(3,3,breaks,weights);
    FK_CHECK(size_t(surface->uPoleCount())*surface->vPoleCount()>500000);
    auto uv=mapUV();
    expect(mappedEdge(*uv),surface,uv,SurfaceCurveBoundStatus::Failed);
}

namespace {
enum class NarrowAxes { U, V, UV };

std::shared_ptr<BSplineSurface> raiseNarrowCell(const std::shared_ptr<BSplineSurface> &source,
                                              bool narrowU, bool narrowV, double height) {
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (int i = 0; i < source->uPoleCount(); ++i)
        for (int j = 0; j < source->vPoleCount(); ++j) {
            auto point = source->pole(i, j);
            const bool inNarrowU = !narrowU || i == 3;
            const bool inNarrowV = !narrowV || j == 3;
            if (inNarrowU && inNarrowV) point[2] = height;
            poles.push_back(point);
            weights.push_back(source->weight(i, j));
        }
    return std::make_shared<BSplineSurface>(2, 2, source->uKnots(), source->vKnots(),
        source->uPoleCount(), source->vPoleCount(), poles, weights);
}

void checkNarrowRationalCarrier(const std::vector<double> &narrowWeights, NarrowAxes axes,
                                double width = 0x1p-36) {
    constexpr double a = .375, budget = 1e-6;
    const double b = a + width;
    const std::vector<double> narrowKnots{0., a, b, 1.};
    const std::vector<double> unitKnots{0., 1.}, unitWeights{1., 3.};
    const bool narrowU = axes != NarrowAxes::V;
    const bool narrowV = axes != NarrowAxes::U;
    const auto source = identityCarrier(2, 2,
        narrowU ? narrowKnots : unitKnots, narrowU ? narrowWeights : unitWeights,
        narrowV ? narrowKnots : unitKnots, narrowV ? narrowWeights : unitWeights);
    const auto peak = raiseNarrowCell(source, narrowU, narrowV, 8. * budget);
    const auto original = mapUV();
    for (bool rational : {false, true}) {
        for (bool reverse : {false, true}) {
            auto uvPoles = original->poles();
            if (axes == NarrowAxes::V)
                for (auto &pole : uvPoles) std::swap(pole[0], pole[1]);
            if (axes == NarrowAxes::UV)
                for (auto &pole : uvPoles) pole[1] = pole[0];
            auto traceWeights = rational ? std::vector<double>{1., 2., 4., 8.} : std::vector<double>{};
            if (reverse) {
                std::reverse(uvPoles.begin(), uvPoles.end());
                std::reverse(traceWeights.begin(), traceWeights.end());
            }
            const auto q = std::make_shared<BSplineCurve<2>>(3, original->knots(), uvPoles, traceWeights);
            const auto e = mappedEdge(*q);
            expect(e, source, q, SurfaceCurveBoundStatus::Certified, {0., 1.}, budget);
            for (double t : {0., .25, .5, .75, 1.}) {
                const auto uv = q->point(t);
                FK_CHECK(norm(e->point(t) - peak->point(uv.x(), uv.y())) < budget);
            }
            // Locate the hidden peak on the trace, whose narrow-axis
            // coordinate is monotone in either orientation.
            const double center = a + .5 * width;
            double lo = 0., hi = 1.;
            for (int i = 0; i < 53; ++i) {
                const double mid = lo + .5 * (hi - lo);
                if ((q->point(mid)[narrowU ? 0 : 1] < center) != reverse) lo = mid;
                else hi = mid;
            }
            const double t = lo + .5 * (hi - lo);
            const auto uv = q->point(t);
            if (axes == NarrowAxes::UV) {
                // Exercise the proof with only one active cell as well.
                const Interval inside{t - .125 * width, t + .125 * width};
                for (double sample : {inside.lo, inside.hi})
                    FK_CHECK(a < q->point(sample).x() && q->point(sample).x() < b);
                expect(e, source, q, SurfaceCurveBoundStatus::Certified, inside, budget);
                expect(e, peak, q, SurfaceCurveBoundStatus::Failed, inside, budget);
            }
            FK_CHECK(norm(e->point(t) - peak->point(uv.x(), uv.y())) > budget);
            expect(e, peak, q, SurfaceCurveBoundStatus::Failed, {0., 1.}, budget);
        }
    }
}
} // namespace

FK_TEST(RationalCarrierNarrowCellWithCurvedTrace) {
    constexpr double a = .375, b = a + 0x1p-36;
    checkNarrowRationalCarrier({1., 1. + a, 1. + b, 2.}, NarrowAxes::U);
}

FK_TEST(RationalCarrierNarrowCellWithSteepWeightChange) {
    for (auto axis : {NarrowAxes::U, NarrowAxes::V})
        checkNarrowRationalCarrier({1., 5., 2., 3.}, axis);
}

FK_TEST(RationalCarrierDiagonalAcrossTwoNarrowCells) {
    checkNarrowRationalCarrier({1., 5., 2., 3.}, NarrowAxes::UV, 0x1p-50);
}

FK_TEST(RationalCarrierTrimWithSubUlpKnotMargin) {
    constexpr double a = .375, budget = 1e-6;
    struct Case { double width; bool reverse; Interval range; };
    const Case cases[]{
        {0x1p-52, false, {0x1.f82003776dbb9p-3, 0x1.f82003776dbbbp-3}},
        {0x1p-51, true, {0x1.81f7ff2224911p-1, 0x1.81f7ff2224912p-1}}
    };
    auto original = mapUV();
    for (const auto &test : cases) {
        const std::vector<double> knots{0., a, a + test.width, 1.}, weights{1., 5., 2., 3.};
        const auto surface = identityCarrier(2, 2, knots, weights, knots, weights);
        const auto peak = raiseNarrowCell(surface, true, true, 128. * budget);
        auto uvPoles = original->poles();
        for (auto &pole : uvPoles) pole[1] = pole[0];
        std::vector<double> traceWeights{1., 2., 4., 8.};
        if (test.reverse) {
            std::reverse(uvPoles.begin(), uvPoles.end());
            std::reverse(traceWeights.begin(), traceWeights.end());
        }
        const auto q = std::make_shared<BSplineCurve<2>>(3, original->knots(), uvPoles, traceWeights);
        const auto e = mappedEdge(*q);
        // Exact evaluation places both ends strictly inside the cell.
        // The raised central control produces a gap above budget there.
        expect(e, surface, q, SurfaceCurveBoundStatus::Certified, test.range, budget);
        expect(e, peak, q, SurfaceCurveBoundStatus::Failed, test.range, budget);
    }
}

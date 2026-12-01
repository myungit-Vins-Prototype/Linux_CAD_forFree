#include "fk_bspline.h"
#include "fk_bspline_surface.h"
#include "fk_cancel.h"
#include "fk_mapping_fit.h"
#include "fk_surface_mapping.h"
#include "fk_surface_mapping_bounds.h"
#include "fk_test.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <memory>
#include <vector>

using namespace ForgeCad::Kernel;

namespace {
using Status = detail::SurfaceMappingBoundStatus;
constexpr double budget = 1e-6;

std::vector<double> clamped(int degree, double lo = 0, double hi = 1) {
    std::vector<double> knots(degree + 1, lo);
    knots.insert(knots.end(), degree + 1, hi);
    return knots;
}

BSplineSurface flatSurface(int degree, Interval u = {0, 1}, Interval v = {0, 1}, double gauge = 1) {
    std::vector<Vec3> poles;
    for (int i = 0; i <= degree; ++i) for (int j = 0; j <= degree; ++j)
        poles.emplace_back(u.lo + u.length() * i / degree, v.lo + v.length() * j / degree, 0);
    return BSplineSurface(degree, degree, clamped(degree, u.lo, u.hi), clamped(degree, v.lo, v.hi),
        degree + 1, degree + 1, poles, std::vector<double>(poles.size(), gauge));
}

BSplineSurface bumpSurface(double height) {
    const std::vector<double> knots{0, 0, 0, 0, 46. / 256., 47. / 256.,
        48. / 256., 49. / 256., 50. / 256., 1, 1, 1, 1};
    std::vector<Vec3> poles;
    for (int i = 0; i < 9; ++i) for (int j = 0; j < 9; ++j)
        poles.emplace_back((knots[i + 1] + knots[i + 2] + knots[i + 3]) / 3.,
            (knots[j + 1] + knots[j + 2] + knots[j + 3]) / 3.,
            i == 4 && j == 4 ? height : 0.);
    return BSplineSurface(3, 3, knots, knots, 9, 9, poles);
}

BSplineSurface curvedSurface(int degree) {
    // Bernstein coefficients for z = u*v/64 + u^2/32 - v^2/128.
    // They describe the SAME polynomial for quadratic and cubic surfaces.
    std::vector<Vec3> poles;
    for (int i = 0; i <= degree; ++i) for (int j = 0; j <= degree; ++j) {
        const double u = double(i) / degree, v = double(j) / degree;
        const double u2 = double(i * (i - 1)) / (degree * (degree - 1));
        const double v2 = double(j * (j - 1)) / (degree * (degree - 1));
        poles.emplace_back(u, v, u * v / 64. + u2 / 32. - v2 / 128.);
    }
    return BSplineSurface(degree, degree, clamped(degree), clamped(degree), degree + 1, degree + 1, poles);
}

detail::SurfaceMappingBoundResult bound(const Surface &target, const Surface &image,
        const Surface &source, SurfaceWrapOptions options = {}, double cap = budget,
        Interval u = {0, 1}, Interval v = {0, 1}) {
    return detail::planarMappingResidualBound(source, target, options, 1, 1, image, u, v, cap);
}

void certified(const detail::SurfaceMappingBoundResult &result, double cap = budget) {
    FK_CHECK(result.status == Status::Certified);
    FK_CHECK(std::isfinite(result.upperBound) && result.upperBound >= 0 && result.upperBound <= cap);
}
}

FK_TEST(MappingBoundsFlatNativeDegreesAndConstantWeightGauge) {
    const Plane source{Frame3()};
    const auto image = flatSurface(3, {0, 1}, {0, 1}, 5);
    for (int degree : {2, 3}) {
        const auto target = flatSurface(degree, {0, 1}, {0, 1}, 7);
        certified(bound(target, image, source));
        certified(bound(target, image, source, {}, budget, {.125, .75}, {.25, .875}));
    }
}

FK_TEST(MappingBoundsInteriorPeakFailsAndHarmlessPeakCertifies) {
    const Plane source{Frame3()};
    const auto image = flatSurface(3);
    const auto missed = bumpSurface((9. / 4.) * 1e-4);
    // Independent cardinal-basis oracle: B_4(3/16)^2 = 4/9.
    // The real residual at this interior point is 100 times the cap.
    FK_CHECK_NEAR(missed.point(3. / 16., 3. / 16.).z(), 1e-4, 1e-16);
    FK_CHECK(bound(missed, image, source).status == Status::Failed);
    const auto harmless = bumpSurface(budget / 16.);
    // Positive partition of unity bounds the ENTIRE Z residual by the
    // largest Z pole, budget/16, independently of sampled peak detection.
    // The remaining margin covers IEEE Greville XY rounding.
    certified(bound(harmless, image, source));
    // Also cover narrow spans in the emitted surface, not only the target.
    FK_CHECK(bound(image, missed, source).status == Status::Failed);
    certified(bound(image, harmless, source));
}

FK_TEST(MappingBoundsBilinearAndQuadraticCoefficientOracles) {
    const Plane source{Frame3()};
    const auto image = curvedSurface(3), wrongImage = flatSurface(3);
    constexpr double expectedCenterHeight = (1. / 64. + 1. / 32. - 1. / 128.) / 4.;
    for (int degree : {2, 3}) {
        const auto target = curvedSurface(degree);
        FK_CHECK_NEAR(target.point(.5, .5).z(), expectedCenterHeight, 1e-16);
        FK_CHECK_NEAR(image.point(.5, .5).z(), expectedCenterHeight, 1e-16);
        certified(bound(target, image, source));
        FK_CHECK(bound(target, wrongImage, source).status == Status::Failed);
    }
}

FK_TEST(MappingBoundsDiscreteAxisPermutationAndNegativeUV) {
    // Exact discrete axes, no sin(pi/2): source(u,v)=(-v,u,0).
    const Plane source{Frame3::fromAxes(Vec3(), Vec3(0, 1, 0), Vec3(-1, 0, 0), Vec3(0, 0, 1))};
    const auto target = flatSurface(2, {-1, 0}, {0, 1});
    std::vector<Vec3> poles;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
        poles.emplace_back(-j / 3., i / 3., 0);
    const BSplineSurface image(3, 3, clamped(3), clamped(3), 4, 4, poles);
    certified(bound(target, image, source));
    FK_CHECK(distance(image.point(.25, .75), Vec3(-.75, .25, 0)) <= 1e-15);
    const auto wrongImage = flatSurface(3);
    FK_CHECK(bound(target, wrongImage, source).status == Status::Failed);
}

FK_TEST(MappingBoundsInvalidInputsFailAndNonzeroOffsetParticipatesInResidual) {
    const Plane source{Frame3()};
    const auto target = flatSurface(2), image = flatSurface(3);
    const double infinity = std::numeric_limits<double>::infinity();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (double cap : {0., -1., infinity, nan})
        FK_CHECK(bound(target, image, source, {}, cap).status == Status::Failed);
    for (Interval query : {Interval{0, infinity}, Interval{nan, 1}, Interval{1, 0}, Interval{-.01, 1}})
        FK_CHECK(bound(target, image, source, {}, budget, query).status == Status::Failed);
    SurfaceWrapOptions options;
    options.shift = {nan, 0};
    FK_CHECK(bound(target, image, source, options).status == Status::Failed);
    options = {};
    options.normalOffset = .001;
    FK_CHECK(bound(target, image, source, options).status == Status::Failed);
    // Variable weights are recognized; this image misses their rational XY distortion.
    std::vector<Vec3> poles;
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j)
        poles.emplace_back(i / 2., j / 2., 0);
    std::vector<double> weights(9, 1.);
    weights[4] = 2.;
    const BSplineSurface rational(2, 2, clamped(2), clamped(2), 3, 3, poles, weights);
    FK_CHECK(bound(rational, image, source).status == Status::Failed);
}

FK_TEST(MappingBoundsPresetCancellationRemainsDistinct) {
    const Plane source{Frame3()};
    const auto target = flatSurface(2), image = flatSurface(3);
    const auto token = std::make_shared<std::atomic<bool>>(true);
    bool cancelled = false;
    {
        CancellationScope scope(token);
        try {
            (void)bound(target, image, source);
        } catch (const OperationCancelled &) {
            cancelled = true;
        }
    }
    FK_CHECK(cancelled);
}

namespace {
BSplineSurface variableWeightPlane(int degree, bool tilted, bool degenerate = false) {
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (int i = 0; i <= degree; ++i) for (int j = 0; j <= degree; ++j) {
        const double weight = 1. + .5 * i / degree;
        // X numerator is u + .5*u^2; W=1+.5*u, hence X/W=u.
        const double x = (double(i) / degree
            + .5 * i * (i - 1) / (degree * (degree - 1))) / weight;
        const double y = degenerate ? 0. : double(j) / degree;
        poles.emplace_back(x, y, tilted ? .25 * x + .125 * y : 0.);
        weights.push_back(weight);
    }
    return BSplineSurface(degree, degree, clamped(degree), clamped(degree),
        degree + 1, degree + 1, poles, weights);
}

BSplineSurface offsetPlaneImage(bool tilted, double offset) {
    const Vec3 normal = normalized(tilted ? Vec3(-.25, -.125, 1) : Vec3(0, 0, 1));
    std::vector<Vec3> poles;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
        const double u = i / 3., v = j / 3.;
        poles.push_back(Vec3(u, v, tilted ? .25 * u + .125 * v : 0.) + offset * normal);
    }
    return BSplineSurface(3, 3, clamped(3), clamped(3), 4, 4, poles);
}
}

FK_TEST(MappingBoundsVariableWeightsCertifyIdentityAndTiltedNormalOffset) {
    const Plane source{Frame3()};
    for (int degree : {2, 3}) for (bool tilted : {false, true}) {
        const auto target = variableWeightPlane(degree, tilted);
        for (double offset : {0., .002}) {
            SurfaceWrapOptions options;
            options.normalOffset = offset;
            const auto image = offsetPlaneImage(tilted, offset);
            // The exact target is (u,v,.25*u+.125*v) or (u,v,0),
            // independently of the nonconstant homogeneous denominator.
            const Vec3 point(.375, .625, tilted ? .25 * .375 + .125 * .625 : 0.);
            FK_CHECK(distance(target.point(.375, .625), point) <= 1e-15);
            certified(bound(target, image, source, options));
            certified(bound(target, image, source, options, budget, {.125, .875}, {.25, .75}));
            if (offset != 0.)
                FK_CHECK(bound(target, offsetPlaneImage(tilted, 0.), source, options).status == Status::Failed);
        }
    }
}

FK_TEST(MappingBoundsVariableWeightDegenerateNormalFailsBeforeCertification) {
    const Plane source{Frame3()};
    const auto image = flatSurface(3);
    SurfaceWrapOptions options;
    options.normalOffset = .001;
    for (int degree : {2, 3}) {
        const auto target = variableWeightPlane(degree, false, true);
        // The second tangent is identically zero over the whole patch.
        FK_CHECK(distance(target.point(.25, 0), target.point(.25, 1)) <= 1e-15);
        FK_CHECK(bound(target, image, source, options).status == Status::Failed);
    }
}

FK_TEST(MappingBoundsTrueRationalCurvatureWithOffsetEnclosesMeasuredResidual) {
    const Plane source{Frame3()};
    constexpr double delta = 1e-7, height = .001, cap = 1e-6;
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) {
        const double weight = 1. + .5 * i / 2.;
        // X=u, Y=v, but Z=delta*u/(1+.5*u) is a true quotient.
        poles.emplace_back((i / 2. + .5 * i * (i - 1) / 2.) / weight,
            j / 2., delta * i / (2. * weight));
        weights.push_back(weight);
    }
    const BSplineSurface target(2, 2, clamped(2), clamped(2), 3, 3, poles, weights);
    std::vector<Vec3> imagePoles;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
        imagePoles.emplace_back(i / 3., j / 3., height + delta * i / 3.);
    const BSplineSurface image(3, 3, clamped(3), clamped(3), 4, 4, imagePoles);
    SurfaceWrapOptions options;
    options.normalOffset = height;
    const ExtrusionSurface extrusion(target.vIso(0.), Vec3(0, 1, 0));
    for (const Surface *carrier : std::array<const Surface *, 2>{&target, &extrusion}) {
        const auto result = bound(*carrier, image, source, options, cap);
        certified(result, cap);
        double measuredMaximum = 0.;
        for (int i = 0; i <= 32; ++i) for (int j = 0; j <= 32; ++j) {
            const double u = i / 32., v = j / 32.;
            FK_CHECK_NEAR(carrier->point(u, v).z(), delta * u / (1. + .5 * u), 1e-20);
            const auto expected = carrier->point(u, v) + height * carrier->normal(u, v);
            const double residual = distance(image.point(u, v), expected);
            measuredMaximum = std::max(measuredMaximum, residual);
            // No numerical slack: the continuous enclosure must dominate the
            // independently evaluated residual, including all four boundaries.
            FK_CHECK(residual <= result.upperBound);
        }
        FK_CHECK(measuredMaximum > 3e-8);
        FK_CHECK(bound(*carrier, image, source, options, 1e-9).status == Status::Failed);
    }
}

FK_TEST(MappingBoundsRationalEndSpanDenominatorCrossingWithinSlackFails) {
    const Plane source{Frame3()};
    const auto image = flatSurface(3);
    constexpr double tinyWeight = 1e-14, extrapolation = 5e-13;
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) {
        poles.emplace_back(i / 2., j / 2., 0.);
        weights.push_back(i == 0 ? tinyWeight : 1.);
    }
    const BSplineSurface target(2, 2, clamped(2), clamped(2), 3, 3, poles, weights);
    auto denominator = [](double u) {
        return tinyWeight * (1. - u) * (1. - u) + 2. * u * (1. - u) + u * u;
    };
    FK_CHECK(extrapolation < detail::wrapTargetParameterSlack);
    FK_CHECK(denominator(-extrapolation) < 0. && denominator(extrapolation) > 0.);
    SurfaceWrapOptions options;
    options.anchor = {-extrapolation, 0};
    // The requested UV image lies within the permitted endpoint slack,
    // but its homogeneous denominator crosses zero inside that image.
    FK_CHECK(bound(target, image, source, options, budget, {0, 2 * extrapolation}).status == Status::Failed);
    const ExtrusionSurface extrusion(target.vIso(0.), Vec3(0, 1, 0));
    FK_CHECK(bound(extrusion, image, source, options, budget, {0, 2 * extrapolation}).status == Status::Failed);
}

namespace {
BSplineSurface periodicBoundCarrier(bool alongU, double height) {
    const std::vector<double> unit{0, 0, 0, 0, 46. / 256., 47. / 256.,
        48. / 256., 49. / 256., 50. / 256., 1, 1, 1, 1};
    auto periodicKnots = unit;
    for (double &k : periodicKnots) k += 2.;
    std::vector<Vec3> poles;
    const int nu = alongU ? 9 : 4, nv = alongU ? 4 : 9;
    for (int i = 0; i < nu; ++i) for (int j = 0; j < nv; ++j) {
        const int periodicIndex = alongU ? i : j;
        poles.emplace_back(alongU ? 0. : i / 3., alongU ? j / 3. : 0.,
            periodicIndex == 4 ? height : 0.);
    }
    return BSplineSurface(3, 3, alongU ? periodicKnots : clamped(3),
        alongU ? clamped(3) : periodicKnots, nu, nv, poles, {}, alongU, !alongU);
}
}

FK_TEST(MappingBoundsPeriodicTargetSeamNonzeroOriginAndMultipleTurns) {
    const Plane source{Frame3()};
    for (bool alongU : {true, false}) {
        const auto flat = periodicBoundCarrier(alongU, 0.);
        const auto harmless = periodicBoundCarrier(alongU, budget / 16.);
        const auto missed = periodicBoundCarrier(alongU, 1.5e-4);
        for (bool negative : {false, true}) for (double anchor : {2., 2.875, 5.875}) for (double turns : {1., 4.}) {
            SurfaceWrapOptions options;
            options.sourcePlane = Frame3::fromAxes(Vec3(),
                Vec3(negative ? -1 : 1, 0, 0), Vec3(0, negative ? -1 : 1, 0), Vec3(0, 0, 1));
            options.anchor = alongU ? Vec2(anchor, negative ? 1. : 0.)
                                    : Vec2(negative ? 1. : 0., anchor);
            // The image follows the nonperiodic coordinate, including reversed UV.
            std::vector<Vec3> actualPoles;
            for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
                const double q = (alongU ? j : i) / 3.;
                actualPoles.emplace_back(alongU ? 0. : (negative ? 1. - q : q),
                    alongU ? (negative ? 1. - q : q) : 0., 0.);
            }
            const BSplineSurface actual(3, 3, clamped(3), clamped(3), 4, 4, actualPoles);
            const auto periodicBound = [&](const Surface &target) {
                return detail::planarMappingResidualBound(source, target, options,
                    alongU ? 1. / turns : 1., alongU ? 1. : 1. / turns,
                    actual, {0, 1}, {0, 1}, budget);
            };
            certified(periodicBound(flat));
            certified(periodicBound(harmless));
            // Cardinal cubic maximum is 2/3, so its periodic image has
            // a 1e-4 residual in every complete turn, independently of samples.
            const double witness = 2. + 3. / 16. + (anchor >= 5. ? 3. : 0.);
            FK_CHECK_NEAR((alongU ? missed.point(witness, .5) : missed.point(.5, witness)).z(), 1e-4, 1e-15);
            FK_CHECK(periodicBound(missed).status == Status::Failed);
        }
    }
}

FK_TEST(MappingBoundsPeriodicImageCoversBothAxesAndShiftedTurns) {
    const Plane target{Frame3()};
    const auto spline = [](bool alongU, double height, bool rational, bool seamPeak) {
        const std::vector<double> periodicKnots{2., 2., 2.5, 3., 3.};
        const int nu = alongU ? 3 : 2, nv = alongU ? 2 : 3;
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i < nu; ++i) for (int j = 0; j < nv; ++j) {
            const int k = alongU ? i : j;
            const double periodicCoordinate = k == 1 ? .5 : 0.;
            poles.emplace_back(alongU ? periodicCoordinate : i, alongU ? j : periodicCoordinate,
                               k == (seamPeak ? 2 : 1) ? height : 0.);
            if (rational) weights.push_back(k == 1 ? 2. : 1.);
        }
        return BSplineSurface(1, 1, alongU ? periodicKnots : clamped(1), alongU ? clamped(1) : periodicKnots,
                              nu, nv, poles, weights, alongU, !alongU);
    };
    for (bool alongU : {true, false}) {
        const auto flatSource = spline(alongU, 0., false, false);
        const auto prove = [&](const Surface &image, const Surface &source, Interval repeating) {
            const Interval transverse{0., 1.};
            return bound(target, image, source, {}, budget, alongU ? repeating : transverse,
                         alongU ? transverse : repeating);
        };
        for (bool rational : {false, true}) {
            const auto source = spline(alongU, 0., rational, false);
            const auto image = spline(alongU, budget / 16., rational, false);
            for (Interval range : {Interval{2., 3.}, Interval{-.75, .75}, Interval{2.75, 4.75}}) {
                const auto result = prove(image, source, range);
                certified(result);
                const double witness = std::floor(range.lo - .5) + 1.5;
                FK_CHECK(range.contains(witness));
                const double z = (alongU ? image.point(witness, .25) : image.point(.25, witness)).z();
                FK_CHECK_NEAR(z, budget / 16., 1e-20);
                FK_CHECK(result.upperBound >= z);
            }
            const auto missed = spline(alongU, 1e-4, rational, false);
            FK_CHECK(prove(missed, source, {4.25, 4.75}).status == Status::Failed);
        }
        const auto discontinuous = spline(alongU, 1e-4, false, true);
        const auto at = [&](double t) { return (alongU ? discontinuous.point(t, .25) : discontinuous.point(.25, t)).z(); };
        FK_CHECK_NEAR(at(3.), 1e-4, 1e-18);
        FK_CHECK_NEAR(at(3.125), 0., 1e-18);
        FK_CHECK(prove(discontinuous, flatSource, {3., 3.125}).status == Status::Failed);
        certified(prove(discontinuous, flatSource, {3.125, 3.375}));
        FK_CHECK(prove(flatSource, flatSource, {-0x1p53, -0x1p53 + 4.}).status == Status::Failed);
    }
}

FK_TEST(MappingBoundsPeriodicImageResolvesBothWrappedAxesTogether) {
    const Plane target{Frame3()};
    const std::vector<double> uk{2., 2., 2.5, 3., 3.}, vk{-3., -3., -2.5, -2., -2.};
    const std::vector<double> weights{1., 2., 1., 2., 3., 2., 1., 2., 1.};
    const auto spline = [&](double height) {
        std::vector<Vec3> poles;
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j)
            poles.emplace_back(i == 1 ? .5 : 0., j == 1 ? .5 : 0., i == 1 && j == 1 ? height : 0.);
        return std::make_shared<BSplineSurface>(1, 1, uk, vk, 3, 3, poles, weights, true, true);
    };
    const double matrix[3][3]{{2., 0., 0.}, {0., 2., 0.}, {0., 0., 2.}};
    const auto placement = Transform3::fromParts(matrix, Vec3(.125, -.25, 0.));
    const auto source = spline(0.);
    for (bool placed : {false, true}) {
        const auto prove = [&](double height) {
            const auto image = spline(height);
            FK_CHECK_NEAR(image->point(4.5, -.5).z(), height, 1e-20);
            if (placed)
                return bound(target, BSplineSurface(image, placement), BSplineSurface(source, placement),
                    {}, budget, {4.25, 4.75}, {-.75, -.25});
            return bound(target, *image, *source, {}, budget, {4.25, 4.75}, {-.75, -.25});
        };
        const double height = budget / 16.;
        const auto harmless = prove(height);
        certified(harmless);
        FK_CHECK(harmless.upperBound >= (placed ? 2. * height : height));
        FK_CHECK(prove(1e-4).status == Status::Failed);
    }
}

FK_TEST(MappingBoundsPeriodicCurvedRegularSeamCertifiesAndDiscontinuousSeamFails) {
    const Plane source{Frame3()};
    const std::vector<double> knots{0, 0, 0, 0, .25, .25, .25, .75, .75, .75, 1, 1, 1, 1};
    // End spans share the regular C1 parabola (t,v,t*t) across the seam:
    // t=U in the first span, t=U-1 in the last span.
    const std::vector<double> xs{0, 1. / 12., 1. / 6., .25, .25, -.25, -.25, -1. / 6., -1. / 12., 0};
    const std::vector<double> zs{0, 0, 1. / 48., 1. / 16., 1. / 16., 1. / 16., 1. / 16., 1. / 48., 0, 0};
    for (bool alongU : {true, false}) {
        std::vector<Vec3> imagePoles;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j) {
                const int k = alongU ? i : j;
                const double t = -.125 + .25 * k / 3.;
                // Cubic Bernstein coefficients of (-1/8+u/4)^2.
                const double z = 1. / 64. - k / 48. + k * (k - 1) / 96.;
                imagePoles.emplace_back(t, (alongU ? j : i) / 3., z);
            }
        const BSplineSurface image(3, 3, clamped(3), clamped(3), 4, 4, imagePoles);
        SurfaceWrapOptions options;
        options.anchor = alongU ? Vec2(.875, 0) : Vec2(0, .875);
        for (bool discontinuous : {false, true}) {
            std::vector<Vec3> poles;
            for (int i = 0; i < (alongU ? 10 : 4); ++i)
                for (int j = 0; j < (alongU ? 4 : 10); ++j) {
                    const int k = alongU ? i : j;
                    poles.emplace_back(xs[k], (alongU ? j : i) / 3.,
                                       zs[k] + (discontinuous && k == 9 ? .001 : 0.));
                }
            const BSplineSurface target(3, 3, alongU ? knots : clamped(3), alongU ? clamped(3) : knots,
                                        alongU ? 10 : 4, alongU ? 4 : 10, poles, {}, alongU, !alongU);
            const auto result = detail::planarMappingResidualBound(
                source, target, options, alongU ? 4. : 1., alongU ? 1. : 4., image, {0, 1}, {0, 1}, budget);
            if (discontinuous)
                FK_CHECK(result.status == Status::Failed);
            else {
                certified(result);
                for (double u : {0., .25, .5, .75, 1.}) {
                    const double t = .25 * u - .125;
                    const Vec3 wanted(t, .375, t * t);
                    FK_CHECK(distance(alongU ? target.point(.875 + .25 * u, .375)
                                             : target.point(.375, .875 + .25 * u),
                                      wanted) <= 1e-15);
                    FK_CHECK(distance(alongU ? image.point(u, .375) : image.point(.375, u), wanted) <= 1e-15);
                }
                const auto n = alongU ? target.normal(1., .375) : target.normal(.375, 1.);
                FK_CHECK(distance(n, Vec3()) > .99);
            }
        }
    }
}

FK_TEST(MappingBoundsPeriodicTurnLimitsFailTerminally) {
    const Plane source{Frame3()};
    const auto target = periodicBoundCarrier(true, 0.);
    std::vector<Vec3> poles;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
        poles.emplace_back(0., j / 3., 0.);
    const BSplineSurface image(3, 3, clamped(3), clamped(3), 4, 4, poles);
    SurfaceWrapOptions options;
    options.anchor = {2., 0};
    certified(bound(target, image, source, options, budget));
    for (double anchor : {-0x1p53, 0x1p53}) {
        options.anchor = {anchor, 0};
        FK_CHECK(bound(target, image, source, options, budget).status == Status::Failed);
    }
    options.anchor = {2., 0};
    FK_CHECK(detail::planarMappingResidualBound(source, target, options, 1. / 512., 1.,
        image, {0, 1}, {0, 1}, budget).status == Status::Failed);
}

FK_TEST(MappingBoundsNearQuarterTurnRetainsTransverseTravel) {
    const Plane source{Frame3()};
    const auto target = flatSurface(3, {0, 2}, {0, 2});
    constexpr double length = 0x1p48, anchor = 1.125;
    std::vector<Vec3> poles;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
        poles.emplace_back(anchor - j / 3., i / 3., 0.);
    const BSplineSurface image(3, 3, clamped(3, 0, length), clamped(3), 4, 4, poles);
    SurfaceWrapOptions options;
    options.anchor = {anchor, 0};
    options.angle = kHalfPi;
    // Dropping cos(angle) would make the flat image look exact. Over this
    // travel the lost U component is more than one hundredth of a mm.
    FK_CHECK(std::abs(std::cos(options.angle) * length) > .01);
    const auto result = detail::planarMappingResidualBound(source, target, options, 1., length,
        image, {0, length}, {0, 1}, budget);
    FK_CHECK(result.status == Status::Failed);
}

FK_TEST(MappingBoundsOpenBSplineExtrusionUsesNaturalOffsetAndUnboundedV) {
    const Plane source{Frame3()};
    const Vec3 axis(2., 3., 6.), direction = axis / 7.;
    const Vec3 tangent(3., -2., 0.), normal = normalized(cross(tangent, direction));
    // C(u) = u*tangent + (u*u-u)*direction. For the rational
    // representation, multiply both terms by W(u) = 1 + u/2 before
    // taking the cubic Bernstein coefficients and dividing by each weight.
    std::vector<Vec3> curvePoles, rationalPoles;
    std::vector<double> weights;
    for (int i = 0; i <= 3; ++i) {
        const double u1 = i / 3., u2 = i * (i - 1) / 6., u3 = i == 3 ? 1. : 0.;
        const double weight = 1. + .5 * u1;
        curvePoles.push_back(u1 * tangent + (u2 - u1) * direction);
        rationalPoles.push_back(((u1 + .5 * u2) * tangent
            + (.5 * u3 + .5 * u2 - u1) * direction) / weight);
        weights.push_back(weight);
    }
    const auto polynomial = BSplineCurve<3>(3, clamped(3), curvePoles).insertKnot(.375);
    const auto rational = BSplineCurve<3>(3, clamped(3), rationalPoles, weights).insertKnot(.375);
    constexpr double height = .002;
    SurfaceWrapOptions options;
    options.anchor = {0., -3.};
    options.normalOffset = height;
    auto offsetImage = [&](double offset) {
        std::vector<Vec3> poles;
        for (const auto &pole : polynomial.poles()) for (double v : {-3., -1., 1., 3.})
            poles.push_back(pole + v * direction + offset * normal);
        return BSplineSurface(3, 3, polynomial.knots(), clamped(3, 0, 6),
            polynomial.poleCount(), 4, poles);
    };
    const auto image = offsetImage(height), opposite = offsetImage(-height);
    for (const auto *generatrix : {&polynomial, &rational}) {
        const ExtrusionSurface target(std::make_shared<BSplineCurve<3>>(*generatrix), axis);
        FK_CHECK(!target.isUPeriodic());
        const auto result = bound(target, image, source, options, budget, {0., 1.}, {0., 6.});
        certified(result);
        for (double u : {0., .375, 1.}) for (double v : {0., 3., 6.}) {
            FK_CHECK(distance(target.normal(u, v - 3.), normal) <= 1e-14);
            const auto expected = u * tangent + (u * u - u + v - 3.) * direction + height * normal;
            FK_CHECK(distance(target.point(u, v - 3.) + height * normal, expected) <= 1e-14);
            FK_CHECK(distance(image.point(u, v), expected) <= 1e-14);
            FK_CHECK_NEAR(distance(opposite.point(u, v), expected), 2. * height, 1e-14);
        }
        FK_CHECK(bound(target, opposite, source, options, budget, {0., 1.}, {0., 6.}).status == Status::Failed);
    }
}

FK_TEST(MappingBoundsTranslatedRationalExtrusionEnclosesOneUlpResidual) {
    const Plane source{Frame3()};
    constexpr double translation = 0x1p40, step = 0x1p-12;
    // The denominators are W(u) = 3 + 3u for the curve and 1 for the
    // image. Both describe Y(u) = 15u: 15u W has Bernstein coefficients
    // {0, 15, 45, 90}. All stored Euclidean poles are exact.
    const std::vector<Vec3> curvePoles{Vec3(translation, 0., 0.),
        Vec3(translation, 3.75, 0.), Vec3(translation, 9., 0.), Vec3(translation, 15., 0.)};
    const auto curve = std::make_shared<BSplineCurve<3>>(3, clamped(3), curvePoles,
        std::vector<double>{3., 4., 5., 6.});
    const ExtrusionSurface target(curve, Vec3(0., 0., 1.));
    std::vector<Vec3> imagePoles;
    for (double y : {0., 5., 10., 15.}) for (double v : {0., 1., 2., 3.})
        imagePoles.emplace_back(translation + step, y, v);
    const BSplineSurface image(3, 3, clamped(3), clamped(3, 0., 3.),
        curve->poleCount(), 4, imagePoles);
    // Each carrier has constant X. Their exact residual is one binary64
    // ULP even when ordinary interior evaluations round independently.
    FK_CHECK(distance(image.point(0., 0.), target.point(0., 0.)) == step);
    const auto result = bound(target, image, source, {}, 2. * step, {0., 1.}, {0., 3.});
    certified(result, 2. * step);
    FK_CHECK(result.upperBound >= step);
    FK_CHECK(bound(target, image, source, {}, .5 * step, {0., 1.}, {0., 3.}).status == Status::Failed);
}

FK_TEST(MappingBoundsExtrusionPreservesNestedTrimDomain) {
    const auto line = std::make_shared<BSplineCurve<3>>(1, clamped(1),
        std::vector<Vec3>{{0., 0., 0.}, {1., 0., 0.}});
    const auto inner = std::make_shared<TrimmedCurve<3>>(line, .125, .875);
    const ExtrusionSurface target(std::make_shared<TrimmedCurve<3>>(inner, .25, .75), Vec3(0, 1, 0));
    const auto image = flatSurface(3);
    const Plane source{Frame3()};
    certified(bound(target, image, source, {}, budget, {.25, .75}));
    FK_CHECK(bound(target, image, source, {}, budget, {.125, .75}).status == Status::Failed);
}

namespace {
CurvePtr<3> closedExtrusionProfile(bool trimmed, double endpointGap = 0., double afterTrim = 1.) {
    if (trimmed) {
        // The closed trim has period 1, while its open B-spline basis spans 5.
        // Before its low endpoint the tangent points in the opposite direction.
        const auto basis = std::make_shared<BSplineCurve<3>>(1,
            std::vector<double>{0., 0., 2., 2.25, 2.75, 3., 5., 5.},
            std::vector<Vec3>{{1., 0., 0.}, {0., 0., 0.}, {.25, 0., 0.},
                {-.25, 0., 0.}, {endpointGap, 0., 0.}, {afterTrim, 0., 0.}});
        return std::make_shared<TrimmedCurve<3>>(basis, 2., 3.);
    }
    return std::make_shared<BSplineCurve<3>>(1,
        std::vector<double>{2., 2., 2.25, 2.75, 3., 3.},
        std::vector<Vec3>{{0., 0., 0.}, {.25, 0., 0.},
            {-.25, 0., 0.}, {endpointGap, 0., 0.}});
}

BSplineSurface closedExtrusionSeamImage(double height) {
    std::vector<Vec3> poles;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
        poles.emplace_back(-.125 + .25 * i / 3., j / 3., height);
    return BSplineSurface(3, 3, clamped(3), clamped(3), 4, 4, poles);
}
}

FK_TEST(MappingBoundsClosedNonperiodicExtrusionWrapsSeamAndOwnTrimPeriod) {
    const Plane source{Frame3()};
    constexpr double height = .002;
    for (bool trimmed : {false, true}) {
        const auto profile = closedExtrusionProfile(trimmed);
        FK_CHECK(!profile->isPeriodic());
        const ExtrusionSurface target(profile, Vec3(0., 1., 0.));
        FK_CHECK(target.isUPeriodic());
        FK_CHECK_NEAR(target.uPeriod(), 1., 0.);
        for (double anchor : {2.875, -1.125, 6.875}) for (double offset : {0., height}) {
            SurfaceWrapOptions options;
            options.anchor = {anchor, 0.};
            options.normalOffset = offset;
            const auto image = closedExtrusionSeamImage(offset);
            const auto result = detail::planarMappingResidualBound(source, target, options,
                4., 1., image, {0., 1.}, {0., 1.}, budget);
            certified(result);
            for (double u : {0., .25, .5, .75, 1.}) {
                const Vec3 wanted(-.125 + .25 * u, .375, offset);
                FK_CHECK(distance(target.point(anchor + .25 * u, .375)
                    + offset * target.normal(anchor + .25 * u, .375), wanted) <= 1e-14);
                FK_CHECK(distance(image.point(u, .375), wanted) <= 1e-14);
            }
            FK_CHECK(detail::planarMappingResidualBound(source, target, options, 4., 1.,
                closedExtrusionSeamImage(offset + .001), {0., 1.}, {0., 1.}, budget).status == Status::Failed);
        }
    }
}

FK_TEST(MappingBoundsClosedExtrusionFullTurnsRetainHiddenInteriorPeak) {
    const Plane source{Frame3()};
    std::vector<Vec3> poles;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
        poles.emplace_back(0., j / 3., 0.);
    const BSplineSurface image(3, 3, clamped(3), clamped(3), 4, 4, poles);
    for (double height : {0., budget / 16., 1.5e-4}) {
        const auto carrier = periodicBoundCarrier(true, height);
        const auto profile = carrier.vIso(0.);
        FK_CHECK(!profile->isPeriodic());
        const ExtrusionSurface target(profile, Vec3(0., 1., 0.));
        FK_CHECK(target.isUPeriodic());
        for (double anchor : {-1.125, 2.875, 6.875}) for (double turns : {1., 4.}) {
            SurfaceWrapOptions options;
            options.anchor = {anchor, 0.};
            const auto result = detail::planarMappingResidualBound(source, target, options,
                1. / turns, 1., image, {0., 1.}, {0., 1.}, budget);
            if (height > budget) {
                FK_CHECK_NEAR(target.point(2. + 3. / 16., .5).z(), 1e-4, 1e-15);
                FK_CHECK(result.status == Status::Failed);
            } else certified(result);
        }
    }
}

FK_TEST(MappingBoundsExtrusionEndpointGapBeyondResolutionDoesNotWrap) {
    const Plane source{Frame3()};
    for (bool trimmed : {false, true}) {
        const auto profile = closedExtrusionProfile(trimmed, 2. * linearResolution());
        const ExtrusionSurface target(profile, Vec3(0., 1., 0.));
        FK_CHECK(!target.isUPeriodic());
        SurfaceWrapOptions options;
        options.anchor = {2.875, 0.};
        FK_CHECK(detail::planarMappingResidualBound(source, target, options, 4., 1.,
            closedExtrusionSeamImage(0.), {0., 1.}, {0., 1.}, budget).status == Status::Failed);
    }
}

FK_TEST(MappingBoundsClosedExtrusionRetainsExactTrimEndpointNormal) {
    // At the exposed high endpoint evaluate() uses the following knot span.
    // Its tangent is reversed at this one point of the native chart.
    const ExtrusionSurface target(closedExtrusionProfile(true, 0., -1.), Vec3(0., 1., 0.));
    const Plane source{Frame3()};
    SurfaceWrapOptions options;
    options.anchor = {2.875, 0.};
    options.normalOffset = .002;
    FK_CHECK(target.normal(3., .5).z() == -1.);
    FK_CHECK(target.normal(3. - 1e-10, .5).z() == 1.);
    FK_CHECK(target.normal(3. + 1e-10, .5).z() == 1.);
    FK_CHECK(detail::planarMappingResidualBound(source, target, options, 4., 1.,
        closedExtrusionSeamImage(.002), {0., 1.}, {0., 1.}, budget).status == Status::Failed);
}

FK_TEST(MappingBoundsClosedExtrusionRejectsUnresolvablePeriodIndices) {
    const ExtrusionSurface target(closedExtrusionProfile(false), Vec3(0., 1., 0.));
    const Plane source{Frame3()};
    for (double anchor : {-0x1p53, 0x1p53}) {
        SurfaceWrapOptions options;
        options.anchor = {anchor, 0.};
        FK_CHECK(detail::planarMappingResidualBound(source, target, options, 4., 1.,
            closedExtrusionSeamImage(0.), {0., 1.}, {0., 1.}, budget).status == Status::Failed);
    }
}

FK_TEST(MappingBoundsClosedExtrusionTrimInBasisEndpointAllowance) {
    const auto basis = std::make_shared<BSplineCurve<3>>(1, clamped(1),
        std::vector<Vec3>{{-1., 0., 0.}, {0., 0., 0.}});
    constexpr double period = 0x1p-42;
    const auto profile = std::make_shared<TrimmedCurve<3>>(basis, 1. + period, 1. + 2. * period);
    const ExtrusionSurface target(profile, Vec3(0., 1., 0.));
    FK_CHECK(target.isUPeriodic() && target.uPeriod() == period);
    SurfaceWrapOptions options;
    options.anchor = {1. + 5. * period, 0.};
    options.normalOffset = .002;
    std::vector<Vec3> poles;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
        poles.emplace_back(0., j / 3., options.normalOffset);
    const BSplineSurface image(3, 3, clamped(3), clamped(3), 4, 4, poles);
    const Plane source{Frame3()};
    const auto result = detail::planarMappingResidualBound(source, target, options,
        1. / period, 1., image, {0., 1.}, {0., 1.}, budget);
    certified(result);
    FK_CHECK(result.upperBound >= period);
}

FK_TEST(MappingBoundsTransformedExtrusionNestedTrimsRetainNaturalNormalAndWeights) {
    const Plane source{Frame3()};
    for (double sign : {-1., 1.}) for (bool rational : {false, true}) {
        std::vector<Vec3> curvePoles;
        std::vector<double> weights;
        for (int i = 0; i < 4; ++i) {
            const double u = i / 3., u2 = i * (i - 1) / 6., u3 = i == 3 ? 1. : 0.;
            const double weight = rational ? 1. + .5 * u : 1.;
            curvePoles.emplace_back(rational ? (u + .5 * u2) / weight : u,
                rational ? (.5 * u3 + .5 * u2 - u) / weight : u2 - u, 0.);
            weights.push_back(weight);
        }
        const auto basis = std::make_shared<BSplineCurve<3>>(3, clamped(3), curvePoles, weights);
        const auto innerTrim = std::make_shared<TrimmedCurve<3>>(basis, .125, .875);
        const auto shifted = std::make_shared<TransformedCurve>(innerTrim,
            Transform3::translation(Vec3(1., 2., 3.)));
        const auto outerTrim = std::make_shared<TrimmedCurve<3>>(shifted, .25, .75);
        // sign=-1 is an exact quarter turn around Y; sign=+1 additionally
        // reflects X. Keep the extrusion direction in world coordinates.
        const double matrix[3][3]{{0., 0., 1.}, {0., 1., 0.}, {sign, 0., 0.}};
        const auto rotated = std::make_shared<TransformedCurve>(outerTrim,
            Transform3::fromParts(matrix, Vec3(4., -5., 6.)));
        const ExtrusionSurface target(std::make_shared<TransformedCurve>(rotated,
            Transform3::translation(Vec3(-1., 0., 2.))), Vec3(0., 1., 0.));
        const Vec3 normal(-sign, 0., 0.);
        auto imageAtHeight = [&](double height) {
            std::vector<Vec3> poles;
            for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
                const double u = i / 3., u2 = i * (i - 1) / 6.;
                poles.emplace_back(6. - sign * height, -3. + u2 - u - 2. + 5. * j / 3.,
                    8. + sign + sign * u);
            }
            return BSplineSurface(3, 3, clamped(3), clamped(3, -2., 3.), 4, 4, poles);
        };
        for (double height : {0., .002}) {
            SurfaceWrapOptions options;
            options.normalOffset = height;
            const auto image = imageAtHeight(height);
            certified(bound(target, image, source, options, budget, {.25, .75}, {-2., 3.}));
            for (double u : {.25, .5, .75}) for (double v : {-2., .5, 3.}) {
                // Independent polynomial oracle: no transform evaluation or
                // transformed control poles enter the expected position/normal.
                const Vec3 expected(6., -3. + u * u - u + v, 8. + sign + sign * u);
                FK_CHECK(distance(target.point(u, v), expected) <= 1e-14);
                FK_CHECK(distance(target.normal(u, v), normal) <= 1e-14);
                FK_CHECK(distance(image.point(u, v), expected + height * normal) <= 1e-14);
            }
            const auto wrong = imageAtHeight(height == 0. ? .001 : -height);
            FK_CHECK(bound(target, wrong, source, options, budget, {.25, .75}, {-2., 3.}).status == Status::Failed);
        }
        FK_CHECK(bound(target, imageAtHeight(0.), source, {}, budget, {.125, .75}, {-2., 3.}).status == Status::Failed);
    }
}

FK_TEST(MappingBoundsTransformedExtrusionUsesWorldDirectionAfterShear) {
    // This singular placement maps the profile tangent to (3,1,4).
    // It also shears Y, but the extrusion direction is supplied in world coordinates.
    const double shear[3][3]{{3., 1., 0.}, {1., 0., 0.}, {4., -2., 0.}};
    // H(u)=u+u² and W(u)=1+u, so the rational profile is the line X=u.
    const auto line = std::make_shared<BSplineCurve<3>>(2, clamped(2),
        std::vector<Vec3>{{0., 0., 0.}, {1./3., 0., 0.}, {1., 0., 0.}},
        std::vector<double>{1., 1.5, 2.});
    const auto sheared = std::make_shared<TransformedCurve>(line, Transform3::fromParts(shear, {}));
    const auto profile = std::make_shared<TransformedCurve>(sheared, Transform3::translation({0., 1., 0.}));
    const ExtrusionSurface target(profile, Vec3(0., 1., 0.));
    const Plane source{Frame3()};
    const Vec3 normal(-.8, 0., .6);
    SurfaceWrapOptions options;
    options.normalOffset = .002;
    std::vector<Vec3> poles;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
        poles.push_back((i / 3.) * Vec3(3., 1., 4.) + Vec3(0., 1. + j / 3., 0.) + options.normalOffset * normal);
    const BSplineSurface image(3, 3, clamped(3), clamped(3), 4, 4, poles);
    FK_CHECK(distance(target.normal(.5, .5), normal) < 1e-14);
    certified(bound(target, image, source, options));
    options.normalOffset *= -1.;
    FK_CHECK(bound(target, image, source, options).status == Status::Failed);
    // With the extrusion along the mapped tangent there is no offset normal.
    const ExtrusionSurface collapsed(profile, Vec3(3., 1., 4.));
    FK_CHECK(bound(collapsed, image, source, options).status == Status::Failed);
}

FK_TEST(MappingBoundsTransformedExtrusionAccountsForIntermediateRounding) {
    const auto line = std::make_shared<BSplineCurve<3>>(1, clamped(1),
        std::vector<Vec3>{{0., 0., 0.}, {1., 0., 0.}});
    constexpr double far = 0x1p52;
    const auto shifted = std::make_shared<TransformedCurve>(line, Transform3::translation({far, 0., 0.}));
    const ExtrusionSurface target(std::make_shared<TransformedCurve>(shifted,
        Transform3::translation({-far, 0., 0.})), Vec3(0., 1., 0.));
    const auto image = flatSurface(3);
    const Plane source{Frame3()};
    // The inner evaluator rounds far + 1/4 to far before the outer translation.
    FK_CHECK(target.point(.25, .5).x() == 0.);
    FK_CHECK_NEAR(image.point(.25, .5).x(), .25, 1e-15);
    FK_CHECK(bound(target, image, source).status == Status::Failed);
}

FK_TEST(MappingBoundsTransformedExtrusionHonorsPlacementBudget) {
    CurvePtr<3> curve = std::make_shared<BSplineCurve<3>>(1, clamped(1),
        std::vector<Vec3>{{0., 0., 0.}, {1., 0., 0.}});
    for (int i = 0; i < 32; ++i)
        curve = std::make_shared<TransformedCurve>(curve, Transform3());
    const Plane source{Frame3()};
    const auto image = flatSurface(3);
    certified(bound(ExtrusionSurface(curve, Vec3(0., 1., 0.)), image, source));
    curve = std::make_shared<TransformedCurve>(curve, Transform3());
    FK_CHECK(bound(ExtrusionSurface(curve, Vec3(0., 1., 0.)), image, source).status == Status::Failed);
}

FK_TEST(MappingBoundsTransformedExtrusionUsesPlacedEndpointGapAtSeam) {
    const Plane source{Frame3()};
    const Vec3 direction(0., 1., 0.);
    SurfaceWrapOptions options;
    options.anchor = {2.875, 0.};
    options.normalOffset = .002;
    for (bool closes : {true, false}) {
        const double gap = linearResolution() * (closes ? 2. : .5);
        const double scale = closes ? -.125 : -8.;
        const auto trim = closedExtrusionProfile(true, gap);
        const ExtrusionSurface native(trim, direction);
        const ExtrusionSurface target(std::make_shared<TransformedCurve>(trim,
            Transform3::scaling({}, scale)), direction);
        FK_CHECK(native.isUPeriodic() != closes);
        FK_CHECK(target.isUPeriodic() == closes);
        std::vector<Vec3> poles;
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
            poles.emplace_back(scale * (-.125 + .25 * i / 3.), j / 3., -options.normalOffset);
        const BSplineSurface image(3, 3, clamped(3), clamped(3), 4, 4, poles);
        const auto result = detail::planarMappingResidualBound(source, target, options, 4., 1.,
            image, {0., 1.}, {0., 1.}, budget);
        if (closes) {
            certified(result);
            FK_CHECK_NEAR(target.point(3., .5).x(), scale * gap, 1e-15);
            FK_CHECK(result.upperBound >= std::abs(scale * gap));
        } else FK_CHECK(result.status == Status::Failed);
    }
}

namespace {
BSplineSurface angularConicTaylorImage(double a, double b, double height, double displacement = 0.) {
    constexpr double halfWidth = 0x1p-10;
    // Exact cubic Bernstein coefficients of t, t^2 and t^3 on [-d,d].
    const std::array<double, 4> linear{-1., -1. / 3., 1. / 3., 1.};
    const std::array<double, 4> square{1., -1. / 3., -1. / 3., 1.};
    const std::array<double, 4> cube{-1., 1., -1., 1.};
    const double ratio = a / b;
    std::vector<Vec3> poles;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
        const double t = halfWidth * linear[i];
        const double t2 = halfWidth * halfWidth * square[i];
        const double t3 = halfWidth * halfWidth * halfWidth * cube[i];
        // C=(a*cos(t),b*sin(t)), N=(b*cos(t),a*sin(t))/|...|.
        // Expand C+h*N independently, without calling a curve evaluator.
        poles.emplace_back(a + height - .5 * (a + height * ratio * ratio) * t2 + displacement,
            (b + height * ratio) * t
                + (-b / 6. + height * ratio * (1. / 3. - .5 * ratio * ratio)) * t3,
            -2. + 5. * j / 3.);
    }
    return BSplineSurface(3, 3, clamped(3, -halfWidth, halfWidth), clamped(3, -2., 3.), 4, 4, poles);
}
}

FK_TEST(MappingBoundsNativeAngularConicExtrusionSmallArcAndTwoPiSeam) {
    constexpr double halfWidth = 0x1p-10;
    const Plane source{Frame3()};
    for (bool ellipse : {false, true}) {
        const double a = 2., b = ellipse ? 1. : 2.;
        CurvePtr<3> profile;
        if (ellipse)
            profile = std::make_shared<Ellipse<3>>(Vec3(), Vec3(1., 0., 0.), Vec3(0., 1., 0.), a, b);
        else
            profile = std::make_shared<Circle<3>>(Vec3(), Vec3(1., 0., 0.), Vec3(0., 1., 0.), a);
        const ExtrusionSurface target(profile, Vec3(0., 0., 1.));
        for (double anchor : {0., kTwoPi}) for (double height : {0., .002}) {
            SurfaceWrapOptions options;
            options.anchor = {anchor, 0.};
            options.normalOffset = height;
            const auto image = angularConicTaylorImage(a, b, height);
            const auto result = bound(target, image, source, options, budget,
                {-halfWidth, halfWidth}, {-2., 3.});
            certified(result);
            for (int i = 0; i <= 16; ++i) for (double v : {-2., .5, 3.}) {
                const double u = -halfWidth + 2. * halfWidth * i / 16.;
                const Vec3 expected(a * std::cos(u), b * std::sin(u), v);
                const Vec3 normal = normalized(Vec3(b * std::cos(u), a * std::sin(u), 0.));
                FK_CHECK(distance(target.point(anchor + u, v), expected) <= 3e-15);
                FK_CHECK(distance(target.normal(anchor + u, v), normal) <= 3e-15);
                const double measured = distance(image.point(u, v), expected + height * normal);
                FK_CHECK(measured <= result.upperBound);
                FK_CHECK(measured < budget / 100.);
            }
            // The Taylor error is below 1e-8; a 3e-6 displacement cannot
            // fit the external 1e-6 budget, including at the native seam.
            FK_CHECK(bound(target, angularConicTaylorImage(a, b, height, 3. * budget), source,
                options, budget, {-halfWidth, halfWidth}, {-2., 3.}).status == Status::Failed);
            if (height != 0.)
                FK_CHECK(bound(target, angularConicTaylorImage(a, b, -height), source,
                    options, budget, {-halfWidth, halfWidth}, {-2., 3.}).status == Status::Failed);
        }
    }
}

FK_TEST(MappingBoundsAngularConicObliqueQuarterTurnWithInclinedExtrusion) {
    // A bilinear tangent approximation over a small oblique rectangle. Its
    // error on the ellipse is bounded analytically by max(a,b) * delta^2/2.
    constexpr double half = 0x1p-12;
    const Plane source{Frame3()};
    const Vec3 direction(.6, 0., .8);
    const ExtrusionSurface target(std::make_shared<Ellipse<3>>(Vec3(), Vec3(1, 0, 0), Vec3(0, 1, 0), 3., 2.), direction);
    SurfaceWrapOptions options;
    options.anchor = {-3. * kHalfPi, 1.};
    options.angle = std::atan2(3., 4.);
    std::vector<Vec3> poles;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
        const double s = half * (2. * i / 3. - 1.), t = half * (2. * j / 3. - 1.);
        poles.push_back(Vec3(-3. * (.8 * s - .6 * t), 2., 0.) + (1. + .6 * s + .8 * t) * direction);
    }
    const auto knots = clamped(3, -half, half);
    const BSplineSurface image(3, 3, knots, knots, 4, 4, poles);
    const auto result = bound(target, image, source, options, budget, {-half, half}, {-half, half});
    certified(result);
    const double deviationY = 4. * std::pow(std::sin(.7 * half), 2);
    FK_CHECK(deviationY > 1e-8 && deviationY <= result.upperBound);
    FK_CHECK(bound(target, image, source, options, 1e-8, {-half, half}, {-half, half}).status == Status::Failed);
}

FK_TEST(MappingBoundsAngularConicExtrusionRequiresDefinedNormalAtSeam) {
    // At U=0 the tangent of the XY circle is parallel to the Y extrusion.
    // The zero-height wrap still calls Surface::normal at that interior point.
    constexpr double half = 0x1p-10;
    const ExtrusionSurface target(std::make_shared<Circle<3>>(Vec3(), Vec3(1, 0, 0), Vec3(0, 1, 0), 1.), Vec3(0, 1, 0));
    const Plane source{Frame3()};
    std::vector<Vec3> poles;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
        poles.emplace_back(1., half * (2. * i / 3. - 1.) + j / 3., 0.);
    const BSplineSurface image(3, 3, clamped(3, -half, half), clamped(3), 4, 4, poles);
    // The geometric position error alone is within budget (< half^2/2 plus
    // the cubic sine error). The singular tangent makes the wrap undefined.
    FK_CHECK(bound(target, image, source, {}, budget, {-half, half}).status == Status::Failed);
}

FK_TEST(MappingBoundsTrimmedAngularEllipseCrossesTwoPiWithoutWrappingItsOpenDomain) {
    constexpr double halfWidth = 0x1p-10;
    const auto ellipse = std::make_shared<Ellipse<3>>(Vec3(), Vec3(1., 0., 0.), Vec3(0., 1., 0.), 2., 1.);
    const auto arc = std::make_shared<TrimmedCurve<3>>(ellipse,
        kTwoPi - halfWidth / 2., kTwoPi + halfWidth / 2.);
    const ExtrusionSurface target(arc, Vec3(0., 0., 1.));
    FK_CHECK(!target.isUPeriodic());
    const Plane source{Frame3()};
    SurfaceWrapOptions options;
    options.anchor = {kTwoPi, 0.};
    options.normalOffset = .002;
    const auto image = angularConicTaylorImage(2., 1., options.normalOffset);
    certified(bound(target, image, source, options, budget,
        {-halfWidth / 2., halfWidth / 2.}, {-2., 3.}));
    for (double u : {-halfWidth / 2., 0., halfWidth / 2.}) {
        const Vec3 expected(2. * std::cos(u), std::sin(u), .5);
        FK_CHECK(distance(target.point(kTwoPi + u, .5), expected) <= 3e-15);
    }
    FK_CHECK(bound(target, image, source, options, budget,
        {-halfWidth, halfWidth}, {-2., 3.}).status == Status::Failed);
    // A full turn is not an admissible substitute for this exposed open arc.
    options.anchor = {0., 0.};
    FK_CHECK(bound(target, image, source, options, budget,
        {-halfWidth / 2., halfWidth / 2.}, {-2., 3.}).status == Status::Failed);
}

FK_TEST(MappingBoundsNearlyClosedAngularTrimUsesItsShortExposedPeriod) {
    constexpr double period = 0x1p-26, anchor = .125;
    const auto ellipse = std::make_shared<Ellipse<3>>(Vec3(), Vec3(1., 0., 0.), Vec3(0., 1., 0.), 2., 1.);
    const auto arc = std::make_shared<TrimmedCurve<3>>(ellipse, 0., period);
    FK_CHECK(distance(arc->point(0.), arc->point(period)) < linearResolution());
    const ExtrusionSurface target(arc, Vec3(0., 0., 1.));
    FK_CHECK(target.isUPeriodic());
    FK_CHECK_NEAR(target.uPeriod(), period, 0.);
    const Plane source{Frame3()};
    SurfaceWrapOptions options;
    options.anchor = {anchor, 0.};
    const auto image = angularConicTaylorImage(2., 1., 0.);
    certified(bound(target, image, source, options, budget, {0., period / 2.}, {-2., 3.}));
    for (double u : {0., period / 4., period / 2.}) {
        const Vec3 expected(2. * std::cos(u), std::sin(u), .5);
        FK_CHECK(distance(target.point(anchor + u, .5), expected) <= 1e-15);
        // Reducing by the underlying ellipse period would leave anchor+u
        // unchanged and give a visibly different point on the full ellipse.
        const Vec3 wrong(2. * std::cos(anchor + u), std::sin(anchor + u), .5);
        FK_CHECK(distance(expected, wrong) > .1);
    }
    FK_CHECK(bound(target, angularConicTaylorImage(2., 1., 0., .001), source,
        options, budget, {0., period / 2.}, {-2., 3.}).status == Status::Failed);
}

FK_TEST(MappingBoundsAngularConicExtrusionInclinedLaminaAtZeroHeight) {
    constexpr double d = 0x1p-10;
    const Plane source{Frame3({}, Vec3(-.8, 0., .6), Vec3(.6, 0., .8))};
    const ExtrusionSurface target(std::make_shared<Ellipse<3>>(Vec3(), Vec3(1., 0., 0.), Vec3(0., 1., 0.), 2., 1.),
                                  Vec3(0., 0., 1.));
    const std::array<double, 4> linear{-d, -d/3., d/3., d};
    const std::array<double, 4> square{d*d, -d*d/3., -d*d/3., d*d};
    for (double sign : {1., -1.}) {
        // U=.6*s and h=.8*s. The first two Taylor orders of C+h*N
        // are X=2+.8*s-.36*s², Y=.6*s+.96*s². Flipping h changes the side.
        std::vector<Vec3> poles;
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
            poles.emplace_back(2. + sign * .8 * linear[i] - .36 * square[i],
                               .6 * linear[i] + sign * .96 * square[i], j/3.);
        const BSplineSurface image(3, 3, clamped(3, -d, d), clamped(3), 4, 4, poles);
        for (Interval range : {Interval{0., d}, Interval{-d, d}}) {
            const auto result = bound(target, image, source, {}, budget, range);
            if (sign < 0.) {
                FK_CHECK(result.status == Status::Failed);
                continue;
            }
            certified(result);
            for (double s : {range.lo, 0., range.hi}) {
                const double c = std::cos(.6*s), sn = std::sin(.6*s);
                const auto wanted = Vec3(2.*c, sn, .5) + (.8*s) * normalized(Vec3(c, 2.*sn, 0.));
                FK_CHECK(distance(image.point(s, .5), wanted) <= result.upperBound);
            }
        }
    }
}

FK_TEST(MappingBoundsTransformedAngularConicKeepsWorldExtrusionAndPhysicalNormal) {
    constexpr double half = 0x1p-10, height = .002;
    const Plane source{Frame3()};
    for (double sign : {-1., 1.}) {
        const auto ellipse = std::make_shared<Ellipse<3>>(Vec3(), Vec3(1., 0., 0.), Vec3(0., 1., 0.), 2., 1.);
        const auto innerTrim = std::make_shared<TrimmedCurve<3>>(ellipse, kTwoPi - half, kTwoPi + half);
        const auto shifted = std::make_shared<TransformedCurve>(innerTrim, Transform3::translation(Vec3(1., 2., 3.)));
        const auto outerTrim = std::make_shared<TrimmedCurve<3>>(shifted, kTwoPi - half / 2., kTwoPi + half / 2.);
        const double matrix[3][3]{{sign * 1.5, 0., 0.}, {0., 0., 2.}, {0., .5, 0.}};
        const auto scaled = std::make_shared<TransformedCurve>(outerTrim, Transform3::fromParts(matrix, Vec3()));
        const auto profile = std::make_shared<TransformedCurve>(scaled,
            Transform3::translation(Vec3(-sign * 1.5, -5., -1.)));
        // D belongs to the extrusion in world coordinates. Applying M to D
        // would instead extrude along Z and give a different surface/normal.
        const ExtrusionSurface target(profile, Vec3(0., 1., 0.));
        auto imageAtHeight = [&](double h) {
            const auto local = angularConicTaylorImage(3., .5, -sign * h);
            std::vector<Vec3> poles;
            for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
                const auto p = local.pole(i, j);
                poles.emplace_back(sign * p.x(), 1. + p.z(), p.y());
            }
            return BSplineSurface(3, 3, local.uKnots(), local.vKnots(), 4, 4, poles);
        };
        SurfaceWrapOptions options;
        options.anchor = {kTwoPi, 0.};
        options.normalOffset = height;
        const auto image = imageAtHeight(height);
        const auto result = bound(target, image, source, options, budget, {-half / 2., half / 2.}, {-2., 3.});
        certified(result);
        for (double u : {-half / 2., 0., half / 2.}) for (double v : {-2., .5, 3.}) {
            const Vec3 expected(sign * 3. * std::cos(u), 1. + v, .5 * std::sin(u));
            const Vec3 normal = normalized(Vec3(-std::cos(u), 0., -sign * 6. * std::sin(u)));
            FK_CHECK(distance(target.point(kTwoPi + u, v), expected) <= 5e-15);
            FK_CHECK(distance(target.normal(kTwoPi + u, v), normal) <= 5e-15);
            FK_CHECK(distance(image.point(u, v), expected + height * normal) <= result.upperBound);
        }
        FK_CHECK(bound(target, imageAtHeight(-height), source, options, budget,
            {-half / 2., half / 2.}, {-2., 3.}).status == Status::Failed);
        FK_CHECK(bound(target, image, source, options, budget,
            {-half, half}, {-2., 3.}).status == Status::Failed);
    }
}

FK_TEST(MappingBoundsAngularConicTranslationCancellationIncludesIntermediateRounding) {
    constexpr double translation = 0x1p30, lost = 0x1p-24, half = 0x1p-10;
    const auto ellipse = std::make_shared<Ellipse<3>>(Vec3(lost, 0., 0.),
        Vec3(1., 0., 0.), Vec3(0., 1., 0.), 2., 1.);
    const auto shifted = std::make_shared<TransformedCurve>(ellipse,
        Transform3::translation(Vec3(translation, 0., 0.)));
    const auto restored = std::make_shared<TransformedCurve>(shifted,
        Transform3::translation(Vec3(-translation, 0., 0.)));
    const ExtrusionSurface target(restored, Vec3(0., 0., 1.));
    const auto image = angularConicTaylorImage(2., 1., 0., lost);
    const Plane source{Frame3()};
    // At U=0, C.x=2+2^-24. Adding 2^30 rounds away 2^-24;
    // subtracting 2^30 leaves exactly 2. Algebraic composition misses it.
    FK_CHECK(target.point(0., 0.).x() == 2.);
    FK_CHECK_NEAR(image.point(0., 0.).x(), 2. + lost, 1e-15);
    const double witness = distance(target.point(0., 0.), image.point(0., 0.));
    FK_CHECK(witness > .99 * lost);
    const auto result = bound(target, image, source, {}, 1e-4, {-half, half}, {-2., 3.});
    certified(result, 1e-4);
    FK_CHECK(result.upperBound >= witness);
    FK_CHECK(bound(target, image, source, {}, 1e-8, {-half, half}, {-2., 3.}).status == Status::Failed);
}

FK_TEST(MappingBoundsAngularTrimClosureUsesPhysicalNonuniformScale) {
    constexpr double period = 0x1p-20, anchor = .125;
    const auto ellipse = std::make_shared<Ellipse<3>>(Vec3(), Vec3(1., 0., 0.), Vec3(0., 1., 0.), 2., 1.);
    const auto arc = std::make_shared<TrimmedCurve<3>>(ellipse, 0., period);
    FK_CHECK(distance(arc->point(0.), arc->point(period)) > linearResolution());
    const Plane source{Frame3()};
    for (double scale : {1. / 16., 1.}) {
        const double matrix[3][3]{{1., 0., 0.}, {0., scale, 0.}, {0., 0., 1.}};
        const auto profile = std::make_shared<TransformedCurve>(arc, Transform3::fromParts(matrix, Vec3()));
        const ExtrusionSurface target(profile, Vec3(0., 0., 1.));
        const bool closes = scale < 1.;
        FK_CHECK(target.isUPeriodic() == closes);
        FK_CHECK((distance(profile->point(0.), profile->point(period)) <= linearResolution()) == closes);
        SurfaceWrapOptions options;
        options.anchor = {anchor, 0.};
        const auto result = bound(target, angularConicTaylorImage(2., scale, 0.), source,
            options, budget, {0., period / 4.}, {-2., 3.});
        const double u = period / 4.;
        if (closes) {
            certified(result);
            FK_CHECK_NEAR(target.uPeriod(), period, 0.);
            FK_CHECK(distance(target.point(anchor + u, .5),
                Vec3(2. * std::cos(u), scale * std::sin(u), .5)) <= 1e-15);
        } else {
            FK_CHECK(result.status == Status::Failed);
            FK_CHECK(distance(target.point(anchor + u, .5),
                Vec3(2. * std::cos(u), scale * std::sin(u), .5)) > .1);
        }
    }
}

FK_TEST(MappingBoundsSingularConicProjectionSeparatesRegularAndCollapsedNormal) {
    constexpr double half = 0x1p-10;
    const Plane source{Frame3()};
    const auto circle = std::make_shared<Circle<3>>(Vec3(), Vec3(1., 0., 0.), Vec3(0., 1., 0.), 2.);
    for (bool collapse : {false, true}) {
        // Both maps are singular. Projection onto XY preserves the conic
        // tangent; projection onto X collapses it at the interior U=0 seam.
        const double matrix[3][3]{{1., 0., 0.}, {0., collapse ? 0. : 1., 0.}, {0., 0., 0.}};
        const ExtrusionSurface target(std::make_shared<TransformedCurve>(circle,
            Transform3::fromParts(matrix, Vec3())), Vec3(0., 0., 1.));
        const auto local = angularConicTaylorImage(2., 2., 0.);
        std::vector<Vec3> poles;
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
            const auto p = local.pole(i, j);
            poles.emplace_back(p.x(), collapse ? 0. : p.y(), p.z());
        }
        const BSplineSurface image(3, 3, local.uKnots(), local.vKnots(), 4, 4, poles);
        const auto result = bound(target, image, source, {}, budget, {-half, half}, {-2., 3.});
        if (collapse) {
            std::array<Vec3, 4> derivatives;
            target.evaluate(0., .5, 1, derivatives.data());
            FK_CHECK(distance(derivatives[Surface::derivativeIndex(1, 0, 1)], Vec3()) == 0.);
            FK_CHECK(result.status == Status::Failed);
        } else {
            certified(result);
            FK_CHECK(distance(target.normal(0., .5), Vec3(1., 0., 0.)) <= 1e-15);
        }
    }
}

namespace {
std::array<double, 4> cubicHermitePoles(Interval range, double lo, double hi, double dlo, double dhi) {
    const double step = range.length() / 3.;
    return {lo, lo + step * dlo, hi - step * dhi, hi};
}

BSplineSurface radialHermiteImage(Interval u, Interval v,
        const std::array<double, 4> &radius, const std::array<double, 4> &height, const Vec3 &axis) {
    const auto cosine = cubicHermitePoles(u, std::cos(u.lo), std::cos(u.hi), -std::sin(u.lo), -std::sin(u.hi));
    const auto sine = cubicHermitePoles(u, std::sin(u.lo), std::sin(u.hi), std::cos(u.lo), std::cos(u.hi));
    std::vector<Vec3> poles;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
        poles.push_back(axis + Vec3(radius[j] * cosine[i], radius[j] * sine[i], height[j]));
    return BSplineSurface(3, 3, clamped(3, u.lo, u.hi), clamped(3, v.lo, v.hi), 4, 4, poles);
}
}

FK_TEST(MappingBoundsConicRevolutionTangentsAtPoleAndPositionAcrossSeam) {
    constexpr double half = 0x1p-8, polarRadius = 2., wrongShift = 1e-4;
    const Plane source{Frame3()};
    const Vec3 axis(2., -1., 3.), z(0., 0., 1.), x(1., 0., 0.);
    const Interval u{-half, half}, v{-half, half}, regular{half / 2., half};
    for (double equatorialRadius : {polarRadius, 1.}) {
        CurvePtr<3> meridian;
        if (equatorialRadius == polarRadius)
            meridian = std::make_shared<Circle<3>>(axis, z, x, polarRadius);
        else
            meridian = std::make_shared<Ellipse<3>>(axis, z, x, polarRadius, equatorialRadius);
        const auto radius = cubicHermitePoles(v, equatorialRadius * std::sin(v.lo), equatorialRadius * std::sin(v.hi),
            equatorialRadius * std::cos(v.lo), equatorialRadius * std::cos(v.hi));
        const auto height = cubicHermitePoles(v, polarRadius * std::cos(v.lo), polarRadius * std::cos(v.hi),
            -polarRadius * std::sin(v.lo), -polarRadius * std::sin(v.hi));
        // The exact trigonometric factors have bounded fourth derivatives.
        // Endpoint Hermite interpolation incurs at most (2*half)^4 / 384
        // times the amplitude per factor, before coefficient roundoff.
        const auto image = radialHermiteImage(u, v, radius, height, axis);
        const auto wrong = radialHermiteImage(u, v, radius, height, axis + wrongShift * z);
        for (bool trimmed : {false, true}) {
            CurvePtr<3> profile = meridian;
            if (trimmed) profile = std::make_shared<TrimmedCurve<3>>(meridian, 0., .25);
            const RevolutionSurface target(profile, axis, z);
            const auto result = bound(target, image, source, {}, budget, u, regular);
            certified(result);
            std::array<Vec3, 4> derivatives;
            for (double theta : {u.lo, 0., u.hi}) for (double phi : {0., regular.lo, regular.hi}) {
                const Vec3 radial(std::cos(theta), std::sin(theta), 0.);
                const Vec3 azimuth(-std::sin(theta), std::cos(theta), 0.);
                const Vec3 position = axis + equatorialRadius * std::sin(phi) * radial + polarRadius * std::cos(phi) * z;
                const Vec3 tangentU = equatorialRadius * std::sin(phi) * azimuth;
                const Vec3 tangentV = equatorialRadius * std::cos(phi) * radial - polarRadius * std::sin(phi) * z;
                target.evaluate(theta, phi, 1, derivatives.data());
                FK_CHECK(distance(derivatives[0], position) < 1e-14);
                FK_CHECK(distance(derivatives[Surface::derivativeIndex(1, 0, 1)], tangentU) < 1e-14);
                FK_CHECK(distance(derivatives[Surface::derivativeIndex(0, 1, 1)], tangentV) < 1e-14);
                if (phi > 0.)
                    FK_CHECK(distance(image.point(theta, phi), position) <= result.upperBound + 1e-14);
            }
            FK_CHECK(distance(wrong.point(0., half), target.point(0., half)) > 10. * budget);
            FK_CHECK(bound(target, wrong, source, {}, budget, u, regular).status == Status::Failed);
            // wrapBodyOnSurface evaluates the natural normal even when h=0.
            FK_CHECK(bound(target, image, source, {}, budget, u, {0., half}).status == Status::Failed);
            const Interval negative{-half, -half / 2.};
            const auto below = bound(target, image, source, {}, budget, u, negative);
            if (trimmed)
                FK_CHECK(below.status == Status::Failed);
            else
                certified(below);
        }
    }
}

FK_TEST(MappingBoundsCanonicalConeNormalOffsetAcrossAngularSeam) {
    constexpr double half = 0x1p-8, radius = 2., angle = .5;
    const Plane source{Frame3()};
    const ConicalSurface target(Frame3(), angle, radius);
    const Interval u{-half, half}, v{0., 2. * half};
    const double sa = std::sin(angle), ca = std::cos(angle);
    const auto imageAt = [&](double h) {
        const auto radial = cubicHermitePoles(v, radius + h * ca, radius + v.hi * sa + h * ca, sa, sa);
        const auto axial = cubicHermitePoles(v, -h * sa, v.hi * ca - h * sa, ca, ca);
        return radialHermiteImage(u, v, radial, axial, {});
    };
    for (double h : {-.002, .002}) {
        SurfaceWrapOptions options;
        options.normalOffset = h;
        const auto image = imageAt(h), wrong = imageAt(-h);
        const auto result = bound(target, image, source, options, budget, u, v);
        certified(result);
        for (double theta : {u.lo, 0., u.hi}) for (double t : {v.lo, half, v.hi}) {
            const Vec3 radial(std::cos(theta), std::sin(theta), 0.);
            const Vec3 normal = ca * radial - Vec3(0., 0., sa);
            const Vec3 position = (radius + t * sa) * radial + Vec3(0., 0., t * ca);
            FK_CHECK(distance(target.point(theta, t), position) < 1e-14);
            FK_CHECK(distance(target.normal(theta, t), normal) < 1e-14);
            FK_CHECK(distance(image.point(theta, t), position + h * normal) <= result.upperBound + 1e-14);
        }
        const Vec3 edgeRadial(std::cos(u.lo), std::sin(u.lo), 0.);
        const auto edgePoint = (radius + half * sa + h * ca) * edgeRadial + Vec3(0., 0., half * ca - h * sa);
        FK_CHECK_NEAR(distance(wrong.point(u.lo, half), edgePoint),
            2. * std::abs(h), 1e-14);
        FK_CHECK(bound(target, wrong, source, options, budget, u, v).status == Status::Failed);
    }
}

FK_TEST(MappingBoundsSplineRevolutionPolynomialAndRationalMeridians) {
    constexpr double half = 0x1p-9;
    const Plane source{Frame3()};
    const Vec3 z(0., 0., 1.);
    const Interval u{-half, half}, v{.125, .125 + 2. * half};
    for (bool rational : {false, true}) {
        // For the rational case W=3+3v and H_z=12v. The meridian
        // has constant radius 2, but its axial parameter is nonlinear.
        const std::vector<Vec3> poles{{2., 0., 0.}, {2., 0., rational ? 1. : 1. / 3.},
            {2., 0., rational ? 1.6 : 2. / 3.}, {2., 0., rational ? 2. : 1.}};
        const auto profile = std::make_shared<BSplineCurve<3>>(3, clamped(3), poles,
            rational ? std::vector<double>{3., 4., 5., 6.} : std::vector<double>{});
        const RevolutionSurface target(profile, Vec3(), z);
        const auto axial = [&](double t) { return rational ? 4. * t / (1. + t) : t; };
        const auto axialDerivative = [&](double t) { return rational ? 4. / ((1. + t) * (1. + t)) : 1.; };
        const auto height = cubicHermitePoles(v, axial(v.lo), axial(v.hi), axialDerivative(v.lo), axialDerivative(v.hi));
        for (double h : {0., .002}) {
            SurfaceWrapOptions options;
            options.normalOffset = h;
            const double radius = 2. + h;
            const auto image = radialHermiteImage(u, v, {radius, radius, radius, radius}, height, {});
            const auto result = bound(target, image, source, options, budget, u, v);
            certified(result);
            for (double theta : {u.lo, 0., u.hi}) for (double t : {v.lo, v.lo + half, v.hi}) {
                const Vec3 radial(std::cos(theta), std::sin(theta), 0.);
                const auto exact = 2. * radial + axial(t) * z;
                FK_CHECK(distance(target.point(theta, t), exact) < 1e-14);
                FK_CHECK(distance(target.normal(theta, t), radial) < 1e-14);
                FK_CHECK(distance(image.point(theta, t), exact + h * radial) <= result.upperBound + 1e-14);
            }
        }
    }
}

FK_TEST(MappingBoundsSplineRevolutionFindsNarrowMeridianPeak) {
    constexpr double half = 0x1p-9, center = 3. / 16.;
    const Plane source{Frame3()};
    const Interval u{-half, half}, v{0., 1.};
    const Vec3 z(0., 0., 1.);
    const auto axial = cubicHermitePoles(v, 0., 1., 1., 1.);
    const auto image = radialHermiteImage(u, v, {2., 2., 2., 2.}, axial, {});
    const std::vector<double> knots{0., 0., 0., 0., 46. / 256., 47. / 256.,
        48. / 256., 49. / 256., 50. / 256., 1., 1., 1., 1.};
    for (double peak : {budget / 32., 1e-4}) {
        std::vector<Vec3> poles;
        for (std::size_t i = 0; i < 9; ++i)
            poles.emplace_back(2. + (i == 4 ? 1.5 * peak : 0.), 0.,
                (knots[i + 1] + knots[i + 2] + knots[i + 3]) / 3.);
        const auto profile = std::make_shared<BSplineCurve<3>>(3, knots, poles);
        const RevolutionSurface target(profile, Vec3(), z);
        // The central cardinal cubic contributes 2/3 at V=48/256
        // and zero outside [46/256, 50/256].
        for (double t : {0., .125, .25, .5, .75, 1.})
            FK_CHECK_NEAR(target.point(0., t).x(), 2., 1e-14);
        FK_CHECK_NEAR(target.point(0., center).x() - 2., peak, 1e-14);
        const auto result = bound(target, image, source, {}, budget, u, v);
        if (peak < budget) {
            certified(result);
            FK_CHECK(distance(target.point(0., center), image.point(0., center)) <= result.upperBound + 1e-14);
        } else {
            FK_CHECK(distance(target.point(0., center), image.point(0., center)) > 10. * budget);
            FK_CHECK(result.status == Status::Failed);
        }
    }
}

namespace {
BSplineSurface circularMeridianHermiteImage(Interval u, Interval v, double major, double minor) {
    const auto radius = cubicHermitePoles(v, major + minor * std::cos(v.lo), major + minor * std::cos(v.hi),
        -minor * std::sin(v.lo), -minor * std::sin(v.hi));
    const auto height = cubicHermitePoles(v, minor * std::sin(v.lo), minor * std::sin(v.hi),
        minor * std::cos(v.lo), minor * std::cos(v.hi));
    return radialHermiteImage(u, v, radius, height, {});
}
}

FK_TEST(MappingBoundsRotatedSphereUsesNaturalOffsetAndRejectsPoleAndLatitudeOutsideDomain) {
    constexpr double half = 0x1p-9, radius = 2., offset = .002;
    const Plane source{Frame3()};
    const Vec3 origin(3., -2., 5.);
    // Fixed right-handed permutation: local (x,y,z) becomes world (y,z,x).
    const auto rotated = [](const Vec3 &p) { return Vec3(p.y(), p.z(), p.x()); };
    const SphericalSurface target(Frame3::fromAxes(origin,
        Vec3(0., 0., 1.), Vec3(1., 0., 0.), Vec3(0., 1., 0.)), radius);
    const Interval u{-half, half}, regular{.125, .125 + 2. * half};
    const auto imageAt = [&](Interval v, double h) {
        const auto local = circularMeridianHermiteImage(u, v, 0., radius + h);
        std::vector<Vec3> poles;
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
            poles.push_back(origin + rotated(local.pole(i, j)));
        return BSplineSurface(3, 3, local.uKnots(), local.vKnots(), 4, 4, poles);
    };
    SurfaceWrapOptions options;
    options.normalOffset = offset;
    const auto image = imageAt(regular, offset);
    const auto result = bound(target, image, source, options, budget, u, regular);
    certified(result);
    for (double theta : {u.lo, 0., u.hi}) for (double latitude : {regular.lo, regular.lo + half, regular.hi}) {
        const Vec3 n = rotated(Vec3(std::cos(latitude) * std::cos(theta),
            std::cos(latitude) * std::sin(theta), std::sin(latitude)));
        FK_CHECK(distance(target.normal(theta, latitude), n) < 1e-14);
        FK_CHECK(distance(target.point(theta, latitude), origin + radius * n) < 1e-14);
        FK_CHECK(distance(image.point(theta, latitude), origin + (radius + offset) * n) <= result.upperBound + 1e-14);
    }
    FK_CHECK(bound(target, imageAt(regular, -offset), source, options, budget, u, regular).status == Status::Failed);

    // Both images describe their latitude intervals by the same formula.
    // The first reaches the singular north pole; the second lies strictly
    // outside the sphere's nonperiodic V domain, away from singularity.
    const Interval pole{kHalfPi - 2. * half, kHalfPi};
    const Interval outside{kHalfPi + .125, kHalfPi + .125 + 2. * half};
    FK_CHECK(distance(target.point(0., kHalfPi), origin + rotated(Vec3(0., 0., radius))) < 1e-14);
    FK_CHECK(bound(target, imageAt(pole, 0.), source, {}, budget, u, pole).status == Status::Failed);
    FK_CHECK(bound(target, imageAt(outside, 0.), source, {}, budget, u, outside).status == Status::Failed);
}

FK_TEST(MappingBoundsSpindleTorusUsesSignedRadiusOnInnerBranch) {
    constexpr double half = 0x1p-9, major = 1., minor = 2., offset = .002;
    const Plane source{Frame3()};
    const ToroidalSurface target(Frame3(), major, minor);
    const Interval u{-half, half}, v{kPi - half, kPi + half};
    SurfaceWrapOptions options;
    options.normalOffset = offset;
    // rho = R + r cos(v) < 0 on the inner branch, so Tu x Tv points
    // against (cos(v) cos(u), cos(v) sin(u), sin(v)).
    const auto image = circularMeridianHermiteImage(u, v, major, minor - offset);
    const auto wrong = circularMeridianHermiteImage(u, v, major, minor + offset);
    const auto result = bound(target, image, source, options, budget, u, v);
    certified(result);
    for (double theta : {u.lo, 0., u.hi}) for (double phi : {v.lo, kPi, v.hi}) {
        const Vec3 radial(std::cos(theta), std::sin(theta), 0.);
        const Vec3 n = -std::cos(phi) * radial - Vec3(0., 0., std::sin(phi));
        const Vec3 expected = major * radial - minor * n;
        FK_CHECK(major + minor * std::cos(phi) < 0.);
        FK_CHECK(distance(target.point(theta, phi), expected) < 1e-14);
        FK_CHECK(distance(target.normal(theta, phi), n) < 1e-14);
        FK_CHECK(distance(image.point(theta, phi), expected + offset * n) <= result.upperBound + 1e-14);
    }
    FK_CHECK_NEAR(distance(wrong.point(u.lo, v.lo), image.point(u.lo, v.lo)), 2. * offset, 1e-14);
    FK_CHECK(bound(target, wrong, source, options, budget, u, v).status == Status::Failed);
}

FK_TEST(MappingBoundsObliqueRevolutionWithHeightCrossingZero) {
    constexpr double half = 0x1p-16;
    const Plane source{Frame3({}, Vec3(-.8, 0., .6), Vec3(.6, 0., .8))};
    SurfaceWrapOptions options;
    options.angle = std::atan2(3., 4.);
    const ToroidalSurface target(Frame3(), 2., 1.);
    const Interval range{-half, half};
    for (double sign : {1., -1.}) {
        // First-order Taylor image at the outer equator. The source height
        // is .8*s, and both angular parameters change along both source axes.
        std::vector<Vec3> poles;
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
            const double s = half * (2. * i / 3. - 1.), t = half * (2. * j / 3. - 1.);
            poles.emplace_back(3. + sign * .8*s, 3.*(.48*s - .6*t), .36*s + .8*t);
        }
        const auto knots = clamped(3, range.lo, range.hi);
        const BSplineSurface image(3, 3, knots, knots, 4, 4, poles);
        const auto result = bound(target, image, source, options, budget, range, range);
        if (sign < 0.) {
            FK_CHECK(result.status == Status::Failed);
            continue;
        }
        certified(result);
        for (double s : {-half, 0., half}) for (double t : {-half, 0., half}) {
            const double u = .48*s - .6*t, v = .36*s + .8*t, h = .8*s;
            const Vec3 radial(std::cos(u), std::sin(u), 0.);
            const auto expected = (2. + (1.+h)*std::cos(v))*radial + Vec3(0., 0., (1.+h)*std::sin(v));
            FK_CHECK(distance(image.point(s, t), expected) <= result.upperBound);
        }
    }
}

FK_TEST(MappingBoundsPolynomialImageDegreesOneThroughFive) {
    const Plane source{Frame3()};
    const auto support = flatSurface(2, {-1., 2.}, {-2., 1.});
    const Interval u{-.25, .75}, v{-.75, .25};
    for (int degree : {1, 2, 4, 5}) {
        const auto image = flatSurface(degree, u, v, 4.);
        certified(bound(support, image, source, {}, budget, u, v));
        const Interval beyond{u.lo - .125, u.hi};
        FK_CHECK(bound(support, image, source, {}, budget, beyond, v).status == Status::Failed);
    }
    FK_CHECK(bound(support, flatSurface(6, u, v), source, {}, budget, u, v).status == Status::Unsupported);
}

FK_TEST(MappingBoundsMixedDegreeImageAtUnequalInteriorKnots) {
    constexpr int pu = 5, pv = 2;
    const Interval u{-.25, .75}, v{-.75, .25};
    auto uk = clamped(pu, u.lo, u.hi), vk = clamped(pv, v.lo, v.hi);
    uk.insert(uk.begin() + pu + 1, .125);
    vk.insert(vk.begin() + pv + 1, -.5);
    const auto build = [&](double delta) {
        std::vector<Vec3> poles;
        for (int i = 0; i < pu + 2; ++i) for (int j = 0; j < pv + 2; ++j) {
            double x = 0.;
            for (int k = 1; k <= pu; ++k) x += uk[i + k];
            const double y = .5 * (vk[j + 1] + vk[j + 2]);
            poles.emplace_back(x / pu, y, (i == 3 && j == 1) ? delta : 0.);
        }
        return BSplineSurface(pu, pv, uk, vk, pu + 2, pv + 2, poles);
    };
    const Plane source{Frame3()}, support{Frame3()};
    certified(bound(support, build(0.), source, {}, budget, u, v));
    const auto badImage = build(.001);
    FK_CHECK(badImage.point(.125, -.5).z() > budget);
    FK_CHECK(bound(support, badImage, source, {}, budget, u, v).status == Status::Failed);
}

FK_TEST(MappingBoundsQuinticImageAcrossCylinderSeamWithOffset) {
    constexpr double radius = 10., phase = 1. / 32., height = .02, cap = 2e-8;
    const Plane source{Frame3()};
    const CylindricalSurface support(Frame3(), radius);
    SurfaceWrapOptions options;
    options.anchor = {kTwoPi - .5 * phase, 0.};
    options.normalOffset = height;
    const auto bernstein = [](const std::array<double, 6> &power, int i) {
        double value = power[0], ratio = 1.;
        for (int k = 1; k <= i; ++k) {
            ratio *= double(i - k + 1) / (6 - k);
            value += ratio * power[k];
        }
        return value;
    };
    const double p2 = phase * phase, p4 = p2 * p2;
    const std::array<double, 6> x{1., 0., -.5 * p2, 0., p4 / 24., 0.};
    const std::array<double, 6> y{0., phase, 0., -phase * p2 / 6., 0., phase * p4 / 120.};
    const double c = std::cos(options.anchor.x()), s = std::sin(options.anchor.x());
    std::vector<Vec3> poles;
    for (int i = 0; i <= 5; ++i) for (int j = 0; j <= 1; ++j) {
        const double bx = bernstein(x, i), by = bernstein(y, i);
        poles.emplace_back((radius + height) * (c * bx - s * by), (radius + height) * (s * bx + c * by), j);
    }
    const BSplineSurface image(5, 1, clamped(5), clamped(1), 6, 2, poles);
    certified(detail::planarMappingResidualBound(source, support, options, 1. / phase, 1.,
        image, {0., 1.}, {0., 1.}, cap), cap);
    for (double u : {0., .5, 1.}) {
        const double angle = options.anchor.x() + u * phase;
        const Vec3 expected((radius + height) * std::cos(angle), (radius + height) * std::sin(angle), .25);
        FK_CHECK(distance(image.point(u, .25), expected) < cap);
    }
}

FK_TEST(MappingBoundsCertifiesQuinticHermiteFit) {
    constexpr double cap = 2e-8;
    const auto shape = [](double u, double v) { return Vec3(u, v, std::pow(u, 5) / 32. + v * v / 64.); };
    const auto jet = [&](double u, double v, int, int) -> detail::MappingJet {
        return {shape(u, v), Vec3(1., 0., 5. * std::pow(u, 4) / 32.),
                Vec3(0., 1., v / 32.), Vec3()};
    };
    double sampled = -1.;
    const auto image = detail::fitMappingSurface({0., .375, 1.}, {0., .625, 1.}, shape, jet, cap, sampled, .001, 5);
    const auto *spline = dynamic_cast<const BSplineSurface *>(image.get());
    FK_CHECK(spline && spline->uDegree() == 5 && spline->vDegree() == 5);
    std::vector<Vec3> poles;
    for (int i = 0; i < 6; ++i) for (int j = 0; j < 3; ++j)
        poles.emplace_back(i / 5., j / 2., (i == 5 ? 1. / 32. : 0.) + (j == 2 ? 1. / 64. : 0.));
    const BSplineSurface target(5, 2, clamped(5), clamped(2), 6, 3, poles);
    const Plane source{Frame3()};
    const auto proof = bound(target, *image, source, {}, cap);
    certified(proof, cap);
    FK_CHECK(distance(image->point(.625, .1875), shape(.625, .1875)) <= cap);
}

namespace {
BSplineSurface rationalChart(double endWeight, double height = 0., double bump = 0., double gauge = 1.) {
    return BSplineSurface(1, 1, clamped(1), clamped(1), 2, 2,
        {{0., 0., height}, {0., 1., height}, {1., 0., height}, {1., 1., height + bump}},
        {gauge, gauge, gauge * endWeight, gauge * endWeight});
}
}

FK_TEST(MappingBoundsRationalImageOverAnalyticAndSplinePlanes) {
    const Plane plane{Frame3()};
    const auto target = flatSurface(2);
    const auto image = [](double error) {
        std::vector<Vec3> poles;
        std::vector<double> weights;
        const std::array<double, 3> coordinate{0., .4, 1.};
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) {
            // Division by the nonconstant weight recovers (u,v).
            poles.emplace_back(coordinate[i], coordinate[j], .125 + (i == 1 && j == 1 ? error : 0.));
            weights.push_back((1. + .25 * i) * (1. + .25 * j));
        }
        return BSplineSurface(2, 2, clamped(2), clamped(2), 3, 3, poles, weights);
    };
    SurfaceWrapOptions options;
    options.normalOffset = .125;
    for (const Surface *support : {static_cast<const Surface *>(&plane), static_cast<const Surface *>(&target)}) {
        certified(bound(*support, image(0.), plane, options));
        const auto bad = image(.001);
        FK_CHECK(bad.point(.5, .5).z() - .125 > budget);
        FK_CHECK(bound(*support, bad, plane, options).status == Status::Failed);
    }
}

FK_TEST(MappingBoundsRationalImageAndRationalSupportWithDifferentWeightGauges) {
    const Plane plane{Frame3()};
    const auto target = rationalChart(2.);
    const auto image = rationalChart(2., -.125, 0., 16.);
    SurfaceWrapOptions options;
    options.normalOffset = -.125;
    FK_CHECK_NEAR(image.point(.5, .5).x(), 2. / 3., 1e-14);
    certified(bound(target, image, plane, options));
    FK_CHECK(bound(target, rationalChart(2., -.125, .001), plane, options).status == Status::Failed);
}

FK_TEST(MappingBoundsRationalImageOverRationalProjectionAndRationalSupport) {
    const auto source = rationalChart(1.5, .0625);
    const auto target = rationalChart(2.);
    const auto image = rationalChart(3., .1875, 0., .125);
    SurfaceWrapOptions options;
    options.normalOffset = .125;
    // Composition of the two fractional linear maps in U gives 3u/(1+2u).
    FK_CHECK_NEAR(image.point(.5, .25).x(), .75, 1e-14);
    certified(bound(target, image, source, options));
    certified(bound(Plane{Frame3()}, rationalChart(1.5, .1875), source, options));
    FK_CHECK(bound(target, rationalChart(3., .1875, .001), source, options).status == Status::Failed);
}

FK_TEST(MappingBoundsRationalImageOnCurvedRationalSupportWithOffset) {
    const auto cylinder = [](double radius) {
        return BSplineSurface(2, 1, clamped(2), clamped(1), 3, 2,
            {{radius,0.,0.}, {radius,0.,1.}, {radius,radius,0.},
             {radius,radius,1.}, {0.,radius,0.}, {0.,radius,1.}},
            {1.,1.,std::sqrt(.5),std::sqrt(.5),1.,1.});
    };
    const Plane source{Frame3()};
    const auto target = cylinder(2.);
    const auto image = cylinder(2.03125);
    SurfaceWrapOptions options;
    options.normalOffset = .03125;
    const Interval u{.4375, .5625}, v{.375, .40625};
    for (double a : {u.lo, .5, u.hi}) {
        const auto p = target.point(a, .4);
        const Vec3 radial = normalized(Vec3(p.x(), p.y(), 0.));
        FK_CHECK(distance(image.point(a, .4), p + options.normalOffset * radial) <= 1e-13);
    }
    certified(bound(target, image, source, options, budget, u, v));
    FK_CHECK(bound(target, cylinder(2.032), source, options, budget, u, v).status == Status::Failed);
}

namespace {
constexpr double rationalArcHalfWidth = 0x1p-7;
constexpr Interval rationalArcU{-rationalArcHalfWidth, rationalArcHalfWidth};
constexpr Interval rationalArcV{-2., 3.};
constexpr double rationalArcCap = 1e-7;

BSplineSurface rationalAngularArc(double a, double b, double gauge) {
    const double c = std::cos(rationalArcHalfWidth), s = std::sin(rationalArcHalfWidth);
    return BSplineSurface(2, 1, clamped(2, rationalArcU.lo, rationalArcU.hi),
        clamped(1, rationalArcV.lo, rationalArcV.hi), 3, 2,
        {{a * c, -b * s, rationalArcV.lo}, {a * c, -b * s, rationalArcV.hi},
         {a / c, 0., rationalArcV.lo}, {a / c, 0., rationalArcV.hi},
         {a * c, b * s, rationalArcV.lo}, {a * c, b * s, rationalArcV.hi}},
        {gauge, gauge, gauge * c, gauge * c, gauge, gauge});
}

void checkRationalAngularArc(const Surface &target, double a, double b, double height) {
    const Plane source{Frame3()};
    const auto image = rationalAngularArc(a, b, 8.);
    for (double anchor : {0., kTwoPi}) {
        SurfaceWrapOptions options;
        options.anchor = {anchor, 0.};
        options.normalOffset = height;
        const auto result = bound(target, image, source, options, rationalArcCap, rationalArcU, rationalArcV);
        certified(result, rationalArcCap);
        double halfArcResidual = 0.;
        for (int i = -8; i <= 8; ++i) {
            const double t = i / 8., u = rationalArcHalfWidth * t, v = .25;
            // The quadratic rational arc has a linear tangent-half-angle
            // parameter. The native support instead uses a linear angle.
            const double angle = 2. * std::atan(t * std::tan(rationalArcHalfWidth / 2.));
            const Vec3 expected(a * std::cos(u), b * std::sin(u), v);
            const Vec3 arcPoint(a * std::cos(angle), b * std::sin(angle), v);
            FK_CHECK(distance(image.point(u, v), arcPoint) <= 5e-15);
            FK_CHECK(distance(image.point(u, v), expected) <= result.upperBound);
            if (i == 4) halfArcResidual = distance(arcPoint, expected);
        }
        // Both endpoints agree. The interior reparameterization error alone
        // exceeds this budget even on the native seam.
        FK_CHECK(halfArcResidual > 1e-8);
        FK_CHECK(bound(target, image, source, options, 1e-8, rationalArcU, rationalArcV).status == Status::Failed);
        if (height != 0.) {
            options.normalOffset = -height;
            FK_CHECK(bound(target, image, source, options, rationalArcCap, rationalArcU,
                rationalArcV).status == Status::Failed);
        }
    }
}
}

FK_TEST(MappingBoundsRationalImageOverNativeCylinderAcrossSeamWithOffset) {
    constexpr double radius = 2., offset = .03125;
    const CylindricalSurface target(Frame3(), radius);
    checkRationalAngularArc(target, radius + offset, radius + offset, offset);
}

FK_TEST(MappingBoundsRationalImageOverNativeEllipticExtrusionAcrossSeam) {
    constexpr double a = 3., b = 2.;
    const auto profile = std::make_shared<Ellipse<3>>(Vec3(), Vec3(1., 0., 0.), Vec3(0., 1., 0.), a, b);
    const ExtrusionSurface target(profile, Vec3(0., 0., 1.));
    checkRationalAngularArc(target, a, b, 0.);
}

namespace {
struct RationalArcPoles {
    std::array<double, 3> cosine, sine, weight;
};

RationalArcPoles rationalArcPoles(Interval angle) {
    const double middle = (angle.lo + angle.hi) / 2.;
    const double weight = std::cos(angle.length() / 2.);
    return {
        {std::cos(angle.lo), std::cos(middle) / weight, std::cos(angle.hi)},
        {std::sin(angle.lo), std::sin(middle) / weight, std::sin(angle.hi)},
        {1., weight, 1.}
    };
}

BSplineSurface rationalCircularMeridianImage(Interval u, Interval v,
        double major, double minor, const Frame3 &frame) {
    const auto azimuth = rationalArcPoles(u);
    const auto meridian = rationalArcPoles(v);
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) {
        const double r = major + minor * meridian.cosine[j];
        poles.push_back(frame.toGlobal(Vec3(r * azimuth.cosine[i], r * azimuth.sine[i],
            minor * meridian.sine[j])));
        weights.push_back(8. * azimuth.weight[i] * meridian.weight[j]);
    }
    return BSplineSurface(2, 2, clamped(2, u.lo, u.hi), clamped(2, v.lo, v.hi), 3, 3, poles, weights);
}
}

FK_TEST(MappingBoundsRationalImageOnCanonicalConeWithRationalProjection) {
    constexpr double half = 0x1p-10, radius = 2., angle = .5;
    constexpr double height = .03125, offset = -.015625, cap = 2e-8;
    const Interval u{-half, half}, v{.25, .5};
    const auto uk = clamped(1, u.lo, u.hi), vk = clamped(1, v.lo, v.hi);
    // The chart is linear in u and maps normalized s in V to 2s/(1+s).
    const BSplineSurface source(1, 1, uk, vk, 2, 2,
        {{u.lo, v.lo, height}, {u.lo, v.hi, height}, {u.hi, v.lo, height}, {u.hi, v.hi, height}},
        {1., 2., 1., 2.});
    const ConicalSurface target(Frame3(), angle, radius);
    const double sa = std::sin(angle), ca = std::cos(angle);
    const auto azimuth = rationalArcPoles(u);
    const auto imageAt = [&](double h) {
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 2; ++j) {
            const double t = j == 0 ? v.lo : v.hi;
            const double r = radius + t * sa + h * ca;
            poles.emplace_back(r * azimuth.cosine[i], r * azimuth.sine[i], t * ca - h * sa);
            weights.push_back(8. * azimuth.weight[i] * (1. + j));
        }
        return BSplineSurface(2, 1, clamped(2, u.lo, u.hi), vk, 3, 2, poles, weights);
    };
    SurfaceWrapOptions options;
    options.normalOffset = offset;
    const auto image = imageAt(height + offset);
    const auto result = bound(target, image, source, options, cap, u, v);
    certified(result, cap);
    for (double theta : {u.lo, -.5 * half, .5 * half, u.hi}) for (double s : {0., .25, .75, 1.}) {
        const double t = v.lo + v.length() * 2. * s / (1. + s);
        const auto expected = target.point(theta, t) + (height + offset) * target.normal(theta, t);
        FK_CHECK(distance(image.point(theta, v.lo + v.length() * s), expected) <= result.upperBound + 1e-14);
    }
    const auto wrong = imageAt(height - offset);
    FK_CHECK(distance(wrong.point(u.lo, v.lo), image.point(u.lo, v.lo)) > 10. * cap);
    FK_CHECK(bound(target, wrong, source, options, cap, u, v).status == Status::Failed);
}

FK_TEST(MappingBoundsRationalImageOnRotatedCanonicalSphere) {
    constexpr double half = 0x1p-10, radius = 2., offset = .015625, cap = 2e-8;
    const Plane source{Frame3()};
    const Vec3 origin(3., -2., 5.);
    const Frame3 frame = Frame3::fromAxes(origin, Vec3(0., 0., 1.), Vec3(1., 0., 0.), Vec3(0., 1., 0.));
    const SphericalSurface target(frame, radius);
    const Interval u{-half, half}, v{.25 - half, .25 + half};
    SurfaceWrapOptions options;
    options.normalOffset = offset;
    const auto image = rationalCircularMeridianImage(u, v, 0., radius + offset, frame);
    const auto result = bound(target, image, source, options, cap, u, v);
    certified(result, cap);
    for (double theta : {u.lo, -.5 * half, .5 * half, u.hi})
        for (double phi : {v.lo, .25 - .5 * half, .25 + .5 * half, v.hi}) {
            const auto expected = target.point(theta, phi) + offset * target.normal(theta, phi);
            FK_CHECK(distance(image.point(theta, phi), expected) <= result.upperBound + 1e-14);
        }
    const auto wrong = rationalCircularMeridianImage(u, v, 0., radius - offset, frame);
    FK_CHECK(distance(wrong.point(u.lo, v.lo), image.point(u.lo, v.lo)) > 10. * cap);
    FK_CHECK(bound(target, wrong, source, options, cap, u, v).status == Status::Failed);
}

FK_TEST(MappingBoundsRationalImageOnCanonicalSpindleTorusUsesSignedOffset) {
    constexpr double half = 0x1p-10, major = 1., minor = 2., offset = .015625, cap = 2e-8;
    const Plane source{Frame3()};
    const ToroidalSurface target(Frame3(), major, minor);
    const Interval u{-half, half}, v{kPi - half, kPi + half};
    SurfaceWrapOptions options;
    options.normalOffset = offset;
    // The signed radius is negative here, so the offset reduces the minor radius.
    const auto image = rationalCircularMeridianImage(u, v, major, minor - offset, Frame3());
    const auto result = bound(target, image, source, options, cap, u, v);
    certified(result, cap);
    for (double theta : {u.lo, -.5 * half, .5 * half, u.hi})
        for (double phi : {v.lo, kPi - .5 * half, kPi + .5 * half, v.hi}) {
            const auto expected = target.point(theta, phi) + offset * target.normal(theta, phi);
            FK_CHECK(distance(image.point(theta, phi), expected) <= result.upperBound + 1e-14);
        }
    const auto wrong = rationalCircularMeridianImage(u, v, major, minor + offset, Frame3());
    FK_CHECK(distance(wrong.point(u.lo, v.lo), image.point(u.lo, v.lo)) > 10. * cap);
    FK_CHECK(bound(target, wrong, source, options, cap, u, v).status == Status::Failed);
}

FK_TEST(MappingBoundsCanonicalRationalQuinticImageOfCoupledQuarticAngles) {
    constexpr int sourceDegree = 4, imageDegree = 5;
    constexpr double width = 0x1p-15, offset = .03125, cap = 2e-8;
    const Frame3 frame = Frame3::fromAxes(Vec3(3., -2., 5.),
        Vec3(0., 0., 1.), Vec3(1., 0., 0.), Vec3(0., 1., 0.));
    const SphericalSurface sphere(frame, 2.);
    const ToroidalSurface torus(frame, 1., 2.);
    SurfaceWrapOptions options;
    options.normalOffset = offset;
    for (const bool spindle : {false, true}) {
        const Surface &target = spindle ? static_cast<const Surface &>(torus) : sphere;
        const double latitude = spindle ? kPi : .25;
        std::vector<Vec3> sourcePoles;
        std::vector<double> sourceWeights;
        // The common denominator and both angle numerators vary in both
        // parameters, with a genuine quartic term in each.
        for (int i = 0; i <= sourceDegree; ++i) for (int j = 0; j <= sourceDegree; ++j) {
            const double u = .5 * i - 1., v = .5 * j - 1.;
            const bool corner = i == sourceDegree && j == sourceDegree;
            sourcePoles.emplace_back(width * (u + v / 4. + (corner ? .125 : 0.)),
                latitude + width * (v - u / 4. - (corner ? .125 : 0.)), 0.);
            sourceWeights.push_back(corner ? 1.25 : 1.);
        }
        const BSplineSurface source(sourceDegree, sourceDegree, clamped(sourceDegree), clamped(sourceDegree),
            sourceDegree + 1, sourceDegree + 1, sourcePoles, sourceWeights);
        const auto imageAt = [&](double height, double bump = 0.) {
            // Linearize the offset carrier at (0, latitude). The small angle
            // window keeps the quadratic error below cap. The spindle's
            // negative signed radius reverses the normal.
            const double minor = 2. + (spindle ? -height : height);
            const double r = (spindle ? 1. : 0.) + minor * std::cos(latitude);
            const Vec3 position = frame.toGlobal(Vec3(r, 0., minor * std::sin(latitude)));
            const Vec3 du = r * frame.yDir();
            const Vec3 dv = minor * (-std::sin(latitude) * frame.xDir() + std::cos(latitude) * frame.zDir());
            std::vector<Vec3> poles;
            std::vector<double> weights;
            // Multiply the homogeneous controls by (1+u/4)(1+v/4)
            // to give a degree-five rational image on each axis.
            for (int i = 0; i <= imageDegree; ++i) for (int j = 0; j <= imageDegree; ++j) {
                Vec3 numerator;
                double weight = 0.;
                for (int a = 0; a <= 1; ++a) for (int b = 0; b <= 1; ++b) {
                    const int k = i - a, l = j - b;
                    if (k < 0 || l < 0 || k > sourceDegree || l > sourceDegree) continue;
                    const double uBlend = a ? 1.25 * i / imageDegree : 1. - double(i) / imageDegree;
                    const double vBlend = b ? 1.25 * j / imageDegree : 1. - double(j) / imageDegree;
                    const auto index = std::size_t(k * (sourceDegree + 1) + l);
                    const double w = uBlend * vBlend * sourceWeights[index];
                    const Vec3 &angles = sourcePoles[index];
                    numerator += w * (position + angles.x() * du + (angles.y() - latitude) * dv);
                    weight += w;
                }
                poles.push_back(numerator / weight + (i == 2 && j == 3 ? bump : 0.) * frame.xDir());
                weights.push_back(weight);
            }
            return BSplineSurface(imageDegree, imageDegree, clamped(imageDegree), clamped(imageDegree),
                imageDegree + 1, imageDegree + 1, poles, weights);
        };
        const auto image = imageAt(offset);
        const auto expected = [&](double u, double v) {
            const auto angles = source.point(u, v);
            return target.point(angles.x(), angles.y()) + offset * target.normal(angles.x(), angles.y());
        };
        FK_CHECK(source.isRational() && image.isRational());
        const auto result = bound(target, image, source, options, cap);
        certified(result, cap);
        for (double u : {0., .25, .5, .75, 1.}) for (double v : {0., .25, .5, .75, 1.})
            FK_CHECK(distance(image.point(u, v), expected(u, v)) <= result.upperBound + 1e-14);
        for (const auto &wrong : {imageAt(-offset), imageAt(offset, 1e-5)}) {
            FK_CHECK(distance(wrong.point(.5, .5), expected(.5, .5)) > 10. * cap);
            FK_CHECK(bound(target, wrong, source, options, cap).status == Status::Failed);
        }
    }
}

FK_TEST(MappingBoundsRationalImageOverRationalSplineExtrusionAcrossProfileKnot) {
    const Plane source{Frame3()};
    const std::vector<double> uKnots{0., 0., .5, 1., 1.};
    const std::vector<Vec3> curvePoles{{0., 0., 0.}, {.5, 0., .25}, {1., 0., -.25}};
    const std::vector<double> curveWeights{1., 2., 4.};
    const auto profile = std::make_shared<BSplineCurve<3>>(1, uKnots, curvePoles, curveWeights);
    const ExtrusionSurface target(profile, Vec3(0., 0., 1.));
    constexpr double offset = .03125, defect = .001;
    const auto imageAt = [&](double height, bool rationalV, double bump = 0.) {
        std::vector<Vec3> poles;
        std::vector<double> weights;
        // In V, (1+v/2)*v has quadratic Bernstein coefficients
        // {0, .5, 1.5}. Dividing by the weights {1, 1.25, 1.5}
        // gives {0, .4, 1}, so the image denominator is genuinely bivariate.
        const std::array<double, 3> axial{0., rationalV ? 2. / 3. : .4, 1.};
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) {
            const Vec3 &pole = curvePoles[i];
            poles.emplace_back(pole.x(), -height + (i == 1 && j == 1 ? bump : 0.),
                pole.z() + axial[j] - 2.);
            weights.push_back(8. * curveWeights[i] * (1. + (rationalV ? .5 : .25) * j));
        }
        return BSplineSurface(1, 2, uKnots, clamped(2), 3, 3, poles, weights);
    };
    FK_CHECK(profile->weights().front() != profile->weights().back());
    FK_CHECK(!target.isUPeriodic());
    const Interval uRange{.125, .875};
    const BSplineSurface rationalSource(1, 1, clamped(1), clamped(1), 2, 2,
        {{0.,0.,0.}, {0.,1.,0.}, {1.,0.,0.}, {1.,1.,0.}}, {1.,2.,1.,2.});
    for (bool rationalV : {false, true}) for (double height : {-offset, offset}) {
        const Surface &chart = rationalV ? static_cast<const Surface &>(rationalSource) : source;
        SurfaceWrapOptions options;
        options.anchor = {0., -2.};
        options.normalOffset = height;
        const auto image = imageAt(height, rationalV);
        const auto result = bound(target, image, chart, options, budget, uRange);
        certified(result);
        for (double u : {uRange.lo, .375, .5, .625, uRange.hi}) for (double v : {0., .5, 1.}) {
            // Each rational linear span has endpoint weight ratio 2.
            // Its x tangent stays positive through the axial kink at u=.5,
            // so C'(u) cross +Z gives the natural normal -Y on both sides.
            const bool left = u <= .5;
            const double t = left ? 2. * u : 2. * u - 1.;
            const double q = 2. * t / (1. + t);
            const double z = (rationalV ? 2. * v / (1. + v) : v) - 2.;
            const Vec3 expected(left ? .5 * q : .5 + .5 * q, -height,
                (left ? .25 * q : .25 - .5 * q) + z);
            FK_CHECK(distance(target.normal(u, z), Vec3(0., -1., 0.)) <= 1e-14);
            const double measured = distance(image.point(u, v), expected);
            FK_CHECK(measured <= 1e-14);
            FK_CHECK(measured <= result.upperBound);
        }
        const auto opposite = imageAt(-height, rationalV);
        FK_CHECK_NEAR(distance(opposite.point(.5, .5), image.point(.5, .5)), 2. * offset, 1e-14);
        FK_CHECK(bound(target, opposite, chart, options, budget, uRange).status == Status::Failed);

        const auto bumped = imageAt(height, rationalV, defect);
        // At the profile knot and the middle of V, exactly half of the
        // rational basis weight belongs to the perturbed pole.
        FK_CHECK_NEAR(distance(bumped.point(.5, .5), image.point(.5, .5)), .5 * defect, 1e-14);
        FK_CHECK(bound(target, bumped, chart, options, budget, uRange).status == Status::Failed);
    }
}

namespace {
BSplineSurface rationalExplicitMeridianImage(Interval u, Interval v, int degree,
        const std::vector<Vec3> &meridianPoles, const std::vector<double> &meridianWeights) {
    const auto arc = rationalArcPoles(u);
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (int i = 0; i < 3; ++i) for (int j = 0; j <= degree; ++j) {
        const auto &p = meridianPoles[j];
        poles.emplace_back(p.x() * arc.cosine[i], p.x() * arc.sine[i], p.z());
        weights.push_back(8. * arc.weight[i] * meridianWeights[j]);
    }
    return BSplineSurface(2, degree, clamped(2, u.lo, u.hi), clamped(degree, v.lo, v.hi),
        3, degree + 1, poles, weights);
}
}

FK_TEST(MappingBoundsRationalImageOnExplicitLineRevolution) {
    constexpr double half = 0x1p-10, offset = .015625, cap = 2e-8;
    const Plane source{Frame3()};
    const Vec3 axis(0., 0., 1.);
    const auto line = std::make_shared<Line<3>>(Vec3(2., 0., 1.), Vec3(.6, 0., .8));
    const auto trimmed = std::make_shared<TrimmedCurve<3>>(line, -.25, .75);
    const RevolutionSurface target(trimmed, Vec3(), axis);
    const Interval u{-half, half}, v{0., .5};
    const auto imageAt = [&](Interval range, double h) {
        return rationalExplicitMeridianImage(u, range, 1,
            {{2. + .6 * range.lo + .8 * h, 0., 1. + .8 * range.lo - .6 * h},
             {2. + .6 * range.hi + .8 * h, 0., 1. + .8 * range.hi - .6 * h}}, {1., 1.});
    };
    SurfaceWrapOptions options;
    options.normalOffset = offset;
    const auto image = imageAt(v, offset);
    const auto result = bound(target, image, source, options, cap, u, v);
    certified(result, cap);
    for (double theta : {u.lo, -.5 * half, .5 * half, u.hi}) for (double t : {v.lo, .25, v.hi}) {
        const Vec3 radial(std::cos(theta), std::sin(theta), 0.);
        const Vec3 p = (2. + .6 * t) * radial + (1. + .8 * t) * axis;
        const Vec3 n = .8 * radial - .6 * axis;
        FK_CHECK(distance(target.point(theta, t), p) <= 1e-14);
        FK_CHECK(distance(target.normal(theta, t), n) <= 1e-14);
        FK_CHECK(distance(image.point(theta, t), p + offset * n) <= result.upperBound + 1e-14);
    }
    const auto wrong = imageAt(v, -offset);
    FK_CHECK(distance(wrong.point(u.lo, v.lo), image.point(u.lo, v.lo)) > 10. * cap);
    FK_CHECK(bound(target, wrong, source, options, cap, u, v).status == Status::Failed);
    const Interval outside{.8125, .875};
    FK_CHECK(bound(target, imageAt(outside, offset), source, options, cap, u, outside).status == Status::Failed);
}

FK_TEST(MappingBoundsRationalImageOnKnotSplitRationalMeridian) {
    constexpr double half = 0x1p-10, offset = -.015625, cap = 2e-8, knot = .375;
    const Plane source{Frame3()};
    const Vec3 axis(0., 0., 1.);
    const Interval u{-half, half}, v{0., 1.};
    const std::vector<double> weights{1., 1.5, 2.};
    const std::vector<Vec3> poles{{2., 0., 0.}, {2.25, 0., 1. / 3.}, {2.375, 0., .5}};
    const BSplineCurve<3> unsplit(2, clamped(2), poles, weights);
    const auto profile = std::make_shared<BSplineCurve<3>>(unsplit.insertKnot(knot));
    const RevolutionSurface target(profile, Vec3(), axis);
    const auto imageAt = [&](double middleHeightError) {
        auto shifted = poles;
        // The straight meridian has unit tangent (3/5, 0, 4/5), even after
        // rational reparameterization, so its normal offset is a translation.
        for (auto &pole : shifted) pole += Vec3(.8 * offset, 0., -.6 * offset);
        shifted[1] += middleHeightError * axis;
        return rationalExplicitMeridianImage(u, v, 2, shifted, weights);
    };
    SurfaceWrapOptions options;
    options.normalOffset = offset;
    const auto image = imageAt(0.);
    const auto result = bound(target, image, source, options, cap, u, v);
    certified(result, cap);
    for (double theta : {u.lo, -.5 * half, .5 * half, u.hi})
        for (double t : {v.lo, .25, knot, .625, v.hi}) {
            const double parameter = 2. * t / (1. + t);
            const Vec3 radial(std::cos(theta), std::sin(theta), 0.);
            const Vec3 p = (2. + .375 * parameter) * radial + (.5 * parameter) * axis;
            const Vec3 n = .8 * radial - .6 * axis;
            FK_CHECK(distance(target.point(theta, t), p) <= 1e-14);
            FK_CHECK(distance(target.normal(theta, t), n) <= 1e-14);
            FK_CHECK(distance(image.point(theta, t), p + offset * n) <= result.upperBound + 1e-14);
        }
    const auto wrong = imageAt(.001);
    FK_CHECK(distance(wrong.point(0., v.lo), image.point(0., v.lo)) <= 1e-14);
    FK_CHECK(distance(wrong.point(0., v.hi), image.point(0., v.hi)) <= 1e-14);
    FK_CHECK(distance(wrong.point(0., knot), image.point(0., knot)) > 10. * cap);
    FK_CHECK(bound(target, wrong, source, options, cap, u, v).status == Status::Failed);
}

FK_TEST(MappingBoundsRationalImageOnExplicitTrimmedEllipticMeridian) {
    constexpr double half = 0x1p-10, cap = 2e-8;
    const Plane source{Frame3()};
    const Vec3 axis(0., 0., 1.);
    const auto ellipse = std::make_shared<Ellipse<3>>(Vec3(3., 0., 0.), Vec3(1., 0., 0.), axis, 1.25, .625);
    const auto trimmed = std::make_shared<TrimmedCurve<3>>(ellipse, .125, .5);
    const RevolutionSurface target(trimmed, {}, axis);
    const Interval u{-half, half}, v{.25 - half, .25 + half};
    const auto meridian = rationalArcPoles(v);
    std::vector<Vec3> poles;
    for (int j = 0; j < 3; ++j)
        poles.emplace_back(3. + 1.25 * meridian.cosine[j], 0., .625 * meridian.sine[j]);
    const std::vector<double> weights(meridian.weight.begin(), meridian.weight.end());
    const auto image = rationalExplicitMeridianImage(u, v, 2, poles, weights);
    SurfaceWrapOptions options;
    options.anchor = {kTwoPi, 0.};
    const auto result = bound(target, image, source, options, cap, u, v);
    certified(result, cap);
    for (double theta : {u.lo, .5 * half, u.hi}) for (double phi : {v.lo, .25 - .5 * half, v.hi}) {
        const double radius = 3. + 1.25 * std::cos(phi);
        const Vec3 expected(radius * std::cos(theta), radius * std::sin(theta), .625 * std::sin(phi));
        FK_CHECK(distance(target.point(kTwoPi + theta, phi), expected) <= 1e-14);
        FK_CHECK(distance(image.point(theta, phi), expected) <= result.upperBound + 1e-14);
    }
    options.normalOffset = .001;
    FK_CHECK(bound(target, image, source, options, cap, u, v).status == Status::Failed);
}

FK_TEST(MappingBoundsRationalImageClipsQuadraticProjectionAtExtrusionKnot) {
    constexpr double cap = 2e-8, height = .03125;
    const Interval uRange{.125, .875};
    for (bool rational : {false, true}) {
        // U(t) = t + t(1-t)/2, or U(t) = 2t²/(1+t²).
        const double knot = rational ? .4 : .625;
        const std::vector<double> uKnots{0., 0., 0., .5, .5, 1., 1., 1.};
        const auto profile = std::make_shared<BSplineCurve<3>>(1, std::vector<double>{0.,0.,knot,1.,1.},
            std::vector<Vec3>{{0.,0.,0.}, {knot,0.,.25 * knot}, {1.,0.,.75 - .5 * knot}});
        const ExtrusionSurface target(profile, Vec3(0., 0., 1.));
        const BSplineSurface source(2, 1, clamped(2), clamped(1), 3, 2,
            {{0.,0.,0.}, {0.,1.,0.}, {rational ? 0. : .75,0.,0.},
             {rational ? 0. : .75,1.,0.}, {1.,0.,0.}, {1.,1.,0.}},
            rational ? std::vector<double>{1.,1.,1.,1.,2.,2.} : std::vector<double>{});
        // Exact homogeneous controls after splitting U(t) at t=1/2.
        const std::array<double, 5> numerator = rational ? std::array<double, 5>{0.,0.,.5,1.,2.}
            : std::array<double, 5>{0.,.375,.625,.875,1.};
        const std::array<double, 5> weightsU = rational ? std::array<double, 5>{1.,1.,1.25,1.5,2.}
            : std::array<double, 5>{1.,1.,1.,1.,1.};
        const auto imageAt = [&](double error) {
            std::vector<Vec3> poles;
            std::vector<double> weights;
            for (std::size_t i = 0; i < numerator.size(); ++i) for (int j = 0; j < 3; ++j) {
                const double x = numerator[i] / weightsU[i];
                const double z = i <= 2 ? .25 * x : .75 * x - .5 * knot;
                poles.emplace_back(x, -height + (i == 3 && j == 1 ? error : 0.),
                                    z + (j == 1 ? .4 : j / 2.));
                weights.push_back(weightsU[i] * (1. + .25 * j));
            }
            return BSplineSurface(2, 2, uKnots, clamped(2), 5, 3, poles, weights);
        };
        SurfaceWrapOptions options;
        options.normalOffset = height;
        const auto image = imageAt(0.);
        const auto result = bound(target, image, source, options, cap, uRange);
        certified(result, cap);
        for (double t : {uRange.lo, .375, .5, .625, uRange.hi}) {
            const double x = rational ? 2. * t * t / (1. + t * t) : t + .5 * t * (1. - t);
            const double z = x <= knot ? .25 * x : .75 * x - .5 * knot;
            const Vec3 expected(x, -height, z + .25);
            FK_CHECK(distance(image.point(t, .25), expected) <= cap);
        }
        const auto bad = imageAt(.001);
        FK_CHECK(distance(image.point(.75, .5), bad.point(.75, .5)) > 10. * cap);
        FK_CHECK(bound(target, bad, source, options, cap, uRange).status == Status::Failed);
    }
}

FK_TEST(MappingBoundsExtrusionRefinesTangentialProfileClip) {
    constexpr double cap = 2e-11, height = .03125, knot = .25;
    const auto profile = std::make_shared<BSplineCurve<3>>(1, std::vector<double>{0., 0., knot, 1., 1.},
        std::vector<Vec3>{{0., 0., 0.}, {knot, 0., .25 * knot}, {1., 0., .75 - .5 * knot}});
    const ExtrusionSurface target(profile, Vec3(0., 0., 1.));
    // U(t) = knot + (3t - 1)^2 / 16 only touches the left span at t=1/3.
    // Its middle Bernstein coefficient lies to the left of the knot.
    const std::array<double, 3> projection{knot + 1. / 16., knot - 2. / 16., knot + 4. / 16.};
    const auto sourceAt = [&](double shift) {
        std::vector<Vec3> poles;
        for (double x : projection) for (int j = 0; j < 2; ++j) poles.emplace_back(x + shift, double(j), 0.);
        return BSplineSurface(2, 1, clamped(2), clamped(1), 3, 2, poles);
    };
    SurfaceWrapOptions options;
    options.normalOffset = height;
    const auto source = sourceAt(0.);
    const auto expected = [&](const Surface &spline, double t, double v) {
        const auto uv = spline.point(t, v);
        return target.point(uv.x(), uv.y()) + Vec3(0., -height, 0.);
    };
    for (bool rational : {false, true}) {
        const auto imageAt = [&](double error, double shift) {
            std::vector<Vec3> poles;
            std::vector<double> weights;
            for (double x : projection) for (int j = 0; j < 3; ++j) {
                const double v = rational && j == 1 ? .4 : j / 2.;
                poles.emplace_back(x + shift, -height + (j == 1 ? error : 0.), .75 * (x + shift) - .5 * knot + v);
                if (rational) weights.push_back(1. + .25 * j);
            }
            return BSplineSurface(2, 2, clamped(2), clamped(2), 3, 3, poles, weights);
        };
        const auto image = imageAt(0., 0.);
        for (double t : {0., 1. / 3., 1.})
            FK_CHECK(distance(image.point(t, .25), expected(source, t, .25)) < 1e-14);
        certified(bound(target, image, source, options, cap), cap);
        const auto badImage = imageAt(1e-4, 0.);
        FK_CHECK(distance(image.point(1. / 3., .5), badImage.point(1. / 3., .5)) > cap);
        FK_CHECK(bound(target, badImage, source, options, cap).status == Status::Failed);
        constexpr double crossing = -1e-5;
        const auto crossedSource = sourceAt(crossing);
        const auto extrapolated = imageAt(0., crossing);
        FK_CHECK(distance(extrapolated.point(1. / 3., .5), expected(crossedSource, 1. / 3., .5)) > cap);
        FK_CHECK(bound(target, extrapolated, crossedSource, options, cap).status == Status::Failed);
    }
}

FK_TEST(OffsetTraceResidualReducesExactlyAffineElevatedSpline) {
    const BSplineSurface source(1, 1, {0,0,1,1}, {0,0,1,1}, 2, 2,
        {{0.,0.,0.}, {0.,1.,0.}, {1.,0.,0.}, {1.,1.,0.}});
    const std::vector<double> k{0,0,0,0,1,1,1,1};
    std::vector<Vec3> poles;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
        poles.emplace_back(i / 3., j / 3., .0625);
    const BSplineSurface valid(3, 3, k, k, 4, 4, poles);
    for (auto &pole : poles) pole[2] = .0625 + 1e-5;
    const BSplineSurface wrong(3, 3, k, k, 4, 4, poles);
    const auto prove = [&](const Surface &skin, const Curve<2> &trace) {
        return detail::offsetTraceResidualBound(source, skin, trace, {-.5, .5}, .0625, 2e-8);
    };
    for (int degree : {7, 8}) {
        std::vector<double> knots(degree + 1, -1.);
        knots.insert(knots.end(), degree + 1, 1.);
        std::vector<Vec2> controls;
        for (int i = 0; i <= degree; ++i) controls.emplace_back(.125 + i / 16., .25 + i / 32.);
        const BSplineCurve<2> affine(degree, knots, controls);
        const auto bound = prove(valid, affine);
        FK_CHECK(bound.status == detail::SurfaceMappingBoundStatus::Certified && bound.upperBound <= 2e-8);
        FK_CHECK(prove(wrong, affine).status == detail::SurfaceMappingBoundStatus::Failed);
        controls[3][1] = std::nextafter(controls[3][1], 1.);
        const BSplineCurve<2> nonlinear(degree, knots, controls);
        // A non-affine trace now runs through its full-degree proof.
        const auto curvedBound = prove(valid, nonlinear);
        FK_CHECK(curvedBound.status == detail::SurfaceMappingBoundStatus::Certified
                 && curvedBound.upperBound <= 2e-8);
    }
}

FK_TEST(OffsetTraceResidualReducesHigherDegreeAffineTraces) {
    const BSplineSurface support(1, 1, {0,0,1,1}, {0,0,1,1}, 2, 2,
        {{0.,0.,0.},{0.,1.,0.},{1.,0.,0.},{1.,1.,0.}});
    const std::vector<double> k{0,0,0,0,1,1,1,1};
    constexpr double distance = .0625, cap = 2e-8;
    const auto skin = [&](double height) {
        std::vector<Vec3> poles;
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
            poles.emplace_back(i / 3., j / 3., height);
        return BSplineSurface(3, 3, k, k, 4, 4, poles);
    };
    const auto valid = skin(distance), wrong = skin(distance + 1e-5);
    using Status = detail::SurfaceMappingBoundStatus;
    const auto proof = [&](const Surface &image, const Curve<2> &trace) {
        return detail::offsetTraceResidualBound(support, image, trace, {-.5, .5}, distance, cap);
    };
    for (bool rational : {false, true}) {
        const int degree = rational ? 9 : 16;
        std::vector<double> knots(degree + 1, -1.);
        knots.insert(knots.end(), degree + 1, 1.);
        std::vector<Vec2> controls;
        std::vector<double> weights;
        // At degree nine the symmetric weights (2,1,...,1,2)
        // have zero leading coefficient. For the product with t,
        // the homogeneous Bernstein controls are i/9 +/- 1/binomial(9,i).
        constexpr std::array<int, 10> choose{1,9,36,84,126,126,84,36,9,1};
        for (int i = 0; i <= degree; ++i) {
            int u = i * 16;
            if (rational) {
                u = i * 28;
                if (i > 0 && i < degree) u += (i % 2 ? 1 : -1) * (252 / choose[i]);
                weights.push_back(i == 0 || i == degree ? 2. : 1.);
            }
            controls.emplace_back(.125 + u / 1024., .25 + u / 2048.);
        }
        const BSplineCurve<2> affine(degree, knots, controls, weights);
        const auto bound = proof(valid, affine);
        FK_CHECK(bound.status == Status::Certified && bound.upperBound <= cap);
        FK_CHECK(proof(wrong, affine).status == Status::Failed);
        if (rational) weights[4] = 1.125;
        else controls[4][1] += .0001;
        const BSplineCurve<2> altered(degree, knots, controls, weights);
        FK_CHECK(proof(valid, altered).status == Status::Unsupported);
    }
}

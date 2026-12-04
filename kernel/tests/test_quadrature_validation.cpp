#include "fk_quadrature.h"
#include "fk_curve_algo.h"
#include "fk_bspline.h"
#include "fk_curve_length_cache.h"
#include "fk_mass.h"
#include "fk_primitives.h"
#include "fk_test.h"
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>

using namespace ForgeCad::Kernel;
namespace {
constexpr double roundoff = 50 * std::numeric_limits<double>::epsilon();
void finiteNear(double actual, double expected, double tolerance = 1e-12) {
    FK_CHECK(std::isfinite(actual));
    FK_CHECK_NEAR(actual, expected, tolerance);
}
template <class F>
void domainFailure(const F &operation) {
    bool rejected = false;
    try { operation(); } catch (const std::domain_error &) { rejected = true; }
    FK_CHECK(rejected);
}
}

// BASELINE: run ONLY filter SafeControls. Other groups may hang its old
// quadrature tree; a separate parent-owned watchdog demonstrates that failure.
FK_TEST(QuadratureSafeControls) {
    const auto polynomial = [](double t) { return 3 * t * t + 2; };
    finiteNear(detail::integrate(polynomial, -1., 2., 1e-12), 15);
    finiteNear(detail::integrate(polynomial, 2., -1., 1e-12), -15);
    for (double tolerance : {1e-12, 0., -1.})
        finiteNear(detail::integrate([](double) { return 3.; }, -2., 1., tolerance), 9);
    const auto vector = [](double t) {
        detail::Evaluation<3> r;
        r.value = {3 * t * t + 2, t, -2};
        r.magnitude = {3 * t * t + 2, 3, 5};
        return r;
    };
    const auto result = detail::integrateVector<3>(vector, -1., 2., 1e-11, roundoff);
    finiteNear(result.value[0], 15);
    finiteNear(result.value[1], 1.5);
    finiteNear(result.value[2], -6);
    finiteNear(result.magnitude[0], 15);
    finiteNear(result.magnitude[1], 9);
    finiteNear(result.magnitude[2], 15);
    const auto reverse = detail::integrateVector<3>(vector, 2., -1., 1e-11, roundoff);
    for (std::size_t i = 0; i < 3; ++i) {
        finiteNear(reverse.value[i], -result.value[i]);
        finiteNear(reverse.magnitude[i], result.magnitude[i], 1e-10);
    }
}
FK_TEST(QuadratureScalarExtremeFiniteIntegral) {
    const double large = std::ldexp(1., 1023), tiny = std::ldexp(1., -1023);
    // Every callback value and the true integral are finite. Only old
    // intermediate pair sums overflow, before multiplication by the tiny span.
    finiteNear(detail::integrate([large](double) { return large; }, 0., tiny, 1e-12), 1);
    finiteNear(detail::integrate([large](double) { return -large; }, 0., tiny, 1e-12), -1);
    finiteNear(detail::integrate([large](double) { return large; }, tiny, 0., 1e-12), -1);
    finiteNear(detail::integrate([tiny](double) { return tiny; }, 0., large, 1e-12), 1);
    double error = 0, absolute = 0;
    int calls = 0;
    const double direct = detail::gaussKronrod([large, &calls](double) { ++calls; return large; }, 0., tiny, error, absolute);
    FK_CHECK(calls == 15); // Recovery reuses samples: no callback replay.
    finiteNear(direct, 1);
    finiteNear(absolute, 1);
    FK_CHECK(std::isfinite(error) && error >= 0);
}
FK_TEST(QuadratureVectorExtremeFiniteValuesAndMagnitudes) {
    const double large = std::ldexp(1., 1023), tiny = std::ldexp(1., -1023);
    const auto callback = [large, tiny](double t) {
        detail::Evaluation<4> r;
        r.value = {large, -large, large * (2 * (t / tiny) - 1), 1};
        // Independent magnitude overestimates remain meaningful even for
        // the signed-cancelling and much smaller value components.
        r.magnitude = {large, large, large, large};
        return r;
    };
    for (bool reversed : {false, true}) {
        const auto r = detail::integrateVector<4>(callback, reversed ? tiny : 0., reversed ? 0. : tiny, 1e-12, roundoff);
        const double sign = reversed ? -1 : 1;
        finiteNear(r.value[0], sign);
        finiteNear(r.value[1], -sign);
        finiteNear(r.value[2], 0);
        finiteNear(r.value[3], sign * tiny, 16 * std::numeric_limits<double>::denorm_min());
        for (double m : r.magnitude) finiteNear(m, 1);
    }
    int calls = 0;
    detail::Evaluation<4> panel;
    detail::Values<4> error{}, absolute{};
    detail::gaussKronrod<4>([&](double t) { ++calls; return callback(t); }, 0., tiny, panel, error, absolute);
    FK_CHECK(calls == 15);
    finiteNear(panel.value[0], 1);
    finiteNear(panel.value[1], -1);
    finiteNear(panel.value[2], 0);
    finiteNear(panel.value[3], tiny, 16 * std::numeric_limits<double>::denorm_min());
    for (std::size_t i = 0; i < 4; ++i) {
        finiteNear(panel.magnitude[i], 1);
        FK_CHECK(std::isfinite(error[i]) && error[i] >= 0);
        FK_CHECK(std::isfinite(absolute[i]) && absolute[i] >= 0);
    }
    const auto inverse = [tiny](double) {
        detail::Evaluation<2> r;
        r.value = {tiny, -tiny};
        r.magnitude = {tiny, tiny};
        return r;
    };
    const auto r = detail::integrateVector<2>(inverse, 0., large, 1e-12, roundoff);
    finiteNear(r.value[0], 1);
    finiteNear(r.value[1], -1);
    finiteNear(r.magnitude[0], 1);
    finiteNear(r.magnitude[1], 1);

    // Only the active first component controls refinement. The finite last
    // two components are carried by the same panel, as mass winding terms.
    const auto passive = [](double t) {
        detail::Evaluation<3> result;
        result.value = {2, std::sin(37 * t), std::cos(23 * t) + .1 * t};
        result.magnitude = {2, 0, 0};
        return result;
    };
    detail::Evaluation<3> raw;
    detail::Values<3> rawError{}, rawAbsolute{};
    detail::gaussKronrod<3>(passive, 0., 1., raw, rawError, rawAbsolute);
    int passiveCalls = 0;
    const auto selected = detail::integrateVector<3>([&](double t) { ++passiveCalls; return passive(t); },
        0., 1., 1e-12, roundoff, 1);
    FK_CHECK(passiveCalls == 15);
    for (std::size_t i = 0; i < 3; ++i) {
        FK_CHECK(std::isfinite(selected.value[i]) && std::isfinite(selected.magnitude[i]));
        FK_CHECK(std::memcmp(&selected.value[i], &raw.value[i], sizeof(double)) == 0);
        FK_CHECK(std::memcmp(&selected.magnitude[i], &raw.magnitude[i], sizeof(double)) == 0);
    }
    // This oracle is the unchanged single GK rule, not the true integral of
    // either passive oscillating function. Default-N controls remain above.
    // Require actual subdivision: the Gauss7 estimate is not exact for
    // t^14. A one-component reference independently determines the adaptive
    // visits; passive channels must not alter those visits in child panels.
    int activeCalls = 0, combinedCalls = 0;
    const auto activeOnly = [&](double t) {
        ++activeCalls;
        const double value = std::pow(t, 14);
        detail::Evaluation<1> result;
        result.value[0] = value;
        result.magnitude[0] = std::fabs(value);
        return result;
    };
    const auto activeReference = detail::integrateVector<1>(activeOnly, 0., 1., 1e-12, roundoff);
    const auto combined = [&](double t) {
        ++combinedCalls;
        const double value = std::pow(t, 14);
        detail::Evaluation<3> result;
        result.value = {value, std::sin(37 * t), std::cos(23 * t)};
        result.magnitude = {std::fabs(value), 0, 0};
        return result;
    };
    const auto subdivided = detail::integrateVector<3>(combined, 0., 1., 1e-12, roundoff, 1);
    FK_CHECK(activeCalls > 15);
    FK_CHECK(combinedCalls == activeCalls);
    finiteNear(subdivided.value[0], 1. / 15);
    FK_CHECK(std::memcmp(&subdivided.value[0], &activeReference.value[0], sizeof(double)) == 0);

    domainFailure([&] { (void)detail::integrateVector<3>(passive, 0., 1., 1e-12, roundoff, 4); });
    for (bool badMagnitude : {false, true}) {
        const auto invalidPassive = [&](double t) {
            auto result = passive(t);
            const double nan = std::numeric_limits<double>::quiet_NaN();
            if (badMagnitude) result.magnitude[2] = nan;
            else result.value[2] = nan;
            return result;
        };
        domainFailure([&] { (void)detail::integrateVector<3>(invalidPassive, 0., 1., 1e-12, roundoff, 1); });
    }
}
FK_TEST(QuadratureNativeArcLengthAtTinyParameterSpan) {
    const double width = std::ldexp(1., -1023);
    const BSplineCurve<3> curve(1, {0, 0, width, width}, {{0, 0, 0}, {1, 0, 0}});
    // Source coordinates stay ordinary; derivative2^1023 is finite. This
    // exercises the real arcLength callback, not just an internal lambda.
    FK_CHECK(isFinite(curve.derivative(.5 * width)));
    finiteNear(distance(curve.point(0), curve.point(width)), 1, 0);
    finiteNear(arcLength(curve, curve.domain()), 1);
    detail::CurveLengthCache cache;
    finiteNear(cache.get(curve, curve.domain(), 1e-10), 1);
    finiteNear(cache.get(curve, curve.domain(), 1e-10), 1);
}
FK_TEST(QuadratureNonfiniteCallbacksAreRejected) {
    const double nan = std::numeric_limits<double>::quiet_NaN(), inf = std::numeric_limits<double>::infinity();
    for (double bad : {nan, inf, -inf}) {
        const auto scalar = [bad](double) { return bad; };
        domainFailure([&] { (void)detail::integrate(scalar, 0., 1., 1e-12); });
        // Even depth exhaustion must not publish a nonfinite panel value.
        domainFailure([&] { (void)detail::adaptiveIntegral(scalar, 0., 1., 1e-12, 30); });
        for (bool badMagnitude : {false, true}) {
            const auto callback = [bad, badMagnitude](double) {
                detail::Evaluation<2> r;
                r.value = {1, badMagnitude ? 1 : bad};
                r.magnitude = {1, badMagnitude ? bad : 1};
                return r;
            };
            domainFailure([&] { (void)detail::integrateVector<2>(callback, 0., 1., 1e-12, roundoff); });
            domainFailure([&] { (void)detail::adaptiveIntegral<2>(callback, 0., 1., detail::Values<2>{1e-12, 1e-12}, roundoff, 30); });
        }
    }
}
FK_TEST(QuadratureLargeMidpointsAndUnrepresentableIntegrals) {
    const double large = std::ldexp(1., 1023), width = std::ldexp(1., 1022);
    for (bool negative : {false, true}) {
        const double a = negative ? -1.5 * large : large;
        const double b = negative ? -large : 1.5 * large;
        const auto callback = [a, b, width](double t) {
            FK_CHECK(std::isfinite(t) && t >= a && t <= b);
            return 1 / width;
        };
        finiteNear(detail::integrate(callback, a, b, 1e-12), 1);
        const auto vector = [&](double t) {
            detail::Evaluation<1> r;
            r.value[0] = r.magnitude[0] = callback(t);
            return r;
        };
        const auto r = detail::integrateVector<1>(vector, a, b, 1e-12, roundoff);
        finiteNear(r.value[0], 1);
        finiteNear(r.magnitude[0], 1);
    }
    domainFailure([&] { (void)detail::integrate([large](double) { return large; }, 0., 4., 1e-12); });
    const auto vector = [large](double) {
        detail::Evaluation<1> r;
        r.value[0] = r.magnitude[0] = large;
        return r;
    };
    domainFailure([&] { (void)detail::integrateVector<1>(vector, 0., 4., 1e-12, roundoff); });
    // The endpoint rule can use the minimum subnormal width directly,
    // but an indivisible panel still cannot resolve strong variation.
    const double smallest = std::numeric_limits<double>::denorm_min();
    const auto varying = [large](double t) { return t == 0. ? 0.5 * large : large; };
    const auto varyingVector = [&](double t) {
        const double value = varying(t);
        return detail::Evaluation<1>{{value}, {value}};
    };
    domainFailure([&] { (void)detail::integrate(varying, 0., smallest, 1e-30); });
    domainFailure([&] { (void)detail::integrateVector<1>(varyingVector, 0., smallest, 1e-12, roundoff); });
    // A finite oscillating callback has two finite half-interval integrals,
    // but their full integral is unrepresentable (2.02*2^1023). The check
    // is semantic; it does not prescribe which adaptive panel detects it.
    const auto oscillating = [large](double t) {
        const double s = std::sin(16 * kPi * t);
        return 1.01 * large * s * s;
    };
    domainFailure([&] { (void)detail::integrate(oscillating, 0., 4., 1e-12); });
}

FK_TEST(QuadratureOddSubnormalWidthsKeepTheirMeasure) {
    const double smallest = std::numeric_limits<double>::denorm_min();
    const double large = std::ldexp(1., 1023);
    for (double count : {1., 3., 5., 7.}) {
        const double width = count * smallest, expected = width * large;
        const auto scalar = [width, large](double t) {
            FK_CHECK(t >= 0. && t <= width);
            return large;
        };
        const auto vector = [&](double t) {
            const double value = scalar(t);
            return detail::Evaluation<1>{{-value}, {value}};
        };
        for (bool reverse : {false, true}) {
            const double a = reverse ? width : 0, b = reverse ? 0 : width;
            const double signedExpected = reverse ? -expected : expected;
            const double tolerance = expected * 1e-14;
            finiteNear(detail::integrate(scalar, a, b, tolerance), signedExpected, tolerance);
            const auto result = detail::integrateVector<1>(vector, a, b, 1e-14, roundoff);
            finiteNear(result.value[0], -signedExpected, tolerance);
            finiteNear(result.magnitude[0], expected, tolerance);
        }
    }
}

FK_TEST(QuadratureScalarWeightedUnderflow) {
    const double smallest = std::numeric_limits<double>::denorm_min();
    const double width = std::ldexp(1., 1023), expected = std::ldexp(1., -51);
    for (double sign : {-1., 1.}) for (bool reverse : {false, true}) {
        int calls = 0;
        double error, absolute;
        const double actual = detail::gaussKronrod([&](double) { ++calls; return sign * smallest; },
            reverse ? width : 0., reverse ? 0. : width, error, absolute);
        FK_CHECK(calls == 15);
        FK_CHECK(actual != 0.0);
        finiteNear(actual, (reverse ? -sign : sign) * expected, expected * 1e-14);
        finiteNear(absolute, expected, expected * 1e-14);
        FK_CHECK(std::isfinite(error) && error >= 0 && error <= expected * 1e-14);
        const double adaptive = detail::integrate([&](double) { return sign * smallest; },
            reverse ? width : 0., reverse ? 0. : width, 1e-30);
        finiteNear(adaptive, (reverse ? -sign : sign) * expected, expected * 1e-14);
    }
    // Old K15 yields 9*2^-52 instead of 8*2^-52: 12.5% error,
    // even though the result is finite and nonzero.
    const double fourSmallest = 4 * smallest;
    double nonzeroError, nonzeroAbsolute;
    finiteNear(detail::gaussKronrod([&](double) { return fourSmallest; }, 0., width,
        nonzeroError, nonzeroAbsolute), 4 * expected, expected * 1e-14);
    finiteNear(nonzeroAbsolute, 4 * expected, expected * 1e-14);
    // Nonzero subnormal weighted products, not just complete loss to zero.
    const double tinyNormal = std::numeric_limits<double>::min();
    finiteNear(detail::integrate([&](double) { return tinyNormal; }, 0., width, 1e-12), 2., 1e-14);
    finiteNear(detail::integrate([](double) { return 0.; }, 0., width, 0.), 0., 0.);
}
FK_TEST(QuadratureVectorWeightedUnderflow) {
    const double smallest = std::numeric_limits<double>::denorm_min();
    const double width = std::ldexp(1., 1023), expected = std::ldexp(1., -51);
    const auto callback = [&](double) {
        detail::Evaluation<4> result;
        result.value = {smallest, -smallest, 1. / width, 0.};
        result.magnitude = {1. / width, smallest, smallest, 0.};
        return result;
    };
    for (bool reverse : {false, true}) {
        int calls = 0;
        detail::Evaluation<4> actual;
        detail::Values<4> error, absolute;
        detail::gaussKronrod<4>([&](double t) { ++calls; return callback(t); },
            reverse ? width : 0., reverse ? 0. : width, actual, error, absolute);
        FK_CHECK(calls == 15);
        const double sign = reverse ? -1 : 1;
        finiteNear(actual.value[0], sign * expected, expected * 1e-14);
        finiteNear(actual.value[1], -sign * expected, expected * 1e-14);
        finiteNear(actual.value[2], sign, 1e-14);
        finiteNear(actual.magnitude[0], 1, 1e-14);
        finiteNear(actual.magnitude[1], expected, expected * 1e-14);
        finiteNear(actual.magnitude[2], expected, expected * 1e-14);
        finiteNear(absolute[0], expected, expected * 1e-14);
        finiteNear(absolute[1], expected, expected * 1e-14);
        finiteNear(actual.value[3], 0, 0);
        finiteNear(actual.magnitude[3], 0, 0);
        for (std::size_t i = 0; i < 4; ++i) FK_CHECK(std::isfinite(error[i]) && error[i] >= 0);
        const auto adaptive = detail::integrateVector<4>(callback, reverse ? width : 0.,
            reverse ? 0. : width, 1e-12, roundoff, 1);
        for (std::size_t i = 0; i < 4; ++i) {
            FK_CHECK(adaptive.value[i] == actual.value[i]);
            FK_CHECK(adaptive.magnitude[i] == actual.magnitude[i]);
        }
    }
    int activeCalls = 0, combinedCalls = 0;
    const auto active = [&](double t) {
        ++activeCalls;
        detail::Evaluation<1> result;
        result.value[0] = result.magnitude[0] = std::pow(t / width, 14);
        return result;
    };
    const auto reference = detail::integrateVector<1>(active, 0., width, 1e-12, roundoff);
    const auto combined = [&](double t) {
        ++combinedCalls;
        detail::Evaluation<2> result;
        result.value = {std::pow(t / width, 14), smallest};
        result.magnitude = {result.value[0], smallest};
        return result;
    };
    const auto result = detail::integrateVector<2>(combined, 0., width, 1e-12, roundoff, 1);
    FK_CHECK(activeCalls > 15 && combinedCalls == activeCalls);
    FK_CHECK(result.value[0] == reference.value[0]);
    finiteNear(result.value[1], expected, expected * 1e-14);
    finiteNear(result.magnitude[1], expected, expected * 1e-14);
}
FK_TEST(QuadratureNativeArcLengthAtHugeParameterSpan) {
    const double width = std::ldexp(1., 1023), expected = std::ldexp(1., -51);
    for (double factor : {1., 4.}) {
        const BSplineCurve<3> curve(1, {0, 0, width, width}, {{0, 0, 0}, {factor * expected, 0, 0}});
        FK_CHECK(curve.derivative(width * .5)[0] == factor * std::numeric_limits<double>::denorm_min());
        finiteNear(distance(curve.point(0), curve.point(width)), factor * expected, expected * 1e-14);
        finiteNear(arcLength(curve, curve.domain(), 1e-30), factor * expected, expected * 1e-14);
        detail::CurveLengthCache cache;
        finiteNear(cache.get(curve, curve.domain(), 1e-30), factor * expected, expected * 1e-14);
        finiteNear(cache.get(curve, curve.domain(), 1e-30), factor * expected, expected * 1e-14);
        FK_CHECK(cache.statistics().integrations == 1 && cache.statistics().hits >= 1);
    }
}

FK_TEST(QuadratureSameSignMixedScaleConverges) {
    const double smallest = std::numeric_limits<double>::denorm_min();
    const auto scalar = [smallest](double t) { return std::fma(t, t, smallest); };
    finiteNear(detail::integrate(scalar, -1., 1., 1e-12), 2. / 3.);
    const auto vector = [&](double t) {
        const double value = scalar(t);
        return detail::Evaluation<2>{{1., -value}, {value, 1.}};
    };
    const auto result = detail::integrateVector<2>(vector, 1., -1., 1e-12, roundoff, 1);
    finiteNear(result.value[0], -2.);
    finiteNear(result.value[1], 2. / 3.);
    finiteNear(result.magnitude[0], 2. / 3.);
    finiteNear(result.magnitude[1], 2.);

    // x(t) = t^3, y(t) = 3*smallest*t: the length is bounded by 2 and
    // 2 + 6*smallest. The unit-scale curve has a subnormal midpoint speed.
    const BSplineCurve<3> curve(3, {-1, -1, -1, -1, 1, 1, 1, 1},
        {{-1, -3 * smallest, 0}, {1, -smallest, 0}, {-1, smallest, 0}, {1, 3 * smallest, 0}});
    const auto middle = curve.derivative(0.);
    FK_CHECK(middle[0] == 0. && middle[1] == 3 * smallest);
    finiteNear(arcLength(curve, curve.domain(), 1e-12), 2.);
    detail::CurveLengthCache cache;
    finiteNear(cache.get(curve, curve.domain(), 1e-12), 2.);
    finiteNear(cache.get(curve, curve.domain(), 1e-12), 2.);
    FK_CHECK(cache.statistics().integrations == 1 && cache.statistics().hits >= 1);
}

FK_TEST(QuadratureUnrecoverableMixedScaleIsRejected) {
    // The same rule samples contain a tiny center and cancelling ordinary
    // pairs. Scaling by max=1 cannot restore the weighted center: reject
    // rather than publish another finite zero as a successful recovery.
    const double width = std::ldexp(1., 1023), middle = .5 * width;
    const double smallest = std::numeric_limits<double>::denorm_min();
    int calls = 0;
    const auto scalar = [&](double t) {
        ++calls;
        return t == middle ? smallest : t < middle ? 1. : -1.;
    };
    double error, absolute;
    domainFailure([&] { (void)detail::gaussKronrod(scalar, 0., width, error, absolute); });
    FK_CHECK(calls == 15);
    calls = 0;
    const auto vector = [&](double t) {
        detail::Evaluation<2> result;
        result.value = {1. / width, scalar(t)};
        result.magnitude = {1. / width, 1.};
        return result;
    };
    // Passive components do not guide refinement but must remain valid.
    domainFailure([&] { (void)detail::integrateVector<2>(vector, 0., width, 1e-12, roundoff, 1); });
    FK_CHECK(calls == 15);
}

FK_TEST(QuadratureSharesTheRemainingBudgetAtASquareRootEndpoint) {
    const auto f = [](double t) { return std::sqrt(t); };
    const auto vector = [&](double t) {
        const double value = f(t);
        return detail::Evaluation<1>{{value}, {value}};
    };
    for (bool reverse : {false, true}) {
        const double a = reverse ? 1. : 0., b = reverse ? 0. : 1.;
        const double expected = (b - a) * (2. / 3.);
        finiteNear(detail::integrate(f, a, b, 1e-12), expected, 1e-12);
        finiteNear(detail::integrateVector<1>(vector, a, b, 1e-12, roundoff).value[0], expected, 1e-12);
    }
}

FK_TEST(QuadratureScalarReportsDepthExhaustion) {
    int calls = 0;
    const double threshold = 1. / 3;
    const auto discontinuous = [&](double t) { ++calls; return t >= threshold ? 1. : 0.; };
    domainFailure([&] { (void)detail::integrate(discontinuous, 0., 1., 1e-12); });
    // A single unresolved interval descends; no exponential full-tree test.
    FK_CHECK(calls > 15 && calls < 2000);
}
FK_TEST(QuadratureVectorReportsDepthExhaustion) {
    int calls = 0;
    const double threshold = 1. / 3;
    const auto discontinuous = [&](double t) {
        ++calls;
        detail::Evaluation<2> result;
        result.value = {t >= threshold ? 1. : 0., 1.};
        result.magnitude = {1., 1.};
        return result;
    };
    domainFailure([&] { (void)detail::integrateVector<2>(discontinuous, 0., 1., 1e-12, roundoff, 1); });
    FK_CHECK(calls > 15 && calls < 2000);
}
FK_TEST(QuadratureNativeRationalArcReportsDepthExhaustion) {
    // All these curves trace the same straight unit segment monotonically.
    // Only the positive rational parameterization differs; derivatives are finite.
    const BSplineCurve<3> control(1, {0, 0, 1, 1}, {{0, 0, 0}, {1, 0, 0}}, {1, std::ldexp(1., -20)});
    finiteNear(arcLength(control, control.domain(), 1e-13), 1., 1e-12);
    for (int exponent : {-40, -48}) {
        const BSplineCurve<3> curve(1, {0, 0, 1, 1}, {{0, 0, 0}, {1, 0, 0}}, {1, std::ldexp(1., exponent)});
        finiteNear(distance(curve.point(0), curve.point(1)), 1., 0.);
        FK_CHECK(isFinite(curve.derivative(0)) && isFinite(curve.derivative(1)));
        domainFailure([&] { (void)arcLength(curve, curve.domain(), 1e-13); });
        detail::CurveLengthCache cache;
        domainFailure([&] { (void)cache.get(curve, curve.domain(), 1e-13); });
        // A rejected request must not turn into a successful cached value.
        domainFailure([&] { (void)cache.get(curve, curve.domain(), 1e-13); });
    }
}

FK_TEST(QuadratureAdjacentEndpointsStayInsideThePanel) {
    const double a = 1., b = std::nextafter(a, 2.), width = b - a;
    const auto constant = [=](double t) {
        FK_CHECK(t == a || t == b);
        return 1. / width;
    };
    finiteNear(detail::integrate(constant, a, b, 1e-12), 1.);
    finiteNear(detail::integrate(constant, b, a, 1e-12), -1.);
    const auto varying = [=](double t) { return constant(t) * (t == a ? 1. : 2.); };
    const auto vector = [&](double t) {
        const double value = varying(t);
        return detail::Evaluation<1>{{value}, {value}};
    };
    domainFailure([&] { (void)detail::integrate(varying, a, b, 1e-12); });
    domainFailure([&] { (void)detail::integrateVector<1>(vector, a, b, 1e-12, roundoff); });
}

FK_TEST(QuadratureNarrowPanelDoesNotCrossTheBinade) {
    const double a = 0x1.fffffffffffe8p-1, b = 0x1.000000000000dp+0;
    const auto constant = [=](double t) {
        FK_CHECK(t >= a && t <= b);
        return 1. / (b - a);
    };
    const auto vector = [&](double t) {
        const double value = constant(t);
        return detail::Evaluation<1>{{value}, {value}};
    };
    finiteNear(detail::integrate(constant, a, b, 1e-12), 1.);
    finiteNear(detail::integrateVector<1>(vector, b, a, 1e-12, roundoff).value[0], -1.);
}

FK_TEST(QuadratureAdjacentArcLengthsUseInwardDerivatives) {
    const double a = 1., b = std::nextafter(a, 2.), c = std::nextafter(b, 2.);
    // The neighboring constant spans must not supply the derivatives
    // at either end of this straight, unit-length knot span.
    const BSplineCurve<3> straight(1, {0, 0, a, b, 2, 2},
        {{0, 0, 0}, {0, 0, 0}, {1, 0, 0}, {1, 0, 0}});
    const Interval span{a, b};
    finiteNear(arcLength(straight, span, 1e-12), 1.);
    detail::CurveLengthCache cache;
    finiteNear(cache.get(straight, span, 1e-12), 1.);
    finiteNear(cache.get(straight, span, 1e-12), 1.);
    FK_CHECK(cache.statistics().integrations == 1 && cache.statistics().hits >= 1);

    // The rational speed varies and raw quadrature has no interior node.
    // Arc length can integrate the known Bézier in local coordinates.
    const BSplineCurve<3> rational(1, {b, b, c, c}, {{0, 0, 0}, {1, 0, 0}}, {1, 2});
    finiteNear(distance(rational.point(b), rational.point(c)), 1., 0.);
    const auto speed = [&](double t) { return detail::arcLengthSpeed(rational, t, t == c); };
    domainFailure([&] { (void)detail::integrate(speed, b, c, 1e-12); });
    finiteNear(arcLength(rational, rational.domain(), 1e-12), 1.);
    finiteNear(cache.get(rational, rational.domain(), 1e-12), 1.);
    finiteNear(cache.get(rational, rational.domain(), 1e-12), 1.);
    FK_CHECK(cache.statistics().integrations == 2 && cache.statistics().hits >= 2);
}

FK_TEST(QuadraturePartitionKeepsAnIndivisiblePanelWithinTheTotalBudget) {
    const double end = std::nextafter(1.0, 2.0);
    const auto f = [end](double t) {
        const double value = t == end ? 1000.0 : 1.0;
        return detail::Evaluation<1>{{value}, {value}};
    };
    const auto result = detail::integrateVectorPartition<1>(f, {0.0, 1.0, end}, 1e-12, roundoff);
    finiteNear(result.value[0], 1.0, 1e-12);
    FK_CHECK(result.value[0] > 1.0);  // The small panel still contributes.
}

FK_TEST(QuadraturePartitionRejectsAnIndivisiblePanelBeyondTheTotalBudget) {
    const double end = std::nextafter(1.0, 2.0);
    const auto f = [end](double t) {
        const double value = t == end ? 1000.0 : 1.0;
        return detail::Evaluation<1>{{value}, {value}};
    };
    domainFailure([&] { detail::integrateVectorPartition<1>(f, {1.0, end}, 1e-12, roundoff); });
}

FK_TEST(MassAndFaceAreaRejectInvalidRelativeTolerance) {
    const auto box = makeBox(Frame3(), 1., 2., 3.);
    const auto face = box.faces().front();
    for (double invalid : {-1., std::numeric_limits<double>::infinity(),
                           std::numeric_limits<double>::quiet_NaN()}) {
        domainFailure([&] { (void)massProperties(box, invalid); });
        domainFailure([&] { (void)faceArea(box, face, invalid); });
    }
    finiteNear(massProperties(box, 0.).volume, 6.);
    FK_CHECK(faceArea(box, face, 0.) > 0.);
}

FK_TEST(QuadratureVectorRejectsInvalidBudgetsBeforeSampling) {
    int calls = 0;
    const auto f = [&](double t) {
        ++calls;
        return detail::Evaluation<1>{{t}, {1.}};
    };
    for (double bad : {-1., std::numeric_limits<double>::infinity(),
                       std::numeric_limits<double>::quiet_NaN()}) {
        domainFailure([&] { (void)detail::integrateVector<1>(f, 0., 1., bad, roundoff); });
        domainFailure([&] { (void)detail::adaptiveIntegral<1>(f, 0., 1., {bad}, roundoff, 0); });
        domainFailure([&] { (void)detail::integrateVectorPartition<1>(f, {}, bad, roundoff); });
    }
    FK_CHECK(calls == 0);
    finiteNear(detail::integrateVector<1>(f, 0., 1., 0., roundoff).value[0], .5);
}

FK_TEST(QuadratureVectorRejectsInvalidRoundoffBeforeSampling) {
    int calls = 0;
    const auto f = [&](double t) {
        ++calls;
        return detail::Evaluation<1>{{t}, {1.}};
    };
    for (double bad : {-1., std::numeric_limits<double>::infinity(),
                       std::numeric_limits<double>::quiet_NaN()}) {
        domainFailure([&] { (void)detail::integrateVector<1>(f, 0., 1., 1e-12, bad); });
        domainFailure([&] { (void)detail::integrateVectorPartition<1>(f, {0., 1.}, 1e-12, bad); });
        domainFailure([&] { (void)detail::adaptiveIntegral<1>(f, 0., 1., {1e-12}, bad, 0); });
    }
    FK_CHECK(calls == 0);
    finiteNear(detail::integrateVector<1>(f, 0., 1., 1e-12, 0.).value[0], .5);
}

FK_TEST(QuadratureVectorRejectsOverflowedControlledTolerance) {
    const auto f = [](double) {
        return detail::Evaluation<2>{{.25, 4.}, {.25, 4.}};
    };
    constexpr double relative = std::numeric_limits<double>::max();
    domainFailure([&] { (void)detail::integrateVector<2>(f, 0., 1., relative, roundoff); });
    const auto passive = detail::integrateVector<2>(f, 0., 1., relative, roundoff, 1);
    finiteNear(passive.value[0], .25);
    finiteNear(passive.value[1], 4.);
}

FK_TEST(QuadratureScalarRejectsNonfiniteToleranceBeforeSampling) {
    int calls = 0;
    const auto f = [&](double t) { ++calls; return t; };
    for (double bad : {std::numeric_limits<double>::infinity(),
                       -std::numeric_limits<double>::infinity(),
                       std::numeric_limits<double>::quiet_NaN()})
        domainFailure([&] { (void)detail::integrate(f, 0., 1., bad); });
    FK_CHECK(calls == 0);
    finiteNear(detail::integrate(f, 0., 1., -1.), .5);
    finiteNear(detail::integrate(f, 0., 1., 0.), .5);
}

FK_TEST(QuadratureBinaryRecoveryKeepsNearlyCancellingDifference) {
    const double peak = 1.6e308, neighbour = std::nextafter(peak, 0.);
    const double middle = 1. / 16.;
    // Put both values at exactly one symmetric pair of GK nodes.
    const auto pair = [&](double t) {
        const double distance = std::abs(t - middle);
        return std::abs(distance / middle - detail::kKronrodNodes[1]) < 1e-14 ? (t < middle ? peak : -neighbour) : 0.;
    };
    double error, absolute;
    const double wanted = (peak - neighbour) * detail::kKronrodWeights[1] * middle;
    const auto scalar = detail::gaussKronrod(pair, 0., .125, error, absolute);
    finiteNear(scalar / wanted, 1., 1e-14);
    const auto vector = [&](double t) {
        const double sample = pair(t);
        return detail::Evaluation<1>{{sample}, {std::abs(sample)}};
    };
    detail::Evaluation<1> vectorResult;
    detail::Values<1> vectorError, vectorAbsolute;
    detail::gaussKronrod<1>(vector, 0., .125, vectorResult, vectorError, vectorAbsolute);
    finiteNear(vectorResult.value[0] / wanted, 1., 1e-14);
}

FK_TEST(QuadratureCancellationStopsBeforeFirstSampleAndAfterLastPanel) {
    const auto token = std::make_shared<std::atomic<bool>>(true);
    const CancellationScope scope(token);
    int samples = 0;
    const auto scalar = [&](double) {
        ++samples;
        token->store(true);
        return 1.;
    };
    const auto vector = [&](double t) { return detail::Evaluation<1>{{scalar(t)}, {1.}}; };
    const auto checkCancellation = [&](const auto &action, int maxSamples) {
        samples = 0;
        bool cancelled = false;
        try { action(); } catch (const OperationCancelled &) { cancelled = true; }
        FK_CHECK(cancelled && samples <= maxSamples);
    };
    checkCancellation([&] { (void)detail::integrate(scalar, 0., 1., 1e-8); }, 0);
    checkCancellation([&] { (void)detail::integrateVector<1>(vector, 0., 1., 1e-8, roundoff); }, 0);
    token->store(false);
    checkCancellation([&] { (void)detail::integrate(scalar, 0., 1., 1e-8); }, 15);
    token->store(false);
    checkCancellation([&] { (void)detail::integrateVector<1>(vector, 0., 1., 1e-8, roundoff); }, 15);
}

FK_TEST(QuadratureZeroWidthSkipsTheIntegrand) {
    int calls = 0;
    const auto scalar = [&](double) {
        ++calls;
        return std::numeric_limits<double>::quiet_NaN();
    };
    const auto vector = [&](double t) { return detail::Evaluation<1>{{scalar(t)}, {1.}}; };
    const double endpoint = std::numeric_limits<double>::max();
    try { FK_CHECK(detail::integrate(scalar, endpoint, endpoint, 1e-12) == 0.); }
    catch (const std::domain_error &) { FK_CHECK(false); }
    try {
        const auto out = detail::integrateVector<1>(vector, endpoint, endpoint, 1e-12, roundoff);
        FK_CHECK(out.value[0] == 0. && out.magnitude[0] == 0.);
    } catch (const std::domain_error &) { FK_CHECK(false); }
    FK_CHECK(calls == 0);
}

FK_TEST(QuadraturePartitionDuplicateKnotsKeepTheSameBudget) {
    const double end = std::nextafter(1.0, 2.0);
    const auto f = [end](double t) {
        const double v = t == end ? 1000. : 1.;
        return detail::Evaluation<1>{{v}, {v}};
    };
    const auto expected = detail::integrateVectorPartition<1>(f, {0., 1., end}, 5e-13, roundoff);
    try {
        const auto withDuplicates = detail::integrateVectorPartition<1>(f, {0., 1., 1., 1., end}, 5e-13, roundoff);
        FK_CHECK(withDuplicates.value[0] == expected.value[0] && expected.value[0] > 1.);
        FK_CHECK(withDuplicates.magnitude[0] == expected.magnitude[0]);
    } catch (const std::domain_error &) { FK_CHECK(false); }
}

FK_TEST(QuadraturePartitionPreflightsAllBreakpointsBeforeSampling) {
    int calls = 0;
    const auto f = [&](double) { ++calls; return detail::Evaluation<1>{{1.}, {1.}}; };
    for (double bad : {std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
        domainFailure([&] { (void)detail::integrateVectorPartition<1>(f, {0., 1., bad}, 1e-12, roundoff); });
    }
    FK_CHECK(calls == 0);
    const auto reversed = detail::integrateVectorPartition<1>(f, {2., 1., 0.}, 1e-12, roundoff);
    finiteNear(reversed.value[0], -2.);
}

FK_TEST(QuadratureRefinementDistinguishesLocalShapeFromNoise) {
    // The 15 initial nodes miss this compact quartic. A node on the left
    // child samples it. Its integral is (1/32) * 16 * beta(3,3) = 1/60.
    for (bool sameComponent : {false, true}) {
        const auto f = [sameComponent](double t) {
            const double u = std::clamp(32. * t - 1., 0., 1.);
            const double pulse = 16. * u * u * (1. - u) * (1. - u);
            const double noise = 1e-8 * std::cos(16. * kPi * t);
            return detail::Evaluation<2>{{noise + (sameComponent ? pulse : 0.),
                                          sameComponent ? 0. : pulse}, {2., pulse}};
        };
        const auto integral = detail::adaptiveIntegral<2>(f, 0., 1., {1e-13, 1e-13}, 1e-12, 0);
        FK_CHECK_NEAR(integral.value[sameComponent ? 0 : 1], 1. / 60., 1e-8);
    }
}

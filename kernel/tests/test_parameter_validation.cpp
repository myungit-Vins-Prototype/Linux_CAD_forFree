#include "fk_bspline_basis.h"
#include "fk_bspline_surface.h"
#include "fk_bspline.h"
#include "fk_pcurve.h"
#include "fk_test.h"

#include <cmath>
#include <limits>
#include <memory>
#include <vector>

using namespace ForgeCad::Kernel;

namespace {

const double kNaN = std::numeric_limits<double>::quiet_NaN();

std::vector<double> uniformKnots(int degree, int poles) {
    std::vector<double> knots(degree + 1, 0.0);
    for (int i = 1; i < poles - degree; ++i) knots.push_back(i);
    knots.insert(knots.end(), degree + 1, poles - degree);
    return knots;
}

// Profilo di una superficie estrusa: registra i parametri u non finiti.
class WatchedProfile final : public Curve<3> {
public:
    mutable bool sawInvalid = false;
    CurveType type() const override { return CurveType::Other; }
    Interval domain() const override { return {-1., 2.}; }
    void evaluate(double t, int order, Vec3 *out) const override {
        sawInvalid = sawInvalid || !std::isfinite(t);
        for (int i = 0; i <= order; ++i) out[i] = Vec3();
        out[0] = Vec3(t, 0, t * t);
        if (order >= 1) out[1] = Vec3(1, 0, 2 * t);
        if (order >= 2) out[2] = Vec3(0, 0, 2);
    }
};

// Curva sulla superficie, con due giunzioni a distanza di un ulp.
class AdjacentBreaks final : public Curve<3> {
public:
    CurveType type() const override { return CurveType::Other; }
    Interval domain() const override { return {0., 1.}; }
    std::vector<double> breakpoints(const Interval &range) const override {
        return {range.lo, .5, std::nextafter(.5, 1.), range.hi};
    }
    void evaluate(double t, int order, Vec3 *out) const override {
        out[0] = Vec3(t, std::sin(t), t * t);
        if (order >= 1) out[1] = Vec3(1, std::cos(t), 2 * t);
        if (order >= 2) out[2] = Vec3(0, -std::sin(t), 2);
        for (int i = 3; i <= order; ++i) out[i] = Vec3();
    }
};

}

// Con pochi poli (ricerca semplice) e con molti (ricerca con suggerimento).
FK_TEST(BSplineSpanStaysInsideForNaN) {
    for (int poles : {4, 8, 40}) {
        const auto knots = uniformKnots(3, poles);
        for (int span : {detail::findSpan(knots, 3, poles, kNaN), detail::findSpanLeft(knots, 3, poles, kNaN)})
            FK_CHECK(span >= 3 && span < poles);
        const double last = knots.back();
        FK_CHECK(detail::findSpan(knots, 3, poles, 0.) == 3 && detail::findSpan(knots, 3, poles, last) == poles - 1);
        FK_CHECK(detail::findSpanLeft(knots, 3, poles, last) == poles - 1);
        if (poles > 4) FK_CHECK(detail::findSpan(knots, 3, poles, 1.) == 4 && detail::findSpanLeft(knots, 3, poles, 1.) == 3);
    }
}

FK_TEST(BSplineEvaluationPropagatesNaN) {
    for (bool rational : {false, true}) {
        const int n = 40;
        const auto knots = uniformKnots(3, n);
        std::vector<Vec3> line, grid;
        for (int i = 0; i < n; ++i) line.emplace_back(i, i * i, 1);
        for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) grid.emplace_back(i, j, i * j);
        const BSplineCurve<3> curve(3, knots, line, rational ? std::vector<double>(n, 2.) : std::vector<double>());
        const BSplineSurface surface(3, 3, knots, knots, n, n, grid,
                                     rational ? std::vector<double>(n * n, 2.) : std::vector<double>());
        for (int order : {0, 1, 2}) {
            Vec3 c[3], s[9];
            curve.evaluate(kNaN, order, c);
            FK_CHECK(!isFinite(c[0]));
            curve.evaluateLeft(kNaN, order, c);
            FK_CHECK(!isFinite(c[0]));
            for (auto [u, v] : {std::pair{kNaN, 1.}, std::pair{1., kNaN}, std::pair{kNaN, kNaN}}) {
                surface.evaluate(u, v, order, s);
                FK_CHECK(!isFinite(s[0]));
            }
        }
    }
}

FK_TEST(PCurveFitAcceptsBreaksOneUlpApart) {
    const auto profile = std::make_shared<WatchedProfile>();
    const ExtrusionSurface surface(profile, Vec3(0, 1, 0));
    const auto curve = std::make_shared<AdjacentBreaks>();
    double deviation = 1.;
    const auto fitted = fitPCurve(surface, curve, {0., 1.}, 1e-7, &deviation);
    FK_CHECK(bool(fitted));
    FK_CHECK(!profile->sawInvalid);
    FK_CHECK(deviation <= 1e-7);
    if (!fitted) return;
    for (double t : {0., .25, .5, std::nextafter(.5, 1.), .75, 1.})
        FK_CHECK(distance(fitted->point(t), Vec2(t, std::sin(t))) < 1e-6);
}

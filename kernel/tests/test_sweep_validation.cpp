#include "fk_cancel.h"
#include "fk_parallel.h"
#include "fk_pcurve_checks.h"
#include "fk_sweep_surface_validation.h"
#include "fk_test.h"
#include <cmath>
using namespace ForgeCad::Kernel;
using namespace ForgeCad::Kernel::detail;
namespace {
SweepSurfaceChart rectangle(double x0, double x1, double y0, double y1) {
    SweepSurfaceChart c;
    c.surface =
        std::make_shared<BSplineSurface>(1, 1, std::vector<double>{0, 0, 1, 1}, std::vector<double>{0, 0, 1, 1}, 2, 2,
                                         std::vector<Vec3>{{x0, y0, 0}, {x0, y1, 0}, {x1, y0, 0}, {x1, y1, 0}});
    c.u = {x0, x1};
    c.v = {y0, y1};
    return c;
}
bool certified(const std::vector<SweepSurfaceChart> &charts) {
    SweepSurfaceValidationOptions options;
    options.maxVisits = 2000;
    options.maxDepth = 8;
    return validateSweepSurfaces(charts, options).status == SweepSurfaceValidationStatus::Certified;
}
} // namespace
FK_TEST(SweepAtlasAcceptsRegularAndCreasedSurfaces) {
    auto a = rectangle(0, 1, 0, 1), b = rectangle(1, 2, 0, 1);
    FK_CHECK(certified({a}));
    FK_CHECK(certified({a, b}));
    b.surface = std::make_shared<BSplineSurface>(1, 1, std::vector<double>{0, 0, 1, 1}, std::vector<double>{0, 0, 1, 1},
                                                 2, 2, std::vector<Vec3>{{1, 0, 0}, {1, 1, 0}, {1, 0, 1}, {1, 1, 1}});
    FK_CHECK(certified({a, b}));
    const auto contact = boundSweepSurfaceCapContact(a, Frame3({0, 0, 0}, {0, 1, 0}, {1, 0, 0}),
                                                     SweepSurfaceBoundary::VMin, {0, 1}, {0, 1}, 1e-7);
    FK_CHECK(contact.confined);
    FK_CHECK(contact.deviation <= 1e-7);
}
FK_TEST(SweepAtlasChecksDeclaredPeriodicSeams) {
    auto falsePeriodic = rectangle(0, 1, 0, 1);
    falsePeriodic.uPeriod = 1;
    FK_CHECK(!certified({falsePeriodic}));
    std::vector<SweepSurfaceChart> ring;
    for (int k = 0; k < 4; ++k) {
        const double q = std::sqrt(.5);
        const Vec3 r[4] = {{1, 0, 0}, {0, 1, 0}, {-1, 0, 0}, {0, -1, 0}};
        const Vec3 x = r[k], z = r[(k + 1) % 4], m = x + z;
        std::vector<Vec3> poles;
        for (Vec3 v : {x, m, z}) {
            poles.push_back(v);
            poles.push_back(v + Vec3(0, 0, 1));
        }
        SweepSurfaceChart c;
        c.surface = std::make_shared<BSplineSurface>(2, 1, std::vector<double>{0, 0, 0, 1, 1, 1},
                                                     std::vector<double>{0, 0, 1, 1}, 3, 2, poles,
                                                     std::vector<double>{1, 1, q, q, 1, 1});
        c.u = {double(k), double(k + 1)};
        c.v = {0, 1};
        c.uPeriod = 4;
        ring.push_back(c);
    }
    FK_CHECK(certified(ring));
    // Cambia i segni dei coefficienti e scambia U/V, incluso il seam.
    for (auto &chart : ring) {
        const auto &s = *chart.surface;
        std::vector<Vec3> points;
        std::vector<double> weights;
        for (int j = 0; j < s.vPoleCount(); ++j)
            for (int i = 0; i < s.uPoleCount(); ++i) {
                points.push_back(s.pole(i,j) - Vec3(.25,.5,.75));
                weights.push_back(s.weight(i,j));
            }
        chart.surface = std::make_shared<BSplineSurface>(s.vDegree(),s.uDegree(),s.vKnots(),s.uKnots(),
                                                        s.vPoleCount(),s.uPoleCount(),points,weights);
        std::swap(chart.u,chart.v);
        std::swap(chart.uPeriod,chart.vPeriod);
    }
    FK_CHECK(certified(ring));
}
FK_TEST(SweepAtlasLongRationalStrip) {
    // Un quarto di cilindro sottile e lungo, distante dall'origine.
    // La direzione più lunga ha derivata costante.
    SweepSurfaceChart chart;
    const double q = std::sqrt(.5);
    std::vector<Vec3> poles;
    for (Vec3 v : {Vec3(1, 0, 0), Vec3(1, 1, 0), Vec3(0, 1, 0)}) {
        poles.push_back(v + Vec3(-200, -300, -500));
        poles.push_back(v + Vec3(-200, -300, 500));
    }
    chart.surface = std::make_shared<BSplineSurface>(2, 1, std::vector<double>{0, 0, 0, 1, 1, 1},
        std::vector<double>{0, 0, 1, 1}, 3, 2, poles, std::vector<double>{1, 1, q, q, 1, 1});
    chart.u = chart.v = {0, 1};
    FK_CHECK(certified({chart}));
    auto duplicate = chart;
    duplicate.family = 1;
    FK_CHECK(!certified({chart, duplicate}));
}
FK_TEST(SweepAtlasRejectsCoincidentAndOverlappingSheets) {
    const auto a = rectangle(0, 1, 0, 1);
    FK_CHECK(!certified({a, a})); // duplicate parameter rectangle
    auto b = a;
    b.family = 1;
    FK_CHECK(!certified({a, b})); // distinct topological sheets
    b = a;
    b.u = {1, 2};
    FK_CHECK(!certified({a, b})); // folded back, same family
    b = rectangle(.5, 1.5, 0, 1);
    b.u = {1, 2};
    FK_CHECK(!certified({a, b})); // overlap and discontinuous join
}
FK_TEST(SweepAtlasNumericalAndBudgetFailuresStayUnresolved) {
    for (double scale : {1e-200, 1e200}) {
        auto c = rectangle(0, scale, 0, scale);
        c.u = {0, 1};
        c.v = {0, 1};
        FK_CHECK(!certified({c}));
    }
    SweepSurfaceValidationOptions options;
    options.maxVisits = 0;
    FK_CHECK(validateSweepSurfaces({rectangle(0, 1, 0, 1)}, options).status ==
             SweepSurfaceValidationStatus::Unresolved);
    auto uncertain = rectangle(0, 1, 0, 1);
    uncertain.weightError = 1;
    FK_CHECK(!certified({uncertain}));
}
FK_TEST(SweepAtlasPropagatesCancellation) {
    auto token = std::make_shared<std::atomic<bool>>(true);
    CancellationScope scope(token);
    bool cancelled = false;
    try {
        validateSweepSurfaces({rectangle(0, 1, 0, 1)});
    } catch (const OperationCancelled &) {
        cancelled = true;
    }
    FK_CHECK(cancelled);
}
FK_TEST(SweepAtlasInternalDiscontinuityIsRejected) {
    bool rejected = false;
    try {
        auto c = rectangle(0, 1, 0, 1);
        c.surface = std::make_shared<BSplineSurface>(
            1, 1, std::vector<double>{0, 0, .5, .5, 1, 1}, std::vector<double>{0, 0, 1, 1}, 4, 2,
            std::vector<Vec3>{{0, 0, 0}, {0, 1, 0}, {1, 0, 0}, {1, 1, 0}, {0, 0, 0}, {0, 1, 0}, {1, 0, 0}, {1, 1, 0}});
        rejected = !certified({c});
    } catch (const std::invalid_argument &) {
        rejected = true;
    }
    FK_CHECK(rejected);
}
FK_TEST(SweepAtlasDetectsFoldInsideOneCarrier) {
    auto c = rectangle(0, 1, 0, 1);
    c.surface = std::make_shared<BSplineSurface>(1, 1, std::vector<double>{0, 0, 1, 1}, std::vector<double>{0, 0, 1, 1},
                                                 2, 2, std::vector<Vec3>{{0, 0, 0}, {1, 1, 0}, {1, 0, 0}, {0, 1, 0}});
    FK_CHECK(!certified({c}));
    auto bounded = rectangle(0, 1, 0, 1);
    bounded.poleError = 1e-12;
    FK_CHECK(certified({bounded}));
}
FK_TEST(SweepAtlasQueryOwnsCarrierAndRemainsCancellable) {
    const auto makeQuery = [] { return SweepSurfaceQuery(rectangle(0, 1, 0, 1)); };
    const auto query = makeQuery();
    const auto copy = query;
    const auto projection = copy.projection(Frame3(), {.25, .75}, {.125, .875});
    FK_CHECK(projection.resolved);
    FK_CHECK(projection.lo.x() <= .25 && projection.hi.x() >= .75);
    FK_CHECK(projection.lo.y() <= .125 && projection.hi.y() >= .875);
    FK_CHECK(projection.height.lo <= 0 && projection.height.hi >= 0);
    const auto contact =
        query.capContact(Frame3({0, 0, 0}, {0, 1, 0}, {1, 0, 0}), SweepSurfaceBoundary::VMin, {0, 1}, {0, 1}, 1e-7);
    FK_CHECK(contact.confined);
    auto token = std::make_shared<std::atomic<bool>>(true);
    CancellationScope scope(token);
    bool cancelled = false;
    try {
        copy.projection(Frame3(), {0, 1}, {0, 1});
    } catch (const OperationCancelled &) {
        cancelled = true;
    }
    FK_CHECK(cancelled);
}

FK_TEST(SweepAtlasParallelBudgetsMatchSerial) {
    std::vector<SweepSurfaceChart> charts;
    for (int i=0; i<128; ++i) charts.push_back(rectangle(i,i+1,0,1));
    SweepSurfaceValidationOptions options;
    options.maxChartCells = 4;
    const auto compare = [&](bool success) {
        SweepSurfaceValidationResult results[2];
        parallelFor(2, 2, [&](std::size_t k) {
            AssemblyGaps gaps;
            RebuildScope scope(gaps, k ? 4u : 1u);
            results[k] = validateSweepSurfaces(charts, options);
        });
        const auto &a = results[0], &b = results[1];
        FK_CHECK((a.status == SweepSurfaceValidationStatus::Certified) == success);
        FK_CHECK(a.status == b.status && a.diagnostic == b.diagnostic);
        FK_CHECK(a.visits == b.visits && a.cells == b.cells && a.deepestSubdivision == b.deepestSubdivision);
        FK_CHECK(a.adjacencyDeviation == b.adjacencyDeviation);
        return a.visits;
    };
    options.maxVisits = compare(true);
    compare(true);
    --options.maxVisits;
    compare(false);
}

FK_TEST(SweepRescaleRequiresAlignedIntervals) {
    // Le due strisce hanno velocità parametriche molto diverse.
    // Lo scarto ai bordi richiede il secondo certificato. Senza
    // suddivisioni, la versione con giunzione a T deve fermarsi.
    SweepSurfaceValidationOptions options;
    options.maxDepth = 0;
    for (bool transpose : {false, true}) {
        const auto strip = [&](int side, double lo, double hi) {
            double a = side ? 1. - 1.e-9 : 0., b = side ? 101. : 1.;
            auto c = transpose ? rectangle(lo, hi, a, b) : rectangle(a, b, lo, hi);
            (transpose ? c.v : c.u) = {double(side), double(side + 1)};
            return c;
        };
        const auto a = strip(0, 0., 1.), b = strip(1, 0., .5), c = strip(1, .5, 1.);
        const auto bad = validateSweepSurfaces({a, b, c}, options);
        FK_CHECK(bad.status == SweepSurfaceValidationStatus::Unresolved);
        FK_CHECK(bad.diagnostic == "limite suddivisione superfici sweep raggiunto");
        const auto good = validateSweepSurfaces({strip(0, 0., .5), strip(0, .5, 1.), b, c}, options);
        FK_CHECK(good.status == SweepSurfaceValidationStatus::Certified);
    }
}

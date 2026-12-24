// Piegatura di piu' corpi sulla stessa mappa: la divisione del lavoro fra i
// thread, fra i corpi e dentro un corpo, non cambia un solo bit del risultato.
#include "fk_body_check.h"
#include "fk_body_io.h"
#include "fk_bspline_surface.h"
#include "fk_cancel.h"
#include "fk_mapping_fit.h"
#include "fk_mapping_work.h"
#include "fk_offset.h"
#include "fk_pcurve.h"
#include "fk_primitives.h"
#include "fk_quilt_mapping.h"
#include "fk_test.h"

#include <chrono>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <thread>

using namespace ForgeCad::Kernel;

namespace {

std::vector<double> openKnots(int poles) {
    std::vector<double> knots(4, 0.);
    for (int i = 1; i < poles - 3; ++i) knots.push_back(double(i) / (poles - 3));
    knots.insert(knots.end(), 4, 1.);
    return knots;
}

// Lamina NURBS ondulata di circa 40 x 24 mm con due facce tangenti in u = .5.
Body wavyTarget() {
    constexpr int nu = 11, nv = 16;
    std::vector<Vec3> poles;
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) {
            const double x = -20. + 40. * i / (nu - 1), y = -12. + 24. * j / (nv - 1);
            poles.emplace_back(x, y, .012 * x * x + .25 * std::sin(.45 * y) + .1 * std::cos(.3 * x));
        }
    const auto surface = std::make_shared<BSplineSurface>(3, 3, openKnots(nu), openKnots(nv), nu, nv, poles);
    const auto at = [&](double u, double v) { return surface->point(u, v); };
    const std::vector<Vec3> points{at(0, 0), at(.5, 0), at(1, 0), at(0, 1), at(.5, 1), at(1, 1)};
    const std::vector<Body::BuildEdge> edges{
        {0, 1, surface->vIso(0), {0, .5}, 0}, {1, 2, surface->vIso(0), {.5, 1}, 0}, {2, 5, surface->uIso(1), {0, 1}, 0},
        {4, 5, surface->vIso(1), {.5, 1}, 0}, {3, 4, surface->vIso(1), {0, .5}, 0}, {0, 3, surface->uIso(0), {0, 1}, 0},
        {1, 4, surface->uIso(.5), {0, 1}, 0}};
    Body::BuildFace left, right;
    left.surface = right.surface = surface;
    left.loops = {{{0, true, nullptr, 0}, {6, true, nullptr, 0}, {4, false, nullptr, 0}, {5, false, nullptr, 0}}};
    right.loops = {{{1, true, nullptr, 0}, {2, true, nullptr, 0}, {3, false, nullptr, 0}, {6, false, nullptr, 0}}};
    auto body = Body::buildSheet(points, edges, {left, right});
    if (computePCurves(body) != 0 || !checkBody(body, {true, true}).empty()) throw std::runtime_error("destinazione non valida");
    return body;
}

// Lamina piana con un bordo NURBS di molte campate, come un contorno importato.
Body scallopedSheet(double x, double y, double size, int waves, int count) {
    std::vector<Vec3> points(count);
    for (int i = 0; i < count; ++i) {
        const double a = kTwoPi * i / count, r = size * (1. + .08 * std::sin(waves * a));
        points[i] = Vec3(x + r * std::cos(a), y + r * std::sin(a), 0.);
    }
    std::vector<double> knots;
    for (int i = 0; i < count + 7; ++i) knots.push_back(i - 3.);
    points.insert(points.end(), {points[0], points[1], points[2]});
    const auto curve = std::make_shared<BSplineCurve<3>>(BSplineCurve<3>(3, knots, points).clamped());
    const Interval range = curve->domain();
    const double middle = std::floor(.5 * (range.lo + range.hi));
    Body::BuildFace face;
    face.surface = std::make_shared<Plane>(Frame3());
    face.loops = {{{0, true, nullptr, 0}, {1, true, nullptr, 0}}};
    auto body = Body::buildSheet({curve->point(range.lo), curve->point(middle)},
        {{0, 1, curve, {range.lo, middle}, 0}, {1, 0, curve, {middle, range.hi}, 0}}, {face});
    if (computePCurves(body) != 0 || !checkBody(body, {true, true}).empty()) throw std::runtime_error("lamina non valida");
    return body;
}

struct Outcome {
    std::string bytes, message;
    double deviation = 0.;
    std::vector<int> origins;
    bool operator==(const Outcome &o) const {
        return bytes == o.bytes && message == o.message && deviation == o.deviation && origins == o.origins;
    }
};
Outcome outcome(const SurfaceBendResult &result) {
    Outcome out;
    if (result.error) {
        try { std::rethrow_exception(result.error); }
        catch (const std::exception &e) { out.message = e.what(); }
        return out;
    }
    out.bytes = writeBodyBinary(result.body);
    out.deviation = result.deviation;
    for (auto face : result.body.faces())
        for (const auto &origin : result.history.origins(EntityKind::Face, face.index)) out.origins.push_back(origin.index);
    for (auto edge : result.body.edges())
        for (const auto &origin : result.history.origins(EntityKind::Edge, edge.index)) out.origins.push_back(origin.index);
    return out;
}
std::vector<Outcome> outcomes(const std::vector<SurfaceBendResult> &results) {
    std::vector<Outcome> out;
    for (const auto &result : results) out.push_back(outcome(result));
    return out;
}
// Dentro un lavoro parallelo i gruppi interni restano sul worker: e' il
// percorso in sequenza, qualunque sia il numero di core.
template <class Task>
void serially(const Task &task) {
    parallelFor(2, 2, [&](std::size_t i) { if (i == 0) task(); });
}

Frame3 at(double x, double y, double z) { return Frame3(Vec3(x, y, z), Vec3(0, 0, 1), Vec3(1, 0, 0)); }

}

FK_TEST(BatchBendMatchesSequentialBend) {
    const Body target = wavyTarget();
    const std::vector<SurfaceTargetFace> faces{{&target, target.faces()[0]}, {&target, target.faces()[1]}};
    std::vector<Body> sources;
    sources.push_back(scallopedSheet(-6., 0., 4., 9, 220));
    for (int i = 0; i < 4; ++i) sources.push_back(makeBox(at(-9. + 5. * i, -5. + 2. * i, .1 * (i % 2)), 2., 1.5, .6));
    sources.push_back(makeCylinder(at(5., -4., 0.), 1.2, .5));
    sources.push_back(scallopedSheet(6., 2., 2.5, 5, 24));
    std::vector<const Body *> pointers;
    for (const auto &source : sources) pointers.push_back(&source);

    for (double angle : {0., .35}) {
        SurfaceWrapOptions options;
        options.quilt = true;
        options.anchor = surfaceQuiltAnchor(faces);
        options.angle = angle;
        options.shift = Vec2(.2, -.3);
        std::unique_ptr<SurfaceQuiltMap> serialMap;
        std::vector<Outcome> expected;
        serially([&] {
            serialMap = std::make_unique<SurfaceQuiltMap>(faces, options.anchor);
            expected = outcomes(serialMap->bendAll(pointers, options));
        });
        const SurfaceQuiltMap map(faces, options.anchor);
        for (double u : {.1, .37, .5})
            for (double v : {.05, .4, .93}) {
                const Vec2 a = map.flatten(0, Vec2(u, v)), b = serialMap->flatten(0, Vec2(u, v));
                FK_CHECK(a.x() == b.x() && a.y() == b.y());
            }
        const auto batch = map.bendAll(pointers, options);
        FK_CHECK(outcomes(batch) == expected);
        for (std::size_t i = 0; i < batch.size(); ++i) {
            // Un corpo da solo usa tutti i worker al suo interno.
            FK_CHECK(outcome(map.bendAll({pointers[i]}, options).front()) == expected[i]);
            // Ruotato, il cilindro puo' superare il budget delle SP-curve: anche
            // il rifiuto deve essere lo stesso di prima.
            if (angle == 0.) FK_CHECK(!batch[i].error);
            if (batch[i].error) continue;
            FK_CHECK(checkBody(batch[i].body, {true, true}).empty());
            FK_CHECK(batch[i].deviation <= options.tolerance);
            FK_CHECK(batch[i].body.faces().size() == sources[i].faces().size());
            SurfaceBendResult alone;
            alone.body = map.bend(sources[i], options, &alone.history, &alone.deviation);
            FK_CHECK(outcome(alone) == expected[i]);
        }
    }
}

FK_TEST(BatchBendReportsErrorsPerSource) {
    const Body target = wavyTarget();
    const std::vector<SurfaceTargetFace> faces{{&target, target.faces()[0]}, {&target, target.faces()[1]}};
    const Body good = makeBox(at(-3., 0., 0.), 1., 1., .3), outside = makeBox(at(60., 0., 0.), 1., 1., .3),
               farther = scallopedSheet(0., 90., 3., 7, 200);
    SurfaceWrapOptions options;
    options.quilt = true;
    options.anchor = surfaceQuiltAnchor(faces);
    const SurfaceQuiltMap map(faces, options.anchor);
    const auto results = map.bendAll({&good, &outside, &good, &farther}, options);
    FK_CHECK(results.size() == 4);
    FK_CHECK(!results[0].error && !results[0].body.faces().empty());
    FK_CHECK(bool(results[1].error)); // il primo errore in ordine di sorgente c'e' sempre
    std::string first;
    try { map.bend(outside, options); } catch (const std::domain_error &e) { first = e.what(); }
    FK_CHECK(!first.empty() && outcome(results[1]).message == first);
    serially([&] { FK_CHECK(outcome(map.bendAll({&good, &outside}, options)[1]).message == first); });
    FK_CHECK(map.bendAll({}, options).empty());
    FK_CHECK_THROWS(map.bendAll({nullptr}, options));
    options.tolerance = 0.;
    FK_CHECK(bool(map.bendAll({&good}, options)[0].error));
    // La mappa resta usabile dopo gli errori.
    options.tolerance = 1e-6;
    FK_CHECK(outcome(map.bendAll({&good}, options)[0]) == outcome(results[0]));
}

FK_TEST(BatchBendCanBeCancelled) {
    const Body target = wavyTarget();
    const std::vector<SurfaceTargetFace> faces{{&target, target.faces()[0]}, {&target, target.faces()[1]}};
    const Body source = scallopedSheet(-6., 0., 4., 9, 400);
    const std::vector<const Body *> sources(40, &source);
    SurfaceWrapOptions options;
    options.quilt = true;
    options.anchor = surfaceQuiltAnchor(faces);
    const SurfaceQuiltMap map(faces, options.anchor);
    const auto token = std::make_shared<std::atomic<bool>>(false);
    CancellationScope scope(token);
    std::thread stop([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        token->store(true);
    });
    bool cancelled = false;
    try { map.bendAll(sources, options); } catch (const OperationCancelled &) { cancelled = true; }
    stop.join();
    FK_CHECK(cancelled);
    cancelled = false;
    try { SurfaceQuiltMap(faces, options.anchor); } catch (const OperationCancelled &) { cancelled = true; }
    FK_CHECK(cancelled);
}

FK_TEST(TeamCurveFitMatchesSequentialFit) {
    const auto f = [](double t) { return Vec3(std::cos(t), std::sin(3. * t), std::exp(-t * t) + (t > 2. ? t - 2. : 0.)); };
    for (int spans : {5, 32, 33, 700, 9000}) {
        std::vector<double> breaks;
        for (int i = 0; i <= spans; ++i) breaks.push_back(-1. + 5. * i / spans);
        breaks.push_back(2.);
        double expectedError = 0., error = 0.;
        const auto expected = fitCurve(f, {-1., 4.}, breaks, 1e-9, &expectedError);
        detail::RangeTeam::run(1, 6, 1, [&](std::size_t, detail::RangeTeam *team, std::size_t owner) {
            const auto curve = detail::fitCurveInTeam(f, {-1., 4.}, breaks, 1e-9, &error, team, owner);
            FK_CHECK(curve->knots() == expected->knots() && curve->poleCount() == expected->poleCount());
            FK_CHECK(!std::memcmp(curve->poles().data(), expected->poles().data(), expected->poles().size() * sizeof(Vec3)));
        });
        FK_CHECK(error == expectedError);
    }
}

FK_TEST(TeamSurfaceFitMatchesSequentialFit) {
    const auto f = [](double u, double v) { return Vec3(u, v, std::sin(3. * u) * std::cos(5. * v) + .1 * std::fabs(v - .5)); };
    const std::vector<double> us{0., .5, 1.}, vs{0., .25, .5, 1.};
    double expectedError = 0., error = 0.;
    const auto fit = [&](double &deviation, const detail::MappingWork &work) {
        return detail::fitMappingSurface(us, vs, f, {}, 1e-6, deviation, .01, 5, 0., 0., work);
    };
    const auto expected = fit(expectedError, {});
    for (unsigned threads : {2u, 7u})
        detail::RangeTeam::run(1, threads, 1, [&](std::size_t, detail::RangeTeam *team, std::size_t owner) {
            const auto surface = fit(error, {team, owner});
            const auto &a = static_cast<const BSplineSurface &>(*surface), &b = static_cast<const BSplineSurface &>(*expected);
            FK_CHECK(a.uKnots() == b.uKnots() && a.vKnots() == b.vKnots());
            FK_CHECK(a.uPoleCount() == b.uPoleCount() && a.vPoleCount() == b.vPoleCount());
            for (int i = 0; i < a.uPoleCount(); ++i)
                for (int j = 0; j < a.vPoleCount(); ++j)
                    for (int axis = 0; axis < 3; ++axis) FK_CHECK(a.pole(i, j)[axis] == b.pole(i, j)[axis]);
            FK_CHECK(error == expectedError);
        });
    // Un campione non finito e' un errore anche se lo trova un altro worker.
    const auto broken = [&](double u, double v) { return u > .7 ? Vec3(NAN, v, 0.) : f(u, v); };
    detail::RangeTeam::run(1, 4, 1, [&](std::size_t, detail::RangeTeam *team, std::size_t owner) {
        FK_CHECK_THROWS(detail::fitMappingSurface(us, vs, broken, {}, 1e-6, error, .01, 5, 0., 0., {team, owner}));
    });
}

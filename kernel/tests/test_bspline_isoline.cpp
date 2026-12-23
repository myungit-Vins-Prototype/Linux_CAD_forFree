#include "fk_bspline_isoline.h"
#include "fk_body_io.h"
#include "fk_boolean.h"
#include "fk_mass.h"
#include "fk_parallel_ranges.h"
#include "fk_offset.h"
#include "fk_primitives.h"
#include "fk_test.h"
#include <array>
#include <chrono>
#include <future>

using namespace ForgeCad::Kernel;
namespace {
BSplineSurface fixture(int degree, bool rational, double width, bool plane) {
    std::vector<double> u(degree + 1, 1.), v(4, 0.);
    u.insert(u.end(), degree + 1, 1. + width);
    for (double x : {.15, .3, .30000001, .6, .8}) v.insert(v.end(), 3, x);
    v.insert(v.end(), 4, 1.);
    const int nv = int(v.size()) - 4;
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (int i = 0; i <= degree; ++i) for (int j = 0; j < nv; ++j) {
        poles.push_back({200000. + (plane ? 0. : .4 * std::sin(double(i + j))),
                         20. * i / degree + .2 * std::sin(double(j)), 6. * j});
        if (rational) weights.push_back(1. + .2 * std::sin(double(i + j)));
    }
    return BSplineSurface(degree, 3, u, v, degree + 1, nv, poles, weights);
}
void compare(const BSplineSurface &surface, double u, const Interval &window, bool plane) {
    const detail::BSplineUIsoline iso(surface, u, window);
    for (double v : {-.01, 0., .12, .15, .3, .300000005, .30000001, .6, .81, 1., 1.01}) {
        Vec3 expected[4], got[4];surface.evaluate(u, v, 1, expected);iso.evaluate(v, got);
        for (int k = 0; k < 3; ++k) {
            FK_CHECK(isFinite(got[k]));
            FK_CHECK(norm(got[k] - expected[k]) <= (k ? 2e-12 * (1. + norm(expected[k])) : 2e-9));
            if (plane) FK_CHECK(got[k].x() == (k ? 0. : 200000.));
        }
    }
    std::vector<std::future<Vec3>> reads;
    for (int i = 0; i < 4; ++i) reads.push_back(std::async(std::launch::async, [&] {
        Vec3 jet[4];iso.evaluate(.4, jet);return jet[0];
    }));
    const Vec3 first = reads.front().get();
    for (int i = 1; i < 4; ++i) FK_CHECK(norm(reads[i].get() - first) == 0.);
}
}
FK_TEST(BSplineIsolineJetsAndInstances) {
    for (int degree : {3, 34}) for (bool rational : {false, true}) for (double width : {1., 1e-8}) {
        const auto surface = fixture(degree, rational, width, false);
        for (double t : {.125, .5, .875}) compare(surface, 1. + t * width, {.2, .8}, false);
        const auto plane = fixture(degree, rational, width, true);
        compare(plane, 1. + .4 * width, {0., 1.}, true);
        const BSplineSurface placed(std::make_shared<const BSplineSurface>(surface),
                                  Transform3::translation(Vec3(-123., 71., 5.)) * Transform3::scaling(Vec3(), -1.));
        compare(placed, 1. + .3 * width, {0., 1.}, false);
    }
}
FK_TEST(BSplineIsolineRejectsInvalidAndCancels) {
    const auto surface = fixture(3, true, 1., false);
    FK_CHECK_THROWS(detail::BSplineUIsoline(surface, 1.5, {1., 0.}));
    FK_CHECK_THROWS(detail::BSplineUIsoline(surface, std::numeric_limits<double>::infinity(), {0., 1.}));
    CancellationScope cancelled(std::make_shared<std::atomic<bool>>(true));
    FK_CHECK_THROWS(detail::BSplineUIsoline(surface, 1.5, {0., 1.}));
}
FK_TEST(BSplineIsolineMassAnalyticAndParallel) {
    const Frame3 frame(Vec3(200000., -17., 31.), normalized(Vec3(.3, .7, .5)), Vec3(1., 0., 0.));
    const Frame3 second(frame.toGlobal(Vec3(500., 0., 0.)), frame.zDir(), frame.xDir());
    Body body = booleanOperation(makeBox(frame, 20., 30., 40.), makeBox(second, 20., 30., 40.),
                                 BooleanOperation::Unite);
    FK_CHECK(body.faces().size() >= 8); // esercita davvero la quadratura parallela
    // Griglia densa che rappresenta esattamente i sei piani del box. Le
    // SP-curve mantengono gli stessi parametri; non si cambiano i contorni.
    for (auto f : body.faces()) {
        const auto support = static_cast<const Plane &>(*body.face(f).surface);
        std::vector<double> u(4, -100.), v(4, -100.);
        u.insert(u.end(), 4, 100.);
        for (int i = 1; i < 40; ++i) v.push_back(-100. + 5. * i);
        v.insert(v.end(), 4, 100.);
        const int nv = int(v.size()) - 4;
        std::vector<Vec3> poles;
        for (int i = 0; i < 4; ++i) for (int j = 0; j < nv; ++j) {
            const double x = (u[i + 1] + u[i + 2] + u[i + 3]) / 3.;
            const double y = (v[j + 1] + v[j + 2] + v[j + 3]) / 3.;
            poles.push_back(support.point(x, y));
        }
        body.face(f).surface = std::make_shared<const BSplineSurface>(3, 3, u, v, 4, nv, poles);
    }
    const auto before = writeBodyBinary(body);
    for (ShellId id : body.shells())
        FK_CHECK_NEAR(detail::shellSignedVolume(body, id), 24000., 2.4e-5);
    const auto parallel = massProperties(body, 1e-10);
    ++parallelDepth;const auto serial = massProperties(body, 1e-10);--parallelDepth;
    FK_CHECK_NEAR(parallel.volume, 48000., 4.8e-5);
    FK_CHECK(norm(parallel.centroid - frame.toGlobal(Vec3(260., 15., 20.))) < 1e-7);
    FK_CHECK_NEAR(parallel.area, 10400., 1.04e-5);
    FK_CHECK(parallel.volume == serial.volume);
    FK_CHECK(parallel.area == serial.area);
    FK_CHECK(norm(parallel.centroid - serial.centroid) == 0.);
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j)
        FK_CHECK(parallel.inertia[i][j] == serial.inertia[i][j]);
    FK_CHECK_NEAR(parallel.inertia[0][0] + parallel.inertia[1][1] + parallel.inertia[2][2],
                  48000. * (20.*20. + 30.*30. + 40.*40.) / 6. + 48000. * 500.*500. / 2., 6.);
    FK_CHECK(writeBodyBinary(body) == before);
}

FK_TEST(MassAffineTrimCrossesAnInteriorSurfaceKnot) {
    constexpr double knot = 0.2134171894537;
    std::vector<Vec3> poles;
    // z=h(u)*v*(1-v), h is piecewise linear. The four straight trim
    // curves do not have a break at the crease in the support.
    for (const Vec2 row : {Vec2{0, 0}, Vec2{knot, 1}, Vec2{1, 0}})
        for (int j = 0; j < 3; ++j)
            poles.emplace_back(row.x(), 0.5 * j, j == 1 ? row.y() / 2.0 : 0.0);
    const auto surface = std::make_shared<BSplineSurface>(
        1, 2, std::vector<double>{0, 0, knot, 1, 1},
        std::vector<double>{0, 0, 0, 1, 1, 1}, 3, 3, poles);
    for (bool sense : {true, false}) {
        const std::vector<Vec3> points = sense
            ? std::vector<Vec3>{{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}}
            : std::vector<Vec3>{{0, 0, 0}, {0, 1, 0}, {1, 1, 0}, {1, 0, 0}};
        std::vector<Body::BuildEdge> edges;
        std::vector<Body::BuildFin> fins;
        for (int i = 0; i < 4; ++i) {
            const Vec3 &a = points[i], &b = points[(i + 1) % 4];
            const auto uv = std::make_shared<BSplineCurve<2>>(
                1, std::vector<double>{0, 0, 1, 1},
                std::vector<Vec2>{{a.x(), a.y()}, {b.x(), b.y()}});
            edges.push_back({i, (i + 1) % 4, std::make_shared<Line<3>>(a, b - a), {0, 1}});
            fins.push_back({i, true, uv});
        }
        const Body body = Body::buildSheet(points, edges, {{surface, sense, {fins}}});
        // Independent integral of sqrt(1 + z_u^2 + z_v^2), split at u=knot.
        FK_CHECK_NEAR(faceArea(body, body.faces().front()), 1.135306558113121, 2e-12);
    }
}

FK_TEST(BSplineShortSpanKeepsTransverseVariationOutOfTheDerivative) {
    const double width = std::ldexp(1., -30);
    const std::vector<double> narrow{0., 0., 0., 0., width, width, width, width};
    const std::vector<double> unit{0., 0., 0., 0., 1., 1., 1., 1.};
    const std::array<double, 4> x{0., 1e9, -1e9, 10.};
    const std::array<double, 4> z{1e8, -9e8, 2e8, 3.};
    for (bool transpose : {false, true}) {
        std::vector<Vec3> poles;
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
            const int along = transpose ? j : i, across = transpose ? i : j;
            poles.push_back({x[across], along * width, z[across]});
        }
        const BSplineSurface surface(3, 3, transpose ? unit : narrow, transpose ? narrow : unit, 4, 4, poles);
        for (double across : {.17, .37, .82}) {
            const double along = .23 * width;
            const double u = transpose ? across : along, v = transpose ? along : across;
            const int index = Surface::derivativeIndex(transpose ? 0 : 1, transpose ? 1 : 0, 1);
            Vec3 direct[4];
            surface.evaluate(u, v, 1, direct);
            FK_CHECK_NEAR(distance(direct[index], {0., 3., 0.}), 0., 1e-12);
            if (!transpose) {
                Vec3 contracted[4];
                detail::BSplineUIsoline(surface, u, {0., 1.}).evaluate(v, contracted);
                FK_CHECK_NEAR(distance(contracted[index], {0., 3., 0.}), 0., 1e-12);
            }
        }
    }
}

FK_TEST(BSplineBasisSampleTracksSurfaceAndParameter) {
    const auto a = fixture(3, false, 1., false), b = fixture(34, false, 1., true);
    const auto rational = fixture(3, true, 1., false);
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (int i = 0; i < 2; ++i) for (int j = 0; j < 6; ++j) {
        poles.emplace_back(i, j, .3 * i * j);
        weights.push_back(1. + .1 * j);
    }
    const BSplineSurface quintic(1, 5, {1., 1., 2., 2.}, {0., 0., 0., 0., 0., 0., 1., 1., 1., 1., 1., 1.},
                                  2, 6, poles, weights);
    const BSplineSurface placed(std::make_shared<const BSplineSurface>(a),
                                Transform3::translation(Vec3(1., -3., 7.)));
    detail::BSplineUIsoline::BasisSample sample;
    for (const auto *surface : {&a, &b, &placed, &rational, &quintic, &a}) {
        for (double u : {1.125, 1.875}) {
            const detail::BSplineUIsoline iso(*surface, u, {.2, .8});
            for (double v : {.3, .3, .300000005, .6, .9, .3}) {
                Vec3 direct[4], cached[4];
                iso.evaluate(v, direct);
                iso.evaluate(v, cached, sample);
                for (int i = 0; i < 4; ++i) FK_CHECK(norm(direct[i] - cached[i]) == 0.);
            }
        }
    }
    const detail::BSplineUIsoline iso(a, 1.5, {.2, .8});
    Vec3 jet[4];
    iso.evaluate(.3, jet, sample);
    CancellationScope cancelled(std::make_shared<std::atomic<bool>>(true));
    bool stopped = false;
    try { iso.evaluate(.3, jet, sample); } catch (const OperationCancelled &) { stopped = true; }
    FK_CHECK(stopped);
}

FK_TEST(SharedRangesHaveBoundedOwnersAndPropagateFailures) {
    std::array<std::atomic<int>, 7 * 257> visits{};
    for (auto &v : visits) v.store(0);
    std::atomic<int> active{0};
    std::atomic<bool> invalid{false};
    PrecisionScope precision(kMinimumCalculationAccuracy);
    const double accuracy = linearResolution();
    detail::RangeTeam::run(7, 4, 2, [&](std::size_t face, detail::RangeTeam *team, std::size_t worker) {
        if (!team) throw std::logic_error("gruppo mancante");
        if (++active > 2) invalid = true;
        team->share(worker, 257, 13, [&](std::size_t i, std::size_t slot) {
            if (slot >= 4 || parallelDepth != 1 || linearResolution() != accuracy) invalid = true;
            ++visits[face * 257 + i];
        });
        --active;
    });
    FK_CHECK(!invalid && active == 0);
    for (const auto &v : visits) FK_CHECK(v == 1);

    // In un worker gia' attivo non si crea un altro gruppo.
    std::atomic<int> nested{0};
    parallelFor(2, 2, [&](std::size_t) {
        detail::RangeTeam::run(3, 4, 2, [&](std::size_t, detail::RangeTeam *team, std::size_t worker) {
            if (team || worker != 0 || parallelDepth != 1) invalid = true;
            ++nested;
        });
    });
    FK_CHECK(!invalid && nested == 6);

    // Con una riserva esplicita solo i due slot assegnati possono
    // partecipare. Ogni blocco di ogni proprietario è eseguito una volta.
    std::array<std::atomic<int>, 2 * 7 * 257> counts{};
    for (auto &v : counts) v.store(0);
    parallelFor(2, 2, [&](std::size_t job) {
        detail::RangeTeam::run(7, 8, 8, [&](std::size_t face, detail::RangeTeam *team, std::size_t owner) {
            if (!team) throw std::logic_error("riserva non utilizzata");
            team->share(owner, 257, 13, [&](std::size_t i, std::size_t slot) {
                if (slot >= 2 || linearResolution() != accuracy) invalid = true;
                ++counts[(job * 7 + face) * 257 + i];
            });
        }, 2);
    });
    FK_CHECK(!invalid && parallelDepth == 0);
    for (const auto &v : counts) FK_CHECK(v == 1);

    // L'unico proprietario lascia un blocco all'aiutante. Un errore
    // nell'aiutante deve essere osservato prima del ritorno di share.
    std::promise<void> taken;
    auto ready = taken.get_future();
    bool caught = false;
    try {
        detail::RangeTeam::run(1, 2, 1, [&](std::size_t, detail::RangeTeam *team, std::size_t owner) {
            if (!team) throw std::logic_error("gruppo mancante");
            team->share(owner, 2, 1, [&](std::size_t i, std::size_t worker) {
                if (owner != worker) {
                    taken.set_value();
                    throw std::domain_error("assistente");
                }
                if (!i && ready.wait_for(std::chrono::seconds(5)) != std::future_status::ready)
                    throw std::runtime_error("lavoro non condiviso");
            });
        });
    } catch (const std::domain_error &error) { caught = std::string(error.what()) == "assistente"; }
    FK_CHECK(caught);

    auto token = std::make_shared<std::atomic<bool>>(false);
    CancellationScope scope(token);
    bool cancelled = false;
    try {
        detail::RangeTeam::run(1, 3, 1, [&](std::size_t, detail::RangeTeam *team, std::size_t owner) {
            if (!team) throw std::logic_error("gruppo mancante");
            team->share(owner, 256, 8, [&](std::size_t, std::size_t) {
                token->store(true);
                cancellationPoint();
            });
        });
    } catch (const OperationCancelled &) { cancelled = true; }
    FK_CHECK(cancelled && parallelDepth == 0);
}

FK_TEST(DenseFaceSpansKeepOrderedFluxAndMoments) {
    const Frame3 frame(Vec3(), Vec3(0., 0., 1.), Vec3(1., 0., 0.));
    std::vector<Vec2> polygon;
    for (int i = 0; i < 10; ++i) {
        const double t = i * kTwoPi / 10.;
        polygon.emplace_back(10. * std::cos(t), 10. * std::sin(t));
    }
    Body body = makePrism(frame, polygon, {}, 8.);
    // Piani lineari a nodi fitti, con centinaia di campate lungo il bordo.
    std::vector<double> u{-20.}, v{-20.};
    for (int i = -640; i <= 640; ++i) u.push_back(i / 32.);
    for (int j = -10; j <= 10; ++j) v.push_back(j * 2.);
    u.push_back(20.);
    v.push_back(20.);
    const int nu = int(u.size()) - 2, nv = int(v.size()) - 2;
    const auto face = body.faces().front();
    const auto &support = dynamic_cast<const Plane &>(*body.face(face).surface);
    std::vector<Vec3> poles;
    for (int i = 0; i < nu; ++i) for (int j = 0; j < nv; ++j)
        poles.push_back(support.point(u[i + 1], v[j + 1]));
    body.face(face).surface = std::make_shared<BSplineSurface>(1, 1, u, v, nu, nv, poles);
    const auto shell = body.shells().front();
    const auto measure = [&] { return std::make_pair(detail::shellSignedVolume(body, shell), massProperties(body)); };
    struct Nested { Nested() { ++parallelDepth; } ~Nested() { --parallelDepth; } };
    const auto serial = [&] { Nested nested; return measure(); }();
    const auto parallel = measure();
    FK_CHECK_NEAR(parallel.first, 4000. * std::sin(kTwoPi / 10.), 1e-6);
    FK_CHECK(serial.first == parallel.first);
    FK_CHECK(serial.second.volume == parallel.second.volume && serial.second.area == parallel.second.area);
    FK_CHECK(norm(serial.second.centroid - parallel.second.centroid) == 0.);
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j)
        FK_CHECK(serial.second.inertia[i][j] == parallel.second.inertia[i][j]);

    // La stessa superficie ha oltre 4096 poli. Il fit dei bordi e
    // delle celle deve preservare anche la topologia della lamina.
    const auto input = writeBodyBinary(body);
    std::vector<FaceOffset> specs;
    for (auto id : body.faces()) specs.push_back({id, -.1, false, {}});
    const auto local = [&] {
        Nested nested;
        return offsetJoinedFaces(body, specs, 1e-7);
    }();
    const auto fitted = offsetJoinedFaces(body, specs, 1e-7);
    FK_CHECK(writeBodyBinary(local.body) == writeBodyBinary(fitted.body));
    FK_CHECK(writeBodyBinary(body) == input);
}

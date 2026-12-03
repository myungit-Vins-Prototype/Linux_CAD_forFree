#include "fk_body_check.h"
#include "fk_body_io.h"
#include "fk_bspline.h"
#include "fk_bspline_surface.h"
#include "fk_cancel.h"
#include "fk_classify_uv.h"
#include "fk_history.h"
#include "fk_planar.h"
#include "fk_predicates.h"
#include "fk_primitives.h"
#include "fk_sheet.h"
#include "fk_surface_mapping.h"
#include "fk_surface_mapping_bounds.h"
#include "fk_test.h"

#include <algorithm>
#include <array>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace ForgeCad::Kernel;

namespace {
constexpr double tolerance = 1e-6;
constexpr double center = 3. / 16.;
constexpr double peakPole = (9. / 4.) * 1e-4;

BSplineSurface localizedCarrier(bool bump) {
    const std::vector<double> knots{0, 0, 0, 0, 46. / 256., 47. / 256.,
        48. / 256., 49. / 256., 50. / 256., 1, 1, 1, 1};
    std::vector<Vec3> poles;
    for (int i = 0; i < 9; ++i) {
        const double x = (knots[i + 1] + knots[i + 2] + knots[i + 3]) / 3.;
        for (int j = 0; j < 9; ++j) {
            const double y = (knots[j + 1] + knots[j + 2] + knots[j + 3]) / 3.;
            poles.emplace_back(x, y, bump && i == 4 && j == 4 ? peakPole : 0.);
        }
    }
    return BSplineSurface(3, 3, knots, knots, 9, 9, poles);
}

void unchangedCarrier(const BSplineSurface &actual, const BSplineSurface &before) {
    FK_CHECK(!actual.basis() && !before.basis());
    FK_CHECK(actual.uDegree() == before.uDegree() && actual.vDegree() == before.vDegree());
    FK_CHECK(actual.uKnots() == before.uKnots() && actual.vKnots() == before.vKnots());
    FK_CHECK(actual.uPoleCount() == before.uPoleCount() && actual.vPoleCount() == before.vPoleCount());
    for (int i = 0; i < before.uPoleCount(); ++i) for (int j = 0; j < before.vPoleCount(); ++j) {
        const Vec3 a = actual.pole(i, j), b = before.pole(i, j);
        for (int k = 0; k < 3; ++k) FK_CHECK(a[k] == b[k]);
        FK_CHECK(actual.weight(i, j) == before.weight(i, j));
    }
}

std::string historyStamp(const BodyHistory &history) {
    std::ostringstream out;
    out << history.operandCount();
    for (auto kind : {EntityKind::Vertex, EntityKind::Edge, EntityKind::Face}) {
        out << ':' << history.resultSize(kind);
        for (int i = 0; i < history.resultSize(kind); ++i) {
            out << '/' << history.isDeclared(kind, i);
            for (const auto &origin : history.origins(kind, i))
                out << ',' << origin.operand << ',' << int(origin.kind) << ',' << origin.index
                    << ',' << int(origin.relation);
        }
    }
    return out.str();
}

void checkFaceOrigins(const Body &source, const Body &result, const BodyHistory &history) {
    FK_CHECK(history.operandCount() == 1);
    for (auto face : result.faces()) {
        FK_CHECK(history.isDeclared(EntityKind::Face, face.index));
        const auto &origins = history.origins(EntityKind::Face, face.index);
        FK_CHECK(origins.size() == 1);
        if (origins.size() != 1) continue;
        const auto &origin = origins.front();
        FK_CHECK(origin.operand == 0 && origin.kind == EntityKind::Face
            && origin.relation == HistoryRelation::Modified);
        FK_CHECK(source.contains(FaceId{origin.index}));
    }
}

SurfaceWrapOptions wrapOptions() {
    SurfaceWrapOptions options;
    options.anchor = {0, 0};
    options.tolerance = tolerance;
    return options;
}
}

FK_TEST(MappingGlobalNativeBumpHasIndependentInteriorWitness) {
    const auto target = localizedCarrier(true);
    // Cardinal cubic B_4 has knots 46..50 / 256. At its center 48/256,
    // its value is (4 - 6*0^2 + 3*0^3)/6 = 2/3, its derivative is zero.
    // Tensor-product height is therefore 4/9 of the ONLY nonzero Z pole.
    // This oracle does not evaluate the production basis or mapping callback.
    const double expectedHeight = (4. / 9.) * peakPole;
    FK_CHECK_NEAR(expectedHeight, 1e-4, 1e-19);
    const Vec3 witness(center, center, expectedHeight);
    FK_CHECK(distance(target.point(center, center), witness) <= 1e-15);
    FK_CHECK(distance(target.normal(center, center), Vec3(0, 0, 1)) <= 1e-12);
    // The peak's entire support lies strictly inside the box footprint;
    // its boundary is flat, so correct edge/fin checks cannot detect its loss.
    for (double t : {0., center, 1.}) {
        FK_CHECK(target.point(0, t).z() == 0. && target.point(1, t).z() == 0.);
        FK_CHECK(target.point(t, 0).z() == 0. && target.point(t, 1).z() == 0.);
    }
}

FK_TEST(MappingGlobalFlatCarrierWithSameKnotsSucceeds) {
    const auto source = makeBox(Frame3(), 1, 1, .001);
    const auto sourceBefore = writeBodyBinary(source);
    const auto target = localizedCarrier(false), targetBefore = target;
    BodyHistory history;
    double deviation = -123;
    const auto options = wrapOptions();
    // Exceptions are failures: this control prevents blanket rejection of
    // valid native carriers merely because they have narrow knot spans.
    const auto result = wrapBodyOnSurface(source, target, options, &history, &deviation);
    FK_CHECK(!result.isSheet() && result.faces().size() == source.faces().size());
    FK_CHECK(checkBody(result, {true, true}).empty());
    FK_CHECK(std::isfinite(deviation) && deviation >= 0 && deviation <= tolerance);
    checkFaceOrigins(source, result, history);
    for (auto vertex : result.vertices()) {
        const auto &origins = history.origins(EntityKind::Vertex, vertex.index);
        FK_CHECK(history.isDeclared(EntityKind::Vertex, vertex.index) && origins.size() == 1);
        if (origins.size() != 1) continue;
        FK_CHECK(origins.front().operand == 0 && origins.front().kind == EntityKind::Vertex);
        const VertexId parent{origins.front().index};
        FK_CHECK(source.contains(parent));
        if (source.contains(parent))
            FK_CHECK(distance(result.vertex(vertex).point, source.vertex(parent).point) <= tolerance);
    }
    FK_CHECK(writeBodyBinary(result) == writeBodyBinary(wrapBodyOnSurface(source, target, options, nullptr)));
    FK_CHECK(writeBodyBinary(source) == sourceBefore);
    unchangedCarrier(target, targetBefore);
}

FK_TEST(MappingGlobalSolidBumpRejectsSpecificUnprovenCarrierBeforePublication) {
    const auto source = makeBox(Frame3(), 1, 1, .001);
    const auto sourceBefore = writeBodyBinary(source);
    const auto target = localizedCarrier(true), targetBefore = target;
    auto history = sameIndexHistory(source, source);
    const auto oldHistory = historyStamp(history);
    double deviation = -123;
    bool rejected = false;
    try {
        (void)wrapBodyOnSurface(source, target, wrapOptions(), &history, &deviation);
    } catch (const std::domain_error &error) {
        rejected = true;
        FK_CHECK(std::string(error.what()).find("residuo globale del carrier") != std::string::npos);
    }
    // An unrelated exception escapes to the runner and fails this test.
    FK_CHECK(rejected);
    FK_CHECK(deviation == -123 && historyStamp(history) == oldHistory);
    FK_CHECK(writeBodyBinary(source) == sourceBefore);
    unchangedCarrier(target, targetBefore);
}

FK_TEST(MappingGlobalZeroHeightBottomIdentityRetainsTheRealBump) {
    const auto source = makePlaneSheet(Frame3(Vec3(.5, .5, 0), Vec3(0, 0, 1), Vec3(1, 0, 0)), .5);
    const auto sourceBefore = writeBodyBinary(source);
    const auto target = localizedCarrier(true), targetBefore = target;
    BodyHistory history;
    double deviation = -123;
    const auto options = wrapOptions();
    // A sheet at zero normal height has an exact carrier route. It is a
    // positive reference for the solid's bottom, not a fitted solid control.
    const auto result = wrapBodyOnSurface(source, target, options, &history, &deviation);
    FK_CHECK(result.isSheet() && result.faces().size() == 1);
    FK_CHECK(checkBody(result, {true, true}).empty());
    FK_CHECK(std::isfinite(deviation) && deviation >= 0 && deviation <= tolerance);
    checkFaceOrigins(source, result, history);
    if (result.faces().size() == 1) {
        const auto face = result.faces().front();
        FK_CHECK(distance(result.face(face).surface->point(center, center),
            Vec3(center, center, (4. / 9.) * peakPole)) <= tolerance);
        FK_CHECK(FaceParameterClassifier(result, face, tolerance).classify({center, center})
            == PointLocation::Inside);
    }
    FK_CHECK(writeBodyBinary(result) == writeBodyBinary(wrapBodyOnSurface(source, target, options, nullptr)));
    FK_CHECK(writeBodyBinary(source) == sourceBefore);
    unchangedCarrier(target, targetBefore);
}


FK_TEST(MappingGlobalPeriodicNativeBumpRejectsBeforePublicationWithFlatControl) {
    const auto source = makeBox(Frame3(), .75, .75, .001);
    const auto sourceBefore = writeBodyBinary(source);
    for (bool alongU : {true, false}) for (bool bump : {false, true}) {
        const auto native = localizedCarrier(bump);
        std::vector<Vec3> poles;
        for (int i = 0; i < native.uPoleCount(); ++i)
            for (int j = 0; j < native.vPoleCount(); ++j) poles.push_back(native.pole(i, j));
        const BSplineSurface target(3, 3, native.uKnots(), native.vKnots(),
            native.uPoleCount(), native.vPoleCount(), poles, {}, alongU, !alongU);
        auto history = sameIndexHistory(source, source);
        const auto oldHistory = historyStamp(history);
        double deviation = -123;
        bool rejected = false;
        try {
            const auto result = wrapBodyOnSurface(source, target, wrapOptions(), &history, &deviation);
            FK_CHECK(!bump);
            FK_CHECK(checkBody(result, {true, true}).empty());
            FK_CHECK(std::isfinite(deviation) && deviation >= 0 && deviation <= tolerance);
            checkFaceOrigins(source, result, history);
        } catch (const std::domain_error &error) {
            rejected = true;
            FK_CHECK(bump);
            FK_CHECK(std::string(error.what()).find("residuo globale del carrier") != std::string::npos);
        }
        FK_CHECK(rejected == bump);
        if (bump) FK_CHECK(deviation == -123 && historyStamp(history) == oldHistory);
        FK_CHECK(writeBodyBinary(source) == sourceBefore);
        unchangedCarrier(target, native);
        FK_CHECK(target.isUPeriodic() == alongU && target.isVPeriodic() != alongU);
    }
}

namespace {
Body nonlinearProjectionQuilt(double bump, bool bothAxes = false, bool threePatches = false, double shear = 0.) {
    const auto graph = [bothAxes, shear](double lo, double hi, double relief) {
        std::vector<double> u{lo, lo, lo}, v{-2., -2., -2.};
        if (lo == 0.)
            u.insert(u.end(), {1200. / 4096., 1240. / 4096., 1256. / 4096., 1257. / 4096.});
        // At the shear fixture's anchor, a one-sided knot evaluates the
        // exact Cartesian contact frame. The two sides use the same polynomial.
        if (shear != 0.) v.insert(v.end(), {0., 0.});
        if (lo == 0. || shear != 0.)
            v.insert(v.end(), {640. / 4096., 680. / 4096., 696. / 4096., 697. / 4096.});
        u.insert(u.end(), 3, hi);
        v.insert(v.end(), 3, 2.);
        std::vector<Vec3> poles;
        for (std::size_t i = 0; i + 3 < u.size(); ++i) {
            for (std::size_t j = 0; j + 3 < v.size(); ++j) {
                // The projected abscissa is x=u+u*u/1024. The seam is x=0.
                const double uu = u[i + 1] * u[i + 2];
                poles.emplace_back(.5 * (u[i + 1] + u[i + 2]) + uu / 1024. + shear * .5 * (v[j + 1] + v[j + 2]),
                    .5 * (v[j + 1] + v[j + 2]) + (bothAxes ? v[j + 1] * v[j + 2] / 1024. : 0.),
                    uu / 512. + (i == 3 && j == (shear != 0. ? 5u : 3u) ? relief : 0.));
            }
        }
        return std::make_shared<BSplineSurface>(2, 2, u, v, u.size() - 3, v.size() - 3, poles);
    };
    const auto cuts = threePatches ? std::vector<double>{-2., -.5, 0., 2.}
                                  : std::vector<double>{-2., 0., 2.};
    const int count = int(cuts.size()) - 1;
    const auto surfaceAt = [count](int i) { return std::min(i, count - 1); };
    std::vector<std::shared_ptr<BSplineSurface>> surfaces;
    for (int i = 0; i < count; ++i)
        surfaces.push_back(graph(cuts[i], cuts[i + 1], i == count - 1 ? bump : 0.));
    std::vector<Vec3> points;
    for (double v : {-2., 2.}) for (int i = 0; i <= count; ++i)
        points.push_back(surfaces[surfaceAt(i)]->point(cuts[i], v));
    std::vector<Body::BuildEdge> edges;
    for (int row = 0; row < 2; ++row) for (int i = 0; i < count; ++i)
        edges.push_back({row * (count + 1) + i, row * (count + 1) + i + 1,
            surfaces[i]->vIso(row == 0 ? -2. : 2.), {cuts[i], cuts[i + 1]}, 0});
    for (int i = 0; i <= count; ++i)
        edges.push_back({i, i + count + 1, surfaces[surfaceAt(i)]->uIso(cuts[i]), {-2., 2.}, 0});
    const auto horizontal = [](double v) {
        return std::make_shared<Line<2>>(Vec2(0., v), Vec2(1., 0.));
    };
    const auto vertical = [](double u) {
        return std::make_shared<Line<2>>(Vec2(u, 0.), Vec2(0., 1.));
    };
    std::vector<Body::BuildFace> faces;
    for (int i = 0; i < count; ++i) {
        Body::BuildFace face;
        face.surface = surfaces[i];
        face.loops = {{{i, true, horizontal(-2.), 0}, {2 * count + i + 1, true, vertical(cuts[i + 1]), 0},
                       {count + i, false, horizontal(2.), 0}, {2 * count + i, false, vertical(cuts[i]), 0}}};
        faces.push_back(std::move(face));
    }
    auto quilt = Body::buildSheet(points, edges, faces);
    if (!checkBody(quilt, {true, true}).empty())
        throw std::domain_error("invalid nonlinear projection fixture");
    return quilt;
}
}

FK_TEST(MappingGlobalNonlinearProjectionOnTwoAndThreeCurvedPatches) {
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto sourceBefore = writeBodyBinary(source);
    const auto sourceFace = source.faces().front();
    auto options = wrapOptions();
    options.angle = .4;
    options.shift = {.05, -.08};
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    // The central piece of the localized quadratic basis has its extremum
    // at t=17/73. Construct the physical projection independently of Newton.
    constexpr double t = 17. / 73.;
    constexpr double u = (1240. + 16. * t) / 4096., v = (680. + 16. * t) / 4096.;
    constexpr double weight = (40. + 16. * t) / 56. * (1. - t) + (17. - 16. * t) / 17. * t;
    const double c = std::cos(options.angle), s = std::sin(options.angle);
    const auto sourceAt = [&](double x, double y) {
        const auto xy = Vec2(x, y) - options.shift;
        return Vec2(c * xy.x() + s * xy.y(), -s * xy.x() + c * xy.y());
    };
    struct Trial { bool threePatches, bothAxes; double shear; };
    for (const Trial &trial :
         {Trial{false, false, 0.}, {false, true, 0.}, {true, false, 0.}, {true, true, 0.}, {true, true, .25}})
    for (double bump : {0., 1e-8, -1e-8, 2.5e-8, -4.4e-8}) {
        const bool threePatches = trial.threePatches, bothAxes = trial.bothAxes;
        const double shear = trial.shear;
        const auto projectedY = [bothAxes](double v) { return v + (bothAxes ? v * v / 1024. : 0.); };
        const auto quilt = nonlinearProjectionQuilt(bump, bothAxes, threePatches, shear);
        const auto targetBefore = writeBodyBinary(quilt);
        const auto faces = quilt.faces();
        std::vector<SurfaceTargetFace> targets;
        for (auto face : faces) targets.push_back({&quilt, face});
        if (faces.size() == 3) std::swap(targets[0], targets[1]);
        const auto reliefFace = faces.back();
        FK_CHECK(faces.size() == (threePatches ? 3u : 2u));
        // All source material stays at zero normal height (a foil, no solid
        // thickness). The three-patch control crosses BOTH shared curved seams.
        for (std::size_t i = 1; i < faces.size(); ++i) {
            const double seam = threePatches && i == 1 ? -.5 : 0.;
            const auto &left = *quilt.face(faces[i - 1]).surface;
            const auto &right = *quilt.face(faces[i]).surface;
            for (double y : {-1., 0., 1.}) {
                FK_CHECK(distance(left.point(seam, y), right.point(seam, y)) < 1e-14);
                FK_CHECK(distance(left.normal(seam, y), right.normal(seam, y)) < 1e-12);
            }
        }

        const auto peak = Vec3(u + u * u / 1024. + shear * v, projectedY(v), u * u / 512. + bump * weight * weight);
        FK_CHECK(distance(peak, quilt.face(reliefFace).surface->point(u, v)) < 1e-14);
        const auto where = sourceAt(peak.x(), peak.y());
        FK_CHECK(FaceParameterClassifier(source, sourceFace, 1e-8).classify(where) == PointLocation::Inside);
        FK_CHECK(FaceParameterClassifier(quilt, reliefFace, 1e-8).classify(Vec2(u, v)) == PointLocation::Inside);
        auto history = sameIndexHistory(source, source);
        const auto oldHistory = historyStamp(history);
        double deviation = -123.;
        const bool mustReject = std::abs(bump) > 2e-8 && !(shear != 0. && bump > 0.);
        bool rejected = false;
        try {
            const auto result = wrapBodyOnFaces(source, targets, options, &history, &deviation);
            FK_CHECK(!mustReject);
            FK_CHECK(result.isSheet() && result.faces().size() == 1);
            FK_CHECK(checkBody(result, {true, true}).empty());
            checkFaceOrigins(source, result, history);
            FK_CHECK(std::isfinite(deviation) && deviation >= 0. && deviation <= options.tolerance);
            if (result.faces().size() != 1) continue;
            const auto &image = *result.face(result.faces().front()).surface;
            if (bump == 0.) {
                const auto active = detail::projectedMappingResidualBound(source, sourceFace, targets, options,
                    Frame3(), image, {-1., 1.}, {-1., 1.}, budget);
                FK_CHECK(active.status == detail::SurfaceMappingBoundStatus::Certified);
                auto disjoint = options;
                disjoint.shift = {10., 0.};
                const auto proof = detail::projectedMappingResidualBound(source, sourceFace, targets, disjoint,
                    Frame3(), image, {-1., 1.}, {-1., 1.}, budget);
                FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Unsupported);
                if (shear != 0.) {
                    const auto other = nonlinearProjectionQuilt(0., true, true, .125);
                    auto incompatible = targets;
                    incompatible.back() = {&other, other.faces().back()};
                    const auto unsupported = detail::projectedMappingResidualBound(source, sourceFace, incompatible,
                        options, Frame3(), image, {-1., 1.}, {-1., 1.}, budget);
                    FK_CHECK(unsupported.status == detail::SurfaceMappingBoundStatus::Unsupported);
                }
            }
            const double peakResidual = distance(image.point(where.x(), where.y()), peak);
            FK_CHECK(peakResidual <= budget && peakResidual <= deviation + 1e-12);
            for (double a : {-.75, -.375, 0., .375, .75}) for (double b : {-.5, 0., .5}) {
                const Vec3 expected(a + a * a / 1024. + shear * b, projectedY(b), a * a / 512.);
                const auto uv = sourceAt(expected.x(), expected.y());
                FK_CHECK(distance(image.point(uv.x(), uv.y()), expected) <= deviation + 1e-12);
            }
        } catch (const std::domain_error &error) {
            rejected = true;
            FK_CHECK(std::string(error.what()).find("residuo globale del carrier") != std::string::npos);
        }
        FK_CHECK(rejected == mustReject);
        if (rejected) FK_CHECK(deviation == -123. && historyStamp(history) == oldHistory);
        FK_CHECK(writeBodyBinary(source) == sourceBefore && writeBodyBinary(quilt) == targetBefore);
    }
}

namespace {
Body rectangularSplinePatch(const std::shared_ptr<BSplineSurface> &surface, const BSplineSurface *exactChart = nullptr) {
    const auto &chart = exactChart ? *exactChart : *surface;
    const auto [lo, hi] = chart.uDomain();
    const auto [bottom, top] = chart.vDomain();
    const std::vector<Vec3> points{surface->point(lo, bottom), surface->point(hi, bottom),
                                   surface->point(lo, top), surface->point(hi, top)};
    const std::vector<Body::BuildEdge> edges{
        {0, 1, chart.vIso(bottom), {lo, hi}, 0}, {1, 3, chart.uIso(hi), {bottom, top}, 0},
        {2, 3, chart.vIso(top), {lo, hi}, 0}, {0, 2, chart.uIso(lo), {bottom, top}, 0}};
    const auto horizontal = [](double y) {
        return std::make_shared<Line<2>>(Vec2(0., y), Vec2(1., 0.));
    };
    const auto vertical = [](double x) {
        return std::make_shared<Line<2>>(Vec2(x, 0.), Vec2(0., 1.));
    };
    Body::BuildFace face;
    face.surface = surface;
    face.loops = {{{0, true, horizontal(bottom), 0}, {1, true, vertical(hi), 0},
                   {2, false, horizontal(top), 0}, {3, false, vertical(lo), 0}}};
    return Body::buildSheet(points, edges, {face});
}

Body exactRectangularSource(const Frame3 &frame) {
    ProfileRegion profile;
    const std::array<Vec2, 4> corners{{{-1., -1.}, {1., -1.}, {1., 1.}, {-1., 1.}}};
    for (std::size_t i = 0; i < corners.size(); ++i)
        profile.outer.segments.push_back({std::make_shared<Line<2>>(corners[i], corners[(i + 1) % 4] - corners[i]), {0., 2.}});
    return planarSheet(frame, {profile});
}

Body rationalGraphPanel(double lo, double hi, double relief, bool rational, double middleShift = 0.) {
    const std::vector<double> ku{lo, lo, lo, hi, hi, hi}, kv{-2., -2., 2., 2.};
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (int i = 0; i < 3; ++i) for (double y : {-2., 2.}) {
        const double x = i == 0 ? lo : (i == 2 ? hi : (rational ? .5 + middleShift : .5 * (lo + hi)));
        poles.emplace_back(x, y, i == 2 ? relief : 0.);
        if (rational) weights.push_back(1. + i);
    }
    const auto surface = std::make_shared<BSplineSurface>(2, 1, ku, kv, 3, 2, poles, weights);
    return rectangularSplinePatch(surface);
}
}

FK_TEST(MappingGlobalRationalTrimmedGraphsWithAffineAndNonlinearProjection) {
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const std::vector<double> k{-1., -1., -1., -1., 1., 1., 1., 1.};
    std::vector<Vec3> poles;
    for (double x : {-1., -1./3., 1./3., 1.}) for (double y : {-1., -1./3., 1./3., 1.})
        poles.emplace_back(x, y, 0.);
    const BSplineSurface flat(3, 3, k, k, 4, 4, poles);
    const auto nonMonotone = rationalGraphPanel(0., 2., 0., true, 2.);
    const auto unsupported = detail::projectedMappingResidualBound(source, source.faces().front(),
        {{&left, left.faces().front()}, {&nonMonotone, nonMonotone.faces().front()}},
        options, Frame3(), flat, {-1., 1.}, {-1., 1.}, budget);
    FK_CHECK(unsupported.status == detail::SurfaceMappingBoundStatus::Unsupported);
    for (double warp : {0., .125}) for (double relief : {4e-9, 1e-7}) {
        const auto right = rationalGraphPanel(0., 2., relief, true, warp);
        FK_CHECK(checkBody(left, {true, true}).empty() && checkBody(right, {true, true}).empty());
        const auto &graph = *right.face(right.faces().front()).surface;
        const auto expected = graph.point(.875, -.25);
        const double t = .875 / 2.;
        const double height = 3. * relief * t * t / (1. + 2. * t);
        const double x = .875 + 4. * warp * t * (1. - t) / (1. + 2. * t);
        FK_CHECK(distance(expected, Vec3(x, -.25, height)) < 1e-14);
        const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
        const auto proof = detail::projectedMappingResidualBound(source, source.faces().front(), targets,
            options, Frame3(), flat, {-1., 1.}, {-1., 1.}, budget);
        if (height > budget) {
            FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Failed);
            continue;
        }
        FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified &&
                 proof.upperBound >= height && proof.upperBound <= budget);
        double deviation = -1.;
        BodyHistory history;
        const auto result = wrapBodyOnFaces(source, targets, options, &history, &deviation);
        FK_CHECK(result.isSheet() && result.faces().size() == 1 && checkBody(result, {true, true}).empty());
        checkFaceOrigins(source, result, history);
        const auto &image = *result.face(result.faces().front()).surface;
        FK_CHECK(distance(expected, image.point(x, -.25)) <= deviation + 1e-12);
    }
}

namespace {
using RectangularTrim = std::array<Interval, 2>;

Body perforatedRationalPanel(const SurfacePtr &surface, const std::vector<RectangularTrim> &holes,
                             bool splinePCurves = false, bool splitPerimeter = false) {
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    Body::BuildFace face;
    face.surface = surface;
    const auto addLoop = [&](Interval u, Interval v, bool hole) {
        const int base = static_cast<int>(points.size());
        points.insert(points.end(), {surface->point(u.lo, v.lo), surface->point(u.hi, v.lo),
                                     surface->point(u.hi, v.hi), surface->point(u.lo, v.hi)});
        edges.push_back({base, base + 1, surface->vIso(v.lo), u, 0.});
        edges.push_back({base + 1, base + 2, surface->uIso(u.hi), v, 0.});
        edges.push_back({base + 3, base + 2, surface->vIso(v.hi), u, 0.});
        edges.push_back({base, base + 3, surface->uIso(u.lo), v, 0.});
        const auto horizontal = [](double y) {
            return std::make_shared<Line<2>>(Vec2(0., y), Vec2(1., 0.));
        };
        const auto vertical = [](double x) {
            return std::make_shared<Line<2>>(Vec2(x, 0.), Vec2(0., 1.));
        };
        std::vector<Body::BuildFin> loop{{base, true, horizontal(v.lo), 0.},
            {base + 1, true, vertical(u.hi), 0.}, {base + 2, false, horizontal(v.hi), 0.},
            {base + 3, false, vertical(u.lo), 0.}};
        if (splitPerimeter) {
            const double mid = u.lo + .5 * u.length();
            const int vertex = int(points.size()), edge = int(edges.size());
            points.push_back(surface->point(mid, v.lo));
            edges[base].end = vertex;
            edges[base].range.hi = mid;
            edges.push_back({vertex, base + 1, edges[base].curve, {mid, u.hi}, 0.});
            // Split the bottom side and place its join at the loop's seam.
            loop.push_back(loop.front());
            loop.front().edge = edge;
        }
        if (hole) {
            if (splinePCurves) {
                for (auto &fin : loop) {
                    const auto range = edges[fin.edge].range;
                    fin.pcurve = std::make_shared<BSplineCurve<2>>(1,
                        std::vector<double>{range.lo, range.lo, range.hi, range.hi},
                        std::vector<Vec2>{fin.pcurve->point(range.lo), fin.pcurve->point(range.hi)});
                }
            }
            std::reverse(loop.begin(), loop.end());
            for (auto &fin : loop) fin.sense = !fin.sense;
        }
        face.loops.push_back(std::move(loop));
    };
    addLoop(surface->uDomain(), surface->vDomain(), false);
    for (const auto &hole : holes) addLoop(hole[0], hole[1], true);
    return Body::buildSheet(points, edges, {face});
}
}

namespace {
using HoleSegments = std::vector<std::array<Vec2, 3>>;

Vec3 obliqueHoleCarrierPoint(const Vec2 &uv) {
    const double u = uv.x();
    return {u + u * (2. - u) / 8., uv.y(), 0.};
}

Body panelWithObliqueHole(const SurfacePtr &surface, const HoleSegments &segments, bool rational,
                         bool nativeFirst, int knotMultiplicity = 0, bool cubic = false) {
    const auto u = surface->uDomain();
    const auto v = surface->vDomain();
    std::vector<Vec3> points{surface->point(u.lo, v.lo), surface->point(u.hi, v.lo),
                             surface->point(u.hi, v.hi), surface->point(u.lo, v.hi)};
    std::vector<Body::BuildEdge> edges{
        {0, 1, surface->vIso(v.lo), u, 0.}, {1, 2, surface->uIso(u.hi), v, 0.},
        {3, 2, surface->vIso(v.hi), u, 0.}, {0, 3, surface->uIso(u.lo), v, 0.}};
    Body::BuildFace face;
    face.surface = surface;
    face.loops = {{{0, true, std::make_shared<Line<2>>(Vec2(0., v.lo), Vec2(1., 0.)), 0.},
                   {1, true, std::make_shared<Line<2>>(Vec2(u.hi, 0.), Vec2(0., 1.)), 0.},
                   {2, false, std::make_shared<Line<2>>(Vec2(0., v.hi), Vec2(1., 0.)), 0.},
                   {3, false, std::make_shared<Line<2>>(Vec2(u.lo, 0.), Vec2(0., 1.)), 0.}}};
    std::vector<Body::BuildFin> hole;
    for (std::size_t i = 0; i < segments.size(); ++i) {
        const auto &[a, middle, b] = segments[i];
        const int first = 4 + static_cast<int>(i);
        const int last = 4 + static_cast<int>((i + 1) % segments.size());
        const bool straight = distance(middle, .5 * (a + b)) == 0.;
        const std::vector<double> knots{0., 0., 0., 1., 1., 1.};
        // The common Möbius change of parameter s=2t/(1+t) multiplies
        // the degree-n Bernstein coefficients by 2^i in homogeneous form.
        const std::vector<double> linearWeights = rational ? std::vector<double>{1., 2.} : std::vector<double>{};
        const std::vector<double> quadraticWeights = rational ? std::vector<double>{1., 2., 4.} : std::vector<double>{};
        CurvePtr<2> pcurve;
        if (nativeFirst && i == 0) {
            const auto line = std::make_shared<Line<2>>(a, Vec2(.6, .8));
            // Both stored direction components and the endpoint differences
            // agree exactly in binary64 on the unit parameter interval.
            FK_CHECK(distance(line->direction(), b - a) == 0.);
            FK_CHECK(distance(line->point(1.), b) == 0.);
            pcurve = line;
        } else if (straight) {
            pcurve = std::make_shared<BSplineCurve<2>>(1,
                std::vector<double>{0., 0., 1., 1.}, std::vector<Vec2>{a, b}, linearWeights);
        } else if (cubic) {
            // Elevate the polynomial parabola first. Multiplying its degree-three
            // weights by 2^i then applies the same projective parameter as the edge.
            const std::vector<Vec2> controls{a, (a + 2. * middle) / 3., (2. * middle + b) / 3., b};
            pcurve = std::make_shared<BSplineCurve<2>>(3,
                std::vector<double>{0., 0., 0., 0., 1., 1., 1., 1.}, controls,
                rational ? std::vector<double>{1., 2., 4., 8.} : std::vector<double>{});
        } else {
            pcurve = std::make_shared<BSplineCurve<2>>(2, knots, std::vector<Vec2>{a, middle, b}, quadraticWeights);
        }
        if (knotMultiplicity) {
            const auto &spline = dynamic_cast<const BSplineCurve<2> &>(*pcurve);
            pcurve = std::make_shared<BSplineCurve<2>>(spline.insertKnot(.5, knotMultiplicity));
        }
        const auto p0 = obliqueHoleCarrierPoint(a);
        const auto p1 = obliqueHoleCarrierPoint(b);
        const auto pMid = obliqueHoleCarrierPoint(.25 * (a + 2. * middle + b));
        // U is affine in the edge parameter and the carrier X is quadratic in U.
        // Thus the lifted curve is exactly the quadratic interpolant.
        const auto spatial = std::make_shared<BSplineCurve<3>>(2, knots,
            std::vector<Vec3>{p0, 2. * pMid - .5 * (p0 + p1), p1}, quadraticWeights);
        for (double t : {.25, .5, .75}) {
            const double s = rational ? 2. * t / (1. + t) : t;
            const auto expected = (1. - s) * (1. - s) * a + 2. * s * (1. - s) * middle + s * s * b;
            const auto uv = pcurve->point(t);
            FK_CHECK(distance(uv, expected) < 1e-14);
            FK_CHECK(distance(surface->point(uv.x(), uv.y()), spatial->point(t)) < 1e-14);
        }
        points.push_back(p0);
        edges.push_back({first, last, spatial, {0., 1.}, 0.});
        hole.push_back({first, false, pcurve, 0.});
    }
    std::reverse(hole.begin(), hole.end());
    face.loops.push_back(std::move(hole));
    return Body::buildSheet(points, edges, {face});
}

void checkPublicPerforatedWrap(const Body &source, const std::vector<SurfaceTargetFace> &targets,
                               double budget, bool hasGap, const Vec3 &probe,
                               const Frame3 &sourceFrame = Frame3()) {
    auto history = sameIndexHistory(source, source);
    const auto originalHistory = historyStamp(history);
    double deviation = -123.;
    bool rejected = false;
    try {
        const auto result = wrapBodyOnFaces(source, targets, wrapOptions(), &history, &deviation);
        FK_CHECK(result.isSheet() && result.faces().size() == 1);
        FK_CHECK(checkBody(result, {true, true}).empty());
        FK_CHECK(std::isfinite(deviation) && deviation >= 0. && deviation <= budget);
        checkFaceOrigins(source, result, history);
        if (result.faces().size() == 1) {
            const auto &image = *result.face(result.faces().front()).surface;
            const auto parameter = sourceFrame.toLocal(probe);
            FK_CHECK(distance(image.point(parameter.x(), parameter.y()), probe) <= deviation + 1e-12);
        }
    } catch (const std::domain_error &error) {
        rejected = true;
        FK_CHECK(std::string(error.what()).find("un punto non incontra le facce destinazione")
                 != std::string::npos);
        FK_CHECK(deviation == -123. && historyStamp(history) == originalHistory);
    }
    FK_CHECK(rejected == hasGap);
}
}

FK_TEST(MappingGlobalNonlinearTargetWithObliqueAndCurvedHoles) {
    using Status = detail::SurfaceMappingBoundStatus;
    constexpr Interval domain{-1., 1.};
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto sourceFace = source.faces().front();
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    std::vector<Vec3> poles;
    for (double x : {0., 1.25, 2.}) for (double y : {-2., 2.}) poles.emplace_back(x, y, 0.);
    const auto carrier = std::make_shared<BSplineSurface>(2, 1,
        std::vector<double>{0., 0., 0., 2., 2., 2.}, std::vector<double>{-2., -2., 2., 2.}, 3, 2, poles);
    const std::vector<double> knots{-1., -1., -1., -1., 1., 1., 1., 1.};
    poles.clear();
    for (double x : {-1., -1. / 3., 1. / 3., 1.})
        for (double y : {-1., -1. / 3., 1. / 3., 1.}) poles.emplace_back(x, y, 0.);
    const BSplineSurface flat(3, 3, knots, knots, 4, 4, poles);
    for (auto &pole : poles) pole += Vec3(0., 0., 4. * budget);
    const BSplineSurface displaced(3, 3, knots, knots, 4, 4, poles);
    const auto segment = [](Vec2 a, Vec2 b) { return std::array<Vec2, 3>{a, .5 * (a + b), b}; };
    enum class Side { Diamond, NativeLine, Parabola, RationalParabola, WideRationalParabola, Cubic, RationalCubic };
    struct Trial {
        double y;
        Side side;
        int knotMultiplicity = 0;
    };
    constexpr double contactY = 1.125, near = contactY + 1. / 256., crossing = contactY - 1. / 512.;
    const std::array<Trial, 35> trials{{
        {1.5, Side::Diamond}, {near, Side::Diamond}, {contactY, Side::Diamond}, {.5, Side::Diamond},
        {1.5, Side::Parabola}, {near, Side::Parabola}, {contactY, Side::Parabola},
        {crossing, Side::Parabola}, {.5, Side::Parabola}, {1.5, Side::RationalParabola},
        {contactY, Side::RationalParabola}, {crossing, Side::RationalParabola},
        {.5, Side::RationalParabola}, {1.5, Side::NativeLine},
        // A single fin now traverses multiple UV spans.
        {contactY, Side::Diamond, 1}, {near, Side::Parabola, 2},
        {contactY, Side::Parabola, 2}, {crossing, Side::Parabola, 2},
        {near, Side::RationalParabola, 2}, {.5, Side::RationalParabola, 2},
        {near, Side::Parabola, 1}, {contactY, Side::Parabola, 1}, {crossing, Side::Parabola, 1},
        {near, Side::RationalParabola, 1}, {near, Side::WideRationalParabola, 1}, {.5, Side::WideRationalParabola, 1},
        {crossing, Side::RationalParabola, 1}, {near, Side::Cubic, 1}, {near, Side::Cubic, 2},
        {near, Side::RationalCubic, 1}, {crossing, Side::RationalCubic, 2},
        {contactY, Side::Cubic, 1}, {contactY, Side::Cubic, 2},
        {contactY, Side::RationalCubic, 1}, {contactY, Side::RationalCubic, 2}}};
    for (const auto &[y, side, knotMultiplicity] : trials) {
        const bool nativeFirst = side == Side::NativeLine;
        const bool curved = side != Side::Diamond && !nativeFirst;
        const bool cubic = side == Side::Cubic || side == Side::RationalCubic;
        const bool wide = side == Side::WideRationalParabola || cubic;
        const bool rational = side == Side::RationalParabola || side == Side::WideRationalParabola ||
                              side == Side::RationalCubic;
        const auto low = nativeFirst ? 1.125 : y - .125;
        HoleSegments segments;
        if (nativeFirst) {
            const Vec2 a(.125, low), b(a.x() + .6, a.y() + .8), c(a.x(), b.y());
            segments = HoleSegments{segment(a, b), segment(b, c), segment(c, a)};
        } else if (curved) {
            // The midpoint minimum is exactly low. In the wider rational
            // fixture the knot and its homogeneous coefficients are dyadic.
            const double halfWidth = wide ? 3. / 16. : 1. / 8.;
            const double depth = wide ? 9. / 512. : 1. / 64.;
            const Vec2 a(.5 - halfWidth, low + depth), b(.5 + halfWidth, low + depth);
            const Vec2 c(b.x(), y + .125), d(a.x(), y + .125);
            segments = HoleSegments{{{a, Vec2(.5, low - depth), b}}, segment(b, c), segment(c, d), segment(d, a)};
        } else {
            const Vec2 a(.5, low), b(.625, y), c(.5, y + .125), d(.375, y);
            segments = HoleSegments{segment(a, b), segment(b, c), segment(c, d), segment(d, a)};
        }
        const auto panel = panelWithObliqueHole(carrier, segments, rational, nativeFirst, knotMultiplicity, cubic);
        const auto face = panel.faces().front();
        FK_CHECK(checkBody(panel, {true, true}).empty());
        FK_CHECK(panel.face(face).loops.size() == 2);
        const Vec2 deepest(nativeFirst ? .125 : .5, low);
        const Vec2 holePoint(nativeFirst ? .25 : .5, low < 1. ? .5 * (low + std::min(1., y)) : y);
        const auto boundary = obliqueHoleCarrierPoint(deepest);
        const auto witness = obliqueHoleCarrierPoint(holePoint);
        FK_CHECK_NEAR(boundary.x(), nativeFirst ? .154296875 : .59375, 1e-15);
        FK_CHECK(FaceParameterClassifier(panel, face, 1e-8).classify(deepest) == PointLocation::Boundary);
        FK_CHECK(FaceParameterClassifier(panel, face, 1e-8).classify(holePoint) == PointLocation::Outside);
        const bool hasGap = low < 1.;
        const FaceParameterClassifier sourceClassifier(source, sourceFace, 1e-8);
        FK_CHECK(sourceClassifier.classify({witness.x(), witness.y()})
                 == (hasGap ? PointLocation::Inside : PointLocation::Outside));
        FK_CHECK(sourceClassifier.classify({boundary.x(), boundary.y()})
                 == (hasGap ? PointLocation::Inside :
                    (low == 1. ? PointLocation::Boundary : PointLocation::Outside)));

        std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&panel, face}};
        for (int order = 0; order < 2; ++order, std::reverse(targets.begin(), targets.end())) {
            const auto proof = [&](const Surface &image) {
                return detail::projectedMappingResidualBound(source, sourceFace, targets,
                    options, Frame3(), image, domain, domain, budget);
            };
            const auto bound = proof(flat);
            if (low == 1. && cubic && rational && knotMultiplicity == 2) {
                // Stored Cartesian poles after the second insertion perturb
                // the curve: N-W vanishes at 1/3 but its derivative is 3/2^53.
                // The native curve crosses inside just to the left of 1/3.
                FK_CHECK(bound.status == Status::Unsupported);
                continue;
            }
            if (low == 1. && cubic) {
                const double dy = std::nextafter(1., 2.) - 1.;
                const auto shifted = makePlaneSheet(Frame3({0., dy, 0.}, {0., 0., 1.}, {1., 0., 0.}), 1.);
                FK_CHECK(detail::projectedMappingResidualBound(shifted, shifted.faces().front(), targets,
                    options, Frame3(), flat, domain, domain, budget).status == Status::Unsupported);
            }
            if (hasGap) {
                FK_CHECK(bound.status == Status::Unsupported);
            } else {
                FK_CHECK(bound.status == Status::Certified && std::isfinite(bound.upperBound)
                         && bound.upperBound >= 0. && bound.upperBound <= budget);
                FK_CHECK(proof(displaced).status == Status::Failed);
            }
            checkPublicPerforatedWrap(source, targets, budget, hasGap, {witness.x(), .25, 0.});
        }
    }
}

FK_TEST(MappingGlobalGenuineCubicHoleExtremaOnSourceBoundary) {
    using Status = detail::SurfaceMappingBoundStatus;
    constexpr Interval domain{-1., 1.};
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto sourceFace = source.faces().front();
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    std::vector<Vec3> poles;
    for (double x : {0., 1.25, 2.}) for (double y : {-2., 2.}) poles.emplace_back(x, y, 0.);
    const auto carrier = std::make_shared<BSplineSurface>(2, 1,
        std::vector<double>{0., 0., 0., 2., 2., 2.}, std::vector<double>{-2., -2., 2., 2.}, 3, 2, poles);
    const std::vector<double> knots{-1., -1., -1., -1., 1., 1., 1., 1.};
    poles.clear();
    for (double x : {-1., -1. / 3., 1. / 3., 1.})
        for (double y : {-1., -1. / 3., 1. / 3., 1.}) poles.emplace_back(x, y, 0.);
    const BSplineSurface flat(3, 3, knots, knots, 4, 4, poles);
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    for (auto &pole : poles) pole += Vec3(0., 0., 4. * budget);
    const BSplineSurface displaced(3, 3, knots, knots, 4, 4, poles);
    const auto segment = [](Vec2 a, Vec2 b) { return std::array<Vec2, 3>{a, .5 * (a + b), b}; };

    struct Trial {
        double offset;
        bool rational;
        int multiplicity;
        bool below = false;
        double heightScale = 27. / 8192.;
        bool roundedCoefficients = false;
        bool nonDyadicBasis = false;
    };
    constexpr double clear = 1. / 512.;
    constexpr double polynomialScale = 27. * 63. / (1 << 21);
    constexpr double rationalScale = 27. * 31. / (1 << 21);
    constexpr double reversedScale = 27. * 7. / (1 << 21);
    constexpr double wideScale = 27. * 1021. / (1 << 23);
    const std::array<Trial, 30> trials{{
        {0., false, 0}, {clear, false, 0}, {-clear, false, 0},
        {0., false, 1}, {0., false, 2},
        {0., true, 0}, {clear, true, 1}, {-clear, true, 2},
        {0., true, 1}, {0., true, 2},
        // Reflect the hole across the U axis and reverse the cubic to preserve the loop sense.
        {0., true, 1, true}, {-clear, true, 1, true},
        // Odd factors leave the stored poles and the intermediate discriminant
        // terms exact, but the final squared expressions round at contact.
        {0., false, 0, false, polynomialScale}, {0., false, 2, false, polynomialScale},
        {clear, false, 0, false, polynomialScale}, {-clear, false, 0, false, polynomialScale},
        {0., true, 0, false, rationalScale}, {0., true, 1, false, rationalScale},
        {0., true, 1, true, reversedScale},
        // The large mantissa rounds the terms used to compare the stationary minimum.
        {clear, false, 0, false, wideScale, true}, {0., false, 1, false, wideScale, true},
        {-clear, false, 2, false, wideScale, true},
        // A common rescaling of the rational weights also rounds the
        // coefficients when converting from the homogeneous native spans.
        {clear, true, 0, false, wideScale, true}, {clear, true, 1, false, wideScale, true},
        {0., true, 1, false, wideScale, true}, {-clear, true, 2, false, wideScale, true},
        {clear, true, 2, true, wideScale, true},
        // A node at 2 in a domain of length 3 gives non-dyadic basis ratios.
        {0., false, 1, false, 27. / 8192., false, true},
        {clear, false, 1, false, 27. / 8192., false, true},
        {-clear, false, 1, false, 27. / 8192., false, true}}};
    const double oneUlp = std::nextafter(1., 2.) - 1.;
    for (const auto &[offset, rational, multiplicity, below, heightScale, roundedCoefficients, nonDyadicBasis] : trials) {
        const double side = below ? -1. : 1., parameterEnd = nonDyadicBasis ? 3. : 1.;
        const std::vector<double> trimKnots{0., 0., 0., 0., parameterEnd, parameterEnd, parameterEnd, parameterEnd};
        // These widths and heights make the Cartesian poles and weights
        // after midpoint knot insertion exactly representable.
        constexpr double u0 = 3. / 16., u1 = 12. / 16., width = u1 - u0;
        // The Bernstein deviations [3,-2,-4,24] are exactly
        // 3(3s-1)^2(1+s). The derivative has a nonzero quadratic term.
        const std::array<double, 4> deviations{{3., -2., -4., 24.}};
        std::vector<double> weights = rational ? std::vector<double>{1., 2., 4., 8.}
                                                     : std::vector<double>{};
        std::vector<Vec2> uv;
        std::vector<Vec3> xyz;
        for (int i = 0; i < 4; ++i) {
            const double u = u0 + width * i / 3.;
            const double v = side * (1. + offset + heightScale * deviations[i]);
            // Polar form of the quadratic carrier X(U) after degree elevation.
            const double squared = u0 * u0 + 2. * u0 * width * i / 3.
                                 + width * width * (i * (i - 1)) / 6.;
            uv.emplace_back(u, v);
            xyz.emplace_back(1.25 * u - squared / 8., v, 0.);
        }
        if (below) {
            std::reverse(uv.begin(), uv.end());
            std::reverse(xyz.begin(), xyz.end());
            std::reverse(weights.begin(), weights.end());
        }
        const Vec2 a = uv.front(), b = uv.back();
        const Vec2 c(b.x(), side * 1.25), d(a.x(), side * 1.25);
        auto panel = panelWithObliqueHole(carrier, {segment(a, b), segment(b, c), segment(c, d), segment(d, a)},
                                          false, false);
        const auto face = panel.faces().front();
        const BSplineCurve<2> cubic(3, trimKnots, uv, weights);
        auto native = cubic;
        if (nonDyadicBasis) {
            // Exact insertion at 2/3 of the original span. Our U slope
            // and Y amplitude make division by 3 exact in all new poles.
            std::vector<Vec2> inserted{a};
            for (int i = 0; i < 3; ++i) inserted.push_back((uv[i] + 2. * uv[i + 1]) / 3.);
            inserted.push_back(b);
            native = BSplineCurve<2>(3, {0., 0., 0., 0., 2., 3., 3., 3., 3.}, std::move(inserted));
        } else if (multiplicity) {
            native = cubic.insertKnot(.5, multiplicity);
        }
        if (roundedCoefficients && rational) {
            auto nativeWeights = native.weights();
            for (double &weight : nativeWeights) weight *= 1. + 0x1p-44;
            native = BSplineCurve<2>(3, native.knots(), native.poles(), std::move(nativeWeights));
        }
        const auto refined = std::make_shared<BSplineCurve<2>>(std::move(native));
        bool replaced = false;
        for (FinId id : panel.loopFins(panel.face(face).loops.back())) {
            auto &fin = panel.fin(id);
            if (distance(fin.pcurve->point(0.), a) != 0.) continue;
            fin.pcurve = refined;
            auto &edge = panel.edge(fin.edge);
            edge.curve = std::make_shared<BSplineCurve<3>>(3, trimKnots, xyz, weights);
            edge.range = {0., parameterEnd};
            replaced = true;
        }
        FK_CHECK(replaced);
        FK_CHECK(checkBody(panel, {true, true}).empty());
        const double tExtremum = rational ? .2 : 1. / 3.;
        const Vec2 extremum(u0 + width / 3., side * (1. + offset));
        FK_CHECK(distance(refined->point(parameterEnd * (below ? 1. - tExtremum : tExtremum)), extremum) < 1e-14);
        FK_CHECK(FaceParameterClassifier(panel, face, 1e-8).classify(extremum) == PointLocation::Boundary);
        for (double t : {.125, .25, .625, .875}) {
            const double p = below ? 1. - t : t;
            const double s = rational ? 2. * p / (1. + p) : p;
            const auto trim = refined->point(parameterEnd * t);
            const Vec2 expected(u0 + width * s,
                side * (1. + offset + 3. * heightScale * (3. * s - 1.) * (3. * s - 1.) * (1. + s)));
            FK_CHECK(distance(trim, expected) < 1e-14);
        }

        const bool hasGap = offset < 0.;
        const Vec2 holePoint(extremum.x(), side * (1. + (hasGap ? .5 * offset : clear * 2.)));
        FK_CHECK(FaceParameterClassifier(panel, face, 1e-8).classify(holePoint) == PointLocation::Outside);
        const auto witness = obliqueHoleCarrierPoint(holePoint);
        const FaceParameterClassifier sourceClassifier(source, sourceFace, 1e-8);
        FK_CHECK(sourceClassifier.classify({witness.x(), witness.y()})
                 == (hasGap ? PointLocation::Inside : PointLocation::Outside));

        std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&panel, face}};
        for (int order = 0; order < 2; ++order, std::reverse(targets.begin(), targets.end())) {
            const auto proof = [&](const Surface &image) {
                return detail::projectedMappingResidualBound(source, sourceFace, targets,
                    options, Frame3(), image, domain, domain, budget);
            };
            const auto bound = proof(flat);
            if (offset == 0.) {
                // Translating towards the hole leaves positive-area material inside it.
                const auto shifted = makePlaneSheet(
                    Frame3({0., side * oneUlp, 0.}, {0., 0., 1.}, {1., 0., 0.}), 1.);
                FK_CHECK(detail::projectedMappingResidualBound(shifted, shifted.faces().front(), targets,
                    options, Frame3(), flat, domain, domain, budget).status == Status::Unsupported);
            }
            if (hasGap) {
                FK_CHECK(bound.status == Status::Unsupported);
            } else {
                FK_CHECK(bound.status == Status::Certified && std::isfinite(bound.upperBound)
                         && bound.upperBound >= 0. && bound.upperBound <= budget);
                FK_CHECK(proof(displaced).status == Status::Failed);
            }
            checkPublicPerforatedWrap(source, targets, budget, hasGap, {witness.x(), .25, 0.});
        }
    }
}

namespace {
enum class HoleContactGroup { QuarticSquares, QuarticQuotients, QuinticQuotients, QuinticSubspans, SexticContacts, SexticInexactControls, SexticSplitTrim, SexticAffineJoins, SepticContacts, SepticRestricted, SepticCofactors, SepticRootCounts, OcticTrims, NonicTrims, HighDegreeTrims };

void checkHigherDegreeHoleContacts(HoleContactGroup group) {
    const bool square = group == HoleContactGroup::QuarticSquares;
    const bool clipped = group == HoleContactGroup::QuinticSubspans;
    const bool quintic = group == HoleContactGroup::QuinticQuotients || clipped;
    const bool splitTrim = group == HoleContactGroup::SexticSplitTrim;
    const bool affineJoins = group == HoleContactGroup::SexticAffineJoins;
    const bool inexact = group == HoleContactGroup::SexticInexactControls || splitTrim || affineJoins;
    const bool sextic = group == HoleContactGroup::SexticContacts || inexact;
    const bool septicRestricted = group == HoleContactGroup::SepticRestricted;
    const bool septicCofactors = group == HoleContactGroup::SepticCofactors;
    const bool septicRoots = group == HoleContactGroup::SepticRootCounts;
    const bool septic = group == HoleContactGroup::SepticContacts || septicRestricted || septicCofactors || septicRoots;
    const bool octic = group == HoleContactGroup::OcticTrims;
    const bool nonic = group == HoleContactGroup::NonicTrims;
    const bool highDegree = group == HoleContactGroup::HighDegreeTrims;
    const int groupDegree = nonic ? 9 : octic ? 8 : septic ? 7 : sextic ? 6 : quintic ? 5 : 4;
    using Status = detail::SurfaceMappingBoundStatus;
    constexpr Interval domain{-1., 1.};
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    std::vector<Vec3> poles;
    for (double x : {0., 1.25, 2.}) for (double y : {-2., 2.}) poles.emplace_back(x, y, 0.);
    const auto carrier = std::make_shared<BSplineSurface>(2, 1,
        std::vector<double>{0., 0., 0., 2., 2., 2.}, std::vector<double>{-2., -2., 2., 2.}, 3, 2, poles);
    const std::vector<double> knots{-1., -1., -1., -1., 1., 1., 1., 1.};
    poles.clear();
    for (double x : {-1., -1. / 3., 1. / 3., 1.})
        for (double y : {-1., -1. / 3., 1. / 3., 1.}) poles.emplace_back(x, y, 0.);
    const BSplineSurface flat(3, 3, knots, knots, 4, 4, poles);
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    for (auto &pole : poles) pole += Vec3(0., 0., 4. * budget);
    const BSplineSurface displaced(3, 3, knots, knots, 4, 4, poles);
    const auto segment = [](Vec2 a, Vec2 b) { return std::array<Vec2, 3>{a, .5 * (a + b), b}; };

    enum class Profile { Square, Elevated, PositiveQuotient, DyadicContact, DyadicIntrusion,
                         EndpointContact, IntrudingQuotient, QuinticPositive, QuinticIntruding, SexticSquare, SexticElevated, SexticEndpointContacts, SepticEndpoint, SepticElevated, SepticIntrusion, SepticPositive, SepticFalling,
                         SepticCubicQuotient, SepticFourthOrder, SepticSixthOrder, SepticFinalRoot,
                         SepticBothEnds, SepticNonsquareSextic, SepticOddRoots, SepticOddTriple,
                         OcticQuotient, OcticFourth, OcticEighth, OcticEndpoints,
                         OcticElevated, OcticWide, OcticOdd, OcticUlp,
                         NonicQuotient, NonicFinalRoot, NonicBothEnds, NonicEighth,
                         NonicFourth, NonicElevated, NonicWide, NonicOdd, NonicUlp,
                         DecicDouble, DecicKnot, EleventhEndpoints, EleventhElevated,
                         EleventhOdd, TwelfthContact, TwelfthMidpoint, TwelfthUlp };
    enum class Junction { Whole, Shared, Proportional, AcrossLoopStart, Gap, DifferentPole,
                          Affine, Reversed, AffineChain, AffineGap, DifferentKnot, Refined };
    struct Trial {
        double offset;
        int multiplicity;
        bool below;
        double scale = 0x1p-10;
        bool rational = false;
        Profile profile = Profile::Square;
        Interval active{0., 1.};
        Junction junction = Junction::Whole;
        int nativeDegree = 0;
    };
    const std::vector<Trial> trials = highDegree ? std::vector<Trial>{
        {0., 0, false, 0x1p-20, false, Profile::DecicDouble, {0., 1.}, Junction::Whole, 10},
        {0., 0, true, 0x1p-20, true, Profile::DecicDouble, {0., 1.}, Junction::Whole, 10},
        {0., 1, false, 0x1p-20, false, Profile::DecicKnot, {.25, .75}, Junction::Whole, 10},
        {0., 0, false, 0x1p-21, false, Profile::EleventhEndpoints, {0., 1.}, Junction::Whole, 11},
        {0., 0, false, 0x1p-25, false, Profile::EleventhElevated, {0., 1.}, Junction::Whole, 11},
        {0., 0, false, 0x1p-31, false, Profile::TwelfthContact, {0., 1.}, Junction::Whole, 12},
        {0., 0, true, 0x1p-31, true, Profile::TwelfthContact, {0., 1.}, Junction::Whole, 12},
        {0x1p-44, 0, false, 0x1p-22, false, Profile::TwelfthMidpoint, {0., 1.}, Junction::Whole, 12},
        {0., 0, false, 0x1p-18, false, Profile::EleventhOdd, {0., 1.}, Junction::Whole, 11},
        {0., 0, false, 0x1p-20, false, Profile::TwelfthUlp, {0., 1.}, Junction::Whole, 12}}
        : nonic ? std::vector<Trial>{
        {0., 0, false, 0x1p-19, false, Profile::NonicQuotient},
        {0., 0, true, 0x1p-19, true, Profile::NonicQuotient},
        {0., 0, false, 0x1p-19, false, Profile::NonicFinalRoot},
        {0., 0, false, 0x1p-19, false, Profile::NonicBothEnds},
        {0., 0, false, 0x1p-23, false, Profile::NonicEighth},
        {0., 1, false, 0x1p-19, false, Profile::NonicFourth, {.25, .75}},
        {0., 0, false, 0x1p-19, false, Profile::NonicElevated},
        {0., 0, false, 0x1p-19, false, Profile::NonicWide},
        {0., 0, false, 0x1p-15, false, Profile::NonicOdd},
        {0., 0, false, 0x1p-19, false, Profile::NonicUlp}}
        : octic ? std::vector<Trial>{
        {0., 0, false, 0x1p-19, false, Profile::OcticQuotient},
        {0., 0, true, 0x1p-19, true, Profile::OcticQuotient},
        {0., 0, false, 0x1p-19, false, Profile::OcticFourth},
        {0., 0, false, 0x1p-22, false, Profile::OcticEighth},
        {0., 0, false, 0x1p-19, false, Profile::OcticEndpoints},
        {0., 1, false, 0x1p-19, false, Profile::OcticFourth, {.25, .75}},
        {0., 0, false, 0x1p-18, false, Profile::OcticElevated},
        {0., 0, false, 0x1p-19, false, Profile::OcticWide},
        {0., 0, false, 0x1p-15, false, Profile::OcticOdd},
        {0., 0, false, 0x1p-19, false, Profile::OcticUlp}}
        : septicRoots ? std::vector<Trial>{
        {0., 0, false, 0x1p-19, false, Profile::SepticCubicQuotient},
        {0., 0, true, 0x1p-19, true, Profile::SepticCubicQuotient},
        {0., 0, false, 0x1p-19, false, Profile::SepticFourthOrder},
        {0., 0, false, 0x1p-19, false, Profile::SepticSixthOrder},
        {0., 0, false, 0x1p-19, false, Profile::SepticFinalRoot},
        {0., 0, false, 0x1p-19, false, Profile::SepticBothEnds},
        {0., 0, false, 0x1p-19, false, Profile::SepticNonsquareSextic},
        {0., 1, false, 0x1p-19, false, Profile::SepticFourthOrder, {.125, .875}},
        {0., 0, false, 0x1p-15, false, Profile::SepticOddRoots},
        {0., 0, false, 0x1p-13, false, Profile::SepticOddTriple}}
        : septicRestricted ? std::vector<Trial>{
        {0., 0, false, 0x1p-15, false, Profile::SepticEndpoint, {0., .875}},
        {0., 0, true, 0x1p-15, false, Profile::SepticEndpoint, {.125, 1.}},
        {0., 0, false, 0x1p-15, false, Profile::SepticEndpoint, {.125, .875}},
        // The clipped Möbius endpoint has s=2/3. The 3^7 scale
        // keeps its Cartesian ordinate exactly representable.
        {0., 0, false, 2187. * 0x1p-26, true, Profile::SepticEndpoint, {0., .5}},
        {0., 1, false, 0x1p-15, false, Profile::SepticElevated, {.125, .875}},
        // Refinement is exact in homogeneous coordinates, but the
        // Cartesian join is still non-dyadic.
        {0., 0, false, 21. * 0x1p-19, true, Profile::SepticEndpoint, {0., 1.}, Junction::Refined}}
        : septicCofactors ? std::vector<Trial>{
        {0., 0, false, 0x1p-15, false, Profile::SepticPositive},
        {0., 0, false, 0x1p-15, false, Profile::SepticFalling, {.125, .625}},
        {0., 0, false, 0x1p-15, false, Profile::SepticFalling, {.125, .875}},
        {0., 0, false, 0x1p-15, false, Profile::SepticIntrusion, {0., .875}}}
        : septic ? std::vector<Trial>{
        {0., 0, false, 0x1p-15, false, Profile::SepticEndpoint},
        {0., 0, true, 0x1p-15, false, Profile::SepticEndpoint},
        {0., 0, false, 0x1p-15, true, Profile::SepticEndpoint},
        {0., 0, false, 0x1p-15, false, Profile::SepticElevated},
        {0., 0, false, 0x1p-15, false, Profile::SepticIntrusion},
        {-1. / 512., 0, true, 0x1p-15, false, Profile::SepticEndpoint}}
        : affineJoins ? std::vector<Trial>{
        {0., 1, false, 3. * 0x1p-17, true, Profile::SexticEndpointContacts, {.25, .75}, Junction::Affine},
        {0., 1, true, 3. * 0x1p-17, true, Profile::SexticEndpointContacts, {.25, .75}, Junction::Reversed},
        {0., 1, true, 3. * 0x1p-17, true, Profile::SexticEndpointContacts, {.25, .75}, Junction::AffineChain},
        {0., 1, false, 3. * 0x1p-17, true, Profile::SexticEndpointContacts, {.25, .75}, Junction::AffineGap},
        {0., 1, false, 3. * 0x1p-17, true, Profile::SexticEndpointContacts, {.25, .75}, Junction::DifferentKnot},
        {-1. / 512., 1, false, 3. * 0x1p-17, true, Profile::SexticEndpointContacts, {.25, .75}, Junction::Affine}}
        : splitTrim ? std::vector<Trial>{
        {0., 1, false, 3. * 0x1p-17, true, Profile::SexticEndpointContacts, {.25, .75}, Junction::Shared},
        {0., 0, false, 3. * 0x1p-17, true, Profile::SexticEndpointContacts, {.25, .75}, Junction::Proportional},
        {0., 1, true, 3. * 0x1p-17, true, Profile::SexticEndpointContacts, {.25, .75}, Junction::AcrossLoopStart},
        {0., 1, false, 3. * 0x1p-17, true, Profile::SexticEndpointContacts, {.25, .75}, Junction::Gap},
        {0., 1, false, 3. * 0x1p-17, true, Profile::SexticEndpointContacts, {.25, .75}, Junction::DifferentPole},
        {-1. / 512., 1, false, 3. * 0x1p-17, true, Profile::SexticEndpointContacts, {.25, .75}, Junction::Shared}}
        : inexact ? std::vector<Trial>{
        {0., 0, false, 3. * 0x1p-17, true, Profile::SexticEndpointContacts, {.25, .75}},
        {0., 1, false, 3. * 0x1p-17, true, Profile::SexticEndpointContacts, {.25, .75}},
        {0., 1, true, 3. * 0x1p-17, true, Profile::SexticEndpointContacts, {.25, .75}},
        {-1. / 512., 1, false, 3. * 0x1p-17, true, Profile::SexticEndpointContacts, {.25, .75}}} : sextic ? std::vector<Trial>{
        {0., 0, false, 0x1p-12, false, Profile::SexticSquare},
        {0., 1, false, 0x1p-12, false, Profile::SexticSquare, {.125, .875}},
        {0., 1, false, 3. * 0x1p-12, true, Profile::SexticSquare},
        // The clipped Möbius interval corresponds to s in [0,2/3].
        // The 3^6 factor keeps the restricted homogeneous heights dyadic after division.
        {0., 1, true, 729. * 0x1p-22, true, Profile::SexticSquare, {.5, 1.}},
        {0., 0, false, 0x1p-12, false, Profile::SexticElevated},
        {-1. / 512., 1, false, 3. * 0x1p-12, true, Profile::SexticSquare}} : square ? std::vector<Trial>{
        {0., 0, false}, {0., 1, false}, {0., 2, false}, {0., 4, false},
        {0., 1, true, 3. * 0x1p-10}, {0., 0, true}, {-.001953125, 1, false},
        {.03125, 1, false},
        // Möbius parameter s=2t/(1+t). A factor 3 in the heights keeps
        // the one midpoint insertion exactly representable.
        {0., 0, false, 0x1p-10, true}, {0., 1, false, 3. * 0x1p-10, true},
        {0., 0, true, 0x1p-10, true}, {-.001953125, 1, false, 3. * 0x1p-10, true},
        {.03125, 1, false, 3. * 0x1p-10, true},
        {0., 0, false, 0x1p-10, false, Profile::Elevated},
        {0., 1, true, 0x1p-10, false, Profile::Elevated}} : clipped ? std::vector<Trial>{
        {0., 0, false, 0x1p-12, false, Profile::QuinticPositive, {.125, .875}},
        {0., 1, false, 0x1p-12, false, Profile::QuinticPositive, {.125, .875}},
        // The positive affine cofactor ends at s=3/4. The restricted
        // interval either discards or retains the negative part.
        {0., 1, false, 0x1p-12, false, Profile::QuinticIntruding, {.125, .625}},
        {0., 1, false, 0x1p-12, false, Profile::QuinticIntruding, {.125, .875}},
        // Scaling by 3^5 keeps the Bézier ordinates of the restriction
        // s in [0,2/3] exact after the Möbius change of parameter.
        {0., 0, false, 243. * 0x1p-20, true, Profile::QuinticPositive, {0., .5}},
        {0., 1, true, 243. * 0x1p-20, true, Profile::QuinticPositive, {.5, 1.}}} : quintic ? std::vector<Trial>{
        {0., 0, false, 0x1p-12, false, Profile::QuinticPositive},
        {0., 1, true, 3. * 0x1p-12, true, Profile::QuinticPositive},
        {-1. / 512., 1, false, 3. * 0x1p-12, true, Profile::QuinticPositive},
        {1. / 512., 0, false, 0x1p-12, false, Profile::QuinticPositive},
        {0., 0, false, 0x1p-12, false, Profile::QuinticIntruding}} : std::vector<Trial>{
        {0., 0, false, 0x1p-12, false, Profile::PositiveQuotient},
        {0., 0, false, 0x1p-12, false, Profile::DyadicContact},
        // A one-ULP clearance of the minimum and a one-ULP intrusion
        // introduced in one stored pole of the exact contact.
        {0x1p-52, 0, false, 0x1p-12, false, Profile::DyadicContact},
        {0., 0, false, 0x1p-12, false, Profile::DyadicIntrusion},
        {0., 1, false, 0x1p-12, false, Profile::EndpointContact},
        {0., 1, true, 3. * 0x1p-12, true, Profile::PositiveQuotient},
        {0., 1, false, 3. * 0x1p-12, true, Profile::IntrudingQuotient},
        {0., 0, true, 0x1p-12, false, Profile::IntrudingQuotient},
        {1. / 512., 1, false, 3. * 0x1p-12, true, Profile::PositiveQuotient}};
    const double oneUlp = std::nextafter(1., 2.) - 1.;
    for (const auto &[offset, multiplicity, below, scale, rational, profile, active, junction, nativeDegree] : trials) {
        const int degree = nativeDegree ? nativeDegree : groupDegree;
        const double side = below ? -1. : 1.;
        constexpr double u0 = .1875;
        // A 7 factor in both axes keeps homogeneous insertion at 3/4 exact.
        const double width = highDegree ? degree * (degree - 1) / 256.
                            : junction == Junction::Refined ? 147. / 256. : nonic ? 9. / 16.
                            : octic ? 7. / 16. : septic ? 21. / 32.
                            : inexact ? 315. / 1024. : sextic ? 45. / 128. : quintic ? 15. / 32. : .75;
        std::vector<double> trimKnots(degree + 1, 0.);
        trimKnots.insert(trimKnots.end(), degree + 1, 1.);
        // Exact Bernstein ordinates of the factored profiles.
        const auto heights = [profile = profile]() -> std::vector<double> {
            switch (profile) {
            case Profile::Square: return {4., -8., 12., -8., 4.}; // (12s²-12s+2)²
            case Profile::Elevated: return {6., -3., -3., 6., 24.}; // 6(3s-1)²
            case Profile::PositiveQuotient: return {12., -3., -10., 0., 144.}; // 12(3s-1)²(1+s+s²)
            case Profile::DyadicIntrusion:
            case Profile::DyadicContact: return {12., 3., -4., -9., 36.}; // 12(2s-1)²(1+s+s²)
            case Profile::EndpointContact: return {0., 3., -4., -12., 96.}; // 12(3s-1)²s(1+s)
            case Profile::IntrudingQuotient: return {72., -96., 116., -120., 96.}; // 12(3s-1)²(4s-2)(4s-3)
            case Profile::QuinticPositive: return {40., -48., 8., 112., -120., 80.}; // 10(12s²-12s+2)²(1+s)
            case Profile::QuinticIntruding: return {120., -200., 248., -168., 88., -40.}; // 10(12s²-12s+2)²(3-4s)
            case Profile::SepticIntrusion:
            case Profile::SepticEndpoint: return {0., 240., -800., 1680., -2496., 2800., -2400., 1680.};
            case Profile::SepticElevated: return {1680., -2160., 2000., -816., -816., 2000., -2160., 1680.};
            // 420 ((2s-1)(12s²-12s+2))² times (1+s) or (3-4s).
            case Profile::SepticPositive: return {1680., -1920., 1200., 864., -3312., 4800., -4560., 3360.};
            case Profile::SepticFalling: return {5040., -7440., 9200., -9168., 7536., -5200., 3120., -1680.};
            // Integer Bernstein coefficients of the polynomials scaled by 105.
            case Profile::SepticCubicQuotient: return {420., -240., -180., 324., 420., 360., -1140., 1260.};
            case Profile::SepticFourthOrder: return {105., -60., -10., 60., 0., -160., -480., 6720.};
            case Profile::SepticSixthOrder: return {210., -285., 300., -60., -960., 4080., -12480., 33600.};
            case Profile::SepticFinalRoot: return {210., -60., -10., -12., 36., 0., 240., 0.};
            case Profile::SepticBothEnds: return {0., 15., 0., -18., -12., 40., 240., 0.};
            case Profile::SepticNonsquareSextic: return {105., 15., -30., -30., 18., 90., 240., 840.};
            case Profile::SepticOddRoots: return {840., -90., -275., 102., 189., 235., -960., 1260.};
            case Profile::SepticOddTriple: return {315., 30., -65., 3., 21., 50., -195., 315.};
            // Exact Bernstein ordinates for degree eight after scaling by 280.
            case Profile::OcticWide:
            case Profile::OcticQuotient: return {1120., -560., -280., 280., 800., 640., 520., -2520., 3360.};
            case Profile::OcticFourth: return {280., -140., -20., 100., 8., -240., 160., 0., 8960.};
            case Profile::OcticEighth: return {280., -560., 1120., -2240., 4480., -8960., 17920., -35840., 71680.};
            case Profile::OcticEndpoints: return {0., 35., 0., -30., -16., 50., 80., 280., 0.};
            case Profile::OcticElevated: return {280., 140., 40., -20., -40., -15., 30., 105., 560.};
            case Profile::OcticOdd: return {2240., -210., -470., 20., 392., 0., 260., -1400., 2240.};
            case Profile::OcticUlp: return {280., 0., -40., 0., 28., -20., 20., -140., 560.};
            // Exact Bernstein ordinates for degree nine after scaling by 252.
            case Profile::NonicWide:
            case Profile::NonicQuotient: return {1008., -224., -448., 48., 688., 904., 288., -56., -1680., 3024.};
            case Profile::NonicFinalRoot: return {1008., -448., -196., 168., 400., 256., 156., -504., 336., 0.};
            case Profile::NonicBothEnds: return {0., 28., 7., -18., -20., 10., 66., 84., 224., 0.};
            case Profile::NonicEighth: return {252., -392., 560., -672., 448., 896., -5376., 17920., -50176., 129024.};
            case Profile::NonicFourth: return {252., -84., -42., 54., 42., -76., -168., 336., 448., 8064.};
            case Profile::NonicElevated: return {252., -84., -35., 39., 50., -58., -144., -56., 1344., 12096.};
            case Profile::NonicOdd: return {2016., 56., -371., -129., 188., 272., -93., 98., -1008., 2016.};
            case Profile::NonicUlp: return {252., 28., -28., -12., 12., 14., -24., 14., -84., 504.};
            case Profile::DecicDouble: return {2520., 1008., 0., -504., -504., 0., 1008., 2520., 4592., 6048., 20160.};
            case Profile::DecicKnot: return {2520., -1512., 784., -336., 168., -280., 672., -1344., 2296., -3528., 5040.};
            case Profile::EleventhEndpoints: return {0., 210., -588., 1120., -1568., 1120., 2240., -12544.,
                                                    35840., -75264., 107520., 0.};
            case Profile::EleventhElevated: return {2310., -2520., 2226., -1092., -1008., 3360., -3360., -4032.,
                                                   21504., -21504., -161280., 1182720.};
            case Profile::EleventhOdd: return {16170., 2730., -1848., -1680., 126., 1470., 1260., -539.,
                                              -3654., -1932., -9240., 18480.};
            case Profile::TwelfthContact: return {27720., -55440., 110880., -221760., 443520., -887040., 1774080.,
                                                  -3548160., 7096320., -14192640., 28385280., -56770560., 113541120.};
            // (2s-1)^2 (1+s^10), with the positive clearance added separately.
            case Profile::TwelfthMidpoint: return {27720., 18480., 10920., 5040., 840., -1680., -2520.,
                                                   -1680., 840., 5040., 11340., 13860., 55440.};
            case Profile::TwelfthUlp: return {27720., -27720., 27720., -27720., 27720., -27720., 27720.,
                                             -27720., 27720., -27720., 27720., -27720., 27720.};
            case Profile::SexticSquare: return {240., -400., 560., -624., 560., -400., 240.}; // 60((2s-1)(12s²-12s+2))²
            case Profile::SexticElevated: return {240., -200., -64., 360., 208., -520., 480.}; // 60(12s²-12s+2)²(1+s)
            // 60((5s-2)(7s-6)(2s-1))², with exact ends at t=1/4 and t=3/4.
            case Profile::SexticEndpointContacts: return {8640., -7680., 6304., -4632., 2884., -1380., 540.};
            }
            return {};
        }();
        const bool wideWeight = profile == Profile::OcticWide || profile == Profile::NonicWide;
        const bool oneUlpIntrusion = profile == Profile::DyadicIntrusion || profile == Profile::SepticIntrusion
                                  || profile == Profile::OcticUlp || profile == Profile::NonicUlp || profile == Profile::TwelfthUlp;
        std::vector<Vec2> uv;
        std::vector<Vec3> xyz;
        for (int i = 0; i <= degree; ++i) {
            const double u = u0 + width * i / degree;
            const double height = 1. + offset + scale * heights[i];
            const bool perturbed = oneUlpIntrusion && i == (profile == Profile::DyadicIntrusion ? 2 : 4);
            const double v = side * (perturbed ? std::nextafter(height, 0.) : height);
            const double uSquared = u0 * u0 + 2. * u0 * width * i / degree
                                  + width * width * (i * (i - 1)) / (degree * (degree - 1));
            uv.emplace_back(u, v);
            xyz.emplace_back(1.25 * u - uSquared / 8., v, 0.);
        }
        std::vector<double> weights;
        if (wideWeight)
            weights.assign(degree + 1, 0x1.fffffffffffcbp+0);
        else if (rational)
            for (int i = 0; i <= degree; ++i) weights.push_back(std::ldexp(1., i));
        if (below) {
            std::reverse(uv.begin(), uv.end());
            std::reverse(xyz.begin(), xyz.end());
            std::reverse(weights.begin(), weights.end());
        }
        if (profile == Profile::TwelfthMidpoint) {
            std::array<double, 13> uniformWeights;
            uniformWeights.fill(1.);
            FK_CHECK(detail::exactSplineOnLimitSide(uv.data(), uniformWeights.data(), uv.size(),
                                                    trimKnots.data() + 1, active, 1, 1., true));
        }
        const BSplineCurve<2> bezier(degree, trimKnots, uv, weights);
        auto trim = std::make_shared<BSplineCurve<2>>(
            multiplicity ? bezier.insertKnot(.5, multiplicity) : bezier);
        Vec2 a = bezier.point(active.lo), b = bezier.point(active.hi);
        if (wideWeight) {
            a = uv.front();
            b = uv.back();
        }
        if (septicRestricted && rational && active.hi == .5)
            b = {u0 + width * 2. / 3., 1. + 30240. * 0x1p-26};
        if (inexact) {
            // s=2t/(1+t), so U-u0 at the endpoints is 126/1024 or 270/1024.
            const Vec2 first(u0 + 126. / 1024., side * (1. + offset));
            const Vec2 last(u0 + 270. / 1024., side * (1. + offset));
            a = below ? last : first;
            b = below ? first : last;
        }
        const Vec2 c(b.x(), side * 1.25), d(a.x(), side * 1.25);
        std::vector<double> breaks{active.lo};
        const bool spansLoopStart = junction == Junction::AcrossLoopStart || junction == Junction::AffineChain;
        if (spansLoopStart) breaks.push_back(.375);
        if (junction != Junction::Whole) breaks.push_back(.5);
        breaks.push_back(active.hi);
        std::vector<Vec2> ends{a};
        for (std::size_t i = 1; i + 1 < breaks.size(); ++i) ends.push_back(trim->point(breaks[i]));
        ends.push_back(b);
        HoleSegments segments;
        for (std::size_t i = 1; i < ends.size(); ++i) segments.push_back(segment(ends[i - 1], ends[i]));
        segments.insert(segments.end(), {segment(b, c), segment(c, d), segment(d, a)});
        auto panel = panelWithObliqueHole(carrier, segments, false, false);
        const auto face = panel.faces().front();
        if (rational && multiplicity == 1) {
            FK_CHECK(trim->poleCount() == degree + 2);
            const auto &native = trim->poles();
            for (int i = 1; i <= degree; ++i) {
                const double midpointWeight = .5 * (weights[i - 1] + weights[i]);
                FK_CHECK(trim->weight(i) == midpointWeight);
                for (int axis = 0; axis < 2; ++axis)
                    FK_CHECK(midpointWeight * native[i][axis] ==
                             .5 * (weights[i - 1] * uv[i - 1][axis] + weights[i] * uv[i][axis]));
            }
        }
        const LoopId hole = panel.face(face).loops.back();
        const auto fins = panel.loopFins(hole);
        const auto edgeCurve = std::make_shared<BSplineCurve<3>>(degree, trimKnots, xyz, weights);
        for (std::size_t i = 0; i + 1 < ends.size(); ++i) {
            const auto part = std::find_if(fins.begin(), fins.end(), [&](FinId id) {
                return distance(panel.fin(id).pcurve->point(0.), ends[i]) == 0.;
            });
            FK_CHECK(part != fins.end());
            if (part == fins.end()) continue;
            auto &fin = panel.fin(*part);
            fin.pcurve = trim;
            auto &edge = panel.edge(fin.edge);
            edge.curve = edgeCurve;
            edge.range = {breaks[i], breaks[i + 1]};
            if (i == 0 && spansLoopStart) panel.loop(hole).first = *part;
            if (i == 1 && junction == Junction::Gap)
                edge.range.lo = std::nextafter(edge.range.lo, edge.range.hi);
            if (i == 1 && affineJoins) {
                // Both mappings are exact on the stored knots and range.
                // The reciprocal of the scale 3 is not representable.
                const auto map = [](double t) { return 4. + 3. * t; };
                const auto mapKnots = [&](std::vector<double> values) {
                    for (double &t : values) t = map(t);
                    return values;
                };
                auto uvKnots = mapKnots(trim->knots());
                if (junction == Junction::DifferentKnot)
                    uvKnots[degree + 1] = std::nextafter(uvKnots[degree + 1], 6.);
                auto projectiveWeights = trim->weights();
                for (double &weight : projectiveWeights) weight *= 3.;
                fin.pcurve = std::make_shared<BSplineCurve<2>>(degree, std::move(uvKnots),
                                                              trim->poles(), std::move(projectiveWeights));
                edge.curve = std::make_shared<BSplineCurve<3>>(degree, mapKnots(trimKnots), xyz, weights);
                edge.range = {map(edge.range.lo), map(edge.range.hi)};
                if (junction == Junction::AffineGap)
                    edge.range.lo = std::nextafter(edge.range.lo, edge.range.hi);
                if (junction == Junction::Reversed) panel.reverseEdge(fin.edge);
            }
            if (i == 1 && junction == Junction::Refined)
                fin.pcurve = std::make_shared<BSplineCurve<2>>(bezier.insertKnot(.75, 1));
            if (i == 1 && (junction == Junction::Proportional || junction == Junction::DifferentPole)) {
                auto controls = trim->poles();
                auto adjustedWeights = trim->weights();
                if (junction == Junction::Proportional) {
                    for (double &weight : adjustedWeights) weight *= 3.;
                } else {
                    controls[1][1] = std::nextafter(controls[1][1], 2.);
                }
                fin.pcurve = std::make_shared<BSplineCurve<2>>(degree, trim->knots(),
                                                              std::move(controls), std::move(adjustedWeights));
            }
        }
        FK_CHECK(checkBody(panel, {true, true}).empty());
        const auto checkContact = [&trim, rational = rational, below = below,
                                   expected = side * (1. + offset)](double parameter) {
            const double t = rational ? parameter / (2. - parameter) : parameter;
            FK_CHECK(std::abs(trim->point(below ? 1. - t : t).y() - expected) < 1e-14);
        };
        if (highDegree) {
            const bool midpoint = profile == Profile::DecicKnot || profile == Profile::TwelfthMidpoint
                               || profile == Profile::TwelfthUlp;
            checkContact(midpoint ? .5 : 1. / 3.);
            if (profile == Profile::EleventhEndpoints) {
                checkContact(0.);
                checkContact(1.);
            }
        } else if (nonic || octic) {
            if (wideWeight || profile == Profile::OcticQuotient || profile == Profile::NonicQuotient
                || profile == Profile::NonicFinalRoot) {
                checkContact((3. - std::sqrt(3.)) / 6.);
                checkContact((3. + std::sqrt(3.)) / 6.);
            } else {
                checkContact(profile == Profile::OcticElevated || oneUlpIntrusion ? .5 : 1. / 3.);
            }
            if (profile == Profile::OcticEndpoints || profile == Profile::NonicBothEnds) checkContact(0.);
            if (profile == Profile::OcticEndpoints || profile == Profile::NonicBothEnds
                || profile == Profile::NonicFinalRoot) checkContact(1.);
        } else if (septicRoots) {
            if (profile == Profile::SepticCubicQuotient) {
                checkContact((3. - std::sqrt(3.)) / 6.);
                checkContact((3. + std::sqrt(3.)) / 6.);
            } else if (profile == Profile::SepticOddTriple) {
                checkContact(.5);
                checkContact(.75);
            } else {
                checkContact(1. / 3.);
            }
            if (profile == Profile::SepticFinalRoot || profile == Profile::SepticBothEnds) checkContact(1.);
            if (profile == Profile::SepticBothEnds) checkContact(0.);
        } else if (inexact) {
            checkContact(2. / 5.);
            checkContact(.5);
            checkContact(6. / 7.);
        } else if (profile == Profile::Square || quintic || sextic || septic) {
            checkContact((3. - std::sqrt(3.)) / 6.);
            checkContact((3. + std::sqrt(3.)) / 6.);
            if (profile == Profile::SexticSquare || septic) checkContact(.5);
            if (profile == Profile::SepticEndpoint || profile == Profile::SepticIntrusion) checkContact(0.);
        } else if (profile == Profile::DyadicContact || profile == Profile::DyadicIntrusion) {
            checkContact(.5);
        } else {
            checkContact(1. / 3.);
            if (profile == Profile::EndpointContact) checkContact(0.);
        }

        const bool disconnected = junction == Junction::Gap || junction == Junction::DifferentPole
                               || junction == Junction::AffineGap || junction == Junction::DifferentKnot;
        const bool fallingCofactor = profile == Profile::QuinticIntruding || profile == Profile::SepticFalling;
        const bool keepsNegativeCofactor = fallingCofactor && active.hi > .75;
        const bool oddRoots = profile == Profile::SepticOddRoots || profile == Profile::SepticOddTriple
                           || profile == Profile::OcticOdd || profile == Profile::NonicOdd || profile == Profile::EleventhOdd;
        if (oddRoots) {
            const double interior = profile == Profile::SepticOddTriple ? .625 : .75;
            FK_CHECK(trim->point(interior).y() < 1.);
        }
        const bool intrudes = offset < 0. || profile == Profile::IntrudingQuotient
                            || keepsNegativeCofactor || oneUlpIntrusion || oddRoots;
        if (profile == Profile::IntrudingQuotient) {
            // At s=5/8 the quotient is -1/4 although the double zero at
            // s=1/3 survives. The signed height is below the footprint limit.
            const double t = rational ? 5. / 11. : 5. / 8.;
            FK_CHECK(side * trim->point(below ? 1. - t : t).y() < 1.);
        }
        // The double zeros survive even when the remaining linear
        // factor is negative at s=7/8.
        if (fallingCofactor) FK_CHECK(trim->point(7. / 8.).y() < 1.);
        std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&panel, face}};
        for (int order = 0; order < 2; ++order, std::reverse(targets.begin(), targets.end())) {
            const auto proof = [&](const Body &footprint, const Surface &image) {
                return detail::projectedMappingResidualBound(footprint, footprint.faces().front(), targets,
                    options, Frame3(), image, domain, domain, budget);
            };
            const auto bound = proof(source, flat);
            if (intrudes || disconnected) {
                FK_CHECK(bound.status == Status::Unsupported);
            } else {
                FK_CHECK(bound.status == Status::Certified && std::isfinite(bound.upperBound)
                         && bound.upperBound >= 0. && bound.upperBound <= budget);
                FK_CHECK(proof(source, displaced).status == Status::Failed);
            }
            if (offset == 0. && !intrudes && !disconnected) {
                const auto shifted = makePlaneSheet(
                    Frame3({0., side * oneUlp, 0.}, {0., 0., 1.}, {1., 0., 0.}), 1.);
                FK_CHECK(proof(shifted, flat).status == Status::Unsupported);
            }
            // The one-ULP intrusion is a certificate check below the
            // model tolerance of the public coverage search.
            if (!oneUlpIntrusion && !disconnected)
                checkPublicPerforatedWrap(source, targets, budget, intrudes, {.25, .25, 0.});
        }
    }
}

}

FK_TEST(MappingGlobalQuarticSquareHoleContacts) {
    checkHigherDegreeHoleContacts(HoleContactGroup::QuarticSquares);
}

FK_TEST(MappingGlobalQuarticNonSquareHoleContacts) {
    checkHigherDegreeHoleContacts(HoleContactGroup::QuarticQuotients);
}

FK_TEST(MappingGlobalQuinticNonSquareHoleContacts) {
    checkHigherDegreeHoleContacts(HoleContactGroup::QuinticQuotients);
}

FK_TEST(MappingGlobalQuinticRestrictedHoleContacts) {
    checkHigherDegreeHoleContacts(HoleContactGroup::QuinticSubspans);
}

FK_TEST(MappingGlobalSexticHoleContacts) {
    checkHigherDegreeHoleContacts(HoleContactGroup::SexticContacts);
}

FK_TEST(MappingGlobalSepticHoleContacts) {
    checkHigherDegreeHoleContacts(HoleContactGroup::SepticContacts);
}

FK_TEST(MappingGlobalSepticRestrictedHoleContacts) {
    checkHigherDegreeHoleContacts(HoleContactGroup::SepticRestricted);
}

FK_TEST(MappingGlobalSepticHoleCofactors) {
    checkHigherDegreeHoleContacts(HoleContactGroup::SepticCofactors);
}

FK_TEST(MappingGlobalSepticHoleRootCounts) {
    checkHigherDegreeHoleContacts(HoleContactGroup::SepticRootCounts);
}

FK_TEST(MappingGlobalOcticTrimHoles) {
    checkHigherDegreeHoleContacts(HoleContactGroup::OcticTrims);
}

FK_TEST(MappingGlobalNonicTrimHoles) {
    checkHigherDegreeHoleContacts(HoleContactGroup::NonicTrims);
}

FK_TEST(MappingGlobalHighDegreeTrimHoles) {
    checkHigherDegreeHoleContacts(HoleContactGroup::HighDegreeTrims);
}

FK_TEST(MappingGlobalRationalHoleWithUnrepresentableInteriorPoles) {
    checkHigherDegreeHoleContacts(HoleContactGroup::SexticInexactControls);
}

FK_TEST(MappingGlobalSplitRationalHoleWithUnrepresentableJunctions) {
    checkHigherDegreeHoleContacts(HoleContactGroup::SexticSplitTrim);
}

FK_TEST(MappingGlobalRationalHoleWithAffineReparameterizedJoins) {
    checkHigherDegreeHoleContacts(HoleContactGroup::SexticAffineJoins);
}

namespace {

void checkRationalHoleSplineJoins(bool equalSize) {
    using Status = detail::SurfaceMappingBoundStatus;
    constexpr Interval domain{-1., 1.};
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    std::vector<Vec3> poles;
    for (double x : {0., 1.25, 2.}) for (double y : {-2., 2.}) poles.emplace_back(x, y, 0.);
    const auto carrier = std::make_shared<BSplineSurface>(2, 1,
        std::vector<double>{0., 0., 0., 2., 2., 2.}, std::vector<double>{-2., -2., 2., 2.}, 3, 2, poles);
    const std::vector<double> knots{-1., -1., -1., -1., 1., 1., 1., 1.};
    poles.clear();
    for (double x : {-1., -1. / 3., 1. / 3., 1.})
        for (double y : {-1., -1. / 3., 1. / 3., 1.}) poles.emplace_back(x, y, 0.);
    const BSplineSurface flat(3, 3, knots, knots, 4, 4, poles);
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    for (auto &pole : poles) pole += Vec3(0., 0., 4. * budget);
    const BSplineSurface displaced(3, 3, knots, knots, 4, 4, poles);
    const auto line = [](Vec2 a, Vec2 b) { return std::array<Vec2, 3>{a, .5 * (a + b), b}; };

    enum class Refinement { SimpleKnot, TwoKnots, Elevated, ElevatedAndSplit, Affine, Reversed,
                            ChangedFirstCell, ChangedSecondCell, ChangedInactive, Intrusion };
    const std::array trials{Refinement::SimpleKnot, Refinement::TwoKnots, Refinement::Elevated,
        Refinement::ElevatedAndSplit, Refinement::Affine, Refinement::Reversed,
        Refinement::ChangedFirstCell, Refinement::ChangedSecondCell, Refinement::ChangedInactive,
        Refinement::Intrusion};
    constexpr double u0 = 3. / 16., width = 315. / 1024.;
    const double amplitude = equalSize ? 33075. / 131072. : 6615. / 32768.;
    struct Endpoint { double t; int numerator, denominator; };
    constexpr Endpoint start{0., 0, 1}, quarter{.25, 2, 5}, half{.5, 2, 3},
                       threeQuarters{.75, 6, 7}, finish{1., 1, 1};
    for (const auto trial : trials) {
        const double offset = trial == Refinement::Intrusion ? -0x1p-9 : 0.;
        const auto spline = [&](int degree, const std::vector<Endpoint> &ends) {
            std::vector<double> localKnots(degree + 1, ends.front().t), weights;
            std::vector<Vec2> controls;
            // Under s=2t/(1+t), the normalized Bernstein controls of
            // U(s)=u0+width*s and V(s)=1+offset+amplitude*(2*s-1)^2
            // are reweighted by the Bernstein controls of (1+t)^degree.
            for (std::size_t cell = 1; cell < ends.size(); ++cell) {
                const auto a = ends[cell - 1], b = ends[cell];
                const int aNumerator = (2 * a.numerator - a.denominator) * b.denominator;
                const int bNumerator = (2 * b.numerator - b.denominator) * a.denominator;
                const int denominator = a.denominator * b.denominator;
                for (int i = cell == 1 ? 0 : 1; i <= degree; ++i) {
                    const int j = degree - i;
                    const int u = j * a.numerator * b.denominator + i * b.numerator * a.denominator;
                    const int v = j * (j - 1) * aNumerator * aNumerator
                                + 2 * i * j * aNumerator * bNumerator
                                + i * (i - 1) * bNumerator * bNumerator;
                    controls.emplace_back(u0 + width * u / (degree * denominator),
                        1. + offset + amplitude * v / (degree * (degree - 1) * denominator * denominator));
                    double weight = 1.;
                    for (int power = 0; power < j; ++power) weight *= 1. + a.t;
                    for (int power = 0; power < i; ++power) weight *= 1. + b.t;
                    weights.push_back(weight);
                }
                localKnots.insert(localKnots.end(), degree + (cell + 1 == ends.size()), b.t);
            }
            return BSplineCurve<2>(degree, std::move(localKnots), std::move(controls), std::move(weights));
        };
        constexpr int degree = 4;
        const auto coarse = std::make_shared<BSplineCurve<2>>(spline(degree, {start, finish}));
        const bool elevated = trial == Refinement::Elevated || trial == Refinement::ElevatedAndSplit;
        const bool inactive = trial == Refinement::ChangedInactive;
        const int refinedDegree = equalSize ? (trial == Refinement::Elevated ? 6 : degree)
            : trial == Refinement::ElevatedAndSplit ? 6 : elevated ? 5 : degree;
        auto native = trial == Refinement::SimpleKnot ? coarse->insertKnot(.5)
            : trial == Refinement::Elevated ? spline(refinedDegree, {start, finish})
            : inactive ? spline(refinedDegree, {start, threeQuarters, finish})
            : spline(refinedDegree, {start, half, threeQuarters, finish});
        auto reference = coarse;
        if (equalSize) {
            const bool twoBreaks = trial == Refinement::ElevatedAndSplit || trial == Refinement::ChangedSecondCell;
            const bool quarterCase = trial == Refinement::TwoKnots;
            const std::vector<Endpoint> first = twoBreaks ? std::vector<Endpoint>{start, quarter, half, finish}
                : std::vector<Endpoint>{start, quarterCase ? quarter : half, finish};
            const std::vector<Endpoint> second = twoBreaks ? std::vector<Endpoint>{start, half, threeQuarters, finish}
                : std::vector<Endpoint>{start, quarterCase ? half : threeQuarters, finish};
            reference = std::make_shared<BSplineCurve<2>>(spline(refinedDegree, first));
            native = spline(refinedDegree, second);
            FK_CHECK(reference->degree() == native.degree() && reference->poleCount() == native.poleCount());
        }
        const bool affine = trial == Refinement::Affine || trial == Refinement::Reversed;
        const auto parameter = [affine](double t) { return affine ? 4. + 3. * t : t; };
        auto refinedKnots = native.knots();
        for (double &t : refinedKnots) t = parameter(t);
        auto controls = native.poles();
        const bool changed = trial == Refinement::ChangedFirstCell || trial == Refinement::ChangedSecondCell;
        if (changed || inactive) {
            const std::size_t index = inactive ? controls.size() - 1
                : trial == Refinement::ChangedFirstCell ? 1 : std::size_t(degree + 1);
            controls[index][1] = std::nextafter(controls[index][1], 2.);
        }
        const auto refined = std::make_shared<BSplineCurve<2>>(refinedDegree, std::move(refinedKnots),
                                                               std::move(controls), native.weights());

        std::vector<Vec3> xyz;
        for (int i = 0; i <= degree; ++i) {
            const Vec2 p = coarse->poles()[i];
            const double uSquared = u0 * u0 + 2. * u0 * width * i / degree
                + width * width * (i * (i - 1)) / (degree * (degree - 1));
            xyz.emplace_back(1.25 * p[0] - uSquared / 8., p[1], 0.);
        }
        const double split = inactive ? .375
            : equalSize ? (trial == Refinement::Elevated ? .4375 : .8125) : .875;
        const Vec2 a = coarse->poles().front(), b = coarse->poles().back(), mid = coarse->point(split);
        const Vec2 c(b.x(), 1.375), d(a.x(), 1.375);
        auto panel = panelWithObliqueHole(carrier, {line(a, mid), line(mid, b), line(b, c), line(c, d), line(d, a)},
                                         false, false);
        const auto face = panel.faces().front();
        const auto hole = panel.face(face).loops.back();
        const bool refinedOnHighSide = trial == Refinement::TwoKnots || trial == Refinement::Affine;
        int filled = 0;
        for (FinId id : panel.loopFins(hole)) {
            auto &fin = panel.fin(id);
            const Vec2 p = fin.pcurve->point(0.);
            const bool low = distance(p, a) == 0.;
            if (!low && distance(p, mid) != 0.) continue;
            const bool useRefined = low != refinedOnHighSide;
            fin.pcurve = useRefined ? refined : reference;
            auto edgeKnots = coarse->knots();
            if (useRefined)
                for (double &t : edgeKnots) t = parameter(t);
            const double lo = low ? 0. : split, hi = low ? split : 1.;
            auto &edge = panel.edge(fin.edge);
            edge.curve = std::make_shared<BSplineCurve<3>>(degree, std::move(edgeKnots), xyz, coarse->weights());
            edge.range = useRefined ? Interval{parameter(lo), parameter(hi)} : Interval{lo, hi};
            if (useRefined && trial == Refinement::Reversed) {
                panel.loop(hole).first = id;
                panel.reverseEdge(fin.edge);
            }
            ++filled;
        }
        FK_CHECK(filled == 2);
        FK_CHECK(checkBody(panel, {true, true}).empty());
        const bool intrudes = trial == Refinement::Intrusion;
        std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&panel, face}};
        for (int order = 0; order < 2; ++order, std::reverse(targets.begin(), targets.end())) {
            const auto proof = [&](const Body &footprint, const Surface &image) {
                return detail::projectedMappingResidualBound(footprint, footprint.faces().front(), targets,
                    options, Frame3(), image, domain, domain, budget);
            };
            const auto bound = proof(source, flat);
            if (changed || intrudes) {
                FK_CHECK(bound.status == Status::Unsupported);
            } else {
                FK_CHECK(bound.status == Status::Certified && std::isfinite(bound.upperBound)
                         && bound.upperBound >= 0. && bound.upperBound <= budget);
                FK_CHECK(proof(source, displaced).status == Status::Failed);
            }
            if (!changed) checkPublicPerforatedWrap(source, targets, budget, intrudes, {.25, .25, 0.});
        }
    }
}

}

FK_TEST(MappingGlobalRationalHoleWithRefinedSplineJoins) {
    checkRationalHoleSplineJoins(false);
}

FK_TEST(MappingGlobalRationalHoleWithDifferentEqualSizeSplineBases) {
    checkRationalHoleSplineJoins(true);
}

FK_TEST(MappingGlobalRationalHoleWithNonaffineStraightJoins) {
    using Status = detail::SurfaceMappingBoundStatus;
    constexpr Interval domain{-1., 1.};
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    std::vector<Vec3> poles;
    for (double x : {0., 1.25, 2.}) for (double y : {-2., 2.}) poles.emplace_back(x, y, 0.);
    const auto carrier = std::make_shared<BSplineSurface>(2, 1,
        std::vector<double>{0., 0., 0., 2., 2., 2.}, std::vector<double>{-2., -2., 2., 2.}, 3, 2, poles);
    const std::vector<double> knots{-1., -1., -1., -1., 1., 1., 1., 1.};
    poles.clear();
    for (double x : {-1., -1. / 3., 1. / 3., 1.})
        for (double y : {-1., -1. / 3., 1. / 3., 1.}) poles.emplace_back(x, y, 0.);
    const BSplineSurface flat(3, 3, knots, knots, 4, 4, poles);
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    for (auto &pole : poles) pole += Vec3(0., 0., 4. * budget);
    const BSplineSurface displaced(3, 3, knots, knots, 4, 4, poles);
    const auto segment = [](Vec2 a, Vec2 b) { return std::array<Vec2, 3>{a, .5 * (a + b), b}; };

    enum class Trial { Linear, DifferentDegree, MultipleSpans, Reversed, ShiftedDomain, ThreePieces,
                       Gap, Curved, Backtracking, Intrusion };
    const std::array trials{Trial::Linear, Trial::DifferentDegree, Trial::MultipleSpans, Trial::Reversed,
        Trial::ShiftedDomain, Trial::ThreePieces, Trial::Gap, Trial::Curved, Trial::Backtracking, Trial::Intrusion};
    const auto choose = [](int n, int k) {
        int result = 1;
        for (int i = 1; i <= k; ++i) result = result * (n + 1 - i) / i;
        return result;
    };
    constexpr double u0 = 3. / 16., width = 27. / 64.;
    for (Trial trial : trials) {
        const bool intrudes = trial == Trial::Intrusion;
        const double base = 1. - (intrudes ? 0x1p-7 : 0.);
        const auto position = [base](double s) { return Vec2(u0 + width * s, base + width * s / 2.); };
        const bool three = trial == Trial::ThreePieces;
        std::vector<Vec2> ends{position(0.), position(2. / 5.)};
        if (three) ends.push_back(position(14. / 17.));
        ends.push_back(position(1.));
        const auto [a, b] = std::pair{ends.front(), ends.back()};
        const Vec2 c(b.x(), 1.375), d(a.x(), 1.375);
        HoleSegments segments;
        for (std::size_t i = 1; i < ends.size(); ++i) segments.push_back(segment(ends[i - 1], ends[i]));
        segments.insert(segments.end(), {segment(b, c), segment(c, d), segment(d, a)});
        auto panel = panelWithObliqueHole(carrier, segments, false, false);
        const auto face = panel.faces().front();
        const auto hole = panel.face(face).loops.back();
        const auto fins = panel.loopFins(hole);
        for (std::size_t piece = 0; piece + 1 < ends.size(); ++piece) {
            const bool first = piece == 0;
            const auto part = std::find_if(fins.begin(), fins.end(), [&](FinId id) {
                return distance(panel.fin(id).pcurve->point(0.), ends[piece]) == 0.;
            });
            FK_CHECK(part != fins.end());
            if (part == fins.end()) continue;
            const double w0 = first ? 1. : 3., w1 = piece == 2 ? 14. : 2.;
            const bool backtracking = first && trial == Trial::Backtracking;
            const double bend = first && trial == Trial::Curved ? 0x1p-14 : 0.;
            const int degree = trial == Trial::DifferentDegree ? (first ? 2 : 6)
                : (backtracking || bend != 0. || trial == Trial::MultipleSpans ? 2 : 1);
            // Compose the Cartesian polynomial with s=w1*t/(w0*(1-t)+w1*t).
            // Backtracking and the bend retain the exact join at s=2/5.
            std::array<double, 5> u{u0, backtracking ? -width : width, backtracking ? 5. * width : 0.};
            std::array<double, 5> v{base, u[1] / 2. - 2. * bend, u[2] / 2. + 5. * bend};
            auto x = u;
            for (double &value : x) value *= 1.25;
            for (int i = 0; i <= 2; ++i)
                for (int j = 0; j <= 2; ++j) x[i + j] -= u[i] * u[j] / 8.;
            const auto control = [&](const std::array<double, 5> &power, int n, int i) {
                double result = 0.;
                for (int k = 0; k <= std::min(i, 4); ++k) result += (power[k] * choose(i, k)) / choose(n, k);
                return result;
            };
            const auto weights = [w0, w1](int n) {
                std::vector<double> result;
                for (int i = 0; i <= n; ++i) {
                    double w = 1.;
                    for (int j = 0; j < n; ++j) w *= (j < i ? w1 : w0);
                    result.push_back(w);
                }
                return result;
            };
            const bool shifted = !first && trial == Trial::ShiftedDomain;
            const auto parameter = [shifted](double t) { return shifted ? 4. + 3. * t : t; };
            const auto clampedKnots = [&](int n) {
                std::vector<double> result(n + 1, parameter(0.));
                result.insert(result.end(), n + 1, parameter(1.));
                return result;
            };
            std::vector<Vec2> uv;
            for (int i = 0; i <= degree; ++i) uv.emplace_back(control(u, degree, i), control(v, degree, i));
            const BSplineCurve<2> native(degree, clampedKnots(degree), uv, weights(degree));
            const int liftedDegree = backtracking ? 4 : 2;
            std::vector<Vec3> xyz;
            for (int i = 0; i <= liftedDegree; ++i)
                xyz.emplace_back(control(x, liftedDegree, i), control(v, liftedDegree, i), 0.);
            auto &fin = panel.fin(*part);
            fin.pcurve = std::make_shared<BSplineCurve<2>>(
                first && trial == Trial::MultipleSpans ? native.insertKnot(.125) : native);
            auto &edge = panel.edge(fin.edge);
            edge.curve = std::make_shared<BSplineCurve<3>>(liftedDegree, clampedKnots(liftedDegree),
                                                          xyz, weights(liftedDegree));
            edge.range = {parameter(first ? 0. : .5), parameter(first ? .25 : three && piece == 1 ? .875 : 1.)};
            if (!first && trial == Trial::Gap) edge.range.lo = std::nextafter(edge.range.lo, edge.range.hi);
            if (trial == Trial::Reversed) {
                if (first) panel.loop(hole).first = *part;
                else panel.reverseEdge(fin.edge);
            }
        }
        FK_CHECK(checkBody(panel, {true, true}).empty());
        const bool inconclusive = intrudes || trial == Trial::Gap || trial == Trial::Curved || trial == Trial::Backtracking;
        std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&panel, face}};
        for (int order = 0; order < 2; ++order, std::reverse(targets.begin(), targets.end())) {
            const auto proof = [&](const Surface &image) {
                return detail::projectedMappingResidualBound(source, source.faces().front(), targets,
                    options, Frame3(), image, domain, domain, budget);
            };
            const auto bound = proof(flat);
            if (inconclusive) {
                FK_CHECK(bound.status == Status::Unsupported);
            } else {
                FK_CHECK(bound.status == Status::Certified && std::isfinite(bound.upperBound)
                         && bound.upperBound >= 0. && bound.upperBound <= budget);
                FK_CHECK(proof(displaced).status == Status::Failed);
            }
            if (!inconclusive || intrudes)
                checkPublicPerforatedWrap(source, targets, budget, intrudes, {.25, .25, 0.});
        }
    }
}

FK_TEST(MappingGlobalRationalHoleWithNonaffineCurvedJoins) {
    using Status = detail::SurfaceMappingBoundStatus;
    constexpr Interval domain{-1., 1.};
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    std::vector<Vec3> poles;
    for (double x : {0., 1.25, 2.}) for (double y : {-2., 2.}) poles.emplace_back(x, y, 0.);
    const auto carrier = std::make_shared<BSplineSurface>(2, 1,
        std::vector<double>{0., 0., 0., 2., 2., 2.}, std::vector<double>{-2., -2., 2., 2.}, 3, 2, poles);
    const std::vector<double> knots{-1., -1., -1., -1., 1., 1., 1., 1.};
    poles.clear();
    for (double x : {-1., -1. / 3., 1. / 3., 1.})
        for (double y : {-1., -1. / 3., 1. / 3., 1.}) poles.emplace_back(x, y, 0.);
    const BSplineSurface flat(3, 3, knots, knots, 4, 4, poles);
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    for (auto &pole : poles) pole += Vec3(0., 0., 4. * budget);
    const BSplineSurface displaced(3, 3, knots, knots, 4, 4, poles);
    const auto segment = [](Vec2 a, Vec2 b) { return std::array<Vec2, 3>{a, .5 * (a + b), b}; };

    enum class Trial { Quadratic, ElevatedFirst, ElevatedSecond, ElevatedBoth, Reversed, ShiftedDomain,
                       ThreePieces, Gap, Changed, Intrusion };
    const std::array trials{Trial::Quadratic, Trial::ElevatedFirst, Trial::ElevatedSecond, Trial::ElevatedBoth,
        Trial::Reversed, Trial::ShiftedDomain, Trial::ThreePieces, Trial::Gap, Trial::Changed, Trial::Intrusion};
    constexpr double u0 = 3. / 16., width = 45. / 64., h = 15. / 256.;
    for (Trial trial : trials) {
        const bool intrudes = trial == Trial::Intrusion;
        const double base = 1. + (intrudes ? -0x1p-6 : trial == Trial::Quadratic ? 0. : 0x1p-7);
        const auto position = [base](double s) {
            const double offset = 2. * s - 1.;
            return Vec2(u0 + width * s, base + h * offset * offset);
        };
        const bool three = trial == Trial::ThreePieces;
        std::vector<Vec2> ends{position(0.), position(2. / 5.)};
        if (three) ends.push_back(position(14. / 17.));
        ends.push_back(position(1.));
        const auto [a, b] = std::pair{ends.front(), ends.back()};
        const Vec2 c(b.x(), 1.375), d(a.x(), 1.375);
        HoleSegments segments;
        for (std::size_t i = 1; i < ends.size(); ++i) segments.push_back(segment(ends[i - 1], ends[i]));
        segments.insert(segments.end(), {segment(b, c), segment(c, d), segment(d, a)});
        auto panel = panelWithObliqueHole(carrier, segments, false, false);
        const auto face = panel.faces().front();
        const auto hole = panel.face(face).loops.back();
        const auto fins = panel.loopFins(hole);
        for (std::size_t piece = 0; piece + 1 < ends.size(); ++piece) {
            const bool first = piece == 0;
            const auto part = std::find_if(fins.begin(), fins.end(), [&](FinId id) {
                return distance(panel.fin(id).pcurve->point(0.), ends[piece]) == 0.;
            });
            FK_CHECK(part != fins.end());
            if (part == fins.end()) continue;

            const int degree = first
                ? (trial == Trial::ElevatedBoth ? 6 : trial == Trial::ElevatedFirst ? 4 : 2)
                : (trial == Trial::ElevatedBoth ? 4 : trial == Trial::ElevatedSecond ? 6 : 2);
            const double w0 = first ? 1. : 3., w1 = piece == 2 ? 14. : 2.;
            const bool shifted = !first && trial == Trial::ShiftedDomain;
            const auto parameter = [shifted](double t) { return shifted ? 4. + 3. * t : t; };
            std::vector<double> knots(degree + 1, parameter(0.));
            knots.insert(knots.end(), degree + 1, parameter(1.));
            std::vector<double> weights;
            std::vector<Vec2> uv;
            std::vector<Vec3> xyz;
            // Each canonical polynomial is quadratic in s=w1*t/(w0*(1-t)+w1*t).
            // Multiples in width and h make its Bernstein controls exact at degrees 2, 4 and 6.
            // V at s=2/5 still has a factor 5 in its reduced denominator.
            const double bend = first && trial == Trial::Changed ? 0x1p-14 : 0.;
            for (int i = 0; i <= degree; ++i) {
                const double quadratic = (i * (i - 1));
                const double quadraticDenominator = degree * (degree - 1);
                const double u = u0 + (width * i) / degree;
                const double v = base + h + ((-4. * h - 2. * bend) * i) / degree
                    + ((4. * h + 5. * bend) * quadratic) / quadraticDenominator;
                const double x = 1.25 * u - (u0 * u0 + (2. * u0 * width * i) / degree
                    + (width * width * quadratic) / quadraticDenominator) / 8.;
                uv.emplace_back(u, v);
                xyz.emplace_back(x, v, 0.);
                double weight = 1.;
                for (int j = 0; j < degree; ++j) weight *= j < i ? w1 : w0;
                weights.push_back(weight);
            }

            auto &fin = panel.fin(*part);
            fin.pcurve = std::make_shared<BSplineCurve<2>>(degree, knots, uv, weights);
            auto &edge = panel.edge(fin.edge);
            edge.curve = std::make_shared<BSplineCurve<3>>(degree, knots, xyz, weights);
            edge.range = {parameter(first ? 0. : .5), parameter(first ? .25 : three && piece == 1 ? .875 : 1.)};
            if (!first && trial == Trial::Gap) edge.range.lo = std::nextafter(edge.range.lo, edge.range.hi);
            if (trial == Trial::Reversed) {
                if (first) panel.loop(hole).first = *part;
                else panel.reverseEdge(fin.edge);
            }
        }
        FK_CHECK(checkBody(panel, {true, true}).empty());
        const bool inconclusive = intrudes || trial == Trial::Gap || trial == Trial::Changed;
        std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&panel, face}};
        for (int order = 0; order < 2; ++order, std::reverse(targets.begin(), targets.end())) {
            const auto proof = [&](const Surface &image) {
                return detail::projectedMappingResidualBound(source, source.faces().front(), targets,
                    options, Frame3(), image, domain, domain, budget);
            };
            const auto bound = proof(flat);
            if (inconclusive) {
                FK_CHECK(bound.status == Status::Unsupported);
            } else {
                FK_CHECK(bound.status == Status::Certified && std::isfinite(bound.upperBound)
                         && bound.upperBound >= 0. && bound.upperBound <= budget);
                FK_CHECK(proof(displaced).status == Status::Failed);
            }
            if (!inconclusive || intrudes)
                checkPublicPerforatedWrap(source, targets, budget, intrudes, {.25, .25, 0.});
        }
    }
}

FK_TEST(MappingGlobalTrimClearanceInsideRoundedComparison) {
    using Status = detail::SurfaceMappingBoundStatus;
    constexpr Interval domain{-1., 1.};
    const Frame3 frame({0., -1., 0.}, {0., 0., 1.}, {1., 0., 0.});
    const auto source = makePlaneSheet(frame, 1.);
    const auto sourceFace = source.faces().front();
    const auto panelSurface = [](std::array<double, 3> xs, double lo, double hi) {
        std::vector<Vec3> poles;
        for (double x : xs) for (double y : {-3., 1.}) poles.emplace_back(x, y, 0.);
        return std::make_shared<BSplineSurface>(2, 1,
            std::vector<double>{lo, lo, lo, hi, hi, hi}, std::vector<double>{-3., -3., 1., 1.}, 3, 2, poles);
    };
    const auto left = rectangularSplinePatch(panelSurface({-2., -1., 0.}, -2., 0.));
    const auto carrier = panelSurface({0., 1.25, 2.}, 0., 2.);
    const std::vector<double> knots{-1., -1., -1., -1., 1., 1., 1., 1.};
    std::vector<Vec3> poles;
    for (double x : {-1., -1. / 3., 1. / 3., 1.})
        for (double y : {-1., -1. / 3., 1. / 3., 1.}) poles.emplace_back(x, y - 1., 0.);
    const BSplineSurface flat(3, 3, knots, knots, 4, 4, poles);
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    for (auto &pole : poles) pole += Vec3(0., 0., 4. * budget);
    const BSplineSurface displaced(3, 3, knots, knots, 4, 4, poles);
    const std::vector<double> trimKnots{0., 0., 0., 0., 1., 1., 1., 1.};
    const auto segment = [](Vec2 a, Vec2 b) { return std::array<Vec2, 3>{a, .5 * (a + b), b}; };

    for (bool intrudes : {false, true}) {
        constexpr double u0 = 3. / 16., u1 = 12. / 16., width = u1 - u0;
        constexpr double k = 32768.;
        constexpr double quadratic = 2. * k * k + 2. * k + 1.;
        constexpr double linear = -4. * k * k;
        const double constant = 2. * k * k - 2. * k + 1. - (intrudes ? 1. : 0.);
        // Degree elevation of 3 * 2^-40 * (quadratic*t² + linear*t + constant).
        // Without the intrusion, 4*quadratic*constant - linear² = 4
        // exactly, less than one ULP of the compared products.
        const std::array<double, 4> heights{3. * constant, 3. * constant + linear,
            3. * constant + 2. * linear + quadratic, 3. * (constant + linear + quadratic)};
        std::vector<Vec2> uv;
        std::vector<Vec3> xyz;
        for (int i = 0; i < 4; ++i) {
            const double u = u0 + width * i / 3., v = 0x1p-40 * heights[i];
            const double squared = u0 * u0 + 2. * u0 * width * i / 3.
                                 + width * width * (i * (i - 1)) / 6.;
            uv.emplace_back(u, v);
            xyz.emplace_back(1.25 * u - squared / 8., v, 0.);
        }

        const Vec2 a = uv.front(), b = uv.back(), c(b.x(), .25), d(a.x(), .25);
        auto panel = panelWithObliqueHole(carrier, {segment(a, b), segment(b, c), segment(c, d), segment(d, a)},
                                         false, false);
        const auto face = panel.faces().front();
        bool replaced = false;
        for (FinId id : panel.loopFins(panel.face(face).loops.back())) {
            auto &fin = panel.fin(id);
            if (distance(fin.pcurve->point(0.), a) != 0.) continue;
            fin.pcurve = std::make_shared<BSplineCurve<2>>(3, trimKnots, uv);
            panel.edge(fin.edge).curve = std::make_shared<BSplineCurve<3>>(3, trimKnots, xyz);
            replaced = true;
        }
        FK_CHECK(replaced);
        FK_CHECK(checkBody(panel, {true, true}).empty());
        std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&panel, face}};
        for (int order = 0; order < 2; ++order, std::reverse(targets.begin(), targets.end())) {
            const auto proof = [&](const Surface &image) {
                return detail::projectedMappingResidualBound(source, sourceFace, targets,
                    options, Frame3(), image, domain, domain, budget);
            };
            const auto result = proof(flat);
            if (intrudes) {
                FK_CHECK(result.status == Status::Unsupported);
            } else {
                FK_CHECK(result.status == Status::Certified && std::isfinite(result.upperBound)
                         && result.upperBound >= 0. && result.upperBound <= budget);
                FK_CHECK(proof(displaced).status == Status::Failed);
            }
        }
    }
}

FK_TEST(MappingGlobalStrictSubspanHoleTrim) {
    using Status = detail::SurfaceMappingBoundStatus;
    constexpr Interval domain{-1., 1.};
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    std::vector<Vec3> poles;
    for (double x : {0., 1.25, 2.}) for (double y : {-2., 2.}) poles.emplace_back(x, y, 0.);
    const auto carrier = std::make_shared<BSplineSurface>(2, 1,
        std::vector<double>{0., 0., 0., 2., 2., 2.}, std::vector<double>{-2., -2., 2., 2.}, 3, 2, poles);
    const std::vector<double> knots{-1., -1., -1., -1., 1., 1., 1., 1.};
    poles.clear();
    for (double x : {-1., -1. / 3., 1. / 3., 1.})
        for (double y : {-1., -1. / 3., 1. / 3., 1.}) poles.emplace_back(x, y, 0.);
    const BSplineSurface flat(3, 3, knots, knots, 4, 4, poles);
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    for (auto &pole : poles) pole += Vec3(0., 0., 4. * budget);
    const BSplineSurface displaced(3, 3, knots, knots, 4, 4, poles);
    const auto segment = [](Vec2 a, Vec2 b) { return std::array<Vec2, 3>{a, .5 * (a + b), b}; };

    struct Trial {
        Interval range;
        int multiplicity;
        bool below;
        double offset;
        bool rational = false;
        bool exactRestriction = true;
    };
    const std::array<Trial, 9> trials{{
        {{.125, .875}, 0, false, 0.},
        {{.125, .875}, 1, false, 0.},
        {{0., .5}, 1, false, 0.},
        {{.125, .875}, 4, true, 0.},
        {{.375, .625}, 1, false, -0x1p-13},
        {{.125, .875}, 2, false, -0x1p-13},
        {{.25, .75}, 0, false, 0., true},
        {{.25, .75}, 0, true, 0., true},
        // U(.875)=11/12 is not an exact Cartesian endpoint in binary64.
        {{.125, .875}, 0, false, 0., true, false}}};
    for (const auto &[active, multiplicity, below, offset, rational, exactRestriction] : trials) {
        const double side = below ? -1. : 1.;
        constexpr double u0 = .1875, u1 = .9375, width = u1 - u0;
        CurvePtr<2> trim;
        CurvePtr<3> edge;
        if (rational) {
            // At .25 and .75 the native weight is 2 and 4 respectively.
            // X(U)=1.25U-U²/8 lifts the rational linear pcurve to degree two.
            std::vector<Vec2> uv{{u0, side}, {u1, side}};
            std::vector<Vec3> xyz{obliqueHoleCarrierPoint(uv[0]),
                {1.25 * .5 * (u0 + u1) - u0 * u1 / 8., side, 0.}, obliqueHoleCarrierPoint(uv[1])};
            std::vector<double> weights{1., 5.}, liftedWeights{1., 5., 25.};
            if (below) {
                std::reverse(uv.begin(), uv.end());
                std::reverse(xyz.begin(), xyz.end());
                std::reverse(weights.begin(), weights.end());
                std::reverse(liftedWeights.begin(), liftedWeights.end());
            }
            trim = std::make_shared<BSplineCurve<2>>(1, std::vector<double>{0., 0., 1., 1.}, uv, weights);
            edge = std::make_shared<BSplineCurve<3>>(2, std::vector<double>{0., 0., 0., 1., 1., 1.}, xyz, liftedWeights);
        } else {
            // (12t²-12t+2)² has two interior minima. For the shorter
            // range both excluded ends penetrate while the used trim stays out.
            const std::array<double, 5> heights{4., -8., 12., -8., 4.};
            std::vector<Vec2> uv;
            std::vector<Vec3> xyz;
            for (int i = 0; i <= 4; ++i) {
                const double u = u0 + width * i / 4.;
                const double v = side * (1. + offset + heights[i] * 0x1p-10);
                const double uSquared = u0 * u0 + 2. * u0 * width * i / 4.
                                      + (width * width / 12.) * (i * (i - 1));
                uv.emplace_back(u, v);
                xyz.emplace_back(1.25 * u - uSquared / 8., v, 0.);
            }
            if (below) {
                std::reverse(uv.begin(), uv.end());
                std::reverse(xyz.begin(), xyz.end());
            }
            const std::vector<double> trimKnots{0., 0., 0., 0., 0., 1., 1., 1., 1., 1.};
            const BSplineCurve<2> quartic(4, trimKnots, uv);
            trim = std::make_shared<BSplineCurve<2>>(multiplicity ? quartic.insertKnot(.5, multiplicity) : quartic);
            edge = std::make_shared<BSplineCurve<3>>(4, trimKnots, xyz);
        }
        const Vec2 a = trim->point(active.lo), b = trim->point(active.hi);
        const Vec2 c(b.x(), side * 1.25), d(a.x(), side * 1.25);
        auto panel = panelWithObliqueHole(carrier, {segment(a, b), segment(b, c), segment(c, d), segment(d, a)},
                                          false, false);
        const auto face = panel.faces().front();
        bool replaced = false;
        for (FinId id : panel.loopFins(panel.face(face).loops.back())) {
            auto &fin = panel.fin(id);
            if (distance(fin.pcurve->point(0.), a) != 0.) continue;
            FK_CHECK(!fin.sense);
            fin.pcurve = trim;
            panel.edge(fin.edge).curve = edge;
            panel.edge(fin.edge).range = active;
            replaced = true;
        }
        FK_CHECK(replaced);
        FK_CHECK(checkBody(panel, {true, true}).empty());
        const bool penetrates = offset < 0. && active.lo < .25;
        if (offset < 0.) {
            const double tangent = (3. - std::sqrt(3.))/6.;
            FK_CHECK(trim->point(tangent).y() < 1.);
            if (!penetrates) FK_CHECK(tangent < active.lo && trim->point(active.lo).y() > 1.);
        }

        std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&panel, face}};
        for (int order = 0; order < 2; ++order, std::reverse(targets.begin(), targets.end())) {
            const auto proof = [&](const Body &footprint, const Surface &image) {
                return detail::projectedMappingResidualBound(footprint, footprint.faces().front(), targets,
                    options, Frame3(), image, domain, domain, budget);
            };
            const auto bound = proof(source, flat);
            if (penetrates || !exactRestriction) {
                FK_CHECK(bound.status == Status::Unsupported);
            } else {
                FK_CHECK(bound.status == Status::Certified && std::isfinite(bound.upperBound)
                         && bound.upperBound >= 0. && bound.upperBound <= budget);
                FK_CHECK(proof(source, displaced).status == Status::Failed);
            }
            if (!penetrates && exactRestriction && offset == 0.) {
                const double ulp = std::nextafter(1., 2.) - 1.;
                const auto shifted = makePlaneSheet(Frame3({0., side * ulp, 0.}, {0., 0., 1.}, {1., 0., 0.}), 1.);
                FK_CHECK(proof(shifted, flat).status == Status::Unsupported);
            }
            if (offset >= 0.) checkPublicPerforatedWrap(source, targets, budget, false, {.25, .25, 0.});
        }
    }
}

// The two cubic sides can either leave their shared vertex immediately
// or trace the same segment through their first knot and then separate.
FK_TEST(MappingGlobalHoleWithCoincidentFirstCubicSpans) {
    using Status = detail::SurfaceMappingBoundStatus;
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    std::vector<Vec3> poles;
    for (double x : {0., 1.25, 2.}) for (double y : {-2., 2.}) poles.emplace_back(x, y, 0.);
    const auto carrier = std::make_shared<BSplineSurface>(2, 1, std::vector<double>{0., 0., 0., 2., 2., 2.},
        std::vector<double>{-2., -2., 2., 2.}, 3, 2, poles);
    const Vec2 a(.25, 1.375), b(1., 1.25), c(1., 1.5);
    const auto segment = [](Vec2 p, Vec2 q) { return std::array<Vec2, 3>{p, .5 * (p + q), q}; };
    const std::vector<double> knots{0., 0., 0., 0., .5, 1., 1., 1., 1.};
    const std::vector<double> cubicKnots{-1., -1., -1., -1., 1., 1., 1., 1.};
    poles.clear();
    for (double x : {-1., -1./3., 1./3., 1.}) for (double y : {-1., -1./3., 1./3., 1.})
        poles.emplace_back(x, y, 0.);
    const BSplineSurface image(3, 3, cubicKnots, cubicKnots, 4, 4, poles);
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    for (bool shared : {false, true}) {
        auto target = panelWithObliqueHole(carrier, {segment(a, b), segment(b, c), segment(c, a)}, false, false);
        const auto face = target.faces().front();
        std::array<Vec2, 2> midpoints;
        int replaced = 0;
        for (FinId id : target.loopFins(target.face(face).loops.back())) {
            auto &fin = target.fin(id);
            const bool reverse = distance(fin.pcurve->point(1.), a) == 0.;
            if (!reverse && distance(fin.pcurve->point(0.), a) != 0.) continue;
            const double rise = (reverse ? c : b).y() - a.y();
            std::vector<Vec2> uv;
            std::vector<Vec3> xyz;
            for (int i = 0; i < 5; ++i) {
                const double t0 = knots[i + 1], t1 = knots[i + 2], t2 = knots[i + 3];
                const double t = (t0 + t1 + t2) / 3.;
                const double u = a.x() + .75 * t;
                const double v = a.y() + rise * (shared ? (i == 4 ? 1. : 0.) : t);
                // The degree-three polar form of X(U)=5U/4-U²/8 reproduces the physical edge.
                const double u0 = a.x() + .75 * t0, u1 = a.x() + .75 * t1, u2 = a.x() + .75 * t2;
                uv.emplace_back(u, v);
                xyz.emplace_back(1.25 * u - (u0 * u1 + u0 * u2 + u1 * u2) / 24., v, 0.);
            }
            if (reverse) { std::reverse(uv.begin(), uv.end()); std::reverse(xyz.begin(), xyz.end()); }
            fin.pcurve = std::make_shared<BSplineCurve<2>>(3, knots, uv);
            target.edge(fin.edge).curve = std::make_shared<BSplineCurve<3>>(3, knots, xyz);
            const double parameter = reverse ? .75 : .25;
            const auto point = fin.pcurve->point(parameter);
            FK_CHECK(distance(carrier->point(point.x(), point.y()), target.edge(fin.edge).curve->point(parameter)) < 1e-14);
            midpoints[reverse ? 1 : 0] = point;
            ++replaced;
        }
        FK_CHECK(replaced == 2);
        FK_CHECK((distance(midpoints[0], midpoints[1]) < 1e-14) == shared);
        std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&target, face}};
        for (int order = 0; order < 2; ++order, std::reverse(targets.begin(), targets.end())) {
            const auto bound = detail::projectedMappingResidualBound(source, source.faces().front(), targets,
                options, Frame3(), image, {-1., 1.}, {-1., 1.}, budget);
            FK_CHECK(bound.status == (shared ? Status::Unsupported : Status::Certified));
            if (!shared) checkPublicPerforatedWrap(source, targets, budget, false, {.5, .5, 0.});
        }
    }
}

FK_TEST(MappingGlobalDiagonalClearanceAroundSourceCorners) {
    using Status = detail::SurfaceMappingBoundStatus;
    constexpr Interval domain{-1., 1.};
    constexpr double tangentOffset = -1. / 512.;
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    std::vector<Vec3> supportPoles;
    for (double x : {0., 1.25, 2.}) for (double y : {-2., 2.}) supportPoles.emplace_back(x, y, 0.);
    const auto carrier = std::make_shared<BSplineSurface>(2, 1,
        std::vector<double>{0., 0., 0., 2., 2., 2.}, std::vector<double>{-2., -2., 2., 2.}, 3, 2, supportPoles);
    const auto edge = [](const Vec2 &a, const Vec2 &b) { return std::array<Vec2, 3>{a, .5 * (a + b), b}; };
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const std::vector<double> knots{-1., -1., -1., -1., 1., 1., 1., 1.};

    struct Trial {
        std::array<Vec2, 3> vertices;
        Vec2 holeInterior;
        Vec2 sourceCorner;
        Vec2 separatingNormal;
        bool hasGap = false;
        bool touches = false;
        bool rational = false;
        std::optional<double> middleY{};
    };
    const std::array<Trial, 8> trials{{
        // The UV window overlaps both footprint axes. U+V >= 2.25 on the
        // triangle, while X >= U and X+Y <= 2 for the source.
        {{{{.75, 1.5}, {1.5, .75}, {1.5, 1.5}}}, {1.375, 1.375}, {1., 1.}, {1., 1.}},
        // A reflected and steeper separation uses X-2Y at the bottom corner.
        {{{{.5, -1.3125}, {1.8125, -1.3125}, {1.8125, -.75}}}, {1.5, -1.125}, {1., -1.}, {1., -2.}},
        // Translating the first triangle by (-3/8,-3/8) removes material.
        {{{{.375, 1.125}, {1.125, .375}, {1.125, 1.125}}}, {.8125, .8125}, {1., 1.}, {1., 1.}, true},
        {{{{.75, 1.5}, {1.5, .75}, {1.5, 1.5}}}, {1.375, 1.375}, {1., 1.}, {1., 1.}, false, false, true},
        // X(.875)=1-1/512. Only the first hole vertex touches the source.
        // The concave function X(U)+V attains its minimum there.
        // The other two vertices have strictly greater X+Y.
        {{{{.875, 1.}, {1.375, .75}, {.75, 1.5}}}, {1., 1.125}, {1. + tangentOffset, 1.}, {1., 1.}, false, true},
        {{{{.875, 1.}, {1.375, .75}, {.75, 1.5}}}, {1., 1.125}, {1. + tangentOffset, 1.}, {1., 1.}, false, true, true, {}},
        // An oblique curved side outside the source.
        {{{{.75, 1.5}, {1.5, .75}, {1.5, 1.5}}}, {1.375, 1.375}, {1., 1.}, {1., 1.}, false, false, false, 1.25},
        // Identical vertices, but the oblique curve now cuts into the source.
        {{{{.75, 1.5}, {1.5, .75}, {1.5, 1.5}}}, {.84375, .975}, {1., 1.}, {1., 1.}, true, false, false, -1.}}};

    for (const auto &trial : trials) {
        const double sourceOffset = trial.touches ? tangentOffset : 0.;
        const Frame3 sourceFrame({sourceOffset, 0., 0.}, {0., 0., 1.}, {1., 0., 0.});
        const auto source = makePlaneSheet(sourceFrame, 1.);
        const auto sourceFace = source.faces().front();
        const auto &[a, b, c] = trial.vertices;
        auto firstSide = edge(a, b);
        if (trial.middleY) firstSide[1][1] = *trial.middleY;
        const auto right = panelWithObliqueHole(carrier, {firstSide, edge(b, c), edge(c, a)}, trial.rational, false);
        const auto face = right.faces().front();
        FK_CHECK(checkBody(right, {true, true}).empty());
        const FaceParameterClassifier targetClassifier(right, face, 1e-8);
        const FaceParameterClassifier sourceClassifier(source, sourceFace, 1e-8);
        FK_CHECK(targetClassifier.classify(trial.holeInterior) == PointLocation::Outside);
        const auto witness = obliqueHoleCarrierPoint(trial.holeInterior);
        const auto sourceUV = sourceFrame.toLocal(witness);
        FK_CHECK(sourceClassifier.classify({sourceUV.x(), sourceUV.y()})
                 == (trial.hasGap ? PointLocation::Inside : PointLocation::Outside));

        // In all cases the target UV envelope overlaps each projected
        // footprint axis, even though the first two holes are disjoint.
        double minX = 2., minY = 2., maxY = -2.;
        for (const auto &vertex : trial.vertices) {
            minX = std::min(minX, obliqueHoleCarrierPoint(vertex).x());
            minY = std::min(minY, vertex.y());
            maxY = std::max(maxY, vertex.y());
        }
        FK_CHECK(minX < trial.sourceCorner.x() && minY < 1. && maxY > -1.);
        if (trial.separatingNormal.y() == -2.) {
            const auto low = obliqueHoleCarrierPoint(a);
            FK_CHECK(low.x() - low.y() < 2.);
        }
        if (trial.touches) {
            const auto contact = obliqueHoleCarrierPoint(a);
            const auto uv = sourceFrame.toLocal(contact);
            FK_CHECK(contact.x() == trial.sourceCorner.x() && contact.y() == trial.sourceCorner.y());
            FK_CHECK(sourceClassifier.classify({uv.x(), uv.y()}) == PointLocation::Boundary);
            FK_CHECK(targetClassifier.classify(a) == PointLocation::Boundary);
            for (const auto &vertex : {b, c}) {
                const auto point = obliqueHoleCarrierPoint(vertex);
                FK_CHECK(dot(Vec2(point.x(), point.y()), trial.separatingNormal)
                         > dot(trial.sourceCorner, trial.separatingNormal));
            }
        } else if (!trial.hasGap) {
            const auto maxSource = dot(trial.sourceCorner, trial.separatingNormal);
            for (const auto &vertex : trial.vertices) FK_CHECK(dot(vertex, trial.separatingNormal) > maxSource);
        }

        std::vector<Vec3> flatPoles;
        for (double x : {-1., -1. / 3., 1. / 3., 1.})
            for (double y : {-1., -1. / 3., 1. / 3., 1.}) flatPoles.emplace_back(x + sourceOffset, y, 0.);
        const BSplineSurface image(3, 3, knots, knots, 4, 4, flatPoles);
        for (auto &pole : flatPoles) pole += Vec3(0., 0., 4. * budget);
        const BSplineSurface displaced(3, 3, knots, knots, 4, 4, flatPoles);

        std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, face}};
        for (int order = 0; order < 2; ++order, std::reverse(targets.begin(), targets.end())) {
            const auto proof = [&](const Surface &fit) {
                return detail::projectedMappingResidualBound(source, sourceFace, targets,
                    options, Frame3(), fit, domain, domain, budget);
            };
            const auto bound = proof(image);
            if (trial.hasGap) {
                FK_CHECK(bound.status == Status::Unsupported);
            } else {
                FK_CHECK(bound.status == Status::Certified && std::isfinite(bound.upperBound)
                         && bound.upperBound >= 0. && bound.upperBound <= budget);
                FK_CHECK(proof(displaced).status == Status::Failed);
                if (trial.touches) {
                    // The oblique trim leaves the top edge into the source
                    // quadrant arbitrarily close to the vertex when max X
                    // moves inward by one representable value.
                    const double extendedX = std::nextafter(trial.sourceCorner.x(), 2.);
                    const auto extended = makePlaneSheet(Frame3({extendedX - 1., 0., 0.},
                        {0., 0., 1.}, {1., 0., 0.}), 1.);
                    FK_CHECK(detail::projectedMappingResidualBound(extended, extended.faces().front(),
                        targets, options, Frame3(), image, domain, domain, budget).status == Status::Unsupported);
                }
            }
            checkPublicPerforatedWrap(source, targets, budget, trial.hasGap,
                                      {.75 + sourceOffset, .75, 0.}, sourceFrame);
        }
    }
}

namespace {
Body panelWithRationalCarrierCornerHole(const SurfacePtr &surface,
                                       const std::array<Vec2, 3> &vertices, bool curved,
                                       double n1 = 1., double n2 = 3., double w2 = 1., double shear = 0.) {
    const auto u = surface->uDomain(), v = surface->vDomain();
    std::vector<Vec3> points{surface->point(u.lo, v.lo), surface->point(u.hi, v.lo),
                             surface->point(u.hi, v.hi), surface->point(u.lo, v.hi)};
    for (const auto &uv : vertices) points.push_back(surface->point(uv.x(), uv.y()));
    std::vector<Body::BuildEdge> edges{
        {0, 1, surface->vIso(v.lo), u, 0.}, {1, 2, surface->uIso(u.hi), v, 0.},
        {3, 2, surface->vIso(v.hi), u, 0.}, {0, 3, surface->uIso(u.lo), v, 0.}};
    Body::BuildFace face;
    face.surface = surface;
    face.loops = {{{0, true, std::make_shared<Line<2>>(Vec2(0., v.lo), Vec2(1., 0.)), 0.},
                   {1, true, std::make_shared<Line<2>>(Vec2(u.hi, 0.), Vec2(0., 1.)), 0.},
                   {2, false, std::make_shared<Line<2>>(Vec2(0., v.hi), Vec2(1., 0.)), 0.},
                   {3, false, std::make_shared<Line<2>>(Vec2(u.lo, 0.), Vec2(0., 1.)), 0.}}};
    std::vector<Body::BuildFin> hole;
    const int vertexCount = int(vertices.size());
    for (int i = 0; i < vertexCount; ++i) {
        const int j = (i + 1) % vertexCount;
        const Vec2 a = vertices[i], b = vertices[j];
        const double t0 = a.x() / 2., t1 = b.x() / 2.;
        // X=N/W + shear*(V-1), with N=n1*t+n2*t², W=1+w2*t²
        // and t=U/2. U varies linearly along each side.
        const std::array<double, 3> w{1. + w2 * t0 * t0, 1. + w2 * t0 * t1, 1. + w2 * t1 * t1};
        const std::array<double, 3> n{n1 * t0 + n2 * t0 * t0,
                                      .5 * n1 * (t0 + t1) + n2 * t0 * t1,
                                      n1 * t1 + n2 * t1 * t1};
        const auto elevate = [](const auto &p) {
            return std::vector<double>{12. * p[0], 6. * (p[0] + p[1]),
                2. * (p[0] + 4. * p[1] + p[2]), 6. * (p[1] + p[2]), 12. * p[2]};
        };
        Vec2 middle = .5 * (a + b);
        const bool bendSide = curved && i == 0;
        if (bendSide) middle[1] += 1. / 32.;
        const auto weights = elevate(w);
        const auto nx = elevate(n);
        // Multiply quadratic V by W. Scale all three homogeneous
        // coefficients by twelve to keep the construction dyadic.
        const double y0 = a.y(), ym = middle.y(), y1 = b.y();
        const std::array<double, 5> ny{
            12. * y0 * w[0], 6. * (y0 * w[1] + ym * w[0]),
            2. * (y0 * w[2] + 4. * ym * w[1] + y1 * w[0]),
            6. * (ym * w[2] + y1 * w[1]), 12. * y1 * w[2]};
        std::vector<Vec3> poles;
        for (std::size_t k = 0; k < weights.size(); ++k)
            poles.emplace_back((nx[k] + shear * (ny[k] - weights[k])) / weights[k], ny[k] / weights[k], 0.);
        poles.front() = points[4 + i];
        poles.back() = points[4 + j];
        const auto curve = std::make_shared<BSplineCurve<3>>(4,
            std::vector<double>{0., 0., 0., 0., 0., 1., 1., 1., 1., 1.}, poles, weights);
        const auto pcurve = bendSide
            ? std::make_shared<BSplineCurve<2>>(2, std::vector<double>{0., 0., 0., 1., 1., 1.},
                  std::vector<Vec2>{a, middle, b})
            : std::make_shared<BSplineCurve<2>>(1, std::vector<double>{0., 0., 1., 1.},
                  std::vector<Vec2>{a, b});
        for (double p : {.125, .25, .5, .75, .875}) {
            const auto uv = pcurve->point(p);
            FK_CHECK(distance(surface->point(uv.x(), uv.y()), curve->point(p)) < 1e-14);
        }
        edges.push_back({4 + i, 4 + j, curve, {0., 1.}, 0.});
        hole.push_back({4 + i, false, pcurve, 0.});
    }
    std::reverse(hole.begin(), hole.end());
    face.loops.push_back(std::move(hole));
    return Body::buildSheet(points, edges, {face});
}
}

namespace {
enum class RationalCornerUSplit { None, SimpleNode, DoubleNode, SimpleInterior };

struct RationalCornerTrial {
    double shiftV;
    double weightScale = 1.;
    bool curved = false;
    std::optional<double> knotV{};
    int degreeV = 1;
};

void checkRationalObliqueHoleAroundSourceCorner(RationalCornerUSplit split,
                                               const std::vector<RationalCornerTrial> &trials) {
    using Status = detail::SurfaceMappingBoundStatus;
    constexpr Interval domain{-1., 1.};
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto sourceFace = source.faces().front();
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const std::vector<double> knots{-1., -1., -1., -1., 1., 1., 1., 1.};
    std::vector<Vec3> flatPoles;
    for (double x : {-1., -1. / 3., 1. / 3., 1.})
        for (double y : {-1., -1. / 3., 1. / 3., 1.}) flatPoles.emplace_back(x, y, 0.);
    const BSplineSurface image(3, 3, knots, knots, 4, 4, flatPoles);
    for (auto &pole : flatPoles) pole += Vec3(0., 0., 4. * budget);
    const BSplineSurface displaced(3, 3, knots, knots, 4, 4, flatPoles);

    std::vector<double> x{0., .5, 2.}, weightsU{1., 1., 2.};
    std::vector<double> uKnots{0., 0., 0., 2., 2., 2.};
    const bool interiorAnchor = split == RationalCornerUSplit::SimpleInterior;
    if (interiorAnchor) {
        // Insert U=5/4 into X=(3t/2+3t²)/(1+2t²), t=U/2.
        // Every projected pole and homogeneous weight is exactly dyadic.
        x = {0., 15. / 32., 11. / 8., 3. / 2.};
        weightsU = {1., 1., 9. / 4., 3.};
        uKnots.insert(uKnots.begin() + 3, 5. / 4.);
    } else if (split != RationalCornerUSplit::None) {
        // Insert U=1 once or twice into X=(t+3t²)/(1+t²).
        x = {0., .25, 1.5, 2.};
        weightsU = {1., 1., 1.5, 2.};
        uKnots.insert(uKnots.begin() + 3, 1.);
        if (split == RationalCornerUSplit::DoubleNode) {
            x.insert(x.begin() + 2, 1.);
            weightsU.insert(weightsU.begin() + 2, 1.25);
            uKnots.insert(uKnots.begin() + 3, 1.);
        }
    }
    for (const auto &trial : trials) {
        std::vector<double> vKnots(trial.degreeV + 1, -2.);
        if (trial.knotV) vKnots.push_back(*trial.knotV);
        vKnots.insert(vKnots.end(), trial.degreeV + 1, 2.);
        // Greville ordinates reproduce the identity V exactly in either
        // degree, independently of the rational basis in U.
        std::vector<double> y;
        for (std::size_t j = 0; j + trial.degreeV + 1 < vKnots.size(); ++j) {
            double sum = 0.;
            for (int k = 1; k <= trial.degreeV; ++k) sum += vKnots[j + k];
            y.push_back(sum / trial.degreeV);
        }
        std::vector<Vec3> supportPoles;
        std::vector<double> supportWeights;
        for (std::size_t i = 0; i < x.size(); ++i) for (double v : y) {
            supportPoles.emplace_back(x[i], v, 0.);
            supportWeights.push_back(weightsU[i] * trial.weightScale);
        }
        const auto carrier = std::make_shared<BSplineSurface>(2, trial.degreeV,
            uKnots, vKnots, int(x.size()), int(y.size()), supportPoles, supportWeights);
        FK_CHECK(carrier->isRational() && carrier->weight(0, 0) != carrier->weight(2, 0));

        // For the unshifted hole, X-1=(U-1) times (1+t)/(1+t²)
        // or (1+t/2)/(1+2t²). Both factors are strictly between 2/3 and 2
        // for 3/8 <= t <= 11/16. For the second factor, the lower bound
        // follows from positivity of the concave 1+3t/2-4t² at the ends.
        // The sides at A=(1,1) have slopes -2/3 and -2, so X+Y > 2
        // in the open hole for both charts.
        // Raising the first side's middle V increases Y.
        const Vec2 a(1., 1. + trial.shiftV), b(1.375, .75 + trial.shiftV),
                   c(.75, 1.5 + trial.shiftV);
        const auto right = panelWithRationalCarrierCornerHole(carrier, {a, b, c}, trial.curved,
            interiorAnchor ? 1.5 : 1., 3., interiorAnchor ? 2. : 1.);
        const auto face = right.faces().front();
        FK_CHECK(checkBody(right, {true, true}).empty());
        FK_CHECK(carrier->point(c.x(), c.y()).x() < 1. && carrier->point(b.x(), b.y()).y() < 1.);
        const auto contact = carrier->point(a.x(), a.y());
        FK_CHECK(distance(contact, Vec3(1., 1. + trial.shiftV, 0.)) <= 1e-15);
        const FaceParameterClassifier targetClassifier(right, face, 1e-8);
        const FaceParameterClassifier sourceClassifier(source, sourceFace, 1e-8);
        FK_CHECK(targetClassifier.classify(a) == PointLocation::Boundary);
        FK_CHECK(sourceClassifier.classify({contact.x(), contact.y()})
                  == (trial.shiftV > 0. ? PointLocation::Outside : PointLocation::Boundary));
        const bool hasGap = trial.shiftV < 0.;
        const Vec2 insideHole(1. - 1. / 256., 1. + 3. / 256. + trial.shiftV);
        FK_CHECK(targetClassifier.classify(insideHole) == PointLocation::Outside);
        const auto witness = carrier->point(insideHole.x(), insideHole.y());
        FK_CHECK(sourceClassifier.classify({witness.x(), witness.y()})
                  == (hasGap ? PointLocation::Inside : PointLocation::Outside));
        std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, face}};
        for (int order = 0; order < 2; ++order, std::reverse(targets.begin(), targets.end())) {
            const auto proof = [&](const Surface &fit) {
                return detail::projectedMappingResidualBound(source, sourceFace, targets,
                    options, Frame3(), fit, domain, domain, budget);
            };
            const auto bound = proof(image);
            if (hasGap) {
                FK_CHECK(bound.status == Status::Unsupported);
            } else {
                FK_CHECK(bound.status == Status::Certified && std::isfinite(bound.upperBound)
                         && bound.upperBound >= 0. && bound.upperBound <= budget);
                FK_CHECK(proof(displaced).status == Status::Failed);
                if (trial.shiftV == 0.) {
                    // A positive shift of one representable X value puts
                    // part of the open hole inside the source near A.
                    const double dx = std::nextafter(1., 2.) - 1.;
                    const auto extended = makePlaneSheet(
                        Frame3({dx, 0., 0.}, {0., 0., 1.}, {1., 0., 0.}), 1.);
                    FK_CHECK(detail::projectedMappingResidualBound(extended, extended.faces().front(), targets,
                        options, Frame3(), image, domain, domain, budget).status == Status::Unsupported);
                }
            }
            checkPublicPerforatedWrap(source, targets, budget, hasGap, {.75, .75, 0.});
        }
    }
}

}

FK_TEST(MappingGlobalRationalObliqueHoleAroundSourceCorner) {
    checkRationalObliqueHoleAroundSourceCorner(RationalCornerUSplit::None,
        {{0.}, {1. / 64.}, {-1. / 64.}, {0., 8.}, {0., 1., true},
         {0., 1., false, 1.}, {0., 1., false, .5}});
}

FK_TEST(MappingGlobalRationalObliqueHoleAtSimpleUNode) {
    checkRationalObliqueHoleAroundSourceCorner(RationalCornerUSplit::SimpleNode,
        {{0.}, {1. / 64.}, {-1. / 64.}});
}

FK_TEST(MappingGlobalRationalObliqueHoleAtDoubleUNode) {
    checkRationalObliqueHoleAroundSourceCorner(RationalCornerUSplit::DoubleNode,
        {{0.}, {0., 8., true, 1.}, {-1. / 64., 1., false, 1.}});
}

FK_TEST(MappingGlobalRationalObliqueHoleCrossingUNode) {
    checkRationalObliqueHoleAroundSourceCorner(RationalCornerUSplit::SimpleInterior,
        {{0.}, {1. / 64.}, {-1. / 64.}});
}

FK_TEST(MappingGlobalRationalObliqueHoleCrossingQuadraticVNodes) {
    checkRationalObliqueHoleAroundSourceCorner(RationalCornerUSplit::SimpleNode,
        {{0., 1., false, .5, 2}, {0., 8., true, 1., 2}, {-1. / 64., 1., false, 1., 2}});
}

FK_TEST(MappingGlobalRationalObliqueHoleVertexSeparationIsInsufficient) {
    using Status = detail::SurfaceMappingBoundStatus;
    constexpr Interval domain{-1., 1.};
    constexpr double shear = 1.375;
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto sourceFace = source.faces().front();
    const auto left = rationalGraphPanel(-2., .5, 0., false);
    std::vector<Vec3> supportPoles;
    for (double x : {0., .75, 4.})
        for (double y : {-1.0625, 1.25}) supportPoles.emplace_back(x + shear * (y - 1.), y, 0.);
    const auto carrier = std::make_shared<BSplineSurface>(2, 1,
        std::vector<double>{0., 0., 0., 2., 2., 2.}, std::vector<double>{-1.0625, -1.0625, 1.25, 1.25},
        3, 2, supportPoles, std::vector<double>{1., 1., 1., 1., .5, .5});

    std::vector<Vec3> flatPoles;
    for (double x : {-1., -1. / 3., 1. / 3., 1.})
        for (double y : {-1., -1. / 3., 1. / 3., 1.}) flatPoles.emplace_back(x, y, 0.);
    const std::vector<double> knots{-1., -1., -1., -1., 1., 1., 1., 1.};
    const BSplineSurface image(3, 3, knots, knots, 4, 4, flatPoles);
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());

    // All vertices satisfy X+Y >= 2. At A the derivative of N/W with
    // respect to U is 10/7. The shear and downward V slope on AB
    // make both X and Y decrease from the source corner.
    const Vec2 a(1., 1.), b(1.984375, -.1689453125), c(1.5, 1.125);
    const auto right = panelWithRationalCarrierCornerHole(carrier, {a, b, c}, false, 1.5, .5, -.5, shear);
    const auto face = right.faces().front();
    FK_CHECK(checkBody(right, {true, true}).empty());
    FK_CHECK(distance(carrier->point(a.x(), a.y()), Vec3(1., 1., 0.)) <= 1e-15);
    const FaceParameterClassifier targetClassifier(right, face, 1e-8);
    FK_CHECK(targetClassifier.classify(a) == PointLocation::Boundary);
    for (const auto &uv : {a, b, c}) {
        const auto point = carrier->point(uv.x(), uv.y());
        FK_CHECK(point.x() + point.y() >= 2.);
    }
    constexpr double alongAB = 1. / 16., alongAC = 1. / 65536.;
    const Vec2 insideHole = (1. - alongAB - alongAC) * a + alongAB * b + alongAC * c;
    const Vec3 witness = carrier->point(insideHole.x(), insideHole.y());
    const FaceParameterClassifier sourceClassifier(source, sourceFace, 1e-8);
    FK_CHECK(witness.x() > .5 && sourceClassifier.classify({witness.x(), witness.y()}) == PointLocation::Inside);
    FK_CHECK(targetClassifier.classify(insideHole) == PointLocation::Outside);

    const auto fullRight = rectangularSplinePatch(carrier);
    const std::vector<SurfaceTargetFace> fullTargets{{&left, left.faces().front()},
                                                    {&fullRight, fullRight.faces().front()}};
    const auto proof = [&](const std::vector<SurfaceTargetFace> &targets) {
        return detail::projectedMappingResidualBound(source, sourceFace, targets,
            options, Frame3(), image, domain, domain, budget);
    };
    FK_CHECK(proof(fullTargets).status == Status::Certified);
    std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, face}};
    for (int order = 0; order < 2; ++order, std::reverse(targets.begin(), targets.end())) {
        FK_CHECK(proof(targets).status == Status::Unsupported);
        checkPublicPerforatedWrap(source, targets, budget, true, witness);
    }
}

FK_TEST(MappingGlobalNonlinearRationalTargetWithHoles) {
    using Status = detail::SurfaceMappingBoundStatus;
    constexpr Interval domain{-1., 1.};
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto sourceFace = source.faces().front();
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    const auto right = rationalGraphPanel(0., 2., 0., true, .125);
    const auto carrier = right.face(right.faces().front()).surface;
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const std::vector<double> knots{-1., -1., -1., -1., 1., 1., 1., 1.};
    std::vector<Vec3> poles;
    for (double x : {-1., -1. / 3., 1. / 3., 1.})
        for (double y : {-1., -1. / 3., 1. / 3., 1.}) poles.emplace_back(x, y, 0.);
    const BSplineSurface flat(3, 3, knots, knots, 4, 4, poles);
    const double displacement = 4. * budget;
    for (auto &pole : poles) pole += Vec3(0., 0., displacement);
    const BSplineSurface displaced(3, 3, knots, knots, 4, 4, poles);
    const auto proof = [&](const std::vector<SurfaceTargetFace> &targets, const Surface &image) {
        return detail::projectedMappingResidualBound(source, sourceFace, targets, options,
            Frame3(), image, domain, domain, budget);
    };
    const auto complete = proof({{&left, left.faces().front()}, {&right, right.faces().front()}}, flat);
    FK_CHECK(complete.status == Status::Certified && complete.upperBound <= budget);

    constexpr RectangularTrim distant{{{1.5, 1.75}, {.125, .375}}};
    constexpr RectangularTrim justBeyondX{{{.9375, 1.125}, {-.375, -.125}}};
    constexpr RectangularTrim beyondY{{{.375, .625}, {1.125, 1.375}}};
    constexpr RectangularTrim interior{{{.375, .625}, {.125, .375}}};
    // For this rational chart, Y=v and X is strictly increasing in u, with
    // X(u) = u + .5 * (u/2) * (1-u/2) / (1+u). Check the facing sides
    // against the source rectangle independently of the residual code.
    const auto xAt = [](double u) { return u + .5 * (u / 2.) * (1. - u / 2.) / (1. + u); };
    FK_CHECK(xAt(distant[0].lo) > 1.);
    FK_CHECK(xAt(justBeyondX[0].lo) > 1. && xAt(justBeyondX[0].lo) < 1.01);
    FK_CHECK(beyondY[1].lo > 1. && xAt(beyondY[0].hi) < 1.);
    const double interiorX = xAt(.5);
    FK_CHECK_NEAR(carrier->point(.5, .25).x(), interiorX, 1e-14);
    FK_CHECK(FaceParameterClassifier(source, sourceFace, 1e-8).classify({interiorX, .25})
             == PointLocation::Inside);

    struct Trial {
        std::vector<RectangularTrim> holes;
        bool removesSourceMaterial;
        bool splinePCurves = false;
    };
    const std::array<Trial, 5> trials{{
        {{distant}, false}, {{distant, justBeyondX, beyondY}, false}, {{distant, interior}, true},
        {{distant}, false, true}, {{distant, interior}, true, true}}};
    for (const auto &[holes, removesSourceMaterial, splinePCurves] : trials) {
        const auto trimmed = perforatedRationalPanel(carrier, holes, splinePCurves);
        const auto trimmedFace = trimmed.faces().front();
        FK_CHECK(checkBody(trimmed, {true, true}).empty());
        FK_CHECK(trimmed.face(trimmedFace).loops.size() == holes.size() + 1);
        const FaceParameterClassifier classifier(trimmed, trimmedFace, 1e-8);
        for (const auto &hole : holes) {
            const Vec2 center(.5 * (hole[0].lo + hole[0].hi), .5 * (hole[1].lo + hole[1].hi));
            FK_CHECK(classifier.classify(center) == PointLocation::Outside);
        }
        std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&trimmed, trimmedFace}};
        for (int order = 0; order < 2; ++order, std::reverse(targets.begin(), targets.end())) {
            const auto bound = proof(targets, flat);
            if (removesSourceMaterial) {
                FK_CHECK(bound.status == Status::Unsupported);
            } else {
                FK_CHECK(bound.status == Status::Certified && std::isfinite(bound.upperBound)
                         && bound.upperBound >= 0. && bound.upperBound <= budget);
                FK_CHECK(proof(targets, displaced).status == Status::Failed);
            }

            checkPublicPerforatedWrap(source, targets, budget, removesSourceMaterial, {interiorX, .25, 0.});
        }
    }

    // Both positions put the hole's lower edge strictly inside a target knot
    // span. Only the second places open hole material inside the source.
    const FaceParameterClassifier sourceClassifier(source, sourceFace, 1e-8);
    for (double penetration : {0., 1. / 512.}) {
        const RectangularTrim trim{{{.375, .625}, {1. - penetration, 1.25}}};
        const auto panel = perforatedRationalPanel(carrier, {trim});
        const auto face = panel.faces().front();
        FK_CHECK(checkBody(panel, {true, true}).empty());
        const FaceParameterClassifier targetClassifier(panel, face, 1e-8);
        const double witnessV = 1. - .5 * penetration;
        const bool hasGap = penetration > 0.;
        FK_CHECK(targetClassifier.classify({.5, witnessV})
                 == (hasGap ? PointLocation::Outside : PointLocation::Boundary));
        FK_CHECK(sourceClassifier.classify({interiorX, witnessV})
                 == (hasGap ? PointLocation::Inside : PointLocation::Boundary));
        FK_CHECK(targetClassifier.classify({.5, 1.125}) == PointLocation::Outside);
        FK_CHECK(sourceClassifier.classify({interiorX, 1.125}) == PointLocation::Outside);
        std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&panel, face}};
        for (int order = 0; order < 2; ++order, std::reverse(targets.begin(), targets.end())) {
            const auto bound = proof(targets, flat);
            if (hasGap) {
                FK_CHECK(bound.status == Status::Unsupported);
            } else {
                FK_CHECK(bound.status == Status::Certified && std::isfinite(bound.upperBound)
                         && bound.upperBound >= 0. && bound.upperBound <= budget);
                FK_CHECK(proof(targets, displaced).status == Status::Failed);
            }
            checkPublicPerforatedWrap(source, targets, budget, hasGap, {interiorX, 1., 0.});
        }
    }
}

FK_TEST(MappingGlobalNonlinearRationalTargetHolesAcrossManySpans) {
    using Status = detail::SurfaceMappingBoundStatus;
    constexpr int spanCount = 16385;
    constexpr Interval domain{-1., 1.};
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());

    // One U span and 16385 V spans. X=U, but alternating weights make
    // Y fractional linear in every V span. At the integer knots Y=V.
    // Each remote hole occupies just one open V span.
    constexpr int firstV = 2 - spanCount;
    std::vector<double> v{firstV};
    for (int j = 0; j <= spanCount; ++j) v.push_back(firstV + j);
    v.push_back(2.);
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (double x : {0., 2.}) for (int j = 0; j <= spanCount; ++j) {
        poles.emplace_back(x, firstV + j, 0.);
        weights.push_back(j % 2 == 0 ? 1. : 1.125);
    }
    const auto carrier = std::make_shared<BSplineSurface>(1, 1,
        std::vector<double>{0., 0., 2., 2.}, v, 2, spanCount + 1, poles, weights);
    const auto full = rectangularSplinePatch(carrier);
    constexpr RectangularTrim firstHole{{{.25, .75}, {-100., -99.}}};
    constexpr RectangularTrim secondHole{{{.25, .75}, {-200., -199.}}};
    const auto perforated = perforatedRationalPanel(carrier, {firstHole, secondHole});
    FK_CHECK(carrier->isRational() && carrier->vPoleCount() - carrier->vDegree() == spanCount);
    FK_CHECK_NEAR(carrier->point(.5, -99.5).y(), -100. + 8. / 17., 1e-12);
    FK_CHECK_NEAR(carrier->point(.5, -100.).y(), -100., 1e-12);
    FK_CHECK_NEAR(carrier->point(.5, -199.).y(), -199., 1e-12);

    const std::vector<double> knots{-1., -1., -1., -1., 1., 1., 1., 1.};
    poles.clear();
    for (double x : {-1., -1. / 3., 1. / 3., 1.})
        for (double y : {-1., -1. / 3., 1. / 3., 1.}) poles.emplace_back(x, y, 0.);
    const BSplineSurface flat(3, 3, knots, knots, 4, 4, poles);
    for (auto &pole : poles) pole += Vec3(0., 0., 4. * budget);
    const BSplineSurface displaced(3, 3, knots, knots, 4, 4, poles);
    const auto proveImage = [&](const Body &right, const Surface &image, bool reverse) {
        std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()},
                                               {&right, right.faces().front()}};
        if (reverse) std::reverse(targets.begin(), targets.end());
        return detail::projectedMappingResidualBound(source, source.faces().front(), targets,
            options, Frame3(), image, domain, domain, budget);
    };
    const auto prove = [&](const Body &right) {
        return proveImage(right, flat, false);
    };
    const auto filled = prove(full);
    const auto trimmed = prove(perforated);
    FK_CHECK(filled.status == Status::Certified && filled.upperBound <= budget);
    FK_CHECK(trimmed.status == Status::Certified && trimmed.upperBound <= budget);

    // The full outside contour and both holes have five fins. Put the
    // collinear join at the cyclic seam and reverse it on the holes.
    const auto split = perforatedRationalPanel(carrier, {firstHole, secondHole}, true, true);
    const auto splitOuterOnly = perforatedRationalPanel(carrier, {}, true, true);
    for (const Body *variant : {&split, &splitOuterOnly}) {
        for (bool reverse : {false, true}) {
            const auto bound = proveImage(*variant, flat, reverse);
            FK_CHECK(bound.status == Status::Certified && bound.upperBound <= budget);
            FK_CHECK(proveImage(*variant, displaced, reverse).status == Status::Failed);
        }
    }

    auto broken = splitOuterOnly;
    const auto outer = broken.face(broken.faces().front()).loops.front();
    auto &fin = broken.fin(broken.loopFins(outer).front());
    const auto &line = static_cast<const Line<2> &>(*fin.pcurve);
    fin.pcurve = std::make_shared<Line<2>>(Vec2(line.origin().x(), std::nextafter(line.origin().y(), 0.)),
                                          line.direction());
    for (bool reverse : {false, true})
        FK_CHECK(proveImage(broken, flat, reverse).status == Status::Unsupported);

    // Y=1 at a carrier knot. Both incident rational spans have strictly
    // increasing Y: moving the hole one representable step inward removes
    // source material, even when a point classifier uses a larger tolerance.
    for (double bottom : {1., std::nextafter(1., 0.)}) {
        const RectangularTrim nearKnot{{{.25, .75}, {bottom, 1.5}}};
        const auto bound = prove(perforatedRationalPanel(carrier, {firstHole, nearKnot}));
        if (bottom == 1.) {
            FK_CHECK(bound.status == Status::Certified && bound.upperBound <= budget);
        } else {
            FK_CHECK(bound.status == Status::Unsupported);
        }
    }

    // A wide hole spans the entire active V partition. Its U bound
    // separates it even where the rational Y projection meets the source.
    for (double lowerU : {1.125, 1., std::nextafter(1., 0.)}) {
        const RectangularTrim wideHole{{{lowerU, 1.5}, {firstV + .5, 1.5}}};
        const auto panel = perforatedRationalPanel(carrier, {wideHole}, true);
        for (bool reverse : {false, true}) {
            const auto bound = proveImage(panel, flat, reverse);
            if (lowerU < 1.) {
                FK_CHECK(bound.status == Status::Unsupported);
            } else {
                FK_CHECK(bound.status == Status::Certified && bound.upperBound <= budget);
                FK_CHECK(proveImage(panel, displaced, reverse).status == Status::Failed);
            }
        }
    }
}

FK_TEST(MappingGlobalCoupledGraphsWithDistinctTransverseProjections) {
    const auto patch = [](double bottom, double top, double shear) {
        const std::vector<double> ku{-2., -2., 2., 2.}, kv{bottom, bottom, bottom, top, top, top};
        std::vector<Vec3> poles;
        for (double u : {-2., 2.}) for (int j = 0; j < 3; ++j) {
            const double a = kv[j + 1], b = kv[j + 2], v2 = a * b;
            poles.emplace_back(u + shear * v2, .5 * (a + b), v2 / 512.);
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(1, 2, ku, kv, 2, 3, poles));
    };
    const auto lower = patch(-2., 0., .125);
    const auto upper = patch(0., 2., -.1875);
    FK_CHECK(checkBody(lower, {true, true}).empty() && checkBody(upper, {true, true}).empty());
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto sourceFace = source.faces().front();
    const std::vector<SurfaceTargetFace> targets{{&lower, lower.faces().front()}, {&upper, upper.faces().front()}};
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    BodyHistory history;
    double deviation = -1.;
    const auto body = wrapBodyOnFaces(source, targets, options, &history, &deviation);
    FK_CHECK(body.isSheet() && body.faces().size() == 1 && checkBody(body, {true, true}).empty());
    checkFaceOrigins(source, body, history);
    const auto &image = *body.face(body.faces().front()).surface;
    const auto proof = detail::projectedMappingResidualBound(source, sourceFace, targets, options,
        Frame3(), image, {-1., 1.}, {-1., 1.}, budget);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
    for (double v : {-.75, -.25, 0., .25, .75}) {
        const Vec3 expected(.25, v, v * v / 512.);
        FK_CHECK(distance(image.point(.25, v), expected) <= deviation + 1e-12);
    }
}

FK_TEST(MappingGlobalCoincidentProjectedOverlap) {
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto sourceFace = source.faces().front();
    const auto left = rationalGraphPanel(-2., .5, 0., false);
    auto options = wrapOptions();
    options.normalOffset = .000125;
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    for (bool rational : {false, true}) {
        const auto right = rationalGraphPanel(-.5, 2., 0., rational, .125);
        const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
        BodyHistory history;
        double deviation = -1.;
        const auto result = wrapBodyOnFaces(source, targets, options, &history, &deviation);
        FK_CHECK(result.isSheet() && result.faces().size() == 1 && checkBody(result, {true, true}).empty());
        if (result.faces().size() != 1) continue;
        checkFaceOrigins(source, result, history);
        const auto &image = *result.face(result.faces().front()).surface;
        const auto proof = detail::projectedMappingResidualBound(source, sourceFace, targets, options,
            Frame3(), image, {-1., 1.}, {-1., 1.}, budget);
        FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
        FK_CHECK(proof.upperBound <= deviation);
        FK_CHECK(distance(image.point(.25, -.5), Vec3(.25, -.5, options.normalOffset)) <= deviation + 1e-12);

        const auto raised = rationalGraphPanel(-.5, 2., .01, rational, .125);
        const std::vector<SurfaceTargetFace> conflicting{{&left, left.faces().front()}, {&raised, raised.faces().front()}};
        const auto uncertain = detail::projectedMappingResidualBound(source, sourceFace, conflicting, options,
            Frame3(), image, {-1., 1.}, {-1., 1.}, budget);
        FK_CHECK(uncertain.status == detail::SurfaceMappingBoundStatus::Unsupported);
        bool rejected = false;
        try {
            (void)wrapBodyOnFaces(source, conflicting, options);
        } catch (const std::domain_error &error) {
            rejected = std::string(error.what()).find("sovrapposte lungo la normale") != std::string::npos;
        }
        FK_CHECK(rejected);
    }
}

FK_TEST(MappingGlobalCurvedCoincidentProjectedOverlap) {
    const auto panel = [](double lo, double hi, bool rational, bool split, double warp, double heightShift) {
        const std::vector<double> ku = rational ? std::vector<double>{lo, lo, lo, hi, hi, hi}
                                               : std::vector<double>{lo, lo, hi, hi};
        const std::vector<double> kv = split ? std::vector<double>{-2., -2., -2., 0., 2., 2., 2.}
                                               : std::vector<double>{-2., -2., -2., 2., 2., 2.};
        std::vector<Vec3> poles;
        std::vector<double> weights;
        const int nu = rational ? 3 : 2, nv = split ? 4 : 3;
        for (int i = 0; i < nu; ++i) for (int j = 0; j < nv; ++j) {
            const double a = kv[j + 1], b = kv[j + 2];
            const double x = i == 0 ? lo : (i + 1 == nu ? hi : lo + (hi - lo) / 4. + warp);
            poles.emplace_back(x, .5 * (a + b), a * b / 512. + heightShift);
            if (rational) weights.push_back(1. + i);
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(nu - 1, 2, ku, kv, nu, nv, poles, weights));
    };
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto sourceFace = source.faces().front();
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const std::array<std::array<double, 2>, 3> warps{{{0., 0.}, {0., .125}, {.0625, .125}}};
    for (const auto &[leftWarp, rightWarp] : warps) {
        const auto left = panel(-3., 1., leftWarp != 0., false, leftWarp, 0.);
        const auto right = panel(-1., 3., true, true, rightWarp, 0.);
        FK_CHECK(checkBody(left, {true, true}).empty() && checkBody(right, {true, true}).empty());
        const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
        BodyHistory history;
        double deviation = -1.;
        const auto result = wrapBodyOnFaces(source, targets, options, &history, &deviation);
        FK_CHECK(result.isSheet() && result.faces().size() == 1 && checkBody(result, {true, true}).empty());
        if (result.faces().size() != 1) continue;
        checkFaceOrigins(source, result, history);
        const auto &image = *result.face(result.faces().front()).surface;
        // Native U=0 is three quarters of the first chart's U interval.
        // The rational warp moves the physical anchor by 3/10 of leftWarp.
        const Vec3 anchor(.3 * leftWarp, 0., 0.);
        const auto &primary = *left.face(left.faces().front()).surface;
        FK_CHECK(distance(primary.point(0., 0.), anchor) < 1e-14);
        Vec3 jet[4];
        primary.evaluate(options.anchor.x(), options.anchor.y(), 1, jet);
        const auto z = primary.normal(options.anchor.x(), options.anchor.y());
        const auto x = normalized(jet[2]);
        const auto chart = Frame3::fromAxes(jet[0], x, cross(z, x), z);
        const auto prove = [&](const std::vector<SurfaceTargetFace> &patches) {
            return detail::projectedMappingResidualBound(source, sourceFace, patches, options, chart,
                image, {-1., 1.}, {-1., 1.}, budget);
        };
        const auto proof = prove(targets);
        FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
        FK_CHECK(proof.upperBound <= deviation);
        for (double x : {-.75, -.25, .25, .75}) for (double y : {-.75, 0., .5})
            FK_CHECK(distance(image.point(x, y), Vec3(x + anchor.x(), y, y * y / 512.)) <= deviation + 1e-12);

        // Even a height mismatch below the fit cap cannot prove exact overlap.
        auto conflict = panel(-1., 3., true, true, rightWarp, 0x1p-40);
        auto conflicting = targets;
        conflicting.back() = {&conflict, conflict.faces().front()};
        FK_CHECK(prove(conflicting).status == detail::SurfaceMappingBoundStatus::Unsupported);
    }
}

FK_TEST(MappingGlobalCubicCoincidentProjectedOverlap) {
    const auto panel = [](double lo, double hi, double warp, bool split, double heightShift) {
        const std::vector<double> ku{lo, lo, lo, hi, hi, hi};
        const std::vector<double> kv = split ? std::vector<double>{-2., -2., -2., 0., 2., 2., 2.}
                                               : std::vector<double>{-2., -2., -2., 2., 2., 2.};
        const int nv = split ? 4 : 3;
        std::vector<Vec3> poles;
        std::vector<double> weights;
        const std::array<double, 3> xs{lo, lo + (hi - lo) / 4. + warp, hi};
        for (std::size_t i = 0; i < xs.size(); ++i) for (int j = 0; j < nv; ++j) {
            const double x = xs[i], a = kv[j + 1], b = kv[j + 2];
            // U weights depend only on U, so this tensor product represents
            // z = x y² / 512 even though x has a nonlinear rational chart.
            poles.emplace_back(x, .5 * (a + b), x * a * b / 512. + heightShift);
            weights.push_back(1. + i);
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(2, 2, ku, kv, 3, nv, poles, weights));
    };
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto left = panel(-3., 1., .0625, false, 0.), right = panel(-1., 3., .125, true, 0.);
    FK_CHECK(checkBody(left, {true, true}).empty() && checkBody(right, {true, true}).empty());
    const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    double deviation = -1.;
    const auto result = wrapBodyOnFaces(source, targets, options, nullptr, &deviation);
    FK_CHECK(result.isSheet() && result.faces().size() == 1 && checkBody(result, {true, true}).empty());
    if (result.faces().size() != 1) return;
    const auto &image = *result.face(result.faces().front()).surface;
    const auto &primary = *left.face(left.faces().front()).surface;
    Vec3 jet[4];
    primary.evaluate(0., 0., 1, jet);
    const Vec3 normal = primary.normal(0., 0.), alongU = normalized(jet[2]);
    const auto chart = Frame3::fromAxes(jet[0], alongU, cross(normal, alongU), normal);
    const auto prove = [&](const std::vector<SurfaceTargetFace> &patches) {
        return detail::projectedMappingResidualBound(source, source.faces().front(), patches, options, chart,
            image, {-1., 1.}, {-1., 1.}, budget);
    };
    const auto proof = prove(targets);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
    FK_CHECK(proof.upperBound <= deviation);
    // The independently evaluated warp moves the anchor by (.3 * .0625).
    for (double u : {-.75, 0., .5}) for (double v : {-.75, 0., .5}) {
        const double x = u + .3 * .0625;
        FK_CHECK(distance(image.point(u, v), Vec3(x, v, x * v * v / 512.)) <= deviation + 1e-12);
    }
    const auto conflict = panel(-1., 3., .125, true, 0x1p-40);
    const std::vector<SurfaceTargetFace> conflicting{{&left, left.faces().front()}, {&conflict, conflict.faces().front()}};
    FK_CHECK(prove(conflicting).status == detail::SurfaceMappingBoundStatus::Unsupported);
}

FK_TEST(MappingGlobalQuarticCoincidentProjectedOverlap) {
    const auto panel = [](double lo, double hi, double q, bool split, double peak) {
        const std::vector<double> ku{lo, lo, lo, hi, hi, hi};
        const std::vector<double> kv = split ? std::vector<double>{-2., -2., -2., 0., 2., 2., 2.}
                                               : std::vector<double>{-2., -2., -2., 2., 2., 2.};
        const int nv = split ? 4 : 3;
        const std::array<double, 3> x{lo, .5 * (lo + hi), hi}, xSquared{lo * lo, lo * hi, hi * hi};
        const std::array<double, 3> w{1., q, q * q};
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (std::size_t i = 0; i < x.size(); ++i) for (int j = 0; j < nv; ++j) {
            const double a = kv[j + 1], b = kv[j + 2];
            // W is the square of the linear weight with poles (1,q).
            // The two U numerators represent x and x² under the same
            // fractional-linear change of coordinate.
            const double perturbation = j == nv - 1 ? peak : 0.;
            poles.emplace_back(x[i], .5 * (a + b), xSquared[i] * a * b / 512. + perturbation);
            weights.push_back(w[i]);
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(2, 2, ku, kv, 3, nv, poles, weights));
    };
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto left = panel(-3., 1., 2., false, 0.), right = panel(-.5, 3.5, .5, true, 0.);
    FK_CHECK(checkBody(left, {true, true}).empty() && checkBody(right, {true, true}).empty());
    const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    double deviation = -1.;
    const auto result = wrapBodyOnFaces(source, targets, options, nullptr, &deviation);
    FK_CHECK(result.isSheet() && result.faces().size() == 1 && checkBody(result, {true, true}).empty());
    if (result.faces().size() != 1) return;
    const auto &image = *result.face(result.faces().front()).surface;
    const auto &primary = *left.face(left.faces().front()).surface;
    Vec3 jet[4];
    primary.evaluate(0., 0., 1, jet);
    const Vec3 normal = primary.normal(0., 0.), alongU = normalized(jet[2]);
    const auto chart = Frame3::fromAxes(jet[0], alongU, cross(normal, alongU), normal);
    const auto prove = [&](const std::vector<SurfaceTargetFace> &patches) {
        return detail::projectedMappingResidualBound(source, source.faces().front(), patches, options, chart,
            image, {-1., 1.}, {-1., 1.}, budget);
    };
    const auto proof = prove(targets);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
    FK_CHECK(proof.upperBound <= deviation);
    // The left fractional-linear map takes normalized native 3/4 to
    // 6/7, putting the physical anchor at -3 + 4·6/7 = 3/7.
    for (double u : {-.99, 0., .75}) for (double v : {-.75, 0., .5}) {
        const double x = u + 3. / 7.;
        FK_CHECK(distance(image.point(u, v), Vec3(x, v, x * x * v * v / 512.)) <= deviation + 1e-12);
    }
    // V's lower span is untouched, so the negative requires checking the
    // later span even when the inferred common quartic is exact.
    const auto conflict = panel(-.5, 3.5, .5, true, 0x1p-40);
    const std::vector<SurfaceTargetFace> conflicting{{&left, left.faces().front()}, {&conflict, conflict.faces().front()}};
    FK_CHECK(prove(conflicting).status == detail::SurfaceMappingBoundStatus::Unsupported);
}

namespace {
constexpr double quinticShear = .125, quinticHeightScale = 1. / 262144.;

Body quinticOverlapPanel(double lo, double hi, double uScale, bool split, double peak = 0., bool sextic = false) {
    const std::vector<double> ku{lo, lo, lo, hi, hi, hi};
    const std::vector<double> kv = split
        ? std::vector<double>{-2., -2., -2., 0., 2., 2., 2.}
        : std::vector<double>{-2., -2., -2., 2., 2., 2.};
    const int nv = split ? 4 : 3;
    std::vector<Vec3> poles;
    for (int i = 0; i < 3; ++i) for (int j = 0; j < nv; ++j) {
        const double a = uScale * ku[i + 1], b = uScale * ku[i + 2];
        const double c = kv[j + 1], d = kv[j + 2], v = .5 * (c + d);
        // Native height is (uScale*u)² v. Undoing the projected
        // quadratic shear yields the physical quintic (x-a*y²)² y.
        poles.emplace_back(.5 * (a + b) + quinticShear * c * d, v,
                           quinticHeightScale * a * b * (sextic ? c * d : v) + (j == nv - 1 ? peak : 0.));
    }
    return rectangularSplinePatch(std::make_shared<BSplineSurface>(2, 2, ku, kv, 3, nv, poles));
}
}

namespace {
void checkShearedHeightOverlap(bool sextic) {
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto left = quinticOverlapPanel(-2., 2., 1.5, false, 0., sextic);
    const auto right = quinticOverlapPanel(-.5, 3.5, 1., true, 0., sextic);
    FK_CHECK(checkBody(left, {true, true}).empty() && checkBody(right, {true, true}).empty());
    const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    double deviation = -1.;
    const auto result = wrapBodyOnFaces(source, targets, options, nullptr, &deviation);
    FK_CHECK(result.isSheet() && result.faces().size() == 1 && checkBody(result, {true, true}).empty());
    if (result.faces().size() != 1) return;
    const auto &image = *result.face(result.faces().front()).surface;
    const auto prove = [&](const std::vector<SurfaceTargetFace> &patches) {
        return detail::projectedMappingResidualBound(source, source.faces().front(), patches, options, Frame3(),
            image, {-1., 1.}, {-1., 1.}, budget);
    };
    const auto proof = prove(targets);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
    FK_CHECK(proof.upperBound <= deviation);
    for (double u : {-.75, 0., .75}) for (double v : {-.75, 0., .75}) {
        const double native = u - quinticShear * v * v;
        FK_CHECK(distance(image.point(u, v), Vec3(u, v, quinticHeightScale * native * native * (sextic ? v * v : v))) <= deviation + 1e-12);
    }
    const auto conflict = quinticOverlapPanel(-.5, 3.5, 1., true, 0x1p-40, sextic);
    const std::vector<SurfaceTargetFace> conflicting{{&left, left.faces().front()}, {&conflict, conflict.faces().front()}};
    FK_CHECK(prove(conflicting).status == detail::SurfaceMappingBoundStatus::Unsupported);
}
}

FK_TEST(MappingGlobalQuinticCoincidentProjectedOverlap) {
    checkShearedHeightOverlap(false);
}

FK_TEST(MappingGlobalSexticCoincidentProjectedOverlap) {
    checkShearedHeightOverlap(true);
}

FK_TEST(MappingGlobalRationalHeightCoincidentProjectedOverlap) {
    constexpr double heightScale = 3. / 8388608.;
    const auto panel = [](double lo, double hi, double warp, bool split, double peak) {
        const std::vector<double> ku = split ? std::vector<double>{lo, lo, lo, 0., hi, hi, hi}
                                              : std::vector<double>{lo, lo, lo, hi, hi, hi};
        const std::vector<double> kv{-1.5, -1.5, -1.5, 1.5, 1.5, 1.5};
        const int nu = split ? 4 : 3;
        const std::array<double, 3> w{1., 1.5, 2.}, y{-1.5, -.5, 1.5};
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i < nu; ++i) {
            const double a = (ku[i + 1] - lo) / (hi - lo), b = (ku[i + 2] - lo) / (hi - lo);
            const double mean = .5 * (a + b);
            const double x = lo + (hi - lo) * mean + 2. * warp * (mean - a * b);
            for (std::size_t j = 0; j < y.size(); ++j) {
                // Homogeneous V coordinates represent y, y² and the
                // positive affine weight 1 + (y + 1.5) / 3.
                const double ySquared = kv[j + 1] * kv[j + 2];
                const double perturbation = i == nu - 1 ? peak : 0.;
                poles.emplace_back(x, y[j], (heightScale * ySquared) / w[j] + perturbation);
                weights.push_back(w[j]);
            }
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(2, 2, ku, kv, nu, 3, poles, weights));
    };
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto left = panel(-3., 1., .0625, false, 0.), right = panel(-1., 3., .125, true, 0.);
    FK_CHECK(checkBody(left, {true, true}).empty() && checkBody(right, {true, true}).empty());
    const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    double deviation = -1.;
    const auto result = wrapBodyOnFaces(source, targets, options, nullptr, &deviation);
    FK_CHECK(result.isSheet() && result.faces().size() == 1 && checkBody(result, {true, true}).empty());
    if (result.faces().size() != 1) return;
    const auto &image = *result.face(result.faces().front()).surface;
    const auto &primary = *left.face(left.faces().front()).surface;
    Vec3 jet[4];
    primary.evaluate(0., 0., 1, jet);
    const Vec3 normal = primary.normal(0., 0.), alongU = normalized(jet[2]);
    const auto chart = Frame3::fromAxes(jet[0], alongU, cross(normal, alongU), normal);
    const auto prove = [&](const std::vector<SurfaceTargetFace> &patches) {
        return detail::projectedMappingResidualBound(source, source.faces().front(), patches, options, chart,
            image, {-1., 1.}, {-1., 1.}, budget);
    };
    const auto proof = prove(targets);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
    FK_CHECK(proof.upperBound <= deviation);
    // At native U=0, the left warp displaces the physical X by 3/128.
    for (double u : {-.75, 0., .75}) for (double v : {-.75, 0., .5}) {
        const double height = heightScale * v * v / (1. + (v + 1.5) / 3.);
        FK_CHECK(distance(image.point(u, v), Vec3(u + 3. / 128., v, height)) <= deviation + 1e-12);
    }
    const auto conflict = panel(-1., 3., .125, true, 0x1p-40);
    const std::vector<SurfaceTargetFace> conflicting{{&left, left.faces().front()}, {&conflict, conflict.faces().front()}};
    // The perturbed pole is inactive on the first U span used to infer the model.
    FK_CHECK(prove(conflicting).status == detail::SurfaceMappingBoundStatus::Unsupported);
}

namespace {
void checkRationalDenominatorCoincidentProjectedOverlap(int numeratorDegree) {
    constexpr double yRadius = 105. / 128.;
    constexpr double heightScale = 21. / 67108864.;
    constexpr double radius = .625;
    const auto panel = [numeratorDegree, yRadius](double xRadius, double q, bool split, double peak) {
        const std::vector<double> ku{-xRadius, -xRadius, -xRadius, xRadius, xRadius, xRadius};
        std::vector<double> kv(3, -yRadius);
        if (split) kv.push_back(0.);
        else if (numeratorDegree == 4) kv.insert(kv.end(), 2, 0.);
        kv.insert(kv.end(), 3, yRadius);
        const int nv = int(kv.size()) - 3;
        const std::array<double, 3> x{-xRadius, -xRadius * xRadius / 4., xRadius};
        const std::array<double, 3> dx{4. - xRadius, 4., 4. + xRadius};
        const std::array<double, 3> wx{dx[0], q * dx[1], q * q * dx[2]};
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (std::size_t i = 0; i < x.size(); ++i) for (int j = 0; j < nv; ++j) {
            const double a = kv[j + 1] / yRadius, b = kv[j + 2] / yRadius;
            const double da = 1.5 + .5 * a, db = 1.5 + .5 * b;
            const double wy = .5 * (da + db);
            const double y = yRadius * (a * db + b * da) / (2. * wy);
            // The product weights represent the two distinct factors in
            // the physical denominator, and q changes the U projection.
            // For the cubic numerator Xh has the cross coefficient
            // of X times the degree-elevated linear Möbius weight.
            const double numeratorX = numeratorDegree == 4 ? (i == 1 ? -1. : 1.) * xRadius * xRadius
                : numeratorDegree == 3 ? (i == 1 ? 0. : x[i]) : 1.;
            const double z = (heightScale / dx[i]) * numeratorX * (a * b) / wy;
            poles.emplace_back(x[i], y, z + (j == nv - 1 ? peak : 0.));
            weights.push_back(wx[i] * wy);
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(2, 2, ku, kv, 3, nv, poles, weights));
    };
    const auto source = makePlaneSheet(Frame3(), radius);
    const auto left = panel(3., .5, false, 0.), right = panel(2., .5, true, 0.);
    FK_CHECK(checkBody(left, {true, true}).empty() && checkBody(right, {true, true}).empty());
    const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    double deviation = -1.;
    const auto result = wrapBodyOnFaces(source, targets, options, nullptr, &deviation);
    FK_CHECK(result.isSheet() && result.faces().size() == 1 && checkBody(result, {true, true}).empty());
    if (result.faces().size() != 1) return;
    const auto &image = *result.face(result.faces().front()).surface;
    const auto &primary = *left.face(left.faces().front()).surface;
    Vec3 jet[4];
    primary.evaluate(0., 0., 1, jet);
    const Vec3 normal = primary.normal(0., 0.), alongU = normalized(jet[2]);
    const auto chart = Frame3::fromAxes(jet[0], alongU, cross(normal, alongU), normal);
    const auto prove = [&](const std::vector<SurfaceTargetFace> &patches) {
        return detail::projectedMappingResidualBound(source, source.faces().front(), patches, options, chart,
            image, {-radius, radius}, {-radius, radius}, budget);
    };
    const auto proof = prove(targets);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
    FK_CHECK(proof.upperBound <= deviation);
    // Normalized native U=1/2 maps to 1/3 on the left. The analytic
    // anchor is therefore x=-1 and the denominator has a nonzero XY term.
    for (double u : {-.5, 0., .5}) for (double v : {-.5, 0., .5}) {
        const double x = u - 1., y = v / yRadius;
        const double numeratorX = numeratorDegree == 4 ? x * x : numeratorDegree == 3 ? x : 1.;
        const double height = heightScale * numeratorX * y * y / ((x + 4.) * (1.5 + .5 * y));
        FK_CHECK(distance(image.point(u, v), Vec3(x, v, height)) <= deviation + 1e-12);
    }
    const auto conflict = panel(2., .5, true, 0x1p-40);
    const std::vector<SurfaceTargetFace> conflicting{{&left, left.faces().front()}, {&conflict, conflict.faces().front()}};
    // Only V's second span differs, so a valid candidate on the first is
    // insufficient to certify these two charts.
    FK_CHECK(prove(conflicting).status == detail::SurfaceMappingBoundStatus::Unsupported);
}

}

FK_TEST(MappingGlobalQuadraticDenominatorCoincidentProjectedOverlap) {
    checkRationalDenominatorCoincidentProjectedOverlap(2);
}

FK_TEST(MappingGlobalCubicNumeratorCoincidentProjectedOverlap) {
    checkRationalDenominatorCoincidentProjectedOverlap(3);
}

FK_TEST(MappingGlobalQuarticNumeratorCoincidentProjectedOverlap) {
    checkRationalDenominatorCoincidentProjectedOverlap(4);
}

FK_TEST(MappingGlobalCubicDenominatorCoincidentProjectedOverlap) {
    constexpr double yRadius = 33. / 32.;
    constexpr double heightScale = 16632. / 68719476736.;
    constexpr double radius = .625;
    const auto panel = [](double xRadius, double peak) {
        const std::vector<double> ku{-xRadius, -xRadius, -xRadius, xRadius, xRadius, xRadius};
        const std::vector<double> kv{-yRadius, -yRadius, -yRadius, -yRadius, yRadius, yRadius, yRadius, yRadius};
        const std::array<double, 3> x{-xRadius, -xRadius * xRadius / 4., xRadius};
        const std::array<double, 3> dx{4. - xRadius, 4., 4. + xRadius};
        const std::array<double, 3> wx{dx[0], .5 * dx[1], .25 * dx[2]};
        // V is physically affine. Its cubic homogeneous weight represents
        // 3*(1+t)*(1+2*t), with t the unit parameter in V.
        const std::array<double, 4> y{-yRadius, -22. / 32., -3. / 32., yRadius};
        const std::array<double, 4> wy{3., 6., 11., 18.}, numerator{3., -1., -1., 3.};
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (std::size_t i = 0; i < x.size(); ++i) for (std::size_t j = 0; j < y.size(); ++j) {
            poles.emplace_back(x[i], y[j], (heightScale / dx[i]) * numerator[j] / wy[j] + (j == 3 ? peak : 0.));
            weights.push_back(wx[i] * wy[j]);
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(2, 3, ku, kv, 3, 4, poles, weights));
    };
    const auto left = panel(3., 0.), right = panel(2., 0.);
    const auto source = makePlaneSheet(Frame3(), radius);
    FK_CHECK(checkBody(left, {true, true}).empty() && checkBody(right, {true, true}).empty());
    const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    const auto options = wrapOptions();
    double deviation = -1.;
    const auto result = wrapBodyOnFaces(source, targets, options, nullptr, &deviation);
    FK_CHECK(result.isSheet() && result.faces().size() == 1 && checkBody(result, {true, true}).empty());
    if (result.faces().size() != 1) return;
    const auto &image = *result.face(result.faces().front()).surface;
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const auto prove = [&](const std::vector<SurfaceTargetFace> &patches) {
        return detail::projectedMappingResidualBound(source, source.faces().front(), patches, options,
            Frame3({-1., 0., 0.}, {0., 0., 1.}, {1., 0., 0.}), image, {-radius, radius}, {-radius, radius}, budget);
    };
    const auto proof = prove(targets);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
    FK_CHECK(proof.upperBound <= deviation);
    for (double u : {-.5, 0., .5}) for (double v : {-.5, 0., .5}) {
        const double x = u - 1., y = v / yRadius, t = .5 * (1. + y);
        const double height = heightScale * y * y / ((x + 4.) * (1. + t) * (1. + 2. * t));
        FK_CHECK(distance(image.point(u, v), Vec3(x, v, height)) <= deviation + 1e-12);
    }
    const auto conflict = panel(2., 0x1p-40);
    FK_CHECK(prove({targets.front(), {&conflict, conflict.faces().front()}}).status ==
        detail::SurfaceMappingBoundStatus::Unsupported);
}

FK_TEST(MappingGlobalRationalStripBoundaryOrder) {
    const auto panel = [](double first, double last, bool rational) {
        const std::vector<double> ku{first, first, last, last}, kv{-2., -2., -2., 2., 2., 2.};
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i < 2; ++i) for (int j = 0; j < 3; ++j) {
            const double a = kv[j + 1], b = kv[j + 2], v2 = a * b;
            poles.emplace_back((i ? last : first) + v2 / 16., .5 * (a + b), v2 / 512.);
            if (rational) weights.push_back(1. + i);
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(1, 2, ku, kv, 2, 3, poles, weights));
    };
    const auto left = panel(-2., 0., false), right = panel(0., 2., true);
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    double deviation = -1.;
    const auto result = wrapBodyOnFaces(source, targets, options, nullptr, &deviation);
    FK_CHECK(result.isSheet() && result.faces().size() == 1 && checkBody(result, {true, true}).empty());
    if (result.faces().size() != 1) return;
    const auto &image = *result.face(result.faces().front()).surface;
    const auto proof = detail::projectedMappingResidualBound(source, source.faces().front(), targets, options,
        Frame3(), image, {-1., 1.}, {-1., 1.}, budget);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
    for (double y : {-.75, -.25, .5}) {
        const double seam = y * y / 16.;
        FK_CHECK(distance(image.point(seam, y), Vec3(seam, y, y * y / 512.)) <= deviation + 1e-12);
    }
}

FK_TEST(MappingGlobalRationalGraphsWithVariableHeight) {
    constexpr double tilt = 1e-4, relief = 4e-9;
    const Frame3 frame({}, Vec3(-tilt, 0., 1.), Vec3(1., 0., tilt));
    const auto source = exactRectangularSource(frame);
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const std::vector<double> k{-1., -1., -1., -1., 1., 1., 1., 1.};
    for (double warp : {0., .125}) for (double shift : {-.0002, 0., .0002}) {
        const auto right = rationalGraphPanel(0., 2., relief, true, warp);
        const auto &graph = *right.face(right.faces().front()).surface;
        const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
        options.normalOffset = shift;
        BodyHistory history;
        double deviation = -1.;
        const auto result = wrapBodyOnFaces(source, targets, options, &history, &deviation);
        FK_CHECK(result.isSheet() && result.faces().size() == 1 && checkBody(result, {true, true}).empty());
        checkFaceOrigins(source, result, history);
        const auto &image = *result.face(result.faces().front()).surface;
        const auto proof = detail::projectedMappingResidualBound(source, source.faces().front(), targets,
            options, Frame3(), image, {-1., 1.}, {-1., 1.}, budget);
        FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
        for (double nativeU : {-.8, .2, .875}) {
            const auto contact = nativeU < 0. ? Vec3(nativeU, -.25, 0.) : graph.point(nativeU, -.25);
            const double u = contact.x() / frame.xDir().x(), h = shift + u * frame.xDir().z();
            const auto normal = nativeU < 0. ? Vec3(0., 0., 1.) : graph.normal(nativeU, -.25);
            const auto expected = contact + h * normal;
            FK_CHECK(distance(image.point(u, -.25), expected) <= deviation + 1e-12);
        }
        std::vector<Vec3> poles;
        for (double u : {-1., -1./3., 1./3., 1.}) for (double v : {-1., -1./3., 1./3., 1.})
            poles.emplace_back(1. + u * frame.xDir().x(), v, u * frame.xDir().z() + shift + 1e-7);
        const BSplineSurface wrong(3, 3, k, k, 4, 4, poles);
        auto onlyRight = options;
        onlyRight.shift = {1., 0.}; // Every source point projects onto the rational patch.
        const auto rejected = detail::projectedMappingResidualBound(source, source.faces().front(), targets,
            onlyRight, Frame3(), wrong, {-1., 1.}, {-1., 1.}, budget);
        FK_CHECK(rejected.status == detail::SurfaceMappingBoundStatus::Failed);
    }
}

FK_TEST(MappingGlobalNonlinearGraphWithBiaxialWeights) {
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    const std::array<double, 3> modulation{{.125, .25, .0625}};
    const std::array<double, 3> xPoles{{0., .625, 2.}};
    const std::vector<double> uKnots{0., 0., 0., 2., 2., 2.}, vKnots{-2., -2., -2., 2., 2., 2.};
    const std::vector<double> imageKnots{-1., -1., -1., -1., 1., 1., 1., 1.};
    constexpr double nativeU = .875, nativeV = -.25;
    constexpr double t = nativeU / 2.;
    const std::array<double, 3> b{{(1.-t)*(1.-t), 2.*t*(1.-t), t*t}};
    constexpr double tv = (nativeV + 2.) / 4.;
    constexpr double middleV = 2. * tv * (1. - tv);
    const std::array<Vec2, 3> warps{{{0., 0.}, {.125, 0.}, {.625, .0625}}};
    for (const auto &warp : warps) for (double tilt : {0., 1e-4}) {
        const double yWarp = warp.x(), footprintWarp = warp.y();
        const Frame3 frame({}, Vec3(-tilt, 0., 1.), Vec3(1., 0., tilt));
        const auto source = exactRectangularSource(frame);
        const auto sourceFace = source.faces().front();
        auto options = wrapOptions();
        options.shift = {.125, 0.};
        const double budget = .2 * std::min(options.tolerance, linearResolution());
        std::vector<Vec3> candidatePoles;
        for (double u : {-1., -1./3., 1./3., 1.}) for (double v : {-1., -1./3., 1./3., 1.})
            candidatePoles.emplace_back(frame.xDir().x() * u + options.shift.x(), v, frame.xDir().z() * u);
        const BSplineSurface candidate(3, 3, imageKnots, imageKnots, 4, 4, candidatePoles);
        for (double relief : {4e-9, 2e-7}) {
            std::vector<Vec3> poles;
            std::vector<double> weights;
            for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) {
                weights.push_back((1. + i) * (1. + (j - 1) * modulation[i]));
                const double y = j == 1 ? -2. * modulation[i] + yWarp * (i - 1) :
                    2. * (j - 1) + (j == 2 ? .5 * i * footprintWarp : 0.);
                const double x = xPoles[i] + (i == 2 && j == 1 ? footprintWarp : 0.);
                poles.emplace_back(x, y, i == 2 ? relief : 0.);
            }
            constexpr int row = 3;
            FK_CHECK(weights[0] * weights[row + 1] != weights[1] * weights[row]);
            FK_CHECK(weights[0] != weights[1] && weights[0] != weights[row]);
            const auto graph = std::make_shared<BSplineSurface>(2, 2, uKnots, vKnots, 3, 3, poles, weights);
            const auto right = rectangularSplinePatch(graph);
            FK_CHECK(checkBody(right, {true, true}).empty());
            const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
            double numerator = 0., denominator = 0., height = 0., transverse = 0.;
            for (int i = 0; i < 3; ++i) {
                const double w = b[i] * (1. + i) * (1. + .5 * nativeV * modulation[i]);
                numerator += w * xPoles[i];
                denominator += w;
                transverse += b[i] * (1. + i) * (yWarp * (i - 1) * middleV +
                    tv * tv * (1. + modulation[i]) * .5 * i * footprintWarp);
                if (i == 2) {
                    numerator += b[i] * (1. + i) * footprintWarp * middleV;
                    height = relief * w;
                }
            }
            const Vec3 contact(numerator / denominator, nativeV + transverse / denominator, height / denominator);
            if (yWarp != 0.) FK_CHECK(std::abs(contact.y() - nativeV) > 1e-4);
            FK_CHECK(distance(graph->point(nativeU, nativeV), contact) < 1e-14);
            const double u = (contact.x() - options.shift.x()) / frame.xDir().x();
            const Vec3 expected = contact + (u * frame.xDir().z()) * graph->normal(nativeU, nativeV);
            const double residual = distance(candidate.point(u, contact.y()), expected);
            const auto proof = detail::projectedMappingResidualBound(source, sourceFace, targets,
                options, Frame3(), candidate, {-1., 1.}, {-1., 1.}, budget);
            if (relief > 1e-8) {
                FK_CHECK(residual > budget && proof.status == detail::SurfaceMappingBoundStatus::Failed);
                continue;
            }
            FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified &&
                     residual <= proof.upperBound + 1e-12 && proof.upperBound <= budget);
            BodyHistory history;
            double deviation = -1.;
            const auto result = wrapBodyOnFaces(source, targets, options, &history, &deviation);
            FK_CHECK(result.faces().size() == 1 && result.isSheet() && checkBody(result, {true, true}).empty());
            checkFaceOrigins(source, result, history);
            const auto &image = *result.face(result.faces().front()).surface;
            FK_CHECK(distance(image.point(u, contact.y()), expected) <= deviation + 1e-12);
        }
    }
}

FK_TEST(MappingGlobalRationalGraphAcrossKnots) {
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    auto options = wrapOptions();
    options.shift = {.75, 0.};
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const std::vector<double> ku{0., 0., 0., 1., 2., 2., 2.};
    const std::vector<double> imageKnots{-1., -1., -1., -1., 1., 1., 1., 1.};
    std::vector<Vec3> imagePoles;
    for (double u : {-1., -1./3., 1./3., 1.}) for (double v : {-1., -1./3., 1./3., 1.})
        imagePoles.emplace_back(u + options.shift.x(), v, 0.);
    const BSplineSurface flat(3, 3, imageKnots, imageKnots, 4, 4, imagePoles);
    for (bool splitV : {false, true}) for (double relief : {4e-9, 6e-7}) {
        const auto kv = splitV ? std::vector<double>{-2., -2., 0., 2., 2.}
                              : std::vector<double>{-2., -2., 2., 2.};
        const std::array<double, 4> x{{0., .45, 1.3, 2.}}, w{{1., 1.25, 1.5, 2.}};
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i < 4; ++i) for (std::size_t j = 1; j + 1 < kv.size(); ++j) {
            poles.emplace_back(x[i], kv[j], i == 3 ? relief : 0.);
            weights.push_back(w[i]);
        }
        const auto surface = std::make_shared<BSplineSurface>(2, 1, ku, kv, 4, int(kv.size()) - 2,
                                                             poles, weights);
        const auto right = rectangularSplinePatch(surface);
        const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
        const auto proof = detail::projectedMappingResidualBound(source, source.faces().front(), targets,
            options, Frame3(), flat, {-1., 1.}, {-1., 1.}, budget);
        if (relief > budget) {
            const auto point = surface->point(1.5, .25);
            FK_CHECK(std::abs(point.x() - options.shift.x()) < 1. && point.z() > budget);
            FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Failed);
            continue;
        }
        FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
        BodyHistory history;
        double deviation = -1.;
        const auto result = wrapBodyOnFaces(source, targets, options, &history, &deviation);
        FK_CHECK(result.isSheet() && result.faces().size() == 1 && checkBody(result, {true, true}).empty());
        if (result.faces().size() != 1) continue;
        checkFaceOrigins(source, result, history);
        const auto &image = *result.face(result.faces().front()).surface;
        const auto fit = detail::projectedMappingResidualBound(source, source.faces().front(), targets,
            options, Frame3(), image, {-1., 1.}, {-1., 1.}, budget);
        FK_CHECK(fit.status == detail::SurfaceMappingBoundStatus::Certified && fit.upperBound <= deviation);
        for (double u : {.75, 1., 1.25}) for (double v : {-.5, 0., .5}) {
            const auto expected = surface->point(u, v);
            FK_CHECK(distance(expected, image.point(expected.x() - options.shift.x(), expected.y())) <= deviation + 1e-12);
        }
    }
}

FK_TEST(MappingGlobalNonlinearProjectionWithVariableHeight) {
    constexpr double tilt = 1e-4;
    const Frame3 frame({}, Vec3(-tilt, 0., 1.), Vec3(1., 0., tilt));
    const auto source = exactRectangularSource(frame);
    const auto sourceBefore = writeBodyBinary(source);
    auto options = wrapOptions();
    options.angle = .4;
    options.shift = {.05, -.08};
    const double c = std::cos(options.angle), s = std::sin(options.angle);
    const auto sourceAt = [&](const Vec3 &point) {
        const auto xy = Vec2(point.x(), point.y()) - options.shift;
        return Vec2((c * xy.x() + s * xy.y()) / frame.xDir().x(), -s * xy.x() + c * xy.y());
    };
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    struct Trial { bool threePatches; double offset, bump; };
    const std::array<Trial, 5> trials{{{false, 0., 0.}, {false, 0., 2.5e-8}, {true, 0., 2.5e-8},
                                      {true, .0002, 0.}, {true, -.0002, 0.}}};
    for (const auto &trial : trials) {
        options.normalOffset = trial.offset;
        const auto quilt = nonlinearProjectionQuilt(trial.bump, true, trial.threePatches);
        const auto targetBefore = writeBodyBinary(quilt);
        const auto faces = quilt.faces();
        std::vector<SurfaceTargetFace> targets;
        for (auto face : faces) targets.push_back({&quilt, face});
        if (faces.size() == 3) std::swap(targets[0], targets[1]);
        const auto &patch = *quilt.face(faces.back()).surface;
        auto history = sameIndexHistory(source, source);
        const auto historyBefore = historyStamp(history);
        double deviation = -123.;
        bool rejected = false;
        try {
            const auto result = wrapBodyOnFaces(source, targets, options, &history, &deviation);
            FK_CHECK(result.isSheet() && result.faces().size() == 1);
            FK_CHECK(checkBody(result, {true, true}).empty());
            const auto &image = *result.face(result.faces().front()).surface;
            const auto proof = detail::projectedMappingResidualBound(source, source.faces().front(), targets,
                options, Frame3(), image, {-1., 1.}, {-1., 1.}, budget);
            FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
            const auto check = [&](const Surface &surface, double u, double v) {
                const auto hit = surface.point(u, v);
                const auto uv = sourceAt(hit);
                const double h = trial.offset + frame.xDir().z() * uv.x();
                const auto expected = hit + h * surface.normal(u, v);
                FK_CHECK(distance(image.point(uv.x(), uv.y()), expected) <= deviation + 1e-12);
                return h;
            };
            const double first = check(*quilt.face(faces.front()).surface, -.8, -.2);
            const double last = check(patch, .6, .2);
            FK_CHECK((first < 0.) == (trial.offset <= 0.));
            FK_CHECK((last > 0.) == (trial.offset >= 0.));
            constexpr double t = 17. / 73.;
            check(patch, (1240. + 16. * t) / 4096., (680. + 16. * t) / 4096.);
            checkFaceOrigins(source, result, history);
        } catch (const std::domain_error &error) {
            rejected = true;
            FK_CHECK(std::string(error.what()).find("residuo globale del carrier") != std::string::npos);
        }
        FK_CHECK(rejected == (trial.bump != 0.));
        if (rejected) FK_CHECK(deviation == -123. && historyStamp(history) == historyBefore);
        FK_CHECK(writeBodyBinary(source) == sourceBefore && writeBodyBinary(quilt) == targetBefore);
    }
}

FK_TEST(MappingGlobalNonlinearProjectionReliefOutsideSourceMaterial) {
    auto options = wrapOptions();
    options.angle = .4;
    options.shift = {.05, -.08};
    // A circular source cutout contains the entire projected support of the
    // quadratic relief, including the interior peak used by the negative case.
    const Vec2 projection(.3 + .3 * .3 / 1024., .165);
    const Vec2 shifted = projection - options.shift;
    const double c = std::cos(options.angle), s = std::sin(options.angle);
    const Vec2 center(c * shifted.x() + s * shifted.y(), -s * shifted.x() + c * shifted.y());
    constexpr double radius = .03;
    ProfileRegion region;
    const std::array<Vec2, 4> corners{{{-1., -1.}, {1., -1.}, {1., 1.}, {-1., 1.}}};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const Vec2 edge = corners[(i + 1) % corners.size()] - corners[i];
        region.outer.segments.push_back({std::make_shared<Line<2>>(corners[i], edge), {0., norm(edge)}});
    }
    const ProfileLoop hole{{{std::make_shared<Circle<2>>(makeCircle(center, radius)), {0., kTwoPi}}}};
    region.holes = {hole};
    const auto source = planarSheet(Frame3(), {region});
    const auto sourceFace = source.faces().front();
    FK_CHECK(FaceParameterClassifier(source, sourceFace, 1e-8).classify(center) == PointLocation::Outside);
    const auto quilt = nonlinearProjectionQuilt(2.5e-8);
    const auto faces = quilt.faces();
    const std::vector<SurfaceTargetFace> targets{{&quilt, faces[0]}, {&quilt, faces[1]}};
    BodyHistory history;
    double deviation = -123.;
    const auto result = wrapBodyOnFaces(source, targets, options, &history, &deviation);
    FK_CHECK(result.isSheet() && result.faces().size() == 1);
    FK_CHECK(checkBody(result, {true, true}).empty());
    FK_CHECK(std::isfinite(deviation) && deviation >= 0. && deviation <= options.tolerance);
    checkFaceOrigins(source, result, history);
    if (result.faces().size() == 1)
        FK_CHECK(result.face(result.faces().front()).loops.size() == 2);
}

FK_TEST(MappingGlobalPolynomialSourceGraphWithVariableHeight) {
    const auto graph = [](double lo, double hi, double bottom, double top, bool source) {
        const std::vector<double> u{lo, lo, lo, hi, hi, hi};
        const std::vector<double> v{bottom, bottom, bottom, top, top, top};
        std::vector<Vec3> poles;
        for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) {
            const double x = .5 * (u[i + 1] + u[i + 2]);
            const double y = .5 * (v[j + 1] + v[j + 2]);
            // Source Z = (u²-v²)/8192. The support is tangent across X=0.
            const double z = source ? (u[i + 1] * u[i + 2] - v[j + 1] * v[j + 2]) / 8192.
                                    : u[i + 1] * u[i + 2] / 512.;
            poles.emplace_back(x, y, z);
        }
        return std::make_shared<BSplineSurface>(2, 2, u, v, 3, 3, poles);
    };
    const auto original = graph(-1., 1., -1., 1., true);
    const auto source = rectangularSplinePatch(original);
    const auto sourceBefore = writeBodyBinary(source);
    const auto sourceFace = source.faces().front();
    const auto l = graph(-2., 0., -2., 2., false), r = graph(0., 2., -2., 2., false);
    const auto left = rectangularSplinePatch(l), right = rectangularSplinePatch(r);
    const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    auto options = wrapOptions();
    options.sourcePlane = Frame3({0., 0., 0x1p-16}, {0., 0., 1.}, {1., 0., 0.});
    options.normalOffset = 0x1p-17;
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    BodyHistory history;
    double deviation = -1.;
    const auto result = wrapBodyOnFaces(source, targets, options, &history, &deviation);
    FK_CHECK(result.isSheet() && result.faces().size() == 1 && checkBody(result, {true, true}).empty());
    checkFaceOrigins(source, result, history);
    const auto &image = *result.face(result.faces().front()).surface;
    const auto proof = detail::projectedMappingResidualBound(source, sourceFace, targets, options,
        Frame3(), image, {-1., 1.}, {-1., 1.}, budget);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
    FK_CHECK(deviation >= proof.upperBound && deviation <= options.tolerance);
    for (double u : {-.75, -.25, 0., .25, .75}) for (double v : {-.75, .25, .75}) {
        const auto &support = u < 0. ? *l : *r;
        const double h = (u * u - v * v) / 8192. - 0x1p-17;
        const auto expected = support.point(u, v) + h * support.normal(u, v);
        FK_CHECK(distance(expected, image.point(u, v)) <= proof.upperBound + 1e-12);
    }
    const std::vector<double> k{-1., -1., -1., -1., 1., 1., 1., 1.};
    std::vector<Vec3> poles;
    // Same support parabola as the two targets, with all source relief lost.
    const std::array<double, 4> x{-1., -1. / 3., 1. / 3., 1.};
    const std::array<double, 4> z{1., -1. / 3., -1. / 3., 1.};
    for (std::size_t i = 0; i < x.size(); ++i) for (double y : x)
        poles.emplace_back(x[i], y, z[i] / 512.);
    const BSplineSurface wrong(3, 3, k, k, 4, 4, poles);
    const auto lost = detail::projectedMappingResidualBound(source, sourceFace, targets, options,
        Frame3(), wrong, {-1., 1.}, {-1., 1.}, budget);
    FK_CHECK(lost.status == detail::SurfaceMappingBoundStatus::Failed);
    options.sourcePlane = Frame3({}, {0., .125, 1.}, {1., 0., 0.});
    const auto inclined = wrapBodyOnFaces(source, targets, options, &history, &deviation);
    FK_CHECK(inclined.isSheet() && inclined.faces().size() == 1 && checkBody(inclined, {true, true}).empty());
    if (inclined.faces().size() != 1) return;
    checkFaceOrigins(source, inclined, history);
    const auto &inclinedImage = *inclined.face(inclined.faces().front()).surface;
    const auto tilted = detail::projectedMappingResidualBound(source, sourceFace, targets, options,
        Frame3(), inclinedImage, {-1., 1.}, {-1., 1.}, budget);
    FK_CHECK(tilted.status == detail::SurfaceMappingBoundStatus::Certified && tilted.upperBound <= budget);
    FK_CHECK(deviation >= tilted.upperBound && deviation <= options.tolerance);
    for (double u : {-.75, -.25, .25, .75}) for (double v : {-.75, .25, .75}) {
        const auto &support = u < 0. ? *l : *r;
        const auto local = options.sourcePlane.toLocal(Vec3(u, v, (u * u - v * v) / 8192.));
        const auto expected = support.point(local.x(), local.y())
            + (local.z() + options.normalOffset) * support.normal(local.x(), local.y());
        FK_CHECK(distance(expected, inclinedImage.point(u, v)) <= tilted.upperBound + 1e-12);
    }
    const auto inclinedLost = detail::projectedMappingResidualBound(source, sourceFace, targets, options,
        Frame3(), wrong, {-1., 1.}, {-1., 1.}, budget);
    FK_CHECK(inclinedLost.status == detail::SurfaceMappingBoundStatus::Failed);

    options.sourcePlane = Frame3();
    const auto planarLeft = rationalGraphPanel(-2., 0., 0., false);
    const auto nonlinearRight = rationalGraphPanel(0., 2., 4e-9, true, .125);
    const std::vector<SurfaceTargetFace> nonlinearTargets{{&planarLeft, planarLeft.faces().front()},
                                                         {&nonlinearRight, nonlinearRight.faces().front()}};
    const auto combined = wrapBodyOnFaces(source, nonlinearTargets, options, &history, &deviation);
    FK_CHECK(combined.isSheet() && combined.faces().size() == 1 && checkBody(combined, {true, true}).empty());
    if (combined.faces().size() != 1) return;
    const auto &combinedImage = *combined.face(combined.faces().front()).surface;
    const auto combinedProof = detail::projectedMappingResidualBound(source, sourceFace, nonlinearTargets, options,
        Frame3(), combinedImage, {-1., 1.}, {-1., 1.}, budget);
    FK_CHECK(combinedProof.status == detail::SurfaceMappingBoundStatus::Certified && combinedProof.upperBound <= budget);
    FK_CHECK(deviation >= combinedProof.upperBound && deviation <= options.tolerance);
    for (const auto &target : nonlinearTargets) {
        const auto &surface = *target.body->face(target.face).surface;
        const double u = target.body == &planarLeft ? -.5 : .5;
        for (double v : {-.5, .5}) {
            const auto hit = surface.point(u, v);
            if (std::abs(hit.x()) >= 1.) continue;
            const double height = (hit.x() * hit.x() - hit.y() * hit.y()) / 8192. + options.normalOffset;
            const auto expected = hit + height * surface.normal(u, v);
            FK_CHECK(distance(expected, combinedImage.point(hit.x(), hit.y())) <= combinedProof.upperBound + 1e-12);
        }
    }
    const auto combinedLost = detail::projectedMappingResidualBound(source, sourceFace, nonlinearTargets, options,
        Frame3(), wrong, {-1., 1.}, {-1., 1.}, budget);
    FK_CHECK(combinedLost.status == detail::SurfaceMappingBoundStatus::Failed);
    FK_CHECK(writeBodyBinary(source) == sourceBefore);
}

FK_TEST(MappingGlobalInclinedSourceOnNonlinearRationalChart) {
    const std::vector<double> ku{-1., -1., -1., 1., 1., 1.}, kv{-1., -1., 1., 1.};
    std::vector<Vec3> poles;
    constexpr double relief = 1. / 8192.;
    for (double u : {-1., 0., 1.}) for (double v : {-1., 1.})
        poles.emplace_back(u, v, u == 0. ? -relief : relief);
    const auto sourceGraph = std::make_shared<BSplineSurface>(2, 1, ku, kv, 3, 2, poles);
    const auto source = rectangularSplinePatch(sourceGraph);
    const auto sourceFace = source.faces().front();
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    const std::vector<double> knotsU{0., 0., 2., 2.}, knotsV{-2., -2., 2., 2.};
    const auto rightGraph = std::make_shared<BSplineSurface>(1, 1, knotsU, knotsV, 2, 2,
        std::vector<Vec3>{{0.,-2.,0.}, {0.,2.,0.}, {2.,-2.,0.}, {2.,2.,0.}},
        std::vector<double>{1., 1., 2., 2.});
    const auto right = rectangularSplinePatch(rightGraph);
    FK_CHECK(std::abs(rightGraph->point(1., 0.).x() - 1.) > .1);
    const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    auto options = wrapOptions();
    options.sourcePlane = Frame3({}, {0., .125, 1.}, {1., 0., 0.});
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    double deviation = -1.;
    BodyHistory history;
    const auto result = wrapBodyOnFaces(source, targets, options, &history, &deviation);
    FK_CHECK(result.isSheet() && result.faces().size() == 1 && checkBody(result, {true, true}).empty());
    if (result.faces().size() != 1) return;
    checkFaceOrigins(source, result, history);
    const auto &image = *result.face(result.faces().front()).surface;
    const auto proof = detail::projectedMappingResidualBound(source, sourceFace, targets, options,
        Frame3(), image, {-1., 1.}, {-1., 1.}, budget);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
    FK_CHECK(proof.upperBound <= deviation);
    for (double u : {-.75, -.25, 0., .25, .75}) for (double v : {-.75, .25, .75}) {
        const auto expected = options.sourcePlane.toLocal(Vec3(u, v, relief * u * u));
        FK_CHECK(distance(expected, image.point(u, v)) <= deviation + 1e-12);
    }

    // Z = k X Y on both sides. The second chart still has a rational,
    // non-affine projection, and the two patches meet tangentially.
    constexpr double k = 1. / 32768.;
    const auto saddlePatch = [&](double first, double last, bool rational) {
        std::vector<Vec3> grid;
        for (double x : {first, last}) for (double y : {-2., 2.})
            grid.emplace_back(x, y, k * x * y);
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(1, 1,
            std::vector<double>{first, first, last, last}, knotsV, 2, 2, grid,
            rational ? std::vector<double>{1., 1., 2., 2.} : std::vector<double>{}));
    };
    const auto curvedLeft = saddlePatch(-2., 0., false), curvedRight = saddlePatch(0., 2., true);
    const std::vector<SurfaceTargetFace> curvedTargets{{&curvedLeft, curvedLeft.faces().front()},
        {&curvedRight, curvedRight.faces().front()}};
    const auto curvedResult = wrapBodyOnFaces(source, curvedTargets, options, &history, &deviation);
    FK_CHECK(curvedResult.isSheet() && curvedResult.faces().size() == 1 && checkBody(curvedResult, {true, true}).empty());
    if (curvedResult.faces().size() != 1) return;
    checkFaceOrigins(source, curvedResult, history);
    const auto &curvedImage = *curvedResult.face(curvedResult.faces().front()).surface;
    const auto curvedProof = detail::projectedMappingResidualBound(source, sourceFace, curvedTargets, options,
        Frame3(), curvedImage, {-1., 1.}, {-1., 1.}, budget);
    FK_CHECK(curvedProof.status == detail::SurfaceMappingBoundStatus::Certified && curvedProof.upperBound <= budget);
    FK_CHECK(curvedProof.upperBound <= deviation);
    for (double u : {-.75, -.25, 0., .25, .75}) for (double v : {-.75, .25, .75}) {
        const auto local = options.sourcePlane.toLocal(Vec3(u, v, relief * u * u));
        const Vec3 contact(local.x(), local.y(), k * local.x() * local.y());
        const auto expected = contact + local.z() * normalized(Vec3(-k * local.y(), -k * local.x(), 1.));
        FK_CHECK(distance(expected, curvedImage.point(u, v)) <= deviation + 1e-12);
    }

    // Rotate the graph's height as usual in Z but omit its contribution in Y.
    const std::vector<double> knots{-1., -1., -1., -1., 1., 1., 1., 1.};
    const std::array<double, 4> q{-1., -1./3., 1./3., 1.}, z{1., -1./3., -1./3., 1.};
    poles.clear();
    for (std::size_t i = 0; i < q.size(); ++i) for (double v : q) {
        auto local = options.sourcePlane.toLocal(Vec3(q[i], v, relief * z[i]));
        local[1] = options.sourcePlane.yDir().y() * v;
        poles.push_back(local);
    }
    const BSplineSurface missingShift(3, 3, knots, knots, 4, 4, poles);
    FK_CHECK(distance(missingShift.point(.75, .5),
        options.sourcePlane.toLocal(Vec3(.75, .5, relief * .75 * .75))) > budget);
    const auto lost = detail::projectedMappingResidualBound(source, sourceFace, targets, options,
        Frame3(), missingShift, {-1., 1.}, {-1., 1.}, budget);
    FK_CHECK(lost.status == detail::SurfaceMappingBoundStatus::Failed);
}

FK_TEST(MappingGlobalCoupledInclinedSourceOnRationalChart) {
    const auto saddle = [](bool quadratic, double scale) {
        const auto coordinates = quadratic ? std::vector<double>{-1., 0., 1.} : std::vector<double>{-1., 1.};
        const auto square = std::array<double, 3>{1., -1., 1.};
        std::vector<Vec3> poles;
        for (std::size_t i = 0; i < coordinates.size(); ++i) for (std::size_t j = 0; j < coordinates.size(); ++j) {
            const double u = coordinates[i], v = coordinates[j];
            const double h = u * v + (quadratic ? .5 * (square[i] - square[j]) : 0.);
            poles.emplace_back(u, v, scale * h);
        }
        const int degree = quadratic ? 2 : 1;
        std::vector<double> knots(degree + 1, -1.);
        knots.insert(knots.end(), degree + 1, 1.);
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(degree, degree, knots, knots,
            degree + 1, degree + 1, poles));
    };
    auto options = wrapOptions();
    options.sourcePlane = Frame3({}, {.125, -.125, 1.}, {1., 0., 0.});
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const auto &frame = options.sourcePlane;
    for (bool quadratic : {false, true}) {
        const double relief = quadratic ? 1. / 16384. : 1. / 8192.;
        const auto source = saddle(quadratic, relief);
        const auto face = source.faces().front();
        const auto local = [&](double u, double v) {
            const double h = u * v + (quadratic ? .5 * (u * u - v * v) : 0.);
            return frame.toLocal(Vec3(u, v, relief * h));
        };
        const auto point = local(.75, .625);
        const auto affine = frame.toLocal(Vec3(.75, .625, 0.));
        FK_CHECK(std::abs(point.x() - affine.x()) > 10. * budget);
        FK_CHECK(std::abs(point.y() - affine.y()) > 10. * budget);

        for (double k : {0., 1. / 32768.}) {
            const auto patch = [&](double left, double right, bool rational) {
                std::vector<Vec3> poles;
                for (double x : {left, right}) for (double y : {-2., 2.})
                    poles.emplace_back(x, y, k * x * y);
                return rectangularSplinePatch(std::make_shared<BSplineSurface>(1, 1,
                    std::vector<double>{left,left,right,right}, std::vector<double>{-2.,-2.,2.,2.},
                    2, 2, poles, rational ? std::vector<double>{1.,1.,2.,2.} : std::vector<double>{}));
            };
            const auto left = patch(-2., 0., false), right = patch(0., 2., true);
            const std::vector<SurfaceTargetFace> targets{{&left,left.faces().front()}, {&right,right.faces().front()}};
            const auto &target = *right.face(right.faces().front()).surface;
            FK_CHECK(std::abs(target.point(1., 0.).x() - 1.) > .1);
            double deviation = -1.;
            BodyHistory history;
            const auto wrapped = wrapBodyOnFaces(source, targets, options, &history, &deviation);
            FK_CHECK(wrapped.isSheet() && wrapped.faces().size() == 1 && checkBody(wrapped, {true,true}).empty());
            if (wrapped.faces().size() != 1) continue;
            checkFaceOrigins(source, wrapped, history);
            const auto &image = *wrapped.face(wrapped.faces().front()).surface;
            const auto proof = detail::projectedMappingResidualBound(source, face, targets,
                options, Frame3(), image, {-1., 1.}, {-1., 1.}, budget);
            FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
            FK_CHECK(proof.upperBound <= deviation);
            for (double u : {-.875, -.25, .25, .875}) for (double v : {-.75, .375, .75}) {
                const auto p = local(u, v);
                const auto normal = normalized(Vec3(-k * p.y(), -k * p.x(), 1.));
                const Vec3 expected = Vec3(p.x(), p.y(), k * p.x() * p.y()) + p.z() * normal;
                FK_CHECK(distance(expected, image.point(u, v)) <= deviation + 1e-12);
            }
            if (k != 0.) continue;

            const std::vector<double> knots{-1.,-1.,-1.,-1.,1.,1.,1.,1.};
            std::vector<Vec3> poles;
            const std::array<double, 4> q{-1., -1./3., 1./3., 1.}, square{1., -1./3., -1./3., 1.};
            for (std::size_t i = 0; i < q.size(); ++i) for (std::size_t j = 0; j < q.size(); ++j) {
                const double u = q[i], v = q[j];
                const auto p = frame.toLocal(Vec3(u, v, 0.));
                const double h = u * v + (quadratic ? .5 * (square[i] - square[j]) : 0.);
                poles.emplace_back(p.x(), p.y(), frame.toLocal(Vec3(u, v, relief * h)).z());
            }
            const BSplineSurface lostShift(3, 3, knots, knots, 4, 4, poles);
            const auto lost = detail::projectedMappingResidualBound(source, face, targets,
                options, Frame3(), lostShift, {-1., 1.}, {-1., 1.}, budget);
            FK_CHECK(lost.status == detail::SurfaceMappingBoundStatus::Failed);
            const auto folded = saddle(quadratic, 16.);
            const auto unresolved = detail::projectedMappingResidualBound(folded, folded.faces().front(), targets,
                options, Frame3(), lostShift, {-1., 1.}, {-1., 1.}, budget);
            FK_CHECK(unresolved.status == detail::SurfaceMappingBoundStatus::Unsupported);
        }
    }
}

FK_TEST(MappingGlobalCubicAndSteepInclinedSource) {
    const std::vector<double> knots{-1.5,-1.5,-1.5,-1.5,1.5,1.5,1.5,1.5};
    const std::array<double, 4> coordinates{-1.5, -.5, .5, 1.5};
    const std::array<double, 4> cube{-3.375, 3.375, -3.375, 3.375};
    const std::array<double, 4> square{2.25, -.75, -.75, 2.25};
    constexpr double relief = 1. / 524288.;
    auto options = wrapOptions();
    options.sourcePlane = Frame3({}, {.125, -.125, 1.}, {1., 0., 0.});
    const auto &frame = options.sourcePlane;
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    for (const double slope : {0., 6.}) {
        const double curvature = slope == 0. ? 1. / 16777216. : 0.;
        const double extent = slope == 0. ? 2. : 4.;
        const auto patch = [&](double left, double right, bool rational) {
            std::vector<Vec3> poles;
            for (double x : {left, right}) for (double y : {-extent, extent})
                poles.emplace_back(x, y, curvature * x * y);
            return rectangularSplinePatch(std::make_shared<BSplineSurface>(1, 1,
                std::vector<double>{left,left,right,right}, std::vector<double>{-extent,-extent,extent,extent},
                2, 2, poles, rational ? std::vector<double>{1.25,1.25,1.,1.} : std::vector<double>{}));
        };
        const auto left = patch(-extent, 0., false), right = patch(0., extent, true);
        const std::vector<SurfaceTargetFace> targets{{&left,left.faces().front()}, {&right,right.faces().front()}};
        const auto &target = *right.face(right.faces().front()).surface;
        FK_CHECK(std::abs(target.point(.5 * extent, 0.).x() - .5 * extent) > .05);

        std::vector<Vec3> poles, wrongPoles;
        for (std::size_t i = 0; i < coordinates.size(); ++i) for (std::size_t j = 0; j < coordinates.size(); ++j) {
            const double u = coordinates[i], v = coordinates[j], plane = slope * (v - u);
            const double z = plane + relief * (cube[i] + u * square[j]);
            poles.emplace_back(u, v, z);
            const auto p = frame.toLocal(Vec3(u, v, plane));
            wrongPoles.emplace_back(p.x(), p.y(), frame.toLocal(Vec3(u, v, z)).z());
        }
        const auto source = rectangularSplinePatch(std::make_shared<BSplineSurface>(3, 3,
            knots, knots, 4, 4, poles));
        const auto face = source.faces().front();
        const auto exactPoint = [&](double u, double v) {
            const auto p = frame.toLocal(Vec3(u, v, slope * (v - u) + relief * (u * u * u + u * v * v)));
            const auto normal = normalized(Vec3(-curvature * p.y(), -curvature * p.x(), 1.));
            return Vec3(p.x(), p.y(), curvature * p.x() * p.y()) + p.z() * normal;
        };
        if (slope != 0.) {
            // In world XY, the uncentered inverse has shift (-1/8,+1/8).
            // The directional derivative of the leading plane is 1.5.
            FK_CHECK(.25 * slope > 1.);
            const BSplineSurface lostRelief(3, 3, knots, knots, 4, 4, wrongPoles);
            FK_CHECK(distance(lostRelief.point(1.25, 1.), exactPoint(1.25, 1.)) > 10. * budget);
            const auto wrong = detail::projectedMappingResidualBound(source, face, targets,
                options, Frame3(), lostRelief, {-1.5,1.5}, {-1.5,1.5}, budget);
            FK_CHECK(wrong.status == detail::SurfaceMappingBoundStatus::Failed);
        }
        double deviation = -1.;
        BodyHistory history;
        const auto wrapped = wrapBodyOnFaces(source, targets, options, &history, &deviation);
        FK_CHECK(wrapped.isSheet() && wrapped.faces().size() == 1 && checkBody(wrapped, {true,true}).empty());
        if (wrapped.faces().size() != 1) continue;
        checkFaceOrigins(source, wrapped, history);
        const auto &image = *wrapped.face(wrapped.faces().front()).surface;
        const auto proof = detail::projectedMappingResidualBound(source, face, targets,
            options, Frame3(), image, {-1.5,1.5}, {-1.5,1.5}, budget);
        FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
        FK_CHECK(proof.upperBound <= deviation);
        for (const double u : {-1.25, -.25, .75, 1.25}) for (const double v : {-1., .125, 1.})
            FK_CHECK(distance(exactPoint(u, v), image.point(u, v)) <= deviation + 1e-12);
    }
}

namespace {
void checkForwardSourceOnRationalCharts(int supportDegree, bool joined = false, bool splitJoin = false) {
    const bool squareX = joined || supportDegree == 4, squareY = supportDegree == 4 || (!joined && supportDegree == 3);
    const bool constantTransverse = joined && supportDegree == 2;
    const auto panel = [&](double lo, double hi, bool rational, double curvature, double level = 0., double slope = 0.,
                           double vLo = -5., double vHi = 5.) {
        const int pu = squareX ? 2 : 1, pv = squareY ? 2 : 1;
        const std::array<double, 3> x{lo, .5 * (lo + hi), hi}, y{vLo, .5 * (vLo + vHi), vHi};
        const std::array<double, 3> xx{lo * lo, lo * hi, hi * hi}, yy{vLo * vLo, vLo * vHi, vHi * vHi};
        const std::array<double, 3> weight{1., 2., 4.};
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i <= pu; ++i) for (int j = 0; j <= pv; ++j) {
            const double px = x[squareX ? i : 2 * i], py = y[squareY ? j : 2 * j];
            const double transverse = squareY ? yy[j] : constantTransverse ? 1. : py;
            poles.emplace_back(px, py, level + slope * px + curvature * (squareX ? xx[i] : px) * transverse);
            if (rational) weights.push_back(squareX ? weight[i] : (i == 0 ? 1.25 : 1.));
        }
        std::vector<double> ku(pu + 1, lo), kv(pv + 1, vLo);
        ku.insert(ku.end(), pu + 1, hi);
        kv.insert(kv.end(), pv + 1, vHi);
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(pu, pv, ku, kv, pu + 1, pv + 1, poles, weights));
    };
    auto options = wrapOptions();
    options.sourcePlane = Frame3({}, {.125, joined ? 0. : -.125, 1.}, {1., 0., 0.});
    options.normalOffset = joined ? 0. : .125;
    const auto &frame = options.sourcePlane;
    const Vec3 offset(0., 0., options.normalOffset);
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    constexpr Interval domain{-1.5, 1.5};
    const auto knots = [domain](int degree) {
        std::vector<double> out(degree + 1, domain.lo);
        out.insert(out.end(), degree + 1, domain.hi);
        return out;
    };
    const std::array<double, 4> cubicUV{-1.5, -.5, .5, 1.5};
    const std::array<double, 4> cubed{-3.375, 3.375, -3.375, 3.375};
    const auto sourcePatch = [&](bool quartic, bool folded = false) {
        const int degree = quartic ? 4 : 3;
        std::vector<Vec3> poles;
        for (int i = 0; i <= degree; ++i) for (double v : {domain.lo, domain.hi}) {
            const double u = quartic ? domain.lo + .75 * i : cubicUV[i];
            const double h = quartic ? (i % 2 ? -1. : 1.) * 5.0625 / 8388608. :
                (folded ? 1. : -1.) * (3. * cubed[i] + 2. * u);
            poles.emplace_back(u, v, h);
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(degree, 1, knots(degree), knots(1),
            degree + 1, 2, poles));
    };
    std::vector<Vec3> noRelief;
    for (double u : cubicUV) for (double v : cubicUV) noRelief.push_back(frame.toLocal(Vec3(u, v, 0.)) + offset);
    const BSplineSurface wrongImage(3, 3, knots(3), knots(3), 4, 4, noRelief);
    for (bool quartic : {false, true}) {
        const double curvature = supportDegree == 0 ? 0. : supportDegree == 2
            ? (quartic ? 1. / 131072. : 1. / 8388608.)
            : (quartic ? 1. / 1048576. : 1. / 134217728.);
        const double leftCurvature = joined ? .5 * curvature : curvature;
        const auto left = panel(-5., 0., false, leftCurvature);
        const auto right = panel(0., 5., true, curvature, 0., 0., -5., splitJoin ? 0. : 5.);
        const auto upper = splitJoin ? std::optional<Body>(panel(0., 5., true, curvature, 0., 0., 0., 5.)) : std::nullopt;
        std::vector<SurfaceTargetFace> targets{{&left,left.faces().front()}, {&right,right.faces().front()}};
        if (upper) targets.push_back({&*upper, upper->faces().front()});
        const auto &target = *right.face(right.faces().front()).surface;
        FK_CHECK(std::abs(target.point(2.5, 0.).x() - 2.5) > .1);
        if (supportDegree != 0) FK_CHECK(std::abs(target.point(2.5, 3.).z()) > budget);
        const auto source = sourcePatch(quartic);
        const auto face = source.faces().front();
        const auto expected = [&](double u, double v) {
            const double h = quartic ? u * u * u * u / 8388608. : -3. * u * u * u - 2. * u;
            const auto p = frame.toLocal(Vec3(u, v, h));
            const double x = p.x(), y = p.y();
            const double k = x < 0. ? leftCurvature : curvature;
            const double gx = squareX ? x * x : x, gy = squareY ? y * y : constantTransverse ? 1. : y;
            const auto normal = normalized(Vec3(-k * (squareX ? 2. * x : 1.) * gy,
                -k * gx * (squareY ? 2. * y : constantTransverse ? 0. : 1.), 1.));
            return Vec3(x, y, k * gx * gy) + (p.z() + options.normalOffset) * normal;
        };
        FK_CHECK(distance(wrongImage.point(1.25, .25), expected(1.25, .25)) > budget);
        const auto wrong = detail::projectedMappingResidualBound(source, face, targets, options, Frame3(),
            wrongImage, domain, domain, budget);
        FK_CHECK(wrong.status == detail::SurfaceMappingBoundStatus::Failed);
        if (!quartic) {
            // The directional derivative k·grad(z) reaches 89/32 with
            // k=(-1/8,+1/8). Removing the tangent at the center leaves
            // a maximum of 81/40, even after rescaling the shift.
            const double cubicRate = 9. * domain.hi * domain.hi;
            FK_CHECK((cubicRate + 2.) / 8. > 1. && cubicRate / 10. > 1.);
            const auto folded = sourcePatch(false, true);
            const auto rejected = detail::projectedMappingResidualBound(folded, folded.faces().front(), targets,
                options, Frame3(), wrongImage, domain, domain, budget);
            FK_CHECK(rejected.status == detail::SurfaceMappingBoundStatus::Unsupported);
        } else {
            const auto lifted = panel(0., 5., true, curvature, .01);
            const std::vector<SurfaceTargetFace> differentLevels{{&left,left.faces().front()},
                {&lifted,lifted.faces().front()}};
            const auto rejected = detail::projectedMappingResidualBound(source, face, differentLevels, options,
                Frame3(), wrongImage, domain, domain, budget);
            FK_CHECK(rejected.status == detail::SurfaceMappingBoundStatus::Unsupported);
        }
        if (joined) {
            const auto crease = panel(0., 5., true, curvature, 0., 1. / 1024., -5., splitJoin ? 0. : 5.);
            const auto gap = panel(.125, 5.125, true, curvature, 0., 0., -5., splitJoin ? 0. : 5.);
            for (const auto *invalid : {&crease, &gap}) {
                std::vector<SurfaceTargetFace> brokenJoin{{&left,left.faces().front()},
                    {invalid,invalid->faces().front()}};
                if (upper) brokenJoin.push_back({&*upper, upper->faces().front()});
                const auto rejected = detail::projectedMappingResidualBound(source, face, brokenJoin, options,
                    Frame3(), wrongImage, domain, domain, budget);
                FK_CHECK(rejected.status == detail::SurfaceMappingBoundStatus::Unsupported);
            }
        }
        double deviation = -1.;
        BodyHistory history;
        const auto wrapped = wrapBodyOnFaces(source, targets, options, &history, &deviation);
        FK_CHECK(wrapped.isSheet() && wrapped.faces().size() == 1 && checkBody(wrapped, {true,true}).empty());
        if (wrapped.faces().size() != 1) continue;
        checkFaceOrigins(source, wrapped, history);
        const auto &image = *wrapped.face(wrapped.faces().front()).surface;
        const auto proof = detail::projectedMappingResidualBound(source, face, targets, options, Frame3(),
            image, domain, domain, budget);
        FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
        FK_CHECK(proof.upperBound <= deviation);
        if (joined) {
            const std::vector<SurfaceTargetFace> reversed{targets.rbegin(), targets.rend()};
            const auto reverse = detail::projectedMappingResidualBound(source, face, reversed, options, Frame3(),
                image, domain, domain, budget);
            FK_CHECK(reverse.status == detail::SurfaceMappingBoundStatus::Certified && reverse.upperBound <= budget);
        }
        for (double u : {-1.25, -.5, .125, .625, 1.25}) for (double v : {-1., .125, 1.})
            FK_CHECK(distance(expected(u, v), image.point(u, v)) <= deviation + 1e-12);
    }
}
}

FK_TEST(MappingGlobalForwardSourceOnCoplanarRationalCharts) {
    checkForwardSourceOnRationalCharts(0);
}

FK_TEST(MappingGlobalForwardSourceOnCurvedRationalCharts) {
    checkForwardSourceOnRationalCharts(2);
}

FK_TEST(MappingGlobalForwardSourceOnHigherDegreeCharts) {
    checkForwardSourceOnRationalCharts(3);
    checkForwardSourceOnRationalCharts(4);
}

FK_TEST(MappingGlobalForwardQuarticSourceOnQuinticCharts) {
    constexpr double relief = 1. / 16777216.;
    constexpr Interval domain{-1., 1.};
    const std::vector<double> ku{-1., -1., -1., -1., -1., 1., 1., 1., 1., 1.};
    const std::vector<double> kv{-1., -1., 1., 1.};
    std::vector<Vec3> poles;
    for (int i = 0; i <= 4; ++i) for (double v : {-1., 1.})
        poles.emplace_back(-1. + .5 * i, v, i % 2 ? -relief : relief);
    const auto source = rectangularSplinePatch(std::make_shared<BSplineSurface>(4, 1, ku, kv, 5, 2, poles));
    const auto left = quinticOverlapPanel(-2., 2., 1., false), right = quinticOverlapPanel(-.5, 3.5, 1., true);
    FK_CHECK(checkBody(source, {true, true}).empty());
    const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    auto options = wrapOptions();
    options.sourcePlane = Frame3({}, {.125, -.125, 1.}, {1., 0., 0.});
    options.normalOffset = .0625;
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const auto expected = [&](double u, double v) {
        const auto p = options.sourcePlane.toLocal(Vec3(u, v, relief * u * u * u * u));
        const double x = p.x(), y = p.y(), native = x - quinticShear * y * y;
        const double dx = 2. * quinticHeightScale * native * y;
        const double dy = quinticHeightScale * (native * native - 4. * quinticShear * native * y * y);
        const auto normal = normalized(Vec3(-dx, -dy, 1.));
        return Vec3(x, y, quinticHeightScale * native * native * y) + (p.z() + options.normalOffset) * normal;
    };

    double deviation = -1.;
    const auto wrapped = wrapBodyOnFaces(source, targets, options, nullptr, &deviation);
    FK_CHECK(wrapped.isSheet() && wrapped.faces().size() == 1 && checkBody(wrapped, {true, true}).empty());
    if (wrapped.faces().size() != 1) return;
    const auto *image = dynamic_cast<const BSplineSurface *>(wrapped.face(wrapped.faces().front()).surface.get());
    FK_CHECK(image && !image->isRational());
    if (!image || image->isRational()) return;
    const auto prove = [&](const Surface &carrier) {
        return detail::projectedMappingResidualBound(source, source.faces().front(), targets, options,
            Frame3(), carrier, domain, domain, budget);
    };
    const auto proof = prove(*image);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
    FK_CHECK(proof.upperBound <= deviation);
    for (double u : {-.75, 0., .75}) for (double v : {-.75, 0., .75})
        FK_CHECK(distance(image->point(u, v), expected(u, v)) <= deviation + 1e-12);

    // This carrier preserves the topology and all parameter spans, but
    // moves the geometry away from the physical support and normal offset.
    poles.clear();
    for (int i = 0; i < image->uPoleCount(); ++i) for (int j = 0; j < image->vPoleCount(); ++j)
        poles.push_back(image->pole(i, j) + Vec3(0., 0., 1. / 65536.));
    const BSplineSurface wrong(image->uDegree(), image->vDegree(), image->uKnots(), image->vKnots(),
                              image->uPoleCount(), image->vPoleCount(), poles);
    FK_CHECK(distance(wrong.point(.75, .75), expected(.75, .75)) > budget);
    FK_CHECK(prove(wrong).status == detail::SurfaceMappingBoundStatus::Failed);
}

FK_TEST(MappingGlobalForwardQuinticSourceOnQuarticCharts) {
    constexpr Interval domain{-1.25, 1.25};
    constexpr double curvature = 1. / 8388608., relief = 1. / 33554432.;
    constexpr double endHeight = relief * 3125. / 1024.;
    std::vector<double> ku(6, domain.lo);
    ku.insert(ku.end(), 6, domain.hi);
    const std::vector<double> kv{domain.lo, domain.lo, domain.hi, domain.hi};
    std::vector<Vec3> poles;
    for (int i = 0; i <= 5; ++i) for (double v : {domain.lo, domain.hi})
        poles.emplace_back(domain.lo + .5 * i, v, i % 2 ? endHeight : -endHeight);
    const auto source = rectangularSplinePatch(std::make_shared<BSplineSurface>(5, 1, ku, kv, 6, 2, poles));
    FK_CHECK(checkBody(source, {true, true}).empty());

    const auto panel = [](double lo, double hi, bool rational) {
        const std::array<double, 3> x{lo, .5 * (lo + hi), hi}, xx{lo * lo, lo * hi, hi * hi};
        const std::array<double, 3> y{-4., 0., 4.}, yy{16., -16., 16.}, weight{1., 2., 4.};
        std::vector<Vec3> points;
        std::vector<double> weights;
        for (int u = 0; u < 3; ++u) for (int v = 0; v < 3; ++v) {
            points.emplace_back(x[u], y[v], curvature * xx[u] * yy[v]);
            if (rational) weights.push_back(weight[u]);
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(2, 2,
            std::vector<double>{lo, lo, lo, hi, hi, hi}, std::vector<double>{-4., -4., -4., 4., 4., 4.},
            3, 3, points, weights));
    };
    const auto left = panel(-4., 0., false), right = panel(0., 4., true);
    const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    auto options = wrapOptions();
    options.sourcePlane = Frame3({}, {.125, -.125, 1.}, {1., 0., 0.});
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const auto expected = [&](double u, double v) {
        const auto p = options.sourcePlane.toLocal(Vec3(u, v, relief * u * u * u * u * u));
        const double x = p.x(), y = p.y();
        const auto normal = normalized(Vec3(-2. * curvature * x * y * y, -2. * curvature * x * x * y, 1.));
        return Vec3(x, y, curvature * x * x * y * y) + p.z() * normal;
    };
    double deviation = -1.;
    const auto result = wrapBodyOnFaces(source, targets, options, nullptr, &deviation);
    FK_CHECK(result.isSheet() && result.faces().size() == 1 && checkBody(result, {true, true}).empty());
    if (result.faces().size() != 1) return;
    const auto *image = dynamic_cast<const BSplineSurface *>(result.face(result.faces().front()).surface.get());
    FK_CHECK(image && !image->isRational());
    if (!image || image->isRational()) return;
    const auto prove = [&](const Surface &carrier) {
        return detail::projectedMappingResidualBound(source, source.faces().front(), targets, options,
            Frame3(), carrier, domain, domain, budget);
    };
    const auto proof = prove(*image);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
    FK_CHECK(proof.upperBound <= deviation);
    for (double u : {-.875, 0., .875}) for (double v : {-.875, 0., .875})
        FK_CHECK(distance(image->point(u, v), expected(u, v)) <= deviation + 1e-12);

    poles.clear();
    for (int i = 0; i < image->uPoleCount(); ++i) for (int j = 0; j < image->vPoleCount(); ++j)
        poles.push_back(image->pole(i, j) + Vec3(0., 0., 1. / 65536.));
    const BSplineSurface wrong(image->uDegree(), image->vDegree(), image->uKnots(), image->vKnots(),
                              image->uPoleCount(), image->vPoleCount(), poles);
    FK_CHECK(prove(wrong).status == detail::SurfaceMappingBoundStatus::Failed);
}

FK_TEST(MappingGlobalForwardSourceOnJoinedQuadraticCharts) {
    checkForwardSourceOnRationalCharts(2, true);
}

FK_TEST(MappingGlobalForwardSourceOnJoinedCubicCharts) {
    checkForwardSourceOnRationalCharts(3, true);
}

FK_TEST(MappingGlobalForwardSourceOnCubicTJunction) {
    checkForwardSourceOnRationalCharts(3, true, true);
}

FK_TEST(MappingGlobalManyInactiveTargetSpans) {
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());

    // X is monotone but not affine in U. Y=V and Z=0, so the projected
    // surface is the plane exactly, regardless of the number of V knots.
    const auto panel = [](double lo, double hi) {
        const std::vector<double> u{lo, lo, lo, hi, hi, hi};
        const std::vector<double> breaks = [] {
            std::vector<double> values;
            for (int y = -9000; y <= 2; ++y) values.push_back(double(y));
            return values;
        }();
        std::vector<double> v{breaks.front()};
        v.insert(v.end(), breaks.begin(), breaks.end());
        v.push_back(breaks.back());
        std::vector<Vec3> poles;
        for (double x : {lo, .5 * (lo + hi) + .125, hi})
            for (double y : breaks) poles.emplace_back(x, y, 0.);
        return rectangularSplinePatch(
            std::make_shared<BSplineSurface>(2, 1, u, v, 3, int(breaks.size()), std::move(poles)));
    };
    const auto left = panel(-2., 0.), right = panel(0., 2.);
    std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    const std::vector<double> knots{-1., -1., -1., -1., 1., 1., 1., 1.};
    std::vector<Vec3> poles;
    for (double u : {-1., -1. / 3., 1. / 3., 1.})
        for (double v : {-1., -1. / 3., 1. / 3., 1.}) poles.emplace_back(u, v, 0.);
    const BSplineSurface flat(3, 3, knots, knots, 4, 4, poles);
    // Put the violating witness strictly inside a span and the source
    // rectangle. Keep the flat proof exactly on knots at Y=±1.
    auto raisedOptions = options;
    raisedOptions.shift = {0., .25};
    for (auto &pole : poles) {
        pole[1] += raisedOptions.shift.y();
        pole[2] = 2. * budget;
    }
    const BSplineSurface raised(3, 3, knots, knots, 4, 4, poles);
    const auto proof = [&](const BSplineSurface &image, const SurfaceWrapOptions &wrap) {
        return detail::projectedMappingResidualBound(source, source.faces().front(), targets,
            wrap, Frame3(), image, {-1., 1.}, {-1., 1.}, budget);
    };
    for (int direction = 0; direction < 2; ++direction) {
        const auto accepted = proof(flat, options);
        FK_CHECK(accepted.status == detail::SurfaceMappingBoundStatus::Certified);
        FK_CHECK(accepted.upperBound <= budget);
        FK_CHECK(proof(raised, raisedOptions).status == detail::SurfaceMappingBoundStatus::Failed);
        std::reverse(targets.begin(), targets.end());
    }
}

FK_TEST(MappingGlobalHeightReferenceWithUnrepresentableUnitEndpoint) {
    constexpr double origin = 0x1p-54;
    const auto panel = [](double lo, double hi) {
        std::vector<Vec3> poles;
        const std::array<double, 3> x{{lo, .5 * (lo + hi), hi}};
        const std::array<double, 3> xSquared{{lo * lo, lo * hi, hi * hi}};
        for (int i = 0; i < 3; ++i)
            for (double y : {-.25, .25})
                poles.emplace_back(origin + x[i], y, xSquared[i] / 64.);
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(2, 1,
            std::vector<double>{lo, lo, lo, hi, hi, hi}, std::vector<double>{-.25, -.25, .25, .25},
            3, 2, std::move(poles)));
    };
    const auto left = panel(0., .125), right = panel(.125, .25);
    constexpr Interval u{.03125, .21875}, v{-.125, .125};
    // The degree-four, planar source goes through the same forward
    // certificate as a high-degree relief, with exact X=U and Y=V.
    std::vector<Vec3> base;
    for (int i = 0; i <= 4; ++i)
        for (double y : {v.lo, v.hi})
            base.emplace_back(u.lo + u.length() * i / 4., y, 0.);
    const auto source = rectangularSplinePatch(std::make_shared<BSplineSurface>(4, 1,
        std::vector<double>{u.lo,u.lo,u.lo,u.lo,u.lo,u.hi,u.hi,u.hi,u.hi,u.hi},
        std::vector<double>{v.lo,v.lo,v.hi,v.hi}, 5, 2, std::move(base)));
    const auto options = wrapOptions();
    const Frame3 chart({origin, 0., 0.}, {0., 0., 1.}, {1., 0., 0.});
    const double cap = .2 * std::min(options.tolerance, linearResolution());
    const auto image = [&](double lift) {
        std::vector<Vec3> poles;
        const double a = u.lo, d = u.length();
        for (int i = 0; i <= 3; ++i) for (int j = 0; j <= 3; ++j) {
            const double height = (a * a + 2. * a * d * i / 3. + d * d * i * (i - 1) / 6.) / 64.;
            poles.emplace_back(origin + a + d * i / 3., v.lo + v.length() * j / 3., height + lift);
        }
        return BSplineSurface(3, 3, {u.lo,u.lo,u.lo,u.lo,u.hi,u.hi,u.hi,u.hi},
            {v.lo,v.lo,v.lo,v.lo,v.hi,v.hi,v.hi,v.hi}, 4, 4, std::move(poles));
    };
    const auto correct = image(0.), wrong = image(4. * cap);
    FK_CHECK(distance(correct.point(.125, .0625),
                      Vec3(origin + .125, .0625, .125 * .125 / 64.)) < 1e-15);
    FK_CHECK(distance(wrong.point(.125, .0625), correct.point(.125, .0625)) > cap);
    std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    const auto prove = [&](const Surface &candidate) {
        return detail::projectedMappingResidualBound(source, source.faces().front(), targets,
            options, chart, candidate, u, v, cap);
    };
    const auto accepted = prove(correct);
    FK_CHECK(accepted.status == detail::SurfaceMappingBoundStatus::Certified && accepted.upperBound <= cap);
    FK_CHECK(prove(wrong).status == detail::SurfaceMappingBoundStatus::Failed);
}

FK_TEST(MappingGlobalManyRationalLinearProjectionSpans) {
    constexpr Interval domain{-.125, .125};
    constexpr double budget = 2e-8;
    const auto source = makePlaneSheet(Frame3(), domain.hi);
    const auto chart = [](double lo, double hi, int spans, bool folded = false, bool raised = false) {
        std::vector<double> v{-1.};
        for (int j = 0; j < spans; ++j) v.push_back(-1. + 2. * j / 256.);
        if (spans == 257) v.back() = 1. - 1. / 512.;
        v.insert(v.end(), 2, 1.);
        const int nv = int(v.size()) - 2;
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (double x : {lo, hi}) for (int j = 0; j < nv; ++j) {
            double y = 1.5 * v[j + 1] + .125;
            // The last two spans are outside the source footprint.
            if (folded && j == nv - 2) y += .03125;
            const double z = raised && j == nv - 2 ? .125 : 0.;
            poles.emplace_back(x, y, z);
            weights.push_back(j % 2 ? 1.125 : 1.);
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(1, 1,
            std::vector<double>{lo, lo, hi, hi}, v, 2, nv, poles, weights));
    };
    const auto proveWith = [&](const Body &left, const Body &right, const Surface &image) {
        const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
        return detail::projectedMappingResidualBound(source, source.faces().front(), targets,
            wrapOptions(), Frame3(), image, domain, domain, budget);
    };
    const auto image = [&](double lift) {
        const std::vector<double> k{domain.lo,domain.lo,domain.lo,domain.lo,domain.hi,domain.hi,domain.hi,domain.hi};
        std::vector<Vec3> poles;
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
            poles.emplace_back(domain.lo + domain.length() * i / 3., domain.lo + domain.length() * j / 3., lift);
        return BSplineSurface(3, 3, k, k, 4, 4, poles);
    };
    const auto valid = image(0.), displaced = image(4. * budget);
    const auto left = chart(-1., 0., 257), right = chart(0., 1., 257);
    for (const auto *first : {&left, &right}) {
        const auto &second = first == &left ? right : left;
        const auto bound = proveWith(*first, second, valid);
        FK_CHECK(bound.status == detail::SurfaceMappingBoundStatus::Certified && bound.upperBound <= budget);
        FK_CHECK(proveWith(*first, second, displaced).status == detail::SurfaceMappingBoundStatus::Failed);
    }
    const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    double deviation = -1.;
    const auto wrapped = wrapBodyOnFaces(source, targets, wrapOptions(), nullptr, &deviation);
    FK_CHECK(wrapped.isSheet() && wrapped.faces().size() == 1 && checkBody(wrapped, {true, true}).empty());
    FK_CHECK(deviation >= 0. && deviation <= budget);
    const auto folded = chart(-1., 0., 257, true);
    FK_CHECK(proveWith(folded, right, valid).status != detail::SurfaceMappingBoundStatus::Certified);
    const auto raised = chart(-1., 0., 257, false, true);
    const auto locallyFlat = proveWith(raised, right, valid);
    FK_CHECK(locallyFlat.status == detail::SurfaceMappingBoundStatus::Certified && locallyFlat.upperBound <= budget);
}

FK_TEST(MappingGlobalManyCoupledBilinearRationalProjectionSpans) {
    constexpr Interval domain{-.125, .125};
    constexpr double budget = 2e-8;
    const auto source = makePlaneSheet(Frame3(), domain.hi);
    enum class Chart {
        Regular, Folded, NonseparableWeights, NonseparableDense, NonseparableInclined, InclinedDifferentHeight,
        FlatY, NearHorizon, QuadraticU, QuadraticMultiU, QuadraticFolded
    };
    const auto chart = [](double lo, double hi, int spans, Chart kind = Chart::Regular) {
        std::vector<double> v{-1.};
        for (int j = 0; j < spans - 1; ++j) v.push_back(-1. + 2. * j / (spans - 1));
        v.insert(v.end(), {1. - 1. / (2. * (spans - 1)), 1., 1.});
        const int nv = int(v.size()) - 2;
        const bool inclined = kind == Chart::NonseparableInclined || kind == Chart::InclinedDifferentHeight;
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (double x : {lo, hi}) for (int j = 0; j < nv; ++j) {
            const double y = kind == Chart::FlatY && j == nv - 2 ? v[j] : v[j + 1];
            double px = x == 0. ? 0. : x + y / 16.;
            double weight = (j % 2 ? 1.125 : 1.) * (x == 0. ? 1. : 1.0625);
            const bool varyingRatio = kind == Chart::NonseparableDense || inclined;
            if (varyingRatio && x != 0. && j % 3 == 0) weight += 1. / 32.;
            // These changes are outside the source footprint.
            if (j == nv - 2 && x != 0.) {
                if (kind == Chart::Folded) px = -px;
                if (kind == Chart::NonseparableWeights || kind == Chart::Folded) weight += 1. / 1024.;
            }
            const double py = 1.5 * y + .125;
            const double height = inclined ? py / 16. + (kind == Chart::InclinedDifferentHeight ? 1. / 128. : 0.) :
                kind == Chart::NearHorizon && j == nv - 2 && x != 0. ? 1e6 : 0.;
            poles.emplace_back(px, py, height);
            weights.push_back(weight);
        }
        if (kind == Chart::QuadraticMultiU || kind == Chart::QuadraticFolded) {
            // A true second-degree spline across two U spans with a
            // simple interior knot and different weights on each row.
            std::vector<Vec3> refinedPoles;
            std::vector<double> refinedWeights;
            for (double t : {0., .125, .75, 1.}) for (int j = 0; j < nv; ++j) {
                auto p = (1. - t) * poles[j] + t * poles[nv + j];
                if (kind == Chart::QuadraticFolded && t == .125 && j == nv - 2) p[0] -= .5;
                refinedPoles.push_back(p);
                refinedWeights.push_back((1. - t) * weights[j] + t * weights[nv + j]);
            }
            return rectangularSplinePatch(std::make_shared<BSplineSurface>(2, 1,
                std::vector<double>{lo, lo, lo, (lo + hi) / 2., hi, hi, hi}, v, 4, nv, refinedPoles, refinedWeights));
        }
        if (kind == Chart::QuadraticU) {
            std::vector<Vec3> middle;
            std::vector<double> middleWeights;
            for (int j = 0; j < nv; ++j) {
                const double sum = weights[j] + weights[nv + j];
                middle.push_back((weights[j] * poles[j] + weights[nv + j] * poles[nv + j]) / sum);
                middleWeights.push_back(sum / 2.);
            }
            poles.insert(poles.begin() + nv, middle.begin(), middle.end());
            weights.insert(weights.begin() + nv, middleWeights.begin(), middleWeights.end());
            return rectangularSplinePatch(std::make_shared<BSplineSurface>(2, 1,
                std::vector<double>{lo, lo, lo, hi, hi, hi}, v, 3, nv, poles, weights));
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(1, 1,
            std::vector<double>{lo, lo, hi, hi}, v, 2, nv, poles, weights));
    };
    const auto image = [&](double lift, double slope = 0.) {
        const std::vector<double> knots{domain.lo, domain.lo, domain.lo, domain.lo,
                                        domain.hi, domain.hi, domain.hi, domain.hi};
        std::vector<Vec3> poles;
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
            const double y = domain.lo + domain.length() * j / 3.;
            poles.emplace_back(domain.lo + domain.length() * i / 3., y, lift + slope * y);
        }
        return BSplineSurface(3, 3, knots, knots, 4, 4, poles);
    };
    const auto proveWith = [&](const Body &left, const Body &right, const Surface &fit) {
        const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
        return detail::projectedMappingResidualBound(source, source.faces().front(), targets,
            wrapOptions(), Frame3(), fit, domain, domain, budget);
    };
    using Status = detail::SurfaceMappingBoundStatus;
    const auto left = chart(-1., 0., 257), right = chart(0., 1., 257);
    const auto valid = image(0.), displaced = image(4. * budget);
    for (const auto *first : {&left, &right}) {
        const auto &second = first == &left ? right : left;
        const auto bound = proveWith(*first, second, valid);
        FK_CHECK(bound.status == Status::Certified && bound.upperBound <= budget);
        FK_CHECK(proveWith(*first, second, displaced).status == Status::Failed);
    }
    const auto checkWrap = [&](const Body &a, const Body &b) {
        const std::vector<SurfaceTargetFace> targets{{&a, a.faces().front()}, {&b, b.faces().front()}};
        double deviation = -1.;
        const auto wrapped = wrapBodyOnFaces(source, targets, wrapOptions(), nullptr, &deviation);
        FK_CHECK(wrapped.isSheet() && wrapped.faces().size() == 1 && checkBody(wrapped, {true, true}).empty());
        FK_CHECK(deviation >= 0. && deviation <= budget);
    };
    checkWrap(left, right);
    FK_CHECK(proveWith(chart(-1., 0., 257, Chart::Folded), right, valid).status != Status::Certified);
    const auto oneWeightChanged = proveWith(chart(-1., 0., 257, Chart::NonseparableWeights), right, valid);
    FK_CHECK(oneWeightChanged.status == Status::Certified && oneWeightChanged.upperBound <= budget);
    FK_CHECK(proveWith(chart(-1., 0., 257, Chart::FlatY), right, valid).status != Status::Certified);
    FK_CHECK(proveWith(chart(-1., 0., 257, Chart::NearHorizon), right, valid).status != Status::Certified);
    const auto quadratic = chart(-1., 0., 257, Chart::QuadraticU);
    for (const auto *first : {&quadratic, &right}) {
        const auto &second = first == &quadratic ? right : quadratic;
        const auto result = proveWith(*first, second, valid);
        FK_CHECK(result.status == Status::Certified && result.upperBound <= budget);
        FK_CHECK(proveWith(*first, second, displaced).status == Status::Failed);
    }
    const auto multi = chart(-1., 0., 257, Chart::QuadraticMultiU);
    const auto multicell = proveWith(multi, right, valid);
    FK_CHECK(multicell.status == Status::Certified && multicell.upperBound <= budget);
    checkWrap(multi, right);
    const auto foldedQuadratic = chart(-1., 0., 257, Chart::QuadraticFolded);
    FK_CHECK(proveWith(foldedQuadratic, right, valid).status != Status::Certified);

    for (const auto kind : {Chart::Regular, Chart::NonseparableDense}) {
        const auto denseLeft = chart(-1., 0., 1025, kind), denseRight = chart(0., 1., 1025, kind);
        for (const auto *first : {&denseLeft, &denseRight}) {
            const auto &second = first == &denseLeft ? denseRight : denseLeft;
            const auto dense = proveWith(*first, second, valid);
            FK_CHECK(dense.status == Status::Certified && dense.upperBound <= budget);
        }
    }
    const auto inclinedLeft = chart(-1., 0., 1025, Chart::NonseparableInclined);
    const auto inclinedRight = chart(0., 1., 1025, Chart::NonseparableInclined);
    for (const auto *first : {&inclinedLeft, &inclinedRight}) {
        const auto &second = first == &inclinedLeft ? inclinedRight : inclinedLeft;
        const auto inclined = proveWith(*first, second, image(0., 1. / 16.));
        FK_CHECK(inclined.status == Status::Certified && inclined.upperBound <= budget);
        FK_CHECK(proveWith(*first, second, image(4. * budget, 1. / 16.)).status == Status::Failed);
    }
    checkWrap(inclinedLeft, inclinedRight);
    const auto overlapping = chart(-1., .125, 1025, Chart::NonseparableInclined);
    const auto coincident = proveWith(overlapping, inclinedRight, image(0., 1. / 16.));
    FK_CHECK(coincident.status == Status::Certified && coincident.upperBound <= budget);
    const auto differentHeight = chart(0., 1., 1025, Chart::InclinedDifferentHeight);
    FK_CHECK(proveWith(overlapping, differentHeight, image(0., 1. / 16.)).status != Status::Certified);
}

FK_TEST(MappingGlobalDenseCubicUAndCommonAffineHeight) {
    constexpr Interval domain{-.125, .125};
    constexpr double budget = 2e-8;
    const auto source = makePlaneSheet(Frame3(), domain.hi);
    const auto chart = [](double lo, double hi, int spans, int pv, bool folded, bool inclined,
                          double lift = 0., double interiorYShift = 0., double topYShift = 0.,
                          double transverseShear = 0.) {
        std::vector<double> v(pv, -1.);
        for (int j = 0; j < spans - 1; ++j) v.push_back(-1. + 2. * j / (spans - 1));
        v.push_back(1. - 1. / (2. * (spans - 1)));
        v.insert(v.end(), pv + 1, 1.);
        const int nv = int(v.size()) - pv - 1;
        const std::vector<double> u{lo, lo, lo, lo, (lo + hi) / 2., hi, hi, hi, hi};
        const std::array<double, 5> fraction{0., .125, .4375, .875, 1.};
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i < 5; ++i) for (int j = 0; j < nv; ++j) {
            double y = 0.;
            for (int k = 1; k <= pv; ++k) y += v[j + k];
            y /= pv; // Greville level for linear, quadratic and cubic V.
            const double baseX = lo + (hi - lo) * fraction[i];
            double py = 1.5 * y + .125;
            if (i == 3) py += transverseShear;
            if (i == 1 && j == nv - 3) py += interiorYShift;
            if (i == 1 && j == nv - 1) py += topYShift;
            double x = baseX;
            if (transverseShear == 0. && baseX != 0.) x += baseX * y / 16.;
            if (folded && i == 1 && j == nv - 2) x = lo - .5;
            poles.emplace_back(x, py, inclined ? x / 32. + py / 16. + lift : 0.);
            const double ratio = baseX != 0. && j % 3 == 0 ? i / 64. : 0.;
            // Isolate strong shear from oscillating weight derivatives,
            // retaining genuine nonseparability in one interior control.
            const double weight = transverseShear == 0. ? 1. + (j % 2 ? .125 : 0.) + ratio
                                                        : (i == 2 && j == 3 ? 1. + 1. / 4096. : 1.);
            weights.push_back(weight);
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(3, pv, u, v, 5, nv, poles, weights));
    };
    const auto fit = [&](bool inclined, double lift = 0.) {
        const std::vector<double> k{domain.lo, domain.lo, domain.lo, domain.lo, domain.hi, domain.hi, domain.hi, domain.hi};
        std::vector<Vec3> poles;
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
            const double x = domain.lo + domain.length() * i / 3.;
            const double y = domain.lo + domain.length() * j / 3.;
            poles.emplace_back(x, y, lift + (inclined ? x / 32. + y / 16. : 0.));
        }
        return BSplineSurface(3, 3, k, k, 4, 4, poles);
    };
    const auto prove = [&](const Body &a, const Body &b, const Surface &image) {
        const std::vector<SurfaceTargetFace> targets{{&a, a.faces().front()}, {&b, b.faces().front()}};
        return detail::projectedMappingResidualBound(source, source.faces().front(), targets,
            wrapOptions(), Frame3(), image, domain, domain, budget);
    };
    using Status = detail::SurfaceMappingBoundStatus;
    const auto left = chart(-1., 0., 513, 1, false, false), right = chart(0., 1., 513, 1, false, false);
    for (const auto *first : {&left, &right}) {
        const auto &second = first == &left ? right : left;
        const auto bound = prove(*first, second, fit(false));
        FK_CHECK(bound.status == Status::Certified && bound.upperBound <= budget);
        FK_CHECK(prove(*first, second, fit(false, 4. * budget)).status == Status::Failed);
    }
    const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    double deviation = -1.;
    const auto wrapped = wrapBodyOnFaces(source, targets, wrapOptions(), nullptr, &deviation);
    FK_CHECK(wrapped.isSheet() && wrapped.faces().size() == 1 && checkBody(wrapped, {true, true}).empty());
    FK_CHECK(deviation >= 0. && deviation <= budget);

    const auto folded = chart(-1., 0., 513, 1, true, false);
    FK_CHECK(prove(folded, right, fit(false)).status != Status::Certified);
    const auto sparseV = chart(-1., 0., 17, 2, false, false);
    FK_CHECK(prove(sparseV, right, fit(false)).status == Status::Certified);
    const auto projectedJacobian = [](const Body &target) {
        Vec3 jet[4];
        target.face(target.faces().front()).surface->evaluate(-1., 1. - 1. / 1024., 1, jet);
        return jet[2].x() * jet[1].y() - jet[2].y() * jet[1].x();
    };
    // Each chart has 2 x 257 cells and positive, nonseparable weights.
    // The shared clamped edge has identical poles and weights (baseX=0).
    for (int degreeV : {2, 3}) {
        const auto denseLeft = chart(-1., 0., 257, degreeV, false, false);
        const auto denseRight = chart(0., 1., 257, degreeV, false, false);
        const auto folded = chart(-1., 0., 257, degreeV, true, false);
        // Change one interior Y control across U, keeping the two V ends
        // constant. The shared-row shortcut no longer applies to this chart.
        const auto shifted = chart(-1., 0., 257, degreeV, false, false, 0., 1. / 65536.);
        // Change one top Y control across U without changing the shared edge.
        const auto varyingEnd = chart(-1., 0., 257, degreeV, false, false, 0., 0., 1. / 65536.);
        const auto foldedVaryingEnd = chart(-1., 0., 257, degreeV, true, false, 0., 0., 1. / 65536.);
        const auto &varyingSurface = *varyingEnd.face(varyingEnd.faces().front()).surface;
        FK_CHECK(varyingSurface.point(-.5, 1.).y() > varyingSurface.point(0., 1.).y());
        FK_CHECK(projectedJacobian(denseLeft) > 0. && projectedJacobian(folded) < 0.);
        FK_CHECK(projectedJacobian(varyingEnd) > 0. && projectedJacobian(foldedVaryingEnd) < 0.);
        for (bool reverse : {false, true}) {
            const auto check = [&](const Body &left, const Surface &image) {
                return reverse ? prove(denseRight, left, image) : prove(left, denseRight, image);
            };
            for (const Body *valid : {&denseLeft, &shifted, &varyingEnd}) {
                const auto bound = check(*valid, fit(false));
                FK_CHECK(bound.status == Status::Certified && bound.upperBound <= budget);
            }
            FK_CHECK(check(denseLeft, fit(false, 4. * budget)).status == Status::Failed);
            FK_CHECK(check(varyingEnd, fit(false, 4. * budget)).status == Status::Failed);
            FK_CHECK(check(folded, fit(false)).status != Status::Certified);
            FK_CHECK(check(foldedVaryingEnd, fit(false)).status != Status::Certified);

            const Body &first = reverse ? denseRight : varyingEnd;
            const Body &second = reverse ? varyingEnd : denseRight;
            const std::vector<SurfaceTargetFace> faces{{&first, first.faces().front()},
                                                       {&second, second.faces().front()}};
            double deviation = -1.;
            const auto sheet = wrapBodyOnFaces(source, faces, wrapOptions(), nullptr, &deviation);
            FK_CHECK(sheet.isSheet() && sheet.faces().size() == 1 && checkBody(sheet, {true, true}).empty());
            FK_CHECK(deviation >= 0. && deviation <= budget);
        }
    }
    for (int degreeV : {2, 3}) {
        const auto sheared = chart(-1., 0., 257, degreeV, false, false, 0., 0., 0., -.625);
        const auto right = chart(0., 1., 257, degreeV, false, false);
        const auto &surface = *sheared.face(sheared.faces().front()).surface;
        Vec3 jet[4];
        surface.evaluate(0., 0., 1, jet);
        const auto &du = jet[2], &dv = jet[1];
        const double shear = du.y() + dv.x();
        FK_CHECK(du.x() > 0. && dv.y() > 0. && du.x() * dv.y() - du.y() * dv.x() > 0.);
        FK_CHECK(4. * du.x() * dv.y() < shear * shear);
        for (const auto *first : {&sheared, &right}) {
            const auto &second = first == &sheared ? right : sheared;
            const auto bound = prove(*first, second, fit(false));
            FK_CHECK(bound.status == Status::Certified && bound.upperBound <= budget);
        }

        if (degreeV == 2) {
            // Anchor at the flat right-hand bottom edge and move the source
            // up within the left chart's box, above its depressed top edge.
            auto options = wrapOptions();
            options.anchor = {0., -1.};
            options.shift = {0., 45. / 16.};
            const auto top = surface.point(-.125, 1.);
            FK_CHECK(top.x() > domain.lo && top.x() < 0. && top.y() < 23. / 16.);
            const std::vector<SurfaceTargetFace> faces{{&right, right.faces().front()},
                                                       {&sheared, sheared.faces().front()}};
            double deviation = -1.;
            bool rejected = false;
            try {
                (void)wrapBodyOnFaces(source, faces, options, nullptr, &deviation);
            } catch (const std::domain_error &error) {
                rejected = true;
                FK_CHECK(std::string(error.what()).find("un punto non incontra le facce destinazione")
                         != std::string::npos);
            }
            FK_CHECK(rejected && deviation == -1.);
        }
    }
    const auto denseOverlap = chart(-1., .25, 257, 2, false, true);
    const auto denseTilt = chart(0., 1., 257, 2, false, true);
    for (const auto *first : {&denseOverlap, &denseTilt}) {
        const auto &second = first == &denseOverlap ? denseTilt : denseOverlap;
        const auto bound = prove(*first, second, fit(true));
        FK_CHECK(bound.status == Status::Certified && bound.upperBound <= budget);
        FK_CHECK(prove(*first, second, fit(true, 4. * budget)).status == Status::Failed);
    }
    const auto denseDifferent = chart(0., 1., 257, 2, false, true, 1. / 128.);
    FK_CHECK(prove(denseOverlap, denseDifferent, fit(true)).status != Status::Certified);
    FK_CHECK(prove(denseDifferent, denseOverlap, fit(true)).status != Status::Certified);

    const auto overlap = chart(-1., .25, 513, 1, false, true);
    const auto inclined = chart(0., 1., 513, 1, false, true);
    for (const auto *first : {&overlap, &inclined}) {
        const auto &second = first == &overlap ? inclined : overlap;
        const auto common = prove(*first, second, fit(true));
        FK_CHECK(common.status == Status::Certified && common.upperBound <= budget);
    }
    const auto different = chart(0., 1., 513, 1, false, true, 1. / 128.);
    FK_CHECK(prove(overlap, different, fit(true)).status != Status::Certified);
}


FK_TEST(MappingGlobalCoupledChartsWithManyInactiveTargetSpans) {
    const auto panel = [](double lo, double hi) {
        constexpr int firstBreak = -9000;
        const double inner = lo < 0. ? -.25 : .25;
        const std::vector<double> u{lo, lo, inner, hi, hi};
        std::vector<double> v(2, firstBreak);
        for (int y = firstBreak; y <= 2; ++y) {
            if (y == 0) v.push_back(-.25);
            v.push_back(double(y));
            if (y == 0) v.push_back(.25);
        }
        v.insert(v.end(), 2, 2.);
        const int count = int(v.size()) - 3;
        std::vector<Vec3> poles;
        for (double x : {lo, inner, hi}) for (int j = 0; j < count; ++j) {
            const double a = v[j + 1], b = v[j + 2];
            const double y = (a + b) / 2.;
            // The quadratic V coordinate uses the Greville abscissa
            // for V and the polar product a*b for V².
            poles.emplace_back(x + y / 4., 1.5 * y + .125, a * b / 0x1p28);
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(1, 2, u, v, 3, count, std::move(poles)));
    };
    const auto left = panel(-2., 0.), right = panel(0., 2.);
    const auto source = makePlaneSheet(Frame3(), .5);
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    constexpr Interval domain{-.5, .5};
    const std::vector<double> knots{-.5, -.5, -.5, -.5, .5, .5, .5, .5};
    const auto image = [&](double lift) {
        std::vector<Vec3> poles;
        const double a = (-.5 - .125) / 1.5, b = (.5 - .125) / 1.5;
        const std::array<double, 4> square{{a*a, (a*a + 2*a*b)/3., (b*b + 2*a*b)/3., b*b}};
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
            poles.emplace_back(-.5 + i / 3., -.5 + j / 3., square[j] / 0x1p28 + lift);
        return BSplineSurface(3, 3, knots, knots, 4, 4, std::move(poles));
    };
    const auto correct = image(0.), wrong = image(4. * budget);
    // Eliminate V from Y = 1.5 V + 1/8 independently of the verifier.
    constexpr double sampleV = (.2 - .125) / 1.5;
    FK_CHECK(distance(correct.point(.25, .2), Vec3(.25, .2, sampleV * sampleV / 0x1p28)) < 1e-15);
    FK_CHECK(distance(wrong.point(.25, .2), correct.point(.25, .2)) > budget);

    std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    const auto prove = [&](const Surface &candidate) {
        return detail::projectedMappingResidualBound(source, source.faces().front(), targets,
            options, Frame3(), candidate, domain, domain, budget);
    };
    for (int order = 0; order < 2; ++order) {
        const auto valid = prove(correct);
        FK_CHECK(valid.status == detail::SurfaceMappingBoundStatus::Certified && valid.upperBound <= budget);
        FK_CHECK(prove(wrong).status == detail::SurfaceMappingBoundStatus::Failed);
        std::reverse(targets.begin(), targets.end());
    }
    double deviation = -1.;
    const auto wrapped = wrapBodyOnFaces(source, targets, options, nullptr, &deviation);
    FK_CHECK(wrapped.isSheet() && wrapped.faces().size() == 1 && checkBody(wrapped, {true, true}).empty());
    if (wrapped.faces().size() != 1) return;
    const auto &carrier = *wrapped.face(wrapped.faces().front()).surface;
    // The public command anchors on the selected chart at native (0,0),
    // in the physical tangent frame centered at (0,1/8,0).
    const Frame3 anchored({0., .125, 0.}, {0., 0., 1.}, {1., 0., 0.});
    const auto proof = detail::projectedMappingResidualBound(source, source.faces().front(), targets,
        options, anchored, carrier, domain, domain, budget);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
    FK_CHECK(proof.upperBound <= deviation);
    constexpr double wrappedV = .2 / 1.5;
    FK_CHECK(distance(carrier.point(.25, .2), Vec3(.25, .325, wrappedV * wrappedV / 0x1p28)) <= budget);
}

FK_TEST(MappingGlobalCoplanarChartsWithManyActiveSpans) {
    constexpr int spanCount = 64;
    const auto panel = [](double lo, double hi) {
        const std::vector<double> u{lo, lo, hi, hi};
        std::vector<double> breaks{-1.25};
        for (int i = 1; i < spanCount; ++i)
            breaks.push_back(-1. + 2. * i / spanCount);
        breaks.push_back(1.25);
        std::vector<double> v{breaks.front()};
        v.insert(v.end(), breaks.begin(), breaks.end());
        v.push_back(breaks.back());
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (double x : {lo, hi}) for (double y : breaks) {
            poles.emplace_back(x, y, .375);
            weights.push_back(x == lo ? 1. : 1.125);
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(1, 1, u, v, 2,
            int(breaks.size()), std::move(poles), std::move(weights)));
    };
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto left = panel(-1.25, 0.), right = panel(0., 1.25);
    const std::vector<SurfaceTargetFace> targets{{&right, right.faces().front()}, {&left, left.faces().front()}};
    auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const std::vector<double> knots{-1., -1., -1., -1., 1., 1., 1., 1.};
    for (double offset : {0., .25, -.25}) {
        options.normalOffset = offset;
        const auto image = [&](double deviation, double shift) {
            std::vector<Vec3> poles;
            for (double u : {-1., -1. / 3., 1. / 3., 1.})
                for (double v : {-1., -1. / 3., 1. / 3., 1.})
                    poles.emplace_back(u + shift, v, .375 + offset + deviation);
            return BSplineSurface(3, 3, knots, knots, 4, 4, std::move(poles));
        };
        const auto proof = [&](const BSplineSurface &surface) {
            return detail::projectedMappingResidualBound(source, source.faces().front(), targets,
                options, Frame3(), surface, {-1., 1.}, {-1., 1.}, budget);
        };
        const auto flat = proof(image(0., 0.));
        FK_CHECK(flat.status == detail::SurfaceMappingBoundStatus::Certified && flat.upperBound <= budget);
        FK_CHECK(proof(image(2. * budget, 0.)).status == detail::SurfaceMappingBoundStatus::Failed);
        double deviation = -1.;
        const auto result = wrapBodyOnFaces(source, targets, options, nullptr, &deviation);
        FK_CHECK(result.isSheet() && result.faces().size() == 1 && checkBody(result, {true, true}).empty());
        if (result.faces().size() != 1) continue;
        const auto *carrier = dynamic_cast<const BSplineSurface *>(result.face(result.faces().front()).surface.get());
        FK_CHECK(carrier != nullptr);
        if (!carrier) continue;
        const auto certified = proof(*carrier);
        FK_CHECK(certified.status == detail::SurfaceMappingBoundStatus::Certified && certified.upperBound <= deviation);
        for (double u : {-.5, 0., .5})
            FK_CHECK(distance(carrier->point(u, .25), Vec3(u, .25, .375 + offset)) <= budget);
    }
    // A flat support outside the source footprint cannot witness a contact.
    options.normalOffset = 0.;
    options.shift = {4., 0.};
    const std::vector<Vec3> poles(16, Vec3(0., 0., .375));
    const BSplineSurface outside(3, 3, knots, knots, 4, 4, poles);
    const auto noContact = detail::projectedMappingResidualBound(source, source.faces().front(), targets,
        options, Frame3(), outside, {-1., 1.}, {-1., 1.}, budget);
    FK_CHECK(noContact.status == detail::SurfaceMappingBoundStatus::Unsupported);
}

FK_TEST(MappingGlobalDensePlanarImageControlNet) {
    const auto source = makePlaneSheet(Frame3(), 1.5);
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    auto options = wrapOptions();
    constexpr double halfSide = 1.5;
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const auto knots = [halfSide](int spans) {
        std::vector<double> result(3, -halfSide);
        for (int i = 0; i <= spans; ++i) result.push_back(-halfSide + 2. * halfSide * i / spans);
        result.insert(result.end(), 3, halfSide);
        return result;
    };
    const auto u = knots(128), v = knots(64);
    const int nu = int(u.size()) - 4, nv = int(v.size()) - 4;
    const auto greville = [](const std::vector<double> &k, int i) {
        return (k[i + 1] + k[i + 2] + k[i + 3]) / 3.;
    };
    // The outer footprints cover the source in both orientations.
    // The zero warp has an exact affine XY projection even with unequal weights.
    for (double warp : {0., .125}) {
        const auto right = rationalGraphPanel(0., 2., 0., true, warp);
        const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
        for (double angle : {0., .125}) {
            options.angle = angle;
            options.normalOffset = angle == 0. ? -.25 : 0.;
            const double c = std::cos(options.angle), s = std::sin(options.angle);
            std::vector<Vec3> poles;
            for (int i = 0; i < nu; ++i) for (int j = 0; j < nv; ++j) {
                const double a = greville(u, i), b = greville(v, j);
                poles.emplace_back(c * a - s * b, s * a + c * b, options.normalOffset);
            }
            const auto prove = [&](const BSplineSurface &image) {
                return detail::projectedMappingResidualBound(source, source.faces().front(), targets,
                    options, Frame3(), image, {-halfSide, halfSide}, {-halfSide, halfSide}, budget);
            };
            const auto proof = prove(BSplineSurface(3, 3, u, v, nu, nv, poles));
            FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
            for (auto &p : poles) p[2] += 2. * budget;
            FK_CHECK(prove(BSplineSurface(3, 3, u, v, nu, nv, poles)).status == detail::SurfaceMappingBoundStatus::Failed);
        }
    }
}

FK_TEST(MappingGlobalCommonQuadraticHeightWithManyActiveSpans) {
    const auto panel = [](double lo, double hi) {
        const std::vector<double> u{lo, lo, hi, hi};
        std::vector<double> v(2, -1.);
        for (int i = 0; i <= 64; ++i) v.push_back(-1. + i / 32.);
        v.insert(v.end(), 2, 1.);
        const int nv = int(v.size()) - 3;
        std::vector<Vec3> poles;
        std::vector<double> weights;
        // Native U is Möbius-reparameterized. The physical height
        // Z = Y^2 / 512 is the same on both strips and all V spans.
        for (double x : {lo, hi}) for (int i = 0; i < nv; ++i) {
            const double a = v[i + 1], b = v[i + 2];
            poles.emplace_back(x, (a + b) / 2., a * b / 512.);
            weights.push_back(x == lo ? 1. : 1.125);
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(1, 2, u, v, 2, nv,
            std::move(poles), std::move(weights)));
    };
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto left = panel(-2., 0.), right = panel(0., 2.);
    const std::vector<SurfaceTargetFace> targets{{&right, right.faces().front()}, {&left, left.faces().front()}};
    const auto options = wrapOptions();
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const std::vector<double> k{-1., -1., -1., -1., 1., 1., 1., 1.};
    const std::array<double, 4> coordinates{-1., -1. / 3., 1. / 3., 1.};
    const std::array<double, 4> heights{1., -1. / 3., -1. / 3., 1.};
    std::vector<Vec3> poles;
    for (double u : coordinates) for (int j = 0; j < 4; ++j)
        poles.emplace_back(u, coordinates[j], heights[j] / 512.);
    const auto prove = [&](const BSplineSurface &image) {
        return detail::projectedMappingResidualBound(source, source.faces().front(), targets,
            options, Frame3(), image, {-1., 1.}, {-1., 1.}, budget);
    };
    const auto correct = prove(BSplineSurface(3, 3, k, k, 4, 4, poles));
    FK_CHECK(correct.status == detail::SurfaceMappingBoundStatus::Certified && correct.upperBound <= budget);
    for (auto &pole : poles) pole[2] += 2. * budget;
    FK_CHECK(prove(BSplineSurface(3, 3, k, k, 4, 4, poles)).status == detail::SurfaceMappingBoundStatus::Failed);
    double deviation = -1.;
    const auto result = wrapBodyOnFaces(source, targets, options, nullptr, &deviation);
    FK_CHECK(result.isSheet() && result.faces().size() == 1 && checkBody(result, {true, true}).empty());
    if (result.faces().size() != 1) return;
    const auto *image = dynamic_cast<const BSplineSurface *>(result.face(result.faces().front()).surface.get());
    FK_CHECK(image != nullptr);
    if (!image) return;
    const auto emitted = prove(*image);
    FK_CHECK(emitted.status == detail::SurfaceMappingBoundStatus::Certified && emitted.upperBound <= deviation);
    for (double y : {-.75, -.25, .25, .75})
        FK_CHECK(distance(image->point(.5, y), Vec3(.5, y, y * y / 512.)) <= budget);
}

FK_TEST(MappingGlobalDenseImageUsesOnlyActiveControls) {
    const auto source = makePlaneSheet(Frame3(), 1.5);
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    const auto right = rationalGraphPanel(0., 2., 0., true);
    const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    auto options = wrapOptions();
    options.angle = .125;
    constexpr Interval window{-1.5, 1.5};
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const auto knots = [window](int halfSpans, bool repeatedBoundary) {
        std::vector<double> result(3, -halfSpans / 32.);
        for (int i = -halfSpans; i <= halfSpans; ++i) {
            const double t = i / 32.;
            result.push_back(t);
            if (repeatedBoundary && (t == window.lo || t == window.hi))
                result.insert(result.end(), 2, t);
        }
        result.insert(result.end(), 3, halfSpans / 32.);
        return result;
    };
    const auto ku = knots(128, false), kv = knots(96, true);
    const int nu = int(ku.size()) - 4, nv = int(kv.size()) - 4;
    const auto active = [window](const std::vector<double> &k, int pole) {
        return k[pole] < window.hi && k[pole + 4] > window.lo;
    };
    const auto greville = [](const std::vector<double> &k, int i) {
        return (k[i + 1] + k[i + 2] + k[i + 3]) / 3.;
    };
    const double c = std::cos(options.angle), s = std::sin(options.angle);
    std::vector<Vec3> poles;
    int used = 0, firstActiveU = nu;
    for (int i = 0; i < nu; ++i) for (int j = 0; j < nv; ++j) {
        const bool contributes = active(ku, i) && active(kv, j);
        if (contributes) {
            ++used;
            firstActiveU = std::min(firstActiveU, i);
        }
        const double u = greville(ku, i), v = greville(kv, j);
        poles.emplace_back(c * u - s * v, s * u + c * v, contributes ? 0. : .001);
    }
    FK_CHECK(poles.size() == 51541 && used == 9801);
    const auto prove = [&](const BSplineSurface &image) {
        return detail::projectedMappingResidualBound(source, source.faces().front(), targets,
            options, Frame3(), image, window, window, budget);
    };
    const BSplineSurface flat(3, 3, ku, kv, nu, nv, poles);
    const auto proof = prove(flat);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
    for (double u : {window.lo, 0., window.hi}) for (double v : {window.lo, 0., window.hi})
        FK_CHECK(std::abs(flat.point(u, v).z()) <= budget);
    FK_CHECK(flat.point(-3., 0.).z() > 1000. * budget);

    // Even the first column has nonzero support on the first included span.
    for (int j = 0; j < nv; ++j)
        poles[firstActiveU * nv + j][2] += .001;
    const BSplineSurface wrong(3, 3, ku, kv, nu, nv, std::move(poles));
    FK_CHECK(wrong.point(window.lo + 1. / 128., 0.).z() > 2. * budget);
    FK_CHECK(prove(wrong).status != detail::SurfaceMappingBoundStatus::Certified);
}

FK_TEST(MappingGlobalDenseImageOverAdaptiveWorkLimit) {
    constexpr double halfSide = 1.5;
    constexpr Interval window{-halfSide, halfSide};
    const auto source = makePlaneSheet(Frame3(), halfSide);
    const auto left = rationalGraphPanel(-2., 0., 0., false);
    const auto right = rationalGraphPanel(0., 2., 0., true);
    const std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    auto options = wrapOptions();
    options.angle = .125;
    options.normalOffset = -.25;
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const auto knots = [halfSide](int spans) {
        std::vector<double> values(3, -halfSide);
        for (int i = 0; i <= spans; ++i)
            values.push_back(-halfSide + 2. * halfSide * i / spans);
        values.insert(values.end(), 3, halfSide);
        return values;
    };
    const auto ku = knots(192), kv = knots(128);
    const int nu = int(ku.size()) - 4, nv = int(kv.size()) - 4;
    const auto greville = [](const std::vector<double> &k, int i) {
        return (k[i + 1] + k[i + 2] + k[i + 3]) / 3.;
    };
    const double c = std::cos(options.angle), s = std::sin(options.angle);
    std::vector<Vec3> poles;
    for (int i = 0; i < nu; ++i) for (int j = 0; j < nv; ++j) {
        const double u = greville(ku, i), v = greville(kv, j);
        poles.emplace_back(c * u - s * v, s * u + c * v, options.normalOffset);
    }
    FK_CHECK(poles.size() == 25545);
    const auto prove = [&](const BSplineSurface &image) {
        return detail::projectedMappingResidualBound(source, source.faces().front(), targets,
            options, Frame3(), image, window, window, budget);
    };
    const auto correct = prove(BSplineSurface(3, 3, ku, kv, nu, nv, poles));
    FK_CHECK(correct.status == detail::SurfaceMappingBoundStatus::Certified && correct.upperBound <= budget);

    // The point witness must reject a real deviation even on a dense image.
    auto raised = poles;
    for (auto &pole : raised) pole[2] += 2. * budget;
    FK_CHECK(prove(BSplineSurface(3, 3, ku, kv, nu, nv, std::move(raised))).status ==
        detail::SurfaceMappingBoundStatus::Failed);

    // The last pole is active. The center witness alone would miss this bump.
    poles.back()[2] += .001;
    const BSplineSurface cornerBump(3, 3, ku, kv, nu, nv, std::move(poles));
    FK_CHECK(cornerBump.point(halfSide - .001, halfSide - .001).z() > options.normalOffset + 2. * budget);
    FK_CHECK(prove(cornerBump).status == detail::SurfaceMappingBoundStatus::Failed);
}

FK_TEST(MappingGlobalPlanarSourceOnJoinedQuadraticCharts) {
    const auto panel = [](double lo, double hi, double bottom, double top, double curvature,
                          double vStep = 1. / 64.) {
        const std::vector<double> u{lo, lo, lo, hi, hi, hi};
        std::vector<double> v{bottom, bottom};
        for (double y = bottom + vStep; y < top; y += vStep) v.push_back(y);
        v.insert(v.end(), 2, top);
        const int nv = int(v.size()) - 2;
        const std::array<double, 3> x{lo, .5 * (lo + hi), hi};
        const std::array<double, 3> xx{lo * lo, lo * hi, hi * hi};
        std::vector<Vec3> poles;
        std::vector<double> weights;
        // The rational native U coordinate differs from the physical X.
        for (int i = 0; i < 3; ++i) for (int j = 0; j < nv; ++j) {
            poles.emplace_back(x[i], v[j + 1], curvature * xx[i]);
            weights.push_back(double(1 << i));
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(2, 1, u, v, 3, nv, poles, weights));
    };
    constexpr double leftCurvature = 1. / 64., rightCurvature = 1. / 32.;
    const auto left = panel(-2., 0., -2., 2., leftCurvature);
    const auto right = panel(0., 2., -2., 2., rightCurvature);
    const auto lower = panel(0., 2., -2., 0., rightCurvature);
    const auto upper = panel(0., 2., 0., 2., rightCurvature);
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto options = wrapOptions();
    constexpr Interval domain{-1., 1.};
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    // A double cubic knot gives the image the same C1 join as the two
    // physical quadratics. Use each quadratic's blossom on its own side.
    const std::vector<double> u{-1., -1., -1., -1., 0., 0., 1., 1., 1., 1.};
    const std::vector<double> v{-1., -1., -1., -1., 0., 1., 1., 1., 1.};
    const int nu = int(u.size()) - 4, nv = int(v.size()) - 4;
    const auto image = [&](double rightLift) {
        std::vector<Vec3> poles;
        for (int i = 0; i < nu; ++i) {
            const double a = u[i + 1], b = u[i + 2], c = u[i + 3];
            const double h = (a * b + a * c + b * c) / 3.;
            for (int j = 0; j < nv; ++j)
                poles.emplace_back((a + b + c) / 3., (v[j + 1] + v[j + 2] + v[j + 3]) / 3.,
                    h * (i < 3 ? leftCurvature : rightCurvature + rightLift));
        }
        return BSplineSurface(3, 3, u, v, nu, nv, std::move(poles));
    };
    const auto correct = image(0.), wrong = image(16. * budget);
    FK_CHECK(std::abs(correct.point(.75, .5).z() - rightCurvature * .75 * .75) <= 1e-15);
    FK_CHECK(distance(correct.point(.75, .5), wrong.point(.75, .5)) > budget);
    for (const bool split : {false, true}) {
        std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}};
        if (split) {
            targets.push_back({&lower, lower.faces().front()});
            targets.push_back({&upper, upper.faces().front()});
        } else {
            targets.push_back({&right, right.faces().front()});
        }
        const auto prove = [&](const BSplineSurface &result) {
            return detail::projectedMappingResidualBound(source, source.faces().front(), targets,
                options, Frame3(), result, domain, domain, budget);
        };
        for (int order = 0; order < 2; ++order) {
            const auto valid = prove(correct);
            FK_CHECK(valid.status == detail::SurfaceMappingBoundStatus::Certified && valid.upperBound <= budget);
            FK_CHECK(prove(wrong).status == detail::SurfaceMappingBoundStatus::Failed);
            std::reverse(targets.begin(), targets.end());
        }
    }

    // Certify the actual carrier emitted by Wrap. The fitted spline need
    // not have a knot at the join, so one span can require subdivision.
    const auto simpleLeft = panel(-2., 0., -2., 2., leftCurvature, 4.);
    const auto simpleRight = panel(0., 2., -2., 2., rightCurvature, 4.);
    const std::vector<SurfaceTargetFace> targets{
        {&simpleLeft, simpleLeft.faces().front()}, {&simpleRight, simpleRight.faces().front()}};
    double deviation = -1.;
    const auto wrapped = wrapBodyOnFaces(source, targets, options, nullptr, &deviation);
    FK_CHECK(wrapped.isSheet() && wrapped.faces().size() == 1 && checkBody(wrapped, {true, true}).empty());
    if (wrapped.faces().size() != 1) return;
    const auto &carrier = *wrapped.face(wrapped.faces().front()).surface;
    const auto proof = detail::projectedMappingResidualBound(source, source.faces().front(), targets,
        options, Frame3(), carrier, domain, domain, budget);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
    FK_CHECK(proof.upperBound <= deviation);
}

FK_TEST(MappingGlobalPlanarSourceOnJoinedCubicCharts) {
    const auto panel = [](double lo, double hi, double coefficient, int vSpans) {
        std::vector<double> u(4, lo), v{-2.};
        u.insert(u.end(), 4, hi);
        for (int j = 0; j <= vSpans; ++j) v.push_back(-2. + 4. * j / vSpans);
        v.push_back(2.);
        const int nv = int(v.size()) - 2;
        const std::array<double, 4> x{lo, lo + .5, hi - .5, hi};
        const std::array<double, 4> xxx{lo * lo * lo, lo * lo * hi, lo * hi * hi, hi * hi * hi};
        std::vector<Vec3> poles;
        std::vector<double> weights;
        // A projective reparameterization of the cubic in physical X.
        for (int i = 0; i < 4; ++i) for (int j = 0; j < nv; ++j) {
            poles.emplace_back(x[i], v[j + 1], coefficient * xxx[i]);
            weights.push_back(double(1 << i));
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(3, 1, u, v, 4, nv,
            std::move(poles), std::move(weights)));
    };
    constexpr double leftCoeff = 1. / 128., rightCoeff = 1. / 64.;
    const auto left = panel(-1.5, 0., leftCoeff, 256), right = panel(0., 1.5, rightCoeff, 256);
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto options = wrapOptions();
    constexpr Interval domain{-1., 1.};
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const std::vector<double> u{-1., -1., -1., -1., 0., 1., 1., 1., 1.};
    const std::vector<double> v{-1., -1., -1., -1., 1., 1., 1., 1.};
    const auto image = [&](double lift) {
        std::vector<Vec3> poles;
        for (int i = 0; i < 5; ++i) {
            const double a = u[i + 1], b = u[i + 2], c = u[i + 3];
            for (int j = 0; j < 4; ++j)
                poles.emplace_back((a + b + c) / 3., (v[j + 1] + v[j + 2] + v[j + 3]) / 3.,
                    a * b * c * (i == 0 ? leftCoeff : rightCoeff + lift));
        }
        return BSplineSurface(3, 3, u, v, 5, 4, std::move(poles));
    };
    const auto correct = image(0.), wrong = image(64. * budget);
    for (double x : {-.75, .75}) {
        const double z = x * x * x * (x < 0. ? leftCoeff : rightCoeff);
        FK_CHECK(distance(correct.point(x, .125), Vec3(x, .125, z)) < 1e-15);
    }
    FK_CHECK(distance(correct.point(.75, .125), wrong.point(.75, .125)) > budget);
    std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    const auto prove = [&](const BSplineSurface &result) {
        return detail::projectedMappingResidualBound(source, source.faces().front(), targets,
            options, Frame3(), result, domain, domain, budget);
    };
    for (int order = 0; order < 2; ++order) {
        const auto valid = prove(correct);
        FK_CHECK(valid.status == detail::SurfaceMappingBoundStatus::Certified && valid.upperBound <= budget);
        FK_CHECK(prove(wrong).status == detail::SurfaceMappingBoundStatus::Failed);
        std::reverse(targets.begin(), targets.end());
    }

    const auto simpleLeft = panel(-1.5, 0., leftCoeff, 1), simpleRight = panel(0., 1.5, rightCoeff, 1);
    targets = {{&simpleLeft, simpleLeft.faces().front()}, {&simpleRight, simpleRight.faces().front()}};
    double deviation = -1.;
    const auto wrapped = wrapBodyOnFaces(source, targets, options, nullptr, &deviation);
    FK_CHECK(wrapped.isSheet() && wrapped.faces().size() == 1 && checkBody(wrapped, {true, true}).empty());
    if (wrapped.faces().size() != 1) return;
    const auto &carrier = *wrapped.face(wrapped.faces().front()).surface;
    const auto proof = detail::projectedMappingResidualBound(source, source.faces().front(), targets,
        options, Frame3(), carrier, domain, domain, budget);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
    FK_CHECK(proof.upperBound <= deviation);
}

FK_TEST(MappingGlobalPlanarSourceOnJoinedQuarticCharts) {
    const auto panel = [](double lo, double hi, double coefficient, int vSpans) {
        const std::vector<double> u{lo, lo, lo, hi, hi, hi};
        std::vector<double> v(2, -2.);
        for (int j = 0; j <= vSpans; ++j) v.push_back(-2. + 4. * j / vSpans);
        v.insert(v.end(), 2, 2.);
        const int nv = int(v.size()) - 3;
        const std::array<double, 3> x{lo, .5 * (lo + hi), hi};
        const std::array<double, 3> xx{lo * lo, lo * hi, hi * hi};
        std::vector<Vec3> poles;
        std::vector<double> weights;
        // A quadratic tensor net represents the physical quartic X²Y².
        // The X coordinate has a different rational parameterization.
        for (int i = 0; i < 3; ++i) for (int j = 0; j < nv; ++j) {
            const double a = v[j + 1], b = v[j + 2];
            poles.emplace_back(x[i], .5 * (a + b), coefficient * xx[i] * a * b);
            weights.push_back(double(1 << i));
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(2, 2, u, v, 3, nv,
            std::move(poles), std::move(weights)));
    };
    constexpr double leftCoeff = 1. / 512., rightCoeff = 1. / 256.;
    const auto left = panel(-2., 0., leftCoeff, 256), right = panel(0., 2., rightCoeff, 256);
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto options = wrapOptions();
    constexpr Interval domain{-1., 1.};
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const std::vector<double> u{-1., -1., -1., -1., 0., 0., 1., 1., 1., 1.};
    const std::vector<double> v{-1., -1., -1., -1., 0., 1., 1., 1., 1.};
    const auto square = [](const std::vector<double> &k, int i) {
        const double a = k[i + 1], b = k[i + 2], c = k[i + 3];
        return (a * b + a * c + b * c) / 3.;
    };
    const auto greville = [](const std::vector<double> &k, int i) {
        return (k[i + 1] + k[i + 2] + k[i + 3]) / 3.;
    };
    const auto image = [&](double lift) {
        std::vector<Vec3> poles;
        for (int i = 0; i < 6; ++i) for (int j = 0; j < 5; ++j)
            poles.emplace_back(greville(u, i), greville(v, j),
                square(u, i) * square(v, j) * (i < 3 ? leftCoeff : rightCoeff + lift));
        return BSplineSurface(3, 3, u, v, 6, 5, std::move(poles));
    };
    const auto correct = image(0.), wrong = image(64. * budget);
    for (double x : {-.75, .75}) {
        constexpr double y = .75;
        const double z = x * x * y * y * (x < 0. ? leftCoeff : rightCoeff);
        FK_CHECK(distance(correct.point(x, y), Vec3(x, y, z)) < 1e-15);
    }
    FK_CHECK(distance(correct.point(.75, .75), wrong.point(.75, .75)) > budget);
    std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    const auto prove = [&](const BSplineSurface &result) {
        return detail::projectedMappingResidualBound(source, source.faces().front(), targets,
            options, Frame3(), result, domain, domain, budget);
    };
    for (int order = 0; order < 2; ++order) {
        const auto valid = prove(correct);
        FK_CHECK(valid.status == detail::SurfaceMappingBoundStatus::Certified && valid.upperBound <= budget);
        FK_CHECK(prove(wrong).status == detail::SurfaceMappingBoundStatus::Failed);
        std::reverse(targets.begin(), targets.end());
    }

    const auto simpleLeft = panel(-2., 0., leftCoeff, 1), simpleRight = panel(0., 2., rightCoeff, 1);
    targets = {{&simpleLeft, simpleLeft.faces().front()}, {&simpleRight, simpleRight.faces().front()}};
    double deviation = -1.;
    const auto wrapped = wrapBodyOnFaces(source, targets, options, nullptr, &deviation);
    FK_CHECK(wrapped.isSheet() && wrapped.faces().size() == 1 && checkBody(wrapped, {true, true}).empty());
    if (wrapped.faces().size() != 1) return;
    const auto &carrier = *wrapped.face(wrapped.faces().front()).surface;
    const auto proof = detail::projectedMappingResidualBound(source, source.faces().front(), targets,
        options, Frame3(), carrier, domain, domain, budget);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
    FK_CHECK(proof.upperBound <= deviation);
}

namespace {
void checkJoinedHighDegreeCharts(bool sextic) {
    const auto panel = [sextic](double lo, double hi, double coefficient, int uSpans) {
        std::vector<double> u(4, lo);
        for (int i = 1; i < uSpans; ++i) u.insert(u.end(), 3, lo + (hi - lo) * i / uSpans);
        u.insert(u.end(), 4, hi);
        const int nu = int(u.size()) - 4;
        const int vDegree = sextic ? 3 : 2;
        std::vector<double> v(vDegree + 1, -2.);
        v.insert(v.end(), vDegree + 1, 2.);
        // X³ times Y² or Y³ on the same Möbius chart for Y.
        const std::vector<double> ys = sextic ? std::vector<double>{-4., -2., 0., 2.}
                                              : std::vector<double>{-4., -1., 2.};
        const std::vector<double> yPower = sextic ? std::vector<double>{-64., 32., -16., 8.}
                                                  : std::vector<double>{16., -8., 4.};
        std::vector<Vec3> poles;
        std::vector<double> weights;
        // The cubic native degree comes from X³. The nonaffine rational
        // reparameterization of Y depends only on the transverse axis.
        for (int i = 0; i < nu; ++i) {
            const double a = u[i + 1], b = u[i + 2], c = u[i + 3];
            for (int j = 0; j <= vDegree; ++j) {
                poles.emplace_back((a + b + c) / 3., ys[j], coefficient * a * b * c * yPower[j]);
                weights.push_back(double(1 << j));
            }
        }
        return rectangularSplinePatch(std::make_shared<BSplineSurface>(3, vDegree, u, v, nu, vDegree + 1,
            std::move(poles), std::move(weights)));
    };
    constexpr double leftCoeff = 1. / 4096., rightCoeff = 1. / 2048.;
    const auto left = panel(-3., 0., leftCoeff, 256), right = panel(0., 3., rightCoeff, 256);
    const auto source = makePlaneSheet(Frame3(), 1.);
    const auto options = wrapOptions();
    constexpr Interval domain{-1., 1.};
    const double budget = .2 * std::min(options.tolerance, linearResolution());
    const std::vector<double> u{-1., -1., -1., -1., 0., 1., 1., 1., 1.};
    const std::vector<double> v{-1., -1., -1., -1., 0., 1., 1., 1., 1.};
    const auto image = [&](double lift) {
        std::vector<Vec3> poles;
        for (int i = 0; i < 5; ++i) {
            const double a = u[i + 1], b = u[i + 2], c = u[i + 3];
            for (int j = 0; j < 5; ++j) {
                const double p = v[j + 1], q = v[j + 2], r = v[j + 3];
                const double yy = sextic ? p * q * r : (p * q + p * r + q * r) / 3.;
                poles.emplace_back((a + b + c) / 3., (p + q + r) / 3.,
                    a * b * c * yy * (i == 0 ? leftCoeff : rightCoeff + lift));
            }
        }
        return BSplineSurface(3, 3, u, v, 5, 5, std::move(poles));
    };
    const auto correct = image(0.), wrong = image(128. * budget);
    for (double x : {-.75, .75}) {
        constexpr double y = .75;
        const double z = x * x * x * y * y * (sextic ? y : 1.) * (x < 0. ? leftCoeff : rightCoeff);
        FK_CHECK(distance(correct.point(x, y), Vec3(x, y, z)) < 1e-15);
    }
    FK_CHECK(distance(correct.point(.75, .75), wrong.point(.75, .75)) > budget);
    std::vector<SurfaceTargetFace> targets{{&left, left.faces().front()}, {&right, right.faces().front()}};
    const auto prove = [&](const BSplineSurface &result) {
        return detail::projectedMappingResidualBound(source, source.faces().front(), targets,
            options, Frame3(), result, domain, domain, budget);
    };
    for (int order = 0; order < 2; ++order) {
        const auto valid = prove(correct);
        FK_CHECK(valid.status == detail::SurfaceMappingBoundStatus::Certified && valid.upperBound <= budget);
        FK_CHECK(prove(wrong).status == detail::SurfaceMappingBoundStatus::Failed);
        std::reverse(targets.begin(), targets.end());
    }

    const auto simpleLeft = panel(-3., 0., leftCoeff, 1), simpleRight = panel(0., 3., rightCoeff, 1);
    targets = {{&simpleLeft, simpleLeft.faces().front()}, {&simpleRight, simpleRight.faces().front()}};
    double deviation = -1.;
    const auto wrapped = wrapBodyOnFaces(source, targets, options, nullptr, &deviation);
    FK_CHECK(wrapped.isSheet() && wrapped.faces().size() == 1 && checkBody(wrapped, {true, true}).empty());
    if (wrapped.faces().size() != 1) return;
    const auto &carrier = *wrapped.face(wrapped.faces().front()).surface;
    const auto proof = detail::projectedMappingResidualBound(source, source.faces().front(), targets,
        options, Frame3(), carrier, domain, domain, budget);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= budget);
    FK_CHECK(proof.upperBound <= deviation);
}
}

FK_TEST(MappingGlobalPlanarSourceOnJoinedQuinticCharts) {
    checkJoinedHighDegreeCharts(false);
}

FK_TEST(MappingGlobalPlanarSourceOnJoinedSexticCharts) {
    checkJoinedHighDegreeCharts(true);
}

namespace {
// Z = 32 * u(u-1)(u-1/8)(u-1/4)(u-1/2)(u-3/4)(u-7/8) * v²(1-v)².
// Its boundary and the U values sampled by the bicubic fit are flat.
constexpr std::array<double, 9> hiddenShapeU{0., 21./16384., -55./14336., 521./114688., 0., -521./114688., 55./14336., -21./16384., 0.};
constexpr std::array<double, 5> hiddenShapeV{0., 0., 1./6., 0., 0.};
}

FK_TEST(MappingGlobalSingleFacePreservesSourceRelief) {
    const auto knots = [](int degree) {
        std::vector<double> k(degree + 1, 0.);
        k.insert(k.end(), degree + 1, 1.);
        return k;
    };
    std::vector<Vec3> reliefPoles;
    for (std::size_t i = 0; i < hiddenShapeU.size(); ++i)
        for (std::size_t j = 0; j < hiddenShapeV.size(); ++j)
            reliefPoles.emplace_back(double(i) / 8., double(j) / 4., 32. * hiddenShapeU[i] * hiddenShapeV[j]);
    const auto support = std::make_shared<BSplineSurface>(8, 4, knots(8), knots(4), 9, 5, reliefPoles);
    const auto source = rectangularSplinePatch(support);
    const auto target = BSplineSurface(1, 1, knots(1), knots(1), 2, 2,
        {{0.,0.,2.}, {0.,1.,2.}, {1.,0.,2.}, {1.,1.,2.}});
    const auto options = wrapOptions();
    const double cap = .2 * std::min(options.tolerance, linearResolution());
    const double u = 3./8., v = .5;
    constexpr double expectedRelief = 45. / 131072.;
    FK_CHECK_NEAR(support->point(u, v).z(), expectedRelief, 1e-15);
    FK_CHECK(expectedRelief > options.tolerance);
    for (double sample : {0., .125, .25, .5, .75, .875, 1.})
        FK_CHECK_NEAR(support->point(sample, v).z(), 0., 1e-15);
    const auto sourceBefore = writeBodyBinary(source);
    auto history = sameIndexHistory(source, source);
    const auto stamp = historyStamp(history);
    double deviation = -123.;
    bool rejected = false;
    try {
        (void)wrapBodyOnSurface(source, target, options, &history, &deviation);
    } catch (const std::domain_error &e) {
        rejected = std::string(e.what()).find("budget continuo") != std::string::npos;
    }
    FK_CHECK(rejected && deviation == -123. && historyStamp(history) == stamp);
    FK_CHECK(writeBodyBinary(source) == sourceBefore);

    // Smooth tensor-quadratic control. The fit can represent its whole
    // mapped relief, including when the source normal reverses the height.
    const std::array<double, 3> control{0., .5, 0.};
    std::vector<Vec3> smoothPoles;
    for (std::size_t i = 0; i < control.size(); ++i)
        for (std::size_t j = 0; j < control.size(); ++j)
            smoothPoles.emplace_back(.5 * i, .5 * j, control[i] * control[j] / 256.);
    const auto smoothSurface = std::make_shared<BSplineSurface>(2, 2, knots(2), knots(2), 3, 3, smoothPoles);
    const auto smooth = rectangularSplinePatch(smoothSurface);
    for (double sign : {1., -1.}) {
        auto oriented = options;
        oriented.sourcePlane = Frame3({0., 0., 0x1p-14}, {0., 0., sign}, {1., 0., 0.});
        oriented.anchor = Vec2(0., sign < 0. ? 1. : 0.);
        oriented.normalOffset = 0x1p-15;
        const auto result = wrapBodyOnSurface(smooth, target, oriented, &history, &deviation);
        FK_CHECK(result.isSheet() && checkBody(result, {true, true}).empty());
        checkFaceOrigins(smooth, result, history);
        const auto &fit = *result.face(result.faces().front()).surface;
        const auto proof = detail::planarMappingResidualBound(*smoothSurface, target, oriented,
            1., 1., fit, {0., 1.}, {0., 1.}, cap);
        FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= cap);
        FK_CHECK(deviation >= proof.upperBound && deviation <= options.tolerance);
        const double expected = 2. + oriented.normalOffset + sign *
            (u * (1. - u) * v * (1. - v) / 256. - oriented.sourcePlane.origin().z());
        FK_CHECK(std::abs(fit.point(u, v).z() - expected) <= cap);
    }
}

FK_TEST(MappingGlobalSingleFaceMultiSpanSourceRelief) {
    const auto knots = [](int degree, const std::vector<double> &breaks) {
        std::vector<double> result{breaks.front()};
        for (double k : breaks) result.insert(result.end(), degree, k);
        result.push_back(breaks.back());
        return result;
    };
    const auto greville = [](const std::vector<double> &k, std::size_t i, int degree) {
        double sum = 0.;
        for (int j = 1; j <= degree; ++j) sum += k[i + j];
        return sum / degree;
    };
    const auto build = [&](int pu, int pv, const std::vector<double> &ku, const std::vector<double> &kv,
                           const auto &height) {
        const int nu = int(ku.size()) - pu - 1, nv = int(kv.size()) - pv - 1;
        std::vector<Vec3> poles;
        for (int i = 0; i < nu; ++i)
            for (int j = 0; j < nv; ++j)
                poles.emplace_back(greville(ku, i, pu), greville(kv, j, pv), height(i, j));
        return std::make_shared<BSplineSurface>(pu, pv, ku, kv, nu, nv, poles);
    };
    const auto hidden = build(8, 4, knots(8, {0., .25, .75, 1.}), knots(4, {0., .125, .875, 1.}),
        [](int i, int j) {
            return i >= 8 && i <= 16 && j >= 4 && j <= 8
                ? 32. * hiddenShapeU[i - 8] * hiddenShapeV[j - 4] : 0.;
        });
    const auto source = rectangularSplinePatch(hidden);
    const auto sourceBefore = writeBodyBinary(source);
    const auto target = build(1, 1, knots(1, {0., 1.}), knots(1, {0., 1.}), [](int, int) { return 2.; });
    const auto options = wrapOptions();
    const double cap = .2 * std::min(options.tolerance, linearResolution());
    constexpr double u = .25 + .5 * (3./8.), v = .5, witness = 45. / 131072.;
    FK_CHECK_NEAR(hidden->point(u, v).z(), witness, 1e-15);
    FK_CHECK(witness > options.tolerance);
    for (double sample : {0., .125, .25, .5, .75, .875, 1.})
        FK_CHECK_NEAR(hidden->point(.25 + .5 * sample, v).z(), 0., 1e-15);

    auto history = sameIndexHistory(source, source);
    const auto stamp = historyStamp(history);
    double deviation = -123.;
    bool rejected = false;
    try {
        (void)wrapBodyOnSurface(source, *target, options, &history, &deviation);
    } catch (const std::domain_error &e) {
        rejected = std::string(e.what()).find("budget continuo") != std::string::npos;
    }
    FK_CHECK(rejected && deviation == -123. && historyStamp(history) == stamp);
    FK_CHECK(writeBodyBinary(source) == sourceBefore);

    // The same biquadratic relief represented on two independent grids.
    const auto parabola = [&](const std::vector<double> &k, int i, int degree) {
        double square = 0.;
        for (int a = 1; a <= degree; ++a)
            for (int b = a + 1; b <= degree; ++b)
                square += k[i + a] * k[i + b];
        return greville(k, i, degree) - square / (degree * (degree - 1) / 2);
    };
    const std::vector<double> ku{0., 0., 0., .25, .75, 1., 1., 1.}, kv{0., 0., 0., .5, 1., 1., 1.};
    const auto smooth = build(2, 2, ku, kv, [&](int i, int j) {
        return parabola(ku, i, 2) * parabola(kv, j, 2) / 256.;
    });
    const auto outU = knots(3, {0., .5, 1.}), outV = knots(3, {0., .25, .75, 1.});
    const auto exactImage = build(3, 3, outU, outV, [&](int i, int j) {
        return 2. + parabola(outU, i, 3) * parabola(outV, j, 3) / 256.;
    });
    const auto flat = build(3, 3, outU, outV, [](int, int) { return 2.; });
    const auto proof = [&](const BSplineSurface &input, const Surface &image, Interval ur, Interval vr) {
        return detail::planarMappingResidualBound(input, *target, options, 1., 1., image, ur, vr, cap);
    };
    const auto valid = proof(*smooth, *exactImage, {.125, .875}, {.125, .875});
    FK_CHECK(valid.status == detail::SurfaceMappingBoundStatus::Certified && valid.upperBound <= cap);
    FK_CHECK(proof(*hidden, *flat, {0., 1.}, {0., 1.}).status == detail::SurfaceMappingBoundStatus::Failed);
    const auto flatWindow = proof(*hidden, *flat, {0., .25}, {0., 1.});
    FK_CHECK(flatWindow.status == detail::SurfaceMappingBoundStatus::Certified && flatWindow.upperBound <= cap);

    const auto smoothBody = rectangularSplinePatch(smooth);
    const auto result = wrapBodyOnSurface(smoothBody, *target, options, &history, &deviation);
    FK_CHECK(result.isSheet() && checkBody(result, {true, true}).empty());
    checkFaceOrigins(smoothBody, result, history);
    const auto &fit = *result.face(result.faces().front()).surface;
    const auto fitProof = proof(*smooth, fit, {0., 1.}, {0., 1.});
    FK_CHECK(fitProof.status == detail::SurfaceMappingBoundStatus::Certified && fitProof.upperBound <= cap);
    FK_CHECK(deviation >= fitProof.upperBound && deviation <= options.tolerance);
}

FK_TEST(MappingGlobalSingleFaceRationalSourceRelief) {
    const auto knots = [](int degree, const std::vector<double> &breaks) {
        std::vector<double> result{breaks.front()};
        for (double k : breaks) result.insert(result.end(), degree, k);
        result.push_back(breaks.back());
        return result;
    };
    // These rational quartic rows have the exact affinely parameterized
    // coordinate a+(b-a)t: H=(a+(b-a)t)W in Bernstein form.
    static constexpr std::array<double, 5> weights{3., 6., 7., 6., 3.};
    static constexpr std::array<double, 5> controls{0., .125, .5, .875, 1.};
    const auto coordinate = [](const std::vector<double> &breaks, int pole) {
        const int cell = std::min(pole / 4, int(breaks.size()) - 2);
        const double a = breaks[cell], b = breaks[cell + 1];
        return a + (b - a) * controls[pole - 4 * cell];
    };
    const auto target = BSplineSurface(1, 1, knots(1, {0., 1.}), knots(1, {0., 1.}), 2, 2,
        {{0., 0., 2.}, {0., 1., 2.}, {1., 0., 2.}, {1., 1., 2.}});
    const auto options = wrapOptions();
    const double cap = .2 * std::min(options.tolerance, linearResolution());
    for (const std::vector<double> &vBreaks : {std::vector<double>{0., 1.}, std::vector<double>{0., .125, .875, 1.}}) {
        const int vCells = int(vBreaks.size()) - 1, nv = 4 * vCells + 1, start = vCells == 1 ? 0 : 4;
        // The U factor vanishes at the fit probes. The V factor is
        // genuinely rational, with zero first derivatives at its ends.
        const std::vector<double> uBreaks = vCells == 1 ? std::vector<double>{0., 1.}
                                                       : std::vector<double>{0., .25, .75, 1.};
        const auto ku = knots(8, uBreaks), kv = knots(4, vBreaks);
        const int nu = int(ku.size()) - 9, startU = vCells == 1 ? 0 : 8;
        std::vector<Vec3> poles;
        std::vector<double> w;
        for (int i = 0; i < nu; ++i) {
            double x = 0.;
            for (int k = 1; k <= 8; ++k) x += ku[i + k] / 8.;
            for (int j = 0; j < nv; ++j) {
                const double wt = weights[j % 4];
                const double z = i >= startU && i <= startU + 8 && j >= start && j <= start + 4
                    ? 192. * hiddenShapeU[i - startU] * hiddenShapeV[j - start] / wt : 0.;
                poles.emplace_back(x, coordinate(vBreaks, j), z);
                w.push_back(wt);
            }
        }
        const auto hidden = std::make_shared<BSplineSurface>(8, 4, ku, kv, nu, nv, poles, w);
        const auto source = rectangularSplinePatch(hidden);
        const auto sourceBefore = writeBodyBinary(source);
        const double u = vCells == 1 ? 3. / 8. : .25 + .5 * (3. / 8.);
        constexpr double witness = 45. / 131072.;
        FK_CHECK_NEAR(hidden->point(u, .5).z(), witness, 1e-15);
        auto history = sameIndexHistory(source, source);
        const auto stamp = historyStamp(history);
        double deviation = -123.;
        bool rejected = false;
        try {
            (void)wrapBodyOnSurface(source, target, options, &history, &deviation);
        } catch (const std::domain_error &e) {
            rejected = std::string(e.what()).find("budget continuo") != std::string::npos;
        }
        FK_CHECK(rejected && deviation == -123. && historyStamp(history) == stamp);
        FK_CHECK(writeBodyBinary(source) == sourceBefore);
    }

    const std::vector<double> uBreaks{0., .25, .75, 1.}, vBreaks{0., .5, 1.};
    const auto ku = knots(4, uBreaks), kv = knots(4, vBreaks);
    std::vector<Vec3> poles;
    std::vector<double> w;
    for (int i = 0; i < 13; ++i) for (int j = 0; j < 9; ++j) {
        const double x = coordinate(uBreaks, i), y = coordinate(vBreaks, j);
        const double localRelief = j == 6 ? .001 / weights[2] : 0.;
        poles.emplace_back(x, y, x * y / 256. + localRelief);
        w.push_back(weights[i % 4] * weights[j % 4]);
    }
    const auto smooth = std::make_shared<BSplineSurface>(4, 4, ku, kv, 13, 9, poles, w);
    const auto source = rectangularSplinePatch(smooth);
    double deviation = -123.;
    const auto result = wrapBodyOnSurface(source, target, options, nullptr, &deviation);
    FK_CHECK(result.isSheet() && checkBody(result, {true, true}).empty());
    const auto &fit = *result.face(result.faces().front()).surface;
    const auto proof = detail::planarMappingResidualBound(*smooth, target, options, 1., 1., fit,
        {0., 1.}, {0., 1.}, cap);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= cap);
    FK_CHECK(deviation >= proof.upperBound && deviation <= options.tolerance);
    // At V=.625 the local parameter of the second V span is 1/4.
    // B_2=54/256 and W=1344/256 in the quartic Bernstein basis.
    FK_CHECK_NEAR(fit.point(.375, .625).z(), 2. + .375 * .625 / 256. + .001 * 54. / 1344., cap);

    std::vector<Vec3> targetPoles;
    std::vector<double> targetWeights;
    for (std::size_t i = 0; i < controls.size(); ++i)
        for (double y : {0., 1.}) {
            targetPoles.emplace_back(controls[i], y, 2.);
            targetWeights.push_back(weights[i]);
        }
    const auto rationalTarget = BSplineSurface(4, 1, knots(4, {0., 1.}), knots(1, {0., 1.}),
        5, 2, targetPoles, targetWeights);
    const auto combined = detail::planarMappingResidualBound(*smooth, rationalTarget, options,
        1., 1., fit, {.125, .875}, {.125, .875}, cap);
    FK_CHECK(combined.status == detail::SurfaceMappingBoundStatus::Certified && combined.upperBound <= cap);

    std::vector<Vec3> curvedPoles;
    for (int i = 0; i < 3; ++i)
        for (double y : {0., 1.})
            curvedPoles.emplace_back(.5 * i, y, 2. + (i == 2 ? 1. / 512. : 0.));
    const auto curvedTarget = BSplineSurface(2, 1, knots(2, {0., 1.}), knots(1, {0., 1.}),
        3, 2, curvedPoles);
    const auto curvedResult = wrapBodyOnSurface(source, curvedTarget, options, nullptr, &deviation);
    FK_CHECK(curvedResult.isSheet() && checkBody(curvedResult, {true, true}).empty());
    const auto &curvedFit = *curvedResult.face(curvedResult.faces().front()).surface;
    const double x = .375, y = .625, height = x * y / 256. + .001 * 54. / 1344.;
    const auto expected = Vec3(x, y, 2. + x * x / 512.) + height * normalized(Vec3(-x / 256., 0., 1.));
    FK_CHECK(distance(curvedFit.point(x, y), expected) <= cap);
    FK_CHECK(deviation >= 0. && deviation <= options.tolerance);

    // The full projection detects the displaced non-Cartesian poles even
    // when the source frame stays aligned and the old image is reused.
    auto displaced = poles;
    displaced[4 * 9 + 4][0] += .001;
    const auto differentUV = BSplineSurface(4, 4, ku, kv, 13, 9, displaced, w);
    FK_CHECK(detail::planarMappingResidualBound(differentUV, target, options, 1., 1., fit,
        {0., 1.}, {0., 1.}, cap).status == detail::SurfaceMappingBoundStatus::Failed);
}

FK_TEST(MappingGlobalSingleFaceInclinedRationalSourceRelief) {
    const auto knots = [](int degree, std::initializer_list<double> breaks) {
        std::vector<double> result{*breaks.begin()};
        for (double k : breaks) result.insert(result.end(), degree, k);
        result.push_back(*(breaks.end() - 1));
        return result;
    };
    auto options = wrapOptions();
    options.sourcePlane = Frame3(Vec3(.25, -.125, .0625), Vec3(.25, .125, 1.), Vec3(1., 0., -.25));
    options.angle = .18;
    options.shift = {.125, -.25};
    options.normalOffset = .05;
    const auto kt = knots(1, {-2., .5, 2.});
    std::vector<Vec3> tp;
    for (double u : {-2., .5, 2.}) for (double v : {-2., .5, 2.}) tp.emplace_back(u, v, 2.);
    const auto target = BSplineSurface(1, 1, kt, kt, 3, 3, tp);
    const double cap = .2 * std::min(options.tolerance, linearResolution());
    const auto expectedOnPlane = [&](const Vec3 &p) {
        const Vec3 q = options.sourcePlane.toLocal(p);
        const double c = std::cos(options.angle), s = std::sin(options.angle);
        return Vec3(c * q.x() - s * q.y() + options.shift.x(), s * q.x() + c * q.y() + options.shift.y(),
                    2. + q.z() + options.normalOffset);
    };
    const auto ku = knots(8, {0., .25, .75, 1.}), kv = knots(4, {0., .125, .875, 1.});
    const std::array<double, 4> weights{3., 6., 7., 6.};
    const std::array<double, 5> controls{0., .125, .5, .875, 1.};
    const std::array<double, 4> vBreaks{0., .125, .875, 1.};
    std::vector<Vec3> poles;
    std::vector<double> w;
    for (int i = 0; i < 25; ++i) {
        double x = 0.;
        for (int k = 1; k <= 8; ++k) x += ku[i + k] / 8.;
        for (int j = 0; j < 13; ++j) {
            const int cell = std::min(j / 4, 2);
            const double y = vBreaks[cell] + (vBreaks[cell + 1] - vBreaks[cell]) * controls[j - 4 * cell];
            const double wt = weights[j % 4];
            const double z = i >= 8 && i <= 16 && j >= 4 && j <= 8
                ? 192. * hiddenShapeU[i - 8] * hiddenShapeV[j - 4] / wt : 0.;
            poles.emplace_back(x, y, z);
            w.push_back(wt);
        }
    }
    const auto hidden = std::make_shared<BSplineSurface>(8, 4, ku, kv, 25, 13, poles, w);
    const auto source = rectangularSplinePatch(hidden);
    const auto before = writeBodyBinary(source);
    constexpr double u = .25 + .5 * (3. / 8.), v = .5, z = 45. / 131072.;
    const Vec3 witness = expectedOnPlane({u, v, z});
    const Vec3 flat = expectedOnPlane({u, v, 0.});
    FK_CHECK(distance(hidden->point(u, v), Vec3(u, v, z)) <= 1e-15);
    FK_CHECK(std::abs(witness.x() - flat.x()) > 1e-5 && std::abs(witness.y() - flat.y()) > 1e-5);
    auto history = sameIndexHistory(source, source);
    const auto stamp = historyStamp(history);
    double deviation = -123.;
    bool rejected = false;
    try {
        const auto wrong = wrapBodyOnSurface(source, target, options, &history, &deviation);
        const auto &fit = *wrong.face(wrong.faces().front()).surface;
        FK_CHECK(distance(fit.point(u, v), witness) <= cap);
    } catch (const std::domain_error &e) {
        rejected = std::string(e.what()).find("budget continuo") != std::string::npos;
    }
    FK_CHECK(rejected && deviation == -123. && historyStamp(history) == stamp);
    FK_CHECK(writeBodyBinary(source) == before);

    // Keep all source spans and weights, but use a rational relief that the
    // bicubic fit can resolve. The plane target crosses an internal knot in
    // both projected coordinates.
    for (int i = 0; i < 25; ++i) for (int j = 0; j < 13; ++j) {
        auto &p = poles[i * 13 + j];
        p[2] = p.x() * p.y() / 4096. + (j == 6 ? 1e-4 / weights[2] : 0.);
    }
    const auto smooth = std::make_shared<BSplineSurface>(8, 4, ku, kv, 25, 13, poles, w);
    const auto smoothBody = rectangularSplinePatch(smooth);
    const auto result = wrapBodyOnSurface(smoothBody, target, options, &history, &deviation);
    FK_CHECK(result.isSheet() && checkBody(result, {true, true}).empty());
    checkFaceOrigins(smoothBody, result, history);
    const auto &fit = *result.face(result.faces().front()).surface;
    FK_CHECK(distance(fit.point(u, v), expectedOnPlane({u, v, u * v / 4096. + 1e-4 / 16.})) <= cap);
    const auto proof = detail::planarMappingResidualBound(*smooth, target, options, 1., 1., fit,
        {.125, .875}, {.1875, .8125}, cap);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= cap);
    FK_CHECK(deviation > 0. && deviation <= options.tolerance);

    // The next source has X different from its spline parameter. Use the
    // original homogeneous control net for the forward projection.
    const auto k1 = knots(1, {0., 1.});
    constexpr double midWeight = 1. + 1. / 64., lastVWeight = 1. + 1. / 32., midRelief = .01;
    const auto nonCartesian = std::make_shared<BSplineSurface>(2, 1, knots(2, {0., 1.}), k1, 3, 2,
        std::vector<Vec3>{{0.,0.,0.}, {0.,1.,0.}, {.5,0.,midRelief / midWeight},
                          {.5,1.,midRelief / midWeight}, {1.,0.,0.}, {1.,1.,0.}},
        std::vector<double>{1., lastVWeight, midWeight, midWeight * lastVWeight, 1., lastVWeight});
    const auto nonCartesianBody = rectangularSplinePatch(nonCartesian);
    constexpr double a = 3. / 8., b = 5. / 8.;
    constexpr double b1 = 2. * a * (1. - a), den = 1. + b1 * (midWeight - 1.);
    const Vec3 p((.5 * b1 * midWeight + a * a) / den, b * lastVWeight / (1. - b + b * lastVWeight),
                 b1 * midRelief / den);
    FK_CHECK(distance(nonCartesian->point(a, b), p) <= 1e-15);
    const Vec3 q = expectedOnPlane(p);
    constexpr double curvature = 1. / 1024.;
    const auto k2 = knots(2, {-2., 2.}), kr = knots(1, {-2., 2.});
    std::vector<Vec3> curvedPoles;
    for (int i : {-1, 0, 1}) for (double y : {-2., 2.})
        curvedPoles.emplace_back(2. * i, y, 2. + (i ? 4. : -4.) * curvature);
    const auto curved = BSplineSurface(2, 1, k2, kr, 3, 2, curvedPoles);
    const auto curvedBody = wrapBodyOnSurface(nonCartesianBody, curved, options, nullptr, &deviation);
    FK_CHECK(curvedBody.isSheet() && checkBody(curvedBody, {true, true}).empty());
    const Vec3 curving = Vec3(q.x(), q.y(), 2. + curvature * q.x() * q.x())
        + (q.z() - 2.) * normalized(Vec3(-2. * curvature * q.x(), 0., 1.));
    FK_CHECK(distance(curvedBody.face(curvedBody.faces().front()).surface->point(a, b), curving) <= cap);

    constexpr double endWeight = 1. + 1. / 1024.;
    const auto rationalTarget = BSplineSurface(1, 1, kr, kr, 2, 2,
        {{-2.,-2.,2.}, {-2.,2.,2.}, {2.,-2.,2.}, {2.,2.,2.}}, {1., 1., endWeight, endWeight});
    const auto rationalBody = wrapBodyOnSurface(nonCartesianBody, rationalTarget, options, nullptr, &deviation);
    FK_CHECK(rationalBody.isSheet() && checkBody(rationalBody, {true, true}).empty());
    constexpr double centerWeight = .5 * (1. + endWeight);
    const double t = .5 + .25 * q.x() * centerWeight * centerWeight / endWeight;
    const double x = (2. * endWeight * t - 2. * (1. - t)) / (1. - t + endWeight * t);
    FK_CHECK(distance(rationalBody.face(rationalBody.faces().front()).surface->point(a, b),
                      Vec3(x, q.y(), q.z())) <= cap);
}

FK_TEST(MappingGlobalSingleFaceInclinedPolynomialSpans) {
    const auto knots = [](int degree, const std::vector<double> &breaks) {
        std::vector<double> result{breaks.front()};
        for (double k : breaks) result.insert(result.end(), degree, k);
        result.push_back(breaks.back());
        return result;
    };
    const auto greville = [](const std::vector<double> &k, std::size_t i, int degree) {
        double sum = 0.;
        for (int j = 1; j <= degree; ++j) sum += k[i + j];
        return sum / degree;
    };
    const auto build = [&](int pu, int pv, const std::vector<double> &ku, const std::vector<double> &kv,
                           const auto &height) {
        const int nu = int(ku.size()) - pu - 1, nv = int(kv.size()) - pv - 1;
        std::vector<Vec3> poles;
        for (int i = 0; i < nu; ++i)
            for (int j = 0; j < nv; ++j)
                poles.emplace_back(greville(ku, i, pu), greville(kv, j, pv), height(i, j));
        return std::make_shared<BSplineSurface>(pu, pv, ku, kv, nu, nv, poles);
    };
    const auto hidden = build(8, 4, knots(8, {0., .25, .75, 1.}), knots(4, {0., .125, .875, 1.}),
        [](int i, int j) {
            return i >= 8 && i <= 16 && j >= 4 && j <= 8
                ? 32. * hiddenShapeU[i - 8] * hiddenShapeV[j - 4] : 0.;
        });
    const auto source = rectangularSplinePatch(hidden);
    const auto sourceBefore = writeBodyBinary(source);
    const auto target = build(1, 1, knots(1, {-2., .5, 2.}), knots(1, {-2., .5, 2.}), [](int, int) { return 2.; });
    auto options = wrapOptions();
    options.sourcePlane = Frame3(Vec3(.25, -.125, .0625), Vec3(.25, .125, 1.), Vec3(1., 0., -.25));
    options.angle = .18;
    options.shift = {.125, -.25};
    options.normalOffset = .05;
    const auto mappedPoint = [&](Vec3 p) {
        const auto q = options.sourcePlane.toLocal(p);
        const double c = std::cos(options.angle), s = std::sin(options.angle);
        return Vec3(c * q.x() - s * q.y() + options.shift.x(), s * q.x() + c * q.y() + options.shift.y(),
                    2. + q.z() + options.normalOffset);
    };
    const double cap = .2 * std::min(options.tolerance, linearResolution());
    constexpr double u = .25 + .5 * (3./8.), v = .5, witness = 45. / 131072.;
    FK_CHECK_NEAR(hidden->point(u, v).z(), witness, 1e-15);
    FK_CHECK(witness > options.tolerance);
    for (double sample : {0., .125, .25, .5, .75, .875, 1.})
        FK_CHECK_NEAR(hidden->point(.25 + .5 * sample, v).z(), 0., 1e-15);

    auto history = sameIndexHistory(source, source);
    const auto stamp = historyStamp(history);
    double deviation = -123.;
    bool rejected = false;
    try {
        (void)wrapBodyOnSurface(source, *target, options, &history, &deviation);
    } catch (const std::domain_error &e) {
        rejected = std::string(e.what()).find("budget continuo") != std::string::npos;
    }
    FK_CHECK(rejected && deviation == -123. && historyStamp(history) == stamp);
    FK_CHECK(writeBodyBinary(source) == sourceBefore);

    // The same biquadratic relief represented on two independent grids.
    const auto parabola = [&](const std::vector<double> &k, int i, int degree) {
        double square = 0.;
        for (int a = 1; a <= degree; ++a)
            for (int b = a + 1; b <= degree; ++b)
                square += k[i + a] * k[i + b];
        return greville(k, i, degree) - square / (degree * (degree - 1) / 2);
    };
    const std::vector<double> ku{0., 0., 0., .25, .75, 1., 1., 1.}, kv{0., 0., 0., .5, 1., 1., 1.};
    const auto smooth = build(2, 2, ku, kv, [&](int i, int j) {
        return parabola(ku, i, 2) * parabola(kv, j, 2) / 256.;
    });
    const auto proof = [&](const BSplineSurface &input, const Surface &image, Interval ur, Interval vr) {
        return detail::planarMappingResidualBound(input, *target, options, 1., 1., image, ur, vr, cap);
    };
    const auto exact = mappedPoint({u, v, witness});
    const auto missing = mappedPoint({u, v, 0.});
    FK_CHECK(std::abs(exact.x() - missing.x()) > 1e-5 && std::abs(exact.y() - missing.y()) > 1e-5);

    const auto smoothBody = rectangularSplinePatch(smooth);
    const auto result = wrapBodyOnSurface(smoothBody, *target, options, &history, &deviation);
    FK_CHECK(result.isSheet() && checkBody(result, {true, true}).empty());
    checkFaceOrigins(smoothBody, result, history);
    const auto &fit = *result.face(result.faces().front()).surface;
    const auto fitProof = proof(*smooth, fit, {0., 1.}, {0., 1.});
    FK_CHECK(fitProof.status == detail::SurfaceMappingBoundStatus::Certified && fitProof.upperBound <= cap);
    FK_CHECK(deviation >= fitProof.upperBound && deviation <= options.tolerance);
    const auto witnessPoint = mappedPoint({u, v, u * (1. - u) * v * (1. - v) / 256.});
    FK_CHECK(distance(fit.point(u, v), witnessPoint) <= cap);
}

namespace {
constexpr double probeU = 3. / 8.;
constexpr double probeV = 5. / 8.;

std::shared_ptr<BSplineSurface> nonCartesianSource(double middleWeight = 1., double farVWeight = 1.) {
    auto weights = middleWeight == 1. && farVWeight == 1. ? std::vector<double>{}
        : std::vector<double>{1., farVWeight, middleWeight, middleWeight * farVWeight, 1., farVWeight};
    return std::make_shared<BSplineSurface>(2, 1,
        std::vector<double>{0., 0., 0., 1., 1., 1.}, std::vector<double>{0., 0., 1., 1.}, 3, 2,
        std::vector<Vec3>{{0.,0.,0.}, {0.,.06,0.}, {.043,0.,.002}, {.043,.06,.002}, {.08,0.,0.}, {.08,.06,0.}},
        std::move(weights));
}

Vec3 nonCartesianProbe(double middleWeight = 1., double farVWeight = 1.) {
    const double b = 2. * probeU * (1. - probeU) * middleWeight;
    const double w = (1. - probeU) * (1. - probeU) + b + probeU * probeU;
    const double y = .06 * probeV * farVWeight / (1. - probeV + probeV * farVWeight);
    return {(.043 * b + .08 * probeU * probeU) / w, y, .002 * b / w};
}

SurfaceWrapOptions inclinedWrapOptions() {
    auto options = wrapOptions();
    options.sourcePlane = Frame3({}, Vec3(.1, .07, 1.), Vec3(1., 0., -.1));
    options.angle = .21;
    return options;
}

Vec3 projectedProbe(const SurfaceWrapOptions &options, const Vec3 &p, double scaleU = 1., double scaleV = 1.) {
    const auto local = options.sourcePlane.toLocal(p);
    const double c = std::cos(options.angle), s = std::sin(options.angle);
    return {options.anchor.x() + (c * local.x() - s * local.y()) / scaleU,
            options.anchor.y() + (s * local.x() + c * local.y()) / scaleV, local.z() + options.normalOffset};
}

void checkSingleFaceSourceWrap(const std::shared_ptr<BSplineSurface> &input, const Surface &target,
                               const SurfaceWrapOptions &options, const Vec3 &expected,
                               double scaleU = 1., double scaleV = 1.) {
    const auto source = rectangularSplinePatch(input);
    const double cap = .2 * std::min(options.tolerance, linearResolution());
    double deviation = -123.;
    const auto mapped = wrapBodyOnSurface(source, target, options, nullptr, &deviation);
    FK_CHECK(mapped.isSheet() && checkBody(mapped, {true, true}).empty());
    const auto &fit = *mapped.face(mapped.faces().front()).surface;
    FK_CHECK(distance(fit.point(probeU, probeV), expected) <= cap);
    const auto proof = detail::planarMappingResidualBound(*input, target, options, scaleU, scaleV, fit,
        {.125, .875}, {.25, .875}, cap);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound <= cap);
    FK_CHECK(deviation >= 0. && deviation <= options.tolerance);
}

BSplineSurface planeSplineTarget() {
    const std::vector<double> k{-1., -1., 1., 1.};
    return BSplineSurface(1, 1, k, k, 2, 2, {{-1.,-1.,2.}, {-1.,1.,2.}, {1.,-1.,2.}, {1.,1.,2.}});
}
}

FK_TEST(MappingGlobalSingleFaceNonCartesianAlignedSource) {
    const auto options = wrapOptions();
    for (double middleWeight : {1., 1. + 1. / 32.}) {
        const auto predicted = nonCartesianProbe(middleWeight);
        const auto input = nonCartesianSource(middleWeight);
        FK_CHECK(std::abs(predicted.x() - probeU) > .1);
        checkSingleFaceSourceWrap(input, planeSplineTarget(), options, predicted + Vec3(0., 0., 2.));
    }
}

FK_TEST(MappingGlobalSingleFaceInstancedSource) {
    const auto options = inclinedWrapOptions();
    constexpr double scale = 1.5;
    const auto placement = Transform3::translation(Vec3(.01, .03, .05))
        * Transform3::rotation({}, Vec3(0., 0., 1.), .23)
        * Transform3::scaling({}, scale)
        * Transform3::reflection({}, Vec3(0., 1., 0.));
    for (double middleWeight : {1., 1. + 1. / 32.}) {
        const auto input = std::make_shared<BSplineSurface>(nonCartesianSource(middleWeight), placement);
        const auto q = projectedProbe(options, placement.applyToPoint(nonCartesianProbe(middleWeight)));
        checkSingleFaceSourceWrap(input, planeSplineTarget(), options, q + Vec3(0., 0., 2.));
    }
}

FK_TEST(MappingGlobalSingleFaceSplineSourceOntoAnalyticPlane) {
    const auto options = inclinedWrapOptions();
    const Frame3 frame(Vec3(3., 4., 5.), Vec3(0., .6, .8), Vec3(1., 0., 0.));
    const Plane target(frame);
    for (double middleWeight : {1., 1. + 1. / 32.}) {
        const auto q = projectedProbe(options, nonCartesianProbe(middleWeight));
        checkSingleFaceSourceWrap(nonCartesianSource(middleWeight), target, options, frame.toGlobal(q));
    }
}

FK_TEST(MappingGlobalSingleFaceSplineSourceAcrossCylinderSeam) {
    constexpr double radius = 32.;
    auto options = inclinedWrapOptions();
    options.anchor = {kTwoPi - .0005, 0.};
    const CylindricalSurface target(Frame3(), radius);
    const auto q = projectedProbe(options, nonCartesianProbe(), radius);
    FK_CHECK(q.x() > kTwoPi);
    const Vec3 expected((radius + q.z()) * std::cos(q.x()), (radius + q.z()) * std::sin(q.x()), q.y());
    checkSingleFaceSourceWrap(nonCartesianSource(), target, options, expected, radius);
}

FK_TEST(MappingGlobalSingleFaceSplineSourceOntoSplineExtrusion) {
    auto options = inclinedWrapOptions();
    const BSplineCurve<3> curve(2, {-1., -1., -1., 1., 1., 1.},
        {{-1. + 1. / 16., 0., 2.}, {-1. / 16., 0., 2.}, {1. + 1. / 16., 0., 2.}});
    const double seam = 1. / 32.;
    const ExtrusionSurface target(std::make_shared<BSplineCurve<3>>(curve.insertKnot(seam)), Vec3(0., 1., 0.));
    const auto q = projectedProbe(options, nonCartesianProbe());
    const auto edge = projectedProbe(options, nonCartesianSource()->point(1., probeV));
    FK_CHECK(q.x() < seam && edge.x() > seam);
    const Vec3 expected(q.x() + q.x() * q.x() / 16., q.y(), 2. + q.z());
    checkSingleFaceSourceWrap(nonCartesianSource(), target, options, expected);
}

namespace {
Vec3 radialDirection(double angle) {
    return {std::cos(angle), std::sin(angle), 0.};
}
}

FK_TEST(MappingGlobalSingleFaceSplineSourceOntoCone) {
    constexpr double radius = 48., inclination = .22;
    const ConicalSurface target(Frame3(), inclination, radius);
    const double sinAngle = std::sin(inclination), cosAngle = std::cos(inclination);
    const Vec3 axis(0., 0., 1.);
    for (double v : {.3, -(radius + 32.) / sinAngle}) {
        auto options = inclinedWrapOptions();
        options.anchor = {kTwoPi - .00035, v};
        const double scaleU = std::abs(radius + v * sinAngle);
        const auto q = projectedProbe(options, nonCartesianProbe(), scaleU);
        const double rho = radius + q.y() * sinAngle;
        const auto radial = radialDirection(q.x());
        const auto normal = (rho > 0. ? 1. : -1.) * (cosAngle * radial - sinAngle * axis);
        const auto expected = rho * radial + q.y() * cosAngle * axis + q.z() * normal;
        checkSingleFaceSourceWrap(nonCartesianSource(), target, options, expected, scaleU);
    }
}

FK_TEST(MappingGlobalSingleFaceSplineSourceOntoSphere) {
    constexpr double radius = 64.;
    auto options = inclinedWrapOptions();
    options.anchor = {.6, .24};
    const SphericalSurface target(Frame3(), radius);
    const double scaleU = radius * std::cos(options.anchor.y());
    const auto q = projectedProbe(options, nonCartesianProbe(), scaleU, radius);
    const auto expected = (radius + q.z()) * (std::cos(q.y()) * radialDirection(q.x())
        + Vec3(0., 0., std::sin(q.y())));
    checkSingleFaceSourceWrap(nonCartesianSource(), target, options, expected, scaleU, radius);
}

FK_TEST(MappingGlobalSingleFaceSplineSourceAcrossBothTorusSeams) {
    constexpr double major = 96., minor = 64.;
    auto options = inclinedWrapOptions();
    options.anchor = {-.0001, -.00025};
    const ToroidalSurface target(Frame3(), major, minor);
    const double scaleU = major + minor * std::cos(options.anchor.y());
    const auto q = projectedProbe(options, nonCartesianProbe(), scaleU, minor);
    FK_CHECK(options.anchor.x() < 0. && q.x() > 0. && options.anchor.y() < 0. && q.y() > 0.);
    const double rho = minor + q.z();
    const auto expected = (major + rho * std::cos(q.y())) * radialDirection(q.x())
        + Vec3(0., 0., rho * std::sin(q.y()));
    checkSingleFaceSourceWrap(nonCartesianSource(), target, options, expected, scaleU, minor);
}

FK_TEST(MappingGlobalSingleFaceTorusPhaseNearTwoPi) {
    constexpr double major = 96., minor = 64.;
    auto options = inclinedWrapOptions();
    options.anchor = {kTwoPi - .0001, kTwoPi - .00025};
    const ToroidalSurface target(Frame3(), major, minor);
    const double scaleU = major + minor * std::cos(options.anchor.y());
    const auto q = projectedProbe(options, nonCartesianProbe(), scaleU, minor);
    FK_CHECK(options.anchor.x() < kTwoPi && q.x() > kTwoPi && options.anchor.y() < kTwoPi && q.y() > kTwoPi);
    const double rho = minor + q.z();
    const auto expected = (major + rho * std::cos(q.y())) * radialDirection(q.x())
        + Vec3(0., 0., rho * std::sin(q.y()));
    checkSingleFaceSourceWrap(nonCartesianSource(), target, options, expected, scaleU, minor);
}

FK_TEST(MappingGlobalSingleFaceSplineSourceOntoLineRevolution) {
    constexpr double radius = 48., slope = .125;
    const Vec3 axis(0., 0., 1.);
    const auto line = std::make_shared<Line<3>>(Vec3(radius, 0., .2), Vec3(slope, 0., 1.));
    const RevolutionSurface target(line, {}, axis);
    auto options = inclinedWrapOptions();
    options.anchor = {.8, .25};
    const double length = std::sqrt(1. + slope * slope);
    const double scaleU = radius + options.anchor.y() * slope / length;
    const auto q = projectedProbe(options, nonCartesianProbe(), scaleU);
    const auto radial = radialDirection(q.x());
    const auto expected = (radius + q.y() * slope / length) * radial + (.2 + q.y() / length) * axis
        + (q.z() / length) * (radial - slope * axis);
    checkSingleFaceSourceWrap(nonCartesianSource(), target, options, expected, scaleU);
}

FK_TEST(MappingGlobalSingleFaceSplineSourceOntoTrimmedEllipticRevolution) {
    constexpr double middle = 72., radialRadius = 48., axialRadius = 12.;
    const Vec3 axis(0., 0., 1.);
    const auto ellipse = std::make_shared<Ellipse<3>>(Vec3(middle, 0., 1.), Vec3(1., 0., 0.), axis, radialRadius, axialRadius);
    const auto arc = std::make_shared<TrimmedCurve<3>>(ellipse, .25, 1.4);
    const RevolutionSurface target(arc, {}, axis);
    auto options = inclinedWrapOptions();
    options.anchor = {.3, .6};
    const auto r = [](double v) { return middle + radialRadius * std::cos(v); };
    const auto dr = [](double v) { return -radialRadius * std::sin(v); };
    const auto dz = [](double v) { return axialRadius * std::cos(v); };
    const double scaleU = r(options.anchor.y());
    const double scaleV = std::hypot(dr(options.anchor.y()), dz(options.anchor.y()));
    const auto q = projectedProbe(options, nonCartesianProbe(), scaleU, scaleV);
    const auto radial = radialDirection(q.x());
    const auto expected = r(q.y()) * radial + (1. + axialRadius * std::sin(q.y())) * axis
        + q.z() * normalized(dz(q.y()) * radial - dr(q.y()) * axis);
    checkSingleFaceSourceWrap(nonCartesianSource(), target, options, expected, scaleU, scaleV);
}

FK_TEST(MappingGlobalSingleFaceSplineSourceAcrossRevolvedMeridianKnot) {
    constexpr double radius = 50., curvature = 1. / 16., knot = 1. / 32.;
    const BSplineCurve<3> meridian(2, {-1., -1., -1., 1., 1., 1.},
        {{radius + curvature, 0., -1.}, {radius - curvature, 0., 0.}, {radius + curvature, 0., 1.}});
    const Vec3 axis(0., 0., 1.);
    const RevolutionSurface target(std::make_shared<BSplineCurve<3>>(meridian.insertKnot(knot)), {}, axis);
    const auto options = inclinedWrapOptions();
    const auto q = projectedProbe(options, nonCartesianProbe(), radius);
    FK_CHECK(q.y() > knot && options.anchor.y() < knot);
    const auto radial = radialDirection(q.x());
    const auto expected = (radius + curvature * q.y() * q.y()) * radial + q.y() * axis
        + q.z() * normalized(radial - 2. * curvature * q.y() * axis);
    checkSingleFaceSourceWrap(nonCartesianSource(), target, options, expected, radius);
}

FK_TEST(MappingGlobalSingleFaceRationalSourceOntoSplineExtrusion) {
    const auto options = inclinedWrapOptions();
    constexpr double sourceWeight = 1. + 1. / 32., bend = 1. / 1024., knot = 1. / 32.;
    const std::vector<Vec3> poles{{-1. + 1. / 16., 0., 2. + bend}, {-1. / 16., 0., 2. - bend},
                                 {1. + 1. / 16., 0., 2. + bend}};
    for (double middle : {1., 1. + 1. / 64.}) {
        const auto weights = middle == 1. ? std::vector<double>{} : std::vector<double>{1., middle, 1.};
        const BSplineCurve<3> curve(2, {-1., -1., -1., 1., 1., 1.}, poles, weights);
        const ExtrusionSurface target(std::make_shared<BSplineCurve<3>>(curve.insertKnot(knot)), Vec3(0., 1., 0.));
        const auto input = nonCartesianSource(sourceWeight);
        const double scaleU = 2. / (1. + middle);
        const auto q = projectedProbe(options, nonCartesianProbe(sourceWeight), scaleU);
        FK_CHECK(q.x() < knot && projectedProbe(options, input->point(1., probeV), scaleU).x() > knot);
        const double t = .5 * (1. + q.x()), mt = 1. - t;
        const std::array<double, 3> terms{mt * mt, 2. * middle * t * mt, t * t};
        const std::array<double, 3> slopes{-mt, middle * (1. - 2. * t), t};
        double w = 0., dw = 0.;
        Vec3 position, tangent;
        for (int k = 0; k < 3; ++k) {
            w += terms[k];
            dw += slopes[k];
            position += terms[k] * poles[k];
            tangent += slopes[k] * poles[k];
        }
        position = position / w;
        tangent = (tangent - dw * position) / w;
        const auto expected = position + Vec3(0., q.y(), 0.)
            + q.z() * normalized(Vec3(-tangent.z(), 0., tangent.x()));
        checkSingleFaceSourceWrap(input, target, options, expected, scaleU);
    }
}

FK_TEST(MappingGlobalSingleFaceRationalSourceAcrossCylinderSeam) {
    constexpr double radius = 32., middleWeight = 1. + 1. / 32.;
    const CylindricalSurface target(Frame3(), radius);
    const auto source = nonCartesianSource(middleWeight);
    for (double seam : {0., kTwoPi}) {
        auto options = inclinedWrapOptions();
        options.anchor = {seam - .0005, 0.};
        const auto q = projectedProbe(options, nonCartesianProbe(middleWeight), radius);
        FK_CHECK(options.anchor.x() < seam && q.x() > seam);
        const auto expected = (radius + q.z()) * radialDirection(q.x()) + Vec3(0., 0., q.y());
        checkSingleFaceSourceWrap(source, target, options, expected, radius);
    }
}

FK_TEST(MappingGlobalSingleFaceRationalSourceOnReflectedEllipticExtrusion) {
    constexpr double middleWeight = 1. + 1. / 32., farVWeight = 1. + 1. / 16.;
    constexpr double major = 18., minor = 11., first = .35, last = first + kTwoPi;
    const auto ellipse = std::make_shared<Ellipse<3>>(Vec3{}, Vec3(1., 0., 0.), Vec3(0., 1., 0.), major, minor);
    const auto placement = Transform3::translation(Vec3(1., -2., 0.))
        * Transform3::reflection({}, Vec3(1., 0., 0.));
    const auto reflected = std::make_shared<TransformedCurve>(ellipse, placement);
    const auto closed = std::make_shared<TrimmedCurve<3>>(reflected, first, last);
    const Vec3 direction = normalized(Vec3(0., .15, 1.));
    const ExtrusionSurface target(closed, direction);
    FK_CHECK(target.isUPeriodic() && target.uDomain().lo == first && target.uDomain().hi == last);
    const auto source = nonCartesianSource(middleWeight, farVWeight);
    auto options = inclinedWrapOptions();
    options.anchor = {last - .0005, 0.};
    const auto p = nonCartesianProbe(middleWeight, farVWeight);
    const auto tangent = [](double u) { return Vec3(major * std::sin(u), minor * std::cos(u), 0.); };
    const double scaleU = norm(tangent(options.anchor.x()));
    const auto q = projectedProbe(options, p, scaleU);
    FK_CHECK(options.anchor.x() < last && q.x() > last);
    const double u = q.x() - (last - first);
    const Vec3 position(1. - major * std::cos(u), -2. + minor * std::sin(u), 0.);
    const auto expected = position + q.y() * direction + q.z() * normalized(cross(tangent(u), direction));
    checkSingleFaceSourceWrap(source, target, options, expected, scaleU);
}

FK_TEST(MappingGlobalSingleFaceRationalSourceOnBothConeNappes) {
    constexpr double radius = 48., inclination = .22, middleWeight = 1. + 1. / 32.;
    const ConicalSurface target(Frame3(), inclination, radius);
    const auto source = nonCartesianSource(middleWeight);
    const auto position = nonCartesianProbe(middleWeight);
    const double sinAngle = std::sin(inclination), cosAngle = std::cos(inclination);
    const Vec3 axis(0., 0., 1.);
    for (double v : {.3, -(radius + 32.) / sinAngle}) {
        auto options = inclinedWrapOptions();
        options.anchor = {kTwoPi - .00035, v};
        const double scaleU = std::abs(radius + v * sinAngle);
        const auto q = projectedProbe(options, position, scaleU);
        const double rho = radius + q.y() * sinAngle;
        const auto radial = radialDirection(q.x());
        const auto normal = (rho > 0. ? 1. : -1.) * (cosAngle * radial - sinAngle * axis);
        const auto expected = rho * radial + q.y() * cosAngle * axis + q.z() * normal;
        checkSingleFaceSourceWrap(source, target, options, expected, scaleU);
    }
}

FK_TEST(MappingGlobalSingleFaceRationalSourceOntoSphere) {
    constexpr double radius = 64., middleWeight = 1. + 1. / 32., farVWeight = 1. + 1. / 16.;
    auto options = inclinedWrapOptions();
    options.anchor = {.6, .24};
    const SphericalSurface target(Frame3(), radius);
    const auto source = nonCartesianSource(middleWeight, farVWeight);
    const double scaleU = radius * std::cos(options.anchor.y());
    const auto q = projectedProbe(options, nonCartesianProbe(middleWeight, farVWeight), scaleU, radius);
    const auto expected = (radius + q.z()) * (std::cos(q.y()) * radialDirection(q.x())
        + Vec3(0., 0., std::sin(q.y())));
    checkSingleFaceSourceWrap(source, target, options, expected, scaleU, radius);
}

FK_TEST(MappingGlobalSingleFaceRationalSourceAcrossBothTorusSeams) {
    constexpr double major = 96., minor = 64., middleWeight = 1. + 1. / 32., farVWeight = 1. + 1. / 16.;
    const auto source = nonCartesianSource(middleWeight, farVWeight);
    const auto position = nonCartesianProbe(middleWeight, farVWeight);
    const ToroidalSurface target(Frame3(), major, minor);
    for (double seam : {0., kTwoPi}) {
        auto options = inclinedWrapOptions();
        options.anchor = {seam - .0001, seam - .00025};
        const double scaleU = major + minor * std::cos(options.anchor.y());
        const auto q = projectedProbe(options, position, scaleU, minor);
        FK_CHECK(options.anchor.x() < seam && q.x() > seam && options.anchor.y() < seam && q.y() > seam);
        const double rho = minor + q.z();
        const auto expected = (major + rho * std::cos(q.y())) * radialDirection(q.x())
            + Vec3(0., 0., rho * std::sin(q.y()));
        checkSingleFaceSourceWrap(source, target, options, expected, scaleU, minor);
    }
}

FK_TEST(MappingGlobalSingleFaceRationalSourceOntoSpindleTorusInnerBranch) {
    constexpr double major = 16., minor = 64., middleWeight = 1. + 1. / 32.;
    auto options = inclinedWrapOptions();
    options.anchor = {kTwoPi - .00035, .5 * kTwoPi - .00025};
    const auto source = nonCartesianSource(middleWeight);
    const ToroidalSurface target(Frame3(), major, minor);
    const double scaleU = -(major + minor * std::cos(options.anchor.y()));
    const auto q = projectedProbe(options, nonCartesianProbe(middleWeight), scaleU, minor);
    FK_CHECK(major + minor * std::cos(q.y()) < 0.);
    const double rho = minor - q.z();
    const auto expected = (major + rho * std::cos(q.y())) * radialDirection(q.x())
        + Vec3(0., 0., rho * std::sin(q.y()));
    checkSingleFaceSourceWrap(source, target, options, expected, scaleU, minor);
}

namespace {
const std::vector<Vec3> rationalMeridianSourcePoles{{0., 0., 0.}, {0., .06, .001},
                                                   {.08, 0., .002}, {.08, .06, -.001}};
const std::vector<double> rationalMeridianSourceWeights{1., 1. + 1. / 16., 1. + 1. / 32., 1. + 1. / 8.};

std::shared_ptr<BSplineSurface> rationalMeridianSource() {
    const std::vector<double> knots{0., 0., 1., 1.};
    return std::make_shared<BSplineSurface>(1, 1, knots, knots, 2, 2,
        rationalMeridianSourcePoles, rationalMeridianSourceWeights);
}

Vec3 rationalMeridianProbe() {
    const std::array<double, 4> basis{(1. - probeU) * (1. - probeV), (1. - probeU) * probeV,
                                      probeU * (1. - probeV), probeU * probeV};
    Vec3 numerator;
    double denominator = 0.;
    for (std::size_t i = 0; i < basis.size(); ++i) {
        const double w = basis[i] * rationalMeridianSourceWeights[i];
        numerator += w * rationalMeridianSourcePoles[i];
        denominator += w;
    }
    return numerator / denominator;
}
}

FK_TEST(MappingGlobalSingleFaceRationalSourceOntoLineRevolution) {
    constexpr double radius = 48., slope = .125, middleWeight = 1. + 1. / 32.;
    const Vec3 axis(0., 0., 1.);
    const auto line = std::make_shared<Line<3>>(Vec3(radius, 0., .2), Vec3(slope, 0., 1.));
    const RevolutionSurface target(line, {}, axis);
    auto options = inclinedWrapOptions();
    options.anchor = {kTwoPi - .00035, .25};
    const double length = std::sqrt(1. + slope * slope);
    const double scaleU = radius + options.anchor.y() * slope / length;
    const auto q = projectedProbe(options, nonCartesianProbe(middleWeight), scaleU);
    FK_CHECK(q.x() > kTwoPi);
    const auto radial = radialDirection(q.x());
    const auto expected = (radius + q.y() * slope / length) * radial + (.2 + q.y() / length) * axis
        + (q.z() / length) * (radial - slope * axis);
    checkSingleFaceSourceWrap(nonCartesianSource(middleWeight), target, options, expected, scaleU);
}

FK_TEST(MappingGlobalSingleFaceRationalSourceOntoTrimmedEllipticRevolution) {
    constexpr double middle = 72., radialRadius = 48., axialRadius = 12.;
    const Vec3 axis(0., 0., 1.);
    const auto ellipse = std::make_shared<Ellipse<3>>(Vec3(middle, 0., 1.), Vec3(1., 0., 0.), axis,
        radialRadius, axialRadius);
    const auto arc = std::make_shared<TrimmedCurve<3>>(ellipse, .25, 1.4);
    const RevolutionSurface target(arc, {}, axis);
    auto options = inclinedWrapOptions();
    options.anchor = {.3, .6};
    const auto r = [](double v) { return middle + radialRadius * std::cos(v); };
    const auto dr = [](double v) { return -radialRadius * std::sin(v); };
    const auto dz = [](double v) { return axialRadius * std::cos(v); };
    const double scaleU = r(options.anchor.y());
    const double scaleV = std::hypot(dr(options.anchor.y()), dz(options.anchor.y()));
    const auto q = projectedProbe(options, rationalMeridianProbe(), scaleU, scaleV);
    const auto radial = radialDirection(q.x());
    const auto expected = r(q.y()) * radial + (1. + axialRadius * std::sin(q.y())) * axis
        + q.z() * normalized(dz(q.y()) * radial - dr(q.y()) * axis);
    checkSingleFaceSourceWrap(rationalMeridianSource(), target, options, expected, scaleU, scaleV);
}

FK_TEST(MappingGlobalSingleFaceRationalSourceAcrossRevolvedMeridianKnot) {
    constexpr double radius = 64., curvature = 1. / 16., knot = 1. / 32.;
    const std::vector<Vec3> poles{{radius + curvature, 0., -1.}, {radius - curvature, 0., 0.},
                                  {radius + curvature, 0., 1.}};
    const Vec3 axis(0., 0., 1.);
    const auto options = inclinedWrapOptions();
    const auto input = rationalMeridianSource();
    for (double middle : {1., 1. + 1. / 64.}) {
        const auto weights = middle == 1. ? std::vector<double>{} : std::vector<double>{1., middle, 1.};
        const BSplineCurve<3> meridian(2, {-1., -1., -1., 1., 1., 1.}, poles, weights);
        const RevolutionSurface target(std::make_shared<BSplineCurve<3>>(meridian.insertKnot(knot)), {}, axis);
        const double scaleU = radius + curvature * (1. - middle) / (1. + middle);
        const double scaleV = 2. / (1. + middle);
        const auto q = projectedProbe(options, rationalMeridianProbe(), scaleU, scaleV);
        FK_CHECK(options.anchor.y() < knot && q.y() > knot);
        const double t = .5 * (1. + q.y()), mt = 1. - t;
        const std::array<double, 3> terms{mt * mt, 2. * middle * t * mt, t * t};
        const std::array<double, 3> slopes{-mt, middle * (1. - 2. * t), t};
        double w = 0., dw = 0.;
        Vec3 position, tangent;
        for (int k = 0; k < 3; ++k) {
            w += terms[k];
            dw += slopes[k];
            position += terms[k] * poles[k];
            tangent += slopes[k] * poles[k];
        }
        position = position / w;
        tangent = (tangent - dw * position) / w;
        const auto radial = radialDirection(q.x());
        const auto normal = normalized(tangent.z() * radial - tangent.x() * axis);
        const auto expected = position.x() * radial + position.z() * axis + q.z() * normal;
        checkSingleFaceSourceWrap(input, target, options, expected, scaleU, scaleV);
    }
}

FK_TEST(MappingGlobalSingleFaceRationalSourceOntoInclinedAxisRevolution) {
    constexpr double radius = 64., slope = .125, middleWeight = 1. + 1. / 32., sourceScale = .25;
    const Vec3 axis(0., 0., 1.);
    const auto rotation = Transform3::rotation({}, Vec3(1., 2., 3.), .37);
    const auto line = std::make_shared<Line<3>>(Vec3(radius, 0., .2), Vec3(slope, 0., 1.));
    const RevolutionSurface target(std::make_shared<TransformedCurve>(line, rotation), {}, rotation.applyToVector(axis));
    const auto input = std::make_shared<BSplineSurface>(nonCartesianSource(middleWeight),
        Transform3::scaling({}, sourceScale));
    auto options = inclinedWrapOptions();
    options.anchor = {.6, .25};
    const double length = std::sqrt(1. + slope * slope);
    const double scaleU = radius + options.anchor.y() * slope / length;
    const auto q = projectedProbe(options, sourceScale * nonCartesianProbe(middleWeight), scaleU);
    const auto radial = radialDirection(q.x());
    const auto expected = (radius + q.y() * slope / length) * radial + (.2 + q.y() / length) * axis
        + (q.z() / length) * (radial - slope * axis);
    checkSingleFaceSourceWrap(input, target, options, rotation.applyToPoint(expected), scaleU);
}

namespace {
constexpr double periodicSourceBudget = 2e-8;

// At the periodic seam the end spans share (t, t²/8), where t is
// the signed distance to the seam measured in units of one period.
std::shared_ptr<BSplineSurface> periodicSource(bool inU, bool inV, double origin, double period,
                                              bool rational = false, double endpointJump = 0.) {
    const std::vector<double> shape{0., .125, .25, 0., -.25, -.125, 0.};
    const std::vector<double> relief{0., 0., 1. / 128., 1. / 128., 1. / 128., 0., 0.};
    const std::vector<double> native{0., 0., 0., 1., 1., 1.};
    std::vector<double> periodic{0., 0., 0., .25, .25, .75, .75, 1., 1., 1.};
    for (double &k : periodic) k = origin + period * k;
    const int nu = inU ? 7 : 3, nv = inV ? 7 : 3;
    std::vector<Vec3> poles;
    std::vector<double> weights;
    const auto coordinate = [&](bool wraps, int i) {
        if (wraps) return shape[i];
        // With weights (1, 5/4, 3/2), the rational coordinate is still t.
        return rational && i == 1 ? .4 : .5 * i;
    };
    for (int i = 0; i < nu; ++i) for (int j = 0; j < nv; ++j) {
        const double z = (inU ? relief[i] : 0.) + (inV ? relief[j] : 0.);
        poles.emplace_back(coordinate(inU, i), coordinate(inV, j),
            z + ((inU && i == nu - 1) || (inV && j == nv - 1) ? endpointJump : 0.));
        if (rational) weights.push_back(1. + .25 * (inU ? j : i));
    }
    return std::make_shared<BSplineSurface>(2, 2, inU ? periodic : native, inV ? periodic : native,
        nu, nv, poles, weights, inU, inV);
}

BSplineSurface periodicSeamImage(Interval u, Interval v, std::optional<double> seamU,
                                std::optional<double> seamV, double period, double error = 0.) {
    const auto knots = [](Interval range) {
        return std::vector<double>{range.lo, range.lo, range.lo, range.lo,
                                   range.hi, range.hi, range.hi, range.hi};
    };
    const auto coordinate = [&](Interval range, std::optional<double> seam, int i) {
        if (!seam) return std::pair<double, double>{range.lo + range.length() * i / 3., 0.};
        const double t = (range.lo - *seam) / period, d = range.length() / period;
        return std::pair<double, double>{t + d * i / 3.,
            (t * t + 2. * t * d * i / 3. + d * d * i * (i - 1) / 6.) / 8.};
    };
    std::vector<Vec3> poles;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
        const auto [x, dz] = coordinate(u, seamU, i);
        const auto [y, ez] = coordinate(v, seamV, j);
        poles.emplace_back(x, y, dz + ez + error);
    }
    return {3, 3, knots(u), knots(v), 4, 4, poles};
}

detail::SurfaceMappingBoundResult periodicSourceBound(const Surface &source, const Surface &image, Interval u, Interval v,
                                                       bool splineTarget = false) {
    const SurfaceWrapOptions options;
    if (splineTarget) {
        const std::vector<double> k{-1., -1., 1., 1.};
        const BSplineSurface plane(1, 1, k, k, 2, 2, {{-1.,-1.,0.}, {-1.,1.,0.}, {1.,-1.,0.}, {1.,1.,0.}});
        return detail::planarMappingResidualBound(source, plane, options, 1., 1., image, u, v, periodicSourceBudget);
    }
    return detail::planarMappingResidualBound(source, Plane{Frame3()}, options, 1., 1., image, u, v, periodicSourceBudget);
}

void checkPeriodicSourceBound(const Surface &source, const Surface &image, Interval u, Interval v,
                              bool splineTarget = false) {
    const auto proof = periodicSourceBound(source, image, u, v, splineTarget);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified);
    FK_CHECK(proof.upperBound <= periodicSourceBudget);
    for (double a : {u.lo, .5 * u.lo + .5 * u.hi, u.hi})
        for (double b : {v.lo, .5 * v.lo + .5 * v.hi, v.hi})
            FK_CHECK(distance(source.point(a, b), image.point(a, b)) <= periodicSourceBudget);
}
}

FK_TEST(MappingGlobalSingleFacePeriodicSourceNativeClosedEndpoints) {
    const auto source = periodicSource(true, false, 2., 1.);
    const Interval v{.25, .5};
    for (const auto &u : {Interval{2., 2.125}, Interval{2.875, 3.}}) {
        const double seam = u.lo == 2. ? 2. : 3.;
        checkPeriodicSourceBound(*source, periodicSeamImage(u, v, seam, {}, 1.), u, v);
    }
}

FK_TEST(MappingGlobalSingleFacePeriodicSourcePositiveAndNegativeTiles) {
    const auto source = periodicSource(true, false, 2., 1.);
    const Interval v{.25, .5};
    for (double seam : {-4., 2., 3., 7.}) {
        const Interval u{seam - .125, seam + .125};
        checkPeriodicSourceBound(*source, periodicSeamImage(u, v, seam, {}, 1.), u, v);
    }
}

FK_TEST(MappingGlobalSingleFacePeriodicSourceVOnSplineSupport) {
    const auto source = periodicSource(false, true, 2., 1.);
    const Interval u{.25, .5}, v{2.875, 3.125};
    checkPeriodicSourceBound(*source, periodicSeamImage(u, v, {}, 3., 1.), u, v, true);
}

FK_TEST(MappingGlobalSingleFacePeriodicSourceTwoAxesAtDifferentTiles) {
    const auto source = periodicSource(true, true, 2., 1.);
    const Interval u{-.125, .125}, v{5.875, 6.125};
    checkPeriodicSourceBound(*source, periodicSeamImage(u, v, 0., 6., 1.), u, v);
}

FK_TEST(MappingGlobalSingleFacePeriodicSourceRationalWeights) {
    for (bool inU : {true, false}) {
        const auto source = periodicSource(inU, !inU, 2., 1., true);
        FK_CHECK(source->isRational());
        const Interval across{2.875, 3.125}, within{.25, .5};
        const auto u = inU ? across : within, v = inU ? within : across;
        const auto seam = std::optional<double>(3.);
        checkPeriodicSourceBound(*source, periodicSeamImage(u, v, inU ? seam : std::nullopt,
            inU ? std::nullopt : seam, 1.), u, v, true);
    }
}

FK_TEST(MappingGlobalSingleFacePeriodicSourceNonDyadicPhase) {
    constexpr double start = .2, nominal = .7;
    const auto source = periodicSource(true, false, start, nominal);
    const double period = source->uDomain().length();
    const Interval v{.25, .5};
    for (double seam : {start - 4. * period, start + 5. * period}) {
        const Interval u{seam - .1 * period, seam + .1 * period};
        checkPeriodicSourceBound(*source, periodicSeamImage(u, v, seam, {}, period), u, v);
    }
}

FK_TEST(MappingGlobalSingleFacePeriodicSourceDiscontinuousSeamFails) {
    const auto source = periodicSource(true, false, 2., 1., false, .001);
    const Interval u{2.875, 3.125}, v{.25, .5};
    const auto image = periodicSeamImage(u, v, 3., {}, 1.);
    FK_CHECK(distance(image.point(3., .375), source->point(3., .375)) > periodicSourceBudget);
    FK_CHECK(periodicSourceBound(*source, image, u, v).status == detail::SurfaceMappingBoundStatus::Failed);
}

FK_TEST(MappingGlobalSingleFaceCoincidentPeriodicSeamsWithDifferentKnotGrids) {
    const auto spline = [](const std::vector<double> &u, const std::vector<double> &v, double jump = 0.) {
        const auto linearKnots = [](const std::vector<double> &poles) {
            std::vector<double> knots{poles.front()};
            knots.insert(knots.end(), poles.begin(), poles.end());
            knots.push_back(poles.back());
            return knots;
        };
        std::vector<Vec3> poles;
        for (double a : u) for (double b : v)
            poles.emplace_back(a - u.front(), b - v.front(),
                (a == u.back() ? jump : 0.) + (b - v.front()) / 8.);
        return BSplineSurface(1, 1, linearKnots(u), linearKnots(v), int(u.size()), int(v.size()),
                            poles, {}, true, true);
    };
    const auto source = spline({2., 2.75, 3.}, {-.5, -.125, .25});
    const auto image = spline({2., 2.625, 3.}, {-.5, .125, .25});
    const auto wrong = spline({2., 2.625, 3.}, {-.5, .125, .25}, .001);
    const Interval v{.875, 1.125};
    FK_CHECK(distance(source.point(3., 1.), source.point(std::nextafter(3., 4.), 1.)) > .5);
    FK_CHECK(distance(source.point(3., 1. - 1. / 64.), source.point(3., 1.)) > .5);
    for (Interval u : {Interval{2.875, 3.125}, Interval{3., 3.125}, Interval{6.875, 7.125}}) {
        checkPeriodicSourceBound(source, image, u, v, true);
        FK_CHECK(periodicSourceBound(source, wrong, u, v, true).status == detail::SurfaceMappingBoundStatus::Failed);
    }
    checkPeriodicSourceBound(source, image, {6.5, 6.875}, {-.25, 0.});
}

FK_TEST(MappingGlobalSingleFaceCoincidentPeriodicSeamsWithRoundedPeriod) {
    const auto source = periodicSource(true, false, .2, .7, true, .001);
    const auto image = periodicSource(true, false, .2, .7, true, .001);
    const Interval v{.25, .5};
    const double end = source->uDomain().hi, period = source->uPeriod();
    for (double seam : {end - 5. * period, end, end + 4. * period}) {
        const double width = period / 16.;
        const auto left = source->point(seam - width, .375);
        const auto right = source->point(seam + width, .375);
        FK_CHECK(distance(left, right) > periodicSourceBudget);
        checkPeriodicSourceBound(*source, *image, {seam - width, seam + width}, v);
    }
}

FK_TEST(MappingGlobalSingleFacePeriodicSeamsWithDifferentNativeDomainsFail) {
    const auto source = periodicSource(true, false, 2., 1., false, .001);
    const auto image = periodicSource(true, false, 3., 1., false, .001);
    const Interval u{3., 3.125}, v{.25, .5};
    FK_CHECK(distance(source->point(3., .375), image->point(3., .375)) > periodicSourceBudget);
    FK_CHECK(distance(source->point(3.125, .375), image->point(3.125, .375)) <= periodicSourceBudget);
    FK_CHECK(periodicSourceBound(*source, *image, u, v).status == detail::SurfaceMappingBoundStatus::Failed);
}

FK_TEST(MappingGlobalSingleFacePeriodicSourceRejectsWrongImageOnShiftedTile) {
    const auto source = periodicSource(false, true, 2., 1.);
    const Interval u{.25, .5}, v{-.125, .125};
    const auto image = periodicSeamImage(u, v, {}, 0., 1., .001);
    FK_CHECK(periodicSourceBound(*source, image, u, v).status == detail::SurfaceMappingBoundStatus::Failed);
}

FK_TEST(MappingGlobalSingleFacePeriodicSourceRejectsUnresolvablePeriodIndex) {
    const auto source = periodicSource(true, false, 2., 1.);
    const Interval u{0x1p53, 0x1p53 + 2.}, v{.25, .5};
    const auto image = periodicSeamImage(u, v, {}, {}, 1.);
    FK_CHECK(periodicSourceBound(*source, image, u, v).status == detail::SurfaceMappingBoundStatus::Failed);
}

FK_TEST(MappingGlobalSingleFacePeriodicSourceRejectsTooManyTurns) {
    const auto source = periodicSource(true, false, 2., 1.);
    const Interval u{-150., 150.}, v{.25, .5};
    const auto image = periodicSeamImage(u, v, {}, {}, 1.);
    FK_CHECK(periodicSourceBound(*source, image, u, v).status == detail::SurfaceMappingBoundStatus::Failed);
}

FK_TEST(MappingGlobalPeriodicIdentityAcrossHundredsOfTurns) {
    constexpr Interval u{-180., 180.}, v{.25, .5};
    for (bool rational : {false, true}) {
        const auto source = periodicSource(true, false, .25, 1., rational, .001);
        const auto same = periodicSource(true, false, .25, 1., rational, .001);
        const auto wrong = periodicSource(true, false, .25, 1., rational, .002);
        const auto result = periodicSourceBound(*source, *same, u, v);
        FK_CHECK(result.status == detail::SurfaceMappingBoundStatus::Certified && result.upperBound == 0.);
        FK_CHECK(periodicSourceBound(*source, *wrong, u, v).status == detail::SurfaceMappingBoundStatus::Failed);

        SurfaceWrapOptions shifted;
        shifted.shift = {.01, 0.};
        FK_CHECK(detail::planarMappingResidualBound(*source, Plane{Frame3()}, shifted, 1., 1., *same,
            u, v, periodicSourceBudget).status == detail::SurfaceMappingBoundStatus::Failed);
        const Interval unresolved{0x1p53, 0x1p53 + 2.};
        FK_CHECK(periodicSourceBound(*source, *same, unresolved, v).status ==
            detail::SurfaceMappingBoundStatus::Failed);
    }
}

FK_TEST(MappingGlobalSingleFacePeriodicSourcePublicWrapAcrossNonDyadicSeam) {
    constexpr double start = .2;
    const auto carrier = periodicSource(true, false, start, .7, true);
    const double period = carrier->uPeriod();
    const double seam = start - 2. * period;
    const Interval u{seam - period / 32., seam + period / 32.}, v{.25, .375};
    const auto chart = periodicSeamImage(u, v, seam, {}, period);
    const auto original = rectangularSplinePatch(carrier, &chart);
    const auto sheet = readBodyBinary(writeBodyBinary(original));
    const auto before = writeBodyBinary(sheet);
    const auto &restored = *sheet.face(sheet.faces().front()).surface;
    FK_CHECK(restored.isUPeriodic() && restored.uPeriod() == period);
    constexpr double radius = 48.;
    const CylindricalSurface target(Frame3(), radius);
    SurfaceWrapOptions options;
    options.anchor = {kTwoPi, .125};
    options.normalOffset = .002;
    double deviation = -1.;
    BodyHistory history;
    const auto mapped = wrapBodyOnSurface(sheet, target, options, &history, &deviation);
    FK_CHECK(mapped.isSheet() && checkBody(mapped, {true, true}).empty());
    FK_CHECK(deviation >= 0. && deviation <= options.tolerance);
    FK_CHECK(history.operandCount() == 1 && writeBodyBinary(sheet) == before);
    const auto &fit = *mapped.face(mapped.faces().front()).surface;
    const auto proof = detail::planarMappingResidualBound(restored, target, options, radius, 1.,
        fit, u, v, periodicSourceBudget);
    FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified);
    for (double t : {-1. / 64., 0., 1. / 64.}) {
        const double a = options.anchor.x() + t / radius;
        const double r = radius + options.normalOffset + t * t / 8.;
        const Vec3 expected(r * std::cos(a), r * std::sin(a), options.anchor.y() + .3125);
        FK_CHECK(distance(fit.point(seam + t * period, .3125), expected) <= periodicSourceBudget);
    }
}

namespace {
BSplineSurface unclampedPeriodicSource() {
    const std::vector<double> x{-.5, .5, 1.5, -1.5, -.5, .5};
    const std::vector<double> z{0., 0., .25, .25, 0., 0.};
    std::vector<Vec3> poles;
    for (std::size_t i = 0; i < x.size(); ++i)
        for (double y : {0., 1.}) poles.emplace_back(x[i], y, z[i]);
    return {2, 1, {-2., -1., 0., 1., 2., 3., 4., 5., 6.}, {0., 0., 1., 1.},
            6, 2, poles, {}, true, false};
}
}

FK_TEST(MappingGlobalSingleFacePeriodicSourceUnclampedCyclicControlNet) {
    const auto source = unclampedPeriodicSource();
    const Interval v{.25, .5};
    for (double seam : {-8., 0., 4., 12.}) {
        const Interval u{seam - .125, seam + .125};
        checkPeriodicSourceBound(source, periodicSeamImage(u, v, seam, {}, 1.), u, v);
    }
}

FK_TEST(MappingGlobalSingleFacePeriodicSourceShiftedInteriorKnot) {
    const auto source = unclampedPeriodicSource();
    const Interval u{4.875, 5.125}, v{.25, .5};
    // To the left of 5, t=U-4 gives X=t and Z=t²/8.
    // On the right, t=U-5 gives X=1+t-2t² and Z=1/8+t/4-t²/8.
    const std::array<Vec2, 3> left{{{.875, .875 * .875 / 8.}, {.9375, .875 / 8.}, {1., .125}}};
    const std::array<Vec2, 3> right{{{1., .125}, {1.0625, .140625}, {1.09375, .154296875}}};
    std::vector<Vec3> poles;
    const auto append = [&](const std::array<Vec2, 3> &q, int first) {
        const std::array<Vec2, 4> cubic{q[0], (q[0] + 2. * q[1]) / 3., (2. * q[1] + q[2]) / 3., q[2]};
        for (int i = first; i < 4; ++i) for (int j = 0; j < 4; ++j)
            poles.emplace_back(cubic[i].x(), v.lo + v.length() * j / 3., cubic[i].y());
    };
    append(left, 0);
    append(right, 1);
    const BSplineSurface image(3, 3,
        {u.lo,u.lo,u.lo,u.lo,5.,5.,5.,u.hi,u.hi,u.hi,u.hi},
        {v.lo,v.lo,v.lo,v.lo,v.hi,v.hi,v.hi,v.hi}, 7, 4, poles);
    checkPeriodicSourceBound(source, image, u, v);
}

FK_TEST(MappingGlobalSingleFacePeriodicSourceInstancedAndReflected) {
    const auto base = periodicSource(true, false, 2., 1., true);
    const auto placement = Transform3::translation(Vec3(.125, .0625, -.25))
        * Transform3::rotation({}, Vec3(1., 2., 3.), .3)
        * Transform3::scaling({}, 1.25) * Transform3::reflection({}, Vec3(0., 1., 0.));
    const BSplineSurface source(base, placement);
    const Interval u{6.875, 7.125}, v{.25, .5};
    const auto chart = periodicSeamImage(u, v, 7., {}, 1.);
    std::vector<Vec3> poles;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
        poles.push_back(placement.applyToPoint(chart.pole(i, j)));
    const BSplineSurface image(3, 3, chart.uKnots(), chart.vKnots(), 4, 4, poles);
    checkPeriodicSourceBound(source, image, u, v);
}

FK_TEST(MappingGlobalSingleFacePeriodicSourceBoundCanBeCancelled) {
    const auto source = periodicSource(true, true, 2., 1.);
    const Interval u{2.875, 3.125}, v{-.125, .125};
    const auto image = periodicSeamImage(u, v, 3., 0., 1.);
    const auto cancelled = std::make_shared<std::atomic<bool>>(true);
    bool observed = false;
    try {
        const CancellationScope scope(cancelled);
        (void)periodicSourceBound(*source, image, u, v);
    } catch (const OperationCancelled &) {
        observed = true;
    }
    FK_CHECK(observed);
    checkPeriodicSourceBound(*source, image, u, v);
}

FK_TEST(MappingGlobalSingleFacePeriodicSourceKeepsNativeEndpointAtOneSidedQuery) {
    const auto source = periodicSource(true, false, 2., 1., false, .001);
    const Interval u{3., 3.125}, v{.25, .5};
    const auto image = periodicSeamImage(u, v, 3., {}, 1.);
    FK_CHECK(distance(source->point(std::nextafter(3., 4.), .375),
                      image.point(std::nextafter(3., 4.), .375)) <= periodicSourceBudget);
    FK_CHECK(distance(source->point(3., .375), image.point(3., .375)) > periodicSourceBudget);
    FK_CHECK(periodicSourceBound(*source, image, u, v).status == detail::SurfaceMappingBoundStatus::Failed);
}

FK_TEST(MappingGlobalSingleFacePeriodicSourceGenuinelyRationalProjection) {
    const auto base = periodicSource(true, false, 2., 1., true);
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (int i = 0; i < base->uPoleCount(); ++i) for (int j = 0; j < base->vPoleCount(); ++j) {
        const auto p = base->pole(i, j);
        poles.emplace_back(p.x(), .5 * j, p.z());
        weights.push_back(base->weight(i, j));
    }
    const BSplineSurface source(2, 2, base->uKnots(), base->vKnots(),
        base->uPoleCount(), base->vPoleCount(), poles, weights, true, false);
    const Interval u{2.875, 3.125}, v{.25, .265625};
    const auto chart = periodicSeamImage(u, v, 3., {}, 1.);
    // The transverse coordinate is v/2+3/2-3/(2+v). Expand the
    // last term as a cubic geometric series around v.lo.
    const double d = 2. + v.lo, q = -v.length() / d, amplitude = -3. / d;
    const double a = .5 * v.lo + 1.5 + amplitude;
    const double b = .5 * v.length() + amplitude * q;
    const double c = amplitude * q * q, e = c * q;
    poles.clear();
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
        const double y = a + b * j / 3. + c * j * (j - 1) / 6. + (j == 3 ? e : 0.);
        poles.emplace_back(chart.pole(i, j).x(), y, chart.pole(i, j).z());
    }
    const BSplineSurface image(3, 3, chart.uKnots(), chart.vKnots(), 4, 4, poles);
    FK_CHECK(std::abs(source.point(3., v.lo).y() - v.lo) > .01);
    checkPeriodicSourceBound(source, image, u, v, true);
}

FK_TEST(MappingGlobalPlaneToPlaneWithHighDegreeImages) {
    const Plane plane(Frame3{});
    SurfaceWrapOptions options;
    options.normalOffset = .0625;
    const auto prove = [&](const Surface &image) {
        return detail::planarMappingResidualBound(plane, plane, options, 1., 1., image,
            {0., 1.}, {0., 1.}, 2e-8);
    };
    using Status = detail::SurfaceMappingBoundStatus;
    for (int degree : {6, 7, 8, 9, 10}) for (bool rational : {false, true}) {
        const int count = degree + 1;
        std::vector<double> knots(count, 0.);
        knots.insert(knots.end(), count, 1.);
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i < count; ++i) for (int j = 0; j < count; ++j) {
            // Homogeneous Bernstein coefficients of v*(1+v/2).
            const double v = double(j) / degree;
            const double weight = rational ? 1. + v / 2. : 1.;
            const double numerator = v + (rational ? j * (j - 1) / (2. * degree * (degree - 1)) : 0.);
            poles.emplace_back(double(i) / degree, numerator / weight, options.normalOffset);
            if (rational) weights.push_back(weight);
        }
        const BSplineSurface valid(degree, degree, knots, knots, count, count, poles, weights);
        FK_CHECK(distance(valid.point(.375, .625), Vec3(.375, .625, .0625)) < 1e-15);
        const auto bound = prove(valid);
        if (degree == 10) {
            FK_CHECK(bound.status == Status::Unsupported);
            continue;
        }
        FK_CHECK(bound.status == Status::Certified && bound.upperBound <= 2e-8);
        poles[(count / 2) * (count + 1)][2] += .0001;
        const BSplineSurface wrong(degree, degree, knots, knots, count, count, poles, weights);
        FK_CHECK(distance(valid.point(.5, .5), wrong.point(.5, .5)) > 2e-8);
        FK_CHECK(prove(wrong).status == Status::Failed);
    }
}

FK_TEST(MappingGlobalPeriodicIdentityWithBinaryWeightScale) {
    constexpr Interval u{-180., 180.}, v{.25, .5};
    const auto source = periodicSource(true, false, .25, 1., true, .001);
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (int i = 0; i < source->uPoleCount(); ++i) for (int j = 0; j < source->vPoleCount(); ++j) {
        poles.push_back(source->pole(i, j));
        weights.push_back(std::scalbn(source->weight(i, j), -12));
    }
    const auto image = [&](const std::vector<double> &w) {
        return BSplineSurface(source->uDegree(), source->vDegree(), source->uKnots(), source->vKnots(),
                              source->uPoleCount(), source->vPoleCount(), poles, w, true, false);
    };
    const auto same = image(weights);
    for (bool reversed : {false, true}) {
        const auto proof = reversed ? periodicSourceBound(same, *source, u, v)
                                    : periodicSourceBound(*source, same, u, v);
        FK_CHECK(proof.status == detail::SurfaceMappingBoundStatus::Certified && proof.upperBound == 0.);
    }
    weights.back() *= 1.125;
    FK_CHECK(periodicSourceBound(*source, image(weights), u, v).status == detail::SurfaceMappingBoundStatus::Failed);
}

FK_TEST(MappingGlobalPeriodicIdentityInTranslatedCartesianFrames) {
    constexpr Interval u{-180., 180.}, v{.25, .5};
    const auto source = periodicSource(true, false, .25, 1., true, .001);
    const auto same = periodicSource(true, false, .25, 1., true, .001);
    const Vec3 origin(.125, -.25, 1.);
    using Status = detail::SurfaceMappingBoundStatus;
    for (const auto &frame : {Frame3(origin, {0.,0.,1.}, {1.,0.,0.}),
                              Frame3(origin, {-1.,0.,0.}, {0.,1.,0.})}) {
        SurfaceWrapOptions options;
        options.sourcePlane = frame;
        const auto proof = [&](const Plane &plane, Interval window) {
            return detail::planarMappingResidualBound(*source, plane, options, 1., 1., *same,
                window, v, 2e-8);
        };
        const auto valid = proof(Plane(frame), u);
        FK_CHECK(valid.status == Status::Certified && valid.upperBound == 0.);
        const Frame3 displaced(origin + Vec3(.001, 0., .001), frame.zDir(), frame.xDir());
        FK_CHECK(proof(Plane(displaced), u).status != Status::Certified);
        FK_CHECK(proof(Plane(frame), {0x1p53, 0x1p53 + 2.}).status == Status::Failed);
    }
}

#include "fk_test.h"
#include "fk_body_io.h"
#include "fk_body_check.h"
#include "fk_bspline_surface.h"
#include "fk_classify.h"
#include "fk_mass.h"
#include "fk_offset.h"
#include "fk_open_offset.h"
#include "fk_surface_mapping_bounds.h"
#include "fk_profile.h"
#include "fk_primitives.h"
#include "fk_revolve.h"
#include "fk_thicken.h"
#include "fk_transform.h"
#include "fk_offset_support.h"
#include "fk_exchange.h"
#include "fk_tessellate.h"
#include <fstream>
#include <iterator>

using namespace ForgeCad::Kernel;
namespace {
Body groove() {
    ProfileLoop chain;
    const std::vector<Vec2> points{{25, 0}, {25, 5}, {23, 5}, {23, 10}, {24, 10}, {24, 20}};
    for (std::size_t i = 1; i < points.size(); ++i)
        chain.segments.push_back(
            {std::make_shared<Line<2>>(points[i - 1], points[i] - points[i - 1]), {0., distance(points[i - 1], points[i])}});
    return makeSheetRevolution(Frame3{}, {chain}, kTwoPi);
}
Body perforatedTray(double excursion = 0., int openingDegree = 3) {
    // Il fondo bicubico resta coincidente con i lati sul perimetro.
    // Il rilievo asimmetrico rende non planari i tre contorni interni.
    const auto box = makeBox(Frame3{}, 30., 30., 12.);
    const std::vector<double> knots{0., 0., 0., 0., 30., 30., 30., 30.};
    std::vector<Vec3> poles;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            poles.emplace_back(10. * i, 10. * j, (i == 1 && j == 2) ? .4 : 0.);
    const auto floor = std::make_shared<BSplineSurface>(3, 3, knots, knots, 4, 4, poles);
    std::vector<Vec3> points;
    for (auto vertex : box.vertices()) points.push_back(box.vertex(vertex).point);
    std::vector<Body::BuildEdge> edges;
    for (auto id : box.edges()) {
        const auto &edge = box.edge(id);
        edges.push_back({box.edgeStart(id).index, box.edgeEnd(id).index, edge.curve, edge.range, edge.tolerance});
    }
    std::vector<Body::BuildFace> faces;
    for (auto id : box.faces()) {
        const auto &face = box.face(id);
        const auto *plane = dynamic_cast<const Plane *>(face.surface.get());
        const double vertical = (face.sense ? 1. : -1.) * plane->frame().zDir().z();
        if (vertical > .5) continue;
        const bool bottom = vertical < -.5;
        auto &copy = faces.emplace_back(Body::BuildFace{bottom ? SurfacePtr(floor) : face.surface,
                                                       bottom ? false : face.sense, {}});
        for (auto loop : face.loops) {
            auto &contour = copy.loops.emplace_back();
            for (auto fid : box.loopFins(loop)) {
                const auto &fin = box.fin(fid);
                const auto &edge = box.edge(fin.edge);
                CurvePtr<2> uv = fin.pcurve;
                if (bottom) {
                    const auto a = edge.curve->point(edge.range.lo), b = edge.curve->point(edge.range.hi);
                    uv = std::make_shared<Line<2>>(Vec2{a.x(), a.y()}, Vec2{b.x() - a.x(), b.y() - a.y()});
                }
                contour.push_back({fin.edge.index, fin.sense, uv, 0.});
            }
        }
        if (!bottom) continue;
        for (double x : {excursion == 0. ? 5. : 2.4, 12., 19.}) {
            const std::vector<Vec2> corners{{x, 11.}, {x + 4., 11.}, {x + 4., 20.}, {x, 20.}};
            const int base = int(points.size());
            for (const auto &p : corners) points.push_back(floor->point(p.x(), p.y()));
            auto &hole = copy.loops.emplace_back();
            for (int i = 0; i < 4; ++i) {
                const int next = (i + 1) % 4;
                const auto a = corners[i], b = corners[next];
                const Interval range{0., distance(a, b)};
                CurvePtr<2> uv = std::make_shared<Line<2>>(a, b - a);
                if (x == 2.4 && i == 3) {
                    std::vector<double> uvKnots(openingDegree + 1, 0.);
                    uvKnots.insert(uvKnots.end(), openingDegree + 1, range.hi);
                    std::vector<Vec2> uvPoles;
                    for (int k = 0; k <= openingDegree; ++k)
                        uvPoles.push_back(a + (b - a) * (double(k) / openingDegree));
                    uvPoles[1][0] -= excursion / 6.;
                    uvPoles[openingDegree - 1][0] += excursion / 6.;
                    uv = std::make_shared<BSplineCurve<2>>(openingDegree, std::move(uvKnots), std::move(uvPoles));
                }
                const auto edge = fitCurve([&](double t) {
                    const auto p = uv->point(t);
                    return floor->point(p.x(), p.y());
                }, range, uv->breakpoints(range), 1e-10);
                hole.push_back({int(edges.size()), true, uv, 0.});
                edges.push_back({base + i, base + next, edge, range, 0.});
            }
        }
    }
    return Body::buildSheet(points, edges, faces);
}
void valid(const Body &body, bool solid) {
    FK_CHECK(body.isSheet() != solid);
    for (const auto &issue : checkBody(body))
        fktest::reportFailure(__FILE__, __LINE__, issue.message);
    if (solid)
        for (auto edge : body.edges())
            FK_CHECK(!body.isLaminar(edge));
}
void declared(const Body &body, const BodyHistory &history, int inputFaces) {
    for (auto f : body.faces()) {
        FK_CHECK(history.isDeclared(EntityKind::Face, f.index));
        FK_CHECK(!history.origins(EntityKind::Face, f.index).empty());
        for (const auto &link : history.origins(EntityKind::Face, f.index))
            FK_CHECK(link.operand == 0 && link.kind == EntityKind::Face && link.index >= 0 && link.index < inputFaces);
    }
}
} // namespace
FK_TEST(OpenOffsetGrooveExactCollapse) {
    const auto sheet = groove();
    const auto before = writeBodyBinary(sheet);
    auto offset = offsetFaces(sheet, sheet.faces(), 2.5, linearResolution(), true);
    valid(offset.body, false);
    FK_CHECK(offset.body.faces().size() == 3);
    declared(offset.body, offset.history, int(sheet.faces().size()));
    ThickenOptions options;
    options.thickness = 2.5;
    BodyHistory history;
    const auto solid = thickenSheet(sheet, {}, options, &history);
    valid(solid, true);
    FK_CHECK(solid.faces().size() == 10);
    declared(solid, history, int(sheet.faces().size()));
    FK_CHECK_NEAR(massProperties(solid).volume, kPi * 2920, 1e-6);
    FK_CHECK(writeBodyBinary(sheet) == before);
    options.thickness = 2.49;
    valid(thickenSheet(sheet, {}, options), true);
    options.thickness = 2.51;
    FK_CHECK_THROWS(thickenSheet(sheet, {}, options));
    options.thickness = 2.5;
    options.side = ThickenSide::Backward;
    const auto inward = thickenSheet(sheet, {}, options);
    valid(inward, true);
    FK_CHECK_NEAR(massProperties(inward).volume, kPi * 2595, 1e-6);
}
FK_TEST(OpenOffsetShowerHeadTwoPointFive) {
    std::ifstream file(FORGEKERNEL_TEST_DATA_DIR "/shower_head_sheet.body", std::ios::binary);
    if (!file)
        throw std::runtime_error("fixture Shower Head assente");
    const std::string data((std::istreambuf_iterator<char>(file)), {});
    const auto sheet = readBodyBinary(data);
    const auto before = writeBodyBinary(sheet);
    FK_CHECK(sheet.faces().size() == 13);
    valid(sheet, false);
    ThickenOptions options;
    options.thickness = 2.5;
    BodyHistory history;
    const auto solid = thickenSheet(sheet, {}, options, &history);
    valid(solid, true);
    FK_CHECK(solid.faces().size() == 26);
    declared(solid, history, 13);
    SolidClassifier classifier(solid, linearResolution());
    int checked = 0;
    for (auto f : sheet.faces()) {
        const auto &face = sheet.face(f);
        if (face.surface->type() != SurfaceType::BSpline)
            continue;
        const auto u = face.surface->uDomain(), v = face.surface->vDomain();
        const double a = (u.lo + u.hi) * .5, b = (v.lo + v.hi) * .5;
        const auto p = face.surface->point(a, b), n = (face.sense ? 1. : -1.) * face.surface->normal(a, b);
        FK_CHECK(classifier.classify(p + 1.25 * n) == PointLocation::Inside);
        FK_CHECK(classifier.classify(p - 1.25 * n) == PointLocation::Outside);
        FK_CHECK(classifier.classify(p + 3.75 * n) == PointLocation::Outside);
        ++checked;
    }
    FK_CHECK(checked == 4);
    const auto offset = offsetFaces(sheet, sheet.faces(), 2.5, linearResolution(), true);
    valid(offset.body, false);
    FK_CHECK(offset.body.faces().size() == 11);
    declared(offset.body, offset.history, 13);
    int fitted = 0;
    for (auto f : offset.body.faces()) {
        const auto &target = offset.body.face(f);
        if (target.surface->type() != SurfaceType::BSpline)
            continue;
        const auto &origin = offset.history.origins(EntityKind::Face, f.index);
        FK_CHECK(origin.size() == 1);
        const auto &source = sheet.face(FaceId{origin.front().index});
        for (double u : {.2, .5, .8})
            for (double v : {.1, .4, .7}) {
                const auto expected = source.surface->point(u, v) + 2.5 * (source.sense ? 1. : -1.) * source.surface->normal(u, v);
                FK_CHECK(distance(target.surface->point(u, v), expected) < 2 * linearResolution());
            }
        ++fitted;
    }
    FK_CHECK(fitted == 4);
    FK_CHECK(writeBodyBinary(sheet) == before);
}

FK_TEST(OpenOffsetThickenCurvedFloorWithThreeSlots) {
    const auto sheet = perforatedTray();
    const auto before = writeBodyBinary(sheet);
    FK_CHECK(checkBody(sheet, {true, true}).empty());
    ThickenOptions options;
    options.thickness = 2.;
    options.side = ThickenSide::Backward;
    BodyHistory history;
    const auto solid = thickenSheet(sheet, {}, options, &history);
    valid(solid, true);
    FK_CHECK(solid.shells().size() == 1);
    FK_CHECK(checkBody(solid, {true, true}).empty());
    for (auto face : sheet.faces()) {
        FK_CHECK(history.descendants(EntityKind::Face, 0, face.index).size() == 2);
        for (std::size_t i = 1; i < sheet.face(face).loops.size(); ++i)
            for (auto fin : sheet.loopFins(sheet.face(face).loops[i]))
                FK_CHECK(history.generated(EntityKind::Face, EntityKind::Edge, 0, sheet.fin(fin).edge.index).size() == 1);
    }
    SolidClassifier classify(solid, linearResolution());
    for (double x : {7., 14., 21.})
        for (double z : {.2, 1., 1.8})
            FK_CHECK(classify.classify({x, 15., z}) == PointLocation::Outside);
    for (double x : {4., 10., 17., 26.})
        for (double z : {.2, 1., 1.8})
            FK_CHECK(classify.classify({x, 15., z}) == PointLocation::Inside);
    FK_CHECK(writeBodyBinary(sheet) == before);
}

FK_TEST(OpenOffsetContinuationPreservesSource) {
    // Patch razionale: la continuazione deve mantenere anche la derivata
    // della normale, non soltanto la posizione al bordo.
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) {
            poles.emplace_back(i, j, .08 * i * i + .04 * j * j + .03 * i * j);
            weights.push_back(1. + .04 * i + .02 * j);
        }
    const BSplineSurface source(3, 3, {0, 0, 0, 0, 1, 1, 1, 1}, {0, 0, 0, 0, 1, 1, 1, 1}, 4, 4, poles, weights);
    const auto continued = detail::continueOffsetSupport(source, {-.05, 1.05}, {-.05, 1.05});
    for (double u : {0., .13, .51, .86, 1.})
        for (double v : {0., .19, .47, .91, 1.}) {
            Vec3 a[9], b[9];
            source.evaluate(u, v, 2, a);
            continued.evaluate(u, v, 2, b);
            for (int k = 0; k <= 2; ++k)
                for (int l = 0; l + k <= 2; ++l)
                    FK_CHECK(distance(a[Surface::derivativeIndex(k, l, 2)], b[Surface::derivativeIndex(k, l, 2)]) < 1e-10);
        }
    for (bool fixedU : {false, true})
        for (double boundary : {0., 1.}) {
            const auto curve = fixedU ? continued.vIsoCurve(.41) : continued.uIsoCurve(.41);
            Vec3 left[3], right[3];
            curve.evaluateLeft(boundary, 2, left);
            curve.evaluate(boundary, 2, right);
            for (int k = 0; k <= 2; ++k)
                FK_CHECK(distance(left[k], right[k]) < 1e-9);
        }
}
FK_TEST(OpenOffsetShowerHeadInwardPreservesExterior) {
    std::ifstream file(FORGEKERNEL_TEST_DATA_DIR "/shower_head_sheet.body", std::ios::binary);
    if (!file)
        throw std::runtime_error("fixture Shower Head assente");
    const std::string data((std::istreambuf_iterator<char>(file)), {});
    const auto sheet = readBodyBinary(data);
    const auto before = writeBodyBinary(sheet);
    ThickenOptions options;
    options.thickness = 2.5;
    options.side = ThickenSide::Backward;
    BodyHistory history;
    const auto solid = thickenSheet(sheet, {}, options, &history);
    valid(solid, true);
    FK_CHECK(solid.faces().size() == 28);
    declared(solid, history, 13);
    for (auto source : sheet.faces()) {
        int exact = 0;
        for (auto target : solid.faces())
            if (solid.face(target).surface == sheet.face(source).surface) {
                FK_CHECK(solid.face(target).sense == sheet.face(source).sense);
                ++exact;
            }
        FK_CHECK(exact == 1);
    }
    SolidClassifier classifier(solid, linearResolution());
    for (auto f : sheet.faces()) {
        const auto &face = sheet.face(f);
        if (face.surface->type() != SurfaceType::BSpline)
            continue;
        const auto p = face.surface->point(.5, .5), n = (face.sense ? 1. : -1.) * face.surface->normal(.5, .5);
        FK_CHECK(classifier.classify(p - 1.25 * n) == PointLocation::Inside);
        FK_CHECK(classifier.classify(p + 1.25 * n) == PointLocation::Outside);
        FK_CHECK(classifier.classify(p - 3.75 * n) == PointLocation::Outside);
    }
    TessellationOptions mesh;
    mesh.deflection = .1;
    FK_CHECK(tessellate(solid, mesh).failedFaces == 0);
    const auto offset = offsetFaces(sheet, sheet.faces(), -2.5, linearResolution(), true);
    valid(offset.body, false);
    FK_CHECK(offset.body.faces().size() == 13);
    declared(offset.body, offset.history, 13);
    int fitted = 0;
    for (auto f : offset.body.faces()) {
        const auto &target = offset.body.face(f);
        if (target.surface->type() != SurfaceType::BSpline)
            continue;
        const auto &origin = offset.history.origins(EntityKind::Face, f.index);
        FK_CHECK(origin.size() == 1);
        const auto &source = sheet.face(FaceId{origin.front().index});
        for (double u : {.2, .5, .8})
            for (double v : {.1, .4, .7}) {
                const auto expected = source.surface->point(u, v) - 2.5 * (source.sense ? 1. : -1.) * source.surface->normal(u, v);
                FK_CHECK(distance(target.surface->point(u, v), expected) < 2 * linearResolution());
            }
        ++fitted;
    }
    FK_CHECK(fitted == 4);
    FK_CHECK(writeBodyBinary(sheet) == before);
}

FK_TEST(OpenOffsetRejectsOnlyRetainedFold) {
    // S(u,v)=(u,v,u²/2): raggio di curvatura unitario a u=0 e
    // maggiore di due a u>=1. Il tratto u<1 puo' essere eliminato dal trim.
    std::vector<Vec3> poles;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 2; ++j)
            poles.emplace_back(.75 * i, j, i == 2 ? 1.125 : 0.);
    const auto surface =
        std::make_shared<BSplineSurface>(2, 1, std::vector<double>{0, 0, 0, 1.5, 1.5, 1.5}, std::vector<double>{0, 0, 1, 1}, 3, 2, poles);
    const auto validate = [&](double lo) {
        detail::RawModel model;
        for (Vec2 uv : {Vec2(lo, 0), Vec2(1.5, 0), Vec2(1.5, 1), Vec2(lo, 1)})
            model.points.push_back(surface->point(uv.x(), uv.y()));
        model.edges = {{0, 1, surface->vIso(0), true, {lo, 1.5}},
                       {1, 2, surface->uIso(1.5), true, {0, 1}},
                       {3, 2, surface->vIso(1), true, {lo, 1.5}},
                       {0, 3, surface->uIso(lo), true, {0, 1}}};
        detail::RawFace face;
        face.surface = surface;
        face.loops = {{{0, true, std::make_shared<Line<2>>(Vec2(0, 0), Vec2(1, 0))},
                       {1, true, std::make_shared<Line<2>>(Vec2(1.5, 0), Vec2(0, 1))},
                       {2, false, std::make_shared<Line<2>>(Vec2(0, 1), Vec2(1, 0))},
                       {3, false, std::make_shared<Line<2>>(Vec2(lo, 0), Vec2(0, 1))}}};
        detail::requireRegularOffsetTrim(model, face, 2., {0, 1.5}, {0, 1}, linearResolution());
    };
    FK_CHECK_THROWS(validate(0.));
    validate(1.);
}

FK_TEST(OpenOffsetTrimExcursion) {
    ThickenOptions options;
    options.thickness = 2.;
    options.side = ThickenSide::Backward;
    const auto contained = perforatedTray(4.);
    FK_CHECK(checkBody(contained, {true, true}).empty());
    valid(thickenSheet(contained, {}, options), true);

    // Gli estremi e il punto medio UV restano identici. Aumentando
    // l'escursione cubica, il foro attraversa il bordo rifilato del fondo.
    const auto crossing = perforatedTray(8.);
    FK_CHECK(checkBody(crossing, {true, true}).empty());
    bool rejectedAtTrim = false;
    try {
        (void)thickenSheet(crossing, {}, options);
    } catch (const std::domain_error &error) {
        rejectedAtTrim = std::string(error.what()) == "spessore: il foro incontra il bordo del supporto rifilato";
    }
    FK_CHECK(rejectedAtTrim);
}

FK_TEST(OpenOffsetThickenMirroredFloorWithSexticOpening) {
    const double reflection[3][3]{{-1., 0., 0.}, {0., 1., 0.}, {0., 0., 1.}};
    const auto placement = Transform3::fromParts(reflection, Vec3(.125, -.25, .5));
    const auto sheet = transformBody(perforatedTray(4., 6), placement);
    FK_CHECK(checkBody(sheet, {true, true}).empty());

    ThickenOptions options;
    options.thickness = 2.;
    options.side = ThickenSide::Backward;
    const auto solid = thickenSheet(sheet, {}, options);
    valid(solid, true);
    FK_CHECK(solid.shells().size() == 1);
    FK_CHECK(checkBody(solid, {true, true}).empty());
    int sexticFins = 0;
    for (FinId id : solid.fins()) {
        const auto *uv = dynamic_cast<const BSplineCurve<2> *>(solid.fin(id).pcurve.get());
        if (uv && uv->degree() == 6) ++sexticFins;
    }
    FK_CHECK(sexticFins == 2);

    const SolidClassifier classify(solid, linearResolution());
    for (double x : {4.4, 14., 21.})
        FK_CHECK(classify.classify(placement.applyToPoint({x, 15., 1.})) == PointLocation::Outside);
    for (double x : {8., 10., 17., 26.})
        FK_CHECK(classify.classify(placement.applyToPoint({x, 15., 1.})) == PointLocation::Inside);
}

FK_TEST(OpenOffsetOpeningSkinResidualBetweenSamples) {
    const auto skin = [](bool varyingU, double offset, double bump) {
        const std::vector<double> plain{0., 0., 0., 0., 3., 3., 3., 3.};
        const std::vector<double> local{0., 0., 0., 0., 1.08, 1.11, 1.14, 1.17, 1.20, 3., 3., 3., 3.};
        const auto &u = varyingU && bump != 0. ? local : plain;
        const auto &v = !varyingU && bump != 0. ? local : plain;
        const auto greville = [](const std::vector<double> &knots, std::size_t i) {
            return (knots[i + 1] + knots[i + 2] + knots[i + 3]) / 3.;
        };
        std::vector<Vec3> poles;
        for (std::size_t i = 0; i < u.size() - 4; ++i)
            for (std::size_t j = 0; j < v.size() - 4; ++j)
                poles.emplace_back(greville(u, i), greville(v, j), offset + ((varyingU ? i : j) == 4 ? bump : 0.));
        return BSplineSurface(3, 3, u, v, int(u.size()) - 4, int(v.size()) - 4, std::move(poles));
    };

    constexpr double budget = 1e-6;
    const auto verify = [&](const BSplineSurface &source, bool varyingU, const Curve<2> &uv,
                            Interval range, double hidden, double sampleBudget = 1e-13) {
        for (double offset : {-1., 1.}) {
            const auto validImage = skin(varyingU, offset, 2.5e-7);
            detail::requireOpeningOffset(source, validImage, uv, range, offset, budget);
            const auto badImage = skin(varyingU, offset, 3e-6);
            const auto gap = [&](double fraction) {
                const auto p = uv.point(range.lo + fraction * range.length());
                const auto expected = source.point(p.x(), p.y()) + offset * source.normal(p.x(), p.y());
                return distance(badImage.point(p.x(), p.y()), expected);
            };
            for (double t : {0., .25, .5, .75, 1.})
                FK_CHECK(gap(t) < sampleBudget);
            FK_CHECK(gap(hidden) > budget);

            bool rejected = false;
            try {
                detail::requireOpeningOffset(source, badImage, uv, range, offset, budget);
            } catch (const std::domain_error &error) {
                rejected = std::string(error.what()) ==
                    "spessore: corrispondenza del foro con la pelle a distanza non dimostrata";
            }
            FK_CHECK(rejected);
        }
    };
    const double reflection[3][3]{{-2., 0., 0.}, {0., 2., 0.}, {0., 0., 2.}};
    const Vec3 translation(.125, -.25, .5);
    const auto placement = Transform3::fromParts(reflection, translation);
    const auto instance = [&](const BSplineSurface &published) {
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i < published.uPoleCount(); ++i)
            for (int j = 0; j < published.vPoleCount(); ++j) {
                const Vec3 p = published.pole(i, j) - translation;
                poles.emplace_back(-.5 * p.x(), .5 * p.y(), .5 * p.z());
                weights.push_back(published.weight(i, j));
            }
        auto base = std::make_shared<BSplineSurface>(published.uDegree(), published.vDegree(),
            published.uKnots(), published.vKnots(), published.uPoleCount(), published.vPoleCount(),
            std::move(poles), std::move(weights));
        return BSplineSurface(std::move(base), placement);
    };
    const auto source = skin(true, 0., 0.);
    const Line<2> alongU({1., 1.}, {1., 0.}), alongV({1., 2.}, {0., -1.});
    verify(source, true, alongU, {0., 1.}, .14);
    verify(source, false, alongV, {0., 1.}, .86);
    const Line<2> oblique({2., 2.}, {-1., -1.});
    verify(source, true, oblique, {0., std::sqrt(2.)}, .86);
    const BSplineCurve<2> curved(3, {0., 0., 0., 0., 1., 1., 1., 1.},
                                 {{1., 1.}, {4. / 3., 1.}, {5. / 3., 4. / 3.}, {2., 2.}});
    verify(source, true, curved, {0., 1.}, .14);
    const BSplineCurve<2> rational(2, {0., 0., 0., 1., 1., 1.},
                                   {{1., 1.}, {1.5, 1.}, {2., 2.}}, {16., 12., 9.});
    verify(source, true, rational, {0., 1.}, .56 / 3.14);
    const std::vector<double> quarticKnots{0., 0., 0., 0., 0., 1., 1., 1., 1., 1.};
    const std::vector<Vec2> quarticPoles{{1., 1.}, {1.25, 1.}, {1.5, 1.}, {1.75, 1.}, {2., 2.}};
    const BSplineCurve<2> quartic(4, quarticKnots, quarticPoles);
    verify(source, true, quartic, {0., 1.}, .14);
    const BSplineCurve<2> quarticRational(4, quarticKnots, quarticPoles, {1., 1., 1., 1., 2.});
    verify(source, true, quarticRational, {0., 1.}, .14);
    const std::vector<double> quinticKnots{0., 0., 0., 0., 0., 0., 1., 1., 1., 1., 1., 1.};
    const std::vector<double> quinticWeights{1., 1., 1., 1., 1., 2.};
    const BSplineCurve<2> quintic(5, quinticKnots,
        {{1., 1.}, {1.2, 1.}, {1.4, 1.}, {1.6, 1.}, {1.8, 1.}, {2., 2.}});
    verify(source, true, quintic, {0., 1.}, .14);
    const auto placedSource = instance(source);
    FK_CHECK(placedSource.normal(1.14, 1.).z() > .99);
    FK_CHECK(placedSource.basis()->normal(1.14, 1.).z() < -.99);
    verify(placedSource, true, quintic, {0., 1.}, .14);

    // X=(u+2uv/3)/(1+(u+v)/3), with Y symmetric. Along u=v the
    // physical parameters agree with the image, despite the source weights.
    const std::vector<double> linearKnots{0., 0., 3., 3.};
    const BSplineSurface rationalSource(1, 1, linearKnots, linearKnots, 2, 2,
        {{0., 0., 0.}, {0., 1.5, 0.}, {1.5, 0., 0.}, {3., 3., 0.}}, {1., 2., 2., 3.});
    FK_CHECK(distance(rationalSource.point(1., 2.), Vec3(1., 2., 0.)) > .1);
    verify(rationalSource, true, oblique, {0., std::sqrt(2.)}, .86);
    const BSplineCurve<2> rationalDiagonal(4, quarticKnots,
        {{1., 1.}, {1.25, 1.25}, {1.5, 1.5}, {1.75, 1.75}, {2., 2.}}, {1., 1., 1., 1., 2.});
    verify(rationalSource, true, rationalDiagonal, {0., 1.}, .14);

    // Add a rational quadratic relief proportional to (u-v)^2. Its
    // value and gradient vanish on the diagonal, where the offset is exact.
    const std::vector<double> quadraticKnots{0., 0., 0., 3., 3., 3.};
    std::vector<Vec3> curvedPoles;
    std::vector<double> curvedWeights;
    for (int i = 0; i <= 2; ++i) for (int j = 0; j <= 2; ++j) {
        const double u = .5 * i, v = .5 * j;
        const double w = 1. + u + v;
        curvedPoles.emplace_back(3. * u * (1. + 2. * v) / w, 3. * v * (1. + 2. * u) / w,
                                 (double(i == 2) + double(j == 2) - 2. * u * v) / w);
        curvedWeights.push_back(w);
    }
    const BSplineSurface curvedSource(2, 2, quadraticKnots, quadraticKnots, 3, 3,
                                     std::move(curvedPoles), std::move(curvedWeights));
    FK_CHECK(curvedSource.point(1., 2.).z() > .05);
    const BSplineCurve<2> quadraticDiagonal(2, {0., 0., 0., 1., 1., 1.},
        {{1., 1.}, {1.5, 1.5}, {2., 2.}}, {16., 12., 9.});
    verify(curvedSource, true, quadraticDiagonal, {0., 1.}, .56 / 3.14);
    const BSplineCurve<2> cubicDiagonal(3, {0., 0., 0., 0., 1., 1., 1., 1.},
        {{1., 1.}, {4. / 3., 4. / 3.}, {5. / 3., 5. / 3.}, {2., 2.}}, {1., 1., 1., 2.});
    verify(curvedSource, true, cubicDiagonal, {0., 1.}, .14);

    // A true (2,1) support with extra u(u-v) in the X numerator.
    // This changes the surface coordinates away from the diagonal.
    std::vector<Vec3> mixedPoles;
    std::vector<double> mixedWeights;
    for (int i = 0; i <= 2; ++i) for (int j = 0; j <= 1; ++j) {
        const double u = .5 * i, v = double(j);
        const double w = 1. + u + v;
        const double x = 3. * u * (1. + 2. * v) + double(i == 2) - u * v;
        mixedPoles.emplace_back(x / w, 3. * v * (1. + 2. * u) / w, 0.);
        mixedWeights.push_back(w);
    }
    const BSplineSurface mixedSource(2, 1, quadraticKnots, linearKnots, 3, 2,
                                    std::move(mixedPoles), std::move(mixedWeights));
    FK_CHECK(distance(mixedSource.point(1., 2.), rationalSource.point(1., 2.)) > .05);
    verify(mixedSource, true, rationalDiagonal, {0., 1.}, .14);

    // Genuine bicubic relief H_z=(u-v)^2(0.5+uv) in normalized UV.
    const std::vector<double> cubicKnots{0., 0., 0., 0., 3., 3., 3., 3.};
    const auto bicubic = [&](double slope) {
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i <= 3; ++i) for (int j = 0; j <= 3; ++j) {
            const double u = i / 3., v = j / 3.;
            const double uu = i * (i - 1) / 6., vv = j * (j - 1) / 6.;
            const double w = 1. + u + v;
            const double relief = .5 * (uu + vv - 2. * u * v)
                                + double(i == 3) * v + u * double(j == 3) - 2. * uu * vv;
            poles.emplace_back(3. * u * (1. + 2. * v) / w, 3. * v * (1. + 2. * u) / w,
                               (relief + slope * (uu - vv)) / w);
            weights.push_back(w);
        }
        return BSplineSurface(3, 3, cubicKnots, cubicKnots, 4, 4, std::move(poles), std::move(weights));
    };
    const auto bicubicSource = bicubic(0.);
    FK_CHECK(bicubicSource.point(1., 2.).z() > .035);
    verify(bicubicSource, true, quadraticDiagonal, {0., 1.}, .56 / 3.14);
    verify(bicubicSource, true, cubicDiagonal, {0., 1.}, .14);
    verify(bicubicSource, true, rationalDiagonal, {0., 1.}, .14);
    const BSplineCurve<2> quinticDiagonal(5, quinticKnots,
        {{1., 1.}, {1.2, 1.2}, {1.4, 1.4}, {1.6, 1.6}, {1.8, 1.8}, {2., 2.}}, quinticWeights);
    verify(bicubicSource, true, quinticDiagonal, {0., 1.}, .14);
    const std::vector<double> sexticKnots{0., 0., 0., 0., 0., 0., 0., 1., 1., 1., 1., 1., 1., 1.};
    std::vector<Vec2> sexticPoles;
    for (int i = 0; i <= 6; ++i) {
        const double u = 1. + i / 6.;
        sexticPoles.emplace_back(u, u);
    }
    const BSplineCurve<2> sexticDiagonal(6, sexticKnots, std::move(sexticPoles), {1., 1., 1., 1., 1., 1., 2.});
    verify(bicubicSource, true, sexticDiagonal, {0., 1.}, .14);
    verify(instance(bicubicSource), true, sexticDiagonal, {0., 1.}, .14);

    const auto sloped = bicubic(2e-7);
    FK_CHECK(distance(sloped.normal(1.2, 1.2), sloped.normal(1.8, 1.8)) > 1e-9);
    verify(sloped, true, rationalDiagonal, {0., 1.}, .14, 4e-7);
}

FK_TEST(OpenOffsetOpeningTraceIgnoresAwayFromCurve) {
    const auto skin = [](double offset, double defect, bool curved) {
        const std::vector<double> knots{0., 0., 0., 0., 6., 6., 6., 6.};
        std::vector<Vec3> poles;
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
            // In UV the deviation vanishes on v=u or on v=1+(u-1)^2/3.
            const double onTrace = curved ? 1. + 2. * i * (i - 1) - 4. * i / 3. + 1. / 3. : 2. * i;
            poles.emplace_back(2. * i, 2. * j, offset + defect * (2. * j - onTrace));
        }
        return BSplineSurface(3, 3, knots, knots, 4, 4, std::move(poles));
    };

    constexpr double budget = 1e-6;
    const auto source = skin(0., 0., false);
    for (bool curved : {false, true}) {
        const CurvePtr<2> trace = curved
            ? CurvePtr<2>(std::make_shared<BSplineCurve<2>>(3, std::vector<double>{0., 0., 0., 0., 1., 1., 1., 1.},
                                                           std::vector<Vec2>{{1., 1.}, {2., 1.}, {3., 2.}, {4., 4.}}))
            : CurvePtr<2>(std::make_shared<Line<2>>(Vec2{1., 1.}, Vec2{1., 1.}));
        const double hi = curved ? 1. : 3. * std::sqrt(2.);
        const Interval range{.1 * hi, .9 * hi};
        const TrimmedCurve<2> trimmed(trace, range.lo, range.hi);
        const auto image = skin(1., .1, curved);
        FK_CHECK(distance(image.point(2., 3.), Vec3(2., 3., 1.)) > .09);
        detail::requireOpeningOffset(source, image, trimmed, range, 1., budget);
    }
    // An exact homogeneous parameter change of the parabolic trace.
    const BSplineCurve<2> rational(2, {0., 0., 0., 1., 1., 1.},
                                   {{1., 1.}, {2.5, 1.}, {4., 4.}}, {4., 2., 1.});
    const std::vector<double> quadraticKnots{0., 0., 0., 6., 6., 6.};
    std::vector<Vec3> quadraticPoles;
    for (double u : {0., 3., 6.}) for (double v : {0., 3., 6.})
        quadraticPoles.emplace_back(u, v, 0.);
    const BSplineSurface quadraticSource(2, 2, quadraticKnots, quadraticKnots, 3, 3, std::move(quadraticPoles));
    detail::requireOpeningOffset(quadraticSource, skin(1., .1, true), rational, {.1, .9}, 1., budget);
    // The same parabola with s=(t/(2-t))^2 gives a true rational quartic.
    const BSplineCurve<2> quartic(4, {0., 0., 0., 0., 0., 1., 1., 1., 1., 1.},
                                  {{1., 1.}, {1., 1.}, {1.5, 1.}, {2.5, 1.}, {4., 4.}}, {16., 8., 4., 2., 1.});
    detail::requireOpeningOffset(quadraticSource, skin(1., .1, true), quartic, {.1, .9}, 1., budget);
}

FK_TEST(OpenOffsetOpeningTraceAtSupportBoundary) {
    const std::vector<double> knots{2., 2., 2., 2., 5., 5., 5., 5.};
    const auto skin = [&](double z) {
        std::vector<Vec3> poles;
        for (double u : {2., 3., 4., 5.}) for (double v : {2., 3., 4., 5.})
            poles.emplace_back(u, v, z);
        return BSplineSurface(3, 3, knots, knots, 4, 4, std::move(poles));
    };
    const auto source = skin(0.), image = skin(1.);
    const std::vector<double> traceKnots{0., 0., 0., 1., 1., 1.};
    const std::vector<Vec2> tracePoles{{2., 3.}, {3., 4.}, {5., 5.}};
    const Interval range{0., 1.};
    constexpr double budget = 1e-6;
    for (const auto &weights : {std::vector<double>{}, std::vector<double>{1., 3., 2.}}) {
        const BSplineCurve<2> trace(2, traceKnots, tracePoles, weights);
        detail::requireOpeningOffset(source, image, trace, range, 1., budget);
        auto outsidePoles = tracePoles;
        outsidePoles.back()[0] += 1e-8;
        const BSplineCurve<2> outside(2, traceKnots, outsidePoles, weights);
        detail::requireOpeningOffset(source, image, outside, {.1, .9}, 1., budget);
        FK_CHECK_THROWS(detail::requireOpeningOffset(source, image, outside, range, 1., budget));
    }
}

FK_TEST(OpenOffsetLineTraceAtSupportBoundary) {
    const std::vector<double> knots{-1., -1., -1., -1., 1., 1., 1., 1.};
    const auto skin = [&](double z) {
        std::vector<Vec3> poles;
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
            poles.emplace_back(-1. + 2. * i / 3., -1. + 2. * j / 3., z);
        return BSplineSurface(3, 3, knots, knots, 4, 4, std::move(poles));
    };
    const auto source = skin(0.), image = skin(1.);
    constexpr double budget = 1e-6;
    const double start = 1. - normalized(Vec2(3., 4.)).y();
    for (double sign : {-1., 1.}) {
        const Line<2> trace({0., sign * start}, {3., sign * 4.});
        FK_CHECK(trace.point(1.).y() == sign);
        detail::requireOpeningOffset(source, image, trace, {0., 1.}, 1., budget);
        FK_CHECK_THROWS(detail::requireOpeningOffset(source, image, trace, {0., 1. + 1e-8}, 1., budget));

        // The rounded endpoint still lands on the support boundary.
        const Line<2> beyond({0., sign * std::nextafter(start, 1.)}, {3., sign * 4.});
        FK_CHECK(beyond.point(1.).y() == sign);
        FK_CHECK_THROWS(detail::requireOpeningOffset(source, image, beyond, {0., 1.}, 1., budget));
    }

    for (int axis : {0, 1}) for (double sign : {-1., 1.}) {
        Vec2 origin, direction;
        origin[axis] = .25 * sign;
        origin[1 - axis] = axis == 0 ? .5 : 1.;
        direction[axis] = sign;
        const Line<2> trace(origin, direction);
        const Interval range{-.25, .75};
        FK_CHECK(trace.point(range.hi)[axis] == sign);
        detail::requireOpeningOffset(source, image, trace, range, 1., budget);

        origin[axis] = sign * std::nextafter(.25, 0.);
        const Line<2> within(origin, direction);
        FK_CHECK(within.point(range.hi)[axis] == sign);
        detail::requireOpeningOffset(source, image, within, range, 1., budget);

        origin[axis] = sign * std::nextafter(.25, 1.);
        const Line<2> beyond(origin, direction);
        FK_CHECK(beyond.point(range.hi)[axis] == sign);
        FK_CHECK_THROWS(detail::requireOpeningOffset(source, image, beyond, range, 1., budget));
    }
}

FK_TEST(OpenOffsetOpeningTraceAcrossManyKnotSpans) {
    constexpr int spanCount = 300;
    std::vector<double> u{0., 0., 0.};
    for (int i = 0; i <= spanCount; ++i) u.push_back(i);
    u.insert(u.end(), 3, double(spanCount));
    const std::vector<double> v{0., 0., 0., 0., 300., 300., 300., 300.};
    std::vector<Vec3> poles;
    for (std::size_t i = 0; i < u.size() - 4; ++i)
        for (double y : {0., 100., 200., 300.})
            poles.emplace_back((u[i + 1] + u[i + 2] + u[i + 3]) / 3., y, 0.);
    const BSplineSurface source(3, 3, u, v, int(u.size()) - 4, 4, poles);
    for (auto &pole : poles) pole[2] = 1.;
    const BSplineSurface image(3, 3, u, v, int(u.size()) - 4, 4, std::move(poles));
    const Line<2> trace({.5, .5}, {1., 1.});
    detail::requireOpeningOffset(source, image, trace, {0., 299. * std::sqrt(2.)}, 1., 1e-6);
}

FK_TEST(OpenOffsetOpeningTraceWithTurningNormal) {
    const std::vector<double> knots{0., 0., 0., 0., 1., 1., 1., 1.};
    constexpr double halfAngleSlope = .02;
    // The native bicubic support is a rational circular cylinder arc.
    // A cubic Taylor polynomial approximates its exact offset on the trim.
    const auto skin = [&](double distance, bool rational, double defect = 0.) {
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i < 4; ++i) {
            const double u = i / 3., uu = i * (i - 1) / 6.;
            const double a2u2 = halfAngleSlope * halfAngleSlope * uu;
            const double weight = 1. + a2u2;
            for (int j = 0; j < 4; ++j) {
                if (rational) {
                    poles.emplace_back((1. - a2u2) / weight, 2. * halfAngleSlope * u / weight, j / 3.);
                    weights.push_back(weight);
                } else {
                    const double cube = i == 3 ? 1. : 0.;
                    poles.emplace_back((1. + distance) * (1. - 2. * a2u2) + defect,
                        (1. + distance) * (2. * halfAngleSlope * u - 2. * halfAngleSlope * halfAngleSlope * halfAngleSlope * cube),
                        j / 3.);
                }
            }
        }
        return BSplineSurface(3, 3, knots, knots, 4, 4, std::move(poles), std::move(weights));
    };
    const auto source = skin(0., true);
    const BSplineCurve<2> trace(4, {0., 0., 0., 0., 0., 1., 1., 1., 1., 1.},
        {{.05, .1}, {.25, .2}, {.5, .4}, {.7, .6}, {.95, .9}}, {1., 1., 1., 1., 2.});
    const Interval range{0., 1.};
    constexpr double budget = 1e-6;
    FK_CHECK(distance(source.normal(.05, .1), source.normal(.95, .9)) > .035);
    for (double offset : {-.5, .5}) {
        const auto valid = skin(offset, false);
        const auto bad = skin(offset, false, 3e-6);
        for (int i = 0; i <= 100; ++i) {
            const auto uv = trace.point(i / 100.);
            const auto expected = source.point(uv.x(), uv.y()) + offset * source.normal(uv.x(), uv.y());
            FK_CHECK(distance(valid.point(uv.x(), uv.y()), expected) < .5 * budget);
            FK_CHECK(distance(bad.point(uv.x(), uv.y()), expected) > budget);
        }
        detail::requireOpeningOffset(source, valid, trace, range, offset, budget);
        FK_CHECK_THROWS(detail::requireOpeningOffset(source, bad, trace, range, offset, budget));
    }
}

FK_TEST(OpenOffsetOpeningTraceWithLargerTurn) {
    const std::vector<double> knots{0., 0., 0., 0., 1., 1., 1., 1.};
    constexpr double a = .034;
    constexpr double a2 = a * a;
    // Rational circular arc at tangent of half-angle a(2u-1). The
    // polynomial skin approximates its cosine with a Chebyshev correction.
    const auto skin = [&](double distance, bool rational, double defect = 0.) {
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i < 4; ++i) {
            const double u = i / 3., uu = i * (i - 1) / 6.;
            const double t = 2. * u - 1., tt = 4. * uu - 4. * u + 1.;
            const double ttt = 8. * double(i == 3) - 12. * uu + 6. * u - 1.;
            const double weight = 1. + a2 * tt;
            for (int j = 0; j < 4; ++j) {
                if (rational) {
                    poles.emplace_back((1. - a2 * tt) / weight, 2. * a * t / weight, j / 3.);
                    weights.push_back(weight);
                } else {
                    const double cosine = 1. - 2. * a2 * tt + 2. * a2 * a2 * (tt - .125);
                    const double sine = 2. * a * (t - a2 * ttt);
                    poles.emplace_back((1. + distance) * cosine + defect, (1. + distance) * sine, j / 3.);
                }
            }
        }
        return BSplineSurface(3, 3, knots, knots, 4, 4, std::move(poles), std::move(weights));
    };
    const auto source = skin(0., true);
    const std::vector<double> traceKnots{0., 0., 0., 0., 0., 1., 1., 1., 1., 1.};
    const std::vector<Vec2> tracePoles{{.05, .1}, {.25, .2}, {.5, .4}, {.7, .6}, {.95, .9}};
    const BSplineCurve<2> trace(4, traceKnots, tracePoles, {1., 1., 1., 1., 2.});
    // Multiply each weight by r^i to trace the same locus at r*t/(1-t+r*t).
    constexpr double r = 16.;
    const BSplineCurve<2> reparameterized(4, traceKnots, tracePoles,
        {1., r, r * r, r * r * r, 2. * r * r * r * r});
    for (double t : {.1, .25, .5, .75, .9})
        FK_CHECK(distance(reparameterized.point(t), trace.point(r * t / (1. - t + r * t))) < 1e-12);
    const BSplineCurve<2> sextic(6, {0., 0., 0., 0., 0., 0., 0., 1., 1., 1., 1., 1., 1., 1.},
        {{.05, .1}, {.18, .25}, {.35, .3}, {.5, .45}, {.65, .6}, {.8, .7}, {.95, .9}},
        {1., 2., 4., 8., 16., 32., 128.});
    const Interval range{0., 1.};
    constexpr double budget = 1e-6;
    FK_CHECK(distance(source.normal(.05, .1), source.normal(.95, .9)) > .12);
    for (double offset : {-.5, .5}) {
        const auto valid = skin(offset, false);
        const auto bad = skin(offset, false, 3e-6);
        for (int i = 0; i <= 100; ++i) {
            const auto uv = trace.point(i / 100.);
            const auto expected = source.point(uv.x(), uv.y()) + offset * source.normal(uv.x(), uv.y());
            FK_CHECK(distance(valid.point(uv.x(), uv.y()), expected) < .65 * budget);
            FK_CHECK(distance(bad.point(uv.x(), uv.y()), expected) > budget);
        }
        detail::requireOpeningOffset(source, valid, trace, range, offset, budget);
        FK_CHECK_THROWS(detail::requireOpeningOffset(source, bad, trace, range, offset, budget));
        detail::requireOpeningOffset(source, valid, reparameterized, range, offset, budget);
        FK_CHECK_THROWS(detail::requireOpeningOffset(source, bad, reparameterized, range, offset, budget));
        detail::requireOpeningOffset(source, valid, sextic, range, offset, budget);
        FK_CHECK_THROWS(detail::requireOpeningOffset(source, bad, sextic, range, offset, budget));
        const auto reversed = skin(-offset, false);
        FK_CHECK_THROWS(detail::requireOpeningOffset(source, reversed, trace, range, offset, budget));
    }
}

FK_TEST(OpenOffsetQuinticSkinRejectsHiddenLinearTraceResidual) {
    constexpr double budget = 1e-6;
    const BSplineSurface support(1, 1, {0.,0.,1.,1.}, {0.,0.,1.,1.}, 2, 2,
        {{0.,0.,0.}, {0.,1.,0.}, {1.,0.,0.}, {1.,1.,0.}});
    // Bernstein coefficients of u(u-1/4)(u-1/2)(u-3/4)(u-1).
    const std::array<double, 6> bump{0., 3. / 160., -13. / 320., 13. / 320., -3. / 160., 0.};
    const auto skin = [&](double height, double amplitude) {
        std::vector<Vec3> poles;
        for (int i = 0; i <= 5; ++i) for (double v : {0., .5, 1.})
            poles.emplace_back(i / 5., v, height + amplitude * bump[i]);
        return BSplineSurface(5, 2, {0.,0.,0.,0.,0.,0.,1.,1.,1.,1.,1.,1.}, {0.,0.,0.,1.,1.,1.}, 6, 3, poles);
    };
    for (bool oblique : {false, true}) {
        const Line<2> trace(Vec2(0., .125), oblique ? Vec2(.8, .6) : Vec2(1., 0.));
        const double end = oblique ? std::nextafter(1. / trace.direction().x(), 0.) : 1.;
        const Interval range{0., end};
        for (double height : {-1., 1.}) {
            const auto bad = skin(height, .01);
            const auto residual = [&](double position) {
                const auto uv = trace.point(position * end);
                return bad.point(uv.x(), uv.y()).z() - height;
            };
            for (double f : {0., .25, .5, .75, 1.})
                FK_CHECK_NEAR(residual(f), 0., 1e-14);
            FK_CHECK(std::abs(residual(.125)) > budget);
            detail::requireOpeningOffset(support, skin(height, 1e-6), trace, range, height, budget);
            FK_CHECK_THROWS(detail::requireOpeningOffset(support, bad, trace, range, height, budget));
        }
    }
}

FK_TEST(OpenOffsetRationalSkinRejectsHiddenLinearTraceResidual) {
    constexpr double budget = 1e-6;
    const BSplineSurface support(1, 1, {0.,0.,1.,1.}, {0.,0.,1.,1.}, 2, 2,
        {{0.,0.,0.}, {0.,1.,0.}, {1.,0.,0.}, {1.,1.,0.}});
    const BSplineSurface rationalSupport(1, 2, {0.,0.,1.,1.}, {0.,0.,0.,1.,1.,1.}, 2, 3,
        {{0.,0.,0.}, {0.,.4,0.}, {0.,1.,0.}, {1.,0.,0.}, {1.,.4,0.}, {1.,1.,0.}},
        {1.,1.25,1.5,1.,1.25,1.5});
    const std::array<double, 6> bump{0., 3. / 160., -13. / 320., 13. / 320., -3. / 160., 0.};
    const auto skin = [&](double height, double amplitude) {
        const std::array<double, 3> v{0., .4, 1.};
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i < 6; ++i) for (int j = 0; j < 3; ++j) {
            poles.emplace_back(i / 5., v[j], height + amplitude * bump[i]);
            weights.push_back(1. + .25 * j);
        }
        return BSplineSurface(5, 2, {0.,0.,0.,0.,0.,0.,1.,1.,1.,1.,1.,1.}, {0.,0.,0.,1.,1.,1.}, 6, 3, poles, weights);
    };
    for (const auto *base : {&support, &rationalSupport}) for (bool oblique : {false, true}) {
        const Line<2> trace(Vec2(0., .125), oblique ? Vec2(.8, .6) : Vec2(1., 0.));
        const double end = oblique ? std::nextafter(1. / trace.direction().x(), 0.) : 1.;
        const Interval range{0., end};
        for (double distance : {-1., 1.}) {
            const auto bad = skin(distance, .01);
            for (double f : {0., .25, .5, .75, 1.}) {
                const auto uv = trace.point(f * end);
                FK_CHECK_NEAR(bad.point(uv.x(), uv.y()).z(), distance, 1e-14);
            }
            const auto uv = trace.point(.125 * end);
            FK_CHECK(std::abs(bad.point(uv.x(), uv.y()).z() - distance) > budget);
            detail::requireOpeningOffset(*base, skin(distance, 1e-6), trace, range, distance, budget);
            FK_CHECK_THROWS(detail::requireOpeningOffset(*base, bad, trace, range, distance, budget));
        }
    }
}

FK_TEST(OpenOffsetRationalBicubicSkinRejectsHiddenCurvedTraceResidual) {
    constexpr double cap = 1e-7;
    const BSplineSurface support(1, 1, {0., 0., 1., 1.}, {0., 0., 1., 1.}, 2, 2,
        {{0., 0., 0.}, {0., 1., 0.}, {1., 0., 0.}, {1., 1., 0.}});
    const std::vector<double> knots{0., 0., 0., 0., 1., 1., 1., 1.};
    const BSplineCurve<2> polynomialTrace(2, {0., 0., 0., 1., 1., 1.},
        {{0., 0.}, {.5, 0.}, {1., 1.}});
    const BSplineCurve<2> rationalTrace(2, {0., 0., 0., 1., 1., 1.},
        {{0., 0.}, {.5, 0.}, {1., 1.}}, {1., 2., 4.});
    for (const auto *trace : {&polynomialTrace, &rationalTrace}) {
        // Both traces follow V=U². Build the product of five linear
        // factors in U that vanishes at the production sampling points.
        std::array<double, 6> bump{};
        bump[0] = 1.;
        int degree = 0;
        for (double t : {0., .25, .5, .75, 1.}) {
            const double x = trace->point(t).x();
            for (int i = ++degree; i > 0; --i) bump[i] = bump[i - 1] - x * bump[i];
            bump[0] *= -x;
        }
        const auto skin = [&](double height, double amplitude) {
            std::vector<Vec3> poles;
            std::vector<double> weights;
            for (int i = 0; i <= 3; ++i) for (int j = 0; j <= 3; ++j) {
                const double u = i / 3.;
                const std::array<double, 4> vPowers{1., j / 3., j * (j - 1) / 6.,
                                                   j == 3 ? 1. : 0.};
                // Each even power U^(2k) becomes V^k on the trace.
                // The homogeneous image adds the factor 1+V/4.
                double numerator = 0.;
                for (int k = 0; k <= 2; ++k)
                    numerator += (bump[2 * k] + u * bump[2 * k + 1])
                               * (vPowers[k] + .25 * vPowers[k + 1]);
                const double w = 1. + .25 * vPowers[1];
                poles.emplace_back(u, (vPowers[1] + .25 * vPowers[2]) / w,
                                   height + amplitude * numerator / w);
                weights.push_back(w);
            }
            return BSplineSurface(3, 3, knots, knots, 4, 4, poles, weights);
        };
        const auto rationalSupport = skin(0., 0.);
        for (const auto *base : {&support, &rationalSupport}) for (double height : {-1., 1.}) {
            const auto valid = skin(height, 0.), invalid = skin(height, .02);
            const auto result = detail::offsetTraceResidualBound(*base, valid, *trace, {0., 1.}, height, cap);
            FK_CHECK(result.status == detail::SurfaceMappingBoundStatus::Certified);
            FK_CHECK(result.upperBound <= cap);
            for (double t : {0., .25, .5, .75, 1.}) {
                const auto uv = trace->point(t);
                FK_CHECK_NEAR(invalid.point(uv.x(), uv.y()).z(), height, 1e-14);
            }
            const auto witness = trace->point(.125);
            FK_CHECK(std::abs(invalid.point(witness.x(), witness.y()).z() - height) > cap);
            detail::requireOpeningOffset(*base, valid, *trace, {0., 1.}, height, cap);
            FK_CHECK_THROWS(detail::requireOpeningOffset(*base, invalid, *trace, {0., 1.}, height, cap));
        }
    }
}

FK_TEST(OpenOffsetInstancedSkinKeepsRelativePoseAlongRationalTrace) {
    constexpr double cap = 2e-8;
    constexpr double defect = 0x1p-20;
    constexpr double worldZ = 0x1p44;
    const std::vector<double> knots{0.,0.,0.,0.,1.,1.,1.,1.};
    const auto plane = [&](bool rational, double height) {
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
            const double v = j / 3.;
            const double weight = rational ? 1. + v / 4. : 1.;
            const double numerator = v + (rational ? j * (j - 1) / 24. : 0.);
            poles.emplace_back(i / 3., numerator / weight, height);
            if (rational) weights.push_back(weight);
        }
        return std::make_shared<BSplineSurface>(3, 3, knots, knots, 4, 4, poles, weights);
    };
    const Line<2> line({.125, .25}, {1., .5});
    const BSplineCurve<2> rationalTrace(2, {0.,0.,0.,1.,1.,1.},
        {{.125,.25}, {.375,.25}, {.625,.75}}, {1.,2.,4.});
    const auto scaledReflection = Transform3::scaling({}, 2.) * Transform3::reflection({}, {1., 0., 0.});
    const auto origin = Transform3::translation({32., -64., worldZ});
    const auto pose = origin * scaledReflection;
    constexpr Interval range{0., .5};
    using Status = detail::SurfaceMappingBoundStatus;
    for (bool rationalSupport : {false, true}) {
        const BSplineSurface support(plane(rationalSupport, .125), pose);
        for (bool rationalImage : {false, true}) {
            for (double offset : {-.25, .25}) {
                // Reflecting X reverses the natural normal. The relative
                // translation has to survive even at the large world origin.
                const auto shift = Transform3::translation({0., 0., .25 - offset});
                const BSplineSurface intermediate(plane(rationalImage, 0.), pose);
                const BSplineSurface valid(std::make_shared<BSplineSurface>(intermediate), shift);
                const BSplineSurface invalid(plane(rationalImage, defect), shift * pose);
                for (const Curve<2> *trace : {static_cast<const Curve<2> *>(&line),
                                              static_cast<const Curve<2> *>(&rationalTrace)}) {
                    const auto result = detail::offsetTraceResidualBound(support, valid, *trace, range, offset, cap);
                    FK_CHECK(result.status == Status::Certified && result.upperBound <= cap);
                    FK_CHECK(detail::offsetTraceResidualBound(support, invalid, *trace, range, offset, cap)
                                 .status == Status::Failed);
                }
            }
        }
    }
    const BSplineSurface support(plane(false, .125), origin);
    const auto shift = Transform3::translation({32., -64., worldZ + .1875});
    const BSplineSurface invalid(plane(true, defect), shift);
    for (double fraction : {0., .25, .5, .75, 1.}) {
        const auto uv = rationalTrace.point(fraction * range.hi);
        FK_CHECK(invalid.point(uv.x(), uv.y()).z() == worldZ + .1875);
    }
    FK_CHECK_THROWS(detail::requireOpeningOffset(support, invalid, rationalTrace, range, .0625, cap));

    // The original case has a native support and a translated image.
    detail::requireOpeningOffset(*plane(false, 0.), BSplineSurface(plane(false, 0.),
        Transform3::translation({0., 0., .0625})), rationalTrace, range, .0625, cap);
}

FK_TEST(OpenOffsetNestedTrimTraceChecksEveryDomain) {
    constexpr double distance = .0625, cap = 2e-8;
    const BSplineSurface support(1, 1, {0,0,1,1}, {0,0,1,1}, 2, 2,
        {{0.,0.,0.}, {0.,1.,0.}, {1.,0.,0.}, {1.,1.,0.}});
    const std::vector<double> k{0,0,0,0,1,1,1,1};
    std::vector<Vec3> poles;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j)
        poles.emplace_back(i / 3., j / 3., distance);
    const BSplineSurface image(3, 3, k, k, 4, 4, poles);
    const auto line = std::make_shared<Line<2>>(Vec2{.125,.25}, Vec2{1.,.5});
    constexpr Interval range{0., .375};
    // A surrounding trim can extend past an inner trim by the
    // construction slack. The certificate must still check all domains.
    constexpr double overhang = -1e-14;
    CurvePtr<2> trim = std::make_shared<TrimmedCurve<2>>(line, range.lo, range.hi);
    using Status = detail::SurfaceMappingBoundStatus;
    for (int depth = 2; depth <= 96; ++depth) {
        trim = std::make_shared<TrimmedCurve<2>>(trim, overhang, range.hi);
        if (depth == 32 || depth == 33 || depth == 96) {
            const auto result = detail::offsetTraceResidualBound(support, image, *trim, range, distance, cap);
            FK_CHECK(result.status == Status::Certified && result.upperBound <= cap);
            FK_CHECK(detail::offsetTraceResidualBound(support, image, *trim, {overhang, range.hi}, distance, cap)
                         .status == Status::Failed);
        }
    }
    detail::requireOpeningOffset(support, image, *trim, range, distance, cap);
}

FK_TEST(OpenOffsetHighDegreeTracesFollowTurningNormals) {
    const double w = std::sqrt(.5);
    const std::vector<double> qu{0.,0.,0.,1.,1.,1.}, lv{0.,0.,1.,1.};
    const BSplineSurface support(2, 1, qu, lv, 3, 2,
        {{1.,0.,0.},{1.,0.,1.},{1.,1.,0.},{1.,1.,1.},{0.,1.,0.},{0.,1.,1.}},
        {1.,1.,w,w,1.,1.});

    const auto skin = [&](double radius) {
        const std::vector<double> knots{0.,0.,0.,0.,1.,1.,1.,1.};
        const double mid = 2. * w / (1. + 2. * w);
        const std::array<Vec2, 4> p{{{1.,0.},{1.,mid},{mid,1.},{0.,1.}}};
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
            poles.emplace_back(radius * p[i].x(), radius * p[i].y(), j / 3.);
            weights.push_back(i == 0 || i == 3 ? 1. : (1. + 2. * w) / 3.);
        }
        return BSplineSurface(3, 3, knots, knots, 4, 4, poles, weights);
    };
    const auto trace = [](int degree, bool rational) {
        std::vector<double> knots(degree + 1, 0.);
        knots.insert(knots.end(), degree + 1, 1.);
        std::vector<Vec2> poles;
        std::vector<double> weights;
        for (int i = 0; i <= degree; ++i) {
            poles.emplace_back(.25 + i / 32., .125 + i / 16. + (i == degree / 2 ? .125 : 0.));
            if (rational) weights.push_back(i % 2 ? 1.25 : 1.);
        }
        return BSplineCurve<2>(degree, knots, poles, weights);
    };
    constexpr double cap = 2e-8;
    using Status = detail::SurfaceMappingBoundStatus;
    for (int degree : {7, 8}) for (bool rational : {false, true}) {
        const auto path = trace(degree, rational);
        FK_CHECK(std::abs(path.point(.5).y() - .5 * (path.point(0.).y() + path.point(1.).y())) > .01);
        for (double offset : {-.0625, .0625}) {
            const auto valid = skin(1. + offset);
            const auto proof = detail::offsetTraceResidualBound(support, valid, path, {0.,1.}, offset, cap);
            FK_CHECK(proof.status == Status::Certified && proof.upperBound <= cap);
        }
    }
    const auto valid = skin(1.0625), wrong = skin(1.0625 + .0001);
    FK_CHECK(detail::offsetTraceResidualBound(support, wrong, trace(8, true), {0.,1.}, .0625, cap)
                 .status == Status::Failed);
    FK_CHECK(detail::offsetTraceResidualBound(support, valid, trace(9, true), {0.,1.}, .0625, cap)
                 .status == Status::Unsupported);
}

FK_TEST(OpenOffsetHigherDegreeSkinsKeepRationalTraceWeight) {
    const auto plane = [](int degree, bool rational, double height) {
        std::vector<double> knots(degree + 1, 0.);
        knots.insert(knots.end(), degree + 1, 1.);
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i <= degree; ++i) for (int j = 0; j <= degree; ++j) {
            const double v = double(j) / degree;
            const double w = rational ? 1. + v / 4. : 1.;
            const double y = v + (rational ? .25 * j * (j - 1) / (degree * (degree - 1)) : 0.);
            poles.emplace_back(double(i) / degree, y / w, height);
            if (rational) weights.push_back(w);
        }
        return std::make_shared<BSplineSurface>(degree, degree, knots, knots, degree + 1, degree + 1, poles, weights);
    };
    const auto trace = [](int degree) {
        std::vector<double> knots(degree + 1, 0.);
        knots.insert(knots.end(), degree + 1, 1.);
        std::vector<Vec2> poles;
        std::vector<double> weights;
        for (int i = 0; i <= degree; ++i) {
            poles.emplace_back(.125 + i / 16., .25 + i / 16. + (i == degree / 2 ? .0625 : 0.));
            weights.push_back(i % 2 ? 1.25 : 1.);
        }
        return BSplineCurve<2>(degree, knots, poles, weights);
    };
    const auto path = trace(3);
    constexpr double offset = .0625, cap = 2e-8;
    using Status = detail::SurfaceMappingBoundStatus;
    const auto support = plane(4, false, 0.);
    const auto location = Transform3::translation({0.,0.,offset});
    for (int degree : {2, 4, 5}) for (bool rational : {false, true}) {
        const BSplineSurface image(plane(degree, rational, 0.), location);
        const auto proof = detail::offsetTraceResidualBound(*support, image, path, {0.,1.}, offset, cap);
        FK_CHECK(proof.status == Status::Certified && proof.upperBound <= cap);
    }
    const auto highSupport = plane(5, true, 0.);
    const BSplineSurface quartic(plane(4, false, 0.), location);
    FK_CHECK(detail::offsetTraceResidualBound(*highSupport, quartic, path, {0.,1.}, offset, cap)
                 .status == Status::Certified);

    // A rational cubic support at trace degree eight can exceed the
    // wide projection limit even though its constant normal is bounded.
    const auto wideTrace = trace(8);
    for (bool rational : {false, true}) {
        const auto cubicSupport = plane(3, rational, 0.);
        const BSplineSurface cubic(plane(3, rational, 0.), location);
        FK_CHECK(detail::offsetTraceResidualBound(*cubicSupport, cubic, wideTrace, {0.,1.}, offset, cap)
                     .status == Status::Certified);
    }
    const auto correct = plane(5, true, offset);
    const auto wrong = plane(5, true, offset + .0001);
    FK_CHECK(detail::offsetTraceResidualBound(*support, *wrong, path, {0.,1.}, offset, cap)
                 .status == Status::Failed);
    FK_CHECK(detail::offsetTraceResidualBound(*support, *correct, trace(6), {0.,1.}, offset, cap)
                 .status == Status::Unsupported);
}

#include "fk_bspline.h"
#include <cmath>
#include <limits>
#include <fstream>
#include <sstream>

#include "fk_body_io.h"

#include "fk_blend.h"
#include "fk_body_check.h"
#include "fk_boolean.h"
#include "fk_classify.h"
#include "fk_extrude.h"
#include "fk_history.h"
#include "fk_mass.h"
#include "fk_offset.h"
#include "fk_parallel.h"
#include "fk_primitives.h"
#include "fk_profile.h"
#include "fk_shell.h"
#include "fk_sew_volume.h"
#include "fk_surface_algo.h"
#include "fk_tessellate.h"
#include "fk_test.h"
#include "fk_test_profiles.h"

using namespace ForgeCad::Kernel;

namespace {

// La faccia del corpo che contiene il punto p.
FaceId faceAt(const Body &body, const Vec3 &p) {
    for (FaceId f : body.faces()) {
        const SurfaceProjection at = projectPoint(*body.face(f).surface, p);
        if (distance(body.face(f).surface->point(at.u, at.v), p) < 1e-9)
            return f;
    }
    return FaceId();
}

void checkShell(const Body &solid, const std::vector<FaceId> &removed, double thickness, double volume) {
    Body shell;
    BodyHistory history;
    try {
        shell = shellBody(solid, removed, thickness, &history);
    } catch (const std::exception &error) {
        fktest::reportFailure(__FILE__, __LINE__, error.what());
        return;
    }
    for (FaceId f : shell.faces()) {
        FK_CHECK(history.isDeclared(EntityKind::Face, f.index));
        FK_CHECK(!history.origins(EntityKind::Face, f.index).empty());
        for (const auto &origin : history.origins(EntityKind::Face, f.index)) {
            FK_CHECK(origin.operand == 0);
            if (origin.kind == EntityKind::Face)
                FK_CHECK(solid.contains(FaceId{origin.index}));
        }
    }
    for (const CheckIssue &issue : checkBody(shell))
        fktest::reportFailure(__FILE__, __LINE__, describe(issue.code) + ": " + issue.message);
    FK_CHECK_NEAR(massProperties(shell).volume, volume, 1e-7 * volume);
    TessellationOptions options;
    options.deflection = 1e-3;
    FK_CHECK(tessellate(shell, options).failedFaces == 0);
}

const Frame3 kFrame(Vec3(1, -2, 0.5), Vec3(0.2, 0.1, 1.0), Vec3(1, 0, 0));

} // namespace

// Scatola 10 x 8 x 6 aperta in alto, spessore 1: cavita' 8 x 6 x 5.
FK_TEST(ShellCavityReusesOnlyReliableVolume) {
    for (double height : {6., 0.001}) {
        const Body box = makeBox(kFrame, 10., 8., height);
        const Body sheet = facesAsSheet(box, box.faces());
        BodyHistory history;
        double volume = -1.;
        const auto cavity = detail::sewCavity(sheet, 1e-6, history, volume);
        const auto reference = sewSheets({&sheet}, 1e-6, true);
        FK_CHECK(cavity.solid && reference.solid);
        FK_CHECK(writeBodyBinary(cavity.body) == writeBodyBinary(reference.body));
        if (height == 6.) {
            FK_CHECK_NEAR(volume, 480., 1e-9);
            FK_CHECK_NEAR(volume, detail::preliminaryVolume(cavity.body), 1e-10);
        } else {
            FK_CHECK(volume == 0.);
            FK_CHECK_NEAR(massProperties(cavity.body).volume, 80. * height, 1e-9);
        }
    }
}

FK_TEST(ShellOpenBox) {
    const Body box = makeBox(kFrame, 10.0, 8.0, 6.0);
    const FaceId top = faceAt(box, kFrame.toGlobal(Vec3(5, 4, 6)));
    FK_CHECK(top.valid());
    checkShell(box, {top}, 1.0, 480.0 - 240.0);
    // Chiusa: cavita' interna 8 x 6 x 4.
    checkShell(box, {}, 1.0, 480.0 - 192.0);
    // Aperta sopra e su un fianco.
    const FaceId side = faceAt(box, kFrame.toGlobal(Vec3(0, 4, 3)));
    FK_CHECK(side.valid());
    checkShell(box, {top, side}, 1.0, 480.0 - 9.0 * 6.0 * 5.0);
}

// Bicchiere: cilindro aperto in alto (faccia laterale curva).
FK_TEST(ShellCup) {
    const Body cylinder = makeCylinder(kFrame, 3.0, 5.0);
    const FaceId top = faceAt(cylinder, kFrame.toGlobal(Vec3(0, 0, 5)));
    FK_CHECK(top.valid());
    checkShell(cylinder, {top}, 0.5, kPi * 9.0 * 5.0 - kPi * 6.25 * 4.5);
}

// Prisma a L chiuso: anche lo spigolo concavo resta vivo nella cavita'.
FK_TEST(ShellConcaveEdge) {
    const Body block = makePrism(kFrame, {Vec2(0, 0), Vec2(4, 0), Vec2(4, 2), Vec2(2, 2), Vec2(2, 4), Vec2(0, 4)}, {}, 3.0);
    const double inner = 5.0 * 2.0;
    checkShell(block, {}, 0.5, 36.0 - inner);
}

// Scatola con uno spigolo verticale raccordato (raggio 1), aperta in alto,
// spessore 0.5: all'interno il raccordo diventa di raggio 0.5.
FK_TEST(ShellFilletedBox) {
    const Body box = makeBox(kFrame, 10.0, 8.0, 6.0);
    const EdgeId vertical = nearestEdge(box, kFrame.toGlobal(Vec3(10, 8, 3)), 1e-6);
    FK_CHECK(vertical.valid());
    const Body rounded = blendEdges(box, {vertical}, 1.0, false);
    const FaceId top = faceAt(rounded, kFrame.toGlobal(Vec3(5, 4, 6)));
    FK_CHECK(top.valid());
    const double outer = 480.0 - (1.0 - kPi / 4.0) * 6.0, cavity = (63.0 - (1.0 - kPi / 4.0) * 0.25) * 5.5;
    checkShell(rounded, {top}, 0.5, outer - cavity);
}

// Prisma di un rettangolo arrotondato (fianchi cilindrici a 90 gradi dalle
// basi): le fasce delle basi lungo gli archi stanno sui cilindri dei fianchi.
FK_TEST(ShellRoundedPrism) {
    const Profile profile = buildProfile(fktest::roundedRectangle(Vec2(0, 0), 6.0, 4.0, 1.0), 1e-9);
    const Body prism = makeExtrusion(kFrame, profile.regions.front(), 3.0);
    const FaceId top = faceAt(prism, kFrame.toGlobal(Vec3(3, 2, 3)));
    FK_CHECK(top.valid());
    const double outer = 24.0 - (4.0 - kPi), inner = 5.4 * 3.4 - (4.0 - kPi) * 0.49;
    checkShell(prism, {top}, 0.3, outer * 3.0 - inner * 2.7);
    checkShell(prism, {}, 0.3, outer * 3.0 - inner * 2.4);
}

// Prisma con una tacca circolare (spigoli vivi convessi tra il fondo e la
// tacca) e un foro cieco raccordato sulla faccia superiore: la faccia, il
// raccordo e la parete del foro fanno un gruppo tangente (lastra cucita).
FK_TEST(ShellNotchAndFilletedHole) {
    const double r = 0.8, c = -4.3, xs = std::sqrt(r * r - 0.09);
    // Angoli arrotondati (raggio 1.5): i fianchi sono un gruppo tangente.
    const double q = 1.5;
    const std::vector<ProfileSegment> outline{
        fktest::lineSegment(Vec2(-5, -q), Vec2(-5, -4 + q)),  fktest::arcSegment(Vec2(-5 + q, -4 + q), q, kPi, 1.5 * kPi),
        fktest::lineSegment(Vec2(-5 + q, -4), Vec2(-xs, -4)), fktest::arcSegment(Vec2(0, c), r, std::acos(xs / r), kPi - std::acos(xs / r)),
        fktest::lineSegment(Vec2(xs, -4), Vec2(5 - q, -4)),   fktest::arcSegment(Vec2(5 - q, -4 + q), q, 1.5 * kPi, kTwoPi),
        fktest::lineSegment(Vec2(5, -4 + q), Vec2(5, -q)),    fktest::arcSegment(Vec2(5 - q, -q), q, 0.0, kHalfPi),
        fktest::lineSegment(Vec2(5 - q, 0), Vec2(-5 + q, 0)), fktest::arcSegment(Vec2(-5 + q, -q), q, kHalfPi, kPi)};
    const Profile profile = buildProfile(outline, 1e-9);
    FK_CHECK(profile.regions.size() == 1);
    if (profile.regions.size() != 1)
        return;
    const Frame3 frame(Vec3(0, 0, 0), Vec3(0, 0, 1), Vec3(1, 0, 0));
    Body prism = makeExtrusion(frame, profile.regions.front(), 3.0);
    const Body hole = makeCylinder(Frame3(Vec3(-2.5, -2, 2), Vec3(0, 0, 1), Vec3(1, 0, 0)), 1.0, 2.0);
    prism = booleanOperation(prism, hole, BooleanOperation::Subtract);
    const EdgeId rim = nearestEdge(prism, Vec3(-1.5, -2, 3), 1e-6);
    FK_CHECK(rim.valid());
    const Body part = blendEdges(prism, {rim}, 0.5, false);
    const FaceId bottom = faceAt(part, Vec3(0, -1, 0));
    FK_CHECK(bottom.valid());
    try {
        const Body shell = shellBody(part, {bottom}, 0.3);
        for (const CheckIssue &issue : checkBody(shell))
            fktest::reportFailure(__FILE__, __LINE__, describe(issue.code) + ": " + issue.message);
        FK_CHECK(massProperties(shell).volume > 0.0);
    } catch (const std::exception &error) {
        fktest::reportFailure(__FILE__, __LINE__, error.what());
    }
}

FK_TEST(ShellRejectsBadInput) {
    const Body box = makeBox(kFrame, 1.0, 1.0, 1.0);
    FK_CHECK_THROWS(shellBody(box, {}, 0.0));
    FK_CHECK_THROWS(shellBody(box, box.faces(), 0.1));
}

// Raccordo convesso R1: oltre il limite scompare nella cavita', mentre
// l'esterno resta quello originale. La cavita' ha quattro fianchi piani.
FK_TEST(ShellCollapsedConvexFillet) {
    const Body box = makeBox(kFrame, 10, 8, 6);
    const auto edge = nearestEdge(box, kFrame.toGlobal(Vec3(10, 8, 3)), 1e-6);
    const Body rounded = blendEdges(box, {edge}, 1, false);
    const auto top = faceAt(rounded, kFrame.toGlobal(Vec3(5, 4, 6)));
    const double outer = 480 - (1 - kPi / 4) * 6;
    for (double t : {1.0 - 5e-8, 1.0, 1.2}) {
        checkShell(rounded, {top}, t, outer - (10 - 2 * t) * (8 - 2 * t) * (6 - t));
        checkShell(rounded, {}, t, outer - (10 - 2 * t) * (8 - 2 * t) * (6 - 2 * t));
    }
}
FK_TEST(ShellCollapsedRoundedPrism) {
    const auto profile = buildProfile(fktest::roundedRectangle(Vec2(0, 0), 6, 4, 1), 1e-9);
    const auto rounded = makeExtrusion(kFrame, profile.regions.front(), 4);
    const auto top = faceAt(rounded, kFrame.toGlobal(Vec3(3, 2, 4)));
    for (double t : {1.0, 1.1})
        checkShell(rounded, {top}, t, (24 - (4 - kPi)) * 4 - (6 - 2 * t) * (4 - 2 * t) * (4 - t));
}
FK_TEST(ShellCollapsedToroidalFillet) {
    const auto cylinder = makeCylinder(kFrame, 5, 8);
    const auto rim = nearestEdge(cylinder, kFrame.toGlobal(Vec3(5, 0, 8)), 1e-6);
    const auto rounded = blendEdges(cylinder, {rim}, 1, false);
    const auto bottom = faceAt(rounded, kFrame.toGlobal(Vec3(0, 0, 0)));
    const double outer = massProperties(rounded).volume;
    for (double t : {1.0, 1.2})
        checkShell(rounded, {bottom}, t, outer - kPi * (5 - t) * (5 - t) * (8 - t));
}
FK_TEST(ShellCollapsedSphericalCorner) {
    const auto box = makeBox(kFrame, 10, 8, 6);
    std::vector<EdgeId> edges;
    for (const auto &p : {Vec3(5, 0, 6), Vec3(10, 4, 6), Vec3(10, 0, 3)})
        edges.push_back(nearestEdge(box, kFrame.toGlobal(p), 1e-6));
    const auto rounded = blendEdges(box, edges, 1, false);
    const auto bottom = faceAt(rounded, kFrame.toGlobal(Vec3(5, 4, 0)));
    for (double t : {1.0, 1.2})
        checkShell(rounded, {bottom}, t, massProperties(rounded).volume - (10 - 2 * t) * (8 - 2 * t) * (6 - t));
}
FK_TEST(ShellCollapsedAllBoxFillets) {
    const auto box = makeBox(kFrame, 10, 8, 6);
    const auto rounded = blendEdges(box, box.edges(), 1, false);
    for (double t : {1.0, 1.2})
        checkShell(rounded, {}, t, massProperties(rounded).volume - (10 - 2 * t) * (8 - 2 * t) * (6 - 2 * t));
}

// Rettangolo passante come nel taglio Estrusione 6: nessun cilindro nuovo
// e spigolo dell'apertura offset nella posizione analitica prevista.
FK_TEST(ShellRectangularCutKeepsSharpCorners) {
    const auto outer = makeBox(kFrame, 12, 10, 8);
    const Frame3 cutFrame(kFrame.toGlobal(Vec3(4, 3, -1)), kFrame.zDir(), kFrame.xDir());
    const auto tool = makeBox(cutFrame, 4, 4, 10);
    const auto cut = booleanOperation(outer, tool, BooleanOperation::Subtract);
    const auto top = faceAt(cut, kFrame.toGlobal(Vec3(1, 1, 8)));
    const auto shell = shellBody(cut, {top}, 0.5);
    for (FaceId f : shell.faces())
        FK_CHECK(shell.face(f).surface->type() == SurfaceType::Plane);
    const auto corner = kFrame.toGlobal(Vec3(3.5, 2.5, 4));
    FK_CHECK(nearestEdge(shell, corner, 1e-6).valid());
    // La giunzione viva conserva materiale fino all'intersezione dei piani;
    // il vecchio raccordo R0,5 lasciava questo punto nella cavita'.
    FK_CHECK(SolidClassifier(shell, 1e-7).classify(kFrame.toGlobal(Vec3(3.6, 2.6, 4))) == PointLocation::Inside);
    checkShell(cut, {top}, 0.5, (120 - 16) * 8 - (11 * 9 - 5 * 5) * 7.5);
}
FK_TEST(ShellRejectsInvalidAndInvertedCavities) {
    const auto box = makeBox(kFrame, 10, 8, 6);
    BodyHistory history;
    FK_CHECK_THROWS(shellBody(box, {FaceId{999}}, 0.5, &history));
    FK_CHECK(history.operandCount() == 0);
    FK_CHECK_THROWS(shellBody(box, {}, std::numeric_limits<double>::infinity()));
    FK_CHECK_THROWS(shellBody(box, {}, std::numeric_limits<double>::quiet_NaN()));
    FK_CHECK_THROWS(shellBody(box, {}, 5.0));
    const auto top = faceAt(box, kFrame.toGlobal(Vec3(5, 4, 6)));
    const auto repeated = shellBody(box, {top, top}, 1);
    FK_CHECK_NEAR(massProperties(repeated).volume, 240, 1e-6);
}

// Sei superfici cucite, riempimenti tolleranti e loft con nodi C0: la
// convergenza delle giunzioni quasi tangenti deve funzionare anche quando
// tutte le facce, incluso il fondo piano, si spostano verso l'interno.
FK_TEST(ShellStitchedTolerantTangencies) {
    std::ifstream input(std::string(FORGECAD_SOURCE_DIR) + "/kernel/tests/data/shell_stitched_tangent.body", std::ios::binary);
    FK_CHECK(bool(input));
    if (!input) return;
    std::stringstream data;
    data << input.rdbuf();
    const Body source = readBodyBinary(data.str());
    const std::string before = writeBodyBinary(source);
    CheckOptions checks;
    checks.loopCrossings = true;
    FK_CHECK(checkBody(source, checks).empty());
    const double outerVolume = massProperties(source).volume;
    double volumes[2][2] = {};
    for (int thicknessIndex = 0; thicknessIndex < 2; ++thicknessIndex) {
        const double thickness = thicknessIndex == 0 ? 0.5 : 1.0;
        for (int opened = 0; opened < 2; ++opened) {
            try {
                BodyHistory history;
                const Body result = shellBody(source, opened ? std::vector<FaceId>{FaceId{5}} : std::vector<FaceId>{}, thickness, &history);
                FK_CHECK(!result.isSheet());
                FK_CHECK(result.shells().size() == (opened ? 1 : 2));
                for (EdgeId edge : result.edges()) FK_CHECK(!result.isLaminar(edge));
                for (const auto &issue : checkBody(result, checks))
                    fktest::reportFailure(__FILE__, __LINE__, describe(issue.code) + ": " + issue.message);
                int innerSamples = 0;
                for (FaceId f : result.faces()) {
                    FK_CHECK(history.isDeclared(EntityKind::Face, f.index));
                    const auto &origins = history.origins(EntityKind::Face, f.index);
                    FK_CHECK(origins.size() == 1);
                    if (origins.size() != 1) continue;
                    FK_CHECK(origins.front().operand == 0 && origins.front().kind == EntityKind::Face);
                    const FaceId parent{origins.front().index};
                    FK_CHECK(source.contains(parent));
                    if (!source.contains(parent)) continue;
                    const auto &original = source.face(parent);
                    const auto &face = result.face(f);
                    if (face.surface == original.surface) continue;
                    Vec3 point;
                    Vec2 uv;
                    FK_CHECK(faceInteriorPoint(result, f, point, &uv));
                    // Il piano del taglio ha un frame UV diverso dal fondo
                    // sorgente. Misura lo stesso punto sul piano originale;
                    // per le superfici offset resta la verifica nello stesso UV.
                    if (original.surface->type() == SurfaceType::Plane) {
                        const auto foot = projectPoint(*original.surface, point);
                        uv = Vec2(foot.u, foot.v);
                    }
                    const Vec3 n = original.surface->normal(uv.x(), uv.y()) * (original.sense ? 1.0 : -1.0);
                    // La misura e' sulla superficie esatta, indipendente
                    // dal solo successo dell'operazione e dalla mesh.
                    FK_CHECK_NEAR(norm(point - original.surface->point(uv.x(), uv.y()) + thickness * n), 0.0, 2e-5);
                    ++innerSamples;
                }
                FK_CHECK(innerSamples >= 6);
                TessellationOptions mesh;
                mesh.deflection = 0.05;
                mesh.threads = 2;
                FK_CHECK(tessellate(result, mesh).failedFaces == 0);
                const double volume = massProperties(result).volume;
                FK_CHECK(volume > 0 && volume < outerVolume);
                volumes[thicknessIndex][opened] = volume;
            } catch (const std::exception &error) {
                fktest::reportFailure(__FILE__, __LINE__, std::string(opened ? "fondo aperto: " : "guscio chiuso: ") + error.what());
            }
            FK_CHECK(writeBodyBinary(source) == before);
        }
    }
    for (int opened = 0; opened < 2; ++opened) FK_CHECK(volumes[1][opened] > volumes[0][opened]);
    for (int t = 0; t < 2; ++t) FK_CHECK(volumes[t][0] > volumes[t][1]);
}

FK_TEST(JoinedOffsetPreservesSerialTopologyAndInput) {
    std::vector<Vec2> polygon;
    for (int i = 0; i < 12; ++i) {
        const double t = kTwoPi * i / 12.;
        polygon.emplace_back(3. * std::cos(t), 3. * std::sin(t));
    }
    const Body body = makePrism(kFrame, polygon, {}, 4.);
    const auto before = writeBodyBinary(body);
    std::vector<FaceOffset> specs;
    for (FaceId id : body.faces()) specs.push_back({id, -.1, false, {}});
    const auto serial = [&] {
        struct Nested {
            Nested() { ++parallelDepth; }
            ~Nested() { --parallelDepth; }
        } nested;
        return offsetJoinedFaces(body, specs, 1e-7);
    }();
    const auto parallel = offsetJoinedFaces(body, specs, 1e-7);
    FK_CHECK(writeBodyBinary(serial.body) == writeBodyBinary(parallel.body));
    FK_CHECK(writeBodyBinary(body) == before);
}

FK_TEST(JoinedOffsetDenseEdgesInOrder) {
    Body box = makeBox(Frame3(), 3., 4., 5.);
    for (EdgeId id : box.edges()) {
        auto &edge = box.edge(id);
        std::vector<double> knots{edge.range.lo};
        std::vector<Vec3> poles;
        for (int i = 0; i <= 37; ++i) {
            const double t = i == 37 ? edge.range.hi : edge.range.lo + edge.range.length() * i / 37.;
            knots.push_back(t);
            poles.push_back(edge.curve->point(t));
        }
        knots.push_back(edge.range.hi);
        edge.curve = std::make_shared<BSplineCurve<3>>(1, knots, poles);
    }
    const auto input = writeBodyBinary(box);
    std::vector<FaceOffset> specs;
    for (auto id : box.faces()) specs.push_back({id, -.1, false, {}});
    const auto serial = [&] {
        struct Nested { Nested() { ++parallelDepth; } ~Nested() { --parallelDepth; } } nested;
        return offsetJoinedFaces(box, specs, 1e-7);
    }();
    const auto parallel = offsetJoinedFaces(box, specs, 1e-7);
    FK_CHECK(writeBodyBinary(serial.body) == writeBodyBinary(parallel.body));
    FK_CHECK(writeBodyBinary(box) == input);
}

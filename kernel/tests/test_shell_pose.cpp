#include "fk_blend.h"
#include "fk_boolean.h"
#include "fk_draft.h"
#include "fk_instance.h"
#include "fk_primitives.h"
#include "fk_body_check.h"
#include "fk_body_io.h"
#include "fk_classify.h"
#include "fk_surface_algo.h"
#include "fk_history.h"
#include "fk_mass.h"
#include "fk_shell.h"
#include "fk_test.h"
#include "fk_tessellate.h"
#include "fk_transform.h"
#include <cmath>
#include <fstream>
#include <iterator>
#include <string>

using namespace ForgeCad::Kernel;
namespace {
void shellPose(double scale, bool rotated, bool reread = false) {
    std::ifstream input(std::string(FORGEKERNEL_TEST_DATA_DIR) + "/shell_stitched_tangent.body", std::ios::binary);
    FK_CHECK(bool(input));
    if (!input) return;
    const std::string bytes(std::istreambuf_iterator<char>(input), {});
    const Body original = readBodyBinary(bytes);
    const std::string originalBefore = writeBodyBinary(original);
    Body source = scale == 1 ? original : scaleBody(original, Vec3(), scale);
    if (rotated)
        source = transformBody(source, Transform3::rotation(Vec3(12, -23, 7), Vec3(1, 2, .3), .42));
    if (reread) source = readBodyBinary(writeBodyBinary(source));
    const std::string before = writeBodyBinary(source);
    CheckOptions checks;
    checks.loopCrossings = true;
    FK_CHECK(checkBody(source, checks).empty());
    const double outerVolume = massProperties(source).volume;
    // Source and thickness undergo the same similarity. The previous public
    // shell test retains the original untransformed .5/1 mm and open cases.
    BodyHistory history = makeHistory({&source}, source);
    Body result;
    try {
        result = shellBody(source, {}, .5 * scale, &history);
    } catch (const std::exception &error) {
        FK_CHECK(writeBodyBinary(source) == before);
        FK_CHECK(writeBodyBinary(original) == originalBefore);
        FK_CHECK(history.operandCount() == 0);
        fktest::reportFailure(__FILE__, __LINE__, error.what());
        return;
    }
    FK_CHECK(writeBodyBinary(source) == before);
    FK_CHECK(writeBodyBinary(original) == originalBefore);
    FK_CHECK(history.operandCount() == 1);
    FK_CHECK(!result.isSheet() && result.shells().size() == 2);
    for (EdgeId edge : result.edges()) FK_CHECK(!result.isLaminar(edge));
    // checkBody and mass integration are geometric regression checks, not a
    // continuous global certificate for the generated freeform shell.
    FK_CHECK(checkBody(result, checks).empty());
    int measuredInnerFaces = 0;
    for (FaceId face : result.faces()) {
        FK_CHECK(history.isDeclared(EntityKind::Face, face.index));
        const auto &origins = history.origins(EntityKind::Face, face.index);
        FK_CHECK(origins.size() == 1);
        for (const auto &origin : origins) {
            FK_CHECK(origin.operand == 0 && origin.kind == EntityKind::Face);
            FK_CHECK(source.contains(FaceId{origin.index}));
        }
        if (origins.size() != 1 || origins.front().operand != 0 || origins.front().kind != EntityKind::Face
            || !source.contains(FaceId{origins.front().index})) continue;
        const auto &parent = source.face(FaceId{origins.front().index});
        if (result.face(face).surface == parent.surface) continue;
        Vec3 point;
        Vec2 uv;
        const bool inside = faceInteriorPoint(result, face, point, &uv);
        FK_CHECK(inside);
        if (!inside) continue;
        if (parent.surface->type() == SurfaceType::Plane) {
            const auto foot = projectPoint(*parent.surface, point);
            uv = Vec2(foot.u, foot.v);
        }
        const Vec3 normal = parent.surface->normal(uv.x(), uv.y()) * (parent.sense ? 1. : -1.);
        // One interior-point regression per inner face, using the same 2e-5 mm
        // budget as ShellStitchedTolerantTangencies; not an interval proof.
        FK_CHECK(norm(point - parent.surface->point(uv.x(), uv.y()) + (.5 * scale) * normal) <= 2e-5);
        ++measuredInnerFaces;
    }
    FK_CHECK(measuredInnerFaces >= 6);
    const auto mass = massProperties(result);
    FK_CHECK(std::isfinite(mass.volume) && mass.volume > 0 && mass.volume < outerVolume);
    // Serialization must retain the completed B-rep and its tolerance metadata.
    const std::string encoded = writeBodyBinary(result);
    const Body decoded = readBodyBinary(encoded);
    FK_CHECK(writeBodyBinary(decoded) == encoded);
    FK_CHECK(checkBody(decoded, checks).empty());
}
}

FK_TEST(ShellStitchedScaledSimilarity) { shellPose(2.5, false); }
FK_TEST(ShellStitchedScaledAndRotatedSimilarity) { shellPose(2.5, true); }
FK_TEST(ShellStitchedRotationReread) { shellPose(1, true, true); }
FK_TEST(ShellStitchedRotationControl) { shellPose(1, true); }

namespace {
// Semi 33 e 197. Le quote complete evitano di spostare i contatti tangenti.
Body poseChain(bool concave, const Transform3 *pose, bool reread = false) {
    Body b;
    if (concave) {
        const double x = 37.358135064132512, y = 33.220256846398115;
        const double a = 24.016743469799479, c = 18.97063894235098;
        b = makePrism(Frame3(), {Vec2(), Vec2(x,0), Vec2(x,c), Vec2(a,c), Vec2(a,y), Vec2(0,y)},
                      {}, 26.555246185511351);
    } else {
        b = makeBox(Frame3(), 24.970202539116144, 33.793651494197547, 21.199606746435165);
    }
    if (pose) b = transformBody(b, *pose);
    if (reread) b = readBodyBinary(writeBodyBinary(b));
    const Vec3 origin = pose ? pose->translationPart() : Vec3();
    const Vec3 up = pose ? pose->applyToVector(Vec3(0,0,1)) : Vec3(0,0,1);
    BodyHistory history;
    if (concave) {
        b = draftFaces(b, draftSideFaces(b,up), origin, up, -0.044986224883630514, &history);
        b = blendEdges(b, {EdgeId{17}, EdgeId{2}, EdgeId{4}, EdgeId{16}}, 0.49306234298273921, false, &history);
        FK_CHECK(b.face(FaceId{0}).surface->type() == SurfaceType::Plane);
        b = shellBody(b, {FaceId{0}}, 1.9695209115743637, &history);
    } else {
        b = shellBody(b, {FaceId{0}}, 0.71988400956615806, &history);
        b = blendEdges(b, {EdgeId{14}, EdgeId{4}, EdgeId{10}, EdgeId{5}}, 2.3274938490008936, false, &history);
    }
    FK_CHECK(history.operandCount() == 1);
    FK_CHECK(checkBody(b, {true,true,true}).empty());
    return b;
}
}

FK_TEST(RigidPoseChains) {
    for (bool concave : {false,true}) {
        const Body reference = poseChain(concave,nullptr);
        for (const auto &pose : {Transform3::rotation(Vec3(12,-23,7), Vec3(1,2,.3), .42),
                                 Transform3::rotation(Vec3(-2,8,7), Vec3(-4,1,3), -1.35)}) {
            const Body result = poseChain(concave,&pose);
            FK_CHECK(result.faces().size() == reference.faces().size());
            FK_CHECK_NEAR(massProperties(result).volume, massProperties(reference).volume, 1.e-8);
            // Verifica direttamente la geometria globale senza la definizione locale.
            const Body world = readBodyBinary(writeBodyBinary(result));
            FK_CHECK(checkBody(world, {true,true,true}).empty());
            FK_CHECK(world.edges().size() == reference.edges().size());
            for (FaceId id : reference.faceIds())
                FK_CHECK(world.face(id).surface->type() == reference.face(id).surface->type());
            for (EdgeId id : reference.edgeIds()) {
                const auto &edge = reference.edge(id);
                const auto &image = world.edge(id);
                for (double u : {0., .37, 1.}) {
                    const auto p = edge.curve->point(edge.range.lo + u * edge.range.length());
                    const auto q = image.curve->point(image.range.lo + u * image.range.length());
                    FK_CHECK(distance(q, pose.applyToPoint(p)) < 1.e-9);
                }
            }
        }
    }
}

FK_TEST(RigidPoseRevisionAndMass) {
    const Body box = makeBox(Frame3(), 4, 5, 6);
    const auto turn = Transform3::rotation(Vec3(), Vec3(1,2,3), .73);
    const auto move = Transform3::translation(Vec3(4,-3,8));
    const auto pose = move * turn;
    Body world = transformBody(placeInstance(box,turn),move);
    const Body plain = readBodyBinary(writeBodyBinary(world));
    const auto a = massProperties(world), b = massProperties(plain);
    FK_CHECK_NEAR(a.volume,120.,1.e-10);
    FK_CHECK_NEAR(a.area,b.area,1.e-9);
    FK_CHECK(distance(a.centroid, b.centroid) < 1.e-10);
    for (int i=0; i<3; ++i)
        for (int j=0; j<3; ++j) FK_CHECK_NEAR(a.inertia[i][j], b.inertia[i][j], 1.e-8);
    const Body copy = world;
    auto &face = world.face(FaceId{0});
    FK_CHECK(detail::RigidModel::of(world));
    face.sense = !face.sense;
    FK_CHECK(!detail::RigidModel::of(world));
    FK_CHECK(detail::RigidModel::of(copy));
    world = copy;
    world.vertex(world.vertices().front()).point = Vec3();
    FK_CHECK(!detail::RigidModel::of(world));
    FK_CHECK(!detail::RigidModel::of(scaleBody(copy,Vec3(),2.)));
    FK_CHECK(!detail::RigidModel::of(mirrorBody(copy,Vec3(),Vec3(1,0,0))));
    const auto tool = makeCylinder(Frame3(Vec3(2,2,-1), Vec3(0,0,1), Vec3(1,0,0)), 1, 8);
    BodyHistory history;
    const auto cut = booleanOperation(copy, transformBody(tool,pose), BooleanOperation::Subtract, {}, &history);
    FK_CHECK(history.operandCount() == 2);
    FK_CHECK_NEAR(massProperties(cut).volume, 120 - 6*std::acos(-1.), 1.e-8);
    const auto far = transformBody(tool, Transform3::translation(Vec3(30,0,0)) * pose);
    FK_CHECK_NEAR(massProperties(booleanOperation(copy,far,BooleanOperation::Subtract)).volume, 120., 1.e-8);
}

// Nessun riferimento locale a disposizione del kernel prima delle lavorazioni.
// I quattro casi devono riuscire. Un rifiuto simmetrico non supera la prova.
FK_TEST(GlobalPoseChains) {
    const auto turn = Transform3::rotation(Vec3(12,-23,7), Vec3(1,2,.3), .42);
    const auto run = [&](int seed, const Transform3 *pose) {
        if (seed == 33 || seed == 197) return poseChain(seed == 197, pose, true);
        Body b;
        if (seed == 314) {
            b = makeBox(Frame3(), 38.337471522390842, 39.424179107882082, 23.416670594364405);
        } else {
            const double x = 31.095680613070726, y = 27.886946741491556;
            const double a = 15.468481745031003, c = 10.699051006716562;
            b = makePrism(Frame3(), {Vec2(), Vec2(x,0), Vec2(x,c), Vec2(a,c), Vec2(a,y), Vec2(0,y)},
                          {}, 14.101112216711044);
        }
        if (pose) b = transformBody(b, *pose);
        b = readBodyBinary(writeBodyBinary(b));
        if (seed == 314) {
            b = blendEdges(b, {EdgeId{0}, EdgeId{10}, EdgeId{7}}, 1.9185685593634845, false);
            return shellBody(b, {}, 2.3360021146945655);
        }
        b = shellBody(b, {FaceId{0}}, 1.5126778571866453);
        return blendEdges(b, {EdgeId{6}, EdgeId{31}, EdgeId{17}}, 2.5551484744297341, false);
    };
    for (int seed : {33, 197, 314, 486}) {
        const Body a = run(seed, nullptr), b = run(seed, &turn);
        FK_CHECK(checkBody(a, {true,true,true}).empty());
        FK_CHECK(checkBody(b, {true,true,true}).empty());
        FK_CHECK(a.faces().size() == b.faces().size());
        FK_CHECK(a.edges().size() == b.edges().size());
        const auto left = massProperties(a), right = massProperties(b);
        FK_CHECK_NEAR(left.volume, right.volume, 1.e-6 * left.volume);
        FK_CHECK_NEAR(left.area, right.area, 1.e-6 * left.area);
        FK_CHECK(distance(turn.applyToPoint(left.centroid), right.centroid) < booleanConnectionTolerance());
        // L'ordine delle fin può cambiare dopo la booleana.
        for (auto id : a.edgeIds()) {
            const auto &edge = a.edge(id);
            const auto p = edge.curve->point(edge.range.lo + .37 * edge.range.length());
            FK_CHECK(nearestEdge(b, turn.applyToPoint(p), booleanConnectionTolerance()).valid());
        }
    }
}

FK_TEST(GlobalPoseCircularTrims) {
    const auto turn = Transform3::rotation(Vec3(12,-23,7), Vec3(1,2,.3), .42);
    const auto pocket = [](double x, double y, double h, double r) {
        const Frame3 frame(Vec3(x/2,y/2,h*.4), Vec3(0,0,1), Vec3(1,0,0));
        return booleanOperation(makeBox(Frame3(), x,y,h), makeCylinder(frame,r,h), BooleanOperation::Subtract);
    };
    for (bool rotated : {false,true}) {
        const auto place = [&](const Body &b) {
            return readBodyBinary(writeBodyBinary(rotated ? transformBody(b,turn) : b));
        };
        // 3798. Il raccordo circolare non deve diventare due pezze spline.
        auto b = place(pocket(20.453055137768388, 24.681831388734281, 21.31097624078393, 5.9893295816145837));
        b = blendEdges(b, {EdgeId{3}, EdgeId{13}, EdgeId{12}}, .93389575013425197, false);
        FK_CHECK(b.faces().size() == 11);
        FK_CHECK(checkBody(b, {true,true,true}).empty());
        // 4233. Il bordo ellittico interno rimane regolare dopo la riduzione.
        b = place(makeBox(Frame3(), 23.9587925048545,20.652873846702278,16.081268198788166));
        b = blendEdges(b, {EdgeId{10}, EdgeId{3}, EdgeId{2}}, 2.6678006200119855, false);
        b = shellBody(b, {}, 2.1921934061683714);
        FK_CHECK(checkBody(b, {true,true,true}).empty());
        // 1102. Controllo indipendente della discretizzazione del cono.
        b = place(pocket(26.103790015913546, 32.229102100245655, 26.94439834728837, 5.1094555759336799));
        const auto up = rotated ? turn.applyToVector(Vec3(0,0,1)) : Vec3(0,0,1);
        b = draftFaces(b, draftSideFaces(b,up), rotated ? turn.translationPart() : Vec3(), up, .070458495109738256);
        b = blendEdges(b, {EdgeId{4}, EdgeId{9}}, 2.6450352454790846, false);
        b = shellBody(b, {}, 1.7653112332336605);
        FK_CHECK(checkBody(b, {true,true,true}).empty());
        TessellationOptions options;
        options.deflection = .01;
        options.threads = 1;
        const auto mesh = tessellate(b, options);
        FK_CHECK(!mesh.failedFaces);
        double volume = 0.;
        for (const auto &f : mesh.faces) {
            double area = 0.;
            for (const auto &tri : f.triangles) {
                const auto &p = f.points[tri[0]], &q = f.points[tri[1]], &r = f.points[tri[2]];
                area += .5 * norm(cross(q-p,r-p));
                volume += dot(p,cross(q,r))/6.;
            }
            if (b.face(f.face).surface->type() == SurfaceType::Cone) {
                const double exact = faceArea(b,f.face);
                FK_CHECK_NEAR(area, exact, .01 * exact);
            }
        }
        const double exact = massProperties(b).volume;
        FK_CHECK_NEAR(volume, exact, .01 * exact);
    }
}

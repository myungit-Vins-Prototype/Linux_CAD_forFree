#include "fk_blend.h"
#include "fk_body_check.h"
#include "fk_body_io.h"
#include "fk_boolean.h"
#include "fk_draft.h"
#include "fk_history.h"
#include "fk_mass.h"
#include "fk_primitives.h"
#include "fk_shell.h"
#include "fk_step.h"
#include "fk_test.h"
#include "fk_transform.h"
#include <set>

using namespace ForgeCad::Kernel;
namespace {
const Vec3 up(0, 0, 1);
FaceId lid(const Body &b, Vec3 axis) {
    for (auto f : b.faces()) {
        auto &a = b.face(f);
        if (a.surface->type() == SurfaceType::Plane &&
            dot(axis, a.surface->normal(0, 0)) * (a.sense ? 1 : -1) > .999999)
            return f;
    }
    throw std::logic_error("coperchio assente");
}
Body bottom(const Body &b, double r) { return blendEdges(b, {nearestEdge(b, {30, 0, 0}, 1e-6)}, r, false); }
double vol(const Body &b) { return massProperties(b, 1e-9).volume; }
// Steiner su ciascuna sezione. Integrali di d e d² sul quarto di
// cerchio con d(z)=r-sqrt(r²-(z-r)²), dopo l'arretramento t.
double integral(double rv, double r, double t, double h) {
    const double x = 60 - 2 * t, y = 40 - 2 * t, c = std::max(0., rv - t), k = 4 - kPi;
    const double a = x * y - k * c * c, p = 2 * (x + y) - 2 * k * c;
    return a * h - p * r * r * (1 - kPi / 4) + kPi * r * r * r * (5. / 3 - kPi / 2);
}
void tray(double rv, double r, bool closed, double angle, int pose, bool follow = false) {
    Body b = makeBox(Frame3(), 60, 40, 25);
    if (angle)
        b = draftFaces(b, draftSideFaces(b, up), {}, up, angle);
    std::vector<EdgeId> vertical;
    for (auto e : b.edges())
        if (std::abs(b.vertex(b.edgeStart(e)).point.z() - b.vertex(b.edgeEnd(e)).point.z()) > 24)
            vertical.push_back(e);
    b = blendEdges(b, vertical, rv, false);
    auto shell = [&](const Body &x, Vec3 z, BodyHistory *history = nullptr) {
        std::vector<FaceId> caps;
        if (!closed)
            caps.push_back(lid(x, z));
        return shellBody(x, caps, 2, history);
    };
    Body source = bottom(b, r);
    Vec3 z = up;
    if (pose == 1) {
        auto T = Transform3::rotation({3100, -2700, 950}, {.4, -.7, .55}, 1.31);
        source = transformBody(source, T);
        z = T.applyToVector(up);
    }
    if (pose == 2)
        source = mirrorBody(source, {}, {1, 0, 0});
    source = readBodyBinary(writeBodyBinary(source));
    BodyHistory history;
    auto out = shell(source, z, &history);
    double v = vol(out);
    FK_CHECK(checkBody(out, {true, true, true}).empty());
    FK_CHECK_NEAR(vol(readBodyBinary(writeBodyBinary(out))), v, 1e-7 * v);
    if (!angle) {
        double ref = integral(rv, r, 0, 25) - integral(rv, std::max(0., r - 2), 2, closed ? 21 : 23);
        FK_CHECK_NEAR(v, ref, 1e-7 * ref);
    }
    if (r <= 2) {
        auto reverse = bottom(shell(b, up), r);
        FK_CHECK_NEAR(v, vol(reverse), 1e-7 * v);
        std::set<int> origins;
        for (auto e : out.edges())
            for (auto link : history.origins(EntityKind::Edge, e.index))
                if (link.kind == EntityKind::Face && link.relation == HistoryRelation::Generated &&
                    source.face(FaceId{link.index}).surface->type() == SurfaceType::BSpline)
                    origins.insert(link.index);
        std::size_t splines = 0;
        for (auto f : source.faces())
            splines += source.face(f).surface->type() == SurfaceType::BSpline;
        FK_CHECK(origins.size() == (rv > 2 ? splines : 4u));
        if (!angle && rv > 2) {
            int arcs = 0;
            for (auto e : out.edges())
                for (auto link : history.origins(EntityKind::Edge, e.index))
                    if (link.kind == EntityKind::Face && origins.count(link.index) &&
                        out.edge(e).curve->type() == CurveType::Circle)
                        ++arcs;
            FK_CHECK(arcs == 4);
        }
    }
    // Ogni sponda superstite fra pezza e supporto conserva la tangenza.
    for (auto e : out.edges()) {
        const auto &edge = out.edge(e);
        auto a = edge.forward, b = edge.backward;
        auto spline = [&](FinId fin) { return out.face(out.finFace(fin)).surface->type() == SurfaceType::BSpline; };
        if (spline(a) == spline(b))
            continue;
        for (int k = 1; k <= 3; ++k) {
            const auto normal = [&](FinId i) {
                auto &f = out.face(out.finFace(i));
                auto uv = out.fin(i).pcurve->point(edge.range.lo + k * edge.range.length() / 4);
                return (f.sense ? 1. : -1.) * f.surface->normal(uv.x(), uv.y());
            };
            FK_CHECK(dot(normal(a), normal(b)) > 1. - 1.e-10);
        }
    }
    if (follow) {
        out = blendEdges(out, {nearestEdge(out, {30, 2, 2}, 1e-6)}, .5, false);
        out = booleanOperation(out, makeCylinder(Frame3({24, 20, 1}, up, {1, 0, 0}), 4, 12), BooleanOperation::Unite);
        out =
            booleanOperation(out, makeCylinder(Frame3({24, 20, -1}, up, {1, 0, 0}), 2, 16), BooleanOperation::Subtract);
        FK_CHECK(checkBody(out, {true, true, true}).empty());
        ExchangeBody item;
        item.name = "vaschetta";
        item.body = out;
        auto step = readStep(writeStep({item}));
        FK_CHECK(step.bodies.size() == 1);
    }
}
void profile(int shape, int pose) {
    const bool slot = shape == 0;
    Body b;
    if (slot) {
        b = makeBox(Frame3({0, -10, 0}, up, {1, 0, 0}), 60, 20, 25);
        for (double x : {0., 60.})
            b = booleanOperation(b, makeCylinder(Frame3({x, 0, 0}, up, {1, 0, 0}), 10, 25), BooleanOperation::Unite);
    } else {
        const std::vector<Vec2> polygon =
            shape == 1 ? std::vector<Vec2>{{0, 0}, {60, 0}, {60, 20}, {25, 20}, {25, 45}, {0, 45}}
                       : std::vector<Vec2>{{0, 0}, {60, 0}, {70, 25}, {40, 50}, {0, 40}};
        b = makePrism(Frame3(), polygon, {}, 25);
        int n = 0;
        for (auto p : polygon)
            b = blendEdges(b, {nearestEdge(b, {p.x(), p.y(), 12}, 1e-6)}, shape == 1 ? 5. : 4. + n++, false);
    }
    const Vec3 point = slot ? Vec3(30, 10, 25) : Vec3(30, 0, 0);
    auto blend = [&](const Body &x) { return blendEdges(x, {nearestEdge(x, point, 1e-6)}, 1., false); };
    auto source = blend(b);
    Vec3 z = slot ? -up : up;
    auto reverse = blend(shellBody(b, {lid(b, z)}, 2));
    if (pose == 1) {
        auto T = Transform3::rotation({3100, -2700, 950}, {.4, -.7, .55}, 1.31);
        source = transformBody(source, T);
        z = T.applyToVector(z);
    }
    if (pose == 2)
        source = mirrorBody(source, {}, {1, 0, 0});
    source = readBodyBinary(writeBodyBinary(source));
    auto out = shellBody(source, {lid(source, z)}, 2);
    FK_CHECK(checkBody(out, {true, true, true}).empty());
    FK_CHECK_NEAR(vol(out), vol(reverse), 1e-7 * vol(reverse));
}

void rings(int pose) {
    for (double r : {.5, 1., 1.998, 2., 2.002, 3.})
        for (double a : {0., -.03, .03})
            for (bool closed : {false, true})
                tray(6, r, closed, a, pose, pose == 0 && !closed && a == 0. && r == 1.);
    for (double rv : {1.5, 2.})
        tray(rv, 1, false, 0., pose);
    for (int shape = 0; shape < 3; ++shape)
        profile(shape, pose);
}
} // namespace
FK_TEST(ShellRingBase) { rings(0); }
FK_TEST(ShellRingPlaced) { rings(1); }
FK_TEST(ShellRingMirror) { rings(2); }

#include "fk_boolean.h"
#include "fk_shell.h"
#include "fk_history.h"
#include "fk_blend.h"
#include "fk_blend_contour.h"
#include "fk_body_check.h"
#include "fk_body_io.h"
#include "fk_draft.h"
#include "fk_mass.h"
#include "fk_pcurve.h"
#include "fk_primitives.h"
#include "fk_tessellate.h"
#include "fk_test.h"
#include "fk_transform.h"
#include <algorithm>
#include <cmath>

using namespace ForgeCad::Kernel;

namespace {
const Vec3 up(0, 0, 1);
const Transform3 rotation = Transform3::rotation({12, -23, 7}, {1, 2, .3}, .42);
const std::vector<Vec2> elbow{{0, 0}, {60, 0}, {60, 20}, {20, 20}, {20, 60}, {0, 60}};

// Integrale del flusso di (x-20+z*tan(a),0,0) sul tratto aggiunto.
// Sulla parete e sui due piani di chiusura il flusso è nullo.
// La normale della palla interpola le due normali unitarie.
// q segue la spina sul cilindro di raggio r0+r, limitato a z=22.
// Parametro v fra le normali del muro e del profilo.
double added(double a, double r0, double r, int n) {
    double c = std::cos(a), s = std::sin(a), T = std::tan(a), L = r0 + r, b = 22 - r0;
    Vec3 w(c, 0, s);
    auto point = [&](double t, double v, bool arc) {
        const double t0 = arc ? t : a;
        Vec3 m(0, std::cos(t0), std::sin(t0)), dm(0, -std::sin(t0), std::cos(t0));
        Vec3 h = (1 - v) * w + v * m, u = normalized(h);
        auto dif = [&](Vec3 delta) { return (delta - dot(delta, u) * u) / norm(h); };
        Vec3 dv = -r * dif(m - w);
        Vec3 dt = Vec3(-T * dm.z(), dm.y(), dm.z());
        if (arc)
            dt = L * dt - r * dif(v * dm);
        return std::pair<double, double>(b + L * m.z() - r * u.z(), r * (1 - dot(w, u)) / c * std::abs(cross(dv, dt).x()));
    };
    auto quad = [&](double end, auto fn) {
        double sum = 0;
        for (int i = 0; i < n; ++i)
            for (int j : {-2, -1, 1, 2}) {
                double x = std::abs(j) == 1 ? .3399810435848563 : .8611363115940526,
                       wt = std::abs(j) == 1 ? .6521451548625461 : .3478548451374538;
                sum += wt * fn((i + .5 + std::copysign(.5 * x, j)) * end / n);
            }
        return sum * .5 * end / n;
    };
    return quad(1., [&](double v) {
        double lo = a, hi = kPi / 2;
        for (int j = 0; j < 57; ++j) {
            double t = (lo + hi) / 2;
            if (point(t, v, true).first >= 22)
                hi = t;
            else
                lo = t;
        }
        auto on = point(a, v, false);
        return on.first / c * on.second + quad(lo - a, [&](double q) { return point(a + q, v, true).second; });
    });
}

double exactVolume(double a, double r0, double r) {
    constexpr double h = 22.;
    const double t = std::tan(a);
    // Area della L alla quota z = (60-2zt)^2 - 40^2.
    const double prism = h * (2000. - 120. * h * t + 4. * h * h * t * t / 3.);
    const double segment = r0 * r0 * ((1. - std::sin(a)) / std::cos(a) - .5 * (kPi / 2 - a));
    return prism - 40. * segment + added(a, r0, r, 24);
}

void verifyCap(const Body &body, const Transform3 &pose, double expected) {
    const auto issues = checkBody(body, {true, true, true});
    FK_CHECK(issues.empty());
    const double volume = massProperties(body, 1e-9).volume;
    FK_CHECK_NEAR(volume, expected, .0005);
    TessellationOptions options;
    options.deflection = .005;
    const auto mesh = tessellate(body, options);
    const auto local = pose.inverted();
    double height = 0., sum = 0.;
    for (const auto &f : mesh.faces) {
        for (auto p : f.points)
            height = std::max(height, local.applyToPoint(p).z());
        for (const auto &t : f.triangles)
            sum += dot(f.points[t[0]], cross(f.points[t[1]], f.points[t[2]]));
    }
    FK_CHECK_NEAR(height, 22., linearResolution());
    FK_CHECK_NEAR(sum / 6., volume, volume * 4e-5);
    // I due appoggi della pezza terminale devono rimanere G1.
    bool terminal = false;
    for (auto f : body.faces()) {
        const auto &face = body.face(f);
        if (face.surface->type() != SurfaceType::BSpline)
            continue;
        bool wall = false, round = false;
        for (auto fin : body.loopFins(face.loops.front())) {
            const auto &adj = body.face(body.finFace(body.otherFin(fin)));
            if (adj.surface->type() == SurfaceType::Cylinder) {
                round = true;
                FK_CHECK(smoothBlendEdge(body, body.fin(fin).edge));
            }
            if (adj.surface->type() == SurfaceType::Plane &&
                std::abs(dot(adj.surface->normal(0, 0), pose.applyToVector(up))) < .5) {
                wall = true;
                FK_CHECK(smoothBlendEdge(body, body.fin(fin).edge));
            }
        }
        terminal |= wall && round;
    }
    FK_CHECK(terminal);
}
} // namespace

FK_TEST(ReentrantContactBeforeTangentCap) {
    for (double degrees : {0., .5, 1., 3., -1., -3.}) {
        const double a = degrees * kPi / 180., t = std::tan(a);
        auto base = makePrism(Frame3(), elbow, {}, 22);
        if (degrees)
            base = draftFaces(base, draftSideFaces(base, up), {}, up, a);
        for (double r0 : {1., 3.}) {
            auto b = blendEdges(base, {nearestEdge(base, {45, 20 - 22 * t, 22}, 1e-6)}, r0, false);
            for (double r : {1., 2., 4.}) {
                for (bool rotated : {false, true}) {
                    const auto pose = rotated ? rotation : Transform3();
                    const auto source = rotated ? readBodyBinary(writeBodyBinary(transformBody(b, pose))) : b;
                    const auto edge = nearestEdge(source, pose.applyToPoint({20 - 8 * t, 20 - 8 * t, 8}), 1e-6);
                    const auto result = blendEdges(source, {edge}, r, false, nullptr, true);
                    verifyCap(readBodyBinary(writeBodyBinary(result)), pose, exactVolume(a, r0, r));
                }
            }
        }
    }
}

FK_TEST(SingleContourInteriorCrossing) {
    const std::vector<Vec3> vertices{{0, 0, 0}, {6, 0, 0}, {0, 3, 0}, {4, 3, 0}};
    std::vector<Body::BuildEdge> edges;
    Body::BuildFace face;
    face.surface = std::make_shared<Plane>(Frame3());
    face.loops.emplace_back();
    for (int i = 0; i < 4; ++i) {
        const int j = (i + 1) % 4;
        const Vec3 delta = vertices[j] - vertices[i];
        edges.push_back({i, j, std::make_shared<Line<3>>(vertices[i], delta), {0, norm(delta)}, 0});
        face.loops.front().push_back({i, true, nullptr, 0});
    }
    auto sheet = Body::buildSheet(vertices, edges, {face});
    FK_CHECK(computePCurves(sheet) == 0);
    const auto issues = checkBody(sheet, {true, true});
    FK_CHECK(issues.size() == 1 && issues.front().code == CheckCode::LoopsCross);
}

FK_TEST(SingleContourAdjacentSecondCrossing) {
    // Il segmento e l'arco sono consecutivi in (0,0), ma si incrociano
    // di nuovo in (4,0). La sola adiacenza non giustifica l'esclusione.
    const std::vector<Vec3> vertices{{6, 0, 0}, {0, 0, 0}, {2, 2, 0}};
    const Vec3 last = vertices[0] - vertices[2];
    const std::vector<Body::BuildEdge> edges{
        {0, 1, std::make_shared<Line<3>>(vertices[0], Vec3(-1, 0, 0)), {0, 6}, 0},
        {1, 2, std::make_shared<Circle<3>>(Vec3(2, 0, 0), Vec3(-1, 0, 0), Vec3(0, -1, 0), 2.),
         {0, 1.5 * kPi}, 0},
        {2, 0, std::make_shared<Line<3>>(vertices[2], last), {0, norm(last)}, 0}};
    Body::BuildFace face;
    face.surface = std::make_shared<Plane>(Frame3());
    face.loops = {{{0, true, nullptr, 0}, {1, true, nullptr, 0}, {2, true, nullptr, 0}}};
    auto sheet = Body::buildSheet(vertices, edges, {face});
    FK_CHECK(computePCurves(sheet) == 0);
    const auto issues = checkBody(sheet, {true, true});
    FK_CHECK(issues.size() == 1 && issues.front().code == CheckCode::LoopsCross);
}

static Body variant(int i, const Transform3 &pose) {
    const bool u = i == 1;

    std::vector<Vec2> q = {{0, 0}, {80, 0}, {80, 20}, {20, 20}, {i == 2 ? 8. : i == 3 ? 32. : 20., 60}, {0, 60}};
    if (u)
        q = {{0, 0}, {80, 0}, {80, 50}, {60, 50}, {60, 20}, {20, 20}, {20, 50}, {0, 50}};
    auto b = makePrism(Frame3(), q, {}, 22);
    auto side = [&](Vec3 n) {
        for (auto id : b.faces()) {
            auto &f = b.face(id);
            if (std::abs(dot(n, f.surface->point(0, 0) - Vec3(20, 20, 22))) < 1e-6 &&
                dot((f.sense ? 1. : -1.) * f.surface->normal(0, 0), n) > .99999)
                return id;
        }
        throw std::runtime_error("fianco assente");
    };
    if (i == 4)
        b = draftFaces(b, {side(up)}, {20, 0, 22}, {1, 0, 0}, .04);
    if (i == 5) {
        b = draftFaces(b, {side({1, 0, 0})}, {}, up, -.045);
        b = draftFaces(b, {side({0, 1, 0})}, {}, up, .035);
    }
    const double x = i == 5 ? 20 + 8 * std::tan(.045) : u ? 60 : 20, y = i == 5 ? 20 - 8 * std::tan(.035) : 20;
    const auto rim =
        nearestEdge(b, {45, i == 5 ? 20 - 22 * std::tan(.035) : 20., i == 4 ? 22 - 25 * std::tan(.04) : 22.}, 1e-6);
    b = blendEdges(b, {rim}, 3., false);
    b = readBodyBinary(writeBodyBinary(transformBody(b, pose)));
    auto vertical = nearestEdge(b, pose.applyToPoint({x, y, 8}), 1e-6);
    return blendEdges(b, {vertical}, 2., false);
}

FK_TEST(ReentrantDifferentSupports) {
    // Confronto con prolungamento locale della parete e taglio.
    // L lunga, U sul lato opposto, angoli acuto e ottuso, piano
    // inclinato e pareti sformate separatamente.
    const double volumes[] = {52703.66113735, 61542.28946794, 47414.32052161,
                              58000.66081595, 51742.90608236, 52647.82496487};
    for (int i = 0; i < 6; ++i)
        for (const auto &pose : {Transform3(), rotation}) {
            const auto result = variant(i, pose);
            FK_CHECK(checkBody(result, {true, true, true}).empty());
            FK_CHECK_NEAR(massProperties(result, 1e-9).volume, volumes[i], .0005);
            for (auto v : result.vertices()) {
                const Vec3 p = pose.inverted().applyToPoint(result.vertex(v).point);
                FK_CHECK(p.z() <= 22. - (i == 4 ? (p.x() - 20.) * std::tan(.04) : 0.) + linearResolution());
            }
        }
}

namespace {
// La sezione parallela alla quota z è A-P*d+pi*d^2, finché
// il percorso dei centri rimane regolare. Integra i due tratti.
double beltVolume(bool u, double rv, double rt, double a) {
    const double area = (u ? 3168. : 2000.) - (4. - kPi) * rv * rv;
    const double perimeter = (u ? 312. : 240.) - (u ? 8. : 6.) * (2. - kPi / 2) * rv;
    const double k = std::tan(a), s = std::sin(a);
    const double d = (22 - rt) * k + rt / std::cos(a);
    const double rim = rt * (1 - s), m = 22 - rim;
    const double segment = rt * rt * (kPi / 2 - a - s * std::cos(a)) / 2;
    const double first = k * m * m / 2 + d * rim - segment;
    const double second =
        k * k * m * m * m / 3 + d * d * rim - 2 * d * segment + rt * rt * rim - rt * rt * rt * (1 - s * s * s) / 3;
    return 22 * area - perimeter * first + kPi * second;
}

Body rounded(bool u, double rv, double rt) {
    const auto q = u ? std::vector<Vec2>{{0, 0}, {80, 0}, {80, 50}, {56, 50}, {56, 24}, {24, 24}, {24, 50}, {0, 50}} : elbow;
    auto b = makePrism(Frame3(), q, {}, 22);
    std::vector<EdgeId> vertical;
    for (auto p : q)
        vertical.push_back(nearestEdge(b, {p.x(), p.y(), 8}, 1e-6));
    b = blendEdges(b, vertical, rv, false);
    return blendEdges(b, {nearestEdge(b, {30, 0, 22}, 1e-6)}, rt, false);
}
} // namespace
FK_TEST(ConicalDraftOfCompleteRim) {
    for (bool u : {false, true})
        for (const auto &pose : {Transform3(), rotation}) {
            const auto axis = pose.applyToVector(up);
            const auto source = readBodyBinary(writeBodyBinary(transformBody(rounded(u, 5., 3.), pose)));
            for (double a : {-kPi / 180, kPi / 180}) {
                const auto body = draftFaces(source, draftSideFaces(source, axis), pose.applyToPoint({}), axis, a);
                FK_CHECK(checkBody(body, {true, true, true}).empty());
                FK_CHECK_NEAR(massProperties(body, 1e-9).volume, beltVolume(u, 5., 3., a), .0005);
                int contacts = 0;
                for (auto e : body.edges()) {
                    const auto &edge = body.edge(e);
                    const auto a = body.face(body.finFace(edge.forward)).surface->type();
                    const auto b = body.face(body.finFace(edge.backward)).surface->type();
                    if (a == SurfaceType::Plane && b == SurfaceType::Plane)
                        continue;
                    if (smoothBlendEdge(body, e))
                        ++contacts;
                }
                FK_CHECK(contacts >= (u ? 8 : 6) * 4);
            }
        }
}

// Il singolo bordo selezionato dopo lo sformo non si propaga
// attraverso il cilindro obliquo il cui offset si annulla.
int sharpTopSides(const Body &b, Vec3 axis) {
    int count = 0;
    for (auto e : b.edges()) {
        const auto &edge = b.edge(e);
        const auto &a = b.face(b.finFace(edge.forward)), &c = b.face(b.finFace(edge.backward));
        if (a.surface->type() != SurfaceType::Plane || c.surface->type() != SurfaceType::Plane)
            continue;
        const auto top = [&](const Face &f) {
            return (f.sense ? 1. : -1.) * dot(f.surface->normal(0, 0), axis) > 1. - angularResolution();
        };
        const auto side = [&](const Face &f) {
            return std::abs(std::abs(dot(f.surface->normal(0, 0), axis)) - std::sin(kPi / 180)) < angularResolution();
        };
        if ((top(a) && side(c)) || (top(c) && side(a)))
            ++count;
    }
    return count;
}

FK_TEST(DraftSingleEdgeAndWholeRimDiffer) {
    const double a = kPi / 180;
    auto b = makePrism(Frame3(), elbow, {}, 22);
    b = draftFaces(b, draftSideFaces(b, up), {}, up, a);
    std::vector<EdgeId> vertical;
    for (auto p : elbow)
        vertical.push_back(nearestEdge(b, {p.x(), p.y(), 8}, .25));
    b = blendEdges(b, vertical, 3., false);
    b = blendEdges(b, {nearestEdge(b, {30, 22 * std::tan(a), 22}, 1e-6)}, 3., false);
    FK_CHECK_NEAR(massProperties(b, 1e-9).volume, 42721.9335, .0005);
    FK_CHECK(sharpTopSides(b, up) == 5);
}

FK_TEST(DraftRimOrderAndCollapse) {
    const double a = kPi / 180;
    for (auto item : {std::array<double, 3>{5., 3., 42111.4777}, {3., 3., 42403.578315595}, {3., 4., 42645.1621}}) {
        const auto input = rounded(false, item[0], item[1]);
        for (const auto &pose : {Transform3(), rotation}) {
            const auto source = readBodyBinary(writeBodyBinary(transformBody(input, pose)));
            const auto axis = pose.applyToVector(up);
            const auto chosen = draftSideFaces(source, axis);
            const auto body = draftConstantRadius(source, chosen, pose.applyToPoint({}), axis, a);
            FK_CHECK(checkBody(body, {true, true, true}).empty());
            FK_CHECK_NEAR(massProperties(body, 1e-9).volume, item[2], .0005);
            FK_CHECK(sharpTopSides(body, axis) == (item[1] > item[0] ? 5 : 0));
            if (item[0] == item[1])
                FK_CHECK_THROWS(draftFaces(source, chosen, pose.applyToPoint({}), axis, a));
        }
    }
    const double limit = 19 * std::tan(a) + 3 / std::cos(a);
    for (double delta : {-.001, .001}) {
        const auto source = rounded(false, limit + delta, 3.);
        const auto sides = draftSideFaces(source, up);
        if (delta < 0) {
            FK_CHECK_THROWS(draftFaces(source, sides, {}, up, a));
        } else {
            const auto body = draftFaces(source, sides, {}, up, a);
            FK_CHECK_NEAR(massProperties(body, 1e-9).volume, beltVolume(false, limit + delta, 3., a), .0005);
        }
    }
}

namespace {
// Volume esatto prima della sottrazione della cavità. A quota z
// la sezione del foro obliquo è un'ellisse. Integra i due segmenti
// tagliati dai piani della nervatura, anche quando il secondo appare.
double ribVolume(double t) {
    const double prism = ((87-2*t)*(66-2*t)-(49+2*t)*35)*(36-t);
    const double rib = (3.6-2*t)*((49+2*t)*(22-2*t)+(61-2*t)*5);
    const double r=2.4+t, slope=.36/.94, ry=r*std::hypot(1.,slope);
    const auto segment = [&](double y) {
        const double s=std::min(1.,(38+(24+t)*slope-y)/ry);
        const double b=1-s*s;
        return (-s*std::acos(s)+std::sqrt(b)*(1-b/3))*ry/slope*r*r*norm(Vec3(.33,.36,.94))/.94;
    };
    return prism + rib - segment(46.1 - t) + segment(42.5 + t);
}
} // namespace
FK_TEST(ObliqueNotchThroughOffsetRib) {
    const Vec3 x(1, 0, 0);
    auto b = makePrism(Frame3(), {{0, 0}, {87, 0}, {87, 66}, {68, 66}, {68, 31}, {19, 31}, {19, 66}, {0, 66}}, {}, 36.);
    b = booleanOperation(b, makeBox(Frame3({13, 42.5, 14}, up, x), 61, 3.6, 27), BooleanOperation::Unite);
    b = booleanOperation(b, makeCylinder(Frame3({44, 38, -10}, normalized(Vec3(.33, .36, .94)), x), 2.4, 110),
                         BooleanOperation::Subtract);
    const double s = .36 / .94, c = std::hypot(1., s);
    const double first = (38 + 24 * s - 42.5 - 2.4 * c) / (1 - s + c);
    for (const auto &pose : {Transform3(), rotation}) {
        const auto source = readBodyBinary(writeBodyBinary(transformBody(b, pose)));
        FaceId opening, hole;
        for (auto f : source.faces()) {
            const auto &face = source.face(f);
            if (face.surface->type() == SurfaceType::Cylinder)
                hole = f;
            if (face.surface->type() == SurfaceType::Plane &&
                std::abs(dot(face.surface->point(0, 0) - pose.applyToPoint({}), pose.applyToVector(up))) <
                    linearResolution() &&
                std::abs(dot(face.surface->normal(0, 0), pose.applyToVector(up))) > .999)
                opening = f;
        }
        FK_CHECK_NEAR(massProperties(source, 1e-9).volume, ribVolume(0), .0005);
        for (double t : {1., first - .001, first + .001, 1.5}) {
            BodyHistory history;
            auto out = shellBody(source, {opening}, t, &history);
            auto result = readBodyBinary(writeBodyBinary(out));
            FK_CHECK(checkBody(result, {true, true, true}).empty());
            FK_CHECK_NEAR(massProperties(result, 1e-9).volume, ribVolume(0) - ribVolume(t), .0005);
            bool original = false, offset = false;
            for (auto f : out.faces()) {
                auto cylinder = dynamic_cast<const CylindricalSurface *>(out.face(f).surface.get());
                if (!cylinder)
                    continue;
                for (auto link : history.origins(EntityKind::Face, f.index))
                    if (link.kind == EntityKind::Face && link.index == hole.index) {
                        original |= std::abs(cylinder->radius() - 2.4) < linearResolution();
                        offset |= std::abs(cylinder->radius() - (2.4 + t)) < linearResolution();
                    }
            }
            FK_CHECK(original && offset);
        }
    }
}

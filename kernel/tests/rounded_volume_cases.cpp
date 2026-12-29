#include "rounded_volume_reference.h"
#include "fk_blend.h"
#include "fk_body_check.h"
#include "fk_body_io.h"
#include "fk_boolean.h"
#include "fk_draft.h"
#include "fk_mass.h"
#include "fk_precision.h"
#include "fk_primitives.h"
#include "fk_shell.h"
#include "fk_tessellate.h"
#include "fk_transform.h"
#include <charconv>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace ForgeCad::Kernel;
using rounded::Cfg;

void require(bool ok, const char *why) {
    if (!ok)
        throw std::runtime_error(why);
}

struct Case {
    Cfg c;
    Transform3 pose;
    double thickness;
    bool open;
};

Case generate(bool shell, unsigned seed) {
    std::mt19937 g(seed * 104729u + 17u);
    auto draw = [&](double a, double b) { return a + (b - a) * (g() / 4294967296.); };
    Cfg c{};
    c.X = draw(20, 40);
    c.Y = draw(20, 40);
    c.H = draw(14, 28);
    c.R = draw(.3, 3);
    c.Rv = g() % 2 ? c.R : draw(.3, 3);
    c.z0 = g() % 3 ? 0. : draw(-4, c.H + 4);
    c.a = draw(1, 12) * kPi / 180.;
    if (!(g() % 2))
        c.a = -c.a;
    c.pocket = !shell && g() % 3 == 0;
    const auto mode = g() % 4;
    for (int i = 0; i < 4; ++i) {
        c.top[i] = !c.pocket && g() % 3 == 0;
        c.bot[i] = g() % (c.pocket ? 2 : 4) == 0;
        c.ver[i] = mode && g() % 3 == 0;
    }
    if (mode == 2) {
        int i = g() % 2, j = g() % 2;
        c.ver[2 * i + j] = true;
        auto side = c.pocket || g() % 4 == 0 ? c.bot : c.top;
        side[i] = true;
        side[2 + j] = false;
    }
    bool any = false;
    for (int i = 0; i < 4; ++i)
        any |= c.top[i] || c.bot[i];
    if (!any)
        (c.pocket ? c.bot : c.top)[g() % 4] = true;

    // Ordine esplicito delle estrazioni di rb e sh5 compilati con GCC.
    double angle = draw(.2, 3);
    double z = draw(.1, 1), y = draw(-1, 1), x = draw(-1, 1);
    double pz = draw(-60, 60), py = draw(-60, 60), px = draw(-60, 60);
    auto pose = Transform3::rotation({px, py, pz}, {x, y, z}, angle);
    c.verticalFirst = c.Rv != c.R && g() % 2;
    double thickness = shell ? draw(.3, 2.5) : 0.;
    return {c, pose, thickness, shell && g() % 3 != 0};
}

// Appartenenza al segmento rettilineo, con ascissa interna e direzione
// prescritta. Zero o più di una corrispondenza rendono il test non valido.
EdgeId segment(const Body &b, Vec3 point, Vec3 axis) {
    EdgeId match;
    for (auto id : b.edges()) {
        const auto &e = b.edge(id);
        if (e.curve->type() != CurveType::Line)
            continue;
        auto p = e.curve->point(e.range.lo), q = e.curve->point(e.range.hi);
        if (norm(cross(normalized(q - p), axis)) > angularResolution() ||
            norm(cross(point - p, axis)) > linearResolution() || dot(point - p, axis) * dot(point - q, axis) >= 0.)
            continue;
        require(!match.valid(), "spigolo ambiguo");
        match = id;
    }
    require(match.valid(), "spigolo assente");
    return match;
}

Body blank(const Cfg &c) {
    Body b = makeBox(Frame3(), c.X, c.Y, c.H);
    if (c.pocket) {
        auto stock = makeBox(Frame3({-10, -10, -8}, {0, 0, 1}, {1, 0, 0}), c.X + 20, c.Y + 20, c.H + 8);
        b = booleanOperation(stock, b, BooleanOperation::Subtract);
    }
    auto round = [&](bool horizontal, bool vertical, double radius) {
        std::vector<EdgeId> ids;
        if (horizontal)
            for (int i = 0; i < 4; ++i) {
                Vec3 p = i < 2 ? Vec3(i * c.X, c.Y / 2, 0) : Vec3(c.X / 2, (i - 2) * c.Y, 0);
                Vec3 axis = i < 2 ? Vec3(0, 1, 0) : Vec3(1, 0, 0);
                if (c.top[i])
                    ids.push_back(segment(b, p + Vec3(0, 0, c.H), axis));
                if (c.bot[i])
                    ids.push_back(segment(b, p, axis));
            }
        if (vertical)
            for (int i = 0; i < 4; ++i)
                if (c.ver[i])
                    ids.push_back(segment(b, {i / 2 ? c.X : 0., i % 2 ? c.Y : 0., c.H / 2}, {0, 0, 1}));
        if (!ids.empty())
            b = blendEdges(b, ids, radius, false);
    };
    if (c.R == c.Rv)
        round(true, true, c.R);
    else {
        if (c.verticalFirst)
            round(false, true, c.Rv);
        round(true, false, c.R);
        if (!c.verticalFirst)
            round(false, true, c.Rv);
    }
    return b;
}

void tangency(const Body &b, bool equal) {
    int checked = 0;
    for (auto id : b.edges()) {
        const auto &e = b.edge(id);
        auto type = [&](FinId f) { return b.face(b.finFace(f)).surface->type(); };
        auto x = type(e.forward), y = type(e.backward);
        auto round = [](SurfaceType t) { return t == SurfaceType::Cylinder || t == SurfaceType::Cone; };
        // Generatrici di contatto, più i tre lati delle calotte a raggi uguali.
        // L'intersezione trasversale fra cilindro e cono non richiede G1.
        if (!((x == SurfaceType::Plane && round(y)) || (y == SurfaceType::Plane && round(x))) ||
            e.curve->type() != CurveType::Line) {
            if (!equal || !((x == SurfaceType::BSpline && round(y)) || (y == SurfaceType::BSpline && round(x))))
                continue;
        }
        for (double s : {.25, .5, .75}) {
            double t = e.range.lo + s * e.range.length();
            auto normal = [&](FinId f) {
                const auto &face = b.face(b.finFace(f));
                require(bool(b.fin(f).pcurve), "curva parametrica mancante");
                const auto uv = b.fin(f).pcurve->point(t);
                return (face.sense ? 1. : -1.) * face.surface->normal(uv.x(), uv.y());
            };
            require(distance(normal(e.forward), normal(e.backward)) <= linearResolution(), "contatto non tangente");
        }
        ++checked;
    }
    require(checked > 0, "nessun contatto verificato");
}

double measure(const Case &test, const Body &src, bool rotated) {
    const auto &c = test.c;
    const auto pose = rotated ? test.pose : Transform3();
    auto b = rotated ? readBodyBinary(writeBodyBinary(transformBody(src, pose))) : src;
    auto up = pose.applyToVector({0, 0, 1});
    auto inverse = pose.inverted();
    std::vector<FaceId> sides;
    for (auto id : draftSideFaces(b, up)) {
        if (c.pocket) {
            bool inner = false;
            for (auto f : b.loopFins(b.face(id).loops.front())) {
                auto p = inverse.applyToPoint(b.vertex(b.finStart(f)).point);
                if (p.x() > -5 && p.x() < c.X + 5 && p.y() > -5 && p.y() < c.Y + 5)
                    inner = true;
            }
            if (!inner)
                continue;
        }
        sides.push_back(id);
    }
    auto d = draftFaces(b, sides, pose.applyToPoint({0, 0, c.z0}), up, c.a);
    tangency(d, c.R == c.Rv);
    if (test.thickness > 0.) {
        std::vector<FaceId> remove;
        if (test.open)
            for (auto id : d.faces()) {
                const auto &f = d.face(id);
                if (f.surface->type() == SurfaceType::Plane &&
                    dot((f.sense ? 1. : -1.) * f.surface->normal(0, 0), up) > .999999)
                    remove.push_back(id);
            }
        require(!test.open || remove.size() == 1, "apertura non univoca");
        d = shellBody(d, remove, test.thickness);
    }
    if (rotated)
        d = readBodyBinary(writeBodyBinary(d));
    auto issues = checkBody(d, {true, true, true});
    if (!issues.empty())
        throw std::runtime_error(issues.front().message);
    require(d.shells().size() == (test.thickness > 0. && !test.open ? 2u : 1u), "numero di gusci");
    double v = massProperties(d, 1e-10).volume;
    require(std::isfinite(v) && v > 0., "volume non valido");
    TessellationOptions options;
    options.threads = 1;
    auto mesh = tessellate(d, options);
    double mv = 0.;
    for (const auto &f : mesh.faces)
        for (auto tri : f.triangles)
            mv += dot(f.points[tri[0]], cross(f.points[tri[1]], f.points[tri[2]])) / 6.;
    require(!mesh.failedFaces && std::abs(v - mv) <= .01 * v, "mesh incoerente");
    return v;
}

void compare(const Case &test, const std::string &name, double relative) {
    const double reference = rounded::volume(test.c, test.thickness, test.open);
    const double coarse = rounded::volume(test.c, test.thickness, test.open, 24);
    require(std::isfinite(reference) && reference > 0. && std::abs(reference - coarse) <= 1e-10 * reference,
            "riferimento non convergente");
    const auto src = blank(test.c);
    const double a = measure(test, src, false), b = measure(test, src, true);
    std::cout << name << ' ' << std::setprecision(17) << reference << ' ' << a << ' ' << b << std::endl;
    require(std::abs(a - reference) <= relative * reference && std::abs(b - reference) <= relative * reference,
            "volume fuori soglia");
}

void controls() {
    // Calotta sferica e offset, integrale esatto delle sezioni circolari.
    for (double R : {.3, 1., 2., 3., 5.}) {
        Cfg c{30, 25, 20, R, R, 0, 0, {}, {}, {}, false, false};
        for (double q : {0., .01, .5, .9, .99, .999})
            for (bool up : {false, true}) {
                double t = R * q, ref = (1 - rounded::pi / 4) * 2. / 3. * std::pow(R - t, 3);
                require(std::abs(rounded::flux(c, up, t, 48) - ref) < 1e-10, "offset sferico");
            }
    }
    // Limite della radice fisica al labbro e collasso del cilindro interno.
    Cfg c{30, 25, 20, 2, 2, 0, 4 * kPi / 180., {true}, {true}, {}, false, false};
    const auto pose = Transform3::rotation({15, 7, -4}, {1, -2, 3}, .8);
    for (bool open : {true, false})
        for (double dt : {-.001, .001}) {
            const double t = c.R * (open ? 1 - std::sin(c.a) : 1.) + dt;
            compare({c, pose, t, open}, open ? "labbro" : "collasso", 1e-9);
        }
}

void run(const std::string &id, bool referenceOnly, double relative) {
    bool shell = id.compare(0, 3, "sh:") == 0;
    require(shell || id.compare(0, 3, "rb:") == 0, "atteso rb:seme o sh:seme");
    unsigned seed = 0;
    auto end = id.data() + id.size();
    auto result = std::from_chars(id.data() + 3, end, seed);
    require(result.ec == std::errc{} && result.ptr == end && seed < (shell ? 3000u : 4200u), "seme non valido");
    auto test = generate(shell, seed);

    if (referenceOnly) {
        std::cout << id << ' ' << std::setprecision(17) << rounded::volume(test.c, test.thickness, test.open) << '\n';
        return;
    }
    compare(test, (shell ? "sh " : "rb ") + std::to_string(seed), relative);
}
} // namespace

int main(int argc, char **argv) {
    std::vector<std::string> ids(argv + 1, argv + argc);
    bool referenceOnly = !ids.empty() && ids.front() == "--reference";
    if (referenceOnly)
        ids.erase(ids.begin());
    if (referenceOnly && ids.empty())
        return 2;
    const bool regression = ids.empty();
    if (regression)
        controls();
    if (regression)
        ids = {"rb:3656", "rb:142", "rb:2426", "rb:1774", "rb:1809", "rb:2288", "rb:2411", "rb:3441",
               "rb:911", "rb:23",   "rb:1676", "sh:21",   "sh:24",   "sh:26",   "sh:34",
               "sh:37",  "sh:101",  "sh:1370", "sh:1591", "sh:2110", "sh:703",  "sh:1689"};
    int errors = 0;
    for (const auto &id : ids)
        try {
            run(id, referenceOnly, regression ? 1e-9 : 1e-7);
        } catch (const std::exception &e) {
            std::cerr << id << " " << e.what() << '\n';
            ++errors;
        }
    return errors ? 1 : 0;
}

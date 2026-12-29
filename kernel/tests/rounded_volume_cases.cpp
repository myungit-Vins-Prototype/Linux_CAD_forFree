#include "rounded_volume_reference.h"
#include "fk_blend.h"
#include "fk_body_check.h"
#include "fk_body_io.h"
#include "fk_boolean.h"
#include "fk_draft.h"
#include "fk_draft_triangle.h"
#include "fk_bspline_surface.h"
#include "fk_history.h"
#include "fk_surface_algo.h"
#include "fk_mass.h"
#include "fk_precision.h"
#include "fk_primitives.h"
#include "fk_shell.h"
#include "fk_tessellate.h"
#include "fk_transform.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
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
    int innerTriangles = -1;
    bool triangleOnTop = false;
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
    return {c, pose, thickness, shell && g() % 3 != 0, shell && seed == 3285 ? 1 : -1};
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

// I campioni di Svuota sono scatole convesse. La normale esterna
// guarda in direzione opposta al centro, quella della cavità verso il
// centro. Sul labbro aperto due pareti di verso diverso si tagliano
// e non hanno obbligo di tangenza.
void channelContacts(const Case &test, const Body &body, const Transform3 &pose, bool shelled) {
    const auto &c = test.c;
    if (c.pocket || c.verticalFirst || !(c.Rv < c.R) || !(test.thickness > 0.))
        return;
    bool expected = false;
    for (int i = 0; i < 4; ++i)
        if (c.ver[i])
            expected |= c.top[i / 2] || c.top[2 + i % 2] || c.bot[i / 2] || c.bot[2 + i % 2];
    if (!expected)
        return;
    const auto center = pose.applyToPoint({.5 * c.X, .5 * c.Y, .5 * c.H});
    int contacts = 0;
    for (auto id : body.faces()) {
        const auto &patch = body.face(id);
        if (patch.surface->type() != SurfaceType::BSpline)
            continue;
        int cylinders = 0, cones = 0;
        for (auto loop : patch.loops)
            for (auto use : body.loopFins(loop)) {
                const auto &fin = body.fin(use);
                const auto &edge = body.edge(fin.edge);
                const auto &support = body.face(body.finFace(body.otherFin(use)));
                auto type = support.surface->type();
                require(type == SurfaceType::Plane || type == SurfaceType::Cylinder || type == SurfaceType::Cone,
                        "appoggio del canale inatteso");
                cylinders += type == SurfaceType::Cylinder;
                cones += type == SurfaceType::Cone;
                require(bool(fin.pcurve), "rifilo del canale assente");
                for (int i = 1; i < 100; ++i) {
                    const double t = edge.range.lo + edge.range.length() * i / 100.;
                    const Vec2 uv = fin.pcurve->point(t);
                    const Vec3 point = patch.surface->point(uv.x(), uv.y());
                    // Con un piccolo raggio residuo una pcurve approssimata
                    // può spostare la normale. Verificare l'appoggio adiacente
                    // nello stesso punto della pezza, senza cercare altri bordi.
                    const auto q = projectPoint(*support.surface, point);
                    require(distance(point, edge.curve->point(t)) <= linearResolution() &&
                                q.distance <= linearResolution(),
                            "rifilo del canale fuori supporto");
                    const auto a = (patch.sense ? 1. : -1.) * patch.surface->normal(uv.x(), uv.y());
                    const auto b = (support.sense ? 1. : -1.) * support.surface->normal(q.u, q.v);
                    if (shelled && test.open && dot(a, point - center) * dot(b, point - center) < 0.)
                        continue;
                    require(distance(a, b) <= linearResolution(), "canale non tangente all'appoggio");
                    ++contacts;
                }
            }
        if (!shelled)
            require(cylinders >= 2 && cones >= 1, "canale senza contatti sul cono e sui cilindri");
    }
    require(contacts > 0, "nessun contatto del canale");
}

// q(v) = q0 - D v / (1 + beta v). Lo spessore taglia la guida
// soltanto tra le due soglie. Il controllo non usa la rete costruita
// dal kernel per determinare la quota o il parametro del polo.
struct TriangleRange {
    double q0, q1, first, last;
};

TriangleRange triangleRange(const Case &test) {
    const auto &c = test.c;
    const double s = std::sin(test.triangleOnTop ? c.a : -c.a), co = std::cos(c.a);
    const double dz = (test.triangleOnTop ? c.H - c.z0 : c.z0) - c.R;
    const double g = (c.R + dz * s - c.Rv * co) / (co * co), q0 = c.R - g;
    const double D = 2. * g * s / (1. + s), beta = D > 0. ? D / q0 : -D / g;
    const double q1 = q0 - D / (1. + beta);
    TriangleRange range{q0, q1, 0., 1.};
    if (std::min(q0, q1) < test.thickness && test.thickness < std::max(q0, q1)) {
        const double w = q0 - test.thickness;
        (D > 0. ? range.last : range.first) = w / (D - beta * w);
        require(range.first >= 0. && range.first < range.last && range.last <= 1., "intervallo del triangolo");
    }
    return range;
}

// Accoppiare le pezze solo tramite la genealogia. Il tratto superstite
// della parallela conserva la parametrizzazione della normale.
void triangleOffsets(const Body &before, const Body &after, const BodyHistory &history, const Case &test,
                     const Transform3 &pose) {
    const auto range = triangleRange(test);
    std::vector<int> parents;
    for (auto id : after.faces()) {
        const auto &face = after.face(id);
        const auto *patch = dynamic_cast<const BSplineSurface *>(face.surface.get());
        if (!patch)
            continue;
        const auto &links = history.origins(EntityKind::Face, id.index);
        require(links.size() == 1 && links.front().kind == EntityKind::Face, "origine del triangolo ambigua");
        const auto &link = links.front();
        if (link.relation == HistoryRelation::Same)
            continue;
        // Il labbro può anche contenere un canale quadrangolare,
        // distinto dalle giunzioni triangolari verificate qui.
        if (patch->vDegree() != detail::triangleChannelDegree) {
            bool mixed = false;
            for (auto mask : {test.c.top, test.c.bot})
                for (int i = 0; i < 4; ++i)
                    mixed |= test.c.ver[i] && (mask[i / 2] != mask[2 + i % 2]);
            require(mixed, "parallela non triangolare inattesa");
            continue;
        }
        const auto &source = before.face(FaceId(link.index));
        require(source.surface->type() == SurfaceType::BSpline && link.relation == HistoryRelation::Modified,
                "origine del triangolo interno");
        require(std::find(parents.begin(), parents.end(), link.index) == parents.end(), "parallela duplicata");
        parents.push_back(link.index);
        for (double u : {.1, .3, .5, .7, .9})
            for (double v : {.01, .25, .5, .75, .99}) {
                const double b = range.first + (range.last - range.first) * v;
                const auto p = source.surface->point(u, b);
                const auto n = (source.sense ? 1. : -1.) * source.surface->normal(u, b);
                const auto m = (face.sense ? 1. : -1.) * face.surface->normal(u, v);
                require(distance(p - test.thickness * n, face.surface->point(u, v)) <= linearResolution(),
                        "spessore della giunzione triangolare");
                require(norm(n + m) <= linearResolution(), "normali della parallela triangolare");
            }
        if (range.first == 0. && range.last == 1.)
            continue;
        const bool atEnd = range.last < 1.;
        const double root = atEnd ? range.last : range.first, poleV = atEnd ? 1. : 0.;
        const auto pole = patch->point(0., poleV);
        const auto &c = test.c;
        const double a = test.triangleOnTop ? c.a : -c.a;
        const double theta = a + 2. * std::atan(root * std::cos(a) / (1. + std::sin(a)));
        const double z = c.R - (c.R - test.thickness) * std::sin(theta);
        require(std::abs(pose.inverted().applyToPoint(pole).z() - (test.triangleOnTop ? c.H - z : z)) <= linearResolution(),
                "quota del polo della parallela");
        for (double u : {0., .25, .5, .75, 1.}) {
            const auto n = (source.sense ? 1. : -1.) * source.surface->normal(u, root);
            const auto p = source.surface->point(u, root) - test.thickness * n;
            require(distance(p, pole) <= linearResolution() && distance(pole, patch->point(u, poleV)) <= linearResolution(),
                    "polo della giunzione triangolare");
        }
        require(face.loops.size() == 1, "contorno della giunzione triangolare");
        int vertices = 0;
        for (auto fin : after.loopFins(face.loops.front()))
            vertices += distance(after.vertex(after.finStart(fin)).point, pole) <= linearResolution();
        require(vertices == 1, "polo senza vertice topologico univoco");
    }
    require(int(parents.size()) == test.innerTriangles, "numero di triangoli interni");
}

double measure(const Case &test, const Body &src, bool rotated, double before, double relative) {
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
        channelContacts(test, d, pose, false);
        require(checkBody(d, {true, true, true}).empty(), "sformo prima di Svuota non valido");
        require(std::abs(massProperties(d, 1e-10).volume - before) <= before * relative, "volume prima di Svuota");
        std::vector<FaceId> remove;
        if (test.open)
            for (auto id : d.faces()) {
                const auto &f = d.face(id);
                if (f.surface->type() == SurfaceType::Plane &&
                    dot((f.sense ? 1. : -1.) * f.surface->normal(0, 0), up) > .999999)
                    remove.push_back(id);
            }
        require(!test.open || remove.size() == 1, "apertura non univoca");
        BodyHistory history;
        auto result = shellBody(d, remove, test.thickness, &history);
        if (test.innerTriangles >= 0)
            triangleOffsets(d, result, history, test, pose);
        d = std::move(result);
        for (auto id : d.faces())
            require(!history.origins(EntityKind::Face, id.index).empty(), "faccia senza origine");
    }
    if (rotated)
        d = readBodyBinary(writeBodyBinary(d));
    if (test.thickness > 0.)
        channelContacts(test, d, pose, true);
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
    const double before = test.thickness > 0. ? rounded::volume(test.c, 0., false) : reference;
    const double a = measure(test, src, false, before, relative), b = measure(test, src, true, before, relative);
    std::cout << name << ' ' << std::setprecision(17) << reference << ' ' << a << ' ' << b << std::endl;
    require(std::abs(a - reference) <= relative * reference && std::abs(b - reference) <= relative * reference,
            "volume fuori soglia");
}

void triangleControls() {
    auto base = generate(true, 3449);
    base.innerTriangles = 1;
    compare(base, "sh 3449", 1e-9);
    auto mixed = generate(true, 3285);
    compare(mixed, "sh 3285", 1e-9);
    // A cavallo di entrambe le soglie, esigere il volume corretto e
    // il numero di parallele. Verificare anche la fascia più sottile.
    for (auto test : {base, mixed}) {
        const auto range = triangleRange(test);
        require(range.q0 > range.q1 + .002, "soglie del triangolo");
        if (!test.open)
            require(range.q1 > test.thickness, "triangolo iniziale regolare");
        else
            require(range.q1 < test.thickness && test.thickness < range.q0, "triangolo iniziale parziale");
        for (double t : {range.q1 - .001, range.q1 + .001, range.q0 - .001, range.q0 + .001,
                         range.q1 + .00001, range.q0 - .00001}) {
            test.thickness = t;
            test.innerTriangles = t < range.q0 ? 1 : 0;
            compare(test, test.open ? "soglia 3285" : "soglia 3449", 1e-9);
        }
    }
    // La legge crescente lascia una lente con due poli. Le due
    // soglie sono invertite e non rimane alcun arco sul cono.
    for (auto test : {base, mixed}) {
        test.c.a = -test.c.a;
        const auto range = triangleRange(test);
        require(range.q1 > range.q0 + .002, "soglie della lente");
        for (double t : {range.q0 + .001, .5*(range.q0 + range.q1), range.q1 - .001}) {
            test.thickness = t;
            compare(test, test.open ? "lente 3285" : "lente 3449", 1e-9);
        }
    }
    mixed.open = false;
    std::swap(mixed.c.bot, mixed.c.top);
    mixed.c.a = -mixed.c.a;
    mixed.c.z0 = mixed.c.H - mixed.c.z0;
    mixed.triangleOnTop = true;
    compare(mixed, "parziale invertito", 1e-9);
    for (int count = 1; count <= 4; ++count) {
        auto test = base;
        test.innerTriangles = count;
        auto &shape = test.c;
        for (int i = 0; i < 4; ++i) {
            shape.ver[i] = i < count;
            shape.bot[i] = true;
            shape.top[i] = false;
        }
        compare(test, "chiuso " + std::to_string(count), 1e-9);
        if (count == 4) {
            auto partial = test;
            partial.thickness = .97;
            compare(partial, "quattro arresti simultanei", 1e-9);
            partial.c.a = -partial.c.a;
            const auto range = triangleRange(partial);
            partial.thickness = .5*(range.q0 + range.q1);
            compare(partial, "quattro lenti simultanee", 1e-9);
        }
        test.open = true;
        compare(test, "aperto " + std::to_string(count), 1e-9);
        test.open = false;
        std::swap(shape.bot, shape.top);
        shape.a = -shape.a;
        shape.z0 = shape.H - shape.z0;
        test.triangleOnTop = true;
        compare(test, "invertito " + std::to_string(count), 1e-9);
    }
}

void controls() {
    triangleControls();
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
    compare(generate(true, 3211), "fuori matrice", 1e-9);
    // Ai due lati del collasso del cilindro propagato, a labbro aperto.
    for (double dt : {-.001, .001}) {
        auto test = generate(true, 109);
        test.thickness = test.c.Rv + dt;
        compare(test, "canale", 1e-9);
    }
}

void run(const std::string &id, bool referenceOnly, double relative) {
    bool shell = id.compare(0, 3, "sh:") == 0;
    require(shell || id.compare(0, 3, "rb:") == 0, "atteso rb:seme o sh:seme");
    unsigned seed = 0;
    auto end = id.data() + id.size();
    auto result = std::from_chars(id.data() + 3, end, seed);
    require(result.ec == std::errc{} && result.ptr == end && seed < (shell ? 3500u : 4200u), "seme non valido");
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
        ids = {"rb:3656", "rb:142",  "rb:2426", "rb:1774", "rb:1809", "rb:2288", "rb:2411", "rb:3441", "rb:911",
               "rb:23",   "rb:1676", "sh:21",   "sh:24",   "sh:26",   "sh:34",   "sh:37",   "sh:101",  "sh:1370",
               "sh:1591", "sh:2110", "sh:703",  "sh:1689", "sh:232",  "sh:1320", "sh:109",  "sh:14",   "sh:46",
               "sh:342",  "sh:2042", "sh:2196", "sh:1621", "sh:90",   "sh:75",   "sh:2192", "sh:2054", "sh:2613"};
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

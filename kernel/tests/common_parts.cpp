// Campagna dei sei pezzi comuni, derivata dalla sonda parti.cpp del 28/12.
// Il processo esterno registra anche crash e timeout, senza dipendenze POSIX.
#include "fk_blend.h"
#include "fk_body_check.h"
#include "fk_body_io.h"
#include "fk_boolean.h"
#include "fk_draft.h"
#include "fk_mass.h"
#include "fk_primitives.h"
#include "fk_shell.h"
#include "fk_tessellate.h"
#include "fk_transform.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
using namespace ForgeCad::Kernel;
using Rng = std::mt19937;
static double U(Rng &r, double a, double b) { return a + (b - a) * (r() / 4294967296.0); }
static int I(Rng &r, int a, int b) { return a + int(r() % unsigned(b - a + 1)); }
static double dt(const Vec3 &a, const Vec3 &b) { return a.x() * b.x() + a.y() * b.y() + a.z() * b.z(); }
static Vec3 cr(const Vec3 &a, const Vec3 &b) {
    return Vec3(a.y() * b.z() - a.z() * b.y(), a.z() * b.x() - a.x() * b.z(), a.x() * b.y() - a.y() * b.x());
}

static double meshVolume(const Tessellation &t) {
    double v = 0;
    for (auto &f : t.faces)
        for (auto &q : f.triangles)
            v += dt(f.points[q[0]], cr(f.points[q[1]], f.points[q[2]])) / 6;
    return v;
}
struct Out {
    std::string status, where, msg;
    double volume = 0;
    int faces = 0;
};
static Out verify(const Body &b, const std::string &where, double before, char kind) {
    Out o;
    o.where = where;
    o.faces = int(b.faces().size());
    auto is = checkBody(b, {true, true, true});
    if (!is.empty()) {
        o.status = "ROSSO-check";
        o.msg = is[0].message;
        return o;
    }
    o.volume = massProperties(b, 1e-9).volume;
    if (!(o.volume > 0) || !std::isfinite(o.volume)) {
        o.status = "ROSSO-volume";
        o.msg = std::to_string(o.volume);
        return o;
    }
    if (kind == 'S' && o.volume >= before) {
        o.status = "ROSSO-volume";
        o.msg = "svuotamento aumenta il volume";
        return o;
    }
    TessellationOptions opt;
    opt.deflection = .03;
    opt.threads = 1;
    auto t = tessellate(b, opt);
    if (t.failedFaces) {
        o.status = "ROSSO-mesh";
        o.msg = std::to_string(t.failedFaces) + " facce non triangolate";
        return o;
    }
    double mv = meshVolume(t);
    if (std::fabs(mv - o.volume) > .01 * o.volume) {
        o.status = "ROSSO-volmesh";
        o.msg = "B-rep " + std::to_string(o.volume) + " mesh " + std::to_string(mv);
        return o;
    }

    o.status = "ok";
    return o;
}

static FaceId topPlane(const Body &b, const Vec3 &o, const Vec3 &up, int sg) {
    double best = -1e99;
    FaceId t;
    for (auto f : b.faces()) {
        auto *p = dynamic_cast<const Plane *>(b.face(f).surface.get());
        if (!p)
            continue;
        if (std::fabs(std::fabs(dt(p->frame().zDir(), up)) - 1) > 1e-9)
            continue;
        double z = sg * dt(p->frame().origin() - o, up);
        if (z > best) {
            best = z;
            t = f;
        }
    }
    return t;
}
static std::vector<EdgeId> pick(const Body &b, const Transform3 &T, const std::vector<Vec3> &m) {
    std::vector<EdgeId> e;
    for (auto &q : m) {
        auto x = nearestEdge(b, T.applyToPoint(q), 1e-3);
        if (!x.valid())
            throw std::runtime_error("SONDA spigolo non trovato");
        bool d = false;
        for (auto y : e)
            d |= y.index == x.index;
        if (!d)
            e.push_back(x);
    }
    return e;
}
struct Result {
    std::string s, w, m, p;
    int n = 0;
    std::vector<double> volumes;
};
static Result part(int seed, int pose, bool extended) {
    Rng r(seed);
    int fam = seed % 6;
    Result o;
    std::string st = "base";
    Transform3 T = pose ? Transform3::rotation(Vec3(310, -270, 95), Vec3(.4, -.7, .55), 1.31)
                        : Transform3::rotation(Vec3(), Vec3(0, 0, 1), 0);
    Vec3 up = T.applyToVector(Vec3(0, 0, 1)), O = T.applyToPoint(Vec3());
    auto put = [&](Body b) { return pose ? readBodyBinary(writeBodyBinary(transformBody(b, T))) : b; };
    Body b;
    double prev = 0;
    auto ok = [&](Body n, char k) {
        auto q = verify(n, st, prev, k);
        if (q.status != "ok")
            throw std::logic_error(q.status + " " + q.msg);
        if ((k == 'U' && prev > 0 && q.volume < prev) || (k == 'C' && q.volume >= prev))
            throw std::logic_error("ROSSO-volume booleano");
        b = std::move(n);
        prev = q.volume;
        o.volumes.push_back(prev);
        ++o.n;
    };
    auto cy = [&](double x, double y, double z, double R, double h) {
        return put(makeCylinder(Frame3(Vec3(x, y, z), Vec3(0, 0, 1), Vec3(1, 0, 0)), R, h));
    };
    auto bx = [&](double x, double y, double z, double a, double c, double h) {
        return put(makeBox(Frame3(Vec3(x, y, z), Vec3(0, 0, 1), Vec3(1, 0, 0)), a, c, h));
    };
    auto U_ = [&](const Body &a, const Body &c) { return booleanOperation(a, c, BooleanOperation::Unite); };
    auto S_ = [&](const Body &a, const Body &c) { return booleanOperation(a, c, BooleanOperation::Subtract); };
    try {
        if (fam == 0) {
            double X = U(r, 60, 120), Y = U(r, 40, 80), H = U(r, 18, 35), a = U(r, .5, 3) * kPi / 180, Rv = U(r, 4, 9),
                   Rb = U(r, 1, 3.5), t = U(r, 1.2, 2.5); // guscio stampato
            ok(bx(0, 0, 0, X, Y, H), 'B');
            st = "1 sformo";
            ok(draftFaces(b, draftSideFaces(b, up), O, up, -a), 'D');
            double k = H / 2 * std::tan(a);
            st = "2 raccordo verticale";
            ok(blendEdges(b,
                          pick(b, T, {{-k, -k, H / 2}, {X + k, -k, H / 2}, {-k, Y + k, H / 2}, {X + k, Y + k, H / 2}}),
                          Rv, false),
               'R');
            st = "3 raccordo fondo";
            ok(blendEdges(b, pick(b, T, {{X / 2, 0, 0}}), Rb, false), 'R');
            st = "4 svuota";
            {
                char z[99];
                snprintf(z, 99, "Rverticali %.8g Rfondo %.8g sp %.8g %s", Rv, Rb, t, Rb <= t ? "R<=sp" : "R>sp");
                o.p = z;
            }
            ok(shellBody(b, {topPlane(b, O, up, 1)}, t), 'S');
            st = "5 torretta";
            double q = U(r, 2.5, 4);
            ok(U_(b, cy(X * .3, Y * .5, t * .5, q, H * .6)), 'U');
            st = "6 raccordo torretta";
            ok(blendEdges(b, pick(b, T, {{X * .3 + q, Y * .5, t}}), U(r, .3, 1), false), 'R');
            st = "7 foro torretta";
            ok(S_(b, cy(X * .3, Y * .5, t + 1, q * .5, H)), 'B');
            st = "8 nervatura";
            ok(U_(b, bx(X * .6, -0.4 * t, t * .5, U(r, .8, 1.5), Y + .8 * t, H * .35)), 'U');
            if (extended) {
                st = "9 seconda torretta";
                ok(U_(b, cy(X * .76, Y * .5, t * .5, q, H * .55)), 'U');
                st = "10 nervatura trasversale";
                ok(U_(b, bx(X * .3, Y * .5 - .65, t * .5, X * .46, 1.3, H * .3)), 'U');
                st = "11 ripresa foro";
                ok(S_(b, cy(X * .3, Y * .5, t + 1, q * .5, H)), 'C');
                st = "12 secondo foro";
                ok(S_(b, cy(X * .76, Y * .5, t + 1, q * .5, H)), 'C');
            }
        }
        if (fam == 1) {
            double R = U(r, 18, 35), H = U(r, 40, 90), t = U(r, 1, 3), a = U(r, .3, 3) * kPi / 180; // bicchiere
            ok(cy(0, 0, 0, R, H), 'B');
            st = "1 sformo";
            ok(draftFaces(b, draftSideFaces(b, up), O, up, -a), 'D');
            st = "2 raccordo fondo";
            double Rf = U(r, 1.5, 6);
            o.p = Rf <= t ? "R<=sp" : "R>sp";
            ok(blendEdges(b, pick(b, T, {{0, R, 0}}), Rf, false), 'R');
            st = "3 svuota";
            ok(shellBody(b, {topPlane(b, O, up, 1)}, t), 'S');
            double Rt = R + H * std::tan(a);
            st = "4 raccordo bordo";
            ok(blendEdges(b, pick(b, T, {{0, Rt, H}}), t * U(r, .2, .4), false), 'R');
            st = "5 manico";
            ok(U_(b, bx(R - t * .3, -3, H * .3, 14, 6, H * .3)), 'U');
            st = "6 finestra";
            ok(S_(b, bx(-R * 2, -4, H * .5, R * 1.5, 8, H * .2)), 'B');
        }
        if (fam == 2) {
            double X = U(r, 50, 90), Y = U(r, 30, 50), t = U(r, 5, 10), H = U(r, 30, 60); // staffa a L
            std::vector<Vec2> p{{0, 0}, {X, 0}, {X, t}, {t, t}, {t, H}, {0, H}};
            b = put(makePrism(Frame3(Vec3(0, Y, 0), Vec3(0, -1, 0), Vec3(1, 0, 0)), p, {}, Y));
            ok(b, 'B');
            st = "1 raccordo interno";
            double Ri = U(r, 2, t);
            ok(blendEdges(b, pick(b, T, {{t, Y / 2, t}}), Ri, false), 'R');
            st = "2 raccordo esterno";
            ok(blendEdges(b, pick(b, T, {{0, Y / 2, 0}}), std::min(Ri, t * .8), false), 'R');
            st = "3 fori base";
            ok(S_(b, cy(X * .7, Y * .3, -1, 3, t + 2)), 'B');
            ok(S_(b, cy(X * .7, Y * .7, -1, 3, t + 2)), 'B');
            st = "4 nervatura";
            ok(U_(b, put(makePrism(Frame3(Vec3(0, Y / 2 + 2, 0), Vec3(0, -1, 0), Vec3(1, 0, 0)),
                                   {{t * .5, t * .5}, {X * .5, t * .5}, {X * .5, t}, {t, H * .6}, {t * .5, H * .6}}, {},
                                   4))),
               'U');
            st = "5 raccordo angoli";
            ok(blendEdges(b, pick(b, T, {{X, 0, t / 2}, {X, Y, t / 2}}), U(r, 2, 8), false), 'R');
            st = "6 raccordo contorno alto";
            ok(blendEdges(b, pick(b, T, {{X, Y / 2, t}}), U(r, .5, 1.5), false), 'R');
        }
        if (fam == 3) {
            double R = U(r, 25, 45), h = U(r, 6, 12), q = U(r, 9, 14), H = U(r, 20, 40);
            int n = I(r, 3, 6); // flangia
            ok(cy(0, 0, 0, R, h), 'B');
            st = "1 mozzo";
            ok(U_(b, cy(0, 0, h / 2, q, H)), 'U');
            st = "2 raccordo mozzo";
            double f = U(r, 1, 3);
            ok(blendEdges(b, pick(b, T, {{0, q, h}}), f, false), 'R');
            st = "3 foro centrale";
            ok(S_(b, cy(0, 0, -1, q * .55, H + h + 5)), 'B');
            st = "4 fori";
            double pr = (R + q + f) / 2;
            for (int i = 0; i < n; ++i)
                ok(S_(b, cy(pr * cos(2 * kPi * i / n + .1), pr * sin(2 * kPi * i / n + .1), -1,
                            U(r, 1.5, (R - q - f) / 2 - .8), h + 2)),
                   'B');
            st = "5 raccordo esterno";
            ok(blendEdges(b, pick(b, T, {{0, R, h}, {0, R, 0}}), U(r, .5, 1.5), false), 'R');
            st = "6 cava";
            ok(S_(b, bx(0, -2, -1, q * .75, 4, H + h + 5)), 'B');
        }
        if (fam == 4) {
            double X = U(r, 50, 90), Y = U(r, 40, 60), H = U(r, 20, 30),
                   a = U(r, 1, 5) * kPi / 180; // blocco con tasche e raccordi
            ok(bx(0, 0, 0, X, Y, H), 'B');
            st = "1 tasca";
            ok(S_(b, bx(8, 8, 8, X - 16, Y - 16, H)), 'B');
            double Rv = U(r, 3, 7), Rb = U(r, .8, 2.8);
            st = "2 raccordi verticali tasca";
            ok(blendEdges(b,
                          pick(b, T, {{8, 8, H * .7}, {X - 8, 8, H * .7}, {8, Y - 8, H * .7}, {X - 8, Y - 8, H * .7}}),
                          Rv, false),
               'R');
            st = "3 raccordo fondo tasca";
            ok(blendEdges(b, pick(b, T, {{X / 2, 8, 8}}), Rb, false), 'R');
            st = "4 sformo esterno";
            std::vector<FaceId> ff;
            for (auto fc : b.faces()) {
                auto *p = dynamic_cast<const Plane *>(b.face(fc).surface.get());
                if (!p)
                    continue;
                if (std::fabs(dt(p->frame().zDir(), up)) > 1e-9)
                    continue;
                Vec3 c = T.inverted().applyToPoint(p->frame().origin());
                if (std::fabs(c.x()) < 1e-6 || std::fabs(c.x() - X) < 1e-6 || std::fabs(c.y()) < 1e-6 ||
                    std::fabs(c.y() - Y) < 1e-6)
                    ff.push_back(fc);
            }
            ok(draftFaces(b, ff, O, up, a), 'D');
            st = "5 raccordo bordo tasca";
            ok(blendEdges(b, pick(b, T, {{X / 2, 8, H}}), U(r, .4, 1.2), false), 'R');
            st = "6 foro obliquo";
            {
                Body c = put(makeCylinder(Frame3(Vec3(-10, Y / 2, H * .2), Vec3(1, .2, .35), Vec3(0, 0, 1)), 2.2, 40));
                ok(S_(b, c), 'B');
            }
        }
        if (fam == 5) {
            double L = U(r, 40, 80), R = U(r, 8, 15), H = U(r, 12, 25), t = U(r, 1, 2.5); // asola estrusa
            Body a = cy(0, 0, 0, R, H);
            ok(U_(U_(bx(0, -R, 0, L, 2 * R, H), a), cy(L, 0, 0, R, H)), 'B');
            st = "1 raccordo alto";
            double f = U(r, 1, 3.5);
            o.p = f <= t ? "R<=sp" : "R>sp";
            ok(blendEdges(b, pick(b, T, {{L / 2, R, H}}), f, false), 'R');
            st = "2 svuota";
            ok(shellBody(b, {topPlane(b, O, up, -1)}, t), 'S');
            st = "3 colonnina";
            ok(U_(b, cy(L / 2, 0, H * .2, 2.5, H * .8 - t * .5)), 'U');
            st = "4 raccordo colonnina";
            ok(blendEdges(b, pick(b, T, {{L / 2 + 2.5, 0, H - t}}), U(r, .3, .9), false), 'R');
            st = "5 foro laterale";
            ok(S_(b, put(makeCylinder(Frame3(Vec3(L * .25, -R - 5, H * .4), Vec3(0, 1, 0), Vec3(1, 0, 0)), 2,
                                      2 * R + 10))),
               'B');
        }
        o.s = "ok";
    } catch (const std::domain_error &e) {
        o.s = "rifiuto";
        o.w = st;
        o.m = e.what();
    } catch (const std::exception &e) {
        o.s = "errore";
        o.w = st;
        o.m = e.what();
    }
    return o;
}

int main(int argc, char **argv) {
    if (argc != 3)
        return 1;
    int seed = std::stoi(argv[1]);
    bool extended = std::stoi(argv[2]) != 0;
    auto a = part(seed, 0, extended), b = part(seed, 1, extended);
    bool match = a.s == b.s && a.w == b.w && a.n == b.n;
    for (int k = 0; match && k < a.n; ++k)
        match = std::abs(a.volumes[k] - b.volumes[k]) <= 1.e-7 * a.volumes[k];
    for (const auto *r : {&a, &b}) {
        std::cout << r->s << "\t" << r->w << "\t" << r->n << "\t" << r->p << "\t" << std::setprecision(17);
        for (auto v : r->volumes)
            std::cout << v << " ";
        std::cout << "\t" << r->m << std::endl;
    }
    if (!match || a.s == "errore")
        return 1;
    return a.s == "ok" ? 0 : 2;
}

// Anelli di raccordi casuali + Svuota. Volume di riferimento per sezioni arretrate (Steiner), indipendente dal kernel.
#include "fk_blend.h"
#include "fk_body_check.h"
#include "fk_body_io.h"

#include "fk_draft.h"
#include "fk_history.h"
#include "fk_mass.h"
#include "fk_primitives.h"
#include "fk_shell.h"
#include "fk_tessellate.h"
#include "fk_transform.h"
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <stdexcept>
#include <iostream>
#include <random>
#include <set>

using namespace ForgeCad::Kernel;
using Rng = std::mt19937;
static double U(Rng &r, double a, double b) { return a + (b - a) * (r() / 4294967296.0); }
static int I(Rng &r, int a, int b) { return a + int(r() % unsigned(b - a + 1)); }
struct Sec {
    double A, P;
    std::vector<double> th, rv; // convessi: arrotondati; concavi th<0
    double area(double s) const {
        double v = A - P * s + kPi * s * s;
        for (size_t i = 0; i < th.size(); ++i)
            if ((th[i] > 0 ? s : -s) > rv[i])
                v += std::pow((th[i] > 0 ? s : -s) - rv[i], 2) * (std::tan(th[i] / 2) - th[i] / 2);
        return v;
    }
};
static double quad(const std::function<double(double)> &f, double a, double b) {
    if (b <= a)
        return 0;
    static const double x[8] = {.0950125098376374, .2816035507792589, .4580167776572274, .6178762444026438,
                                .7554044083550030, .8656312023878318, .9445750230732326, .9894009349916499},
                        w[8] = {.1894506104550685, .1826034150449236, .1691565193950025, .1495959888165767,
                                .1246289712555339, .0951585116824928, .0622535239386479, .0271524594117541};
    double s = 0;
    const int N = 64;
    for (int k = 0; k < N; ++k) {
        double c = a + (b - a) * (k + .5) / N, h = (b - a) / N / 2;
        for (int i = 0; i < 8; ++i)
            s += w[i] * h * (f(c - h * x[i]) + f(c + h * x[i]));
    }
    return s;
}
// profilo s(z): fondo a z0, raggio r, parete s=(z)*tan+q ; integra da z0 a z1
static double solid(const Sec &S, double z0, double z1, double tn, double q, double r) {
    double al = std::atan(tn);
    auto wall = [&](double z) { return z * tn + q; };
    if (r <= 0)
        return quad([&](double z) { return S.area(wall(z)); }, z0, z1);
    double zc = z0 + r, sc = wall(zc) + r / std::cos(al), zt = zc + r * std::sin(al);
    double a = quad(
        [&](double p) {
            double s = sc - r * std::sin(p);
            return S.area(s) * r * std::sin(p);
        },
        0, std::acos(-(zt - zc) / r));
    return a + quad([&](double z) { return S.area(wall(z)); }, zt, z1);
}
static double vol(const Body &b) { return massProperties(b, 1e-9).volume; }
static std::string chk(const Body &b) {
    auto i = checkBody(b, {true, true, true});
    if (!i.empty())
        return "ROSSO-check " + i[0].message;
    TessellationOptions o;
    o.deflection = .03;
    o.threads = 1;
    auto t = tessellate(b, o);
    if (t.failedFaces)
        return "ROSSO-mesh";
    return "";
}
// Il seme controlla la sequenza originale della sonda del 28 dicembre.
// Nella matrice sistematica si sostituiscono le dimensioni, senza
// dipendere dall'ordine di numerazione degli spigoli.
// Se il verticale è cilindrico, a ogni normale orizzontale u corrisponde
// un piano tangente h(z) = a - k z. Integrare l'area orientata della
// sezione (h² - h'²)/2 in angolo, con h' derivata angolare. L'integrale
// verticale è elementare anche sul raccordo inferiore circolare.
static double cylinderVolume(const std::vector<Vec2> &polygon, const Sec &sec,
                             double slope, double bottom, double base, double top) {
    double sum = 0.;
    const double r = bottom - base;
    for (size_t i = 0; i < polygon.size(); ++i) {
        const auto vertex = polygon[i], edge = vertex - polygon[(i + polygon.size() - 1) % polygon.size()];
        const double turn = sec.th[i], half = turn / 2., sign = turn > 0. ? 1. : -1.;
        const double axis = std::atan2(-edge.x(), edge.y()) + half;
        const double rv = sign * sec.rv[i];
        sum += sign * quad([&](double phi) {
            const double x = std::cos(axis + phi), y = std::sin(axis + phi);
            const double c = std::cos(phi) / std::cos(half), dc = -std::sin(phi) / std::cos(half);
            const double k = slope * c, dk = slope * dc;
            const double l = std::hypot(1., k), dl = k * dk / l;
            const double scale = std::hypot(1., slope);
            const double a = vertex.x()*x + vertex.y()*y - rv * (scale*c - l);
            const double da = -vertex.x()*y + vertex.y()*x - rv * (scale*dc - dl);
            const double u = r*k/l, z = bottom + u;
            const double center = a - bottom*(k + l), derivative = da - bottom*(dk + dl);
            const double arc = .5*(u*r/l + r*r*(std::atan(k) + kPi/2.));
            const double lower = (r+u)*(center*center - derivative*derivative + r*r)
                                 + 2.*center*arc - (u*u*u + r*r*r)/3.;
            const auto square = [&](double value, double rate) {
                const double mid = value - .5*(top+z)*rate;
                return (top-z)*(mid*mid + (top-z)*(top-z)*rate*rate/12.);
            };
            return .5*(lower + square(a-base*l, k) - square(da-base*dl, dk));
        }, -std::abs(half), std::abs(half));
    }
    return sum;
}

struct Case {
    int family;
    double radius, angle;
    bool mixed, cones, closed;
    double bottom = .3;
};
static std::string run(int seed, const Case *test = nullptr) {
    Rng r(seed);
    std::string d;
    char buf[512];
    double H = U(r, 16, 30);
    std::vector<Vec2> p;
    int fam = I(r, 0, 2);
    if (fam == 0) {
        double x = U(r, 35, 70), y = U(r, 30, 50);
        p = {{0, 0}, {x, 0}, {x, y}, {0, y}};
    } else if (fam == 1) {
        double x = U(r, 55, 75), y = U(r, 50, 70), a = U(r, .42, .55) * x, c = U(r, .42, .55) * y;
        p = {{0, 0}, {x, 0}, {x, c}, {a, c}, {a, y}, {0, y}};
    } else {
        int n = I(r, 5, 7);
        double R = U(r, 28, 40), ph = U(r, 0, 1);
        for (int i = 0; i < n; ++i) {
            double a = 2 * kPi * (i + ph + .2 * U(r, -1, 1)) / n;
            p.emplace_back(R * std::cos(a), R * std::sin(a));
        }
    }
    double t = U(r, 1, 3);
    int mode = I(r, 0, 3); // 0 verticali grandi diversi,1 uguali,2 alcuni<=t,3 tutti<=t
    double Rb = I(r, 0, 1) ? t * U(r, .2, 1.) : t * U(r, 1.0, 1.6);
    int w = I(r, 0, 9);
    if (w == 0)
        Rb = t;
    if (w == 1)
        Rb = t * 1.001;
    if (w == 2)
        Rb = t * .999;
    double tn = 0;
    int dr = I(r, 0, 2);
    if (dr == 1)
        tn = std::tan(U(r, .5, 4) * kPi / 180);
    if (dr == 2)
        tn = -std::tan(U(r, .5, 4) * kPi / 180);
    bool closed = I(r, 0, 2) == 0, first = I(r, 0, 1); // first: verticali prima dello sformo (conici)
    if (test) {
        H = 25;
        fam = test->family;
        t = 2.;
        Rb = test->bottom;
        closed = test->closed;
        first = test->cones;
        tn = std::tan(test->angle * kPi / 180.);
        if (!fam)
            p = {{0, 0}, {60, 0}, {60, 40}, {0, 40}};
        else if (fam == 1)
            p = {{0, 0}, {60, 0}, {60, 25}, {28, 25}, {28, 55}, {0, 55}};
        else
            p = {{0, 0}, {60, 0}, {70, 25}, {40, 50}, {0, 40}};
    }
    Sec S;
    int n = p.size();
    S.A = 0;
    S.P = 0;
    std::vector<double> rv(n);
    double eq = U(r, 4.2, 7);
    for (int i = 0; i < n; ++i) {
        rv[i] = mode == 1 ? eq : U(r, 3.8, 7.5);
        if (mode == 3 || (mode == 2 && I(r, 0, 1)))
            rv[i] = t * U(r, .4, 1.);
    }
    if (test)
        for (int i = 0; i < n; ++i)
            rv[i] = ((test->mixed && i > 0) || (fam == 1 && i == 3)) ? 5. : test->radius;
    // verticali <= R fondo: fuori ipotesi della formula
    double mn = 1e9;
    for (double x : rv)
        mn = std::min(mn, x);
    if (mn < Rb * 1.05 + (tn > 0 ? Rb * tn * 2 + Rb * .1 : 0.)) {
        Rb = mn * U(r, .3, .85);
    }
    for (int i = 0; i < n; ++i) {
        Vec2 a = p[(i + n - 1) % n], b = p[i], c = p[(i + 1) % n];
        S.A += (b.x() * c.y() - b.y() * c.x()) / 2;
        S.P += std::hypot(c.x() - b.x(), c.y() - b.y());
        double u1 = b.x() - a.x(), u2 = b.y() - a.y(), v1 = c.x() - b.x(), v2 = c.y() - b.y();
        S.th.push_back(std::atan2(u1 * v2 - u2 * v1, u1 * v1 + u2 * v2));
    }
    for (int i = 0; i < n; ++i) {
        double th = std::fabs(S.th[i]), k = std::tan(th / 2);
        if (S.th[i] > 0) {
            S.A -= rv[i] * rv[i] * (k - th / 2);
            S.P -= 2 * rv[i] * (k - th / 2);
        } else {
            S.A += rv[i] * rv[i] * (k - th / 2);
            S.P -= 2 * rv[i] * (k - th / 2);
        }
    }
    S.rv = rv;
    snprintf(buf, 512, "fam%d n%d H%.2f t%.3f Rb%.3f tan%.4f %s %s mode%d rv", fam, n, H, t, Rb, tn,
             closed ? "chiuso" : "aperto", first ? "RD" : "DR", mode);
    d = buf;
    for (double x : rv) {
        snprintf(buf, 99, " %.2f", x);
        d += buf;
    }
    if (tn != 0 && !first)
        d += " [cil]";
    bool oracle = tn == 0 || first;
    Vec3 up(0, 0, 1);
    std::string st = "verticali";
    Body b = makePrism(Frame3(), p, {}, H), pre;
    double ref = -1;
    try {
        auto vert = [&] {
            for (int i = 0; i < n; ++i) {
                EdgeId f;
                for (auto e : b.edges()) {
                    auto A = b.vertex(b.edgeStart(e)).point, B = b.vertex(b.edgeEnd(e)).point;
                    auto Z = A.z() < B.z() ? A : B;
                    auto Q = A.z() < B.z() ? B : A;
                    if (Q.z() - Z.z() > H - 1e-3 && std::hypot(Z.x() - p[i].x(), Z.y() - p[i].y()) < 1e-6) {
                        if (f.valid())
                            throw std::runtime_error("verticale ambiguo");
                        f = e;
                    }
                }
                if (!f.valid())
                    throw std::runtime_error("verticale assente");
                b = blendEdges(b, {f}, rv[i], false);
            }
        };
        if (first)
            vert();
        st = "sformo";
        if (tn != 0)
            b = draftFaces(b, draftSideFaces(b, up), {}, up, std::atan(tn));
        if (!first) {
            st = "verticali";
            vert();
        }
        st = "fondo";
        double mx = (p[0].x() + p[1].x()) / 2, my = (p[0].y() + p[1].y()) / 2;
        auto e = nearestEdge(b, {mx, my, 0}, 1e-5);
        if (!e.valid())
            return "SONDA\t" + d;
        pre = b;
        b = blendEdges(b, {e}, Rb, false);
        if (oracle) {
            st = "massa";
            double q = solid(S, 0, H, tn, 0, Rb), v = vol(b);
            if (test && test->angle == 2.85) {
                for (int pose = 0; pose < 3; ++pose) {
                    Body other = b;
                    if (pose == 1) other = transformBody(b, Transform3::rotation({1700,-2300,900}, {.3,-.5,.8}, 1.1));
                    if (pose == 2) other = mirrorBody(b, {}, {1,0,0});
                    other = readBodyBinary(writeBodyBinary(other));
                    const auto before = writeBodyBinary(other);
                    const auto mass = massProperties(other);
                    if (!(std::abs(mass.volume-q) <= 1e-7*q && mass.area > 0) || before != writeBodyBinary(other))
                        return "MASS\t" + d;
                }
            }
            if (std::fabs(q - v) > 1e-7 * q) {
                snprintf(buf, 512, "%.9f atteso %.9f", v, q);
                return "VOLUME-pieno\t" + d + "\t" + buf;
            }
        }
        auto lid = [&](const Body &x, Vec3 z) {
            FaceId g;
            double best = -1e99;
            for (auto f : x.faces())
                if (auto *P = dynamic_cast<const Plane *>(x.face(f).surface.get())) {
                    if (std::fabs(dot(P->frame().zDir(), z)) < 1 - 1e-9)
                        continue;
                    double h = dot(P->frame().origin(), z);
                    if (h > best) {
                        best = h;
                        g = f;
                    }
                }
            return g;
        };
        double v0 = 0;
        std::string e0;
        int f0 = 0;
        for (int pose = 0; pose < 3; ++pose) {
            Body c = b;
            Vec3 z = up;
            if (pose == 1) {
                auto T = Transform3::rotation({1700, -2300, 900}, {.3, -.5, .8}, 1.1);
                c = transformBody(c, T);
                z = T.applyToVector(up);
            }
            if (pose == 2)
                c = mirrorBody(c, {}, {1, 0, 0});
            c = readBodyBinary(writeBodyBinary(c));
            std::string er;
            double v = 0;
            int nf = 0;
            try {
                BodyHistory history;
                Body s = shellBody(c, closed ? std::vector<FaceId>{} : std::vector<FaceId>{lid(c, z)}, t, &history);
                er = chk(s);
                // Gli anelli toroidali regolari sono tangenti sui quattro
                // lati, anche quando il raggio interno è appena positivo.
                int toroidal = 0;
                for (auto id : s.edges()) {
                    const auto &edge = s.edge(id);
                    const auto isTorus = [&](FinId i) {
                        return s.face(s.finFace(i)).surface->type() == SurfaceType::Torus;
                    };
                    if (!isTorus(edge.forward) && !isTorus(edge.backward)) continue;
                    ++toroidal;
                    for (int k = 1; k < 8; ++k) {
                        const auto normal = [&](FinId i) {
                            const auto &face = s.face(s.finFace(i));
                            const auto uv = s.fin(i).pcurve->point(edge.range.lo + edge.range.length() * k / 8.);
                            return (face.sense ? 1. : -1.) * face.surface->normal(uv.x(), uv.y());
                        };
                        if (!(dot(normal(edge.forward), normal(edge.backward)) > 1. - 1.e-10))
                            return "TANGENZA\t" + d;
                    }
                }
                if (test && first && Rb > t && toroidal < 8 * n)
                    return "ANELLO\t" + d;
                if (test && !first) {
                    std::set<int> origins;
                    for (auto edge : s.edges())
                        for (auto link : history.origins(EntityKind::Edge, edge.index))
                            if (link.kind == EntityKind::Face && link.relation == HistoryRelation::Generated &&
                                c.face(FaceId{link.index}).surface->type() == SurfaceType::BSpline)
                                origins.insert(link.index);
                    if (origins.size() < p.size())
                        return "ROSSO-storia" + d;
                }
                v = vol(s);
                nf = s.faces().size();
                if (!er.empty())
                    return er + "\t" + d;
            } catch (const std::exception &x) {
                er = x.what();
            }
            if (!pose) {
                v0 = v;
                e0 = er;
                f0 = nf;
            } else if (er != e0 || std::fabs(v - v0) > 1e-7 * std::max(1., v0) || nf != f0) {
                snprintf(buf, 512, "posa%d %.6f/%.6f [%s] [%s]", pose, v0, v, e0.c_str(), er.c_str());
                return "POSA\t" + d + "\t" + buf;
            }
        }
        double q = std::sqrt(1 + tn * tn) * t;
        if (oracle)
            ref = solid(S, 0, H, tn, 0, Rb) - solid(S, t, closed ? H - t : H, tn, q, Rb - t);
        double rev = -1;
        std::string re;
        if (Rb <= t) {
            try {
                Body s = shellBody(pre, closed ? std::vector<FaceId>{} : std::vector<FaceId>{lid(pre, up)}, t);
                s = blendEdges(s, {nearestEdge(s, {mx, my, 0}, 1e-5)}, Rb, false);
                rev = vol(s);
            } catch (const std::exception &x) {
                re = x.what();
            }
        }
        snprintf(buf, 512, "V %.9f rif %.9f inv %.9f %s f%d", v0, ref, rev, re.c_str(), f0);
        if (test && Rb <= t && rev <= 0)
            return "ORDINE\t" + d + "\t" + buf;
        if (!e0.empty())
            return "rifiuto\t" + d + "\t" + e0 + "\t" + buf;
        // Dopo il raccordo dei fianchi già sformati, il verticale è
        // cilindrico. Proiettare il settore normale alla generatrice sul
        // piano di sezione. La cavità a fondo vivo è integrabile a parte.
        if (!oracle && Rb <= t) {
            double h = closed ? H - t : H;
            auto section = [&](double z) {
                const double s = q + tn * z;
                double area = S.A - S.P * s + kPi * s * s;
                for (int i = 0; i < n; ++i) {
                    const double th = S.th[i], sign = th > 0 ? 1. : -1.;
                    const double delta = rv[i] - sign * s;
                    area += delta * delta * (std::tan(th / 2) - th / 2);
                    const double turn = std::acos((std::cos(th) + tn * tn) / (1 + tn * tn));
                    const double stretch = std::hypot(1., tn / std::cos(th / 2));
                    const double radius = std::max(0., rv[i] - sign * t);
                    area -= sign * radius * radius * (std::tan(turn / 2) - turn / 2) * stretch;
                }
                return area;
            };
            ref = vol(b) - quad(section, t, h);
            snprintf(buf, 512, "V %.9f rif %.9f inv %.9f f%d", v0, ref, rev, f0);
        }
        if (!oracle && Rb > t) {
            const double full = cylinderVolume(p, S, tn, Rb, 0., H);
            ref = full - cylinderVolume(p, S, tn, Rb, t, closed ? H-t : H);
            if (std::abs(full - vol(b)) > 1e-7*full)
                return "VOLUME-pieno\t" + d + "\t" + std::to_string(full) + " / " + std::to_string(vol(b));
            snprintf(buf, 512, "V %.9f rif %.9f inv %.9f f%d", v0, ref, rev, f0);
        }
        if (ref > 0 && std::fabs(ref - v0) > 1e-7 * ref)
            return "VOLUME\t" + d + "\t" + buf;
        if (rev > 0 && std::fabs(rev - v0) > 1e-7 * v0)
            return "INVERSO\t" + d + "\t" + buf;
        return std::string(ref > 0 ? "ok-rif" : rev > 0 ? "ok-inv" : "ok-solo") + "\t" + d + "\t" + buf;
    } catch (const std::exception &x) {
        return "prima:" + st + "\t" + d + "\t" + x.what();
    }
}

int main(int argc, char **argv) {
    if (argc == 2 && std::string(argv[1]) == "threshold") {
        for (double angle : {-1.7, 1.7})
            for (double radius : {1.99, 1.999, 2., 2.001, 2.01}) {
                Case test{0, 5., angle, false, true, false, radius};
                const auto line = run(0, &test);
                std::cout << line << std::endl;
                if (line.rfind("ok-rif", 0) != 0) return 1;
            }
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "mass") {
        for (double r : {.6, .8, 1.}) {
            Case test{1, r, 2.85, true, true, false};
            auto line = run(0, &test);
            std::cout << line << std::endl;
            if (line.rfind("ok-rif", 0) != 0) return 1;
        }
        return 0;
    }
    if (argc == 3 && std::string(argv[1]) == "matrix") {
        int k = std::atoi(argv[2]);
        if (k < 0 || k >= 36)
            return 2;
        const double angles[] = {-3, -1, -.5, .5, 1, 3}, ratios[] = {.3, .5, .95, 1, 1.05, 1.5};
        bool pass = true;
        for (int kind = 0; kind < 3; ++kind)
            for (bool mixed : {false, true})
                for (bool cones : {false, true})
                    for (bool closed : {false, true}) {
                        Case test{kind, 2 * ratios[k % 6], angles[k / 6], mixed, cones, closed};
                        auto line = run(0, &test);
                        std::cout << k << "\t" << line << std::endl;
                        if (line.rfind("ok-rif", 0) != 0)
                            pass = false;
                    }
        return pass ? 0 : 1;
    }
    if (argc != 2)
        return 2;
    int seed = std::atoi(argv[1]);
    auto line = run(seed);
    std::cout << seed << "\t" << line << std::endl;
    return line.rfind("ok-", 0) == 0 ? 0 : 1;
}

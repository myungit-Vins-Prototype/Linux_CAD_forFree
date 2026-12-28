#include "fk_blend_triangle.h"
#include "fk_bernstein.h"
#include "fk_body_check.h"
#include "fk_bspline_surface.h"
#include "fk_cancel.h"
#include "fk_mass.h"
#include "fk_nurbs.h"
#include "fk_precision.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <set>
#include <stdexcept>

namespace ForgeCad::Kernel {
namespace {
using P = BernsteinPolynomial;
using Field = std::array<P, 3>;
using Point = std::array<double, 4>;
using Net = std::vector<Point>;
using detail::TriangleContact;

struct Side {
    const Face *face;
    Edge edge;
    Fin fin;
    bool forward;
};
Side sideOf(const TriangleContact &c) {
    const auto &f = c.body->fin(c.fin);
    return {&c.body->face(c.body->finFace(c.fin)), c.body->edge(f.edge), f, c.forward};
}

void require(bool ok, const char *why) {
    if (!ok)
        throw std::domain_error(std::string("Raccordo a tre supporti: ") + why);
}
double choose(int n, int k) {
    double c = 1.;
    for (int j = 1; j <= k; ++j)
        c = c * (n - j + 1) / j;
    return c;
}
double maximum(const P &p) {
    double m = 0.;
    for (double x : p.coefficients()) {
        require(std::isfinite(x), "coefficiente non finito");
        m = std::max(m, std::abs(x));
    }
    return m;
}
double minimum(const P &p) {
    return *std::min_element(p.coefficients().begin(), p.coefficients().end());
}
P reversed(const P &p) {
    auto c = p.coefficients();
    std::reverse(c.begin(), c.end());
    return P(c);
}
struct HCurve {
    Field x{P({0.}), P({0.}), P({0.})};
    P w{std::vector<double>{0.}};
    void add(Vec3 p, const P &weight) {
        for (int k = 0; k < 3; ++k)
            x[k] = x[k] + weight * p[k];
        w = w + weight;
    }
    Field direction(const HCurve &derivative) const {
        Field f;
        for (int k = 0; k < 3; ++k)
            f[k] = derivative.x[k] * w - x[k] * derivative.w;
        return f;
    }
};
Field wedge(const Field &u, const Field &v) {
    Field n;
    for (int i = 0; i < 3; ++i) {
        int j = (i + 1) % 3, k = (i + 2) % 3;
        n[i] = u[j] * v[k] - u[k] * v[j];
    }
    return n;
}
P scalar(const Field &a, const Field &b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
double gap(const HCurve &a, const HCurve &b) {
    double bound = 0.;
    for (int k = 0; k < 3; ++k)
        bound = std::hypot(bound, maximum(a.x[k] * b.w - b.x[k] * a.w));
    double den = minimum(a.w) * minimum(b.w);
    require(den > 0., "peso del bordo non positivo");
    return bound / den;
}

struct Boundary {
    HCurve path;
    Field normal;
};

// Composizione in coordinate omogenee. Le due basi sono quelle della
// stessa campata del supporto, anche per tagli UV obliqui o razionali.
std::vector<P> basis(int n, const P &u, const P &v) {
    std::vector<P> a{P({1.})};
    for (int i = 1; i <= n; ++i) {
        std::vector<P> b(i + 1, P({0.}));
        for (int j = 0; j < i; ++j) {
            b[j] = b[j] + a[j] * v;
            b[j + 1] = b[j + 1] + a[j] * u;
        }
        a = std::move(b);
    }
    return a;
}
struct Parameters {
    P u, v, w;
};
Parameters trace(const Fin &fin, Interval range, bool forward) {
    require(bool(fin.pcurve), "manca la curva sul supporto");
    if (fin.pcurve->type() == CurveType::Line) {
        const auto a = fin.pcurve->point(forward ? range.lo : range.hi);
        const auto b = fin.pcurve->point(forward ? range.hi : range.lo);
        return {P({a.x(), b.x()}), P({a.y(), b.y()}), P({1.})};
    }
    if (const auto *s = dynamic_cast<const BSplineCurve<2> *>(fin.pcurve.get())) {
        for (const auto &c : *s->cachedBezierSegments()) {
            const auto domain = c.domain();
            if (domain.lo > range.lo || domain.hi < range.hi)
                continue;
            auto coord = [&](int k) {
                std::vector<double> p;
                for (int i = 0; i < c.poleCount(); ++i)
                    p.push_back((k == 2 ? 1. : c.poles()[i][k]) * c.weight(i));
                P a(p), b, tmp;
                a.split((range.hi - domain.lo) / domain.length(), b, tmp);
                b.split((range.lo - domain.lo) / (range.hi - domain.lo), tmp, a);
                return forward ? a : reversed(a);
            };
            return {coord(0), coord(1), coord(2)};
        }
    }
    throw std::domain_error("Raccordo a tre supporti: occorre una sola campata razionale del rifilo");
}

Boundary splineJet(const BSplineSurface &s, const Parameters &uv, Vec3 origin) {
    require(minimum(uv.w) > 0., "peso UV non positivo");
    const int m = s.uDegree(), n = s.vDegree();
    require((m + n) * std::max(uv.u.degree(), uv.v.degree()) <= 32, "grado della composizione oltre il limite");
    for (const auto &patch : *s.cachedBezierPatches()) {
        cancellationPoint();
        auto span = [&](const P &p, Interval d) { return (p - uv.w * d.lo) * (1. / d.length()); };
        const P u = span(uv.u, patch.uDomain()), v = span(uv.v, patch.vDomain());
        // Il taglio alla radice di un nodo può arrotondare un estremo.
        // Si ammette il solo errore aritmetico agli estremi, mai un
        // coefficiente interno negativo o un intervallo fuori campata.
        auto inside = [&](const P &p) {
            const auto &q = p.coefficients();
            if (minimum(p) >= 0.)
                return true;
            const double roundoff = 8 * kMachineEpsilon * maximum(uv.w);
            return p.evaluate(.5) >= 0. && q.front() >= -roundoff && q.back() >= -roundoff &&
                   (q.size() < 3 || *std::min_element(q.begin() + 1, q.end() - 1) >= 0.);
        };
        if (!inside(u) || !inside(uv.w - u) || !inside(v) || !inside(uv.w - v))
            continue;
        const auto a = basis(m, u, uv.w - u), b = basis(n, v, uv.w - v);
        const auto c = basis(m - 1, u, uv.w - u), d = basis(n - 1, v, uv.w - v);
        HCurve h, du, dv;
        for (int i = 0; i <= m; ++i)
            for (int j = 0; j <= n; ++j) {
                auto add = [&](HCurve &out, int row, int col, const P &f) {
                    out.add(patch.pole(row, col) - origin, f * patch.weight(row, col));
                };
                add(h, i, j, a[i] * b[j]);
                if (i < m) {
                    add(du, i + 1, j, c[i] * b[j]);
                    add(du, i, j, c[i] * b[j] * (-1.));
                }
                if (j < n) {
                    add(dv, i, j + 1, a[i] * d[j]);
                    add(dv, i, j, a[i] * d[j] * (-1.));
                }
            }
        return {h, wedge(h.direction(du), h.direction(dv))};
    }
    throw std::domain_error("Raccordo a tre supporti: rifilo non contenuto in una campata NURBS");
}

Field normalField(const Side &c, Interval range, const HCurve &path, Vec3 origin, double tolerance) {
    const auto &s = *c.face->surface;
    if (const auto *bs = dynamic_cast<const BSplineSurface *>(&s)) {
        auto jet = splineJet(*bs, trace(c.fin, range, c.forward), origin);
        require(gap(path, jet.path) <= tolerance, "bordo e rifilo NURBS non coincidono");
        return jet.normal;
    }
    // Gradienti delle equazioni implicite valutati sul bordo, senza
    // normalizzazione puntuale (la scala non cambia il piano tangente).
    Field field;
    auto radial = [&](Vec3 center) {
        for (int k = 0; k < 3; ++k)
            field[k] = path.x[k] + path.w * (origin[k] - center[k]);
    };
    if (const auto *p = dynamic_cast<const Plane *>(&s)) {
        const auto z = p->frame().zDir();
        radial(p->frame().origin());
        require(maximum(field[0] * z.x() + field[1] * z.y() + field[2] * z.z()) <= tolerance * minimum(path.w), "bordo fuori piano");
        return {P({z.x()}), P({z.y()}), P({z.z()})};
    }
    const auto *cylinder = dynamic_cast<const CylindricalSurface *>(&s);
    const auto *cone = dynamic_cast<const ConicalSurface *>(&s);
    const auto *sphere = dynamic_cast<const SphericalSurface *>(&s);
    require(cylinder || cone || sphere, "manca un campo normale razionale verificabile");
    const auto &frame = cylinder ? cylinder->frame() : cone ? cone->frame() : sphere->frame();
    radial(frame.origin());
    const auto axis = frame.zDir();
    const double slope = cone ? std::tan(cone->semiAngle()) : 0.;
    const P h = field[0] * axis.x() + field[1] * axis.y() + field[2] * axis.z();
    const P radius = path.w * (cylinder ? cylinder->radius() : cone ? cone->referenceRadius() : sphere->radius()) + h * slope;
    if (!sphere)
        for (int k = 0; k < 3; ++k)
            field[k] = field[k] - h * axis[k];
    require(minimum(radius) > 0. && maximum(scalar(field, field) - radius * radius) <= tolerance * minimum(path.w) * minimum(radius),
            "bordo fuori dal supporto o all'apice");
    if (cone)
        for (int k = 0; k < 3; ++k)
            field[k] = field[k] - radius * (slope * axis[k]);
    return field;
}

Boundary ribbon(const Side &c, Interval range, Vec3 origin, double tolerance) {
    const auto &e = c.edge;
    const auto *arc = dynamic_cast<const Circle<3> *>(e.curve.get());
    if (arc) {
        const auto &s = *c.face->surface;
        require(s.type() != SurfaceType::BSpline && e.range.length() > 0. && e.range.length() < kPi,
                "arco non rappresentabile in una campata sul supporto");
        const auto r = e.range;
        const double w = std::cos(.5 * r.length());
        const auto a = arc->point(c.forward ? r.lo : r.hi) - origin, b = arc->point(c.forward ? r.hi : r.lo) - origin;
        const auto mid = arc->point(r.lo + .5 * r.length()) - origin + (w - 1.) * (arc->center() - origin);
        HCurve h;
        h.w = P({1., w, 1.});
        for (int k = 0; k < 3; ++k)
            h.x[k] = P({a[k], mid[k], b[k]});
        return {h, normalField(c, range, h, origin, tolerance)};
    }
    require(e.curve && (e.curve->type() == CurveType::Line || e.curve->type() == CurveType::BSpline),
            "il bordo deve avere un parametro razionale");
    const auto pieces = rationalBezierPieces(*e.curve, range);
    require(pieces.size() == 1 && pieces.front().degree() <= 8, "bordo non rappresentabile in una campata");
    const auto &s = pieces.front();
    // Un fattore scalare comune porta i pesi estremi a uno senza
    // riparametrizzare la curva (le SP-curve rimangono invariate).
    const int d = s.degree();
    const P factor = s.weight(0) == s.weight(d) ? P({1. / s.weight(0)}) : P({1. / s.weight(0), 1. / s.weight(d)});
    auto coord = [&](int k) {
        std::vector<double> p;
        for (int i = 0; i <= d; ++i)
            p.push_back((k == 3 ? 1. : s.poles()[i][k] - origin[k]) * s.weight(i));
        const auto q = P(p) * factor;
        return c.forward ? q : reversed(q);
    };
    HCurve path{{coord(0), coord(1), coord(2)}, coord(3)};
    auto n = normalField(c, range, path, origin, tolerance);
    const double scale = std::max({maximum(n[0]), maximum(n[1]), maximum(n[2])});
    require(scale > 0., "normale singolare");
    for (auto &p : n)
        p = p * (1. / scale);
    return {path, n};
}

// Rete triangolare di grado n. Gli indici del polo sono (n-i-j,i,j).
int index(int n, int side, int t, int layer = 0) {
    const int a = n - layer - t;
    if (side == 0)
        return t * (n + 1) + layer;
    if (side == 1)
        return a * (n + 1) + t;
    return layer * (n + 1) + a;
}

// Ortogonalizzazione delle righe con pivot e secondo passaggio.
// Il rango numerico decide solo quali correzioni tentare. Il risultato
// viene ricontrollato, su tutte le equazioni, dopo la conversione.
void project(std::vector<std::vector<double>> &rows, std::vector<double> &x, double pivotFloor = 0.) {
    auto product = [&](const auto &a, const auto &b) { return std::inner_product(a.begin(), a.begin() + x.size(), b.begin(), 0.); };
    for (size_t i = 0; i < rows.size() && i < x.size(); ++i) {
        cancellationPoint();
        auto pivot = std::max_element(rows.begin() + i, rows.end(),
                                      [&](const auto &a, const auto &b) { return product(a, a) < product(b, b); });
        std::iter_swap(rows.begin() + i, pivot);
        auto &q = rows[i];
        double length = std::sqrt(product(q, q));
        if (!(length > std::max(pivotFloor, kMachineEpsilon * rows.size())))
            break;
        for (auto &z : q)
            z /= length;
        const double change = q.back() - product(q, x);
        for (size_t j = 0; j < x.size(); ++j)
            x[j] += change * q[j];
        for (size_t j = i + 1; j < rows.size(); ++j)
            for (int pass = 0; pass < 2; ++pass) {
                const auto v = product(rows[j], q);
                for (size_t l = 0; l <= x.size(); ++l)
                    rows[j][l] -= v * q[l];
            }
    }
}

using Ribbons = std::array<Boundary, 3>;
Net solveNet(const Ribbons &sides, int n) {
    Net net((n + 1) * (n + 1));
    std::map<int, int> unknown;
    for (int e = 0; e < 3; ++e) {
        const auto &h = sides[e].path;
        for (int k = 0; k < 4; ++k) {
            const auto p = (k == 3 ? h.w : h.x[k]).elevated(n);
            for (int j = 0; j <= n; ++j)
                net[index(n, e, j)][k] = p.coefficients()[j];
        }
        for (int j = 1; j < n - 1; ++j)
            unknown.emplace(index(n, e, j, 1), 0);
    }
    // Fra le soluzioni scegliamo quella più vicina all'interpolante
    // affine dei vertici, in coordinate centrate sul baricentro.
    const bool polynomial = std::all_of(sides.begin(), sides.end(), [](const auto &side) {
        const auto &w = side.path.w.coefficients();
        return std::all_of(w.begin(), w.end(), [](double a) { return a == 1.; });
    });
    const int dim = polynomial ? 3 : 4;
    std::vector<double> x;
    for (int i = 1; i < n; ++i)
        for (int j = 1; i + j < n; ++j) {
            const int id = i * (n + 1) + j;
            for (int k = 0; k < 4; ++k)
                net[id][k] = ((n - i - j) * net[0][k] + i * net[n * (n + 1)][k] + j * net[n][k]) / n;
            if (unknown.count(id)) {
                unknown[id] = int(x.size());
                x.insert(x.end(), net[id].begin(), net[id].begin() + dim);
            }
        }
    // Su ogni lato il piano omogeneo (W N, -N.X) contiene il
    // bordo. Per la G1 deve contenere anche la prima riga interna.
    // Imporre il prodotto di Bernstein accoppia i tre lati ai vertici.
    std::vector<std::vector<double>> rows;
    for (int e = 0; e < 3; ++e) {
        const auto &[h, f] = sides[e];
        std::array<P, 4> plane{f[0] * h.w, f[1] * h.w, f[2] * h.w, scalar(f, h.x) * (-1.)};
        int m = 0;
        for (auto &p : plane)
            m = std::max(m, p.degree());
        for (auto &p : plane)
            p = p.elevated(m);
        const auto start = rows.size();
        rows.resize(start + m + n, std::vector<double>(x.size() + 1));
        for (int i = 0; i < n; ++i) {
            const int id = index(n, e, i, 1);
            const auto it = unknown.find(id);
            for (int j = 0; j <= m; ++j) {
                auto &row = rows[start + i + j];
                const double coeff = choose(n - 1, i) * choose(m, j) / choose(m + n - 1, i + j);
                for (int k = 0; k < 4; ++k) {
                    const double a = plane[k].coefficients()[j] * coeff;
                    if (it == unknown.end() || k >= dim)
                        row.back() -= a * net[id][k];
                    else
                        row[it->second + k] += a;
                }
            }
        }
    }
    project(rows, x);
    for (auto [id, slot] : unknown)
        std::copy_n(x.begin() + slot, dim, net[id].begin());
    return net;
}

// Prolungamento polinomiale omogeneo al quadrato, rifilato poi sulla
// diagonale. Nessun lato contratto, neanche ai tre vertici.
Net rectangle(const Net &t, int n) {
    Net q(t.size());
    const int stride = n + 1;
    for (int k = 0; k <= n; ++k)
        for (int l = 0; l + k <= n; ++l) {
            Point diff{};
            for (int a = 0; a <= k; ++a)
                for (int b = 0; b <= l; ++b) {
                    const double c = choose(k, a) * choose(l, b) * ((k + l - a - b) % 2 ? -1. : 1.);
                    for (int j = 0; j < 4; ++j)
                        diff[j] += t[a * stride + b][j] * c;
                }
            for (int a = k; a <= n; ++a)
                for (int b = l; b <= n; ++b) {
                    const double c = choose(a, k) * choose(b, l) * choose(n - k, l) / choose(n, l);
                    for (int j = 0; j < 4; ++j)
                        q[a * stride + b][j] += diff[j] * c;
                }
        }
    return q;
}

// Nella proiezione affine che manda i tre vertici in (0,0),(1,0),(0,1)
// il differenziale ha parte simmetrica definita positiva. Sul triangolo
// convesso questo implica iniettività e rango due su tutto il dominio.
// Verifica coefficiente per coefficiente i numeratori W² D(X/W).
bool monotone(const Net &p, int n, int depth, int diagonal) {
    cancellationPoint();
    const int m = n + 1;
    auto d = [&](int a, int b, int step, int i, int k) {
        const double u = i ? i * (p[a][k] - p[a - step][k]) : 0.;
        const double v = i < n ? (n - i) * (p[a + step][k] - p[a][k]) : 0.;
        return (u + v) * p[b][3];
    };
    const int width = 2 * n + 1;
    Net form(width * width);
    for (int i = 0; i < m; ++i)
        for (int j = 0; j < m; ++j)
            for (int k = 0; k < m; ++k)
                for (int l = 0; l < m; ++l) {
                    const int a = i * m + j, b = k * m + l;
                    auto &h = form[(i + k) * width + j + l];
                    const double w = choose(n, i) * choose(n, j) * choose(n, k) * choose(n, l);
                    for (int r = 0; r < 2; ++r) {
                        h[2 * r] += w * (d(a, b, m, i, r) - d(a, b, m, i, 3) * p[b][r] / p[b][3]);
                        h[2 * r + 1] += w * (d(a, b, 1, j, r) - d(a, b, 1, j, 3) * p[b][r] / p[b][3]);
                    }
                }
    auto positive = [](const Point &h) {
        const double mix = .5 * (h[1] + h[2]);
        return h[0] > 0. && h[3] > 0. && h[0] * h[3] - mix * mix > angularResolution() * h[0] * h[3];
    };
    if (std::all_of(form.begin(), form.end(), positive))
        return true;
    if (!depth || !positive(form[0]))
        return false;
    auto split = [&](const Net &in, int stride) {
        std::array<Net, 2> halves{Net(p.size()), Net(p.size())};
        for (int i = 0; i < m; ++i) {
            const int base = stride == 1 ? i * m : i;
            Net row(m);
            for (int j = 0; j < m; ++j)
                row[j] = in[base + j * stride];
            for (int j = 0; j < m; ++j) {
                halves[0][base + j * stride] = row[0];
                halves[1][base + (n - j) * stride] = row[n - j];
                for (int k = 0; k < n - j; ++k)
                    for (int l = 0; l < 4; ++l)
                        row[k][l] = .5 * (row[k][l] + row[k + 1][l]);
            }
        }
        return halves;
    };
    const auto u = split(p, m);
    for (int i = 0; i < 2; ++i) {
        const auto v = split(u[i], 1);
        for (int j = 0; j < 2; ++j) {
            int remaining = 2 * diagonal - i - j;
            if (remaining > 0 && !monotone(v[j], n, depth - 1, remaining))
                return false;
        }
    }
    return true;
}
bool regular(const Net &q, int n) {
    auto point = [&](int i) { return Vec3(q[i][0], q[i][1], q[i][2]) / q[i][3]; };
    auto o = point(0), a = point(n * (n + 1)) - o, b = point(n) - o;
    auto z = cross(a, b);
    double det = squaredNorm(z);
    if (!(det > angularResolution() * angularResolution() * squaredNorm(a) * squaredNorm(b)))
        return false;
    const auto u = cross(b, z) / det, v = cross(z, a) / det;
    Net projected = q;
    for (size_t i = 0; i < q.size(); ++i) {
        const auto d = point(i) - o;
        projected[i][0] = dot(d, u) * q[i][3];
        projected[i][1] = dot(d, v) * q[i][3];
    }
    return monotone(projected, n, 4, 1);
}

// Ricontrollo del supporto realmente memorizzato. Restrizione e
// derivate sulla diagonale incluse, senza collocazione per campioni.
const std::array<Vec2, 3> uv{Vec2(0, 0), Vec2(1, 0), Vec2(0, 1)};
bool verify(const BSplineSurface &s, Vec3 origin, const Ribbons &sides, double tolerance, double &position, double &sine) {
    position = sine = 0.;
    const int n = s.uDegree();
    for (int e = 0; e < 3; ++e) {
        const auto a = uv[e], b = uv[(e + 1) % 3];
        auto along = [&](int degree, int k) { return basis(degree, P({a[k], b[k]}), P({1. - a[k], 1. - b[k]})); };
        const auto x = along(n, 0), y = along(n, 1), dx = along(n - 1, 0), dy = along(n - 1, 1);
        HCurve h, du, dv;
        auto add = [&](HCurve &f, int i, int j, const P &w) { f.add(s.pole(i, j) - origin, w * s.weight(i, j)); };
        for (int i = 0; i <= n; ++i)
            for (int j = 0; j <= n; ++j) {
                add(h, i, j, x[i] * y[j]);
                if (i < n) {
                    add(du, i + 1, j, dx[i] * y[j]);
                    add(du, i, j, dx[i] * y[j] * (-1.));
                }
                if (j < n) {
                    add(dv, i, j + 1, x[i] * dy[j]);
                    add(dv, i, j, x[i] * dy[j] * (-1.));
                }
            }
        const auto &side = sides[e];
        position = std::max(position, gap(side.path, h));
        const auto f = wedge(h.direction(du), h.direction(dv));
        const auto c = wedge(f, side.normal);
        const auto d = scalar(f, side.normal);
        const double lower = std::max(minimum(d), minimum(d * (-1.)));
        if (!(lower > 0.))
            return false;
        sine = std::max(sine, std::hypot(maximum(c[0]), maximum(c[1]), maximum(c[2])) / lower);
        if (!(position <= tolerance && sine <= angularResolution()))
            return false;
    }
    return true;
}

// Partizione comune fra bordo, curva UV e griglia del supporto.
// Le intersezioni con U=k si trovano come zeri di U-kW, anche se la
// curva torna sulla stessa linea. Le campate non vengono concatenate per fit.
std::vector<double> partition(const Side &side) {
    auto range = side.edge.range;
    if (side.edge.curve && side.edge.curve->type() == CurveType::Circle)
        return {range.lo, range.hi};
    std::set<double> cuts{range.lo, range.hi};
    auto add = [&](double t) {
        if (t > range.lo && t < range.hi)
            cuts.insert(t);
        require(cuts.size() <= 65, "troppe campate di contatto");
    };
    if (auto s = dynamic_cast<const BSplineSurface *>(side.face->surface.get())) {
        require(bool(side.fin.pcurve), "rifilo mancante");
        for (double t : side.fin.pcurve->breakpoints(range))
            add(t);
        const auto initial = cuts;
        const auto u = s->uBreakpoints(s->uDomain()), v = s->vBreakpoints(s->vDomain());
        for (auto it = initial.begin(); std::next(it) != initial.end(); ++it) {
            Interval a{*it, *std::next(it)};
            auto p = trace(side.fin, a, true);
            auto split = [&](const P &f, const auto &knots) {
                for (size_t j = 1; j + 1 < knots.size(); j++) {
                    cancellationPoint();
                    auto h = f - p.w * knots[j];
                    if (minimum(h) >= 0. || minimum(h * (-1.)) >= 0.)
                        continue;
                    for (double t : h.roots(0.))
                        if (t > 0. && t < 1.)
                            add(a.lo + t * a.length());
                }
            };
            split(p.u, u);
            split(p.v, v);
        }
    }
    if (side.edge.curve)
        for (double t : side.edge.curve->breakpoints(range))
            add(t);
    return {cuts.begin(), cuts.end()};
}

P subarc(const P &p, double a, double b) {
    P left, unused, result;
    p.split(b, left, unused);
    left.split(a / b, unused, result);
    return result;
}
struct Strip {
    int side;
    double lo, hi;
    Boundary data;
    Strip slice(double a, double b) const {
        auto f = *this;
        if (a == lo && b == hi)
            return f;
        auto trim = [&](P &p) { p = subarc(p, (a - lo) / (hi - lo), (b - lo) / (hi - lo)); };
        trim(f.data.path.w);
        for (auto &p : f.data.path.x)
            trim(p);
        for (auto &p : f.data.normal)
            trim(p);
        f.lo = a;
        f.hi = b;
        return f;
    }
};

// Basi B-spline e derivate ristrette alla retta di contatto.
// Cox-de Boor su polinomi di Bernstein, senza collocazione.
struct BasisJet {
    P value, derivative;
};
using Knots = std::vector<double>;
std::vector<BasisJet> restrictedBasis(const Knots &k, int n, double a, double b) {
    std::vector<BasisJet> basis;
    double mid = .5 * (a + b);
    int span = mid == 1. ? int(k.size()) - n - 2 : int(std::upper_bound(k.begin(), k.end(), mid) - k.begin()) - 1;
    require(span >= n && span + n + 1 < int(k.size()), "parametro esterno al raccordo");
    for (int i = 0; i < int(k.size()) - 1; i++)
        basis.push_back({P({i == span ? 1. : 0.}), P({0.})});
    for (int j = 1; j <= n; j++) {
        for (int i = 0; i < int(basis.size()) - 1; i++) {
            double x = k[i + j] - k[i], y = k[i + j + 1] - k[i + 1];
            auto p = basis[i].value * (x > 0. ? 1. / x : 0.), q = basis[i + 1].value * (y > 0. ? 1. / y : 0.);
            basis[i] = {p * P({a - k[i], b - k[i]}) + q * P({k[i + j + 1] - a, k[i + j + 1] - b}), (p - q) * double(j)};
        }
        basis.pop_back();
    }
    return basis;
}
struct Term {
    int id;
    P value, du, dv;
};
struct Constraint {
    Boundary data;
    int side;
    std::vector<Term> terms;
};
std::vector<Constraint> constraints(const std::vector<Strip> &all, const Knots &u, const Knots &v, int n) {
    std::vector<Constraint> out;
    for (const auto &s : all) {
        std::set<double> cuts{s.lo, s.hi};
        auto add = [&](double t) {
            if (t > s.lo && t < s.hi)
                cuts.insert(t);
        };
        if (s.side != 2)
            for (double q : u)
                add(s.side == 0 ? q : 1. - q);
        if (s.side != 0)
            for (double q : v)
                add(s.side == 1 ? q : 1. - q);
        auto at = [&](double f) { return (1. - f) * uv[s.side] + f * uv[(s.side + 1) % 3]; };
        for (auto it = cuts.begin(); std::next(it) != cuts.end(); ++it) {
            double lo = *it, hi = *std::next(it);
            auto a = at(lo), b = at(hi);
            auto x = restrictedBasis(u, n, a.x(), b.x()), y = restrictedBasis(v, n, a.y(), b.y());
            Constraint c{s.slice(lo, hi).data, s.side, {}};
            for (int i = 0; i < int(x.size()); ++i)
                for (int j = 0; j < int(y.size()); ++j) {
                    auto h = x[i].value * y[j].value, du = x[i].derivative * y[j].value, dv = x[i].value * y[j].derivative;
                    if (maximum(h) || maximum(du) || maximum(dv))
                        c.terms.push_back({i * int(y.size()) + j, h, du, dv});
                }
            out.push_back(std::move(c));
        }
    }
    return out;
}

// Unica rete C1. Sui tratti attraversati dalla diagonale si impongono
// esattamente le stesse identità proiettive degli altri due lati.
// Non occorre che le diverse campate abbiano la stessa parametrizzazione.
bool impose(const std::vector<Constraint> &equations, Net &net, int ny, double scale, bool rational) {
    const int dim = rational ? 4 : 3;
    std::map<int, int> unknown;
    std::vector<double> x;
    for (const auto &c : equations)
        for (auto &p : c.terms)
            if (unknown.emplace(p.id, int(x.size())).second)
                x.insert(x.end(), net[p.id].begin(), net[p.id].begin() + dim);
    if (x.size() > 480)
        return false;
    std::vector<std::vector<double>> rows;
    for (const auto &c : equations) {
        cancellationPoint();
        auto h = c.data.path;
        for (auto &p : h.x)
            p = p * (1. / scale);
        const auto &f = c.data.normal;
        const std::array<P, 4> plane{f[0] * h.w, f[1] * h.w, f[2] * h.w, scalar(f, h.x) * (-1.)};
        for (int component = 0; component < 4; ++component) {
            const auto start = rows.size();
            for (auto &term : c.terms) {
                const auto &d = c.side == 2 ? term.du : term.dv;
                for (int k = 0; k < 4; k++) {
                    if (component < 3 && k != 3 && k != component)
                        continue;
                    const P p = component == 3 ? plane[k] * d : term.value * (k == 3 ? h.x[component] * (-1.) : h.w);
                    if (start + p.coefficients().size() > 4096)
                        return false;
                    while (rows.size() < start + p.coefficients().size())
                        rows.emplace_back(x.size() + 1, 0.);
                    int col = k < dim ? unknown.at(term.id) + k : int(x.size());
                    int j = 0;
                    for (double a : p.coefficients())
                        rows[start + j++][col] += k < dim ? a : -a;
                }
            }
        }
    }
    if (rational)
        for (int id : {0, ny - 1, int(net.size()) - ny}) {
            if (!unknown.count(id))
                continue;
            rows.emplace_back(x.size() + 1, 0.);
            rows.back()[unknown.at(id) + 3] = rows.back().back() = 1.;
        }
    for (auto &r : rows) {
        double m = 0.;
        for (auto a : r)
            m = std::max(m, std::abs(a));
        if (m > 0.)
            for (double &a : r)
                a /= m;
    }
    // Selezione del rango su righe normalizzate. Le direzioni che
    // amplificano il rumore delle coordinate globali non determinano
    // la rete. checkedSpans verifica comunque tutti i vincoli originali.
    project(rows, x, std::sqrt(kMachineEpsilon));
    for (auto [id, slot] : unknown)
        std::copy_n(x.begin() + slot, dim, net[id].begin());
    return true;
}

bool checkedSpans(const BSplineSurface &s, Vec3 origin, const std::vector<Constraint> &equations, double tolerance, double &pos,
                  double &angle) {
    pos = angle = 0.;
    for (auto &c : equations) {
        HCurve h, du, dv;
        for (auto &term : c.terms) {
            int i = term.id / s.vPoleCount(), j = term.id % s.vPoleCount();
            auto p = s.pole(i, j) - origin;
            auto w = s.weight(i, j);
            h.add(p, term.value * w);
            du.add(p, term.du * w);
            dv.add(p, term.dv * w);
        }
        pos = std::max(pos, gap(h, c.data.path));
        auto normal = wedge(h.direction(du), h.direction(dv));
        auto twist = wedge(normal, c.data.normal);
        auto d = scalar(normal, c.data.normal);
        double lower = std::max(minimum(d), minimum(d * (-1.)));
        if (!(lower > 0.))
            return false;
        angle = std::max(angle, std::hypot(maximum(twist[0]), maximum(twist[1]), maximum(twist[2])) / lower);
        if (!(angle <= angularResolution() && pos <= tolerance))
            return false;
    }
    // Una sola proiezione affine per tutta la pezza. Nelle coordinate
    // locali della cella si controlla la congruenza D J D, con D la
    // diagonale delle due ampiezze. Il certificato include la diagonale.
    auto o = s.point(0, 0), x = s.point(1, 0) - o, y = s.point(0, 1) - o, z = cross(x, y);
    double det = squaredNorm(z);
    if (!(det > angularResolution() * angularResolution() * squaredNorm(x) * squaredNorm(y)))
        return false;
    auto u = cross(y, z) / det, v = cross(z, x) / det;
    for (auto &cell : *s.cachedBezierPatches()) {
        auto a = cell.uDomain(), b = cell.vDomain();
        if (a.lo + b.lo > 1.)
            continue;
        Net q;
        for (int i = 0; i < cell.uPoleCount(); ++i)
            for (int j = 0; j < cell.vPoleCount(); ++j) {
                auto p = cell.pole(i, j) - o;
                auto w = cell.weight(i, j);
                q.push_back({dot(p, u) * w * a.length(), dot(p, v) * w * b.length(), 0., w});
            }
        if (!monotone(q, s.uDegree(), 4, 2))
            return false;
    }
    return true;
}

SurfacePtr splinePatch(const std::array<Side, 3> &sides, const std::array<Knots, 3> &cuts, Vec3 origin, double tolerance, double &pos,
                       double &angle) {
    std::vector<Strip> all;
    std::set<double> U, V, diagonal;
    bool rational = false;
    Vec3 corner[3];
    for (int e = 0; e < 3; e++) {
        const auto &side = sides[e];
        auto range = side.edge.range;
        corner[e] = side.edge.curve->point(side.forward ? range.lo : range.hi) - origin;
        for (size_t j = 1; j < cuts[e].size(); j++) {
            Interval a{cuts[e][j - 1], cuts[e][j]};
            auto normalized = [&](double t) {
                return side.forward ? (t - range.lo) / range.length() : (range.hi - t) / range.length();
            };
            auto h = ribbon(side, a, origin, tolerance);
            rational |= maximum(h.path.w - P({1.})) > 0.;
            auto lo = normalized(side.forward ? a.lo : a.hi), hi = normalized(side.forward ? a.hi : a.lo);
            require(hi > lo, "intervallo di contatto degenere");
            all.push_back({e, lo, hi, std::move(h)});
            if (lo > 0.) {
                double t = e == 0 ? lo : 1. - lo;
                require(t > 0. && t < 1., "nodo indistinguibile da un estremo");
                (e == 2 ? V : e == 1 ? diagonal : U).insert(t);
            }
        }
    }
    double scale = std::max({norm(corner[0]), norm(corner[1]), norm(corner[2])});
    require(scale > 0., "contorno nullo");
    for (int n = 2; n <= 5; n++)
        for (int refine : {0, 1, 2}) {
            // Le interruzioni del lato diagonale sono sempre vincoli.
            // Non sono necessariamente nuovi nodi della rete: le stesse
            // linee U,V possono già produrre il cambio di campata.
            if (refine == 1 && U.empty() && V.empty())
                continue;
            if (refine == 2 && diagonal.empty())
                continue;
            auto knots = [&](const auto &inner) {
                Knots k(n + 1, 0.);
                if (refine)
                    for (double t : inner)
                        k.insert(k.end(), n - 1, t);
                k.insert(k.end(), n + 1, 1.);
                return k;
            };
            auto grid = U;
            if (refine == 2) {
                grid.insert(diagonal.begin(), diagonal.end());
                if (grid == U)
                    continue;
            }
            auto u = knots(grid), v = knots(V);
            int nx = int(u.size()) - n - 1, ny = int(v.size()) - n - 1;
            if (nx * ny > 1024)
                continue;
            auto greville = [&](const Knots &k, int i) { return std::accumulate(k.begin() + i + 1, k.begin() + i + n + 1, 0.) / n; };
            Net net;
            for (int i = 0; i < nx; i++)
                for (int j = 0; j < ny; j++) {
                    auto a = greville(u, i), b = greville(v, j);
                    auto p = ((1. - a - b) * corner[0] + a * corner[1] + b * corner[2]) / scale;
                    net.push_back({p.x(), p.y(), p.z(), 1.});
                }
            auto equations = constraints(all, u, v, n);
            if (!impose(equations, net, ny, scale, rational))
                break;
            std::vector<Vec3> poles;
            Knots weights;
            for (auto &h : net) {
                if (!(h[3] > 0. && std::isfinite(h[3])))
                    break;
                poles.push_back(origin + Vec3(h[0], h[1], h[2]) * (scale / h[3]));
                weights.push_back(h[3]);
            }
            if (poles.size() != net.size())
                continue;
            auto s = std::make_shared<BSplineSurface>(n, n, u, v, nx, ny, poles, weights);
            if (checkedSpans(*s, origin, equations, tolerance, pos, angle))
                return s;
        }
    throw std::domain_error("Raccordo a tre supporti: nessuna rete C1 verificata sulle campate attraversate");
}

SurfacePtr patch(const std::array<Side, 3> &sides, double tolerance, double &position, double &sine) {
    Vec3 origin;
    for (const auto &side : sides) {
        const auto &edge = side.edge;
        require(edge.curve && edge.range.isFinite() && edge.range.length() > 0., "bordo mancante o nullo");
        origin += edge.curve->point(side.forward ? edge.range.lo : edge.range.hi) / 3.;
    }
    std::array<std::vector<double>, 3> cuts;
    bool multiple = false;
    for (int e = 0; e < 3; e++) {
        cuts[e] = partition(sides[e]);
        multiple |= cuts[e].size() > 2;
    }
    if (multiple)
        return splinePatch(sides, cuts, origin, tolerance, position, sine);
    Ribbons data;
    int first = 2;
    double scale = 0.;
    for (int e = 0; e < 3; ++e) {
        data[e] = ribbon(sides[e], sides[e].edge.range, origin, tolerance);
        first = std::max(first, data[e].path.w.degree());
        const auto &p = data[e].path.x;
        for (int i = 0; i <= p[0].degree(); ++i)
            scale = std::max(scale, std::hypot(p[0].coefficients()[i], p[1].coefficients()[i], p[2].coefficients()[i]));
    }
    require(scale > 0., "contorno nullo");
    auto local = data;
    for (auto &a : local)
        for (auto &p : a.path.x)
            p = p * (1. / scale);
    for (int n = first; n <= 8; ++n) {
        cancellationPoint();
        auto q = rectangle(solveNet(local, n), n);
        if (!std::all_of(q.begin(), q.end(), [](const auto &a) { return a[3] > 0. && std::isfinite(a[3]); }))
            continue;
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (auto &h : q) {
            const auto p = origin + Vec3(h[0], h[1], h[2]) * (scale / h[3]);
            poles.push_back(p);
            weights.push_back(h[3]);
            for (int k = 0; k < 3; ++k)
                h[k] = (p[k] - origin[k]) * h[3];
        }
        if (!regular(q, n))
            continue;
        std::vector<double> knots(n + 1, 0.);
        knots.resize(2 * n + 2, 1.);
        auto s = std::make_shared<BSplineSurface>(n, n, knots, knots, n + 1, n + 1, poles, weights);
        if (verify(*s, origin, data, tolerance, position, sine))
            return s;
    }
    throw std::domain_error(
        "Raccordo a tre supporti: tangenza o regolarità non verificata con una pezza razionale di grado fino a otto");
}
Body::BuildFin use(int e, int id, bool forward, const Edge &edge, double tolerance, double &bound) {
    auto range = edge.range;
    const auto a = uv[e], b = uv[(e + 1) % 3];
    if (const auto *circle = dynamic_cast<const Circle<3> *>(edge.curve.get())) {
        // L'arco spaziale resta parametrizzato in radianti. Solo la
        // SP-curve usa Hermite cubica con resto h^4 max|p''''|/384.
        const auto start = forward ? a : b;
        const auto delta = forward ? b - a : a - b;
        double L = range.length(), T = std::tan(L / 4.);
        double fourth = (16. + 40. * T * T + 24. * T * T * T * T) / 32.;
        double rate = 2. * circle->radius() * std::tan(.5 * L);
        int pieces = 1;
        double error = 0.;
        do {
            error = rate * fourth * std::pow(L / pieces, 4) / 384.;
            if (error + bound <= tolerance && error <= circle->radius() * angularResolution())
                break;
            pieces *= 2;
        } while (pieces <= 4096);
        require(pieces <= 4096, "conversione del parametro circolare fuori precisione");
        std::vector<double> knots(4, range.lo);
        std::vector<Vec2> poles;
        for (int j = 0; j <= pieces; ++j) {
            double t = double(j) / pieces;
            double y = std::tan((t - .5) * L * .5);
            double f = j == 0 ? 0. : j == pieces ? 1. : .5 * (1. + y / T);
            auto value = start + delta * f;
            auto handle = delta * ((1. + y * y) * L / (12. * T * pieces));
            if (j > 0)
                poles.push_back(value - handle);
            poles.push_back(value);
            if (j < pieces)
                poles.push_back(value + handle);
            if (j > 0 && j < pieces)
                knots.insert(knots.end(), 3, range.lo + L * t);
        }
        knots.insert(knots.end(), 4, range.hi);
        bound += error;
        return {id, forward, std::make_shared<BSplineCurve<2>>(3, knots, poles), bound};
    }
    return {id, forward,
            std::make_shared<BSplineCurve<2>>(1, std::vector<double>{range.lo, range.lo, range.hi, range.hi},
                                              std::vector<Vec2>{forward ? a : b, forward ? b : a})};
}

void checkSense(const Side &c, const Surface &s, int k) {
    const auto &fin = c.fin;
    const auto &f = *c.face;
    const auto &edge = c.edge;
    require(bool(fin.pcurve), "manca la curva di contatto");
    const auto p = fin.pcurve->point(edge.range.lo + .5 * edge.range.length());
    const auto mid = .5 * (uv[k] + uv[(k + 1) % 3]);
    const double sign = (c.forward == fin.sense ? -1. : 1.) * (f.sense ? 1. : -1.);
    require(sign * dot(f.surface->normal(p.x(), p.y()), s.normal(mid.x(), mid.y())) > 0.,
            "la pezza e il supporto proseguirebbero dallo stesso lato");
}
// Il verso delle fin cambia dopo una riflessione. La scelta dei lati
// U,V e della diagonale deve invece restare invariata. Si ordinano gli
// indici topologici, riportando poi le SP-curve nel ciclo originale.
// Nessuna permutazione per le corde interne (già in ordine di faccia).
struct Layout {
    std::array<int, 3> slot{0, 1, 2};
    bool reversed = false;
    std::array<Side, 3> sides;
    Layout(const std::array<Side, 3> &input) : sides(input) {
        if (!input[0].fin.edge.valid())
            return;
        if (std::none_of(input.begin(), input.end(), [](auto &s) { return partition(s).size() > 2; }))
            return;
        std::array<int, 3> order{0, 1, 2};
        std::sort(order.begin(), order.end(), [&](int i, int j) { return input[i].fin.edge.index < input[j].fin.edge.index; });
        for (int i = 1; i < 3; i++)
            if (input[order[i]].fin.edge == input[order[i - 1]].fin.edge)
                return;
        reversed = (order[0] + 1) % 3 != order[1];
        for (int i = 0; i < 3; i++) {
            int old = order[i];
            sides[i] = input[old];
            slot[old] = i;
            if (reversed)
                sides[i].forward = !sides[i].forward;
        }
    }
    Body::BuildFin fin(const Surface &surface, int i, int id, double tolerance, double &bound) const {
        auto &s = sides[slot[i]];
        checkSense(s, surface, slot[i]);
        auto result = use(slot[i], id, s.forward, s.edge, tolerance, bound);
        if (reversed)
            result.sense = !result.sense;
        return result;
    }
};
Body makePatch(const std::array<Side, 3> &contacts, double tolerance, double &position, double &sine) {
    Layout layout(contacts);
    auto s = patch(layout.sides, tolerance, position, sine);
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFin> loop;
    int flip = 0;
    const double gapBound = position;
    for (int i = 0; i < 3; ++i) {
        const auto &c = contacts[i];
        const auto &fin = c.fin;
        const auto &e = c.edge;

        const int j = (i + 1) % 3;
        points.push_back(e.curve->point(c.forward ? e.range.lo : e.range.hi));
        edges.push_back({c.forward ? i : j, c.forward ? j : i, e.curve, e.range});
        double bound = gapBound;
        loop.push_back(layout.fin(*s, i, i, tolerance, bound));
        position = std::max(position, bound);
        flip += fin.sense == c.forward;
    }
    if (flip > 1) {
        std::reverse(loop.begin(), loop.end());
        for (auto &f : loop)
            f.sense = !f.sense;
    }
    Body result = Body::buildSheet(points, edges, {{s, (flip <= 1) != layout.reversed, {loop}}});
    require(checkBody(result, {true, true, true}).empty(), "la pezza non è valida");
    return result;
}

std::array<Side, 3> fromFins(const std::array<TriangleContact, 3> &t) {
    return {sideOf(t[0]), sideOf(t[1]), sideOf(t[2])};
}

// Quando manca il ciclo libero, le due facce consecutive devono avere
// una giunzione comune con un unico punto interno di tangenza orientata.
// Il prodotto misto delle due normali omogenee con la tangente ha
// uno zero semplice anche quando una singola componente si annulla
// al secondo ordine. Verifichiamo poi le normali orientate in 3D.
Vec3 outward(const Side &s, double t) {
    require(bool(s.fin.pcurve), "manca la curva sul supporto");
    auto uv = s.fin.pcurve->point(t);
    return (s.face->sense ? 1. : -1.) * s.face->surface->normal(uv.x(), uv.y());
}
struct Junction {
    FinId from, to;
    double t;
};
Junction tangency(const Body &b, FaceId a, FaceId c) {
    Junction result{};
    for (auto loop : b.face(a).loops)
        for (auto f : b.loopFins(loop)) {
            const auto &edge = b.edge(b.fin(f).edge);
            if (b.isLaminar(b.fin(f).edge))
                continue;
            auto g = b.otherFin(f);
            if (b.finFace(g) != c)
                continue;
            auto x = sideOf({&b, f, true}), y = sideOf({&b, g, true});
            require(edge.curve && edge.range.isFinite() && edge.range.length() > 0. && edge.curve->type() != CurveType::Circle,
                    "giunzione senza parametro razionale comune");
            auto cuts = partition(x), other = partition(y);
            std::set<double> spans(cuts.begin(), cuts.end());
            spans.insert(other.begin(), other.end());
            for (auto it = spans.begin(); std::next(it) != spans.end(); ++it) {
                cancellationPoint();
                Interval range{*it, *std::next(it)};
                auto origin = edge.curve->point(range.lo);
                auto jet = ribbon(x, range, origin, linearResolution());
                auto nx = jet.normal;
                auto ny = ribbon(y, range, origin, linearResolution()).normal;
                auto d = wedge(nx, ny);
                const auto &h = jet.path;
                HCurve dh{{h.x[0].derivative(), h.x[1].derivative(), h.x[2].derivative()}, h.w.derivative()};
                auto direction = h.direction(dh);
                auto twist = scalar(d, direction);
                const double speed = std::max({maximum(direction[0]), maximum(direction[1]), maximum(direction[2])});
                require(speed > 0. && maximum(twist) > angularResolution() * speed,
                        "giunzione tangente su un intervallo, specificare il contorno");
                for (double u : twist.roots(0.)) {
                    if (u == 1.)
                        continue; // al nodo interno decide il tratto di destra
                    double t = range.lo + range.length() * u;
                    if (!(t > edge.range.lo && t < edge.range.hi))
                        continue;
                    if (distance(outward(x, t), outward(y, t)) > angularResolution())
                        continue;
                    require(!result.from.valid(), "più punti di tangenza fra gli stessi supporti, specificare il contorno");
                    result = {f, g, t};
                }
            }
        }
    require(result.from.valid(), "nessun contatto interno isolato sulla giunzione comune");
    return result;
}

// La retta UV incontra il contorno solo sui due lati assegnati.
// Isolamento sul rifilo intero, inclusi eventuali anelli interni.
// Su ciascuna giunzione la distanza orientata deve avere uno zero semplice.
void checkChord(const Body &body, FaceId face, FinId start, FinId end, Vec2 a, Vec2 b) {
    auto d = b - a;
    require(norm(d) > 0., "corda di contatto nulla");
    for (auto loop : body.face(face).loops)
        for (auto id : body.loopFins(loop)) {
            const auto &f = body.fin(id);
            require(bool(f.pcurve), "rifilo mancante");
            const auto &e = body.edge(f.edge);
            auto cuts = f.pcurve->breakpoints(e.range);
            int sign = 0;
            for (size_t i = 1; i < cuts.size(); i++) {
                auto p = trace(f, {cuts[i - 1], cuts[i]}, true);
                auto h = (p.v - p.w * a.y()) * d.x() - (p.u - p.w * a.x()) * d.y();
                if (id == start || id == end) {
                    // Derivata di h/W. Una sola intersezione trasversale.
                    auto m = h.derivative() * p.w - h * p.w.derivative();
                    if (!sign)
                        sign = m.evaluate(.5) > 0. ? 1 : -1;
                    require(minimum(m * double(sign)) > 0., "intersezione UV non univoca con la giunzione");
                } else {
                    require(minimum(h) > 0. || minimum(h * (-1.)) > 0., "la linea di contatto può attraversare un altro rifilo");
                }
            }
        }
}

Vec2 junctionUV(const Fin &f, double t) {
    require(bool(f.pcurve), "rifilo mancante");
    Vec2 p = f.pcurve->point(t);
    // Una coordinata costante sui poli è costante anche sulla curva
    // razionale. Evitare di introdurre due nodi diversi arrotondando 1.
    if (auto s = dynamic_cast<const BSplineCurve<2> *>(f.pcurve.get()))
        for (int i = 0; i < 2; ++i) {
            auto a = s->poles().front()[i];
            if (std::all_of(s->poles().begin(), s->poles().end(), [&](Vec2 q) { return q[i] == a; }))
                p[i] = a;
        }
    return p;
}
Side interiorSide(const Body &body, FaceId face, const Junction &before, const Junction &after) {
    auto a = junctionUV(body.fin(before.to), before.t);
    auto b = junctionUV(body.fin(after.from), after.t);
    checkChord(body, face, before.to, after.from, a, b);
    Side s{&body.face(face), {}, {}, true};
    s.fin.pcurve = std::make_shared<BSplineCurve<2>>(1, Knots{0., 0., 1., 1.}, std::vector<Vec2>{a, b});
    s.edge.range = {0., 1.};
    auto surface = dynamic_cast<const BSplineSurface *>(s.face->surface.get());
    if (!surface) {
        require(s.face->surface->type() == SurfaceType::Plane, "occorre una traccia razionale sulla faccia");
        s.edge.curve = std::make_shared<BSplineCurve<3>>(
            1, Knots{0., 0., 1., 1.}, std::vector<Vec3>{s.face->surface->point(a.x(), a.y()), s.face->surface->point(b.x(), b.y())});
        return s;
    }
    require(!surface->isUPeriodic() && !surface->isVPeriodic(), "specificare il ramo della superficie periodica");
    const auto cuts = partition(s);
    std::vector<BSplineCurve<3>> curves;
    const auto origin = surface->point(a.x(), a.y());
    double last = 1.;
    for (size_t i = 1; i < cuts.size(); i++) {
        auto p = trace(s.fin, {cuts[i - 1], cuts[i]}, true);
        auto h = splineJet(*surface, p, origin).path;
        require(minimum(h.w) > 0. && h.w.degree() <= 8, "grado o pesi della linea di contatto non supportati");
        std::vector<Vec3> poles;
        Knots weights;
        for (int j = 0; j <= h.w.degree(); j++) {
            auto w = h.w.coefficients()[j];
            poles.push_back(origin + Vec3(h.x[0].coefficients()[j], h.x[1].coefficients()[j], h.x[2].coefficients()[j]) / w);
            weights.push_back(last * w / h.w.coefficients()[0]);
        }
        last = weights.back();
        Knots k(h.w.degree() + 1, 0.);
        k.resize(2 * k.size(), 1.);
        curves.emplace_back(h.w.degree(), k, poles, weights);
    }
    s.edge.curve = std::make_shared<BSplineCurve<3>>(joinBezierPieces(curves, cuts));
    return s;
}
std::array<Side, 3> interiorSides(const Body &b, const std::array<FaceId, 3> &f) {
    std::array<Junction, 3> ends;
    for (int i = 0; i < 3; i++)
        ends[i] = tangency(b, f[i], f[(i + 1) % 3]);
    std::array<Side, 3> sides;
    for (int i = 0; i < 3; i++)
        sides[i] = interiorSide(b, f[i], ends[(i + 2) % 3], ends[i]);
    auto normal = cross(sides[0].edge.curve->point(1.) - sides[0].edge.curve->point(0.),
                        sides[1].edge.curve->point(1.) - sides[0].edge.curve->point(0.));
    bool flip = dot(normal, outward(sides[0], 0.)) < 0.;
    for (auto &s : sides)
        s.fin.sense = flip;
    return sides;
}

// Ciclo libero univoco. Le facce si seguono attraverso gli indici
// dei vertici, senza proiettare né riassociare spigoli vicini.
std::array<Side, 3> automaticSides(const Body &b, std::array<FaceId, 3> faces) {
    std::sort(faces.begin(), faces.end(), [](auto a, auto b) { return a.index < b.index; });
    for (int i = 0; i < 3; i++)
        require(b.contains(faces[i]) && faces[i] != faces[(i + 1) % 3], "selezionare tre facce distinte");
    std::map<int, std::vector<FinId>> links;
    for (auto id : faces)
        for (auto ring : b.face(id).loops)
            for (auto f : b.loopFins(ring))
                if (b.isLaminar(b.fin(f).edge))
                    links[b.finEnd(f).index].push_back(f);
    std::array<TriangleContact, 3> loop{};
    bool found = false;
    for (auto &entry : links)
        for (auto i : entry.second) {
            if (b.finFace(i) != faces[0])
                continue;
            cancellationPoint();
            auto next = links.find(b.finStart(i).index);
            if (next == links.end())
                continue;
            for (auto j : next->second) {
                if (b.finFace(j) == faces[0])
                    continue;
                auto last = links.find(b.finStart(j).index);
                if (last == links.end())
                    continue;
                for (auto k : last->second) {
                    if (b.finStart(k) != b.finEnd(i) || b.finFace(k) == faces[0] || b.finFace(k) == b.finFace(j))
                        continue;
                    require(!found, "più aperture fra le stesse facce, selezionare il contorno");
                    found = true;
                    int e = 0;
                    for (auto f : {i, j, k})
                        loop[e++] = {&b, f, !b.fin(f).sense};
                }
            }
        }
    if (found) {
        auto sides = fromFins(loop);
        bool compatible = true;
        for (int i = 0; i < 3; i++) {
            const auto &a = sides[i], &b = sides[(i + 1) % 3];
            compatible &= distance(outward(a, a.forward ? a.edge.range.hi : a.edge.range.lo),
                                   outward(b, b.forward ? b.edge.range.lo : b.edge.range.hi)) <= angularResolution();
        }
        if (compatible)
            return sides;
    }
    return interiorSides(b, faces);
}

} // namespace

Body detail::contactTriangle(const std::array<TriangleContact, 3> &contacts, double tolerance, double &position, double &sine) {
    return makePatch(fromFins(contacts), tolerance, position, sine);
}

Body detail::automaticTriangle(const Body &b, std::array<FaceId, 3> faces, double tolerance, double &position, double &sine) {
    return makePatch(automaticSides(b, faces), tolerance, position, sine);
}

Body blendThreeSupports(const Body &sheet, const std::array<EdgeId, 3> &edges, BodyHistory *history) {
    require(sheet.isSheet(), "selezionare i bordi liberi di una lamina");
    std::array<TriangleContact, 3> contacts;
    std::map<int, FinId> from;
    std::set<int> supports;
    for (auto id : edges) {
        require(sheet.contains(id) && sheet.isLaminar(id), "occorrono tre bordi liberi");
        const auto &e = sheet.edge(id);
        const auto f = e.forward.valid() ? e.forward : e.backward;
        require(from.emplace(sheet.finEnd(f).index, f).second && supports.insert(sheet.finFace(f).index).second,
                "occorrono tre bordi e tre facce distinte");
    }
    int start = from.begin()->first, v = start;
    for (auto &side : contacts) {
        const auto it = from.find(v);
        require(it != from.end(), "i bordi non formano un ciclo");
        const auto f = it->second;
        side = {&sheet, f, !sheet.fin(f).sense};
        v = sheet.finStart(f).index;
        from.erase(it);
    }
    require(v == start, "contorno aperto");
    double pos, angle;
    Layout layout(fromFins(contacts));
    const auto surface = patch(layout.sides, linearResolution(), pos, angle);
    std::map<int, int> vertices, links, faces;
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> curves;
    std::vector<Body::BuildFace> skins;
    for (auto id : sheet.vertices()) {
        vertices[id.index] = int(points.size());
        points.push_back(sheet.vertex(id).point);
    }
    int free = 0;
    for (auto id : sheet.edgeIds()) {
        const auto &e = sheet.edge(id);
        links[id.index] = int(curves.size());
        curves.push_back(
            {vertices.at(sheet.edgeStart(id).index), vertices.at(sheet.edgeEnd(id).index), e.curve, e.range, e.tolerance});
        free += sheet.isLaminar(id);
    }
    for (auto id : sheet.faces()) {
        const auto &f = sheet.face(id);
        faces[id.index] = int(skins.size());
        Body::BuildFace face{f.surface, f.sense, {}};
        for (auto loop : f.loops) {
            std::vector<Body::BuildFin> fins;
            for (auto fin : sheet.loopFins(loop)) {
                const auto &entry = sheet.fin(fin);
                fins.push_back({links.at(entry.edge.index), entry.sense, entry.pcurve, entry.pcurveTolerance});
            }
            face.loops.push_back(std::move(fins));
        }
        skins.push_back(std::move(face));
    }
    std::vector<Body::BuildFin> loop;
    for (int i = 0; i < 3; ++i) {
        auto &c = contacts[i];

        const auto edge = sheet.fin(c.fin).edge;
        double bound = pos;
        loop.push_back(layout.fin(*surface, i, links.at(edge.index), linearResolution(), bound));
    }
    const int generated = int(skins.size());
    skins.push_back({surface, !layout.reversed, {loop}});
    Body result = free == 3 ? Body::build(points, curves, skins) : Body::buildSheet(points, curves, skins);
    for (auto [id, target] : vertices)
        result.vertex(VertexId{target}).tolerance = sheet.vertex(VertexId{id}).tolerance;
    require(checkBody(result, {true, true, true}).empty(), "la frontiera ottenuta non è valida");
    if (free == 3)
        require(result.shells().size() == 1 && massProperties(result).volume > 0., "guscio chiuso invertito o disconnesso");
    if (history) {
        auto h = makeHistory({&sheet}, result);
        auto copy = [&](EntityKind k, const auto &table) {
            for (auto [id, target] : table)
                h.declareOrigins(k, target, {{0, k, id, HistoryRelation::Same}});
        };
        copy(EntityKind::Face, faces);
        copy(EntityKind::Edge, links);
        copy(EntityKind::Vertex, vertices);
        std::vector<HistoryLink> origins;
        for (auto id : edges)
            origins.push_back({0, EntityKind::Edge, id.index, HistoryRelation::Generated});
        h.declareOrigins(EntityKind::Face, generated, origins);
        *history = std::move(h);
    }
    return result;
}
} // namespace ForgeCad::Kernel

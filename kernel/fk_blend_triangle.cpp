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

Field splineNormal(const BSplineSurface &s, const Parameters &uv, Vec3 origin, const HCurve &edge, double tolerance) {
    require(minimum(uv.w) > 0., "peso UV non positivo");
    const int m = s.uDegree(), n = s.vDegree();
    require((m + n) * std::max(uv.u.degree(), uv.v.degree()) <= 32, "grado della composizione oltre il limite");
    for (const auto &patch : *s.cachedBezierPatches()) {
        cancellationPoint();
        auto span = [&](const P &p, Interval d) { return (p - uv.w * d.lo) * (1. / d.length()); };
        const P u = span(uv.u, patch.uDomain()), v = span(uv.v, patch.vDomain());
        if (minimum(u) < 0. || minimum(uv.w - u) < 0. || minimum(v) < 0. || minimum(uv.w - v) < 0.)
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
        require(gap(edge, h) <= tolerance, "bordo e rifilo NURBS non coincidono");
        return wedge(h.direction(du), h.direction(dv));
    }
    throw std::domain_error("Raccordo a tre supporti: rifilo non contenuto in una campata NURBS");
}

Field normalField(const TriangleContact &c, const HCurve &path, Vec3 origin, double tolerance) {
    const auto &body = *c.body;
    const auto &fin = body.fin(c.fin);
    const auto &s = *body.face(body.finFace(c.fin)).surface;
    if (const auto *bs = dynamic_cast<const BSplineSurface *>(&s))
        return splineNormal(*bs, trace(fin, body.edge(fin.edge).range, c.forward), origin, path, tolerance);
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

Boundary ribbon(const TriangleContact &c, Vec3 origin, double tolerance) {
    const auto &e = c.body->edge(c.body->fin(c.fin).edge);
    const auto *arc = dynamic_cast<const Circle<3> *>(e.curve.get());
    if (arc) {
        const auto &s = *c.body->face(c.body->finFace(c.fin)).surface;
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
        return {h, normalField(c, h, origin, tolerance)};
    }
    require(e.curve && (e.curve->type() == CurveType::Line || e.curve->type() == CurveType::BSpline),
            "il bordo deve avere un parametro razionale");
    const auto pieces = rationalBezierPieces(*e.curve, e.range);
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
    auto n = normalField(c, path, origin, tolerance);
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
void project(std::vector<std::vector<double>> &rows, std::vector<double> &x) {
    auto product = [&](const auto &a, const auto &b) { return std::inner_product(a.begin(), a.begin() + x.size(), b.begin(), 0.); };
    for (size_t i = 0; i < rows.size() && i < x.size(); ++i) {
        auto pivot = std::max_element(rows.begin() + i, rows.end(),
                                      [&](const auto &a, const auto &b) { return product(a, a) < product(b, b); });
        std::iter_swap(rows.begin() + i, pivot);
        auto &q = rows[i];
        double length = std::sqrt(product(q, q));
        if (!(length > kMachineEpsilon * rows.size()))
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

SurfacePtr patch(const std::array<TriangleContact, 3> &sides, double tolerance, double &position, double &sine) {
    Vec3 origin;
    for (const auto &side : sides) {
        const auto &edge = side.body->edge(side.body->fin(side.fin).edge);
        require(edge.curve && edge.range.isFinite() && edge.range.length() > 0., "bordo mancante o nullo");
        origin += edge.curve->point(side.forward ? edge.range.lo : edge.range.hi) / 3.;
    }
    Ribbons data;
    int first = 2;
    double scale = 0.;
    for (int e = 0; e < 3; ++e) {
        data[e] = ribbon(sides[e], origin, tolerance);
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

void checkSense(const TriangleContact &c, const Surface &s, int k) {
    const auto &body = *c.body;
    const auto &fin = body.fin(c.fin);
    const auto &f = body.face(body.finFace(c.fin));
    const auto &edge = body.edge(fin.edge);
    require(bool(fin.pcurve), "manca la curva di contatto");
    const auto p = fin.pcurve->point(edge.range.lo + .5 * edge.range.length());
    const auto mid = .5 * (uv[k] + uv[(k + 1) % 3]);
    const double sign = (c.forward == fin.sense ? -1. : 1.) * (f.sense ? 1. : -1.);
    require(sign * dot(f.surface->normal(p.x(), p.y()), s.normal(mid.x(), mid.y())) > 0.,
            "la pezza e il supporto proseguirebbero dallo stesso lato");
}
} // namespace

Body detail::contactTriangle(const std::array<TriangleContact, 3> &contacts, double tolerance, double &position, double &sine) {
    auto s = patch(contacts, tolerance, position, sine);
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFin> loop;
    int flip = 0;
    const double gapBound = position;
    for (int i = 0; i < 3; ++i) {
        const auto &c = contacts[i];
        const auto &fin = c.body->fin(c.fin);
        const auto &e = c.body->edge(fin.edge);
        checkSense(c, *s, i);
        const int j = (i + 1) % 3;
        points.push_back(e.curve->point(c.forward ? e.range.lo : e.range.hi));
        edges.push_back({c.forward ? i : j, c.forward ? j : i, e.curve, e.range});
        double bound = gapBound;
        loop.push_back(use(i, i, c.forward, e, tolerance, bound));
        position = std::max(position, bound);
        flip += fin.sense == c.forward;
    }
    if (flip > 1) {
        std::reverse(loop.begin(), loop.end());
        for (auto &f : loop)
            f.sense = !f.sense;
    }
    Body result = Body::buildSheet(points, edges, {{s, flip <= 1, {loop}}});
    require(checkBody(result, {true, true, true}).empty(), "la pezza non è valida");
    return result;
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
    const auto surface = patch(contacts, linearResolution(), pos, angle);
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
        checkSense(c, *surface, i);
        const auto edge = sheet.fin(c.fin).edge;
        double bound = pos;
        loop.push_back(use(i, links.at(edge.index), c.forward, sheet.edge(edge), linearResolution(), bound));
    }
    const int generated = int(skins.size());
    skins.push_back({surface, true, {loop}});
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

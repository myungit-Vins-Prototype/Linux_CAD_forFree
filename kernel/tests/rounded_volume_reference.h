#pragma once
#include <algorithm>
#include <cstddef>
#include <cmath>
#include <vector>

#include <stdexcept>
#include <utility>

// Riferimento volumetrico per vaschette rettangolari, indipendente dalla B-rep.
// I lati sono x0, x1, y0, y1. Il verticale (xi, yj) ha indice 2*i+j.
namespace rounded {
struct Cfg {
    double X, Y, H, R, Rv, z0, a;
    bool top[4], bot[4], ver[4];
    bool pocket, verticalFirst;
};
constexpr double pi = 3.1415926535897932384626433832795, half = pi / 2;
struct Rule {
    std::vector<std::pair<double, double>> xw;
    explicit Rule(int n) {
        for (int i = 1; i <= n; ++i) {
            double x = std::cos(pi * (i - .25) / (n + .5)), dp = 0;
            for (int it = 0; it < 10; ++it) {
                double p0 = 1, p1 = x;
                for (int k = 2; k <= n; ++k) {
                    double p = ((2 * k - 1) * x * p1 - (k - 1) * p0) / k;
                    p0 = p1;
                    p1 = p;
                }
                dp = n * (p0 - x * p1) / (1 - x * x);
                double next = x - p1 / dp;
                if (next == x)
                    break;
                x = next;
            }
            xw.push_back({x, 2 / ((1 - x * x) * dp * dp)});
        }
    }
    template <class F> double apply(double a, double b, F f) const {
        double sum = 0;
        for (auto [x, w] : xw)
            sum += w * f(.5 * ((b - a) * x + b + a));
        return sum * .5 * (b - a);
    }
};
template <class F> double adapt(double a, double b, F f, double target, int depth = 0) {
    static const Rule r8(8), r16(16);
    double coarse = r8.apply(a, b, f), fine = r16.apply(a, b, f);
    if (depth >= 20 || std::abs(coarse - fine) < target + 2e-14 * std::abs(fine))
        return fine;
    double m = .5 * (a + b);
    return adapt(a, m, f, target * .55, depth + 1) + adapt(m, b, f, target * .55, depth + 1);
}
// Calotta prima dello spessore P=(C-r cos v,C-r sin v,R sin u).
// C=Rv+g(1-cos(u-alpha)), r=C-K+R cos u. Imporre C(alpha)=Rv,
// C'(alpha)=0 e C(pi/2)=K raccorda il cono ai due cilindri.
// Il flusso di (0,y-B(z),0) si annulla sui piani orizzontali e sui
// cilindri, con B(z)=K-sqrt((R-t)^2-z^2). Resta solo il contributo
// di Q=P+t*n calcolato con la normale interna e le derivate analitiche.
static double flux(const Cfg &c, bool upper, double t, int n = 32) {
    const double R = c.R, ri = R - t, alpha = upper ? c.a : -c.a, zc = upper ? c.H - R : R;
    const double K = (zc - c.z0) * std::tan(c.a) + R / std::cos(c.a);
    const double g = (K - c.Rv) / (1 - std::sin(alpha));
    Rule rule(n);
    return rule.apply(alpha, half, [&](double u) {
        const double A = R * std::cos(u), Z = R * std::sin(u), Au = -Z;
        const double C = c.Rv + g * (1 - std::cos(u - alpha)), Cu = g * std::sin(u - alpha),
                     Cuu = g * std::cos(u - alpha);
        const double r = C - K + A, ru = Cu + Au;
        return rule.apply(0, half, [&](double v) {
            const double p = std::cos(v), q = std::sin(v), h = p + q - 1;
            const double D = -Z - Cu * h, Du = -A - Cuu * h, Dv = -Cu * (p - q);
            const double L = std::hypot(A, D), k = t / (L * L * L);
            const double z = Z + t * D / L, y = C - r * q + t * A * q / L;
            const double zu = A + k * A * (A * Du - D * Au), zv = k * A * A * Dv;
            const double xu = Cu - ru * p + k * p * D * (D * Au - A * Du),
                         xv = (r - t * A / L) * q - k * p * A * D * Dv;
            return (y - K + std::sqrt(std::max(0., (ri - z) * (ri + z)))) * (xv * zu - xu * zv);
        });
    });
}
struct Corner {
    double C = 0, r = 0;
};
// Primitiva esatta dell'inviluppo dei due archi (cono interno e
// calotta esterna all'apertura), limitata ai due fianchi bx,by.
static double cut(double bx, double by, Corner a, Corner b = {}) {
    if (!(a.r > 0))
        std::swap(a, b);
    if (!(a.r > 0))
        return 0;
    if (!(b.r > 0) && bx <= a.C - a.r && by <= a.C - a.r)
        return (1 - pi / 4) * a.r * a.r;
    std::vector<double> knots{bx};
    for (auto k : {a, b})
        if (k.r > 0 && k.C > bx && k.C > by) {
            double dy = std::min(k.r, k.C - by);
            double hi = k.C - std::sqrt(std::max(0., (k.r - dy) * (k.r + dy)));
            if (hi > bx)
                knots.push_back(hi);
        }
    if (b.r > 0 && a.C != b.C) {
        double d = std::sqrt(2.) * std::abs(a.C - b.C);
        if (d < std::abs(a.r + b.r) && d > std::abs(a.r - b.r)) {
            double along = (d * d + (a.r - b.r) * (a.r + b.r)) / (2 * d);
            double h = std::sqrt(std::max(0., (a.r - along) * (a.r + along)));
            double m = a.C + (b.C - a.C) * along / d;
            for (double x : {m - h / std::sqrt(2.), m + h / std::sqrt(2.)})
                if (x > bx && x < std::min(a.C, b.C))
                    knots.push_back(x);
        }
    }
    std::sort(knots.begin(), knots.end());
    double sum = 0;
    for (std::size_t i = 1; i < knots.size(); ++i) {
        double x0 = knots[i - 1], x1 = knots[i], x = .5 * (x0 + x1), best = 0;
        Corner k;
        for (auto q : {a, b})
            if (q.r > 0 && x < q.C) {
                double v = q.C - by - std::sqrt(std::max(0., (q.r - q.C + x) * (q.r + q.C - x)));
                if (v > best)
                    best = v, k = q;
            }
        if (best <= 0)
            continue;
        auto F = [&](double x) {
            double w = std::clamp(k.C - x, 0., k.r);
            return .5 *
                   (w * std::sqrt((k.r - w) * (k.r + w)) + k.r * k.r * std::atan2(w, std::sqrt((k.r - w) * (k.r + w))));
        };
        sum += (k.C - by) * (x1 - x0) - F(x0) + F(x1);
    }
    return sum;
}
static double sections(const Cfg &c, double t, bool open, int n = 32, double eps = 1e-10) {
    double R = c.R, A = c.a, T = std::tan(A), sn = std::sin(A), cs = std::cos(A), ri = R - t;
    double lo = t, hi = open ? c.H : c.H - t;
    std::vector<double> br{lo, hi};
    for (double r : {R, ri})
        if (r > 0)
            for (double z : {R + r * sn, c.H - R + r * sn})
                br.push_back(z);
    if (T)
        for (double d : {c.Rv, c.Rv - t / cs})
            br.push_back(c.z0 + d / T);
    // Cambio di ramo fra la parete traslata e il bordo esterno.
    if (open && t > 0 && t < 2 * R) {
        double beta = A + std::acos(1 - t / R);
        if (beta < half)
            br.push_back(c.H - R + R * std::sin(beta));
    }
    for (double zc : {R, c.H - R}) {
        const double x = (zc - c.z0) * T + R / cs - c.Rv;
        for (double r : {R, ri})
            if (x > 0 && x < r)
                for (int sign : {-1, 1})
                    br.push_back(zc + sign * std::sqrt((r - x) * (r + x)));
    }
    std::sort(br.begin(), br.end());
    auto area = [&](double z) {
        const double d = (z - c.z0) * T, inner = d + t / cs, K = (c.H - R - c.z0) * T + R / cs;
        const bool low = ri > 0 && z < R + ri * sn, high = !open && ri > 0 && z > c.H - R + ri * sn;
        const bool rim = open && z > c.H - R + R * sn;
        auto fillet = [&](double zc, double r) {
            return (zc - c.z0) * T + R / cs - std::sqrt(std::max(0., r * r - (z - zc) * (z - zc)));
        };
        double b[4];
        for (int i = 0; i < 4; i++) {
            double a = inner;
            if (c.bot[i] && low)
                a = fillet(R, ri);
            if (c.top[i] && high)
                a = fillet(c.H - R, ri);
            if (c.top[i] && rim)
                a = std::max(a, fillet(c.H - R, R));
            b[i] = a;
        }
        double s = (c.X - b[0] - b[1]) * (c.Y - b[2] - b[3]);
        for (int k = 0; k < 4; k++)
            if (c.ver[k]) {
                int i = k / 2, j = 2 + k % 2;
                bool top = c.top[i] && c.top[j], bottom = c.bot[i] && c.bot[j];
                Corner cone{c.Rv, c.Rv - inner}, over;
                // In una tasca il secondo raccordo può sostituire il primo
                // nel tratto comune oppure terminare sul suo fianco prolungato.
                if (c.pocket && cone.r > 0) {
                    const double r = cone.r, p = b[i] - inner, q = b[j] - inner;
                    if (c.verticalFirst && c.Rv < R) {
                        s += r * (p + q) - p * q + std::max(0., p - r) * std::max(0., q - r) - (1 - pi / 4) * r * r;
                        continue;
                    }
                    if (!c.verticalFirst && c.Rv > R && (p > 0 || q > 0))
                        continue;
                }
                if ((low && bottom) || (high && top)) {
                    if (c.Rv == c.R)
                        continue; // flusso della calotta integrato a parte
                    if (c.verticalFirst && c.Rv > R)
                        cone = {c.Rv, c.Rv - b[i]};
                }
                if (top && rim) {
                    if (c.Rv == R) {
                        double u = std::asin(std::clamp((z - c.H + R) / R, -1., 1.));
                        double C = c.Rv + (K - c.Rv) * (1 - std::cos(u - A)) / (1 - sn);
                        over = {C, C - K + R * std::cos(u)};
                    } else if (c.Rv > R)
                        over = {c.Rv, c.Rv - fillet(c.H - R, R)};
                }
                s -= cut(b[i], b[j], cone, over);
            }
        return s;
    };
    double sum = 0;
    for (std::size_t i = 1; i < br.size(); ++i) {
        double a = std::max(lo, br[i - 1]), b = std::min(hi, br[i]);
        if (b - a < 1e-13)
            continue;
        sum += adapt(
            0, pi, [&](double u) { return .5 * (b - a) * std::sin(u) * area(a + .5 * (b - a) * (1 - std::cos(u))); },
            eps);
    }
    if (c.Rv == R && ri > 0)
        for (bool upper : {false, true}) {
            if (upper && open)
                continue;
            auto faces = upper ? c.top : c.bot;
            int count = 0;
            for (int k = 0; k < 4; ++k)
                count += c.ver[k] && faces[k / 2] && faces[2 + k % 2];
            if (count)
                sum -= count * flux(c, upper, t, n);
        }
    return sum;
}
template <class F> static double integrate(double lo, double hi, int n, F f) {
    if (hi <= lo)
        return 0.;
    // Gauss 8, z=lo+(hi-lo)*sin²(t/2), elimina gli estremi a radice.
    constexpr double x[] = {.1834346424956498, .5255324099163290, .7966664774136267, .9602898564975363},
                     w[] = {.3626837833783620, .3137066458778873, .2223810344533745, .1012285362903763};
    long double v = 0;
    for (int j = 0; j < n; ++j)
        for (int k = 0; k < 4; ++k)
            for (int s : {-1, 1}) {
                double t = pi * (j + .5 * (1 + s * x[k])) / n;
                v += w[k] * std::sin(t) * f(lo + (hi - lo) * (.5 - .5 * std::cos(t)));
            }
    return v * (hi - lo) * pi / (4 * n);
}
static double clip(double r, double x, double y) {
    // Area del rettangolo [0,x]x[0,y] esterna al quadrante di cerchio r.
    if (x <= 0. || y <= 0. || x * x + y * y <= r * r)
        return 0.;
    auto tangent = [&](double v) { return std::sqrt(std::max(0., (r - v) * (r + v))); };
    double u = tangent(x), v = tangent(y);
    double swept = std::atan2(x * y - u * v, x * v + y * u);
    return x * y - .5 * (x * u + y * v + r * r * swept);
}
struct XY3 {
    double x, y, z;
};
static XY3 operator+(XY3 a, XY3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static XY3 operator-(XY3 a, XY3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static XY3 operator*(double t, XY3 a) { return {t * a.x, t * a.y, t * a.z}; }
static double dot(XY3 a, XY3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static XY3 cross(XY3 a, XY3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static double channel(double R, double r, double a, double dz, bool tri, int n) {
    // Famiglia P(v),q(v)=R-g(v) di sfere. Integrale di flusso rispetto
    // al piano tangente (canale rettangolare) o al cilindro (triangolo).
    const double s = std::sin(a), c = std::cos(a), g0 = (R + dz * s - r * c) / (c * c), g1 = R - r;
    if (g0 <= 0. || g0 >= R)
        return NAN;
    const double f = tri ? 1. : std::min(g1 / g0, std::pow(g1 / g0, .75));
    const double k = f * c / (1. + s), d0 = 2. * k * g0 * s / c;
    const double beta = d0 > 0. ? d0 / (R - g0) : -d0 / g0;
    bool fold = false;
    auto flux = [&](XY3 center, XY3 vel, XY3 acc, XY3 A, XY3 B, double q, double dg, double ddg) {
        double speed = std::sqrt(dot(vel, vel));
        XY3 axis = (1. / speed) * vel;
        double m = dg / speed, L = std::sqrt(1. - m * m);
        XY3 U = (1. / L) * (A - m * axis), V = cross(axis, U);
        double angle = std::atan2(dot(B, V), dot(B, U));
        return integrate(0., angle, std::max(4, n / 12), [&](double u) {
            XY3 N = m * axis + L * (std::cos(u) * U + std::sin(u) * V);
            double J = (speed * speed - dg * dg + q * (ddg - dot(N, acc))) / speed;
            if (!(J >= 0.))
                fold = true;
            XY3 p = center + q * N;
            double xlim = tri ? std::sqrt(std::max(0., (R - p.z) * (R + p.z))) : r - p.z * s / c;
            return (xlim - p.x) * N.x * q * J;
        });
    };
    auto hermite = [&](double v) {
        double w = 1. + (f - 1.) * v, D = w * w + k * k * v * v;
        double a1 = a + 2. * std::atan(k * v / w), da = 2. * k / D, dda = -da * 2. * (w * (f - 1.) + k * k * v) / D;
        double b = 1. + beta * v;
        double g = tri ? g0 + d0 * v / b : g0 + (g1 - g0) * v * v * (3. - 2. * v) + d0 * v * (1. - v) * (1. - v);
        double dg = tri ? d0 / (b * b) : 6. * (g1 - g0) * v * (1. - v) + d0 * (1. - v) * (1. - 3. * v);
        double ddg = tri ? -2. * beta * dg / b : 6. * (g1 - g0) * (1. - 2. * v) + d0 * (6. * v - 4.);
        double C = std::cos(a1), S = std::sin(a1);
        XY3 A = tri ? XY3{C, 0, S} : XY3{c, 0, s}, B = {0, C, S};
        XY3 radial = {tri ? C : 0., C, S}, tangent = {tri ? -S : 0., -S, C};
        auto coord = [&](XY3 t, double plane) { return tri ? t : XY3{(plane - t.z * s) / c, t.y, t.z}; };
        XY3 P = coord(g * radial + XY3{0., 0., tri ? 0. : dz}, r * c - R + g);
        XY3 vel = coord(dg * radial + g * da * tangent, dg);
        XY3 acc = coord((ddg - g * da * da) * radial + (2. * dg * da + g * dda) * tangent, ddg);
        return flux(P, vel, acc, A, B, R - g, dg, ddg);
    };
    double cut = integrate(0., 1., n, hermite);
    if (tri)
        return cut;
    // Il segno del Jacobiano ai nodi è un controllo numerico di ramo.
    if (fold) {
        // Quando la cubica si ripiega, il profilo convesso è definito
        // dal raggio polare della proiezione della guida.
        const double p = g0 * c, b = g1 * c / (1. + s), l = std::min(p, b), d = l / std::max(p, b);
        auto polar = [&](double beta) {
            const double C = std::cos(beta), S = std::sin(beta);
            double x = p > b ? S : C, dx = p > b ? C : -S, F = d + x;
            double h = d + (1. - d * d) * x * x / F;
            double dh = (1. - d * d) * (1. - d * d / (F * F)) * dx;
            double ddh = (1. - d * d) * (2. * d * d * dx * dx / (F * F * F) - x * (1. - d * d / (F * F)));
            double rho = l / h, dr = -rho * dh / h, ddr = -(rho * ddh + 2. * dr * dh) / h;
            XY3 radial{1., C, (S + s) / c}, tangent{0., -S, C / c};
            XY3 P = XY3{-p, -p, dz} + rho * radial;
            XY3 vel = dr * radial + rho * tangent, acc = ddr * radial + 2. * dr * tangent - rho * XY3{0., C, S / c};
            XY3 A{c, 0., s}, B{0., c * C / (1. + s * S), (S + s) / (1. + s * S)};
            return flux(P, vel, acc, A, B, R - rho * (1. + s * S) / c, dot(A, vel), dot(A, acc));
        };
        cut = 0.;
        for (double lo = 0., hi = .1 * d * d; lo < pi * .5; lo = hi, hi *= 4.)
            cut += integrate(lo, std::min(hi, pi * .5), n / 4 + 1,
                             [&](double v) { return polar(p > b ? v : pi * .5 - v); });
    }
    // Il rettangolo di riferimento include già il taglio del cilindro minore.
    double excess = integrate(a, .5 * pi, n, [&](double t) {
        double h = r * (1. - std::sin(t));
        return r * ((1. - s * std::sin(t)) / c - std::cos(t)) * std::sqrt(h * (2. * R - h)) * r * std::cos(t);
    });
    return cut - excess;
}
static double rolling(const Cfg &c, int n) {
    const double R = c.R, r = c.Rv, s = std::sin(c.a), co = std::cos(c.a), T = std::tan(c.a);
    double D[2][4] = {};
    bool axial[4] = {};
    for (int j = 0; j < 4; ++j) {
        axial[j] = c.ver[j];
        D[0][j] = c.bot[j] ? R : 0.;
        D[1][j] = c.top[j] ? R : 0.;
    }
    for (int pass = 0; pass < 8; ++pass)
        for (auto &side : D)
            for (int j = 0; j < 4; ++j) {
                double &x = side[j / 2], &y = side[2 + j % 2];
                if ((x == R) == (y == R))
                    continue;
                double &z = x == R ? y : x;
                if (z == r || axial[j]) {
                    axial[j] = true;
                    z = r;
                }
            }
    std::vector<double> levels{0., c.H};
    if (T != 0. && c.z0 + r / T > 0. && c.z0 + r / T < c.H)
        levels.push_back(c.z0 + r / T);
    double loss = 0.;
    for (int h : {0, 1}) {
        for (double radius : {R, r})
            levels.push_back((h ? c.H - radius : radius) + radius * s);
        for (int j = 0; j < 4; ++j)
            if (axial[j]) {
                double x = D[h][j / 2], y = D[h][2 + j % 2];
                if (std::max(x, y) == R)
                    loss += channel(R, r, h ? c.a : -c.a, (h ? c.H - c.z0 : c.z0) - R, x == y, n);
            }
    }
    std::sort(levels.begin(), levels.end());
    auto section = [&](double z) {
        double d = (z - c.z0) * T, rho = r - d, u[4];
        int h = z > c.H * .5;
        for (int j = 0; j < 4; ++j) {
            double t = D[h][j], zc = h ? c.H - t : t, dz = z - zc;
            u[j] = (h ? dz <= t * s : dz >= t * s)
                       ? d
                       : (zc - c.z0) * T + t / co - std::sqrt(std::max(0., (t - dz) * (t + dz)));
        }
        double A = (c.X - u[0] - u[1]) * (c.Y - u[2] - u[3]);
        for (int j = 0; j < 4; ++j)
            if (axial[j] && rho > 0.) {
                double x = D[h][j / 2], y = D[h][2 + j % 2];
                if (std::max(x, y) == R && (h ? z > c.H - R + R * s : z < R + R * s))
                    continue;
                if (x == r && y == r && (h ? z > c.H - r + r * s : z < r + r * s)) {
                    double sn = h ? s : -s, zc = h ? c.H - r : r, dz = z - zc;
                    double arc = std::sqrt(std::max(0., (r - dz) * (r + dz))), delta = r - (zc - c.z0) * T - r / co;
                    double rad = arc + delta * ((co * arc + s * dz) / r - sn) / (1. - sn);
                    A -= (1. - pi / 4) * rad * rad;
                } else
                    A -= clip(rho, std::min(rho, r - u[j / 2]), std::min(rho, r - u[2 + j % 2]));
            }
        return A;
    };
    double sum = 0.;
    for (std::size_t i = 1; i < levels.size(); ++i)
        sum += integrate(levels[i - 1], levels[i], n, section);
    return sum - loss;
}

// Nessun ramo viene scelto in base al volume ricavato dal kernel.
static double volume(Cfg c, double thickness, bool open, int n = 48) {
    if (c.pocket)
        c.a = -c.a;
    const double stock = (c.X + 20) * (c.Y + 20) * (c.H + 8);
    if (c.verticalFirst && c.Rv > c.R) {
        // Il bordo alto/basso prosegue lungo la catena tangente.
        for (int pass = 0; pass < 4; ++pass)
            for (auto m : {c.bot, c.top})
                for (int k = 0; k < 4; ++k)
                    if (c.ver[k] && (m[k / 2] || m[2 + k % 2]))
                        m[k / 2] = m[2 + k % 2] = true;
    }
    bool channelNeeded = false;
    if (!c.verticalFirst && c.Rv != c.R)
        for (auto m : {c.bot, c.top})
            for (int k = 0; k < 4; ++k)
                if (c.ver[k]) {
                    bool x = m[k / 2], y = m[2 + k % 2];
                    if (c.Rv < c.R && (x || y))
                        channelNeeded = true;
                    if (thickness > 0 && (channelNeeded || (x && y)))
                        throw std::domain_error("riferimento non disponibile per questo canale interno");
                }
    double outer = channelNeeded ? rolling(c, n) : sections(c, 0., false, n);
    if (c.pocket)
        return stock - outer;
    return thickness > 0 ? outer - sections(c, thickness, open, n) : outer;
}
} // namespace rounded

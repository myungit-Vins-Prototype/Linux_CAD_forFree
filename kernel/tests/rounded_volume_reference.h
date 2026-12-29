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
// Con la sostituzione sin²(u/2) si regolarizzano gli estremi
// a radice quadrata, anche dopo un taglio dell'arco.
template <class F> static double smooth(double a, double b, F f, double eps) {
    if (!(b > a))
        return 0.;
    return adapt(
        0., pi, [&](double u) { return .5 * (b - a) * std::sin(u) * f(a + .5 * (b - a) * (1 - std::cos(u))); }, eps);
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
                    } else if (c.verticalFirst && c.Rv > R)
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
        sum += smooth(a, b, area, eps);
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
struct XY3 {
    double x, y, z;
};
static XY3 operator+(XY3 a, XY3 b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
static XY3 operator-(XY3 a, XY3 b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
static XY3 operator*(double t, XY3 a) {
    return {t * a.x, t * a.y, t * a.z};
}
static double dot(XY3 a, XY3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
static XY3 cross(XY3 a, XY3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
static double channel(double R, double r, double a, double dz, bool tri, int n, double t, bool opening) {
    // Famiglia P(v),q(v)=R-g(v) di sfere. Integrale di flusso rispetto
    // al piano tangente (canale rettangolare) o al cilindro (triangolo).
    const double s = std::sin(a), c = std::cos(a), g0 = (R + dz * s - r * c) / (c * c), g1 = R - r;
    if (!(R > r && r > 0. && c > 0. && g0 > 0. && g0 < R))
        throw std::domain_error("canale senza contatto regolare");
    const double f = tri ? 1. : std::min(g1 / g0, std::pow(g1 / g0, .75));
    const double k = f * c / (1. + s), d0 = 2. * k * g0 * s / c;
    const double beta = d0 > 0. ? d0 / (R - g0) : -d0 / g0;
    // La griglia esterna cambia tra la verifica e il calcolo fine.
    const int panels = std::max(2, n / 8);
    const double eps = 1e-10 * 48 / n;
    // Sul canale rettangolare chiuso il flusso arriva fino al piano.
    // Sottrarre una volta il segmento del cilindro minore già escluso
    // dal rettangolo di base. Non vale sul labbro, tagliato dal cono.
    const double minor = r - t;
    const double excess = tri || opening || minor <= 0.
                              ? 0.
                              : smooth(
                                    a, half,
                                    [&](double u) {
                                        const double h = minor * (1. - std::sin(u));
                                        return minor * ((1. - s * std::sin(u)) / c - std::cos(u)) *
                                               std::sqrt(h * (2. * (R - t) - h)) * minor * std::cos(u);
                                    },
                                    eps);
    bool fold = false, checking = true;
    auto flux = [&](XY3 center, XY3 vel, XY3 acc, XY3 A, XY3 B, double q, double dg, double ddg) {
        double speed = std::sqrt(dot(vel, vel));
        XY3 axis = (1. / speed) * vel;
        double m = dg / speed;
        if (!(std::abs(m) < 1.))
            throw std::domain_error("canale singolare");
        double L = std::sqrt(1. - m * m);
        XY3 U = (1. / L) * (A - m * axis), V = cross(axis, U);
        double angle = std::atan2(dot(B, V), dot(B, U));
        const double inner = opening ? q : q - t;
        // La scelta della legge dipende solo dalla regolarità sul canale esterno.
        // P''·N è una sinusoide più una costante. Ne cerchiamo il massimo
        // su tutto l'arco a ogni nodo, anche dove l'offset si esaurisce.
        double maxAcc = std::max(dot(A, acc), dot(B, acc));
        double phi = std::atan2(dot(acc, V), dot(acc, U));
        if (phi > 0. && phi < angle)
            maxAcc = std::max(maxAcc, m * dot(axis, acc) + L * std::hypot(dot(U, acc), dot(V, acc)));
        if (speed * speed - dg * dg + q * (ddg - maxAcc) <= 0.)
            fold = true;
        if (checking || inner <= 0. || angle == 0.)
            return 0.;
        // Il campo (x_lim(y,z)−x,0,0) si annulla sul supporto che
        // taglia il rettangolo. Su una base chiusa usiamo l'inviluppo
        // delle sfere concentriche di raggio q−t. All'apertura resta la
        // pelle esterna: si sottrae solo la parte già interna al cono.
        auto at = [&](double u) {
            XY3 N = m * axis + L * (std::cos(u) * U + std::sin(u) * V);
            double J = (speed * speed - dg * dg + inner * (ddg - dot(N, acc))) / speed;
            XY3 p = center + inner * N;
            double flat = r - (p.z * s + t) / c;
            double limit = flat;
            if (opening) {
                if (p.y >= flat || p.x >= flat)
                    return 0.;
                if (p.y > 0.)
                    limit = std::sqrt(std::max(0., (flat - p.y) * (flat + p.y)));
            }
            double rad = (tri ? R : r) - (opening ? 0. : t), zc = dz + (tri ? 0. : R - r);
            double h = p.z - zc;
            if ((tri || opening) && rad > 0. && h > rad * s) {
                double bound = r - ((tri ? R : r) + zc * s) / c + std::sqrt(std::max(0., (rad - h) * (rad + h)));
                limit = std::min(limit, bound);
            }
            double w = limit - p.x;
            return (opening ? std::max(0., w) : w) * N.x * inner * J;
        };
        // Le due pareti tagliano il cerchio secondo d cos u + e sin u = l.
        std::vector<double> knots{0., angle};
        auto split = [&](XY3 plane, double value) {
            double d = inner * L * dot(plane, U), e = inner * L * dot(plane, V), r0 = std::hypot(d, e);
            double l = value - dot(plane, center + inner * m * axis);
            if (std::abs(l) >= r0)
                return;
            for (int sign : {-1, 1})
                for (int turn : {-1, 0, 1}) {
                    double x = std::atan2(e, d) + sign * std::acos(l / r0) + turn * 2. * pi;
                    if (x > 0. && x < angle)
                        knots.push_back(x);
                }
        };
        // Passaggio dal piano al cilindro e intersezioni del labbro con
        // le pareti e con il piano assiale del cono interno.
        const double radius = tri ? R : r;
        if (tri || opening)
            split({0, 0, 1}, dz + R - radius + (radius - (opening ? 0. : t)) * s);
        if (opening) {
            split({c, 0, s}, r * c - t);
            split({0, c, s}, r * c - t);
            split({0, 1, 0}, 0.);
        }
        std::sort(knots.begin(), knots.end());
        double sum = 0.;
        for (std::size_t j = 1; j < knots.size(); ++j)
            sum += smooth(knots[j - 1], knots[j], at, eps * .1);
        return sum;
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
        // Origine sull'asse conico, alla quota neutra, anche per il triangolo.
        P.y -= g0 * c;
        if (tri) {
            P.x -= g0 * c;
            P.z += dz;
        }
        return flux(P, vel, acc, A, B, R - g, dg, ddg);
    };
    // Stessa guida per esterno e cavità, indipendente dalla griglia
    // adattiva e dai tagli del labbro. Controllo anche agli estremi.
    for (int j = 0; j <= 512 && !fold; ++j)
        hermite(j / 512.);
    checking = false;
    if (!fold) {
        double cut = 0.;
        for (int i = 0; i < panels; ++i)
            cut += smooth(double(i) / panels, double(i + 1) / panels, hermite, eps / panels);
        if (fold)
            throw std::domain_error("ripiegamento fra i nodi di controllo");
        return cut - excess;
    }
    if (tri)
        throw std::domain_error("triangolo ripiegato");

    // Quando la cubica si ripiega, il profilo convesso è definito
    // dal raggio polare della proiezione della guida.
    const double p = g0 * c, b = g1 * c / (1. + s), l = std::min(p, b), d = l / std::max(p, b);
    fold = false;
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
    double cut = 0.;
    for (double lo = 0., hi = .1 * d * d; lo < pi * .5; lo = hi, hi *= 4.)
        cut += smooth(lo, std::min(hi, pi * .5), [&](double v) { return polar(p > b ? v : pi * .5 - v); }, eps);
    if (fold)
        throw std::domain_error("guida polare ripiegata");
    return cut - excess;
}
static double rolling(const Cfg &c, int n, double t = 0., bool open = false) {
    const double R = c.R, r = c.Rv, s = std::sin(c.a), co = std::cos(c.a), T = std::tan(c.a);
    double D[2][4] = {};
    bool axial[4] = {};
    for (int j = 0; j < 4; ++j) {
        axial[j] = c.ver[j];
        D[0][j] = c.bot[j] ? R : 0.;
        D[1][j] = c.top[j] ? R : 0.;
    }
    // Lungo ogni vertice raggiunto la catena tangente trasferisce r al lato libero.
    bool changed;
    do {
        changed = false;
        for (auto &side : D)
            for (int j = 0; j < 4; ++j) {
                double &x = side[j / 2], &y = side[2 + j % 2];
                if ((x == R) == (y == R))
                    continue;
                double &z = x == R ? y : x;
                if (z == r || axial[j]) {
                    changed |= !axial[j] || z != r;
                    axial[j] = true;
                    z = r;
                }
            }
    } while (changed);
    const double end = open ? c.H : c.H - t;
    std::vector<double> levels{t, end};
    auto split = [&](double z) {
        if (z > t && z < end)
            levels.push_back(z);
    };
    if (T != 0.)
        split(c.z0 + (r - t / co) / T);
    // Ogni lato della base usa il proprio raggio dopo la propagazione.
    double loss = 0.;
    for (int h : {0, 1}) {
        bool opening = h && open;
        for (double rad : {R, r}) {
            double radius = rad - (opening ? 0. : t);
            if (radius <= 0.)
                continue;
            double zc = h ? c.H - rad : rad;
            split(zc + radius * s);
            if (opening && t < 2 * rad) {
                double a = c.a + std::acos(1. - t / rad);
                if (a < half)
                    split(zc + rad * std::sin(a));
            }
        }
        for (int j = 0; j < 4; ++j)
            if (axial[j]) {
                double x = D[h][j / 2], y = D[h][2 + j % 2];
                if (std::max(x, y) == R)
                    loss += channel(R, r, h ? c.a : -c.a, (h ? c.H - c.z0 : c.z0) - R, x == y, n, t, opening);
                if (x == r && y == r && !opening && t < r) {
                    Cfg minor = c;
                    minor.R = r;
                    loss += flux(minor, h, t, n);
                }
            }
    }
    std::sort(levels.begin(), levels.end());
    // Il piano di separazione deve cadere fra le due fasce di contatto.
    const double lower = R + std::max(R - t, 0.) * s;
    const double upper = c.H - R + std::max(R - (open ? 0. : t), 0.) * s;
    if (upper < lower)
        throw std::domain_error("fasce dei raccordi sovrapposte");
    auto section = [&](double z) {
        double d = (z - c.z0) * T + t / co, u[4];
        bool h = z > .5 * (lower + upper), opening = h && open;
        for (int i = 0; i < 4; i++) {
            double rad = D[h][i], radius = rad - (opening ? 0. : t);
            double zc = h ? c.H - rad : rad, dz = z - zc;
            u[i] = d;
            if (radius > 0. && (h ? dz > radius * s : dz < radius * s))
                u[i] = std::max(d, (zc - c.z0) * T + rad / co - std::sqrt(std::max(0., (radius - dz) * (radius + dz))));
        }
        double A = (c.X - u[0] - u[1]) * (c.Y - u[2] - u[3]);
        for (int j = 0; j < 4; j++)
            if (axial[j]) {
                double x = D[h][j / 2], y = D[h][2 + j % 2], rad = std::max(x, y);
                Corner cone{r, r - d}, over;
                if (x > 0. && y > 0.) {
                    double rr = rad - (opening ? 0. : t), zc = h ? c.H - rad : rad;
                    if (rr > 0. && (h ? z > zc + rr * s : z < zc + rr * s)) {
                        if (!opening)
                            continue;
                        if (x == r && y == r) {
                            double theta = std::asin(std::clamp((z - zc) / r, -1., 1.));
                            double K = (zc - c.z0) * T + r / co;
                            double C = r + (K - r) * (1. - std::cos(theta - c.a)) / (1. - s);
                            over = {C, C - K + r * std::cos(theta)};
                        }
                    }
                }
                A -= cut(u[j / 2], u[2 + j % 2], cone, over);
            }
        return A;
    };
    double v = 0.;
    for (std::size_t j = 1; j < levels.size(); j++)
        v += smooth(levels[j - 1], levels[j], section, 1e-10);
    return v - loss;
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
    const auto body = [&](double t, bool aperture) {
        if (!c.verticalFirst && c.Rv < c.R)
            for (auto m : {c.bot, c.top})
                for (int k = 0; k < 4; ++k)
                    if (c.ver[k] && (m[k / 2] || m[2 + k % 2]))
                        return rolling(c, n, t, aperture);
        return sections(c, t, aperture, n);
    };
    const double outer = body(0., false);
    if (c.pocket)
        return stock - outer;
    return thickness > 0. ? outer - body(thickness, open) : outer;
}
} // namespace rounded

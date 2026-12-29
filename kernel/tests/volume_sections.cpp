// Controprova del flusso di volume per sezioni dei domini UV.
// Non usa la mesh, le proprietà di massa, né la quadratura del kernel.
// Uso di forgekernel_volume_sections descritto in docs/verifica-volumi-26.md.
// 0 e 1 fissano la coordinata esterna, 2 la sceglie in base alle campate.
// Una superficie con un solo periodo si seziona sempre lungo il periodo.
#include "fk_body_io.h"
#include "fk_precision.h"
#include "fk_surface_algo.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace ForgeCad::Kernel;
using std::abs;
using std::max;
using std::min;
using std::vector;
constexpr double pi = 3.14159265358979323846;
constexpr double eps = std::numeric_limits<double>::epsilon();

struct Rule {
    vector<std::pair<double, double>> nodes;
    explicit Rule(int n) {
        if (n < 2 || n > 128)
            throw std::invalid_argument("ordine fuori da 2–128");
        for (int i = 1; i <= n; ++i) {
            double x = std::cos(pi * (i - .25) / (n + .5)), d = 0;
            for (int k = 0; k < 16; ++k) {
                double a = 1, b = x;
                for (int j = 2; j <= n; ++j) {
                    const double c = ((2 * j - 1) * x * b - (j - 1) * a) / j;
                    a = b;
                    b = c;
                }
                d = n * (a - x * b) / (1. - x * x);
                const double y = x - b / d;
                if (y == x)
                    break;
                x = y;
            }
            nodes.emplace_back(x, 2. / ((1. - x * x) * d * d));
        }
    }
};

// I singoli flussi dipendono dall'origine. Usare lo stesso baricentro dei
// punti di controllo topologici, anche quando si misura una sola faccia.
Vec3 origin(const Body &b) {
    Vec3 p{};
    long double sum[3]{};
    size_t n = 0;
    auto add = [&](const Vec3 &x) {
        if (n++ == 0)
            p = x;
        for (int i = 0; i < 3; ++i)
            sum[i] += x[i] - p[i];
    };
    for (auto v : b.vertices())
        add(b.vertex(v).point);
    for (auto id : b.edgeIds()) {
        const auto &e = b.edge(id);
        if (e.curve && e.range.isFinite())
            add(e.curve->point(.5 * (e.range.lo + e.range.hi)));
    }
    if (!n)
        throw std::domain_error("corpo privo di punti di riferimento");
    for (int i = 0; i < 3; ++i)
        p[i] += double(sum[i] / n);
    return p;
}

struct Integral {
    long double volume = 0., area = 0.;
    void add(const Integral &other, long double scale = 1.) {
        volume += scale * other.volume;
        area += scale * other.area;
    }
};

struct Result {
    Integral closed, omitted;
    double nonSimple = 0., unpaired = 0., maxGap = 0., maxExcess = 0.;
    size_t samples = 0;
    int axis = 0;
};

// Controprova per i piani. Il flusso è costante sul piano. Sommare le
// aree orientate dei triangoli infinitesimi (O,C(t),C(t+dt)) direttamente
// lungo la curva, senza ricavare le intersezioni con le sezioni UV.
Result planar(const Body &b, FaceId id, const Vec3 &center, const Rule &rule) {
    Result r;
    const auto &face = b.face(id);
    const auto &s = static_cast<const Plane &>(*face.surface);
    const auto &frame = s.frame();
    const auto &normal = frame.zDir();
    const Vec3 O = frame.origin();
    long double twice = 0.;
    const auto wedge = [&](Vec3 p, Vec3 q) { return dot(normal, cross(p, q)); };
    for (auto loop : face.loops) {
        Vec3 first, prev;
        bool started = false;
        for (auto fid : b.loopFins(loop)) {
            const auto &fin = b.fin(fid);
            const auto &edge = b.edge(fin.edge);
            const bool uv = fin.pcurve && fin.pcurveTolerance <= 1.e-8;
            const auto eval = [&](double t) {
                Vec3 p[2];
                if (uv) {
                    Vec2 v[2];
                    fin.pcurve->evaluate(t, 1, v);
                    for (int j = 0; j < 2; ++j)
                        p[j] = v[j].x() * frame.xDir() + v[j].y() * frame.yDir();
                } else {
                    edge.curve->evaluate(t, 1, p);
                    p[0] -= O;
                }
                return std::pair<Vec3, Vec3>{p[0], p[1]};
            };
            auto start = eval(edge.range.lo).first, end = eval(edge.range.hi).first;
            if (!fin.sense)
                std::swap(start, end);
            if (!started) {
                first = start;
                started = true;
            } else
                twice += wedge(prev, start);
            prev = end;
            const auto knots = uv ? fin.pcurve->breakpoints(edge.range) : edge.curve->breakpoints(edge.range);
            for (size_t j = 1; j < knots.size(); ++j) {
                const double a = knots[j - 1], h = .5 * (knots[j] - a);
                for (auto [x, w] : rule.nodes) {
                    auto [p, v] = eval(a + h * (1. + x));
                    twice += (fin.sense ? h : -h) * w * wedge(p, v);
                    ++r.samples;
                }
            }
        }
        if (started)
            twice += wedge(prev, first);
    }
    r.closed.area = (face.sense ? 0.5L : -0.5L) * twice;
    r.closed.volume = twice * dot(normal, O - center) / 6.L;
    return r;
}

void sortCuts(vector<double> &v) {
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
}

struct Knot {
    double t;
    Vec2 uv;
};

struct Chart {
    const Surface &s;
    const Interval domain[2]{s.uDomain(), s.vDomain()};
    const double period[2]{s.isUPeriodic() ? s.uPeriod() : 0., s.isVPeriodic() ? s.vPeriod() : 0.};

    Vec2 near(Vec2 p, const Vec2 &seed) const {
        for (int i : {0, 1})
            if (period[i] > 0.)
                p[i] += std::round((seed[i] - p[i]) / period[i]) * period[i];
        return p;
    }
    double wrap(double x, int i) const {
        if (!(period[i] > 0.))
            return x;
        return x - period[i] * std::floor((x - domain[i].lo) / period[i]);
    }
    vector<double> knots(int i, Interval span) const {
        if (!span.isFinite())
            return {};
        return i == 0 ? s.uBreakpoints(span) : s.vBreakpoints(span);
    }
};

// Proiezione locale indipendente. Se la soluzione è vincolata al bordo
// del rettangolo parametrico si aggiorna solo il parametro libero.
struct Trace {
    const Chart *chart;
    const Edge *edge;
    const Fin *fin;
    bool exact() const { return fin->pcurve && fin->pcurveTolerance <= 1.e-8; }

    Vec2 at(double t, const Vec2 *guess = nullptr) const {
        const auto &s = chart->s;
        Vec2 p;
        if (fin->pcurve)
            p = fin->pcurve->point(t);
        if (!exact()) {
            const Vec3 point = edge->curve->point(t);
            const auto global = [&] {
                const auto foot = projectPoint(s, point);
                return Vec2(foot.u, foot.v);
            };
            if (s.type() == SurfaceType::BSpline || s.type() == SurfaceType::CapOffset ||
                s.type() == SurfaceType::Extrusion || s.type() == SurfaceType::Revolution) {
                if (!fin->pcurve)
                    p = guess ? *guess : global();
                bool done = false;
                for (int k = 0; k < 20; ++k) {
                    Vec3 d[4];
                    s.evaluate(p[0], p[1], 1, d);
                    const Vec3 &u = d[2], &v = d[1], r = point - d[0];
                    const double a = dot(u, u), b = dot(u, v), c = dot(v, v), det = a * c - b * b;
                    if (!(det > 1.e-24 * a * c))
                        break;
                    const double h = dot(u, r), g = dot(v, r);
                    const auto active = [&](int i, double q) {
                        const Interval D = chart->domain[i];
                        return chart->period[i] == 0. && ((p[i] == D.lo && q < 0.) || (p[i] == D.hi && q > 0.));
                    };
                    const bool fixedU = active(0, h), fixedV = active(1, g);
                    const Vec2 step = fixedU || fixedV ? Vec2(fixedU ? 0. : h / a, fixedV ? 0. : g / c)
                                                       : Vec2((h * c - g * b) / det, (g * a - h * b) / det);
                    Vec2 next = p + step;
                    for (int i : {0, 1})
                        if (!chart->period[i])
                            next[i] = chart->domain[i].clamp(next[i]);
                    if (!isFinite(next))
                        break;
                    const Vec2 actual = next - p;
                    p = next;
                    if (norm(actual[0] * u + actual[1] * v) <= 8 * eps * (1 + norm(point))) {
                        done = norm(r) <= max(10 * edge->tolerance, 1.e-7 * (1 + norm(point)));
                        break;
                    }
                }
                if (!done)
                    p = global();
            } else
                p = global();
        }
        if (!isFinite(p))
            throw std::domain_error("proiezione non finita");
        return guess ? chart->near(p, *guess) : p;
    }

    bool active(const Knot &p, int i) const {
        if (exact() || chart->period[i] != 0.)
            return false;
        const auto D = chart->domain[i];
        if (p.uv[i] != D.lo && p.uv[i] != D.hi)
            return false;
        Vec3 d[4];
        chart->s.evaluate(p.uv.x(), p.uv.y(), 1, d);
        const auto &t = d[i == 0 ? 2 : 1];
        const Vec3 x = edge->curve->point(p.t);
        return abs(dot(x - d[0], t)) > 64 * eps * (norm(x) + 1) * norm(t);
    }
};

// Un arco è monotono nell'ascissa scelta. Per ogni sezione si ricalcola
// il punto sulla curva: il segmento fra campioni non approssima il bordo.
struct Arc {
    Trace trace;
    Knot a, b;
    double lo, hi, offset;
    int sign;
    double intersect(double x, int i) const {
        x -= offset;
        const int j = 1 - i;
        if (!trace.fin)
            return a.uv[j] + (b.uv[j] - a.uv[j]) * ((x - a.uv[i]) / (b.uv[i] - a.uv[i]));
        Knot L = a, R = b;
        for (int k = 1; k <= 64; ++k) {
            const double lambda = k % 5 == 0 ? .5 : (x - L.uv[i]) / (R.uv[i] - L.uv[i]);
            double t = L.t + lambda * (R.t - L.t);
            if (!(L.t < t && t < R.t))
                t = .5 * (L.t + R.t);
            if (!(L.t < t && t < R.t))
                break;
            const Vec2 guess = L.uv + (R.uv - L.uv) * ((t - L.t) / (R.t - L.t));
            Knot M{t, trace.at(t, &guess)};
            const double err = abs(M.uv[i] - x), slope = abs(R.uv[i] - L.uv[i]);
            if (err == 0. || (err <= 8 * eps * (abs(x) + 1.) && slope >= .1 * abs(R.uv[j] - L.uv[j])))
                return M.uv[j];
            if ((M.uv[i] < x) == (a.uv[i] < b.uv[i]))
                L = M;
            else
                R = M;
        }
        return abs(L.uv[i] - x) < abs(R.uv[i] - x) ? L.uv[j] : R.uv[j];
    }
};

struct Sections {
    const Body &body;
    const Face &face;
    const Chart chart;
    const Vec3 origin;
    const Rule &outer, &inner;
    const int orientation;
    Result result;
    vector<Arc> arcs;
    vector<double> cuts, ys;
    int x, y;
    double v0 = 0., meridian = 0.;
    std::map<double, int> events;
    int offset = 0;
    double canonical(double value) const {
        const double P = chart.period[x];
        if (!P)
            return value;
        // I due rappresentanti della stessa ascissa devono avere la
        // stessa risoluzione anche se uno è a zero e l'altro a 2π.
        const double z = chart.wrap(value, x) - chart.domain[x].lo;
        const double common = (z + P) - P;
        return chart.domain[x].lo + (common < P ? common : 0.);
    }
    double ordinate(double value) const {
        const double P = chart.period[y];
        if (!P)
            return value;
        return value - P * std::floor((value - meridian) / P);
    }

    Sections(const Body &b, FaceId f, Vec3 center, int axis, const Rule &u, const Rule &v)
        : body(b), face(b.face(f)), chart{*face.surface}, origin(center), outer(u), inner(v),
          orientation(face.sense ? 1 : -1) {
        const auto ku = chart.knots(0, chart.domain[0]), kv = chart.knots(1, chart.domain[1]);
        x = axis == 2 ? int(kv.size() > ku.size()) : axis;
        if (bool(chart.period[0]) != bool(chart.period[1]))
            x = chart.period[0] ? 0 : 1;
        y = 1 - x;
        result.axis = x;
        cuts = x ? kv : ku;
        ys = x ? ku : kv;
        if (chart.period[y]) {
            meridian = chart.domain[y].lo + .3141592653589793 * chart.period[y];
            for (double &p : ys)
                p = ordinate(p);
            ys.push_back(meridian);
            ys.push_back(meridian + chart.period[y]);
            sortCuts(ys);
        }
    }
    void integrate(Integral &sum, double a, double lo, double hi, long double scale, int coord) {
        if (lo == hi)
            return;
        const double half = (hi - lo) * .5;
        for (auto [node, w] : inner.nodes) {
            const double b = lo + half * (1. + node);
            Vec3 d[4];
            chart.s.evaluate(coord ? b : a, coord ? a : b, 1, d);
            const Vec3 N = cross(d[2], d[1]);
            sum.area += scale * half * w * norm(N);
            sum.volume += scale * half * w * dot(d[0] - origin, N) * orientation / 3.;
            ++result.samples;
        }
    }

    // Contributo a parte del tratto mancante: striscia verticale fra
    // il segmento UV e la quota della prima fin. La scansione diretta
    // chiude sempre il contorno, anche quando il vertice non lo ammette.
    void omitted(Vec2 a, Vec2 b) {
        if (a.x() == b.x())
            return;
        const Vec2 delta = b - a;
        vector<double> u{0., 1.};
        for (int k : {0, 1})
            if (delta[k] != 0.) {
                for (double z : chart.knots(k, {min(a[k], b[k]), max(a[k], b[k])}))
                    if (min(a[k], b[k]) < z && z < max(a[k], b[k]))
                        u.push_back((z - a[k]) / delta[k]);
            }
        sortCuts(u);
        for (size_t j = 1; j < u.size(); ++j) {
            const double half = .5 * (u[j] - u[j - 1]);
            for (auto [z, w] : outer.nodes) {
                const Vec2 p = a + (u[j - 1] + half * (1. + z)) * delta;
                if (p.y() == v0)
                    continue;
                const auto nodes = chart.knots(1, {min(p.y(), v0), max(p.y(), v0)});
                const long double scale = (v0 < p.y() ? -1. : 1.) * orientation * half * w * delta.x();
                for (size_t k = 1; k < nodes.size(); ++k)
                    integrate(result.omitted, p.x(), nodes[k - 1], nodes[k], scale, 0);
            }
        }
    }
    void add(Trace trace, Knot a, Knot b, bool forward) {
        auto A = a.uv, B = b.uv;
        if (chart.period[y] && A[y] != B[y]) {
            // Un cammino sul toro può attraversare la cucitura. Ad ogni
            // attraversamento il numero d'avvolgimento sulla sezione di
            // riferimento cambia di ±1. Vale anche per ascissa costante.
            const double P = chart.period[y];
            const Arc test{trace, a, b, 0., 0., 0., 0};
            const double lo = min(A[y], B[y]), hi = max(A[y], B[y]);
            for (double q = meridian + P * std::ceil((lo - meridian) / P); q < hi; q += P) {
                const double z = canonical(test.intersect(q, y));
                events[z] += (forward == (A[y] < B[y]) ? -1 : 1) * orientation * (x ? -1 : 1);
                cuts.push_back(z);
            }
        }
        if (A[x] == B[x])
            return;
        const double P = chart.period[x], base = chart.domain[x].lo;
        const double left = min(A[x], B[x]), right = max(A[x], B[x]);
        const int sign = (forward == (A[x] < B[x]) ? 1 : -1) * orientation * (x ? -1 : 1);
        const int first = P ? int(std::floor((left - base) / P)) : 0;
        const int last = P ? int(std::floor((right - base) / P)) : 0;
        for (int j = first; j <= last; ++j) {
            const double shift = -j * P;
            const double raw = !P ? left : j == first ? canonical(left) : base;
            const double l = P && raw == base && left + shift > base + .5 * P ? base + P : raw;
            const double mapped = P ? canonical(right) : right;
            const double h = !P                                                               ? right
                             : j != last || (mapped == base && right + shift > base + .5 * P) ? base + P
                                                                                              : mapped;
            if (!(l < h))
                continue;
            arcs.push_back({trace, a, b, l, h, shift, sign});
            cuts.push_back(l);
            cuts.push_back(h);
        }
        if (trace.fin && A[y] != B[y]) {
            const Arc arc{trace, a, b, left, right, 0., sign};
            if (chart.period[y]) {
                const double P = chart.period[y], l = min(A[y], B[y]), h = max(A[y], B[y]);
                for (double cut : ys)
                    for (double t = cut + P * std::ceil((l - cut) / P); t < h; t += P)
                        if (t > l)
                            cuts.push_back(canonical(arc.intersect(t, y)));
            } else {
                for (auto it = std::upper_bound(ys.begin(), ys.end(), min(A[y], B[y]));
                     it != ys.end() && *it < max(A[y], B[y]); ++it)
                    cuts.push_back(canonical(arc.intersect(*it, y)));
            }
        }
    }
    void close(Vec2 a, Vec2 b, VertexId v) {
        a[x] = canonical(a[x]);
        b[x] = canonical(b[x]);
        b = chart.near(b, a);
        if (a.x() == b.x() && a.y() == b.y())
            return;
        const auto &s = chart.s;
        const auto &vertex = body.vertex(v);
        const Vec3 A = s.point(a.x(), a.y()), B = s.point(b.x(), b.y());
        const auto mid = .5 * (a + b);
        const Vec3 M = s.point(mid.x(), mid.y());
        const double r = max({distance(A, vertex.point), distance(B, vertex.point), distance(M, vertex.point)});
        result.maxGap = max(result.maxGap, distance(A, B));
        result.maxExcess = max(result.maxExcess, r - vertex.tolerance);
        const bool spline = s.type() == SurfaceType::BSpline || s.type() == SurfaceType::CapOffset;
        const bool admitted = spline && vertex.tolerance > linearResolution() && !chart.period[0] && !chart.period[1] &&
                              r <= vertex.tolerance;
        const bool collapsed = distance(A, B) <= linearResolution() && distance(A, M) <= linearResolution() &&
                               a.y() == b.y() && abs(a.x() - b.x()) > 1e-6;
        if (!admitted && !collapsed && s.type() != SurfaceType::Cylinder && s.type() != SurfaceType::Cone &&
            s.type() != SurfaceType::Plane && abs(a.x() - b.x()) > 128 * eps * max({1., abs(a.x()), abs(b.x())}))
            omitted(a, b);
        add({}, Knot{0., a}, Knot{1., b}, true);
    }

    // Ricerca degli estremi dai campioni di posizione. Non si differenzia
    // l'equazione del piede, per rendere indipendente la controprova.
    Knot extremum(const Trace &e, Knot a, Knot b, int axis, bool minimum) const {
        for (int k = 0; k < 64; ++k) {
            const double t1 = a.t + (b.t - a.t) / 3, t2 = b.t - (b.t - a.t) / 3;
            if (!(a.t < t1 && t1 < t2 && t2 < b.t))
                break;
            Knot A{t1, e.at(t1, &a.uv)}, B{t2, e.at(t2, &b.uv)};
            // Sul tratto vincolato il minimo o massimo è un intervallo:
            // tenere un campione al suo interno, non il primo estremo.
            if (A.uv[axis] == B.uv[axis] && e.active(A, axis) && e.active(B, axis))
                return A;
            if ((A.uv[axis] < B.uv[axis]) == minimum)
                b = B;
            else
                a = A;
        }
        return a;
    }
    std::pair<Vec2, Vec2> boundary(FinId id) {
        const auto &fin = body.fin(id);
        const auto &edge = body.edge(fin.edge);
        if (!edge.curve)
            throw std::domain_error("spigolo senza curva");
        Trace trace{&chart, &edge, &fin};
        auto breaks = edge.curve->breakpoints(edge.range);
        if (fin.pcurve) {
            const auto v = fin.pcurve->breakpoints(edge.range);
            breaks.insert(breaks.end(), v.begin(), v.end());
            sortCuts(breaks);
        }
        if (breaks.size() < 2)
            throw std::domain_error("intervallo bordo vuoto");
        const int n = breaks.size() < 8 ? 24 : breaks.size() < 256 ? 8 : 4;
        Knot p{breaks.front(), trace.at(breaks.front())};
        const Vec2 first = p.uv;
        for (size_t j = 1; j < breaks.size(); ++j) {
            vector<Knot> samples{p}, nodes{p};
            // Esaminare i dintorni unilaterali di ciascun nodo. Una
            // svolta molto prossima alla giunzione può restare fuori
            // dal primo e dall'ultimo campione uniforme della campata.
            const auto sample = [&](double t) {
                if (t > samples.back().t && t <= breaks[j])
                    samples.push_back({t, trace.at(t, &samples.back().uv)});
            };
            const double length = breaks[j] - breaks[j - 1];
            for (double delta : {0x1p-19, 0x1p-12, 0x1p-6})
                sample(breaks[j - 1] + delta * length);
            for (int i = 1; i < n; ++i)
                sample(breaks[j - 1] + length * (double(i) / n));
            for (double delta : {0x1p-6, 0x1p-12, 0x1p-19})
                sample(breaks[j] - delta * length);
            sample(breaks[j]);
            p = samples.back();
            nodes.push_back(p);
            for (int k : {0, 1}) {
                for (size_t i = 1; i < samples.size(); ++i) {
                    if (i + 1 == samples.size())
                        continue;
                    const double l = samples[i].uv[k] - samples[i - 1].uv[k];
                    const double r = samples[i + 1].uv[k] - samples[i].uv[k];
                    if (l * r < 0 && min(abs(l), abs(r)) > 128 * eps * (1 + abs(samples[i].uv[k])))
                        nodes.push_back(extremum(trace, samples[i - 1], samples[i + 1], k, r > 0));
                }
                // Due transizioni sullo stesso lato possono cadere fra
                // due campioni liberi. Includere anche gli estremi trovati.
                auto probes = samples;
                probes.insert(probes.end(), nodes.begin(), nodes.end());
                std::sort(probes.begin(), probes.end(), [](auto a, auto b) { return a.t < b.t; });
                for (size_t i = 1; i < probes.size(); ++i) {
                    auto a = probes[i - 1], b = probes[i];
                    if (!(a.t < b.t)) continue;
                    const bool fixed = trace.active(a, k);
                    if (fixed != trace.active(b, k)) {
                        for (int step = 0; step < 48; ++step) {
                            const double t = .5 * (a.t + b.t);
                            if (!(a.t < t && t < b.t))
                                break;
                            const Knot trial{t, trace.at(t, &a.uv)};
                            if (trace.active(trial, k) == fixed)
                                a = trial;
                            else
                                b = trial;
                        }
                        nodes.push_back(b);
                    }
                }
                if (chart.period[k] && abs(p.uv[k] - samples.front().uv[k]) > .25 * chart.period[k])
                    nodes.insert(nodes.end(), samples.begin(), samples.end());
            }
            std::sort(nodes.begin(), nodes.end(), [](auto a, auto b) { return a.t < b.t; });
            for (size_t i = 1; i < nodes.size(); ++i)
                if (nodes[i - 1].t < nodes[i].t)
                    add(trace, nodes[i - 1], nodes[i], fin.sense);
        }
        return fin.sense ? std::make_pair(first, p.uv) : std::make_pair(p.uv, first);
    }
    // Su un toro non c'è un estremo esterno al pezzo. Gli attraversamenti
    // determinano la molteplicità a meno di una costante intera comune.
    // Cerchiamo l'unica traslazione con interno 1 ed esterno 0 su tutta
    // la carta. Una eventuale zona a molteplicità anomala rimane segnalata.
    void periodicOrigin() {
        std::map<int, double> measure;
        int w = 0;
        for (size_t j = 1; j < cuts.size(); ++j) {
            const double a = cuts[j - 1], b = cuts[j], z = .5 * (a + b);
            auto it = events.find(a);
            if (it != events.end())
                w += it->second;
            if (!(a < z && z < b))
                continue;
            vector<std::pair<double, int>> hits;
            for (const auto &arc : arcs)
                if (arc.lo < z && z < arc.hi)
                    hits.emplace_back(ordinate(arc.intersect(z, x)), arc.sign);
            std::sort(hits.begin(), hits.end());
            auto last = meridian;
            int local = w;
            for (auto [h, sign] : hits) {
                measure[local] += (h - last) * (b - a);
                last = h;
                local += sign;
            }
            measure[local] += (meridian + chart.period[y] - last) * (b - a);
        }
        double best = -1.;
        for (auto [key, value] : measure) {
            auto next = measure.find(key + 1);
            const double score = value + (next == measure.end() ? 0. : next->second);
            if (score > best) {
                best = score;
                offset = -key;
            }
        }
    }

    Result run() {
        bool started = false;
        for (auto loop : face.loops) {
            Vec2 first{}, previous{};
            const auto fins = body.loopFins(loop);
            for (auto f : fins) {
                const auto ends = boundary(f);
                if (!started)
                    v0 = ends.first.y();
                if (f == fins.front())
                    first = ends.first;
                else
                    close(previous, ends.first, body.finStart(f));
                previous = ends.second;
                started = true;
            }
            if (!fins.empty())
                close(previous, first, body.finStart(fins.front()));
        }
        if (!started && (!chart.domain[0].isFinite() || !chart.domain[1].isFinite()))
            throw std::domain_error("faccia illimitata");
        if (started && arcs.empty() && events.empty())
            throw std::domain_error("sezioni vuote");
        sortCuts(cuts);
        if (started && chart.period[y])
            periodicOrigin();
        std::sort(arcs.begin(), arcs.end(), [](const Arc &a, const Arc &b) { return a.lo < b.lo; });
        vector<const Arc *> active;
        vector<std::pair<double, int>> hits;
        size_t next = 0;
        for (size_t j = 1; j < cuts.size(); ++j) {
            const double a = cuts[j - 1], b = cuts[j], half = .5 * (b - a);
            active.erase(std::remove_if(active.begin(), active.end(), [&](const Arc *p) { return p->hi <= a; }),
                         active.end());
            while (next < arcs.size() && arcs[next].lo <= a)
                active.push_back(&arcs[next++]);
            auto event = events.find(a);
            if (event != events.end())
                offset += event->second;
            if (started && active.empty() && !offset)
                continue;
            for (auto [node, w] : outer.nodes) {
                const double t = .5 * pi * (node + 1), z = a + half * (1. - std::cos(t));
                if (!(a < z && z < b))
                    continue;
                const long double weight = .5 * pi * w * half * std::sin(t);
                hits.clear();
                for (auto arc : active)
                    hits.emplace_back(ordinate(arc->intersect(z, x)), arc->sign);
                std::sort(hits.begin(), hits.end());
                const auto segment = [&](double l, double h, int winding = 1) {
                    if (!(l < h) || !winding)
                        return;
                    if (winding != 1)
                        result.nonSimple += double(weight) * (h - l);
                    if (!std::isfinite(l) || !std::isfinite(h)) {
                        result.unpaired += double(weight);
                        return;
                    }
                    for (auto k = std::upper_bound(ys.begin(), ys.end(), l); k != ys.end() && *k < h; ++k) {
                        integrate(result.closed, z, l, *k, winding * weight, x);
                        l = *k;
                    }
                    integrate(result.closed, z, l, h, winding * weight, x);
                };
                double bottom = chart.domain[y].lo, top = chart.domain[y].hi;
                if (chart.period[y]) {
                    bottom = meridian;
                    top = bottom + chart.period[y];
                }
                if (const auto *cone = dynamic_cast<const ConicalSurface *>(&chart.s)) {
                    const double apex = -cone->referenceRadius() / std::sin(cone->semiAngle());
                    if (hits.front().first >= apex)
                        bottom = apex;
                    else
                        top = apex;
                }
                const bool bounded = chart.period[x] &&
                                     (chart.period[y] || chart.s.type() == SurfaceType::Sphere ||
                                      chart.s.type() == SurfaceType::Cone || chart.s.type() == SurfaceType::Revolution);
                if (hits.empty()) {
                    segment(bottom, top);
                    continue;
                }
                // Sommare gli attraversamenti orientati. Due eventi che
                // si compensano alla stessa ordinata non aprono una sezione.
                int winding = 0;
                if (chart.period[y])
                    winding = offset;
                else if (bounded && std::isfinite(bottom)) {
                    // Lato infinito sempre vuoto: il numero interno si può
                    // ricavare all'indietro se il polo finito è in basso.
                    if (!std::isfinite(top)) {
                        for (const auto &hit : hits)
                            winding -= hit.second;
                    } else
                        winding = hits.front().second < 0 ? 1 : 0;
                }
                double last = bottom;
                for (auto [h, sign] : hits) {
                    segment(last, h, winding);
                    winding += sign;
                    last = h;
                }
                if (chart.period[y]) {
                    segment(last, top, winding);
                    if (winding != offset)
                        result.unpaired += double(weight);
                } else if (winding != 0 && bounded && std::isfinite(top))
                    segment(last, top, winding);
                else if (winding != 0)
                    result.unpaired += double(weight);
            }
        }
        if (!std::isfinite(result.closed.volume) || !std::isfinite(result.closed.area) ||
            !std::isfinite(result.omitted.volume) || !(result.closed.area > 0.))
            throw std::domain_error("integrale nullo o non finito");
        return result;
    }
};
} // namespace

int main(int argc, char **argv) {
    using namespace ForgeCad::Kernel;
    if (argc < 5) {
        std::cerr << "forgekernel_volume_sections file.b asse ordine_esterno ordine_interno [facce...]\n";
        return 2;
    }
    try {
        std::ifstream in(argv[1], std::ios::binary);
        if (!in)
            throw std::runtime_error("lettura B-rep non riuscita");
        const auto body = readBodyBinary(std::string(std::istreambuf_iterator<char>(in), {}));
        if (body.isSheet())
            throw std::domain_error("il volume richiede un solido");
        const int axis = std::stoi(argv[2]);
        if (axis < 0 || axis > 2)
            throw std::invalid_argument("asse atteso 0,1,2");
        const Rule outer(std::stoi(argv[3])), inner(std::stoi(argv[4]));
        const auto center = origin(body);
        std::set<int> ids;
        for (int i = 5; i < argc; ++i)
            ids.insert(std::stoi(argv[i]));
        std::cout << std::setprecision(17);
        Integral total, missing;
        int n = 0, failures = 0;
        for (auto id : body.faces()) {
            if (argc > 5 && !ids.erase(id.index))
                continue;
            ++n;
            const auto &face = body.face(id);
            const int type = int(face.surface->type());
            try {
                auto r = face.surface->type() == SurfaceType::Plane
                             ? planar(body, id, center, outer)
                             : Sections(body, id, center, axis, outer, inner).run();
                if (!std::isfinite(r.closed.volume) || !std::isfinite(r.closed.area) || !(r.closed.area > 0.))
                    throw std::domain_error("faccia priva di area positiva o flusso non finito");
                if (!body.region(body.shell(face.shell).region).solid)
                    r.closed.volume = r.omitted.volume = 0.;
                total.add(r.closed);
                missing.add(r.omitted);
                if (r.unpaired > 0.)
                    ++failures;
                std::cout << "FACE " << id.index << ' ' << type << ' ' << r.closed.volume << ' ' << r.closed.area << ' '
                          << r.axis << ' ' << r.unpaired << ' ' << r.maxGap << ' ' << r.maxExcess << ' ' << r.samples
                          << (r.unpaired > 0. ? " WINDING " : " OK ") << r.omitted.volume << ' ' << r.omitted.area
                          << ' ' << r.nonSimple << std::endl;
            } catch (const std::exception &e) {
                ++failures;
                std::cerr << "Faccia " << id.index << " " << e.what() << '\n';
                std::cout << "FACE " << id.index << ' ' << type << " nan nan -1 nan nan nan 0 ERROR nan nan nan"
                          << std::endl;
            }
        }
        if (!ids.empty())
            throw std::invalid_argument("indice di faccia assente");
        std::cout << "TOTAL " << total.volume << ' ' << total.area << ' ' << n << ' ' << failures << ' '
                  << missing.volume << ' ' << missing.area << std::endl;
        return failures ? 1 : 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 2;
    }
}

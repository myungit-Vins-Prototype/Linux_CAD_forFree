#include "fk_cap_offset.h"
#include "fk_shell_draft.h"
#include "fk_curve_ops.h"
#include "fk_offset.h"
#include "fk_curve_fit_bounds.h"
#include "fk_offset_support.h"
#include "fk_open_offset.h"

#include <algorithm>
#include <optional>
#include <array>
#include <cmath>
#include <exception>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>

#include "fk_bspline_basis.h"
#include "fk_boolean.h"
#include "fk_body_check.h"
#include "fk_bspline_surface.h"
#include "fk_classify.h"
#include "fk_classify_uv.h"
#include "fk_curve_algo.h"
#include "fk_exchange.h"
#include "fk_intersect.h"
#include "fk_parallel_ranges.h"
#include "fk_surface_jet.h"
#include "fk_planar_blend_trim.h"
#include "fk_pcurve.h"
#include "fk_surface.h"
#include "fk_sheet.h"
#include "fk_sew.h"
#include "fk_surface_algo.h"
#include "fk_transform.h"
#include "fk_timing.h"

namespace ForgeCad::Kernel {

namespace {

constexpr double kSeamAngularStabilization = 1e-3;

// Derivata di f in t, del secondo ordine: centrale (side 0) o da una parte
// (side +1 verso t crescenti, -1 verso t decrescenti: dentro un tratto liscio
// quando dall'altra parte c'e' un angolo o il bordo del dominio).
template <class F>
auto derivative(const F &f, double t, double h, int side) -> decltype(f(t)) {
    if (side > 0) return (-3.0 * f(t) + 4.0 * f(t + h) - f(t + 2.0 * h)) / (2.0 * h);
    if (side < 0) return (3.0 * f(t) - 4.0 * f(t - h) + f(t - 2.0 * h)) / (2.0 * h);
    return (f(t + h) - f(t - h)) / (2.0 * h);
}

Vec3 bezier(const Vec3 &p0, const Vec3 &p1, const Vec3 &p2, const Vec3 &p3, double s) {
    const double r = 1.0 - s;
    return r * r * r * p0 + 3.0 * r * r * s * p1 + 3.0 * r * s * s * p2 + s * s * s * p3;
}

std::vector<double> sortedBreaks(const Interval &range, std::vector<double> breaks, double minimumGap) {
    std::sort(breaks.begin(), breaks.end());
    std::vector<double> cuts{range.lo};
    for (double b : breaks)
        if (b > cuts.back() + minimumGap && b < range.hi - minimumGap) cuts.push_back(b);
    cuts.push_back(range.hi);
    return cuts;
}

// Superficie a distanza O = S + d N in (u, v) con le derivate esatte O_u, O_v
// e O_uv (dalle derivate di S fino al terzo ordine). Le derivate si prendono
// appena dentro la cella (side +1/-1 per direzione): sulle linee di nodo le
// derivate di ordine alto di S cambiano da una parte all'altra.
struct OffsetJet {
    Vec3 p, pu, pv, puv;
};

OffsetJet offsetJet(const Surface &surface, double d, double u, double v, int su, int sv, double eu, double ev) {
    OffsetJet jet;
    Vec3 s[16];
    surface.evaluate(u + su * eu, v + sv * ev, 3, s);
    const auto at = [&](int k, int l) { return s[Surface::derivativeIndex(k, l, 3)]; };
    const Vec3 Su = at(1, 0), Sv = at(0, 1), Suu = at(2, 0), Suv = at(1, 1), Svv = at(0, 2), Suuv = at(2, 1), Suvv = at(1, 2);
    const Vec3 n = cross(Su, Sv), nu = cross(Suu, Sv) + cross(Su, Suv), nv = cross(Suv, Sv) + cross(Su, Svv);
    const Vec3 nuv = cross(Suuv, Sv) + cross(Suu, Svv) + cross(Su, Suvv);
    const double length = norm(n);
    if (!(length > 0.0)) throw std::domain_error("offset: punto singolare della superficie B-spline (normale nulla)");
    const double r = 1.0 / length, r3 = r * r * r;
    const double a = dot(n, nu), b = dot(n, nv);
    const double ru = -a * r3, rv = -b * r3;
    const double ruv = -(dot(nv, nu) + dot(n, nuv)) * r3 + 3.0 * a * b * r3 * r * r;
    const Vec3 N = n * r;
    // Il jet del nodo fornisce sia il punto sia la normale, distinti
    // dal jet unilaterale usato per le derivate dell'offset.
    Vec3 t[4];
    surface.evaluate(u, v, 1, t);
    const Vec3 m = cross(t[Surface::derivativeIndex(1, 0, 1)], t[Surface::derivativeIndex(0, 1, 1)]);
    const Vec3 nAt = norm(m) > 0.0 ? m / norm(m) : N;
    jet.p = t[0] + d * nAt;
    jet.pu = Su + d * (nu * r + n * ru);
    jet.pv = Sv + d * (nv * r + n * rv);
    jet.puv = Suv + d * (nuv * r + nu * rv + nv * ru + n * ruv);
    return jet;
}

class InternalNormalDiscontinuity final : public std::domain_error {
public:
    using std::domain_error::domain_error;
};

// Un loft puo' avere nodi C0 dentro una singola faccia. Un salto di normale
// produce due offset distinti: nessuna griglia continua puo' approssimarli.
// Valutiamo i due limiti sulle pezze di Bezier, senza epsilon che confondano
// uno spigolo con una zona liscia molto curva o con una campata stretta.
// Linee di nodo (u = costante se il primo e' vero) dove la normale salta
// dentro la finestra; `first` si ferma alla prima.
std::vector<std::pair<bool, double>> creasedKnotLines(const BSplineSurface &surface, double d, const Interval &uw, const Interval &vw, double tolerance,
                                                      bool first = false) {
    std::vector<std::pair<bool, double>> found;
    const auto sharp = surface.cachedSharpKnotLines();
    if (sharp->u.empty() && sharp->v.empty()) return found;
    const auto patches = surface.cachedBezierPatches();
    const auto us = surface.uBreakpoints(surface.uDomain()), vs = surface.vBreakpoints(surface.vDomain());
    const std::size_t nu = us.size() - 1, nv = vs.size() - 1;
    const auto check = [&](const BSplineSurface &a, const BSplineSurface &b, bool fixedU, double knot, Interval range) {
        const Interval window = fixedU ? uw : vw;
        if (!(knot > window.lo && knot < window.hi)) return;
        if (std::find(found.begin(), found.end(), std::make_pair(fixedU, knot)) != found.end()) return;
        if (first && !found.empty()) return;
        const Interval transverse = fixedU ? vw : uw;
        range.lo = std::max(range.lo, transverse.lo), range.hi = std::min(range.hi, transverse.hi);
        if (!(range.hi > range.lo)) return;
        for (double fraction : {0.125, 0.25, 0.5, 0.75, 0.875}) {
            const double t = range.lo + fraction * range.length();
            Vec3 na, nb;
            try {
                na = a.normal(fixedU ? knot : t, fixedU ? t : knot);
                nb = b.normal(fixedU ? knot : t, fixedU ? t : knot);
            } catch (const std::domain_error &) { continue; } // i poli si trattano nel calcolo della superficie
            const double jump = norm(na - nb);
            if (jump > 1e-7 && std::fabs(d) * jump > 10.0 * tolerance) {
                found.emplace_back(fixedU, knot);
                return;
            }
        }
    };
    for (std::size_t i = 0; i < nu; ++i)
        for (std::size_t j = 0; j < nv; ++j) {
            if (i + 1 < nu && std::find(sharp->u.begin(), sharp->u.end(), us[i + 1]) != sharp->u.end())
                check((*patches)[i * nv + j], (*patches)[(i + 1) * nv + j], true, us[i + 1], {vs[j], vs[j + 1]});
            if (j + 1 < nv && std::find(sharp->v.begin(), sharp->v.end(), vs[j + 1]) != sharp->v.end())
                check((*patches)[i * nv + j], (*patches)[i * nv + j + 1], false, vs[j + 1], {us[i], us[i + 1]});
        }
    return found;
}

void requireContinuousNormals(const BSplineSurface &surface, double d, const Interval &uw, const Interval &vw, double tolerance) {
    const auto found = creasedKnotLines(surface, d, uw, vw, tolerance, true);
    if (!found.empty())
        throw InternalNormalDiscontinuity("offset: discontinuita della normale interna alla faccia lungo "
            + std::string(found.front().first ? "u=" : "v=") + std::to_string(found.front().second)
            + "; dividere la faccia sugli spigoli interni o ricostruire il loft con continuita tangente");
}

// La superficie a distanza si ripiega dove d supera il raggio di curvatura
// dalla parte verso cui ci si sposta: lungo una direzione principale
// O_u = (1 - d k) S_u (k con il segno di S_uu . N). Campioni sulla finestra e
// sulle linee di nodo; senza, il fit convergeva su una superficie con le
// cuspidi e il rifilo della cucitura falliva con "vettore nullo".
void requireOffsetBelowCurvature(const Surface &surface, double d, const Interval &window, const Interval &vWindow) {
    // Solo dentro il dominio: la finestra puo' prolungare la superficie per il
    // rifilo della cucitura, e il polinomio estrapolato si curva di piu'
    // (quel tratto si taglia via).
    const Interval ud = surface.uDomain(), vd = surface.vDomain();
    const Interval uw{std::max(window.lo, ud.lo), std::min(window.hi, ud.hi)}, vw{std::max(vWindow.lo, vd.lo), std::min(vWindow.hi, vd.hi)};
    if (!(uw.lo < uw.hi && vw.lo < vw.hi)) return;
    std::vector<double> us = surface.uBreakpoints(uw), vs = surface.vBreakpoints(vw);
    for (int k = 0; k <= 64; ++k) us.push_back(uw.lo + uw.length() * k / 64.0), vs.push_back(vw.lo + vw.length() * k / 64.0);
    double worst = 0.0;
    Vec2 worstUV;
    for (double u : us)
        for (double v : vs) {
            Vec3 s[9];
            surface.evaluate(u, v, 2, s);
            const auto at = [&](int a, int b) { return s[Surface::derivativeIndex(a, b, 2)]; };
            const Vec3 su = at(1, 0), sv = at(0, 1), m = cross(su, sv);
            const double length = norm(m);
            if (!(length > 0.0)) continue;  // punti singolari: li tratta il fit
            const Vec3 n = m / length;
            const double E = dot(su, su), F = dot(su, sv), G = dot(sv, sv);
            const double L = dot(at(2, 0), n), M = dot(at(1, 1), n), N = dot(at(0, 2), n);
            const double area = E * G - F * F;
            if (!(area > 0.0)) continue;
            const double K = (L * N - M * M) / area, H = (E * N - 2.0 * F * M + G * L) / (2.0 * area);
            const double root = std::sqrt(std::max(0.0, H * H - K));
            const double ratio = std::max(d * (H + root), d * (H - root));
            if (ratio > worst) {
                worst = ratio;
                worstUV = Vec2(u, v);
            }
        }
    // worst = |d| / raggio minimo dalla parte dello spostamento.
    if (worst >= 1.0) {
        std::ostringstream message;
        message.precision(4);
        message << "offset: distanza " << std::fabs(d) << " oltre il raggio di curvatura della faccia (minimo " << std::fabs(d) / worst
                << " da quella parte): la superficie a distanza si ripiega";
        throw OffsetCurvatureError(message.str(), std::fabs(d) / worst, worstUV);
    }
}

// Interpolazione cubica C2 con le derivate agli estremi (de Boor, "clamped"):
// nodi x_0..x_n semplici all'interno, quadrupli agli estremi; n + 3 poli,
// il primo e l'ultimo nei punti, il secondo e il penultimo dalle derivate.
// La matrice di collocazione delle B-spline e' totalmente positiva:
// eliminazione a banda senza pivot (de Boor, A Practical Guide to Splines).
std::vector<double> clampedKnots(const std::vector<double> &x) {
    std::vector<double> knots(4, x.front());
    knots.insert(knots.end(), x.begin() + 1, x.end() - 1);
    knots.insert(knots.end(), 4, x.back());
    return knots;
}

std::vector<Vec3> clampedCubic(const std::vector<double> &x, const std::vector<double> &knots, const std::vector<Vec3> &values,
                               const Vec3 &startSlope, const Vec3 &endSlope) {
    const std::size_t n = x.size() - 1;
    std::vector<Vec3> poles(n + 3);
    poles[0] = values.front();
    poles[1] = values.front() + ((x[1] - x[0]) / 3.0) * startSlope;
    poles[n + 2] = values.back();
    poles[n + 1] = values.back() - ((x[n] - x[n - 1]) / 3.0) * endSlope;
    if (n < 2) return poles;
    // Incognite: poli 2..n (n - 1). Riga r: il nodo x_{r+1}, al piu' tre poli non nulli.
    const std::size_t m = n - 1;
    std::vector<std::array<double, 3>> band(m);  // coefficienti dei poli r+1, r+2, r+3 (colonne r-1, r, r+1)
    std::vector<Vec3> rhs(m);
    const int poleCount = int(n + 3);
    for (std::size_t r = 0; r < m; ++r) {
        const double t = x[r + 1];
        const int span = detail::findSpan(knots, 3, poleCount, t);
        double basis[4];
        detail::basisFunctionDerivatives(knots, span, t, 3, 0, basis);
        band[r] = {0.0, 0.0, 0.0};
        rhs[r] = values[r + 1];
        for (int k = 0; k < 4; ++k) {
            const int pole = span - 3 + k;
            const double b = basis[k];
            if (b == 0.0) continue;
            if (pole < 2 || pole > int(n)) {
                rhs[r] -= b * poles[std::size_t(pole)];
                continue;
            }
            const int column = pole - 2;  // incognita
            const int offset = column - int(r) + 1;
            if (offset < 0 || offset > 2) throw std::logic_error("offset: interpolazione cubica fuori banda");
            band[r][std::size_t(offset)] = b;
        }
    }
    // Thomas (tridiagonale: sotto, diagonale, sopra).
    for (std::size_t r = 1; r < m; ++r) {
        const double factor = band[r][0] / band[r - 1][1];
        band[r][1] -= factor * band[r - 1][2];
        rhs[r] -= factor * rhs[r - 1];
    }
    std::vector<Vec3> unknown(m);
    unknown[m - 1] = rhs[m - 1] / band[m - 1][1];
    for (std::size_t r = m - 1; r-- > 0;) unknown[r] = (rhs[r] - band[r][2] * unknown[r + 1]) / band[r][1];
    for (std::size_t r = 0; r < m; ++r) poles[r + 2] = unknown[r];
    return poles;
}

// Superficie a distanza di una B-spline come bicubica C2: interpolazione
// tensoriale dei punti di O = S + d N sulla griglia (derivate O_u, O_v, O_uv
// esatte solo sui bordi), divisa nei tratti in cui S e' liscia. Sulle linee di
// nodo di S (dove O e' solo G1) i nodi sono tripli e le derivate si prendono
// dalla parte di ciascun tratto, come nella Hermite. Rispetto alla Hermite
// (nodi interni tripli, 3 n + 1 poli per direzione) i poli sono circa un terzo
// per direzione: sulle superfici a distanza dei loft con la cucitura
// mantenuta erano oltre un milione. Griglia infittita finche' lo scarto da O
// nello stesso (u, v) e' sotto la tolleranza; nullptr se non converge (si
// ripiega sulla Hermite).
// Poli della Hermite oltre i quali si tiene la C2 (circa un terzo per direzione).
constexpr std::size_t kDenseOffsetPoles = 200000;

// Fuori dal dominio naturale continua lo stesso polinomio terminale.
// L'estremo naturale non e' quindi una discontinuita' nel dominio esteso:
// inserirlo creerebbe celle microscopiche per il solo rumore delle SP-curve.
// I nodi interni reali restano tutti presenti.
std::vector<double> offsetParameterBreaks(const Surface &surface, const Interval &window, bool u, bool preserveEndSections) {
    auto breaks = u ? surface.uBreakpoints(window) : surface.vBreakpoints(window);
    if (preserveEndSections) return breaks;
    const auto domain = u ? surface.uDomain() : surface.vDomain();
    breaks.erase(std::remove_if(breaks.begin(), breaks.end(), [&](double t) {
        return (t == domain.lo || t == domain.hi) && t > window.lo && t < window.hi;
    }), breaks.end());
    return breaks;
}

struct OffsetWork {
    detail::RangeTeam *team = nullptr;
    std::size_t owner = 0;

    template<class Task>
    void distribute(std::size_t count, unsigned threads, const Task &task, std::size_t grain = 16) const {
        if (team && count >= 8 * grain)
            team->share(owner, count, grain, [&](std::size_t i, std::size_t) { task(i); });
        else
            parallelFor(count, threads, task);
    }
};

Vec3 offsetSample(const Surface &surface, double d, double u, double v) {
    cancellationPoint();
    Vec3 jet[4];
    surface.evaluate(u, v, 1, jet);
    return jet[0] + d * detail::normalFromFirstJet(jet);
}

// Il fit riusa gli stessi parametri lungo righe e colonne. Le basi
// della superficie sorgente si calcolano una sola volta per parametro.
// Per le istanze si trasformano i jet dopo la valutazione nella base.
class OffsetGrid {
    static constexpr int maxDegree = 40;
    struct Axis {
        int first;
        double w[2 * (maxDegree + 1)];
    };
    using Table = std::vector<std::array<Axis, 5>>;
    const BSplineSurface &source;
    const BSplineSurface &base;
    std::vector<Vec3> poles;
    std::vector<double> weights;
    Table uBasis, vBasis;

    static void tabulate(Table &table, const std::vector<double> &grid, const std::vector<double> &knots, int count, int degree) {
        table.resize(grid.size() - 1);
        for (std::size_t i = 0; i < table.size(); ++i)
            for (int q = 0; q <= 4; ++q) {
                auto &b = table[i][q];
                const double t = grid[i] + (.25 * q) * (grid[i + 1] - grid[i]);
                const int span = detail::findSpan(knots, degree, count, t);
                b.first = span - degree;
                detail::basisFunctionDerivatives(knots, span, t, degree, 1, b.w);
            }
    }

    template<bool rational>
    void evaluate(const Axis &u, const Axis &v, Vec3 *jet) const {
        const int nu = base.uDegree() + 1, nv = base.vDegree() + 1, stride = base.vPoleCount();
        const int first = u.first * stride + v.first;
        const Vec3 *block = poles.data() + first;
        const Vec3 origin = block[0];
        Vec3 p, su, sv;
        double w = 0., wu = 0., wv = 0.;
        for (int i = 0; i < nu; ++i) {
            const Vec3 *row = block + i * stride;
            const double b = u.w[i], db = u.w[i + nu];
            if (b != 0.) {
                for (int j = 0; j < nv; ++j) {
                    const double weight = rational ? weights[first + i * stride + j] : 1.;
                    const double value = b * v.w[j] * weight, dv = b * v.w[j + nv] * weight;
                    p += value * (row[j] - origin);
                    sv += dv * (row[j] - (rational ? origin : row[0]));
                    if constexpr (rational) { w += value; wv += dv; }
                }
            }
            if (db != 0.) {
                for (int j = 0; j < nv; ++j) {
                    const double weight = rational ? weights[first + i * stride + j] : 1.;
                    const double du = db * v.w[j] * weight;
                    su += du * (row[j] - (rational ? origin : block[j]));
                    if constexpr (rational) wu += du;
                }
            }
        }
        if constexpr (rational) {
            p /= w;
            sv = (sv - wv * p) / w;
            su = (su - wu * p) / w;
        }
        jet[0] = p + origin;
        jet[1] = sv;
        jet[2] = su;
    }
public:
    explicit OffsetGrid(const BSplineSurface &s) : source(s), base(s.basis() ? *s.basis() : s) {}

    bool prepare(const std::vector<double> &us, const std::vector<double> &vs) {
        if ((us.size() - 1) * (vs.size() - 1) < 128) return false;
        const auto count = std::size_t(base.uPoleCount()) * base.vPoleCount();
        // Limita sia la copia dei poli che le basi sulle griglie molto allungate.
        if (count > 1500000 || us.size() + vs.size() > 10000 || base.uDegree() > maxDegree ||
            base.vDegree() > maxDegree || base.isUPeriodic() || base.isVPeriodic()) return false;
        if (poles.empty()) {
            poles.reserve(count);
            if (base.isRational()) weights.reserve(count);
            for (int i = 0; i < base.uPoleCount(); ++i)
                for (int j = 0; j < base.vPoleCount(); ++j) {
                    poles.push_back(base.pole(i, j));
                    if (base.isRational()) weights.push_back(base.weight(i, j));
                }
        }
        tabulate(uBasis, us, base.uKnots(), base.uPoleCount(), base.uDegree());
        tabulate(vBasis, vs, base.vKnots(), base.vPoleCount(), base.vDegree());
        return true;
    }
    Vec3 point(double d, std::size_t i, std::size_t j, int a, int b) const {
        cancellationPoint();
        Vec3 jet[4];
        if (weights.empty()) evaluate<false>(uBasis[i][a], vBasis[j][b], jet);
        else evaluate<true>(uBasis[i][a], vBasis[j][b], jet);
        if (source.basis()) {
            jet[0] = source.placement().applyToPoint(jet[0]);
            jet[1] = source.placement().applyToVector(jet[1]);
            jet[2] = source.placement().applyToVector(jet[2]);
        }
        return jet[0] + d * detail::normalFromFirstJet(jet);
    }
};

struct OffsetSamples {
    std::vector<double> u, v;
    struct Cell { std::array<Vec3, 21> o; };
    std::vector<Cell> cells;
};

SurfacePtr offsetBSplineC2(const Surface &surface, double d, const Interval &uw, const Interval &vw, double tolerance, bool preserveEndSections, OffsetWork work,
                            std::vector<OffsetSamples> &saved) {
    requireContinuousNormals(static_cast<const BSplineSurface &>(surface), d, uw, vw, tolerance);
    const std::vector<double> uSegments = sortedBreaks(uw, offsetParameterBreaks(surface, uw, true, preserveEndSections), 1e-9 * uw.length());
    const std::vector<double> vSegments = sortedBreaks(vw, offsetParameterBreaks(surface, vw, false, preserveEndSections), 1e-9 * vw.length());
    const auto O = [&](double u, double v) { return offsetSample(surface, d, u, v); };
    std::vector<double> us = uSegments, vs = vSegments;
    // Nodi della griglia per tratto: [inizio, fine) degli indici in us/vs.
    // La prima e l'ultima cella di ogni tratto restano cubiche di Hermite
    // (nodi tripli, derivate esatte ai due estremi): i prolungamenti delle
    // superfici (extendSheet, cucitura dell'offset) estrapolano proprio
    // quel polinomio, e con la sola derivata prima imposta al bordo la
    // seconda derivata dell'interpolante C2 li faceva divergere tra le due
    // meta' di un loft.
    const auto pieces = [](const std::vector<double> &grid, const std::vector<double> &segments) {
        std::vector<std::pair<std::size_t, std::size_t>> result;
        std::size_t start = 0;
        for (std::size_t k = 1; k < segments.size(); ++k) {
            const std::size_t end = std::size_t(std::lower_bound(grid.begin(), grid.end(), segments[k]) - grid.begin());
            if (end - start >= 3) {
                result.push_back({start, start + 1});
                result.push_back({start + 1, end - 1});
                result.push_back({end - 1, end});
            } else {
                result.push_back({start, end});
            }
            start = end;
        }
        return result;
    };
    const unsigned threads = threadCount(0);
    // Derivate di O nei nodi, conservate tra un giro e l'altro (la griglia
    // cresce soltanto): chiave = (u, v, lato in u, lato in v).
    // Una chiave per asse invece di due ricerche nell'albero per
    // ogni coppia. Gli indici restano validi anche se un lato scompare
    // da un giro e ritorna in quello successivo.
    using Coordinates = std::map<std::pair<double, int>, std::size_t>;
    Coordinates uKeys, vKeys;
    struct Node {
        double value, epsilon;
        int side;
        std::size_t index;
    };
    struct Axis {
        std::vector<std::size_t> ids;
        std::vector<Node> nodes;
    };
    std::vector<std::vector<std::optional<OffsetJet>>> jets;
    const auto indices = [](Coordinates &keys, const std::vector<double> &grid, const auto &parts) {
        Axis axis;
        axis.ids.reserve(grid.size() + parts.size());
        std::set<std::size_t> seen;
        for (const auto &[a, b] : parts) {
            const double epsilon = 1e-9 * (grid[b] - grid[a]);
            for (std::size_t i = a; i <= b; ++i) {
                const int side = i == b ? -1 : 1;
                const auto id = keys.emplace(std::make_pair(grid[i], side), keys.size()).first->second;
                axis.ids.push_back(id);
                if (seen.insert(id).second) axis.nodes.push_back({grid[i], epsilon, side, id});
            }
        }
        return axis;
    };
    const auto build = [&]() {
        const auto uPieces = pieces(us, uSegments), vPieces = pieces(vs, vSegments);
        const auto u = indices(uKeys, us, uPieces), v = indices(vKeys, vs, vPieces);
        // Ogni riga ha un solo proprietario. Per la chiave (u,v,lati)
        // conserva gli incrementi del primo tratto, anche dopo i raffinamenti.
        jets.resize(uKeys.size());
        {
            std::vector<std::exception_ptr> failure(u.nodes.size());
            work.distribute(u.nodes.size(), threads, [&](std::size_t k) {
                const Node &x = u.nodes[k];
                auto &row = jets[x.index];
                row.resize(vKeys.size());
                try {
                    for (const auto &y : v.nodes) {
                        auto &slot = row[y.index];
                        if (slot) continue;
                        cancellationPoint();
                        slot = offsetJet(surface, d, x.value, y.value, x.side, y.side, x.epsilon, y.epsilon);
                    }
                } catch (const OperationCancelled &) { throw; }
                catch (...) { failure[k] = std::current_exception(); }
            }, 1);
            for (const auto &error : failure)
                if (error) std::rethrow_exception(error);
        }
        // Poli globali: tratti consecutivi condividono la riga del nodo triplo.
        std::vector<std::size_t> uStart, vStart;
        std::size_t uCount = 1, vCount = 1;
        for (const auto &[a, b] : uPieces) uStart.push_back(uCount - 1), uCount += (b - a) + 2;
        for (const auto &[a, b] : vPieces) vStart.push_back(vCount - 1), vCount += (b - a) + 2;
        std::vector<Vec3> poles(uCount * vCount);
        std::vector<std::string> failure(uPieces.size() * vPieces.size());
        work.distribute(uPieces.size() * vPieces.size(), threads, [&](std::size_t job) {
            const std::size_t pu = job / vPieces.size(), pv = job % vPieces.size();
            try {
                const auto [ua, ub] = uPieces[pu];
                const auto [va, vb] = vPieces[pv];
                const std::size_t n = ub - ua, m = vb - va;
                const auto jet = [&](std::size_t i, std::size_t j) -> const OffsetJet & {
                    return *jets[u.ids[ua + pu + i]][v.ids[va + pv + j]];
                };
                // Un solo intervallo per asse: il sistema non ha incognite
                // interne. Stesse otto cubiche, senza vettori intermedi.
                if (n == 1 && m == 1) {
                    const double dx = (us[ub] - us[ua]) / 3., dy = (vs[vb] - vs[va]) / 3.;
                    Vec3 rows[2][4], slopes[2][4];
                    for (int j = 0; j < 2; ++j) {
                        const auto &a = jet(0, j), &b = jet(1, j);
                        rows[j][0] = a.p; rows[j][1] = a.p + dx * a.pu;
                        rows[j][2] = b.p - dx * b.pu; rows[j][3] = b.p;
                        slopes[j][0] = a.pv; slopes[j][1] = a.pv + dx * a.puv;
                        slopes[j][2] = b.pv - dx * b.puv; slopes[j][3] = b.pv;
                    }
                    for (int k = pu ? 1 : 0; k < 4; ++k) {
                        Vec3 *column = poles.data() + (uStart[pu] + k) * vCount + vStart[pv];
                        if (!pv) column[0] = rows[0][k];
                        column[1] = rows[0][k] + dy * slopes[0][k];
                        column[2] = rows[1][k] - dy * slopes[1][k];
                        column[3] = rows[1][k];
                    }
                    return;
                }
                const std::vector<double> x(us.begin() + std::ptrdiff_t(ua), us.begin() + std::ptrdiff_t(ub) + 1);
                const std::vector<double> y(vs.begin() + std::ptrdiff_t(va), vs.begin() + std::ptrdiff_t(vb) + 1);
                const std::vector<double> xKnots = clampedKnots(x), yKnots = clampedKnots(y);
                // Righe in u dei punti, poi dei O_v sui due bordi in v, poi colonne in v.
                std::vector<std::vector<Vec3>> rows(m + 1);
                for (std::size_t j = 0; j <= m; ++j) {
                    std::vector<Vec3> values(n + 1);
                    for (std::size_t i = 0; i <= n; ++i) values[i] = jet(i, j).p;
                    rows[j] = clampedCubic(x, xKnots, values, jet(0, j).pu, jet(n, j).pu);
                }
                std::vector<Vec3> slopes[2];
                for (int side = 0; side < 2; ++side) {
                    const std::size_t j = side ? m : 0;
                    std::vector<Vec3> values(n + 1);
                    for (std::size_t i = 0; i <= n; ++i) values[i] = jet(i, j).pv;
                    slopes[side] = clampedCubic(x, xKnots, values, jet(0, j).puv, jet(n, j).puv);
                }
                for (std::size_t k = 0; k < n + 3; ++k) {
                    std::vector<Vec3> values(m + 1);
                    for (std::size_t j = 0; j <= m; ++j) values[j] = rows[j][k];
                    const std::vector<Vec3> column = clampedCubic(y, yKnots, values, slopes[0][k], slopes[1][k]);
                    // Le righe comuni ai tratti le scrive il primo (stesse curve di bordo).
                    for (std::size_t l = 0; l < m + 3; ++l) {
                        if ((pu > 0 && k == 0) || (pv > 0 && l == 0)) continue;
                        poles[(uStart[pu] + k) * vCount + vStart[pv] + l] = column[l];
                    }
                }
            } catch (const std::exception &e) {
                failure[job] = e.what();
            }
        });
        for (const std::string &message : failure)
            if (!message.empty()) throw std::domain_error(message);
        const auto knots = [](const std::vector<double> &grid, const std::vector<std::pair<std::size_t, std::size_t>> &parts) {
            std::vector<double> result(4, grid.front());
            for (std::size_t p = 0; p < parts.size(); ++p) {
                for (std::size_t k = parts[p].first + 1; k < parts[p].second; ++k) result.push_back(grid[k]);
                if (p + 1 < parts.size()) result.insert(result.end(), 3, grid[parts[p].second]);
            }
            result.insert(result.end(), 4, grid.back());
            return result;
        };
        return std::make_shared<BSplineSurface>(3, 3, knots(us, uPieces), knots(vs, vPieces), int(uCount), int(vCount), std::move(poles));
    };
    // Punti di controllo di una cella (3 per lato interno ai lati e 3 x 3 dentro): i
    // valori di O non cambiano da un giro all'altro, solo l'interpolante.
    // L'interpolante appena costruito e' bicubico polinomiale. Per ogni
    // asse riusa le basi ai quarti, inclusi i due estremi calcolati dal
    // lato della cella. Stessa centratura e ordine di BSplineSurface.
    struct Basis {
        double parameter, weights[4];
        int first;
    };
    const auto tabulate = [](const std::vector<double> &grid, const std::vector<double> &knots, int count) {
        std::vector<std::array<Basis, 5>> rows(grid.size() - 1);
        for (std::size_t i = 0; i < rows.size(); ++i)
            for (int q = 0; q <= 4; ++q) {
                Basis &basis = rows[i][q];
                basis.parameter = grid[i] + (0.25 * q) * (grid[i + 1] - grid[i]);
                const int span = detail::findSpan(knots, 3, count, basis.parameter);
                basis.first = span - 3;
                detail::basisFunctionDerivatives(knots, span, basis.parameter, 3, 0, basis.weights);
            }
        return rows;
    };
    static constexpr int quarter[21][2] = {
        {1,0}, {1,4}, {2,0}, {2,4}, {3,0}, {3,4},
        {0,1}, {4,1}, {0,2}, {4,2}, {0,3}, {4,3},
        {1,1}, {1,2}, {1,3}, {2,1}, {2,2}, {2,3}, {3,1}, {3,2}, {3,3}
    };
    using CellSamples = OffsetSamples::Cell;
    std::size_t savedCells = 0;
    OffsetGrid grid(static_cast<const BSplineSurface &>(surface));
    // Il nuovo interpolante cambia anche lontano dalla divisione. La
    // parallela di partenza invece e' immutabile. Quando il raffinamento
    // diventa locale conserva i 21 punti originali di una sola griglia.
    // Una cella divisa perde il proprio indice, anche sui nodi multipli.
    constexpr std::size_t missing = std::size_t(-1);
    std::vector<std::size_t> sourceU, sourceV;
    std::vector<CellSamples> original;
    std::vector<unsigned char> available;
    std::size_t previousCells = 0;
    const auto refineIndex = [&](std::vector<std::size_t> &index, const std::set<std::size_t> &split) {
        if (index.empty() || split.empty()) return;
        std::vector<std::size_t> next;
        next.reserve(index.size() + split.size());
        for (std::size_t i = 0; i < index.size(); ++i) {
            if (split.count(i)) next.insert(next.end(), 2, missing);
            else next.push_back(index[i]);
        }
        index.swap(next);
    };
    std::vector<unsigned char> sameU, sameV;
    // Ogni nodo originale separa due sistemi cubici indipendenti.
    // Una divisione invalida l'intero tratto, inclusi i due vicini per
    // i poli condivisi e per la scelta del lato sul nodo triplo.
    const auto unchanged = [](const std::vector<double> &grid, const std::vector<double> &segments,
                              const std::set<std::size_t> &split) {
        std::vector<unsigned char> same(grid.size() - 1, 1);
        // Se tutti gli intervalli si dividono non resta nulla da riusare.
        if (split.size() == same.size()) return std::vector<unsigned char>(2 * same.size(), 0);
        for (auto i : split) {
            const auto upper = std::upper_bound(segments.begin(), segments.end(), grid[i]);
            if (upper == segments.end()) return std::vector<unsigned char>(same.size() + split.size(), 0);
            const auto first = upper - segments.begin() > 1 ? upper - 2 : segments.begin();
            const auto last = upper + 1 == segments.end() ? upper : upper + 1;
            const auto a = std::lower_bound(grid.begin(), grid.end(), *first) - grid.begin();
            const auto b = std::lower_bound(grid.begin(), grid.end(), *last) - grid.begin();
            std::fill(same.begin() + a, same.begin() + b, 0);
        }
        std::vector<unsigned char> next;
        next.reserve(same.size() + split.size());
        for (std::size_t i = 0; i < same.size(); ++i) {
            next.push_back(same[i]);
            if (split.count(i)) next.push_back(0);
        }
        return next;
    };
    for (int round = 0;; ++round) {
        const auto fitted = build();
        const bool prepared = grid.prepare(us, vs);
        const auto uTable = tabulate(us, fitted->uKnots(), fitted->uPoleCount());
        const auto vTable = tabulate(vs, fitted->vKnots(), fitted->vPoleCount());
        const std::size_t nu = us.size() - 1, nv = vs.size() - 1;
        // Salva solo i campioni che potrebbero servire alla Hermite.
        const bool dense = (3 * nu + 1) * (3 * nv + 1) >= kDenseOffsetPoles;
        if (dense) saved.clear();
        // Meno di 39 MiB per supporto. Sulle celle nuove o se il percorso
        // di valutazione cambia si usa sempre la valutazione diretta.
        const bool capture = dense && prepared && original.empty() && nu * nv <= 80000
            && previousCells * 5 >= nu * nv * 4;
        if (capture) {
            original.resize(nu * nv);
            available.resize(nu * nv);
            sourceU.resize(nu);
            sourceV.resize(nv);
            std::iota(sourceU.begin(), sourceU.end(), std::size_t(0));
            std::iota(sourceV.begin(), sourceV.end(), std::size_t(0));
            for (auto &row : sourceU) row *= nv;
        }
        previousCells = nu * nv;
        // Circa 19 MiB al massimo per il riuso tra i due interpolanti.
        constexpr std::size_t maxSavedCells = 40000;
        const bool remember = !dense && savedCells + nu * nv <= maxSavedCells;
        std::vector<CellSamples> samples(remember ? nu * nv : 0);
        std::vector<int> split(nu * nv, 0);
        constexpr std::size_t tile = 8;
        const auto cols = (nv + tile - 1) / tile;
        work.distribute(((nu + tile - 1) / tile) * cols, threads, [&](std::size_t block) {
            const auto i0 = block / cols * tile, j0 = block % cols * tile;
            std::array<Vec3, 3> left[tile], bottom;
            bool haveLeft[tile]{};
            for (auto i = i0; i < std::min(nu, i0 + tile); ++i) {
                bool haveBottom = false;
                for (auto j = j0; j < std::min(nv, j0 + tile); ++j) {
                    const auto c = i * nv + j;
                    if (!remember && !sameU.empty() && sameU[i] && sameV[j]
                        && uTable[i][4].parameter <= us[i + 1] && vTable[j][4].parameter <= vs[j + 1]) {
                        haveBottom = haveLeft[j - j0] = false;
                        continue;
                    }
                    CellSamples exact;
                    const auto slot = prepared && !original.empty() && sourceU[i] != missing && sourceV[j] != missing
                        ? sourceU[i] + sourceV[j] : missing;
                    if (slot != missing && available[slot]) {
                        exact = original[slot];
                        // In quarter i tre campioni del lato alto e quelli
                        // del lato destro sono alternati ai rispettivi opposti.
                        for (int q = 0; q < 3; ++q) {
                            left[j - j0][q] = exact.o[7 + 2*q];
                            bottom[q] = exact.o[1 + 2*q];
                        }
                    } else {
                        const bool useLeft = haveLeft[j - j0] && uTable[i - 1][4].parameter == uTable[i][0].parameter;
                        const bool useBottom = haveBottom && vTable[j - 1][4].parameter == vTable[j][0].parameter;
                        for (int k = 0; k < 21; ++k) {
                            const int a = quarter[k][0], b = quarter[k][1];
                            if (useLeft && a == 0) exact.o[k] = left[j - j0][b - 1];
                            else if (useBottom && b == 0) exact.o[k] = bottom[a - 1];
                            else exact.o[k] = prepared ? grid.point(d, i, j, a, b) : O(uTable[i][a].parameter, vTable[j][b].parameter);
                            if (a == 4) left[j - j0][b - 1] = exact.o[k];
                            if (b == 4) bottom[a - 1] = exact.o[k];
                        }
                        if (capture) {
                            original[c] = exact;
                            available[c] = 1;
                        }
                    }
                    haveBottom = haveLeft[j - j0] = true;
                    if (remember) samples[c] = exact;
                    const auto error = [&](int k) {
                        const Basis &u = uTable[i][quarter[k][0]], &v = vTable[j][quarter[k][1]];
                        const Vec3 origin = fitted->pole(u.first, v.first);
                        Vec3 sum;
                        for (int a = 0; a < 4; ++a) {
                            if (u.weights[a] == 0.) continue;
                            for (int b = 0; b < 4; ++b)
                                sum += (u.weights[a] * v.weights[b]) * (fitted->pole(u.first + a, v.first + b) - origin);
                        }
                        return distance(origin + sum, exact.o[k]);
                    };
                    double alongU = 0.0, alongV = 0.0, inside = 0.0;
                    for (int k = 0; k < 6; ++k) alongU = std::max(alongU, error(k));
                    for (int k = 6; k < 12; ++k) alongV = std::max(alongV, error(k));
                    for (int k = 12; k < 21; ++k) inside = std::max(inside, error(k));
                    if (inside <= tolerance && alongU <= tolerance && alongV <= tolerance) continue;
                    const int mask = (alongU > 0.5 * tolerance ? 1 : 0) | (alongV > 0.5 * tolerance ? 2 : 0);
                    split[c] = mask ? mask : 3;
                }
            }
        }, 1);
        if (remember) {
            saved.push_back({us, vs, std::move(samples)});
            savedCells += nu * nv;
        }
        std::set<std::size_t> splitU, splitV;
        for (std::size_t c = 0; c < split.size(); ++c) {
            if (split[c] & 1) splitU.insert(c / nv);
            if (split[c] & 2) splitV.insert(c % nv);
        }
        if (splitU.empty() && splitV.empty()) {
            // Solo le superfici molto fitte: sulle altre la Hermite resta (i
            // prolungamenti e le giunzioni di extendSheet sulle meta' dei loft
            // sono verificati su quella; con la C2 la giunzione quasi tangente
            // di OffsetLoftExtendedSeamsTrimBoth non si approssima piu').
            if (!dense) return nullptr;
            return fitted;
        }
        // L'errore di un'interpolazione globale non dipende solo dalla cella:
        // pochi giri in piu' della Hermite, poi si rinuncia (la Hermite resta).
        if (round >= 20 || us.size() + splitU.size() > 4097 || vs.size() + splitV.size() > 4097
            || (us.size() + splitU.size()) * (vs.size() + splitV.size()) > 400000)
            return nullptr;
        std::vector<double> nextU, nextV;
        for (std::size_t i = 0; i + 1 < us.size(); ++i) {
            nextU.push_back(us[i]);
            if (splitU.count(i)) nextU.push_back(0.5 * (us[i] + us[i + 1]));
        }
        nextU.push_back(us.back());
        for (std::size_t j = 0; j + 1 < vs.size(); ++j) {
            nextV.push_back(vs[j]);
            if (splitV.count(j)) nextV.push_back(0.5 * (vs[j] + vs[j + 1]));
        }
        nextV.push_back(vs.back());
        refineIndex(sourceU, splitU);
        refineIndex(sourceV, splitV);
        sameU = unchanged(us, uSegments, splitU);
        sameV = unchanged(vs, vSegments, splitV);
        us = std::move(nextU);
        vs = std::move(nextV);
    }
}

// Superficie a distanza di una B-spline: bicubica di Hermite a tratti sulla
// griglia dei nodi (infittita finche' lo scarto da O, nello stesso (u, v), e'
// sotto la tolleranza). In ogni nodo della griglia O, O_u, O_v e O_uv esatti
// dalla parte della cella: i poli sulle linee della griglia sono comuni alle
// celle vicine (le derivate lungo la linea sono le stesse), quelli interni
// sono della cella. Nodi interni tripli: C0 garantita, C1 dove O lo e'. Le
// celle si controllano in parallelo; si dividono solo nelle direzioni in cui
// sbagliano (lo scarto lungo i bordi della cella dice quale).
SurfacePtr offsetBSpline(const Surface &surface, double d, const Interval &uw, const Interval &vw, double tolerance, bool preserveEndSections, OffsetWork work,
                            std::vector<OffsetSamples> &saved) {
    requireContinuousNormals(static_cast<const BSplineSurface &>(surface), d, uw, vw, tolerance);
    const auto O = [&](double u, double v) { return offsetSample(surface, d, u, v); };
    std::vector<double> us = sortedBreaks(uw, offsetParameterBreaks(surface, uw, true, preserveEndSections), 1e-9 * uw.length());
    std::vector<double> vs = sortedBreaks(vw, offsetParameterBreaks(surface, vw, false, preserveEndSections), 1e-9 * vw.length());
    using Cell = std::array<std::array<Vec3, 4>, 4>;
    const auto cellPoles = [&](std::size_t i, std::size_t j) {
        Cell poles;
        const double u0 = us[i], u1 = us[i + 1], v0 = vs[j], v1 = vs[j + 1];
        const double hu = u1 - u0, hv = v1 - v0;
        for (int cu = 0; cu < 2; ++cu)
            for (int cv = 0; cv < 2; ++cv) {
                const double u = cu ? u1 : u0, v = cv ? v1 : v0;
                const int su = cu ? -1 : 1, sv = cv ? -1 : 1;
                const OffsetJet jet = offsetJet(surface, d, u, v, su, sv, 1e-9 * hu, 1e-9 * hv);
                const int a = cu ? 3 : 0, b = cv ? 3 : 0, a2 = cu ? 2 : 1, b2 = cv ? 2 : 1;
                poles[a][b] = jet.p;
                poles[a2][b] = jet.p + (su * hu / 3.0) * jet.pu;
                poles[a][b2] = jet.p + (sv * hv / 3.0) * jet.pv;
                poles[a2][b2] = jet.p + (su * hu / 3.0) * jet.pu + (sv * hv / 3.0) * jet.pv + (su * sv * hu * hv / 9.0) * jet.puv;
            }
        return poles;
    };
    const auto evaluateCell = [](const Cell &poles, double s, double t) {
        Vec3 rows[4];
        for (int a = 0; a < 4; ++a) rows[a] = bezier(poles[a][0], poles[a][1], poles[a][2], poles[a][3], t);
        return bezier(rows[0], rows[1], rows[2], rows[3], s);
    };
    const unsigned threads = threadCount(0);
    // Recupera i poli Hermite appena verificati con un massimo di 12 MiB.
    std::vector<Cell> checked;
    for (int round = 0;; ++round) {
        const std::size_t nu = us.size() - 1, nv = vs.size() - 1;
        // Le suddivisioni di Hermite possono divergere dalla C2.
        // Riusa solo S + d N su assi identici e ricontrolla tutti i poli.
        const auto *reuse = std::size_t(round) < saved.size() && saved[round].u == us && saved[round].v == vs
            ? &saved[round].cells : nullptr;

        checked.resize(nu * nv <= 32768 ? nu * nv : 0);
        // 1: dividere lungo u, 2: lungo v (per cella); eccezioni raccolte per indice.
        std::vector<int> split(nu * nv, 0);
        std::vector<std::string> failure(nu * nv);
        work.distribute(nu * nv, threads, [&](std::size_t c) {
            const std::size_t i = c / nv, j = c % nv;
            try {
                const Cell poles = cellPoles(i, j);
                if (!checked.empty()) checked[c] = poles;
                const auto error = [&](int k, double s, double t) {
                    const Vec3 exact = reuse ? (*reuse)[c].o[k] : O(us[i] + s * (us[i + 1] - us[i]), vs[j] + t * (vs[j + 1] - vs[j]));
                    return distance(evaluateCell(poles, s, t), exact);
                };
                double alongU = 0.0, alongV = 0.0, inside = 0.0;
                for (int a = 0; a < 3; ++a) {
                    const double q = (a + 1) * .25;
                    alongU = std::max({alongU, error(2 * a, q, 0.), error(2 * a + 1, q, 1.)});
                    alongV = std::max({alongV, error(6 + 2 * a, 0., q), error(7 + 2 * a, 1., q)});
                    for (int b = 0; b < 3; ++b) inside = std::max(inside, error(12 + 3 * a + b, q, (b + 1) * .25));
                }
                if (inside <= tolerance && alongU <= tolerance && alongV <= tolerance) return;
                int mask = (alongU > 0.5 * tolerance ? 1 : 0) | (alongV > 0.5 * tolerance ? 2 : 0);
                split[c] = mask ? mask : 3;
            } catch (const std::exception &e) {
                failure[c] = e.what();
            }
        });
        for (const std::string &message : failure)
            if (!message.empty()) throw std::domain_error(message);
        std::set<std::size_t> splitU, splitV;
        for (std::size_t c = 0; c < split.size(); ++c) {
            if (split[c] & 1) splitU.insert(c / nv);
            if (split[c] & 2) splitV.insert(c % nv);
        }
        if (splitU.empty() && splitV.empty()) break;
        if (round >= 16 || us.size() + splitU.size() > 4097 || vs.size() + splitV.size() > 4097
            || (us.size() + splitU.size()) * (vs.size() + splitV.size()) > 400000)
            throw std::domain_error("offset: superficie B-spline non approssimabile (spigoli vivi dentro la faccia, "
                                    "o distanza oltre il raggio di curvatura)");
        std::vector<double> nextU, nextV;
        for (std::size_t i = 0; i + 1 < us.size(); ++i) {
            nextU.push_back(us[i]);
            if (splitU.count(i)) nextU.push_back(0.5 * (us[i] + us[i + 1]));
        }
        nextU.push_back(us.back());
        for (std::size_t j = 0; j + 1 < vs.size(); ++j) {
            nextV.push_back(vs[j]);
            if (splitV.count(j)) nextV.push_back(0.5 * (vs[j] + vs[j + 1]));
        }
        nextV.push_back(vs.back());
        us = std::move(nextU);
        vs = std::move(nextV);
    }
    const std::size_t nu = us.size() - 1, nv = vs.size() - 1;
    const int uCount = int(3 * nu + 1), vCount = int(3 * nv + 1);
    std::vector<Vec3> poles(std::size_t(uCount) * std::size_t(vCount));
    work.distribute(nu * nv, threads, [&](std::size_t c) {
        const std::size_t i = c / nv, j = c % nv;
        const Cell cell = checked.empty() ? cellPoles(i, j) : checked[c];
        // Un solo proprietario per i poli sul confine: niente scritture
        // concorrenti e scelta deterministica della derivata al nodo.
        for (int a = 0; a < (i + 1 == nu ? 4 : 3); ++a)
            for (int b = 0; b < (j + 1 == nv ? 4 : 3); ++b) poles[(3 * i + std::size_t(a)) * std::size_t(vCount) + 3 * j + std::size_t(b)] = cell[a][b];
    });
    const auto knots = [](const std::vector<double> &lines) {
        std::vector<double> result(4, lines.front());
        for (std::size_t k = 1; k + 1 < lines.size(); ++k) result.insert(result.end(), 3, lines[k]);
        result.insert(result.end(), 4, lines.back());
        return result;
    };
    return std::make_shared<BSplineSurface>(3, 3, knots(us), knots(vs), uCount, vCount, std::move(poles));
}

// Exact offsets require a geometric construction at the caller. A finite set
// of callback values cannot establish that an arbitrary offset is analytic.
// The following bounds apply to the complete circle, not selected values
// of its parameter. Primitive frames are normalized on construction; the
// padding covers those normalizations and the dot/cross/norm evaluations.
double circleConstructionRoundoff(const Circle<3> &circle, const Vec3 &origin, double d) {
    return 128.0 * std::numeric_limits<double>::epsilon()
        * (1.0 + norm(circle.center()) + norm(origin) + circle.radius() + std::fabs(d));
}

double circleAxialError(const Circle<3> &circle, const Vec3 &axis) {
    return std::fabs(dot(axis, circle.xAxis())) + std::fabs(dot(axis, circle.yAxis()))
        + 128.0 * std::numeric_limits<double>::epsilon();
}

CurvePtr<3> exactExtrusionOffset(const ExtrusionSurface &surface, double d, double tolerance) {
    const Curve<3> *basis = surface.curve().get();
    while (basis->type() == CurveType::Trimmed)
        basis = static_cast<const TrimmedCurve<3> *>(basis)->basis().get();
    if (basis->type() == CurveType::Line) {
        const auto &line = static_cast<const Line<3> &>(*basis);
        const Vec3 normal = normalized(cross(line.direction(), surface.direction()));
        return transformCurve(surface.curve(), Transform3::translation(d * normal));
    }
    if (basis->type() == CurveType::Circle) {
        const auto &circle = static_cast<const Circle<3> &>(*basis);
        const Vec3 axis = cross(circle.xAxis(), circle.yAxis());
        const double padding = 128.0 * std::numeric_limits<double>::epsilon();
        const double axial = std::fabs(dot(axis, surface.direction())) - padding;
        const double transverse = circleAxialError(circle, surface.direction());
        // T(u) x D differs from its radial axial component by at most the
        // in-plane component of D. Normalization costs <=2e/(a-e).
        const double error = axial > transverse
            ? std::fabs(d) * (2.0 * transverse / (axial - transverse) + padding)
                + circleConstructionRoundoff(circle, circle.center(), d)
            : std::numeric_limits<double>::infinity();
        if (error <= 0.01 * tolerance) {
            const double radius = circle.radius() + (dot(axis, surface.direction()) > 0.0 ? d : -d);
            if (!(radius > linearResolution())) throw OffsetCurvatureError("offset: raggio della sezione non positivo", circle.radius());
            return std::make_shared<Circle<3>>(circle.center(), circle.xAxis(), circle.yAxis(), radius);
        }
    }
    return {};
}

// Una curva chiusa con un angolo nel punto di chiusura (spline chiusa non
// periodica) a distanza non si richiude: la superficie a distanza avrebbe un
// taglio nella faccia, che non ha cucitura.
void requireClosed(const Curve<3> &curve, const Interval &domain, const std::function<Vec3(double)> &f, double tolerance) {
    if (distance(curve.point(domain.lo), curve.point(domain.hi)) > linearResolution()) return;
    if (distance(f(domain.lo), f(domain.hi)) > 10.0 * tolerance)
        throw std::domain_error("offset: la curva chiusa della superficie ha un angolo nel punto di chiusura "
                                "(spigolo vivo dentro la faccia)");
}

void requireCertifiedOffsetCurve(const CurvePtr<3> &curve, const Interval &range,
                                 const detail::SurfaceCurveFitData &certificate, double tolerance) {
    if (!certificate.bound) return;
    const auto *spline = dynamic_cast<const BSplineCurve<3> *>(curve.get());
    if (!spline || spline->degree() != 3 || spline->isRational() || spline->poleCount() < 4
        || (spline->poleCount() - 1) % 3 != 0 || spline->domain().lo != range.lo || spline->domain().hi != range.hi)
        throw std::domain_error("offset: forma della curva certificata pubblicata non riconosciuta");
    const auto &poles = spline->poles();
    const auto &knots = spline->knots();
    for (int k = 0; k + 3 < spline->poleCount(); k += 3) {
        cancellationPoint();
        const Interval span{knots[k + 3], knots[k + 4]};
        const double error = certificate.bound(span, {poles[k], poles[k + 1], poles[k + 2], poles[k + 3]});
        if (!std::isfinite(error) || error < 0 || error > tolerance)
            throw std::domain_error("offset: curva pubblicata oltre il budget continuo originale");
    }
}
struct PlanePCurveContract {
    int face = -1, edge = -1;
    double budget = 0;
};
double requirePlanePCurve(const CurvePtr<2> &curve, const Interval &range,
                       const CurveFitErrorBound &bound, double budget) {
    cancellationPoint();
    const auto *spline=dynamic_cast<const BSplineCurve<2> *>(curve.get());
    if (!spline || spline->degree()!=3 || spline->isRational() || spline->poleCount()<4
        || (spline->poleCount()-1)%3!=0 || spline->domain().lo!=range.lo || spline->domain().hi!=range.hi
        || !std::isfinite(budget) || budget<0)
        throw std::domain_error("offset: SP-curve piana certificata non riconosciuta");
    const auto &p=spline->poles(); const auto &knots=spline->knots();
    if (knots.size()!=std::size_t(spline->poleCount()+4))
        throw std::domain_error("offset: nodi SP-curve piana non riconosciuti");
    for (int j=0;j<4;++j)
        if(knots[j]!=range.lo || knots[knots.size()-1-j]!=range.hi)
            throw std::domain_error("offset: estremi SP-curve piana non bloccati");
    double worst=0;
    for(int k=0;k+3<spline->poleCount();k+=3) {
        cancellationPoint();
        const Interval span{knots[k+3],knots[k+4]};
        if(!span.isFinite() || !(span.lo<span.hi) || knots[k+1]!=span.lo || knots[k+2]!=span.lo
            || knots[k+5]!=span.hi || knots[k+6]!=span.hi)
            throw std::domain_error("offset: campate SP-curve piana non Bezier");
        const double error=bound(span,{Vec3(p[k].x(),p[k].y(),0),Vec3(p[k+1].x(),p[k+1].y(),0),
                                       Vec3(p[k+2].x(),p[k+2].y(),0),Vec3(p[k+3].x(),p[k+3].y(),0)});
        if (!std::isfinite(error) || error<0 || error>budget)
            throw std::domain_error("offset: SP-curve piana oltre il budget continuo");
        worst=std::max(worst,error);
    }
    return worst;
}
void requireEmittedPlanePCurves(const detail::RawModel &model, const Body &body,
                                const detail::AssemblyMap &map, const std::vector<PlanePCurveContract> &contracts,
                                double tolerance) {
    std::map<std::pair<int,int>,std::vector<double>> groups;
    for(const auto &c:contracts) groups[{c.face,c.edge}].push_back(c.budget);
    std::vector<decltype(groups)::iterator> tasks;
    for (auto it = groups.begin(); it != groups.end(); ++it) tasks.push_back(it);
    std::vector<std::exception_ptr> errors(tasks.size());
    const unsigned threads = tasks.size() >= 4 ? std::min(threadCount(0), 8u) : 1u;
    parallelFor(tasks.size(), threads, [&](std::size_t i) {
        auto &[key, budgets] = *tasks[i];
        try {
            const auto [rf,re]=key;
            if(rf<0 || re<0 || std::size_t(rf)>=map.faces.size() || std::size_t(re)>=map.edges.size()
                || !map.faces[rf].valid() || !map.edges[re].valid())
                throw std::domain_error("offset: provenienza SP-curve piana persa nell'assemblaggio");
            const auto &face=body.face(map.faces[rf]); const auto &edge=body.edge(map.edges[re]);
            if (edge.range.lo!=model.edges[re].range.lo || edge.range.hi!=model.edges[re].range.hi)
                throw std::domain_error("offset: parametro SP-curve piana modificato nell'assemblaggio");
            const auto data=detail::planePCurveErrorBound(edge.curve,face.surface,edge.range);
            if(!data.projection || !data.residual)
                throw std::domain_error("offset: famiglia SP-curve piana persa nell'assemblaggio");
            std::vector<double> actualBudgets;
            for(LoopId loop:face.loops) for(FinId id:body.loopFins(loop)) {
                const auto &fin=body.fin(id); if(fin.edge!=map.edges[re])continue;
                requirePlanePCurve(fin.pcurve,edge.range,data.projection,0.1*tolerance);
                requirePlanePCurve(fin.pcurve,edge.range,data.residual,fin.pcurveTolerance);
                actualBudgets.push_back(fin.pcurveTolerance);
            }
            std::sort(budgets.begin(),budgets.end()); std::sort(actualBudgets.begin(),actualBudgets.end());
            if(actualBudgets!=budgets)
                throw std::domain_error("offset: fin o budget SP-curve piane modificati nell'assemblaggio");
        } catch (const OperationCancelled &) { throw; }
        catch (...) { errors[i] = std::current_exception(); }
    });
    for (const auto &error : errors)
        if (error) std::rethrow_exception(error);
}
CurvePtr<3> offsetCurve(const CurvePtr<3> &curve, const Interval &range, const std::function<Vec3(double)> &f,
                        std::vector<double> breaks, double tolerance, const detail::SurfaceCurveFitData &certificate = {}) {
    const std::vector<double> own = curve->breakpoints(range);
    breaks.insert(breaks.end(), own.begin(), own.end());
    if (!certificate.bound) return fitCurve(f, range, breaks, tolerance);
    breaks.insert(breaks.end(), certificate.breaks.begin(), certificate.breaks.end());
    const auto fitted = fitCurveCertified(f, range, breaks, tolerance, certificate.bound);
    requireCertifiedOffsetCurve(fitted, range, certificate, tolerance);
    return fitted;
}

// Su un arco piccolo lontano dall'origine, proiettare i punti amplifica
// il rumore angolare come 1/r. Per una sezione assiale costante ricavare
// fase e verso dagli assi del cerchio. I coefficienti di 1, cos(t) e
// sin(t) limitano lo scarto su tutto l'arco, anche oltre la cucitura.
CurvePtr<2> coneSectionUV(const ConicalSurface &cone,const Circle<3> &arc,double tolerance) {
    const auto &frame=cone.frame();
    const double v=dot(arc.center()-frame.origin(),frame.zDir())/std::cos(cone.semiAngle());
    const double r=cone.referenceRadius()+v*std::sin(cone.semiAngle());
    if (!(r>tolerance)) return {};
    const double u=std::atan2(dot(arc.xAxis(),frame.yDir()),dot(arc.xAxis(),frame.xDir()));
    const double sign=dot(cross(arc.xAxis(),arc.yAxis()),frame.zDir())>0. ? 1. : -1.;
    const auto x=std::cos(u)*frame.xDir()+std::sin(u)*frame.yDir();
    const auto y=sign*cross(frame.zDir(),x);
    const auto center=frame.origin()+v*std::cos(cone.semiAngle())*frame.zDir();
    const double bound=distance(arc.center(),center)+norm(r*x-arc.radius()*arc.xAxis())+
                       norm(r*y-arc.radius()*arc.yAxis());
    if (!(bound<=tolerance)) return {};
    return std::make_shared<Line<2>>(Vec2(u,v),Vec2(sign,0.));
}

// Sezione circolare analitica dei supporti sostitutivi. Conserva il parametro
// angolare della sorgente: la ricostruzione numerica della cucitura non deve
// trasformare un cerchio in una spline che accumula errore a ogni sformo.
CurvePtr<3> replacementSectionCircle(const CurvePtr<3> &source, const Surface &a, const Surface &b) {
    const Curve<3> *basis = source.get();
    while (basis->type() == CurveType::Trimmed) basis = static_cast<const TrimmedCurve<3> *>(basis)->basis().get();
    if (basis->type() != CurveType::Circle) return {};
    const Surface *plane = &a, *round = &b;
    if (plane->type() != SurfaceType::Plane) std::swap(plane, round);
    if (plane->type() != SurfaceType::Plane || (round->type() != SurfaceType::Cone && round->type() != SurfaceType::Cylinder)) return {};
    const auto &circle = static_cast<const Circle<3> &>(*basis);
    const auto &cap = static_cast<const Plane &>(*plane).frame();
    const auto &axis = round->type() == SurfaceType::Cone ? static_cast<const ConicalSurface &>(*round).frame()
                                                         : static_cast<const CylindricalSurface &>(*round).frame();
    if (norm(cross(cap.zDir(), axis.zDir())) > angularResolution()
        || norm(cross(cross(circle.xAxis(), circle.yAxis()), axis.zDir())) > angularResolution()) return {};
    const double height = dot(cap.origin() - axis.origin(), cap.zDir()) / dot(axis.zDir(), cap.zDir());
    const double radius = round->type() == SurfaceType::Cone
        ? static_cast<const ConicalSurface &>(*round).referenceRadius() + height * std::tan(static_cast<const ConicalSurface &>(*round).semiAngle())
        : static_cast<const CylindricalSurface &>(*round).radius();
    if (!(radius > linearResolution())) return {};
    return std::make_shared<Circle<3>>(axis.origin() + height * axis.zDir(), circle.xAxis(), circle.yAxis(), radius);
}

// Rifilo di un raccordo cilindrico riposizionato. Una generatrice di
// tangenza non si determina con un solve di rango pieno. Per le sezioni
// trasversali si conserva il ramo breve delimitato dai contatti.
static CurvePtr<3> roundTrim(const CylindricalSurface &cylinder, const Surface &other,
                            const Vec3 &from, const Vec3 &to, double tolerance, Interval &range, const Vec3 *startTangent=nullptr) {
    const Vec3 center = cylinder.frame().origin(), u = cylinder.frame().zDir();
    const double r = cylinder.radius();
    if (distance(from, to) <= tolerance) return {};
    const auto section = [&](Vec3 origin, Vec3 x, Vec3 y, double ratio) -> CurvePtr<3> {
        const auto phase = [&](Vec3 v) { return std::atan2(dot(v,y), ratio*dot(v,x)); };
        const double a = phase(from-origin);
        double sweep = std::remainder(phase(to-origin)-a, kTwoPi);
        if (std::abs(sweep) <= angularResolution()) return {};
        if (startTangent) {
            // La sponda orientata distingue i due rami anche a mezzo giro.
            const Vec3 tangent = std::cos(a)*y - (std::sin(a)/ratio)*x;
            if (dot(tangent,*startTangent)*sweep<0.) sweep-=std::copysign(kTwoPi,sweep);
        } else if (std::abs(sweep) >= kPi-angularResolution()) return {};
        const double sign = sweep > 0. ? 1. : -1.;
        CurvePtr<3> curve;
        if (ratio == 1.) curve = std::make_shared<Circle<3>>(origin,x,sign*y,r);
        else curve = std::make_shared<Ellipse<3>>(origin,x,sign*y,r/ratio,r);
        const Interval arc{sign*a, sign*a + std::abs(sweep)};
        if (distance(curve->point(arc.lo),from)>tolerance || distance(curve->point(arc.hi),to)>tolerance)
            return {};
        range = arc;
        return curve;
    };
    if (other.type() == SurfaceType::Plane) {
        const auto &p = static_cast<const Plane &>(other).frame();
        const Vec3 n = p.zDir();
        const double cosine = dot(n,u);
        if (std::abs(cosine) <= angularResolution()) {
            const double h = dot(p.origin()-center,n);
            if (std::abs(std::abs(h)-r)>tolerance) return {};
            const Vec3 base = center + h*n;
            if (norm(cross(from-base,u))>tolerance || norm(cross(to-base,u))>tolerance) return {};
            range = {0.,distance(from,to)};
            return std::make_shared<Line<3>>(from,to-from);
        }
        const Vec3 origin = center + u*(dot(p.origin()-center,n)/cosine);
        const Vec3 transverse = cross(n,u);
        if (norm(transverse) <= angularResolution())
            return section(origin,cylinder.frame().xDir(),cylinder.frame().yDir(),1.);
        const Vec3 y = normalized(transverse);
        return section(origin,cross(y,n),y,std::abs(cosine));
    }
    if (other.type() != SurfaceType::Cylinder) return {};
    const auto &second = static_cast<const CylindricalSurface &>(other);
    if (second.radius() != r) return {};
    const Vec3 v = second.frame().zDir(), n = cross(u,v);
    if (norm(n) <= angularResolution()) return {};
    // Cilindri incidenti di pari raggio: i due piani bisettori danno
    // due ellissi. Entrambi gli estremi devono appartenere allo stesso ramo.
    const Vec3 delta = second.frame().origin()-center;
    const Vec3 origin = center + u*(dot(cross(delta,v),n)/squaredNorm(n));
    if (norm(cross(origin-second.frame().origin(),v))>tolerance) return {};
    for (double sign : {-1.,1.}) {
        const Vec3 x = normalized(u+sign*v);
        if (auto arc = section(origin,x,normalized(n),norm(cross(u,x)))) return arc;
    }
    return {};
}

// Parametro appena fuori dal dominio di una direzione periodica (le SP-curve
// arrivano a -1e-17): riportato sul bordo. Altrimenti la superficie lo porta
// dall'altra parte del periodo, e dove la superficie chiusa ha un angolo (la
// chiusura di una spline chiusa non periodica) la normale sarebbe quella del
// lato sbagliato.
double clampPeriodic(double t, const Interval &domain, bool periodic) {
    if (!periodic || !domain.isFinite()) return t;
    const double slack = 1e-9 * domain.length();
    if (t < domain.lo && t > domain.lo - slack) return domain.lo;
    if (t > domain.hi && t < domain.hi + slack) return domain.hi;
    return t;
}

Vec3 faceNormal(const Body &body, FaceId f, const Vec2 &uv) {
    const Face &face = body.face(f);
    const Surface &surface = *face.surface;
    const double u = clampPeriodic(uv[0], surface.uDomain(), surface.isUPeriodic());
    const double v = clampPeriodic(uv[1], surface.vDomain(), surface.isVPeriodic());
    Vec3 n;
    try {
        n = surface.normal(u, v);
    } catch (const std::domain_error &) {
        n = normalAt(surface, u, v);
    }
    return face.sense ? n : -n;
}

// Valutazione esatta S+dN per l'intersezione: due approssimazioni B-spline
// indipendenti possono spostare molto l'intersezione vicino alla tangenza.
void seamJet(const Surface &surface, double d, double u, double v, Vec3 *out) {
    if (d == 0.0) {
        surface.evaluate(u, v, 1, out);
        return;
    }
    Vec3 s[9];
    surface.evaluate(u, v, 2, s);
    const Vec3 su = s[Surface::derivativeIndex(1, 0, 2)], sv = s[Surface::derivativeIndex(0, 1, 2)];
    const Vec3 suu = s[Surface::derivativeIndex(2, 0, 2)], suv = s[Surface::derivativeIndex(1, 1, 2)], svv = s[Surface::derivativeIndex(0, 2, 2)];
    const Vec3 crossProduct = cross(su, sv);
    const double length = norm(crossProduct);
    if (surface.type()==SurfaceType::Cone && !(length>0.))
        throw std::domain_error("offset: la giunzione raggiunge l'apice del raccordo conico");
    const Vec3 n = normalized(crossProduct);
    const Vec3 nu = cross(suu, sv) + cross(su, suv), nv = cross(suv, sv) + cross(su, svv);
    out[0] = s[0] + d * n;
    out[Surface::derivativeIndex(1, 0, 1)] = su + d * (nu - dot(n, nu) * n) / length;
    out[Surface::derivativeIndex(0, 1, 1)] = sv + d * (nv - dot(n, nv) * n) / length;
    out[3] = Vec3();
}

// Proiezione locale sul prolungamento della superficie: conserva il ramo UV
// della faccia originale invece di saltare su un'altra parte del loft.
Vec2 projectLocal(const Surface &surface, const Vec3 &point, Vec2 uv, double offset = 0.0, Vec3 *accepted = nullptr) {
    // Gauss-Newton con ricerca lineare: su una superficie a distanza molto
    // curva (offset verso l'interno vicino al raggio di curvatura) il passo
    // pieno usciva dal ramo e divergeva (u ~ 1e16).
    // Conserva il jet corrente anche se la ricerca lineare rifiuta
    // tutti i tentativi. I solutori di giunzione lo usano subito.
    Vec3 local[4], candidate[4];
    Vec3 *jet = accepted ? accepted : local;
    seamJet(surface, offset, uv.x(), uv.y(), jet);
    double current = norm(point - jet[0]);
    for (int iteration = 0; iteration < 60; ++iteration) {
        const Vec3 a = jet[Surface::derivativeIndex(1, 0, 1)], b = jet[Surface::derivativeIndex(0, 1, 1)];
        const Vec3 r = point - jet[0];
        const double aa = dot(a, a), ab = dot(a, b), bb = dot(b, b), det = aa * bb - ab * ab;
        if (!(det > 1e-24 * aa * bb)) throw std::domain_error("offset: cucitura su una superficie singolare");
        const Vec2 step((bb * dot(a, r) - ab * dot(b, r)) / det, (aa * dot(b, r) - ab * dot(a, r)) / det);
        // UV magnitude is not a physical error budget. In particular a
        // translated/scaled parametrization can need steps much smaller than
        // 1e-12*|uv| for the downstream pcurve fit. Continue while the existing
        // 3D distance line search improves; only an exactly zero step is done.
        if (step.x() == 0.0 && step.y() == 0.0) break;
        // Il jet del tentativo accettato alimenta anche il passo successivo.
        // Se l'incremento arrotonda a zero, neppure i dimezzamenti spostano UV.
        double factor = 1.0;
        Vec2 next = uv + step;
        double trial = std::numeric_limits<double>::infinity();
        for (;;) {
            if (next.x() == uv.x() && next.y() == uv.y()) return uv;
            if (isFinite(next) || factor < 1.0) {
                // Nei dimezzamenti scartati basta il punto dell'offset.
                // Per una B-spline usa lo stesso prefisso del jet di ordine
                // due. Per ogni passo accettato calcola comunque il jet intero.
                const bool preview = factor < 1. && offset != 0. && surface.type() == SurfaceType::BSpline;
                if (preview) {
                    Vec3 first[4];
                    surface.evaluate(next.x(), next.y(), 1, first);
                    const Vec3 on = first[0] + offset * normalized(cross(first[2], first[1]));
                    trial = norm(point - on);
                }
                if (!preview || trial < current) {
                    seamJet(surface, offset, next.x(), next.y(), candidate);
                    trial = norm(point - candidate[0]);
                }
            }
            if (trial < current || factor <= 1e-6) break;
            factor *= 0.5;
            next = uv + factor * step;
        }
        // Nessun miglioramento: il punto e' gia' il piu' vicino (residuo normale).
        if (!(trial < current)) break;
        std::copy_n(candidate, 3, jet);
        uv = next;
        current = trial;
        if (!isFinite(uv)) throw std::domain_error("offset: estensione della cucitura divergente");
    }
    return uv;
}

struct SeamSurface { SurfacePtr surface; Vec2 uv; double offset = 0.0; };

// Giunzione a mitra sul lato dei fianchi: due piani e due raccordi
// producono quattro vincoli, a coppie tangenti. Il vertice esiste solo
// se le due generatrici di contatto si incontrano.
static std::optional<Vec3> roundJunction(const std::vector<SeamSurface> &entries, double tolerance) {
    if (entries.size() != 4) return {};
    std::array<std::pair<Vec3,Vec3>, 2> lines;
    const Surface *previous = nullptr;
    std::size_t count = 0;
    for (const auto &at : entries) {
        if (at.offset != 0.) return {};
        if (at.surface->type() == SurfaceType::Plane) continue;
        if (at.surface->type() != SurfaceType::Cylinder) return {};
        const auto &c = static_cast<const CylindricalSurface &>(*at.surface);
        const Vec3 axis = c.frame().zDir(), center = c.frame().origin();
        const auto before = count;
        for (const auto &other : entries) {
            if (other.surface->type() != SurfaceType::Plane) continue;
            const auto &p = static_cast<const Plane &>(*other.surface).frame();
            const Vec3 n = p.zDir();
            const double h = dot(p.origin()-center,n);
            if (std::abs(dot(n,axis)) > angularResolution() || std::abs(std::abs(h)-c.radius()) > tolerance) continue;
            if (count == lines.size() || previous == other.surface.get()) return {};
            previous = other.surface.get();
            lines[count++] = {center+h*n, axis};
        }
        if (count != before+1) return {};
    }
    if (count != lines.size()) return {};
    const auto &[a,u] = lines[0];
    const auto &[b,v] = lines[1];
    const Vec3 n = cross(u,v);
    if (norm(n) <= kSeamAngularStabilization) return {};
    const Vec3 point = a + u*(dot(cross(b-a,v),n)/squaredNorm(n));
    if (norm(cross(point-b,v))>tolerance) return {};
    return point;
}

// Se un piano è tangente al cono su un'intera generatrice, l'intersezione
// è doppia. Un fit punto per punto perde la longitudine di contatto vicino
// al polo. Verificare anche la quota del piano e il ramo dei due estremi.
bool tangentGenerator(const ConicalSurface &cone, const Plane &plane, const Vec3 &from, const Vec3 &to,
                      double tolerance) {
    const auto &axis = cone.frame().zDir(), &n = plane.frame().zDir();
    const double s = std::sin(cone.semiAngle()), c = std::cos(cone.semiAngle());
    const double nz = dot(n, axis);
    if (std::abs(std::abs(nz) - std::abs(s)) > angularResolution() || c <= angularResolution()) return false;
    const Vec3 transverse = n - nz * axis;
    if (norm(transverse) <= angularResolution()) return false;
    const Vec3 radial = normalized(transverse);
    for (double sign : {1., -1.}) {
        const Vec3 direction = c * axis + (sign * s) * radial;
        if (std::abs(dot(direction,n)) > angularResolution()) continue;
        const Vec3 base = cone.frame().origin() + (sign * cone.referenceRadius()) * radial;
        if (std::abs(dot(base - plane.frame().origin(),n)) > .001 * tolerance) continue;
        const auto onRail = [&](const Vec3 &p) {
            const double v = dot(p - base, direction);
            return cone.referenceRadius() + v * s > linearResolution() &&
                   distance(p, base + v * direction) <= .001 * tolerance;
        };
        if (onRail(from) && onRail(to)) return true;
    }
    return false;
}

// Un piano tangente e un cilindro o cono hanno una generatrice comune.
// Due normali coincidenti rendono singolare il sistema di Newton. Intersecare
// direttamente la generatrice con il terzo piano, nel riferimento del supporto.
std::optional<Vec3> tangentVertex(const std::vector<SeamSurface> &entries, const Vec3 &seed,
                                  double tolerance, double reach) {
    if (entries.size() != 3) return {};
    // Due raccordi tangenti allo stesso piano. Le tre normali sono
    // parallele nel vertice: il punto è l'intersezione delle due
    // generatrici di contatto, non una proiezione iterativa del seme.
    for (int i=0;i<3;++i) {
        const auto &p=entries[i], &a=entries[(i+1)%3], &b=entries[(i+2)%3];
        if (p.surface->type()!=SurfaceType::Plane || a.surface->type()!=SurfaceType::Cylinder ||
            b.surface->type()!=SurfaceType::Cylinder) continue;
        const auto &plane=static_cast<const Plane &>(*p.surface).frame();
        const auto n=plane.zDir();
        const auto contact=[&](const SeamSurface &at,Vec3 &base,Vec3 &axis) {
            const auto &c=static_cast<const CylindricalSurface &>(*at.surface);
            axis=c.frame().zDir();
            if (std::abs(dot(axis,n))>angularResolution()) return false;
            const auto center=c.frame().origin();
            const double h=dot(plane.origin()-center,n)+p.offset;
            const double radius=c.radius()+at.offset;
            const double roundoff=16*kMachineEpsilon*(norm(center)+norm(plane.origin())+c.radius());
            if (radius<=linearResolution() || std::abs(std::abs(h)-radius)>std::min(tolerance,roundoff)) return false;
            base=center+h*n;
            return true;
        };
        Vec3 u,v,x,y;
        if (!contact(a,u,x) || !contact(b,v,y)) return {};
        const double det=dot(cross(x,y),n);
        if (std::abs(det)<kSeamAngularStabilization) return {};
        const auto point=u+x*(dot(cross(v-u,y),n)/det);
        if (distance(point,seed)<=reach && norm(cross(point-v,y))<=tolerance &&
            std::abs(dot(point-plane.origin(),n)-p.offset)<=tolerance) return point;
        return {};
    }
    for (int i = 0; i < 3; ++i) {
        const auto &at = entries[i];
        const auto type = at.surface->type();
        if (type != SurfaceType::Cylinder && type != SurfaceType::Cone) continue;
        const auto &p = entries[(i+1)%3], &q = entries[(i+2)%3];
        if (p.surface->type() != SurfaceType::Plane || q.surface->type() != SurfaceType::Plane) return {};
        const bool cone = type == SurfaceType::Cone;
        const auto &frame = cone ? static_cast<const ConicalSurface &>(*at.surface).frame()
                                 : static_cast<const CylindricalSurface &>(*at.surface).frame();
        const Vec3 axis = frame.zDir();
        const double a = cone ? static_cast<const ConicalSurface &>(*at.surface).semiAngle() : 0.;
        const double r = cone ? static_cast<const ConicalSurface &>(*at.surface).referenceRadius()
                              : static_cast<const CylindricalSurface &>(*at.surface).radius();
        const double c = std::cos(a), s = std::sin(a);
        const Vec3 centre = frame.origin() - (at.offset*s)*axis;
        const double radius = r + at.offset*c;
        const Vec3 near = std::cos(at.uv.x())*frame.xDir() + std::sin(at.uv.x())*frame.yDir();
        for (const auto *tangent : {&p,&q}) {
            const auto &cap = tangent == &p ? q : p;
            const auto &tf = static_cast<const Plane &>(*tangent->surface).frame();
            const auto &cf = static_cast<const Plane &>(*cap.surface).frame();
            const Vec3 n = tf.zDir();
            if (std::abs(std::abs(dot(n,axis))-std::abs(s)) > angularResolution()) continue;
            const Vec3 radial = normalized(n-dot(n,axis)*axis)*(dot(n,near)<0. ? -1. : 1.);
            const Vec3 generator = c*axis + s*radial;
            const double denom = dot(generator,cf.zDir());
            if (std::abs(dot(generator,n)) > angularResolution() || std::abs(denom) < kSeamAngularStabilization)
                continue;
            const Vec3 base = centre + radius*radial;
            const double v = (dot(cf.origin()-base,cf.zDir())+cap.offset)/denom;
            const Vec3 point = base + v*generator;
            if (radius+v*s <= linearResolution() || distance(point,seed)>reach) continue;
            if (std::abs(dot(point-tf.origin(),n)-tangent->offset) <= .001*tolerance &&
                std::abs(dot(point-cf.origin(),cf.zDir())-cap.offset) <= .001*tolerance)
                return point;
        }
    }
    return {};
}

// Una giunzione quasi tangente non determina una posizione tangenziale
// precisa: il richiamo fisso al seme conserva il ramo lungo tutto l'edge.
// Le connessioni con budget maggiore della cucitura conservano il peso originale;
// per un bordo preciso con piccolo diedro reale il chiamante lo riduce.
// Il budget geometrico resta distinto e viene verificato sotto.
Vec3 tolerantSeamPoint(Vec3 point, std::vector<SeamSurface> surfaces, double tolerance, double reach,
                       double regularization = kSeamAngularStabilization*kSeamAngularStabilization,
                       bool refineTransverse = false) {
    const Vec3 start = point;
    Vec3 best = point;
    refineTransverse = refineTransverse && std::any_of(surfaces.begin(), surfaces.end(), [](const SeamSurface &at) {
        return at.surface->type() == SurfaceType::BSpline;
    });
    bool refine = false;
    double bestResidual = std::numeric_limits<double>::infinity();
    for (int iteration = 0; iteration < 40; ++iteration) {
        double system[3][4]{};
        double worst = 0.0;
        Vec3 normals[3];
        int count=0;
        for (auto &entry : surfaces) {
            Vec3 jet[4];
            entry.uv = projectLocal(*entry.surface, point, entry.uv, entry.offset, jet);
            const Vec3 n = normalized(cross(jet[Surface::derivativeIndex(1, 0, 1)],
                                             jet[Surface::derivativeIndex(0, 1, 1)]));
            if (count<3) normals[count++]=n;
            const double residual = dot(n, jet[0] - point);
            worst = std::max(worst, distance(jet[0], point));
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 3; ++j) system[i][j] += n[i] * n[j];
                system[i][3] += n[i] * residual;
            }
        }
        // Per due appoggi trasversali o un vertice di rango pieno,
        // il richiamo al seme può fermare la correzione prima della
        // convergenza. Dopo lo stallo smorzare il passo, mantenendo
        // lo stesso ramo UV, il raggio di ricerca e il residuo in 3D.
        const bool transverse=refineTransverse && (surfaces.size()==2 ?
            norm(cross(normals[0],normals[1]))>kSeamAngularStabilization :
            surfaces.size()==3 && std::abs(dot(normals[2],cross(normals[0],normals[1])))>kSeamAngularStabilization);
        if (refine && !transverse) break;
        if (worst < bestResidual) {
            bestResidual = worst;
            best = point;
        }
        for (int i = 0; i < 3; ++i) {
            system[i][i] += regularization;
            if (!refine) system[i][3] -= regularization * (point-start)[i];
        }
        // Sistema 3x3 definito positivo; pivot per evitare di dipendere
        // dall'orientamento del modello rispetto agli assi globali.
        for (int i = 0; i < 3; ++i) {
            int pivot = i;
            for (int k = i + 1; k < 3; ++k)
                if (std::fabs(system[k][i]) > std::fabs(system[pivot][i])) pivot = k;
            for (int j = i; j < 4; ++j) std::swap(system[i][j], system[pivot][j]);
            const double diagonal = system[i][i];
            for (int j = i; j < 4; ++j) system[i][j] /= diagonal;
            for (int k = 0; k < 3; ++k) {
                if (k == i) continue;
                const double factor = system[k][i];
                for (int j = i; j < 4; ++j) system[k][j] -= factor * system[i][j];
            }
        }
        const Vec3 correction(system[0][3], system[1][3], system[2][3]);
        if (norm(correction) < 1e-10) {
            // Applicare il secondo passo a tutto il tratto trasversale.
            // Una soglia sul residuo lo attiverebbe solo a tratti e
            // introdurrebbe un salto nella curva di intersezione.
            if (transverse && !refine) {
                refine=true;
                continue;
            }
            if (worst <= tolerance) return point;
            break;
        }
        point += correction;
        if (!isFinite(point) || distance(point, start) > reach) break;
    }
    // Le proiezioni possono oscillare nell'ultimo bit: il residuo 3D
    // verificato certifica la cucitura anche senza un passo <1e-10 mm.
    if (bestResidual <= tolerance) return best;
    throw std::domain_error("offset cucito: intersezione delle superfici tolleranti non convergente");
}

// Intersezione locale di due superfici (bordo) o delle facce incidenti a un
// vertice. Gram-Schmidt risolve le correzioni normali anche con facce tangenti.
Vec3 seamPoint(Vec3 point, std::vector<SeamSurface> surfaces, double tolerance, double reach) {
    const Vec3 start = point;
    for (int iteration = 0; iteration < 40; ++iteration) {
        Vec3 basis[3], correction;
        int rank = 0;
        double worst = 0.0;
        for (auto &entry : surfaces) {
            Vec3 jet[4];
            entry.uv = projectLocal(*entry.surface, point, entry.uv, entry.offset, jet);
            const Vec3 on = jet[0];
            const Vec3 n = normalized(cross(jet[Surface::derivativeIndex(1, 0, 1)], jet[Surface::derivativeIndex(0, 1, 1)]));
            const double residual = dot(n, on - point);
            worst = std::max(worst, std::fabs(residual));
            Vec3 independent = n;
            for (int k = 0; k < rank; ++k) independent -= dot(independent, basis[k]) * basis[k];
            const double magnitude = norm(independent);
            if (magnitude > 1e-6 && rank < 3) {
                basis[rank++] = independent / magnitude;
                correction += ((residual - dot(n, correction)) / magnitude) * basis[rank - 1];
            }
        }
        if (worst <= 0.001 * tolerance || (norm(correction) <= 0.001 * tolerance && worst <= tolerance)) return point;
        point += correction;
        if (!isFinite(point) || distance(point, start) > reach) break;
    }
    throw std::domain_error("offset: impossibile rifilare e cucire le facce adiacenti; ridurre la distanza o disattivare Mantieni la cucitura");
}

// Nei loft una faccia puo' attraversare nodi con normali discontinue.
// Esponiamo le pezze regolari come facce prima dell'offset, mantenendo la
// geometria originale. Solo facce che coprono il rettangolo UV completo:
// non si devono perdere fori o bordi di trim di una faccia generica.
bool fullSplineRectangle(const Body &body, FaceId id) {
    const Face &face = body.face(id);
    if (face.loops.size() != 1) return false;
    const Interval u = face.surface->uDomain(), v = face.surface->vDomain();
    const double eu = 1e-7 * u.length(), ev = 1e-7 * v.length();
    bool corners[4] = {};
    for (FinId fid : body.loopFins(face.loops.front())) {
        const Fin &fin = body.fin(fid);
        if (!fin.pcurve) return false;
        const Edge &edge = body.edge(fin.edge);
        for (int k = 0; k <= 16; ++k) {
            const Vec2 uv = fin.pcurve->point(edge.range.lo + edge.range.length() * k / 16.0);
            const bool left = std::fabs(uv.x() - u.lo) < eu, right = std::fabs(uv.x() - u.hi) < eu;
            const bool bottom = std::fabs(uv.y() - v.lo) < ev, top = std::fabs(uv.y() - v.hi) < ev;
            if (uv.x() < u.lo-eu || uv.x() > u.hi+eu || uv.y() < v.lo-ev || uv.y() > v.hi+ev
                || !(left || right || bottom || top)) return false;
            if (left && bottom) corners[0] = true;
            if (right && bottom) corners[1] = true;
            if (right && top) corners[2] = true;
            if (left && top) corners[3] = true;
        }
    }
    return corners[0] && corners[1] && corners[2] && corners[3];
}

// Le liste di facce di buildSheet/assembleBody conservano l'ordine di
// costruzione. La mappa e' registrata in quel momento, senza confrontare
// superfici o punti; sewSheets concatena le facce e ne ricuce solo i bordi.
BodyHistory offsetFaceHistory(const Body &source, const Body &result, const std::vector<FaceId> &sources,
                              HistoryRelation relation = HistoryRelation::Modified) {
    const auto built = result.faces();
    if (built.size() != sources.size()) throw std::logic_error("offset: mappa delle facce incoerente");
    BodyHistory history = makeHistory({&source}, result);
    for (std::size_t i = 0; i < built.size(); ++i)
        history.declareOrigins(EntityKind::Face, built[i].index, {{0, EntityKind::Face, sources[i].index, relation}});
    return history;
}

std::vector<std::pair<Interval, SurfacePtr>> splitAtC0Knots(const BSplineSurface &s, bool fixedU, std::vector<double> cuts);

bool splitOffsetFaces(const Body &body, const std::vector<FaceId> &faces, double d, double tolerance, Body &split, BodyHistory &history) {
    std::map<int, std::vector<std::pair<bool, double>>> divided;
    for (FaceId f : faces) {
        const auto &surface = body.face(f).surface;
        if (surface->type() != SurfaceType::BSpline || !fullSplineRectangle(body, f)) continue;
        auto creases = creasedKnotLines(static_cast<const BSplineSurface &>(*surface), d,
                                       surface->uDomain(), surface->vDomain(), tolerance);
        if (!creases.empty()) divided.emplace(f.index, std::move(creases));
    }
    if (divided.empty()) return false;
    std::vector<Body> sheets;
    std::vector<FaceId> sources;
    std::vector<FaceId> unchanged;
    std::set<int> seen;
    for (FaceId f : faces) {
        if (!seen.insert(f.index).second) continue;
        if (!divided.count(f.index)) { unchanged.push_back(f); continue; }
        // Un nodo liscio non e' un bordo topologico. Separare tutte le
        // pezze Bezier creava strisce anche piu' strette della tolleranza
        // di cucitura, con vertici collassati e cuciture spurie sui piani.
        // Il taglio ai soli nodi C0 con salto di normale conserva esattamente
        // poli, pesi e parametro delle regioni ancora lisce.
        std::vector<SurfacePtr> patches{body.face(f).surface};
        for (bool fixedU : {true, false}) {
            std::vector<double> cuts;
            for (const auto &crease : divided.at(f.index))
                if (crease.first == fixedU) cuts.push_back(crease.second);
            if (cuts.empty()) continue;
            std::vector<SurfacePtr> next;
            for (const auto &patch : patches) {
                auto pieces = splitAtC0Knots(static_cast<const BSplineSurface &>(*patch), fixedU, cuts);
                if (pieces.empty()) throw std::domain_error("offset: piega interna senza nodo C0 separabile");
                for (auto &piece : pieces) next.push_back(std::move(piece.second));
            }
            patches = std::move(next);
        }
        for (const auto &patch : patches) {
            const Interval u = patch->uDomain(), v = patch->vDomain();
            std::vector<Vec3> points;
            for (Vec2 uv : {Vec2(u.lo,v.lo), Vec2(u.hi,v.lo), Vec2(u.hi,v.hi), Vec2(u.lo,v.hi)})
                points.push_back(patch->point(uv.x(),uv.y()));
            const std::vector<Body::BuildEdge> edges{{0,1,patch->vIso(v.lo),u,0}, {1,2,patch->uIso(u.hi),v,0},
                {3,2,patch->vIso(v.hi),u,0}, {0,3,patch->uIso(u.lo),v,0}};
            Body::BuildFace face;
            face.surface = patch;
            face.sense = body.face(f).sense;
            face.loops = {{{0,true,std::make_shared<Line<2>>(Vec2(0,v.lo),Vec2(1,0)),0},
                {1,true,std::make_shared<Line<2>>(Vec2(u.hi,0),Vec2(0,1)),0},
                {2,false,std::make_shared<Line<2>>(Vec2(0,v.hi),Vec2(1,0)),0},
                {3,false,std::make_shared<Line<2>>(Vec2(u.lo,0),Vec2(0,1)),0}}};
            if (!face.sense) {
                std::reverse(face.loops.front().begin(), face.loops.front().end());
                for (auto &fin : face.loops.front()) fin.sense = !fin.sense;
            }
            sheets.push_back(Body::buildSheet(points, edges, {face}));
            sources.push_back(f);
        }
    }
    if (!unchanged.empty()) {
        sheets.push_back(facesAsSheet(body, unchanged));
        // facesAsSheet segue l'ordine delle facce vive del body, anche se
        // la selezione e' fornita in ordine diverso o contiene duplicati.
        for (FaceId f : body.faces())
            if (std::find(unchanged.begin(), unchanged.end(), f) != unchanged.end()) sources.push_back(f);
    }
    std::vector<const Body *> parts;
    for (const Body &sheet : sheets) parts.push_back(&sheet);
    split = sewSheets(parts, tolerance, false).body;
    history = offsetFaceHistory(body, split, sources);
    return true;
}

// Tratti di una B-spline tra le linee di nodo `cuts` nella direzione u
// (fixedU) o v, dove la superficie e' C0 (nodo di molteplicita' pari almeno al
// grado): poli e nodi del tratto, stesso parametro. Vuoto se un taglio non
// ha la molteplicita' richiesta.
std::vector<std::pair<Interval, SurfacePtr>> splitAtC0Knots(const BSplineSurface &s, bool fixedU, std::vector<double> cuts) {
    const int p = fixedU ? s.uDegree() : s.vDegree();
    const std::vector<double> &K = fixedU ? s.uKnots() : s.vKnots();
    const Interval domain = fixedU ? s.uDomain() : s.vDomain();
    std::sort(cuts.begin(), cuts.end());
    std::vector<double> bounds{domain.lo};
    for (double c : cuts) {
        if (!(c > domain.lo && c < domain.hi)) continue;
        if (std::count(K.begin(), K.end(), c) < p) return {};
        bounds.push_back(c);
    }
    bounds.push_back(domain.hi);
    std::vector<std::pair<Interval, SurfacePtr>> result;
    const int nu = s.uPoleCount(), nv = s.vPoleCount();
    for (std::size_t b = 0; b + 1 < bounds.size(); ++b) {
        const double a = bounds[b], z = bounds[b + 1];
        std::vector<double> knots(std::size_t(p + 1), a);
        for (double k : K)
            if (k > a && k < z) knots.push_back(k);
        knots.insert(knots.end(), std::size_t(p + 1), z);
        const int count = int(knots.size()) - p - 1;
        int start = 0;
        if (b > 0) {
            int last = -1;
            for (int i = 0; i < int(K.size()); ++i)
                if (K[std::size_t(i)] == a) last = i;
            start = last - p;
        }
        std::vector<Vec3> poles;
        std::vector<double> weights;
        const int su = fixedU ? count : nu, sv = fixedU ? nv : count;
        for (int i = 0; i < su; ++i)
            for (int j = 0; j < sv; ++j) {
                const int pi = fixedU ? start + i : i, pj = fixedU ? j : start + j;
                poles.push_back(s.pole(pi, pj));
                if (s.isRational()) weights.push_back(s.weight(pi, pj));
            }
        auto piece = fixedU ? std::make_shared<BSplineSurface>(s.uDegree(), s.vDegree(), knots, s.vKnots(), su, sv, std::move(poles), std::move(weights))
                            : std::make_shared<BSplineSurface>(s.uDegree(), s.vDegree(), s.uKnots(), knots, su, sv, std::move(poles), std::move(weights));
        result.emplace_back(Interval{a, z}, piece);
    }
    return result;
}

// Facce B-spline rifilate con pieghe interne (una linea di nodo dove la
// normale salta: lo sweep lungo una spline solo C1, lontano dal percorso):
// le isoparametriche esatte delle pieghe, nei tratti dentro la faccia, si
// imprimono (imprintCurves) e la faccia si divide. Le pieghe diventano edge
// tra facce, che l'offset tratta come gli altri spigoli. `split` comprende le
// sole facce scelte; falso se non c'e' niente da dividere.
bool splitTrimmedCreases(const Body &body, const std::vector<FaceId> &faces, double d, double tolerance, Body &split, BodyHistory &history) {
    std::set<int> chosen;
    for (FaceId f : faces) chosen.insert(f.index);
    const bool all = body.isSheet() && chosen.size() == body.faces().size();
    Body sheet = all ? body : facesAsSheet(body, faces);
    computePCurves(sheet);
    std::vector<ImprintCurve> curves;
    std::map<const BSplineSurface *, std::vector<std::pair<bool, double>>> creases;
    for (FaceId f : sheet.faces()) {
        const auto &surface = sheet.face(f).surface;
        if (surface->type() != SurfaceType::BSpline || fullSplineRectangle(sheet, f)) continue;
        // Finestra (u, v) dei loop.
        Interval uw{1e300, -1e300}, vw{1e300, -1e300};
        for (LoopId l : sheet.face(f).loops)
            for (FinId fin : sheet.loopFins(l)) {
                const Fin &data = sheet.fin(fin);
                if (!data.pcurve) continue;
                const Edge &edge = sheet.edge(data.edge);
                for (int k = 0; k <= 32; ++k) {
                    const Vec2 uv = data.pcurve->point(edge.range.lo + edge.range.length() * k / 32.0);
                    uw.lo = std::min(uw.lo, uv.x()), uw.hi = std::max(uw.hi, uv.x()), vw.lo = std::min(vw.lo, uv.y()), vw.hi = std::max(vw.hi, uv.y());
                }
            }
        if (!(uw.lo < uw.hi && vw.lo < vw.hi)) continue;
        const auto &spline = static_cast<const BSplineSurface &>(*surface);
        for (const auto &[fixedU, knot] : creasedKnotLines(spline, d, uw, vw, tolerance)) {
            std::vector<std::pair<bool, double>> &known = creases[&spline];
            if (std::find(known.begin(), known.end(), std::make_pair(fixedU, knot)) == known.end()) known.emplace_back(fixedU, knot);
            const CurvePtr<3> iso = fixedU ? spline.uIso(knot) : spline.vIso(knot);
            if (!iso) continue;
            const Interval range = fixedU ? vw : uw;
            const auto inside = [&](double t) { return classifyPointOnFace(sheet, f, iso->point(t), 1e-7) == PointLocation::Inside; };
            // Estremo sul bordo tra un campione dentro e uno fuori, poi il punto dell'edge piu' vicino.
            const auto boundary = [&](double in, double out, Vec3 &foot) {
                for (int k = 0; k < 60 && std::fabs(in - out) > 1e-13 * std::max(1.0, range.length()); ++k) {
                    const double mid = 0.5 * (in + out);
                    (inside(mid) ? in : out) = mid;
                }
                const double t = 0.5 * (in + out);
                const Vec3 p = iso->point(t);
                double best = std::numeric_limits<double>::infinity();
                for (LoopId l : sheet.face(f).loops)
                    for (FinId fin : sheet.loopFins(l)) {
                        const Edge &edge = sheet.edge(sheet.fin(fin).edge);
                        const CurveProjection<3> projection = projectPoint(*edge.curve, p, edge.range);
                        if (projection.distance < best) best = projection.distance, foot = projection.point;
                    }
                return t;
            };
            constexpr int kSamples = 512;
            std::vector<bool> flags(kSamples + 1);
            for (int k = 0; k <= kSamples; ++k) flags[std::size_t(k)] = inside(range.lo + range.length() * k / kSamples);
            for (int k = 0; k <= kSamples;) {
                if (!flags[std::size_t(k)]) { ++k; continue; }
                int last = k;
                while (last + 1 <= kSamples && flags[std::size_t(last + 1)]) ++last;
                ImprintCurve curve;
                curve.face = f;
                curve.curve = iso;
                const auto param = [&](int i) { return range.lo + range.length() * i / kSamples; };
                double lo = param(k), hi = param(last);
                if (k > 0) lo = boundary(param(k), param(k - 1), curve.loPoint), curve.loOnEdge = true;
                if (last < kSamples) hi = boundary(param(last), param(last + 1), curve.hiPoint), curve.hiOnEdge = true;
                if (hi - lo > 1e-9 * range.length()) {
                    curve.range = {lo, hi};
                    curves.push_back(curve);
                }
                k = last + 1;
            }
        }
    }
    if (curves.empty()) return false;
    BooleanOptions options;
    options.unifySameDomain = false;
    BodyHistory imprinted;
    split = imprintCurves(sheet, curves, {}, options, nullptr, &imprinted);
    std::vector<FaceId> sources;
    for (FaceId f : body.faces())
        if (chosen.count(f.index)) sources.push_back(f);
    const BodyHistory extracted = offsetFaceHistory(body, sheet, sources, HistoryRelation::Same);
    history = BodyHistory::compose(extracted, imprinted, 0);
    // Ogni pezzo prende la sotto-superficie del suo tratto tra le pieghe: le
    // finestre prolungate dell'offset continuano il polinomio del tratto
    // invece di attraversare la piega. Stesso parametro: le SP-curve valgono.
    for (const auto &[surface, lines] : creases) {
        std::vector<double> cutsU, cutsV;
        for (const auto &[fixedU, knot] : lines) (fixedU ? cutsU : cutsV).push_back(knot);
        std::vector<std::pair<Interval, SurfacePtr>> piecesU, piecesV;
        if (!cutsU.empty()) piecesU = splitAtC0Knots(*surface, true, cutsU);
        if (!cutsV.empty()) piecesV = splitAtC0Knots(*surface, false, cutsV);
        if (piecesU.empty() == !cutsU.empty() || piecesV.empty() == !cutsV.empty())
            throw std::domain_error("offset: piega interna su un nodo che non separa la superficie (molteplicita' minore del grado)");
        if (!cutsU.empty() && !cutsV.empty()) throw std::domain_error("offset: pieghe interne nelle due direzioni della stessa faccia non gestite");
        const auto &pieces = cutsU.empty() ? piecesV : piecesU;
        const bool alongU = !cutsU.empty();
        for (FaceId f : split.faces()) {
            if (split.face(f).surface.get() != static_cast<const Surface *>(surface)) continue;
            // Il tratto che contiene il centro della finestra della faccia.
            double lo = 1e300, hi = -1e300;
            for (LoopId l : split.face(f).loops)
                for (FinId fin : split.loopFins(l)) {
                    const Fin &data = split.fin(fin);
                    if (!data.pcurve) continue;
                    const Edge &edge = split.edge(data.edge);
                    for (int k = 0; k <= 16; ++k) {
                        const Vec2 uv = data.pcurve->point(edge.range.lo + edge.range.length() * k / 16.0);
                        const double t = alongU ? uv.x() : uv.y();
                        lo = std::min(lo, t), hi = std::max(hi, t);
                    }
                }
            const double middle = 0.5 * (lo + hi);
            for (const auto &[range, piece] : pieces)
                if (middle >= range.lo && middle <= range.hi) split.face(f).surface = piece;
        }
    }
    return true;
}

}  // namespace

class TorusSourceDomainError : public std::domain_error {
public:
    using std::domain_error::domain_error;
};
class CurveFitRefinementLimit : public std::domain_error {
public:
    using std::domain_error::domain_error;
};
static std::shared_ptr<BSplineCurve<3>> fitCurveImpl(const std::function<Vec3(double)> &f, const Interval &range, const std::vector<double> &breaks,
                                          double tolerance, double *deviation, const CurveFitErrorBound *certificate,
                                          bool certificateOwnsMetric = false, OffsetWork work = {}) {
    cancellationPoint();
    if (!(tolerance > 0) || !std::isfinite(tolerance)) throw std::domain_error("fitCurve: tolleranza non valida");
    if (!range.isFinite() || !(range.lo < range.hi) || !std::isfinite(range.length())) throw std::domain_error("fitCurve: intervallo non valido");
    for (double value : breaks) if (!std::isfinite(value)) throw std::domain_error("fitCurve: nodi di raffinamento non finiti");
    const double h = 1e-6 * range.length();
    // Il passo delle derivate non e' la risoluzione minima della curva:
    // una campata stretta o molto curva puo' richiedere suddivisioni piu' fini.
    const std::vector<double> cuts = sortedBreaks(range, breaks, 1e-12 * range.length());
    constexpr unsigned maxVisits = 32768;
    struct Block {
        std::vector<Vec3> poles;
        std::vector<double> knots;
        double worst = 0.;
        std::exception_ptr error;
    };
    const auto fit = [&](Block &block, std::size_t first, std::size_t last, std::atomic<unsigned> *shared) {
        // Il punto medio e i quarti di un padre ricompaiono nella suddivisione.
        // Una piccola cache locale evita ripetute inversioni degli stessi punti.
        struct Sample { double t; Vec3 value; };
        std::array<Sample, 16> recent;
        std::size_t written = 0;
        const auto checked = [&](double t) {
            cancellationPoint();
            for (std::size_t i = 0; i < std::min(written, recent.size()); ++i)
                if (recent[i].t == t && std::signbit(t) == std::signbit(recent[i].t)) return recent[i].value;
            const Vec3 value = f(t);
            recent[written++ % recent.size()] = {t, value};
            cancellationPoint();
            for (int k = 0; k < 3; ++k) if (!std::isfinite(value[k])) throw std::domain_error("fitCurve: callback non finito");
            return value;
        };
        struct Node {
            double t;
            Vec3 p, d;
        };
        auto &poles = block.poles;
        auto &knots = block.knots;
        auto &worst = block.worst;
        if (first == 0) {
            poles.push_back(checked(range.lo));
            knots.assign(4, range.lo);
        }
        std::size_t visited = 0;
        const std::function<void(const Node &, const Node &, int)> piece = [&](const Node &a, const Node &b, int depth) {
            cancellationPoint();
            if (shared ? shared->fetch_add(1, std::memory_order_relaxed) >= maxVisits : ++visited > maxVisits)
                throw CurveFitRefinementLimit("offset: curva a distanza non approssimabile entro il limite di raffinamento");
            const double span = b.t - a.t;
            const Vec3 p1 = a.p + (span / 3.0) * a.d, p2 = b.p - (span / 3.0) * b.d;
            double error = 0.0;
            for (double s : {0.25, 0.5, 0.75}) {
                const Vec3 candidate = bezier(a.p, p1, p2, b.p, s);
                for (int k = 0; k < 3; ++k) if (!std::isfinite(candidate[k]))
                    throw std::domain_error("fitCurve: valutazione cubica non finita");
                const Vec3 exact = checked(a.t + s * span);
                // Plane UV callbacks are parameter coordinates. Only their oracle
                // measures the lifted residual in mm; no UV norm enters that budget.
                if (!certificateOwnsMetric) {
                    const double sampleError = distance(candidate, exact);
                    if (!std::isfinite(sampleError)) throw std::domain_error("fitCurve: residuo non finito");
                    error = std::max(error, sampleError);
                }
            }
            for (int k = 0; k < 3; ++k) if (!std::isfinite(p1[k]) || !std::isfinite(p2[k]))
                throw std::domain_error("fitCurve: poli non finiti");
            if (certificate) {
                cancellationPoint();
                const double bound = (*certificate)({a.t, b.t}, {a.p, p1, p2, b.p});
                cancellationPoint();
                error = std::isfinite(bound) && bound >= 0.0
                    ? (certificateOwnsMetric ? bound : std::max(error, bound)) : std::numeric_limits<double>::infinity();
            }
            if (error <= tolerance) {
                poles.push_back(p1);
                poles.push_back(p2);
                poles.push_back(b.p);
                knots.insert(knots.end(), 3, b.t);
                worst = std::max(worst, error);
                return;
            }
            const double mid = 0.5 * a.t + 0.5 * b.t;
            if (depth >= 40 || span < 1e-12 * range.length() || !(a.t < mid && mid < b.t))
                throw CurveFitRefinementLimit("fitCurve: impossibile rispettare la tolleranza entro il limite di raffinamento");
            const Node m{mid, checked(mid), derivative(checked, mid, std::min(h, 0.01 * span), 0)};
            piece(a, m, depth + 1);
            piece(m, b, depth + 1);
        };
        for (std::size_t k = first; k < last; ++k) {
            const double a = cuts[k], b = cuts[k + 1];
            const double step = std::min(h, 0.01 * (b - a));
            piece(Node{a, checked(a), derivative(checked, a, step, 1)}, Node{b, checked(b), derivative(checked, b, step, -1)}, 0);
        }
    };
    const std::size_t spans = cuts.size() - 1;
    Block resultBlock;
    if (work.team && spans >= 32 && spans <= maxVisits && !certificate) {
        // Solo i fit interni di cucitura e deformazione leggono geometrie immutabili.
        // Ogni campata ha le sue derivate unilaterali. I blocchi usano
        // il passo dell'intero bordo e un unico limite di raffinamento.
        constexpr std::size_t grain = 4;
        std::vector<Block> blocks((spans + grain - 1) / grain);
        std::atomic<unsigned> visits{0};
        work.team->share(work.owner, blocks.size(), 1, [&](std::size_t i, std::size_t) {
            if (visits.load(std::memory_order_relaxed) > maxVisits) return;
            try { fit(blocks[i], i * grain, std::min(spans, (i + 1) * grain), &visits); }
            catch (const OperationCancelled &) { throw; }
            catch (...) { blocks[i].error = std::current_exception(); }
        });
        if (visits > maxVisits)
            throw CurveFitRefinementLimit("offset: curva a distanza non approssimabile entro il limite di raffinamento");
        for (const auto &block : blocks) {
            if (block.error) std::rethrow_exception(block.error);
            resultBlock.poles.insert(resultBlock.poles.end(), block.poles.begin(), block.poles.end());
            resultBlock.knots.insert(resultBlock.knots.end(), block.knots.begin(), block.knots.end());
            resultBlock.worst = std::max(resultBlock.worst, block.worst);
        }
    } else fit(resultBlock, 0, spans, nullptr);
    auto &poles = resultBlock.poles;
    auto &knots = resultBlock.knots;
    knots.push_back(range.hi);
    cancellationPoint();
    auto result = std::make_shared<BSplineCurve<3>>(3, std::move(knots), std::move(poles));
    cancellationPoint();
    if (deviation) *deviation = resultBlock.worst;
    return result;
}

std::shared_ptr<BSplineCurve<3>> fitCurve(const std::function<Vec3(double)> &f, const Interval &range,
    const std::vector<double> &breaks, double tolerance, double *deviation) {
    return fitCurveImpl(f, range, breaks, tolerance, deviation, nullptr);
}
std::shared_ptr<BSplineCurve<3>> detail::fitCurveInTeam(const std::function<Vec3(double)> &f, const Interval &range,
    const std::vector<double> &breaks, double tolerance, double *deviation, RangeTeam *team, std::size_t owner) {
    return fitCurveImpl(f, range, breaks, tolerance, deviation, nullptr, false, {team, owner});
}
std::shared_ptr<BSplineCurve<3>> fitCurveCertified(const std::function<Vec3(double)> &f, const Interval &range,
    const std::vector<double> &breaks, double tolerance, const CurveFitErrorBound &bound, double *deviation) {
    if (!bound) throw std::domain_error("fitCurveCertified: certificatore assente");
    return fitCurveImpl(f, range, breaks, tolerance, deviation, &bound);
}

// The Plane oracle owns the physical metric (mm), while f and the output
// controls are UV. Keep the public Euclidean fitCurve contracts unchanged.
static std::shared_ptr<BSplineCurve<3>> fitPlanePCurveCertified(const std::function<Vec3(double)> &f,
    const Interval &range, const std::vector<double> &breaks, double tolerance, const CurveFitErrorBound &bound) {
    if (!bound) throw std::domain_error("fit UV piano: certificatore assente");
    return fitCurveImpl(f,range,breaks,tolerance,nullptr,&bound,true);
}

namespace detail {
CurvePtr<2> fitPCurveOnPlane(const CurvePtr<3> &edge, const SurfacePtr &surface, const Interval &range,
                            double fitTolerance, double residualBudget, double *deviation) {
    cancellationPoint();
    if (!(fitTolerance>0) || !std::isfinite(fitTolerance) || !(residualBudget>=0) || !std::isfinite(residualBudget))
        throw std::domain_error("fit SP-curve piana: budget non valido");
    const auto data=planePCurveErrorBound(edge,surface,range);
    if(!data.projection || !data.residual)return {};
    const auto frame=static_cast<const Plane &>(*surface).frame();
    const auto x=frame.xDir(),y=frame.yDir(),origin=frame.origin();
    const double aa=dot(x,x),ab=dot(x,y),bb=dot(y,y),det=aa*bb-ab*ab;
    if(!(det>0) || !std::isfinite(det))throw std::domain_error("fit SP-curve piana: inversione non risolta");
    const auto uvAt=[&](const Vec3 &point) {
        const Vec3 delta=point-origin;
        const double ax=dot(x,delta),by=dot(y,delta);
        return Vec3((bb*ax-ab*by)/det,(aa*by-ab*ax)/det,0);
    };
    std::shared_ptr<BSplineCurve<3>> fitted;
    try {
        fitted=fitPlanePCurveCertified([&](double t) { return uvAt(edge->point(t)); },
                                     range,data.breaks,fitTolerance,data.projection);
    } catch (const CurveFitRefinementLimit &) {
        const auto basis = planeSharedRationalBasis(edge, range);
        const auto *spline = basis.spline;
        if (!spline) throw;
        std::vector<Vec2> poles;
        poles.reserve(spline->poles().size());
        for (const Vec3 &pole : spline->poles()) {
            cancellationPoint();
            Vec3 point = pole;
            for (auto transform = basis.transforms.rbegin(); transform != basis.transforms.rend(); ++transform) {
                cancellationPoint();
                point = transform->applyToPoint(point);
            }
            const Vec3 uv = uvAt(point);
            if (!std::isfinite(uv.x()) || !std::isfinite(uv.y())) throw;
            poles.emplace_back(uv.x(), uv.y());
        }
        auto pcurve = std::make_shared<BSplineCurve<2>>(
            spline->degree(), spline->knots(), std::move(poles), spline->weights());
        const auto bounds = planeSharedBasisBounds(edge, surface, pcurve, range);
        if (!std::isfinite(bounds.projection) || bounds.projection > fitTolerance
            || !std::isfinite(bounds.residual) || bounds.residual > residualBudget) throw;
        cancellationPoint();
        if (deviation) *deviation = bounds.residual;
        return pcurve;
    }
    std::vector<Vec2>poles;poles.reserve(fitted->poles().size());
    for(const Vec3 &p:fitted->poles()) {cancellationPoint();poles.emplace_back(p.x(),p.y());}
    auto pcurve=std::make_shared<BSplineCurve<2>>(3,fitted->knots(),std::move(poles));
    const double error=requirePlanePCurve(pcurve,range,data.residual,residualBudget);
    cancellationPoint();
    if(deviation)*deviation=error;
    return pcurve;
}
double requirePCurveOnPlane(const CurvePtr<3> &edge, const SurfacePtr &surface, const CurvePtr<2> &pcurve,
                            const Interval &range, double residualBudget) {
    const auto *spline = dynamic_cast<const BSplineCurve<2> *>(pcurve.get());
    if (spline && spline->isRational()) {
        const double error = planeSharedBasisBounds(edge, surface, pcurve, range).residual;
        if (!std::isfinite(error) || !std::isfinite(residualBudget) || error > residualBudget)
            throw std::domain_error("SP-curve piana razionale oltre il budget continuo");
        return error;
    }
    const auto data=planePCurveErrorBound(edge,surface,range);
    if(!data.residual)throw std::domain_error("SP-curve piana certificata: famiglia emessa non riconosciuta");
    return requirePlanePCurve(pcurve,range,data.residual,residualBudget);
}
} // namespace detail

static SurfacePtr offsetSurfaceImpl(const Surface &surface, double d, const Interval &uw, const Interval &vw, double tolerance, bool preserveEndSections, bool checkCurvature = true, OffsetWork work = {}) {
    if (!(std::fabs(d) > 0.0)) throw std::domain_error("offset: distanza nulla");
    SurfacePtr result;
    switch (surface.type()) {
    case SurfaceType::Plane: {
        const Frame3 &f = static_cast<const Plane &>(surface).frame();
        result = std::make_shared<Plane>(Frame3::fromAxes(f.origin() + d * f.zDir(), f.xDir(), f.yDir(), f.zDir()));
        break;
    }
    case SurfaceType::Cylinder: {
        const auto &c = static_cast<const CylindricalSurface &>(surface);
        if (!(c.radius() + d > tolerance)) throw OffsetCurvatureError("offset: il raggio del cilindro diventa nullo o negativo", c.radius());
        result = std::make_shared<CylindricalSurface>(c.frame(), c.radius() + d);
        break;
    }
    case SurfaceType::Cone: {
        const auto &c = static_cast<const ConicalSurface &>(surface);
        const double a = c.semiAngle();
        const Frame3 &f = c.frame();
        // Il cono con riferimento all'apice è ammesso. Un raggio negativo
        // richiederebbe una diversa origine dei parametri e dei rifili UV.
        const double radius = c.referenceRadius() + d * std::cos(a);
        if (radius < 0.)
            throw std::domain_error("offset: raggio di riferimento del cono negativo dopo lo spostamento");
        result = std::make_shared<ConicalSurface>(
            Frame3::fromAxes(f.origin() - d * std::sin(a) * f.zDir(), f.xDir(), f.yDir(), f.zDir()), a, radius);
        break;
    }
    case SurfaceType::Sphere: {
        const auto &s = static_cast<const SphericalSurface &>(surface);
        if (!(s.radius() + d > tolerance)) throw OffsetCurvatureError("offset: il raggio della sfera diventa nullo o negativo", s.radius());
        result = std::make_shared<SphericalSurface>(s.frame(), s.radius() + d);
        break;
    }
    case SurfaceType::Torus: {
        const auto &t = static_cast<const ToroidalSurface &>(surface);
        double lowCos = -1.0, highCos = 1.0;
        if (vw.isFinite() && vw.lo <= vw.hi && vw.length() < kTwoPi) {
            // Reduction and transcendental evaluation uncertainty, measured in
            // radians; cosine is 1-Lipschitz. Large phases fall back to a full
            // period, rather than silently losing a critical point.
            const double phaseError = 64.0 * std::numeric_limits<double>::epsilon()
                * std::max({1.0, std::fabs(vw.lo), std::fabs(vw.hi)});
            if (phaseError < 0.01) {
                double lo = std::remainder(vw.lo, kTwoPi), hi = lo + vw.length();
                lowCos = std::min(std::cos(lo), std::cos(hi)) - phaseError;
                highCos = std::max(std::cos(lo), std::cos(hi)) + phaseError;
                if (std::ceil((lo - phaseError) / kTwoPi) * kTwoPi <= hi + phaseError) highCos = 1.0;
                if (std::ceil((lo - kPi - phaseError) / kTwoPi) * kTwoPi + kPi <= hi + phaseError) lowCos = -1.0;
                lowCos = std::max(-1.0, lowCos);
                highCos = std::min(1.0, highCos);
            }
        }
        const auto radialSign = [&](double radius) {
            const double roundoff = 32.0 * std::numeric_limits<double>::epsilon()
                * (t.majorRadius() + std::fabs(radius));
            if (t.majorRadius() + radius * lowCos > roundoff) return 1;
            if (t.majorRadius() + radius * highCos < -roundoff) return -1;
            return 0;
        };
        const int sign = radialSign(t.minorRadius());
        if (!sign) throw TorusSourceDomainError("offset: il dominio del toro sorgente contiene una singolarita'");
        const double radius = t.minorRadius() + sign * d;
        if (!(radius > tolerance))
            throw OffsetCurvatureError("offset: il dominio del toro a distanza si ripiega o diventa singolare", t.minorRadius());
        if (radialSign(radius) != sign)
            throw std::domain_error("offset: il dominio del toro a distanza si ripiega o diventa singolare");
        result = std::make_shared<ToroidalSurface>(t.frame(), t.majorRadius(), radius);
        break;
    }
    case SurfaceType::Extrusion: {
        // La normale non dipende da v: S + d N = (C + d N(u)) + v D.
        const auto &e = static_cast<const ExtrusionSurface &>(surface);
        // Solo la finestra della faccia (con il margine): fuori la curva a
        // distanza puo' avere cuspidi che alla faccia non interessano.
        const Interval full = e.curve()->domain().isFinite() ? e.curve()->domain() : uw;
        Interval domain = full;
        if (uw.isFinite()) {
            if (surface.isUPeriodic()) domain = uw.length() < 0.98 * surface.uPeriod() ? uw : full;  // f riporta u nel periodo
            else domain = Interval{std::max(full.lo, uw.lo), std::min(full.hi, uw.hi)};
        }
        // A seam-crossing window is certified on the natural full period.
        // Keep the original parameter and wrapping; do not fit an extrapolated
        // NURBS span or silently downgrade its error bound to samples.
        if (surface.isUPeriodic() && (domain.lo < full.lo || domain.hi > full.hi)) {
            const Curve<3> *basis = e.curve().get();
            while (basis && (basis->type() == CurveType::Trimmed || basis->type() == CurveType::Transformed))
                basis = basis->type() == CurveType::Trimmed ? static_cast<const TrimmedCurve<3> *>(basis)->basis().get()
                    : static_cast<const TransformedCurve *>(basis)->basis().get();
            if (basis && basis->type() == CurveType::BSpline) domain = full;
        }
        const double v0 = vw.isFinite() ? 0.5 * (vw.lo + vw.hi) : 0.0;
        const auto f = [&](double u) { return surface.point(u, v0) + d * surface.normal(u, v0) - v0 * e.direction(); };
        requireClosed(*e.curve(), domain, f, tolerance);
        // Retta o cerchio a distanza: esatti (stesso parametro).
        CurvePtr<3> base = exactExtrusionOffset(e, d, tolerance);
        if (!base) {
            const auto bound = detail::extrusionOffsetErrorBound(e.curve(), domain, d, e.direction());
            base = bound ? fitCurveCertified(f, domain, e.curve()->breakpoints(domain), tolerance, bound)
                         : fitCurve(f, domain, e.curve()->breakpoints(domain), tolerance);
        }
        result = std::make_shared<ExtrusionSurface>(base, e.direction());
        break;
    }
    case SurfaceType::Revolution: {
        // La normale ruota con u: il meridiano a distanza (in u = 0) ruotato.
        const auto &r = static_cast<const RevolutionSurface &>(surface);
        // Solo la finestra della faccia: il meridiano puo' proseguire fino
        // all'asse o in tratti molto curvi che la faccia non usa.
        const Interval full = r.meridian()->domain().isFinite() ? r.meridian()->domain() : vw;
        Interval domain = full;
        if (vw.isFinite()) {
            if (r.meridian()->isPeriodic()) domain = vw.length() < 0.98 * r.meridian()->period() ? vw : full;
            else domain = Interval{std::max(full.lo, vw.lo), std::min(full.hi, vw.hi)};
        }
        const auto f = [&](double v) { return surface.point(0.0, v) + d * surface.normal(0.0, v); };
        requireClosed(*r.meridian(), domain, f, tolerance);
        // Un meridiano analitico non basta a rendere analitica la sua curva a distanza.
        CurvePtr<3> meridian;
        if (!meridian) {
            const auto bound = detail::revolutionOffsetErrorBound(r.meridian(), domain, d, r.axisPoint(), r.axisDirection());
            meridian = bound ? fitCurveCertified(f, domain, r.meridian()->breakpoints(domain), tolerance, bound)
                             : fitCurve(f, domain, r.meridian()->breakpoints(domain), tolerance);
        }
        result = std::make_shared<RevolutionSurface>(meridian, r.axisPoint(), r.axisDirection());
        break;
    }
    case SurfaceType::CapOffset: {
        const auto &cap = static_cast<const CapOffsetSurface &>(surface);
        const double total = cap.offset() + d;
        if (total == 0.) result = cap.basis();
        else result = std::make_shared<CapOffsetSurface>(cap.basis(), total, cap.kind());
        break;
    }
    case SurfaceType::BSpline:
        if (!uw.isFinite() || !vw.isFinite()) throw std::domain_error("offset: finestra della B-spline non limitata");
        if (checkCurvature) requireOffsetBelowCurvature(surface, d, uw, vw);
        {
            std::vector<OffsetSamples> saved;
            result = offsetBSplineC2(surface, d, uw, vw, tolerance, preserveEndSections, work, saved);
            if (!result) result = offsetBSpline(surface, d, uw, vw, tolerance, preserveEndSections, work, saved);
        }
        break;
    }
    if (!result) throw std::domain_error("offset: superficie non gestita");
    // Stessa parametrizzazione: S + d N e la superficie nuova coincidono nello stesso (u, v).
    if (uw.isFinite() && vw.isFinite()) {
        for (int i = 0; i <= 4; ++i)
            for (int j = 0; j <= 4; ++j) {
                const double u = uw.lo + uw.length() * (0.05 + 0.9 * i / 4.0), v = vw.lo + vw.length() * (0.05 + 0.9 * j / 4.0);
                Vec3 expected;
                try {
                    expected = surface.point(u, v) + d * surface.normal(u, v);
                } catch (const std::domain_error &) {
                    continue;  // punto singolare (polo)
                }
                const Vec3 got = result->point(u, v);
                if (distance(got, expected) > std::max(20.0 * tolerance, 1e-9 * (1.0 + norm(expected))))
                    throw std::domain_error("offset: la superficie a distanza non segue la superficie di partenza");
            }
    }
    return result;
}

SurfacePtr offsetSurface(const Surface &surface, double d, const Interval &uw, const Interval &vw, double tolerance) {
    // Estendi superficie riusa le iso terminali come sezioni di giunzione.
    // Mantenerle nei fit pubblici; il rifilo cucito ha gia' le sue SP-curve.
    return offsetSurfaceImpl(surface, d, uw, vw, tolerance, true);
}

// Il peggior campione della finestra di fit puo' essere fuori dal trim.
static std::optional<Vec3> curvatureSourcePoint(const Body &body, FaceId id, const OffsetCurvatureError &failure) {
    const Face &face = body.face(id);
    try {
        if (failure.uv) {
            const Vec2 uv = *failure.uv;
            if (FaceParameterClassifier(body, id, linearResolution()).classify(uv) != PointLocation::Outside)
                return face.surface->point(uv.x(), uv.y());
            return {};
        }
        // Per cilindro/sfera/sezione circolare il limite del raggio e'
        // uniforme. Una SP-curva e' sul trim anche senza una finestra UV.
        for (LoopId loop : face.loops)
            for (FinId id : body.loopFins(loop)) {
                const Fin &fin = body.fin(id);
                if (!fin.pcurve) continue;
                const Interval range = body.edge(fin.edge).range;
                const Vec2 uv = fin.pcurve->point(range.lo + 0.5 * range.length());
                return face.surface->point(uv.x(), uv.y());
            }
    } catch (const std::exception &) {
        // La localizzazione e' facoltativa: conserva la causa numerica.
    }
    return {};
}

static OffsetResult offsetFacesImpl(const Body &input, const std::vector<FaceId> &faces, double distanceValue,
                                    double tolerance, bool preserveSeams, double joinAngle,
                                    const std::vector<std::pair<EdgeId, EdgeId>> &collapsedRails,
                                    const std::vector<EdgeId> *exposedRails = nullptr,
                                    std::vector<EdgeId> *emittedRails = nullptr) {
    if (faces.empty()) throw std::domain_error("offset: nessuna faccia scelta");
    if (!(std::fabs(distanceValue) > 0.0)) throw std::domain_error("offset: distanza nulla");
    const detail::PhaseTimer total("offset: totale");
    Body body = input;
    {
        const detail::PhaseTimer timer("offset: SP-curve iniziali");
        if (computePCurves(body) > 0) throw std::domain_error("offset: SP-curve non calcolabili");
    }
    const auto aliveFaces=body.faces();
    const bool entireSheet=faces.size()==aliveFaces.size() && std::all_of(aliveFaces.begin(),aliveFaces.end(),[&](FaceId f) {
        return std::find(faces.begin(),faces.end(),f)!=faces.end();
    });
    if(preserveSeams && entireSheet && detail::canOffsetOpenSheet(body,tolerance))
        return detail::offsetOpenSheet(body,distanceValue,tolerance);
    Body split;
    BodyHistory splitHistory;
    bool splitPatches = false, splitCreases = false;
    {
        const detail::PhaseTimer timer("offset: divisione in pezze (facce rettangolari)");
        splitPatches = splitOffsetFaces(body, faces, distanceValue, tolerance, split, splitHistory);
    }
    if (!splitPatches) {
        const detail::PhaseTimer timer("offset: divisione sulle pieghe (facce rifilate)");
        splitCreases = splitTrimmedCreases(body, faces, distanceValue, tolerance, split, splitHistory);
    }
    if ((splitPatches || splitCreases) && (!collapsedRails.empty() || exposedRails))
        throw std::domain_error("offset: divisione delle facce durante la contrazione del raccordo");
    if (splitPatches) {
        OffsetResult result = offsetFacesImpl(split, split.faces(), distanceValue, tolerance, preserveSeams, joinAngle, {});
        result.history = BodyHistory::compose(splitHistory, result.history, 0);
        result.notes.push_back("Facce del loft divise sulle discontinuita interne prima dell'offset");
        return result;
    }
    if (splitCreases) {
        OffsetResult result = offsetFacesImpl(split, split.faces(), distanceValue, tolerance, preserveSeams, joinAngle, {});
        result.history = BodyHistory::compose(splitHistory, result.history, 0);
        result.notes.push_back("Facce divise sulle pieghe interne (normale discontinua lungo una linea di nodo) prima dell'offset");
        return result;
    }
    Box box;
    for (VertexId v : body.vertices()) box.add(body.vertex(v).point);
    const double scale = std::max(1.0, box.diagonal());
    std::set<int> selected;
    for (FaceId f : faces) selected.insert(f.index);

    // Spessore lungo la normale: i bordi aperti vengono riutilizzati dalle
    // pareti, senza intersecare prolungamenti tra le facce quasi tangenti.
    const bool retainBoundary = body.isSheet() && !preserveSeams && joinAngle > 0.0 && collapsedRails.empty() && !exposedRails;
    // Superficie a distanza di ogni faccia, sulla finestra (u, v) dei suoi loop.
    std::map<int, SurfacePtr> offsets;
    // Finestre (u, v) delle facce in sequenza, poi le superfici a distanza in
    // parallelo (ognuna dipende solo dalla sua faccia; le B-spline sono la
    // parte lunga).
    struct SurfaceJob {
        int index;
        Interval u, v;
        SurfacePtr result;
        std::string failure;
        std::optional<OffsetCurvatureError> curvature;
    };
    std::vector<SurfaceJob> surfaceJobs;
    for (int index : selected) {
        const FaceId f{index};
        const Face &face = body.face(f);
        const Surface &surface = *face.surface;
        // Intervalli (u, v) delle SP-curve, una per fin (continue).
        std::vector<Interval> uRanges, vRanges;
        Box trimBounds;
        bool boundedTrim = retainBoundary && surface.type() == SurfaceType::BSpline;
        for (LoopId l : face.loops)
            for (FinId finId : body.loopFins(l)) {
                const Fin &fin = body.fin(finId);
                const Edge &edge = body.edge(fin.edge);
                if (boundedTrim) {
                    const auto box = conservativePCurveBox(fin.pcurve, edge.range);
                    if (box) trimBounds.add(*box);
                    else boundedTrim = false;
                }
                Interval ur{1e300, -1e300}, vr{1e300, -1e300};
                for (int k = 0; k <= 16; ++k) {
                    const Vec2 uv = fin.pcurve->point(edge.range.lo + edge.range.length() * k / 16.0);
                    ur.lo = std::min(ur.lo, uv[0]), ur.hi = std::max(ur.hi, uv[0]);
                    vr.lo = std::min(vr.lo, uv[1]), vr.hi = std::max(vr.hi, uv[1]);
                }
                uRanges.push_back(ur);
                vRanges.push_back(vr);
            }
        // Finestra di una direzione. Nelle direzioni periodiche le SP-curve di
        // fin diverse possono stare a periodi diversi: si uniscono gli
        // intervalli sul cerchio e la finestra e' il complemento del buco piu'
        // grande (con il minimo e il massimo una faccia a cavallo della
        // cucitura sembrerebbe coprire tutto il periodo).
        const auto window = [](const std::vector<Interval> &ranges, const Interval &domain, bool periodic, double period) {
            if (ranges.empty()) return domain;
            if (!periodic) {
                Interval all{1e300, -1e300};
                for (const Interval &r : ranges) all.lo = std::min(all.lo, r.lo), all.hi = std::max(all.hi, r.hi);
                return all;
            }
            std::vector<std::pair<double, double>> pieces;
            for (const Interval &r : ranges) {
                if (r.length() >= period * (1.0 - 1e-9)) return domain;
                const double lo = r.lo - period * std::floor((r.lo - domain.lo) / period);
                pieces.push_back({lo, lo + r.length()});
                pieces.push_back({lo + period, lo + period + r.length()});
            }
            std::sort(pieces.begin(), pieces.end());
            std::vector<std::pair<double, double>> merged;
            for (const auto &p : pieces) {
                if (!merged.empty() && p.first <= merged.back().second) merged.back().second = std::max(merged.back().second, p.second);
                else merged.push_back(p);
            }
            // Il buco piu' grande tra due tratti coperti consecutivi (entro due periodi).
            double gap = 0.0, end = 0.0;
            for (std::size_t k = 0; k + 1 < merged.size(); ++k)
                if (merged[k + 1].first - merged[k].second > gap) gap = merged[k + 1].first - merged[k].second, end = merged[k + 1].first;
            if (!(gap > 0.0) || merged.front().second - merged.front().first >= period) return domain;
            return Interval{end, end + period - gap};
        };
        Interval u = window(uRanges, surface.uDomain(), surface.isUPeriodic(), surface.isUPeriodic() ? surface.uPeriod() : 0.0);
        Interval v = window(vRanges, surface.vDomain(), surface.isVPeriodic(), surface.isVPeriodic() ? surface.vPeriod() : 0.0);
        // Le B-spline dei file hanno spesso i bordi delle facce un poco fuori dal
        // dominio (dati tolleranti): li' la superficie si prolunga (lo stesso
        // polinomio), cosi' le SP-curve delle facce valgono anche per la
        // superficie a distanza; al piu' il 5% del dominio.
        const bool extend = surface.type() == SurfaceType::BSpline;
        // Il margine e' geometrico: una campata UV molto stretta puo'
        // richiedere un prolungamento ben oltre il 5% del proprio dominio.
        double seamU = 0.0, seamV = 0.0;
        if (preserveSeams && extend)
            for (LoopId l : face.loops)
                for (FinId finId : body.loopFins(l)) {
                    const Fin &fin = body.fin(finId);
                    const Edge &edge = body.edge(fin.edge);
                    const FinId other = edge.forward == finId ? edge.backward : edge.forward;
                    if (!other.valid() || !selected.count(body.finFace(other).index)) continue;
                    for (int k = 0; k <= 8; ++k) {
                        const double t = edge.range.lo + edge.range.length() * k / 8.0;
                        const Vec2 uv = fin.pcurve->point(t);
                        const Vec3 a = faceNormal(body, f, uv), b = faceNormal(body, body.finFace(other), body.fin(other).pcurve->point(t));
                        const double cosine = dot(a, b);
                        if (cosine < -0.99) continue;
                        const Vec3 shift = distanceValue * ((a + b) / (1.0 + cosine) - a);
                        Vec3 jet[4];
                        surface.evaluate(uv.x(), uv.y(), 1, jet);
                        const Vec3 su = jet[Surface::derivativeIndex(1,0,1)], sv = jet[Surface::derivativeIndex(0,1,1)];
                        const double aa = dot(su,su), ab = dot(su,sv), bb = dot(sv,sv), det = aa*bb-ab*ab;
                        if (!(det > 1e-24*aa*bb)) continue;
                        seamU = std::max(seamU, 2.0 * std::fabs((bb*dot(su,shift)-ab*dot(sv,shift))/det));
                        seamV = std::max(seamV, 2.0 * std::fabs((aa*dot(sv,shift)-ab*dot(su,shift))/det));
                    }
                }
        const auto widen = [extend](Interval range, const Interval &domain, bool periodic, double seamReach) {
            const double margin = std::max(0.005 * std::max(range.length(), 1e-9), seamReach);
            range.lo -= margin, range.hi += margin;
            if (!periodic && domain.isFinite()) {
                const double reach = extend ? std::max(0.05 * domain.length(), seamReach) : 0.0;
                const double lo = domain.lo - reach, hi = domain.hi + reach;
                range.lo = std::max(range.lo, lo), range.hi = std::min(range.hi, hi);
            }
            // Quasi tutto il periodo: il periodo intero (la superficie resta chiusa).
            if (periodic && domain.isFinite() && range.length() >= 0.98 * domain.length()) range = domain;
            return range;
        };
        u = widen(u, surface.uDomain(), surface.isUPeriodic(), seamU);
        v = widen(v, surface.vDomain(), surface.isVPeriodic(), seamV);
        if (boundedTrim && !trimBounds.isEmpty()) {
            // Le campate terminali di un loft possono essere molto strette:
            // estrapolarle con il margine del rifilo altera le normali e
            // moltiplica le celle del fit. Conserva UV realmente fuori dominio.
            const auto trimPadding = [&](Interval &range, const Interval &domain, int axis) {
                range.lo = std::max(range.lo, std::min(domain.lo, trimBounds.lo[axis]));
                range.hi = std::min(range.hi, std::max(domain.hi, trimBounds.hi[axis]));
            };
            if (!surface.isUPeriodic()) trimPadding(u, surface.uDomain(), 0);
            if (!surface.isVPeriodic()) trimPadding(v, surface.vDomain(), 1);
        }
        surfaceJobs.push_back({index, u, v, nullptr, {}, {}});
    }
    std::optional<detail::PhaseTimer> surfaceTimer;
    surfaceTimer.emplace("offset: superfici a distanza");
    parallelFor(surfaceJobs.size(), threadCount(0), [&](std::size_t k) {
        SurfaceJob &job = surfaceJobs[k];
        const Face &face = body.face(FaceId{job.index});
        try {
            job.result = offsetSurface(*face.surface, face.sense ? distanceValue : -distanceValue, job.u, job.v, tolerance);
        } catch (const OffsetCurvatureError &failure) {
            job.curvature = failure;
        } catch (const std::exception &e) {
            job.failure = e.what();
        }
    });
    for (SurfaceJob &job : surfaceJobs) {
        if (job.curvature) {
            const auto &failure = *job.curvature;
            throw OffsetCurvatureError("faccia " + std::to_string(job.index + 1) + ": " + failure.what(),
                                       failure.radius, {}, curvatureSourcePoint(body, FaceId{job.index}, failure));
        }
        if (!job.failure.empty()) throw std::domain_error("faccia " + std::to_string(job.index + 1) + ": " + job.failure);
        offsets[job.index] = job.result;
    }

    surfaceTimer.reset();
    std::optional<detail::PhaseTimer> edgeTimer;
    edgeTimer.emplace("offset: adiacenze, vertici ed edge a distanza");
    // Edge delle facce scelte: tangenti (normali parallele) o spigoli vivi.
    struct EdgeInfo {
        std::vector<FinId> fins;
        bool joined = false;
    };
    std::map<int, EdgeInfo> edges;
    for (int index : selected)
        for (LoopId l : body.face(FaceId{index}).loops)
            for (FinId finId : body.loopFins(l)) edges[body.fin(finId).edge.index].fins.push_back(finId);
    constexpr double kTangentAngle = 1e-3;
    OffsetResult result;
    // Ogni edge con due fin e' una coppia di facce adiacenti indipendente.
    // La classificazione puo' richiedere proiezioni/derivate costose sulle
    // superfici importate: la calcoliamo per coppia in parallelo, ma applichiamo
    // i risultati alla mappa e ai contatori in ordine stabile dopo il join.
    struct AdjacencyJob {
        int edgeIndex = -1;
        bool tangent = false;
        std::string failure;
    };
    std::vector<AdjacencyJob> adjacencyJobs;
    for (const auto &[edgeIndex, info] : edges)
        if (info.fins.size() == 2) adjacencyJobs.push_back({edgeIndex, false, {}});
    const auto &edgeLookup = edges;
    parallelFor(adjacencyJobs.size(), threadCount(0), [&](std::size_t jobIndex) {
        AdjacencyJob &job = adjacencyJobs[jobIndex];
        try {
            const EdgeInfo &info = edgeLookup.at(job.edgeIndex);
            const Edge &edge = body.edge(EdgeId{job.edgeIndex});
            job.tangent = true;
            for (int k = 0; k < 9 && job.tangent; ++k) {
                const double t = edge.range.lo + edge.range.length() * (k + 0.5) / 9.0;
                const Vec3 a = faceNormal(body, body.finFace(info.fins[0]), body.fin(info.fins[0]).pcurve->point(t));
                const Vec3 b = faceNormal(body, body.finFace(info.fins[1]), body.fin(info.fins[1]).pcurve->point(t));
                job.tangent = joinAngle > 0.0 ? dot(a, b) > std::cos(joinAngle)
                                              : dot(a, b) > std::cos(kTangentAngle) && std::fabs(distanceValue) * norm(a - b) <= 2.0 * tolerance;
            }
        } catch (const std::exception &e) {
            job.failure = e.what();
        }
    });
    for (const AdjacencyJob &job : adjacencyJobs) {
        if (!job.failure.empty()) throw std::domain_error(job.failure);
        edges.at(job.edgeIndex).joined = job.tangent || preserveSeams;
        if (!job.tangent) ++result.sharpEdges;
    }

    const bool trimSeams = preserveSeams && result.sharpEdges > 0;
    const double seamTolerance = std::max(4.0 * tolerance, 1e-10 * scale);
    const double seamReach = std::max(100.0 * std::fabs(distanceValue), 1e-6 * scale);

    // Vertici: un punto per vertice e faccia, uniti attraverso gli edge tangenti.
    std::map<std::pair<int, int>, int> slot;  // (vertice, faccia) -> indice
    std::vector<int> parent;
    std::vector<Vec3> sum;
    std::vector<int> count;
    std::vector<SeamSurface> vertexSurfaces;
    const auto find = [&](int a) {
        while (parent[std::size_t(a)] != a) a = parent[std::size_t(a)] = parent[std::size_t(parent[std::size_t(a)])];
        return a;
    };
    for (int index : selected)
        for (LoopId l : body.face(FaceId{index}).loops)
            for (FinId finId : body.loopFins(l)) {
                const Fin &fin = body.fin(finId);
                const Edge &edge = body.edge(fin.edge);
                const Vec2 uv = fin.pcurve->point(fin.sense ? edge.range.lo : edge.range.hi);
                const Vec3 p = body.vertex(fin.vertex).point + distanceValue * faceNormal(body, FaceId{index}, uv);
                const auto key = std::make_pair(fin.vertex.index, index);
                auto found = slot.find(key);
                if (found == slot.end()) {
                    found = slot.emplace(key, int(parent.size())).first;
                    parent.push_back(int(parent.size()));
                    sum.push_back(Vec3());
                    count.push_back(0);
                    vertexSurfaces.push_back({body.face(FaceId{index}).surface, uv, body.face(FaceId{index}).sense ? distanceValue : -distanceValue});
                }
                sum[std::size_t(found->second)] += p;
                ++count[std::size_t(found->second)];
            }
    for (const auto &[edgeIndex, info] : edges) {
        if (!info.joined) continue;
        const EdgeId e{edgeIndex};
        const int f0 = body.finFace(info.fins[0]).index, f1 = body.finFace(info.fins[1]).index;
        for (VertexId v : {body.edgeStart(e), body.edgeEnd(e)}) {
            const int a = find(slot.at({v.index, f0})), b = find(slot.at({v.index, f1}));
            if (a != b) {
                parent[std::size_t(b)] = a;
            }
        }
    }
    detail::RawModel model;
    std::map<int, int> pointOf;  // radice -> punto del modello
    std::vector<Vec3> groupSum(parent.size());
    std::vector<int> groupCount(parent.size(), 0);
    for (std::size_t k = 0; k < parent.size(); ++k) {
        const int root = find(int(k));
        groupSum[std::size_t(root)] += sum[k];
        groupCount[std::size_t(root)] += count[k];
    }
    std::vector<std::vector<SeamSurface>> constraints(parent.size());
    for (std::size_t k = 0; k < parent.size(); ++k) constraints[std::size_t(find(int(k)))].push_back(vertexSurfaces[k]);
    const auto pointIndex = [&](int vertex, int face) {
        const int root = find(slot.at({vertex, face}));
        auto found = pointOf.find(root);
        if (found != pointOf.end()) return found->second;
        Vec3 point = groupSum[std::size_t(root)] / double(groupCount[std::size_t(root)]);
        if (trimSeams) point = seamPoint(point, constraints[std::size_t(root)], seamTolerance, seamReach);
        model.points.push_back(point);
        return pointOf[root] = int(model.points.size()) - 1;
    };

    // Edge a distanza: uno solo lungo gli edge tangenti (la normale media
    // delle due facce), uno per faccia altrove.
    std::map<std::pair<int, int>, int> rawEdge;  // (edge, faccia o -1) -> indice
    struct CurveJob {
        int edge;
        CurvePtr<3> curve;
        Interval range;
        std::function<Vec3(double)> offset;
        std::vector<double> breaks;
        std::string failure;
        detail::SurfaceCurveFitData certificate;
    };
    std::vector<CurveJob> curveJobs;
    const auto rawEdgeOf = [&](FinId finId) {
        const Fin &fin = body.fin(finId);
        const EdgeId e = fin.edge;
        const EdgeInfo &info = edges.at(e.index);
        const int face = body.finFace(finId).index;
        const auto key = std::make_pair(e.index, info.joined ? -1 : face);
        auto found = rawEdge.find(key);
        if (found != rawEdge.end()) return found->second;
        const Edge &edge = body.edge(e);
        std::vector<FinId> used = info.joined ? info.fins : std::vector<FinId>{finId};
        const Body *source = &body;
        std::function<Vec3(double)> f = [source, used, curve = edge.curve, distanceValue](double t) {
            Vec3 n;
            for (FinId u : used) n += faceNormal(*source, source->finFace(u), source->fin(u).pcurve->point(t));
            if (!(norm(n) > 1e-12)) throw std::domain_error("offset: normali opposte lungo il bordo da cucire");
            return curve->point(t) + distanceValue * (n / norm(n));
        };
        std::vector<double> breaks;
        for (FinId u : used) {
            const std::vector<double> b = body.fin(u).pcurve->breakpoints(edge.range);
            breaks.insert(breaks.end(), b.begin(), b.end());
        }
        detail::RawEdge raw;
        raw.start = pointIndex(body.edgeStart(e).index, face);
        raw.end = pointIndex(body.edgeEnd(e).index, face);
        if (trimSeams) {
            // Una scelta per tutto il bordo, come nel percorso dei gusci:
            // vicino alla tangenza il solve non deve alternare rango pieno
            // e rango ridotto durante il fit della stessa curva.
            bool stabilize = false;
            if (used.size() == 2) for (int k = 0; k <= 16 && !stabilize; ++k) {
                const double t = edge.range.lo+edge.range.length()*k/16.;
                const Vec3 a = faceNormal(body,body.finFace(used[0]),body.fin(used[0]).pcurve->point(t));
                const Vec3 b = faceNormal(body,body.finFace(used[1]),body.fin(used[1]).pcurve->point(t));
                stabilize = norm(cross(a,b)) < kSeamAngularStabilization;
            }
            const Vec3 startDelta = model.points[std::size_t(raw.start)] - f(edge.range.lo);
            const Vec3 endDelta = model.points[std::size_t(raw.end)] - f(edge.range.hi);
            f = [&, original = f, used, range = edge.range, startDelta, endDelta, stabilize](double t) {
                const double fraction = (t - range.lo) / range.length();
                Vec3 point = original(t) + (1.0 - fraction) * startDelta + fraction * endDelta;
                std::vector<SeamSurface> incident;
                for (FinId u : used) {
                    const Face &sourceFace = body.face(body.finFace(u));
                    incident.push_back({sourceFace.surface, body.fin(u).pcurve->point(t), sourceFace.sense ? distanceValue : -distanceValue});
                }
                if (used.size() == 2) {
                    // Fissa la sezione trasversale durante Newton: vicino
                    // alla tangenza l'intersezione non deve scorrere sul bordo.
                    const Vec3 tangent = normalized(body.edge(body.fin(used.front()).edge).curve->derivative(t));
                    const Vec3 axis = std::fabs(tangent.x()) < 0.8 ? Vec3(1,0,0) : Vec3(0,1,0);
                    incident.push_back({std::make_shared<Plane>(Frame3(point, tangent, axis)), Vec2()});
                }
                return stabilize
                    ? tolerantSeamPoint(point,std::move(incident),seamTolerance,seamReach,
                                        .01*kSeamAngularStabilization*kSeamAngularStabilization)
                    : seamPoint(point,std::move(incident),seamTolerance,seamReach);
            };
        }
        raw.hasRange = true;
        raw.range = edge.range;
        // With plane supports the summed normal is constant on the whole
        // edge. This geometric fact authorizes a translation, independently
        // of the source curve's degree or its representation.
        const Curve<3> *basis = edge.curve.get();
        while (basis->type() == CurveType::Trimmed)
            basis = static_cast<const TrimmedCurve<3> *>(basis)->basis().get();
        const auto equalDirection = [](const Vec3 &a, const Vec3 &b) {
            return (a.x() == b.x() && a.y() == b.y() && a.z() == b.z())
                || (a.x() == -b.x() && a.y() == -b.y() && a.z() == -b.z());
        };
        const bool constantNormal = !trimSeams && std::all_of(used.begin(), used.end(), [&](FinId u) {
            const auto &support = *body.face(body.finFace(u)).surface;
            if (support.type() == SurfaceType::Plane) return true;
            return support.type() == SurfaceType::Cylinder && body.fin(u).pcurveTolerance == 0.0
                && basis->type() == CurveType::Line
                && equalDirection(static_cast<const Line<3> &>(*basis).direction(),
                                  static_cast<const CylindricalSurface &>(support).frame().zDir());
        });
        if (constantNormal) {
            const Vec3 shift = f(edge.range.lo) - edge.curve->point(edge.range.lo);
            raw.curve = transformCurve(edge.curve, Transform3::translation(shift));
        } else if (!trimSeams && used.size() == 1 && basis->type() == CurveType::Circle) {
            const Face &face = body.face(body.finFace(used.front()));
            if (face.surface->type() == SurfaceType::Cylinder) {
                const auto &cylinder = static_cast<const CylindricalSurface &>(*face.surface);
                const auto &circle = static_cast<const Circle<3> &>(*basis);
                const double padding = circleConstructionRoundoff(circle, cylinder.frame().origin(), distanceValue);
                // P(C-O)+r*P(e) differs from r*e by <=delta for every
                // angle. Normalized radial directions differ by at most
                // 2*delta/(r-delta); this also proves a nonzero denominator.
                // The fin contract bounds S(pcurve(t))-curve(t) in 3D;
                // include that whole-domain error in the radial bound.
                const double delta = norm(cross(circle.center() - cylinder.frame().origin(), cylinder.frame().zDir()))
                    + circle.radius() * circleAxialError(circle, cylinder.frame().zDir()) + padding
                    + body.fin(used.front()).pcurveTolerance;
                const double error = delta < circle.radius()
                    ? 2.0 * std::fabs(distanceValue) * delta / (circle.radius() - delta) + padding
                    : std::numeric_limits<double>::infinity();
                if (error <= 0.01 * tolerance) {
                    const double radius = circle.radius() + (face.sense ? distanceValue : -distanceValue);
                    raw.curve = std::make_shared<Circle<3>>(circle.center(), circle.xAxis(), circle.yAxis(), radius);
                }
            }
        }
        model.edges.push_back(raw);
        // La curva si calcola dopo, in parallelo con le altre.
        if (!raw.curve) {
            detail::SurfaceCurveFitData certificate;
            if (!trimSeams && used.size() == 1) {
                const auto &originalFace = body.face(body.finFace(used.front()));
                if (originalFace.surface->type() == SurfaceType::Extrusion)
                    certificate = detail::extrusionEdgeOffsetErrorBound(edge.curve, originalFace.surface,
                        body.fin(used.front()).pcurve, edge.range, originalFace.sense ? distanceValue : -distanceValue);
            }
            curveJobs.push_back({int(model.edges.size()) - 1, edge.curve, edge.range, f, breaks, {}, std::move(certificate)});
        }
        return rawEdge[key] = int(model.edges.size()) - 1;
    };
    std::vector<FaceId> faceSources;
    for (int index : selected) {
        const Face &face = body.face(FaceId{index});
        detail::RawFace raw;
        raw.surface = offsets.at(index);
        raw.sense = face.sense;
        for (LoopId l : face.loops) {
            std::vector<detail::RawFin> loop;
            for (FinId finId : body.loopFins(l)) {
                // L'SP-curve della faccia di partenza: la superficie a distanza
                // ha gli stessi parametri (u, v), cosi' assembleBody non proietta.
                const Fin &fin = body.fin(finId);
                // Solo se i suoi (u, v) stanno nel dominio della superficie nuova
                // (che puo' coprire solo la finestra della faccia, senza periodo).
                const Surface &target = *raw.surface;
                const Edge &edge = body.edge(fin.edge);
                bool inside = true;
                for (int k = 0; k <= 8 && inside; ++k) {
                    const Vec2 uv = fin.pcurve->point(edge.range.lo + edge.range.length() * k / 8.0);
                    for (int d = 0; d < 2 && inside; ++d) {
                        const bool periodic = d == 0 ? target.isUPeriodic() : target.isVPeriodic();
                        const Interval domain = d == 0 ? target.uDomain() : target.vDomain();
                        if (periodic || !domain.isFinite()) continue;
                        // Le SP-curve dei file escono un poco dal dominio (dati tolleranti):
                        // li' la superficie nuova si prolunga, e lo scarto misurato va nella
                        // tolleranza dell'edge.
                        const double slack = 1e-6 * domain.length();
                        inside = uv[d] >= domain.lo - slack && uv[d] <= domain.hi + slack;
                    }
                }
                if (inside && !trimSeams) loop.push_back({rawEdgeOf(finId), fin.sense, fin.pcurve, fin.pcurveTolerance + 2.0 * tolerance});
                else loop.push_back({rawEdgeOf(finId), fin.sense});
            }
            if (!loop.empty()) raw.loops.push_back(std::move(loop));
        }
        model.faces.push_back(std::move(raw));
        faceSources.push_back(FaceId(index));
    }
    parallelFor(curveJobs.size(), threadCount(0), [&](std::size_t k) {
        CurveJob &job = curveJobs[k];
        try {
            model.edges[std::size_t(job.edge)].curve = offsetCurve(job.curve, job.range, job.offset, job.breaks, tolerance, job.certificate);
        } catch (const std::exception &e) {
            job.failure = e.what();
        }
    });
    for (const CurveJob &job : curveJobs)
        if (!job.failure.empty())
            throw std::domain_error("bordo " + std::to_string(job.edge + 1) + ": " + job.failure
                + (trimSeams ? "; ridurre la distanza o disattivare Mantieni la cucitura" : ""));
    std::vector<PlanePCurveContract> planeContracts;
    if (trimSeams) {
        // Le nuove SP-curve seguono il ramo UV originale anche sulle spline
        // prolungate: la proiezione globale puo' scegliere un minimo sul bordo
        // del vecchio dominio o un ramo diverso del loft.
        std::size_t faceIndex = 0;
        for (int index : selected) {
            auto &raw = model.faces[faceIndex++];
            Interval ur = raw.surface->uDomain(), vr = raw.surface->vDomain();
            std::size_t loopIndex = 0;
            for (LoopId l : body.face(FaceId{index}).loops) {
                std::size_t finIndex = 0;
                for (FinId finId : body.loopFins(l)) {
                    const Fin &fin = body.fin(finId);
                    auto &rawFin = raw.loops[loopIndex][finIndex++];
                    const auto &edge = model.edges[std::size_t(rawFin.edge)];
                    const auto uvAt = [&](double t) {
                        const Vec2 uv = projectLocal(*raw.surface, edge.curve->point(t), fin.pcurve->point(t));
                        return Vec3(uv.x(), uv.y(), 0);
                    };
                    const auto planeData=detail::planePCurveErrorBound(edge.curve,raw.surface,edge.range);
                    double rate = 1.0;
                    for (int k = 0; !planeData.projection && k <= 16; ++k) {
                        const double t = edge.range.lo + edge.range.length() * k / 16.0;
                        const Vec3 uv = uvAt(t);
                        Vec3 jet[4];
                        raw.surface->evaluate(uv.x(), uv.y(), 1, jet);
                        rate = std::max({rate, norm(jet[Surface::derivativeIndex(1, 0, 1)]), norm(jet[Surface::derivativeIndex(0, 1, 1)])});
                        ur.lo = std::min(ur.lo, uv.x()), ur.hi = std::max(ur.hi, uv.x());
                        vr.lo = std::min(vr.lo, uv.y()), vr.hi = std::max(vr.hi, uv.y());
                    }
                    auto breaks=fin.pcurve->breakpoints(edge.range);
                    breaks.insert(breaks.end(),planeData.breaks.begin(),planeData.breaks.end());
                    const auto fitted = planeData.projection
                        ? fitPlanePCurveCertified(uvAt,edge.range,breaks,0.1*tolerance,planeData.projection)
                        : fitCurve(uvAt, edge.range, breaks, 0.1 * tolerance / rate);
                    std::vector<Vec2> poles;
                    for (const Vec3 &p : fitted->poles()) poles.emplace_back(p.x(), p.y());
                    rawFin.pcurve = std::make_shared<BSplineCurve<2>>(fitted->degree(), fitted->knots(), poles);
                    rawFin.pcurveTolerance = fin.pcurveTolerance + 10.0 * tolerance;
                    if(planeData.residual) {
                        requirePlanePCurve(rawFin.pcurve,edge.range,planeData.residual,rawFin.pcurveTolerance);
                        planeContracts.push_back({int(faceIndex-1),rawFin.edge,rawFin.pcurveTolerance});
                    }
                    for (int k = 0; k <= 64; ++k) {
                        const double t = edge.range.lo + edge.range.length() * k / 64.0;
                        const Vec2 uv = rawFin.pcurve->point(t);
                        if (distance(raw.surface->point(uv.x(), uv.y()), edge.curve->point(t)) > rawFin.pcurveTolerance)
                            throw std::domain_error("offset: bordo rifilato fuori tolleranza; ridurre la distanza o disattivare Mantieni la cucitura");
                    }
                }
                ++loopIndex;
            }
            if (raw.surface->type() == SurfaceType::BSpline)
                raw.surface = std::make_shared<BSplineSurface>(extendBSplineSurface(
                    static_cast<const BSplineSurface &>(*raw.surface), ur, vr));
        }
        result.sharpEdges = 0;
    }
    if (!collapsedRails.empty()) {
        const auto rawRail = [&](EdgeId source) {
            const auto &uses = edges.at(source.index).fins;
            if (uses.size() != 1)
                throw std::domain_error("offset: appoggio del raccordo collassato ambiguo");
            return rawEdge.at({source.index, body.finFace(uses.front()).index});
        };
        std::vector<std::pair<int, int>> pairs;
        pairs.reserve(collapsedRails.size());
        for (const auto &[a, b] : collapsedRails) pairs.emplace_back(rawRail(a), rawRail(b));
        detail::sewModel(model, linearResolution(), pairs);
    }
    edgeTimer.reset();
    detail::AssemblyMap emitted;
    const bool certified = !planeContracts.empty() || std::any_of(curveJobs.begin(), curveJobs.end(), [](const CurveJob &job) { return bool(job.certificate.bound); });
    {
        const detail::PhaseTimer timer("offset: assemblaggio");
        result.body = detail::assembleBody(model, false, &result.notes, (certified || exposedRails || retainBoundary) ? &emitted : nullptr);
    }
    for (const auto &job : curveJobs) if (job.certificate.bound) {
        cancellationPoint();
        if (job.edge < 0 || std::size_t(job.edge) >= emitted.edges.size() || !emitted.edges[job.edge].valid())
            throw std::domain_error("offset: provenienza del bordo certificato persa nell'assemblaggio");
        const auto &actual = result.body.edge(emitted.edges[job.edge]);
        if (actual.range.lo != job.range.lo || actual.range.hi != job.range.hi)
            throw std::domain_error("offset: parametro del bordo certificato modificato nell'assemblaggio");
        requireCertifiedOffsetCurve(actual.curve, actual.range, job.certificate, tolerance);
    }
    requireEmittedPlanePCurves(model,result.body,emitted,planeContracts,tolerance);
    if (exposedRails) {
        std::vector<EdgeId> mapped;
        for (EdgeId source : *exposedRails) {
            const auto &uses = edges.at(source.index).fins;
            if (uses.size() != 1)
                throw std::domain_error("offset: bordo esposto del raccordo ambiguo");
            const auto edge = emitted.edges.at(rawEdge.at({source.index, body.finFace(uses.front()).index}));
            if (!edge.valid() || !result.body.isLaminar(edge))
                throw std::domain_error("offset: bordo esposto del raccordo perso nell'assemblaggio");
            mapped.push_back(edge);
        }
        *emittedRails = std::move(mapped);
    }
    result.history = offsetFaceHistory(input, result.body, faceSources);
    if (retainBoundary) {
        for (const auto &[source, raw] : rawEdge) {
            const EdgeId edge = emitted.edges.at(raw);
            if (edges.at(source.first).fins.size() == 1 && edge.valid() && result.body.isLaminar(edge))
                result.history.declareOrigins(EntityKind::Edge, edge.index,
                    {{0, EntityKind::Edge, source.first, HistoryRelation::Modified}});
        }
    }
    for (ShellId s : result.body.shells()) {
        (void)s;
        ++result.shells;
    }
    return result;
}

OffsetResult offsetFaces(const Body &body, const std::vector<FaceId> &faces, double distance, double tolerance,
                         bool preserveSeams, double joinAngle) {
    try {
        return offsetFacesImpl(body, faces, distance, tolerance, preserveSeams, joinAngle, {});
    } catch (const OffsetCurvatureError &) {
        const auto all = body.faces();
        const auto boundaryCount = [](const Body &sheet) {
            const auto edges = sheet.edges();
            return std::count_if(edges.begin(), edges.end(), [&](EdgeId edge) { return sheet.isLaminar(edge); });
        };
        if (!preserveSeams || !body.isSheet() || faces.size() != all.size() ||
            !std::all_of(all.begin(), all.end(), [&](FaceId face) {
                return std::find(faces.begin(), faces.end(), face) != faces.end();
            }) || boundaryCount(body) == 0)
            throw;
        try {
            Body sheet = body;
            if (computePCurves(sheet) > 0)
                throw std::domain_error("offset: SP-curve non calcolabili");
            std::optional<OffsetResult> recovered;
            const auto collapse = detail::findPlanarBlendCollapse(sheet, distance);
            if (!collapse.rails.empty()) {
                recovered = detail::offsetWithCollapsedRails(sheet, collapse.faces, distance, tolerance, joinAngle, collapse.rails);
            } else {
                const auto trim = detail::findPlanarBlendTrim(sheet, distance);
                if (trim.support.valid())
                    recovered = detail::offsetWithPlanarBlendTrim(sheet, trim, distance, tolerance, tolerance, joinAngle);
            }
            if (recovered && recovered->body.shells().size() == body.shells().size() &&
                boundaryCount(recovered->body) == boundaryCount(body) && checkBody(recovered->body, {true, true}).empty())
                return std::move(*recovered);
        } catch (const std::domain_error &) {
            // Mantieni la localizzazione dell'errore originale se il recupero non si chiude.
        }
        throw;
    }
}

OffsetResult detail::offsetWithCollapsedRails(const Body &body, const std::vector<FaceId> &faces, double distance,
                                              double tolerance, double joinAngle,
                                              const std::vector<std::pair<EdgeId, EdgeId>> &rails) {
    return offsetFacesImpl(body, faces, distance, tolerance, false, joinAngle, rails);
}

OffsetResult detail::offsetWithExposedRails(const Body &body, const std::vector<FaceId> &faces, double distance,
                                           double tolerance, double joinAngle, const std::vector<EdgeId> &rails,
                                           std::vector<EdgeId> &emittedRails) {
    return offsetFacesImpl(body, faces, distance, tolerance, false, joinAngle, {}, &rails, &emittedRails);
}

// Offset con intersezione dei supporti e contrazione dei raccordi collassati.
// Per un inviluppo di sfere la normale passa per il centro dell'arco
// trasversale. Il fit longitudinale dei raccordi può avere piccolissimi
// salti di derivata ai nodi tripli: raffinando il fit di S+dN a UV fissi
// si inseguirebbe il salto. Ricostruiamo invece le sezioni concentriche.
// Solo per la cucitura, dove le curve UV vengono ricalcolate sul risultato.
std::shared_ptr<const BSplineSurface> detail::circularSectionOffset(const BSplineSurface &source, double d, double tolerance) {
    if (source.uDegree() != 3 || source.vDegree() != 2 || source.vPoleCount() != 3 ||
        !source.isRational() || source.isUPeriodic() || source.isVPeriodic() || d == 0.) return {};
    const auto vd = source.vDomain();
    const auto us = source.uBreakpoints(source.uDomain());
    const double middle = .5 * (vd.lo + vd.hi);
    const Vec3 origin = source.pole(0, 0);
    std::vector<Vec3> poles;
    std::vector<double> weights, knots(4, us.front());
    double radius = 0., sign = 0.;
    for (std::size_t i = 1; i < us.size(); ++i) {
        cancellationPoint();
        Vec3 points[4][3];
        double w[4][3];
        for (int k = 0; k < 4; ++k) {
            const double u = k == 3 ? us[i] : us[i-1] + (us[i] - us[i-1]) * k / 3.;
            const auto arc = source.uIsoCurve(u);
            if (!arc.isClamped()) return {};
            const Vec3 m = arc.point(middle);
            const Vec3 h = .5 * (arc.poles()[0] + arc.poles()[2]), q = m - h;
            if (norm(q) <= tolerance) return {};
            const Vec3 center = h + .5 * (1. - squaredNorm(arc.poles()[0] - h) / squaredNorm(q)) * q;
            const double r = distance(center, m);
            if (radius == 0.) {
                radius = r;
                sign = dot(m - center, source.normal(u, middle)) > 0. ? 1. : -1.;
            }
            if (!(r > tolerance && r + sign * d > tolerance) || std::abs(r - radius) > tolerance) return {};
            for (double v : {vd.lo, vd.lo + .25 * vd.length(), vd.lo + .75 * vd.length(), vd.hi})
                if (std::abs(distance(center, arc.point(v)) - r) > tolerance) return {};
            for (int j = 0; j < 3; ++j) {
                w[k][j] = arc.weight(j);
                const auto p = arc.poles()[j];
                points[k][j] = w[k][j] * ((p - origin) + (sign * d / r) * (p - center));
            }
        }
        // Inversione della base di Bernstein cubica a 0, 1/3, 2/3, 1
        // in coordinate omogenee. La sezione al nodo si conserva una volta.
        for (int k = i == 1 ? 0 : 1; k < 4; ++k) for (int j = 0; j < 3; ++j) {
            const auto coefficient = [&](const auto &x) {
                if (k == 0 || k == 3) return x[k][j];
                const int start = k == 1 ? 0 : 3;
                return (-5.*x[start][j] + 18.*x[k][j] - 9.*x[3-k][j] + 2.*x[3-start][j]) / 6.;
            };
            const double weight = coefficient(w);
            if (!(weight > 0.)) return {};
            poles.push_back(origin + coefficient(points) / weight);
            weights.push_back(weight);
        }
        knots.insert(knots.end(), 3, us[i]);
    }
    knots.push_back(us.back());
    auto result = std::make_shared<BSplineSurface>(3, 2, knots, source.vKnots(), int(knots.size()) - 4, 3,
                                                   std::move(poles), std::move(weights));
    // Verifica campionata per campata, inclusi i due lati dei nodi.
    // Una sezione circolare da sola non garantisce un inviluppo. Richiedi
    // il verso, la distanza e l'appartenenza dell'offset normale al ramo locale.
    for (std::size_t i = 1; i < us.size(); ++i) {
        cancellationPoint();
        for (double u : {us[i-1], us[i-1] + .25*(us[i]-us[i-1]), .5*(us[i]+us[i-1]),
                         us[i-1] + .75*(us[i]-us[i-1]), std::nextafter(us[i], us[i-1]), us[i]}) {
            for (double y : {0., .25, .5, .75, 1.}) {
                const double v = vd.lo + y * vd.length();
                const auto p = source.point(u, v), n = source.normal(u, v), shifted = result->point(u, v);
                if (std::abs(distance(shifted,p) - std::abs(d)) > tolerance ||
                    dot(shifted-p,n) / d < 1. - 1e-9 || dot(n,result->normal(u,v)) <= 0.) return {};
                const auto exact = p + d * n;
                if (distance(shifted, exact) <= tolerance) continue;
                const auto uv = projectLocal(*result, exact, {u,v});
                if (distance(result->point(uv.x(), uv.y()), exact) > tolerance) return {};
            }
        }
    }
    return result;
}

// Dopo la contrazione delle due generatrici la loro intersezione è
// uno spigolo vivo. Se il cono si annulla solo per parte dell'altezza,
// reinserire il triangolo fra apice e sezione circolare residua.
static bool trimConeTip(detail::RawModel &model, int rail, const ConicalSurface &cone,
                        double thickness, double tolerance) {
    const auto &basis = cone.frame();
    const Vec3 z = basis.zDir();
    const double a = cone.semiAngle();
    const auto &ridge = model.edges.at(rail);
    const auto height = [&](int v) { return dot(model.points.at(v)-basis.origin(),z); };
    const auto radius = [&](int v) {
        return cone.referenceRadius()+height(v)*std::tan(a)-thickness/std::cos(a);
    };
    int corner = ridge.start, opposite = ridge.end;
    if (radius(corner)<radius(opposite)) std::swap(corner,opposite);
    const double r = radius(corner);
    if (r<=tolerance) return false;
    const auto require = [](bool ok) {
        if (!ok) throw std::domain_error("offset: raccordo conico parzialmente collassato fuori dal vertice di appoggio");
    };
    // Quando l'apertura elimina il cilindro trasversale, anche la
    // diagonale comune si contrae. Se il cono sopravvive su entrambe
    // le basi, riaprire lo spigolo su tutta la sua lunghezza.
    if (radius(opposite)>tolerance && ridge.curve->type()==CurveType::Line) {
        const int ends[]{ridge.start,ridge.end};
        std::map<int,int> contact[2];
        std::vector<detail::RawFin> contour;
        const auto axisAt = [&](int v) { return basis.origin()+height(v)*z; };
        for (auto &face : model.faces) for (auto &loop : face.loops) {
            for (int i=0;i<int(loop.size());++i) {
                auto &fin=loop[i];
                if (fin.edge!=rail) continue;
                require(face.surface->type()==SurfaceType::Plane && contour.size()<2);
                const auto n=(face.sense ? 1. : -1.)*face.surface->normal(0,0);
                const auto radial=n-dot(n,z)*z;
                require(norm(radial)>angularResolution());
                const auto u=normalized(radial);
                require(distance(n,std::cos(a)*u-std::sin(a)*z)<=angularResolution());
                int v[2];
                for (int j : {0,1}) {
                    const int end=ends[j];
                    const int id=loop[(i+(int(fin.sense)==j ? 1 : int(loop.size())-1))%loop.size()].edge;
                    auto &e=model.edges.at(id);
                    require(e.curve->type()==CurveType::Line && (e.start==end || e.end==end));
                    const auto &line=static_cast<const Line<3>&>(*e.curve);
                    const auto p=axisAt(end)+radius(end)*u;
                    const double t=dot(p-line.origin(),line.direction());
                    require(distance(p,line.point(t))<=tolerance && t>e.range.lo+tolerance && t<e.range.hi-tolerance);
                    v[j]=int(model.points.size());
                    model.points.push_back(p);
                    contact[j][id]=v[j];
                    if (e.start==end) { e.start=v[j]; e.range.lo=t; }
                    else { e.end=v[j]; e.range.hi=t; }
                }
                const auto p=model.points[v[0]], d=model.points[v[1]]-p;
                const int id=contour.empty() ? rail : int(model.edges.size());
                if (id!=rail) model.edges.emplace_back();
                model.edges[id]={v[0],v[1],std::make_shared<Line<3>>(p,d),true,{0.,norm(d)}};
                fin=detail::RawFin(id,fin.sense);
                contour.emplace_back(id,!fin.sense);
            }
        }
        require(contour.size()==2 && contour[0].sense!=contour[1].sense);
        for (int j : {0,1}) {
            bool found=false;
            for (auto &face : model.faces) for (auto &loop : face.loops) {
                for (int i=0;i<int(loop.size());++i) {
                    const int e=loop[i].edge, next=loop[(i+1)%loop.size()].edge;
                    if (!contact[j].count(e) || !contact[j].count(next)) continue;
                    require(!found && face.surface->type()==SurfaceType::Plane &&
                            norm(cross(face.surface->normal(0,0),z))<=angularResolution());
                    found=true;
                    const int first=contact[j].at(e), last=contact[j].at(next);
                    const auto center=axisAt(ends[j]), x=normalized(model.points[first]-center);
                    const auto q=model.points[last]-center;
                    const auto y=dot(cross(z,x),q)>0. ? cross(z,x) : -cross(z,x);
                    const double angle=std::atan2(dot(q,y),dot(q,x));
                    require(angle>angularResolution() && angle<kPi);
                    const int id=int(model.edges.size());
                    model.edges.push_back({first,last,std::make_shared<Circle<3>>(center,x,y,radius(ends[j])),true,{0.,angle}});
                    loop.emplace(loop.begin()+i+1,id,true);
                    contour.emplace_back(id,false);
                    break;
                }
            }
            require(found);
        }
        // Generatrice, arco sulla base di arrivo, ritorno, arco di partenza.
        if (contour[0].sense) std::swap(contour[2],contour[3]);
        std::swap(contour[1],contour[2]);
        auto surface=std::make_shared<ConicalSurface>(Frame3(axisAt(corner),z,basis.xDir()),a,r);
        model.faces.push_back({surface,true,{contour}});
        return true;
    }
    require(radius(opposite)<-tolerance && ridge.curve->type()==CurveType::Line);
    const Vec3 center = basis.origin()+height(corner)*z;
    const Vec3 tip = center-(r/std::tan(a))*z;
    struct Cut { int face, loop, after, first, last; };
    std::vector<Cut> cuts;
    std::map<int, Vec3> contact{{rail,tip}};
    for (int i=0; i<int(model.faces.size()); ++i) {
        const auto &face = model.faces[i];
        for (int j=0; j<int(face.loops.size()); ++j) {
            const auto &loop = face.loops[j];
            for (int k=0; k<int(loop.size()); ++k) {
                const auto &fin = loop[k];
                const auto &edge = model.edges.at(fin.edge);
                if ((fin.sense ? edge.end : edge.start)!=corner) continue;
                require(face.surface->type()==SurfaceType::Plane);
                const int next = loop[(k+1)%loop.size()].edge;
                cuts.push_back({i,j,k,fin.edge,next});
                const Vec3 n = (face.sense ? 1. : -1.)*face.surface->normal(0,0);
                if (fin.edge==rail || next==rail) {
                    const auto projection = n-dot(n,z)*z;
                    require(norm(projection)>angularResolution());
                    const Vec3 radial = normalized(projection);
                    require(norm(n-(std::cos(a)*radial-std::sin(a)*z))<=angularResolution());
                    contact[fin.edge==rail ? next : fin.edge] = center+r*radial;
                } else require(norm(cross(n,z))<=angularResolution());
            }
        }
    }
    require(cuts.size()==3 && contact.size()==3);
    std::map<int,int> vertices;
    for (const auto &[id,p] : contact) {
        auto &edge = model.edges.at(id);
        require(edge.curve->type()==CurveType::Line);
        const auto &line = static_cast<const Line<3> &>(*edge.curve);
        const double t = dot(p-line.origin(),line.direction());
        require(distance(p,line.point(t))<=tolerance && t>edge.range.lo+tolerance && t<edge.range.hi-tolerance);
        const int v = vertices[id] = id==rail ? corner : int(model.points.size());
        if (id==rail) model.points[corner] = p;
        else model.points.push_back(p);
        if (edge.start==corner) { edge.start=v; edge.range.lo=t; }
        else { require(edge.end==corner); edge.end=v; edge.range.hi=t; }
    }
    std::vector<detail::RawFin> contour;
    for (const auto &cut : cuts) {
        auto &loop = model.faces[cut.face].loops[cut.loop];
        const int i = vertices.at(cut.first), j = vertices.at(cut.last);
        const auto &p = model.points[i], &q = model.points[j];
        const int id = int(model.edges.size());
        if (i==corner || j==corner)
            model.edges.push_back({i,j,std::make_shared<Line<3>>(p,q-p),true,{0.,distance(p,q)}});
        else {
            const auto x = normalized(p-center);
            auto y = cross(z,x);
            if (dot(y,q-center)<0.) y = -y;
            const double arc = std::atan2(dot(q-center,y),dot(q-center,x));
            require(arc>angularResolution() && arc<kPi);
            model.edges.push_back({i,j,std::make_shared<Circle<3>>(center,x,y,r),true,{0.,arc}});
        }
        loop.insert(loop.begin()+cut.after+1,detail::RawFin(id,true));
        contour.emplace_back(id,false);
    }
    if (model.edges[contour[0].edge].start!=model.edges[contour[1].edge].end)
        std::swap(contour[1],contour[2]);
    for (int i=0; i<3; ++i)
        require(model.edges[contour[i].edge].start==model.edges[contour[(i+1)%3].edge].end);
    auto surface = std::make_shared<ConicalSurface>(Frame3(center,z,basis.xDir()),a,r);
    model.faces.push_back({surface,true,{contour}});
    return true;
}

// Il piano comune si riconosce dalle due generatrici incidenti.
// Dall'altro lato possono esserci quattro facce sullo stesso vertice
// oppure due vertici collegati da un arco di arresto.
struct MixedCorner {
    VertexId start, end;
    FaceId side, cap, back;
    FinId vertical, horizontal;
    EdgeId previous;
};

static std::optional<MixedCorner> mixedCorner(const Body &body, EdgeId edge, FinId axial, FinId transverse) {
    const auto adjacent = [&](FinId id, VertexId p) {
        const auto &f = body.fin(id);
        return f.vertex==p ? f.previous : f.next;
    };
    const auto across = [&](FinId f) { return body.finFace(body.otherFin(f)); };
    auto start = body.edgeStart(edge), end = body.edgeEnd(edge);
    const auto common = [&](VertexId p) { return across(adjacent(axial,p))==across(adjacent(transverse,p)); };
    // Un arco di arresto molto corto può essere rappresentato da un
    // segmento. Solo la generatrice ha la direzione dell'asse del
    // cilindro. Verificarla a entrambe le estremità prima di scegliere
    // il fianco comune e sostituire il vecchio arresto.
    const auto generator = [&](FinId id) {
        const auto &edge=body.edge(body.fin(id).edge);
        if (edge.curve->type()!=CurveType::Line) return false;
        const auto *cylinder=dynamic_cast<const CylindricalSurface*>(body.face(body.finFace(id)).surface.get());
        if (!cylinder) return true;
        const auto d=edge.curve->derivative(edge.range.lo);
        return norm(cross(d,cylinder->frame().zDir()))<=angularResolution()*norm(d);
    };
    const auto tangentEnd = [&](VertexId p) {
        return common(p) && generator(adjacent(axial,p)) && generator(adjacent(transverse,p));
    };
    if (!tangentEnd(start)) std::swap(start,end);
    if (!tangentEnd(start)) return {};
    const auto side = across(adjacent(axial,start));
    auto vertical = adjacent(axial,end), horizontal = adjacent(transverse,end);
    // Sugli angoli obliqui può già esistere un tratto di arresto.
    // Ritrova i due appoggi oltre l'arco. Lo si sostituirà anche se
    // il nuovo ramo termina sul piano opposto a quello precedente.
    EdgeId previous;
    if (common(end)) {
        if (generator(vertical)==generator(horizontal)) return {};
        auto &arc = generator(vertical) ? horizontal : vertical;
        previous = body.fin(arc).edge;
        const auto &fin = body.fin(arc);
        arc = fin.vertex==end ? fin.next : fin.previous;
        if (!generator(arc)) return {};
    }
    const auto cap = across(horizontal), back = across(vertical);
    if (!generator(vertical) || !generator(horizontal)) return {};
    return MixedCorner{start,end,side,cap,back,vertical,horizontal,previous};
}

// Due raccordi dello stesso verso con piano tangente comune. Il vertice opposto
// si separa quando le generatrici non incontrano più lo spigolo dei
// piani nello stesso punto. Si prolunga il supporto che arriva per primo.
struct MixedTrim {
    int start, end, rail;
    EdgeId previous;
    Vec3 corner, contact, stop;
    CurvePtr<3> seam, arc;
    Interval range;
};

static std::optional<MixedTrim> mixedSupports(const Body &body, const FaceOffset &v, const FaceOffset &h,
                                               const MixedCorner &data, bool forward,
                                               const std::map<int,FaceOffset> &specs, double tolerance) {
    if (!v.replacement || v.replacement->type()!=SurfaceType::Cone ||
        !h.replacement || h.replacement->type()!=SurfaceType::Cylinder ||
        body.face(v.face).sense!=body.face(h.face).sense) return {};
    const auto &cone = static_cast<const ConicalSurface &>(*v.replacement);
    const auto &cylinder = static_cast<const CylindricalSurface &>(*h.replacement);
    const auto &[start,end,side,cap,back,vertical,horizontal,previous] = data;
    const auto plane = [&](FaceId id) -> const Plane * {
        const auto &spec = specs.at(id.index);
        if (spec.distance!=0. || spec.collapse) return nullptr;
        return dynamic_cast<const Plane *>((spec.replacement ? spec.replacement : body.face(id).surface).get());
    };
    if (!plane(side) || !plane(cap) || !plane(back)) return {};
    const auto normal = [&](FaceId id) { return plane(id)->frame().zDir()*(body.face(id).sense==body.face(v.face).sense ? 1. : -1.); };
    // Terna locale. z punta alla base, x e y sono le normali
    // trasverse dei due fianchi prima dell'inclinazione.
    const auto z = normal(cap), axis = cone.frame().zDir(), u = cylinder.frame().zDir();
    if (norm(cross(z,axis))>angularResolution() || std::abs(dot(z,u))>angularResolution()) return {};
    const auto y = dot(u,normal(back))>0. ? u : -u;
    const auto x = normalized(cross(y,z)) * (dot(cross(y,z),normal(side))>0. ? 1. : -1.);
    const double a = dot(axis,z)>0. ? -cone.semiAngle() : cone.semiAngle();
    const double c = std::cos(a), s = std::sin(a);
    if (c<=angularResolution() || distance(normal(side),c*x+s*z)>angularResolution()) return {};
    const auto radial = (normal(back)-s*z)/c;
    const double m = dot(radial,x), n = dot(radial,y);
    if (n<=kSeamAngularStabilization || std::abs(norm(radial)-1.)>angularResolution() ||
        std::abs(dot(radial,z))>angularResolution()) return {};
    const auto base = cone.frame().origin();
    const auto center = cylinder.frame().origin()-base;
    const double r = cylinder.radius(), R = cone.referenceRadius();
    const double dx = dot(center,x), dz = dot(center,z);
    const auto level = [&](FaceId f) { return dot(plane(f)->frame().origin()-base,normal(f)); };
    if (std::abs(level(side)-R*c)>tolerance || std::abs(level(back)-R*c)>tolerance ||
        std::abs(dx*c+dz*s+r-R*c)>tolerance || std::abs(level(cap)-dz-r)>tolerance ||
        dx<=-r*c+tolerance) return {};
    // Sezione del cilindro, x = dx + r cos(t). Sul cono
    // y² = (rho-x)(rho+x). Il semiangolo evita di sottrarre
    // due valori quasi uguali alla partenza tangente.
    // L'ultima sezione utile raggiunge la base oppure la
    // generatrice sul secondo fianco (x = m*rho).
    const double radius = R-(dz+r)*s/c;
    if (std::abs(dx-m*radius)<=tolerance) return {};
    const bool onCap = dx>m*radius;
    const double cosine = (m*(R*c-dz*s)-c*dx)/(r*std::hypot(c,m*s));
    if (!onCap && std::abs(cosine)>1.) return {};
    const double last = onCap ? .5*kPi : std::atan2(m*s,c)+std::acos(cosine);
    if (last>.5*kPi+angularResolution()) return {};
    if (last<=a+angularResolution()) return {};
    const auto at = [&](double t) {
        const double half = std::sin(.5*(t-a));
        const double h = dz+r*std::sin(t), d = dx+r*std::cos(t);
        const double rho = R-h*s/c;
        if (rho<=tolerance || rho+d<=0.) throw std::domain_error("sformo: il raccordo raggiunge l'apice del cono");
        return base+d*x+h*z+(half*std::sqrt(2.*r*(rho+d)/c))*y;
    };
    const auto stop = at(last);
    const Vec3 corner = base+(dz+r)*z+(onCap ? radius*radial : dx*x+((radius-m*dx)/n)*y);
    Interval range;
    CurvePtr<3> arc;
    if (onCap) {
        const auto origin = base+(dz+r)*z;
        const auto along = n*x-m*y;
        const double sweep = std::atan2(dot(stop-origin,along),dot(stop-origin,radial));
        if (sweep<=angularResolution()) return {};
        range = {0.,sweep};
        arc = std::make_shared<Circle<3>>(origin,radial,along,radius);
    } else arc = roundTrim(cylinder,*plane(back),corner,stop,tolerance,range);
    if (!arc || distance(arc->point(range.hi),stop)>tolerance) return {};
    const auto seam = fitCurve([&](double t) { return at(a+(last-a)*(forward ? t : 1.-t)); },
                               {0.,1.},{},.1*tolerance);
    return MixedTrim{start.index,end.index,body.fin(onCap ? horizontal : vertical).edge.index,
                     previous,corner,at(a),stop,seam,arc,range};
}

static std::optional<MixedTrim> mixedTrim(const Body &body, EdgeId edge, FinId axial, FinId transverse,
                                          const std::map<int,FaceOffset> &specs, double tolerance) {
    const auto &v = specs.at(body.finFace(axial).index);
    const auto &h = specs.at(body.finFace(transverse).index);
    if (!v.replacement || v.replacement->type()!=SurfaceType::Cone ||
        !h.replacement || h.replacement->type()!=SurfaceType::Cylinder) return {};
    const auto data=mixedCorner(body,edge,axial,transverse);
    if (!data) return {};
    return mixedSupports(body,v,h,*data,data->start==body.edgeStart(edge),specs,tolerance);
}

// La faccia di arresto ha un arco del secondo raccordo e una generatrice
// del primo. Il vertice comune ha quattro facce incidenti. Il piano è
// normale all'asse dell'arco, anche quando il selettore dei fianchi
// comprende la chiusura verticale. Vale anche per due arresti a mitra.
static SurfacePtr draftedStop(const Body &b, FaceId id, const std::map<int,FaceOffset> &specs,
                              std::map<int,Vec3> &anchors) {
    const auto target=[&](FaceId f) {return specs.at(f.index).replacement.get();};
    const auto &face=b.face(id);
    if (face.surface->type()!=SurfaceType::Plane || face.loops.size()!=1) return {};
    const auto fins=b.loopFins(face.loops.front());
    if (fins.size()!=3 && fins.size()!=4) return {};
    const auto &frame=static_cast<const Plane &>(*face.surface).frame();
    for (auto fin:fins) {
        if (b.edge(b.fin(fin).edge).curve->type()!=CurveType::Circle) continue;
        const auto arc=b.finFace(b.otherFin(fin));
        const auto *a=dynamic_cast<const CylindricalSurface *>(b.face(arc).surface.get());
        if (!a || !target(arc) || norm(cross(a->frame().zDir(),frame.zDir()))>angularResolution()) continue;
        for (auto line:{b.fin(fin).previous,b.fin(fin).next}) {
            if (b.edge(b.fin(line).edge).curve->type()!=CurveType::Line) continue;
            const auto rail=b.finFace(b.otherFin(line));
            const auto *r=dynamic_cast<const CylindricalSurface *>(b.face(rail).surface.get());
            if (!r || !target(rail) || b.face(rail).sense!=b.face(arc).sense ||
                std::abs(r->radius()-a->radius())<=linearResolution() ||
                std::abs(dot(r->frame().zDir(),frame.zDir()))>angularResolution()) continue;
            const auto end=b.finStart(line==b.fin(fin).previous ? fin : line);
            const auto adjacent=[&](FinId f) {
                const auto other=b.otherFin(f);
                return b.finFace(b.otherFin(b.finStart(other)==end ? b.fin(other).previous : b.fin(other).next));
            };
            const auto side=adjacent(line);
            if (side!=adjacent(fin) || !target(side) ||
                b.face(side).surface->type()!=SurfaceType::Plane ||
                target(side)->type()!=SurfaceType::Plane) continue;
            const double sign=b.face(side).sense==b.face(rail).sense ? 1. : -1.;
            const auto n0=sign*b.face(side).surface->normal(0,0);
            const auto tangent=[&](const CylindricalSurface &c) {
                const auto delta=b.vertex(end).point-c.frame().origin()-c.radius()*n0;
                return norm(cross(delta,c.frame().zDir()))<=linearResolution();
            };
            if (!tangent(*a) || !tangent(*r)) continue;
            const bool section=target(arc)->type()==SurfaceType::Cone;
            const auto *cone=dynamic_cast<const ConicalSurface *>(target(section ? arc : rail));
            const auto *cyl=dynamic_cast<const CylindricalSurface *>(target(section ? rail : arc));
            if (!cone || !cyl) continue;
            const auto axis=cyl->frame().zDir(), z=cone->frame().zDir();
            const auto n=sign*target(side)->normal(0,0);
            const auto p=cyl->frame().origin()+cyl->radius()*n;
            const auto corner=p+axis*dot(axis,cone->frame().origin()-p);
            const auto delta=corner-cone->frame().origin();
            const double h=dot(delta,z), rho=cone->referenceRadius()+h*std::tan(cone->semiAngle());
            if (rho<=linearResolution())
                throw std::domain_error("sformo: il cono termina prima del piano di arresto del raccordo");
            const auto radial=n-dot(n,z)*z;
            if (norm(radial)<=angularResolution() ||
                norm(delta-h*z-rho*normalized(radial))>linearResolution()) continue;
            anchors.emplace(end.index,corner);
            return std::make_shared<Plane>(Frame3(corner,frame.zDir(),frame.xDir()));
        }
    }
    return {};
}

struct MitreTip {
    EdgeId first, second, old, rail1, rail2, capRail;
    VertexId start, end, joint, far;
    Vec3 point, tip, pole;
    CurvePtr<3> arc;
    Interval range;
};

struct MitreCut {
    EdgeId old, capRail, seam;
    VertexId joint, far;
    CurvePtr<3> arc;
    Interval range;
    bool onCap;
};

// Due cilindri trasversali uguali si tagliano sulla bisettrice.
// Le due cuciture sul cono vanno dalla generatrice tangente al
// rispettivo fianco fino allo stesso punto di questa mitra.
static void draftMitre(const Body &b, FinId first, const ConicalSurface &cone,
                       const std::map<int,FaceOffset> &specs, double tol,
                       std::map<int,Vec3> &anchors, std::set<int> &generators,
                       std::map<int,CurvePtr<3>> &seams, std::vector<MitreCut> &cuts, std::vector<MitreTip> &tips) {
    const auto next=b.fin(first).next;
    const bool hadArc=b.edge(b.fin(next).edge).curve->type()==CurveType::Circle;
    const auto second=hadArc ? b.fin(next).next : next;
    const auto across=[&](FinId f){return b.finFace(b.otherFin(f));};
    const auto surface=[&](FaceId f){return specs.at(f.index).replacement.get();};
    const auto f1=across(first), f2=across(second);
    const auto *c1=dynamic_cast<const CylindricalSurface *>(surface(f1));
    const auto *c2=dynamic_cast<const CylindricalSurface *>(surface(f2));
    if (!c1 || !c2 || std::abs(c1->radius()-c2->radius())>tol) return;
    if (b.edge(b.fin(first).edge).curve->type()!=CurveType::BSpline ||
        b.edge(b.fin(second).edge).curve->type()!=CurveType::BSpline) return;
    const auto joint=b.finStart(next);
    const auto otherAt=[&](FinId f,VertexId v) {
        const auto &o=b.fin(b.otherFin(f));
        return o.vertex==v ? o.previous : o.next;
    };
    const auto old=hadArc ? b.fin(next).edge : b.fin(otherAt(first,joint)).edge;
    if (!hadArc && old!=b.fin(otherAt(second,joint)).edge) return;
    const auto far=b.edgeStart(old)==joint ? b.edgeEnd(old) : b.edgeStart(old);
    const auto rail=[&](FinId f) {
        if (hadArc) return otherAt(f,f==first ? joint : far);
        const auto o=otherAt(f,joint);
        const auto &fin=b.fin(o);
        return fin.vertex==far ? fin.previous : fin.next;
    };
    const auto cap=across(rail(first));
    if (cap!=across(rail(second)) || (hadArc && across(next)!=cap) || surface(cap) ||
        b.face(cap).surface->type()!=SurfaceType::Plane) return;
    const auto g1=b.fin(first).previous, g2=b.fin(second).next;
    const auto end1=b.finStart(first), end2=b.finStart(g2);
    const auto side1=across(g1), side2=across(g2);
    if (side1!=across(otherAt(first,end1)) || side2!=across(otherAt(second,end2))) return;
    const bool sense=b.face(b.finFace(first)).sense;
    if (sense!=b.face(f1).sense || sense!=b.face(f2).sense) return;
    const auto n=[&](FaceId id){return (b.face(id).sense==sense?1.:-1.)*surface(id)->normal(0,0);};
    if (!dynamic_cast<const Plane *>(surface(side1)) || !dynamic_cast<const Plane *>(surface(side2))) return;
    const auto axis=cone.frame().zDir(), base=cone.frame().origin();
    const auto z=dot(axis,b.vertex(joint).point-b.vertex(end1).point)>0. ? axis : -axis;
    const double a=dot(z,axis)>0. ? -cone.semiAngle() : cone.semiAngle();
    const double s=std::sin(a), c=std::cos(a), R=cone.referenceRadius(), r=c1->radius();
    const auto x1=(n(side1)-s*z)/c, x2=(n(side2)-s*z)/c;
    const double m=.5*norm(x1+x2);
    if (m<=angularResolution() || m>=1.-angularResolution()) return;
    const auto mid=(x1+x2)/(2.*m);
    const double dz=dot(c1->frame().origin()-base,z), dx=(R*c-dz*s-r)/c;
    const auto tangent=[&](const CylindricalSurface &cy,Vec3 x,FaceId side) {
        const auto dir=cy.frame().zDir();
        const auto offset=cy.frame().origin()-base-dz*z-dx*x;
        return std::abs(norm(x)-1.)<=angularResolution() && std::abs(dot(x,z))<=angularResolution() &&
            std::abs(dot(dir,z))<=angularResolution() && std::abs(dot(dir,x))<=angularResolution() &&
            norm(cross(offset,dir))<=tol && std::abs(dot(static_cast<const Plane *>(surface(side))->frame().origin()-base,n(side))-R*c)<=tol;
    };
    if (!tangent(*c1,x1,side1) || !tangent(*c2,x2,side2)) return;
    // dx+r cos(t) = m rho(t), rho(t)=R-(dz+r sin(t)) tan(a).
    const auto &frame=static_cast<const Plane &>(*b.face(cap).surface).frame();
    if (norm(cross(frame.zDir(),z))>angularResolution() ||
        std::abs(dot(base-frame.origin(),z)+dz+r)>tol) return;
    const double h0=dz+r*s, rho0=R-h0*s/c;
    // Il cono si esaurisce prima delle due generatrici di contatto.
    // Fino alla loro quota rimane lo spigolo vivo. Oltre, i cilindri
    // si incontrano lungo l'ellisse intera sul piano bisettore.
    if (rho0 < -tol && s>0.) {
        const auto tip=cone.apex();
        const auto contact=base+h0*z+(rho0/m)*mid;
        const auto pole=base+(dz+r)*z+(dx/m)*mid;
        const auto arc=std::make_shared<Ellipse<3>>(base+dz*z+(dx/m)*mid,mid,z,r/m,r);
        tips.push_back({b.fin(first).edge,b.fin(second).edge,old,b.fin(g1).edge,b.fin(g2).edge,
                        hadArc ? b.fin(rail(first)).edge : EdgeId{},end1,end2,joint,far,contact,tip,pole,arc,{a,kHalfPi}});
        return;
    }
    if (rho0<=tol)
        throw std::domain_error("sformo: il cono termina prima della mitra dei due raccordi");
    const double capRadius=R-(dz+r)*s/c;
    const bool onCap=dx>m*capRadius;
    const double cosine=(m*(R*c-dz*s)-c*dx)/(r*std::hypot(c,m*s));
    if (!onCap && std::abs(cosine)>1.) return;
    const double last=onCap ? kHalfPi : std::atan2(m*s,c)+std::acos(cosine);
    if (last<=a+angularResolution() || last>kHalfPi) return;
    const double h=dz+r*std::sin(last), rho=R-h*s/c;
    if (rho<=tol) return;
    const auto center=base+h*z;
    if (onCap) {
        // Il piano della base intercetta entrambe le cuciture prima
        // della bisettrice. L'ellisse fra cilindri cede il posto
        // all'arco di sezione del cono fra le due generatrici di base.
        const auto radial=[&](Vec3 x) {
            return (dx*x+std::sqrt((rho-dx)*(rho+dx))*normalized(mid-m*x))/rho;
        };
        const auto u=radial(x1), v=radial(x2);
        const auto span=std::atan2(norm(cross(u,v)),dot(u,v));
        if (rho*span<=tol) throw std::domain_error("sformo: arco di arresto degenere sulla mitra");
        const auto along=normalized(v-dot(u,v)*u);
        if (!hadArc) cuts.push_back({old,b.fin(rail(first)).edge,b.fin(second).edge,joint,far,
                        std::make_shared<Circle<3>>(center,u,along,rho),{0.,span},true});
        anchors[joint.index]=center+rho*u;
        anchors[far.index]=center+rho*v;
    } else {
        anchors[joint.index]=center+rho*mid;
        if (hadArc) {
            anchors[far.index]=base+(dz+r)*z+(dx/m)*mid;
            cuts.push_back({old,b.fin(rail(first)).edge,b.fin(second).edge,joint,far,
                            std::make_shared<Ellipse<3>>(base+dz*z+(dx/m)*mid,mid,z,r/m,r),{last,kHalfPi},false});
        }
    }
    const auto seam=[&](FinId fin,VertexId start,Vec3 x) {
        const auto y=normalized(mid-m*x);
        const auto edge=b.fin(fin).edge;
        const bool forward=b.edgeStart(edge)==start;
        const auto point=[&](double u) {
            const double t=a+(last-a)*(forward ? u : 1.-u);
            const double level=dz+r*std::sin(t), d=dx+r*std::cos(t);
            const double half=std::sin(.5*(t-a));
            return base+d*x+level*z+(half*std::sqrt(2.*r*(R-level*s/c+d)/c))*y;
        };
        seams.emplace(edge.index,fitCurve(point,{0.,1.},{},.1*tol));
        anchors[start.index]=base+h0*z+rho0*x;
    };
    seam(first,end1,x1);
    seam(second,end2,x2);
    generators.insert(b.fin(g1).edge.index);
    generators.insert(b.fin(g2).edge.index);
}

// Le sole lacune ammesse nei loop sono quelle collegate dai nuovi
// bordi dichiarati. Non cercare vertici per prossimità nello spazio.
static void closeDraftLoops(detail::RawModel &model, const std::map<std::pair<int,int>,int> &bridges) {
    for (auto &face : model.faces) for (auto &loop : face.loops) {
        for (std::size_t k=loop.size(); k-- > 0;) {
            const auto &f = loop[k], &g = loop[(k+1)%loop.size()];
            const auto &a = model.edges[f.edge], &b = model.edges[g.edge];
            const int p = f.sense ? a.end : a.start, q = g.sense ? b.start : b.end;
            if (p==q) continue;
            const auto link = [&](int from, int to) -> std::optional<detail::RawFin> {
                if (bridges.count({from,to})) return detail::RawFin(bridges.at({from,to}),true);
                if (bridges.count({to,from})) return detail::RawFin(bridges.at({to,from}),false);
                return {};
            };
            if (auto one = link(p,q)) loop.insert(loop.begin()+k+1,*one);
            else {
                // Il fianco opposto raggiunge prima l'estremo del raccordo
                // trasversale e poi il piano della base, o viceversa.
                std::vector<detail::RawFin> path;
                for (const auto &entry : bridges) {
                    const auto [u,v] = entry.first;
                    if (u!=p && v!=p) continue;
                    const int mid = p==u ? v : u;
                    if (auto last = link(mid,q)) {
                        path.emplace_back(entry.second,p==u);
                        path.push_back(*last);
                    }
                }
                if (path.size()!=2) throw std::domain_error("sformo: giunzione aperta o ambigua");
                loop.insert(loop.begin()+k+1,path.begin(),path.end());
            }
        }
    }
}

// Bordo di una pezza a sezioni circolari tangente a un cilindro.
// circularSectionOffset produce campate cubiche di Bézier razionali.
// Verificare su ogni campata |P_perp|² - R² W² in Bernstein, dividendo
// per W² (pesi positivi) e usando |P_perp/W| + R >= R.
static bool onOffsetCylinder(const BSplineCurve<3> &curve, const CylindricalSurface &cylinder,
                             double radius, double tol) {
    if (!(radius>tol) || curve.degree()!=3 || (curve.poleCount()-1)%3) return false;
    const auto &frame=cylinder.frame();
    constexpr int choose[] = {1,3,3,1};
    for (int first=0; first+3<curve.poleCount(); first+=3) {
        if (curve.knots()[first+1]!=curve.knots()[first+3]) return false;
        Vec3 radial[4];
        for (int i=0;i<4;++i)
            radial[i]=cross(curve.poles()[first+i]-frame.origin(),frame.zDir());
        for (int k=0;k<=6;++k) {
            double residual=0., denominator=0.;
            for (int i=std::max(0,k-3);i<=std::min(k,3);++i) {
                const int j=k-i;
                const double w=choose[i]*choose[j]*curve.weight(first+i)*curve.weight(first+j);
                residual+=w*(dot(radial[i],radial[j])-radius*radius);
                denominator+=w;
            }
            if (!(denominator>0. && std::abs(residual)<=tol*radius*denominator)) return false;
        }
    }
    return true;
}


// Sulle parallele regolari le due carte di una linea di tangenza
// conservano i parametri. Per un'isolinea circolare le coordinate sono
// C + X cos(t) + Y sin(t). Si confrontano i tre coefficienti e si
// conserva il parametro del bordo anche se il raggio residuo è minimo.
static CurvePtr<2> circleChart(const Surface &s, const CurvePtr<2> &pc, const Interval &range) {
    if (!pc) return {};
    if (s.type()==SurfaceType::Plane)
        return pc->type()==CurveType::Circle ? pc : nullptr;
    if (s.type()!=SurfaceType::Torus && s.type()!=SurfaceType::Cylinder && s.type()!=SurfaceType::Cone) return {};
    const double t=.5*(range.lo+range.hi);
    const auto d=pc->derivative(t);
    const bool parallel=std::abs(d.x())>std::abs(d.y());
    if (!parallel && s.type()!=SurfaceType::Torus) return {};
    const Vec2 axis=parallel ? Vec2{std::copysign(1.,d.x()),0.} : Vec2{0.,std::copysign(1.,d.y())};
    return std::make_shared<Line<2>>(pc->point(t)-t*axis,axis);
}

static CurvePtr<3> commonOffsetCircle(const Body &b, const Edge &edge, const std::vector<FinId> &uses,
                                     double distanceValue, Vec3 from, Vec3 to, double tol) {
    if (edge.curve->type()!=CurveType::Circle || distanceValue==0.) return {};
    bool hasTorus=false;
    for(auto use:uses) hasTorus |= b.face(b.finFace(use)).surface->type()==SurfaceType::Torus;
    if(!hasTorus) return {};
    std::shared_ptr<const Circle<3>> first;
    for(auto use:uses) {
        const auto &face=b.face(b.finFace(use));
        const auto &s=*face.surface;
        if (b.fin(use).edge!=b.fin(uses.front()).edge) return {};
        const auto pc=circleChart(s,b.fin(use).pcurve,edge.range);
        if (!pc) return {};
        const auto terms=[&](const Surface &surface) {
            const auto at=[&](double t) {
                const auto uv=pc->point(t);
                return surface.point(uv.x(),uv.y());
            };
            const auto center=(at(0.)+at(kPi))*.5;
            return std::array<Vec3,3>{center,at(0.)-center,at(.5*kPi)-center};
        };
        const auto matches=[&](const std::array<Vec3,3> &c,const Circle<3> &circle) {
            return distance(c[0],circle.center()) + norm(c[1]-circle.radius()*circle.xAxis()) +
                   norm(c[2]-circle.radius()*circle.yAxis()) <= tol;
        };
        if (!matches(terms(s),static_cast<const Circle<3>&>(*edge.curve))) return {};
        const Vec2 p=pc->point(edge.range.lo), q=pc->point(edge.range.hi);
        const Interval v{std::min(p.y(),q.y()),std::max(p.y(),q.y())};
        SurfacePtr shifted;
        try {
            shifted=offsetSurface(s,(face.sense?1.:-1.)*distanceValue,s.uDomain(),v,tol);
        } catch(const std::domain_error &) { return {}; }
        const auto c=terms(*shifted);
        if (!(norm(c[1])>tol && norm(c[2])>tol)) return {};
        if (!first) first=std::make_shared<Circle<3>>(c[0],c[1],c[2],norm(c[1]));
        if (!matches(c,*first)) return {};
    }
    if(distance(from,first->point(edge.range.lo))>tol || distance(to,first->point(edge.range.hi))>tol) return {};
    return first;
}


static OffsetResult joinedFaces(const Body &input,const std::vector<FaceOffset> &specifications,
                                double tolerance,OffsetExtension extension,bool exactShell,bool analyticRings=false);

OffsetResult offsetJoinedFaces(const Body &input, const std::vector<FaceOffset> &specifications, double tolerance, OffsetExtension extension) {
    return joinedFaces(input,specifications,tolerance,extension,false);
}

OffsetResult detail::offsetShellFaces(const Body &body,const std::vector<FaceOffset> &faces,double tolerance) {
    // Conservare le rappresentazioni già valide. Solo un limite di
    // raffinamento o una finestra toroidale singolare richiedono la
    // ricostruzione delle carte circolari su tutto l'anello.
    const auto hasTorus=[&] {
        for (const auto &spec:faces)
            if (body.face(spec.face).surface->type()==SurfaceType::Torus) return true;
        return false;
    };
    try {
        return joinedFaces(body,faces,tolerance,OffsetExtension::Polynomial,true);
    } catch (const CurveFitRefinementLimit &) {
        if (!hasTorus()) throw;
    } catch (const TorusSourceDomainError &) {
        if (!hasTorus()) throw;
    }
    return joinedFaces(body,faces,tolerance,OffsetExtension::Polynomial,true,true);
}

static OffsetResult joinedFaces(const Body &input,const std::vector<FaceOffset> &specifications,
                                double tolerance,OffsetExtension extension,bool exactShell,bool analyticRings) {
    const bool continueSupports=extension==OffsetExtension::CurvatureContinuous;
    const auto regular=[](const SeamSurface &entry) { return detail::regularOffset(*entry.surface,entry.offset,entry.uv); };
    if (specifications.empty() || !(tolerance > 0.0) || !std::isfinite(tolerance))
        throw std::invalid_argument("offset cucito: facce o tolleranza non valide");
    Body prepared = input;
    if (computePCurves(prepared) > 0)
        throw std::domain_error("offset cucito: SP-curve non calcolabili");
    const Body &body = prepared;
    std::map<int, FaceOffset> specs;
    std::set<int> collapsed;
    double reach = 0.0;
    bool replacing = false, movingRounds = false, movingCones = false;
    for (const auto &spec : specifications) {
        if (!body.contains(spec.face) || !std::isfinite(spec.distance) || !specs.emplace(spec.face.index, spec).second)
            throw std::invalid_argument("offset cucito: faccia duplicata, assente o distanza non finita");
        if (spec.replacement) {
            replacing = true;
            movingRounds |= spec.replacement->type() == SurfaceType::Cylinder;
            movingCones |= spec.replacement->type() == SurfaceType::Cone;
            if (spec.distance != 0.0 || spec.collapse)
                throw std::invalid_argument("rifilatura: supporto sostitutivo incompatibile con offset/contrazione");
        }
        if (spec.collapse)
            collapsed.insert(spec.face.index);
        reach = std::max(reach, std::fabs(spec.distance));
    }
    if (specs.size() != body.faces().size())
        throw std::invalid_argument("offset cucito: specificare tutte le facce del corpo");
    std::map<int,SurfacePtr> supports;
    const auto support = [&](FaceId f) -> SurfacePtr {
        const auto found=supports.find(f.index);if(found!=supports.end())return found->second;
        const auto &spec = specs.at(f.index);
        return spec.replacement ? spec.replacement : body.face(f).surface;
    };
    // I cerchi fra piano e cilindro/cono restano analitici anche quando
    // i supporti sono spostati: niente errore del solve regolarizzato nel
    // raggio o nella quota di una gola di rivoluzione.
    const auto sectionCircle = [&](const CurvePtr<3> &source, FaceId first, FaceId second) -> CurvePtr<3> {
        const auto a = support(first), b = support(second);
        const auto round = [](SurfaceType t) { return t == SurfaceType::Cylinder || t == SurfaceType::Cone; };
        if (!((a->type() == SurfaceType::Plane && round(b->type())) || (b->type() == SurfaceType::Plane && round(a->type()))))
            return {};
        const auto shifted = [&](FaceId f, const SurfacePtr &surface) {
            const double d = specs.at(f.index).distance * (body.face(f).sense ? 1. : -1.);
            try {
                return d == 0.0 ? surface : offsetSurface(*surface, d, surface->uDomain(), surface->vDomain(), tolerance);
            } catch (const OffsetCurvatureError &failure) {
                const auto point = specs.at(f.index).replacement ? std::nullopt : curvatureSourcePoint(body, f, failure);
                throw OffsetCurvatureError(failure.what(), failure.radius, {}, point);
            }
        };
        return replacementSectionCircle(source, *shifted(first, a), *shifted(second, b));
    };
    std::map<int,CurvePtr<2>> capUV;
    std::set<int> exactIsos;
    std::map<int,CurvePtr<3>> capEdges;
    std::map<int,Interval> capRanges;
    const auto supportUV = [&](FinId fin, double t) {
        if (capUV.count(fin.index)) return Vec2{};
        const FaceId f = body.finFace(fin);
        if (!specs.at(f.index).replacement) return body.fin(fin).pcurve->point(t);
        const auto surface = support(f);
        // Il vecchio punto può trovarsi oltre il nuovo asse. Il raccordo
        // conserva invece la fase locale della generatrice di partenza.
        if (surface->type() == SurfaceType::Cylinder && body.face(f).surface->type() == SurfaceType::Cylinder)
            return body.fin(fin).pcurve->point(t);
        const auto projection = projectPoint(*surface, body.edge(body.fin(fin).edge).curve->point(t));
        double u = projection.u, v = projection.v;
        const Vec2 previous = body.fin(fin).pcurve->point(t);
        // La proiezione globale restituisce un periodo principale. Il trim
        // deve invece restare continuo anche attraverso la cucitura del cono.
        if (surface->isUPeriodic()) u += std::round((previous.x()-u)/surface->uPeriod())*surface->uPeriod();
        if (surface->isVPeriodic()) v += std::round((previous.y()-v)/surface->vPeriod())*surface->vPeriod();
        return Vec2(u, v);
    };
    // Le pieghe delle spline devono diventare bordi prima di intersecare i
    // supporti. Le nuove pezze ereditano distanza e stato dalla faccia madre.
    Body split;
    BodyHistory splitHistory;
    if (reach > 0.0 && (splitOffsetFaces(body, body.faces(), reach, tolerance, split, splitHistory) ||
                        splitTrimmedCreases(body, body.faces(), reach, tolerance, split, splitHistory))) {
        std::vector<FaceOffset> pieces;
        for (FaceId f : split.faces()) {
            const auto &origins = splitHistory.origins(EntityKind::Face, f.index);
            if (origins.size() != 1 || origins.front().kind != EntityKind::Face)
                throw std::logic_error("offset cucito: origine della pezza non univoca");
            auto spec = specs.at(origins.front().index);
            spec.face = f;
            pieces.push_back(spec);
        }
        auto result = joinedFaces(split, pieces, tolerance, extension, exactShell, analyticRings);
        result.history = BodyHistory::compose(splitHistory, result.history, 0);
        return result;
    }
    std::map<const Surface *, std::pair<Interval, Interval>> naturalDomains;
    if (continueSupports)
        for (const auto &[index, spec] : specs) {
            const auto surface = support(FaceId{index});
            if (surface->type() != SurfaceType::BSpline || spec.replacement)
                continue;
            const auto u = surface->uDomain(), v = surface->vDomain();
            auto continued = std::make_shared<BSplineSurface>(detail::continueOffsetSupport(
                static_cast<const BSplineSurface &>(*surface), {u.lo - .05 * u.length(), u.hi + .05 * u.length()},
                {v.lo - .05 * v.length(), v.hi + .05 * v.length()}));
            naturalDomains.emplace(continued.get(), std::make_pair(u, v));
            supports[index] = std::move(continued);
        }
    Box box;
    int vertexCapacity = 0;
    for (VertexId v : body.vertices()) {
        box.add(body.vertex(v).point);
        vertexCapacity = std::max(vertexCapacity, v.index + 1);
    }
    const double scale = std::max(1.0, box.diagonal());
    const double seamTolerance = std::max(4.0 * tolerance, 1e-10 * scale);
    const double seamReach = std::max(100.0 * reach, 2.0 * scale);
    const auto selected = [&](FaceId f) { return specs.count(f.index) && !collapsed.count(f.index); };
    std::vector<int> parent(std::size_t(vertexCapacity), 0);
    std::iota(parent.begin(), parent.end(), 0);
    const auto root = [&](int i) {
        while (parent[std::size_t(i)] != i) {
            parent[std::size_t(i)] = parent[std::size_t(parent[std::size_t(i)])];
            i = parent[std::size_t(i)];
        }
        return i;
    };
    const auto join = [&](int a, int b) { parent[std::size_t(root(b))] = root(a); };
    std::set<int> removedEdges;
    std::map<int, int> railParent;
    const auto railRoot = [&](int i) {
        while (railParent.at(i) != i)
            i = railParent.at(i);
        return i;
    };
    // Le due linee di tangenza diventano un unico bordo fra i supporti.
    // I bordi trasversali del raccordo (gli archi sulle facce di estremita')
    // si contraggono a vertici, senza inventare superfici cilindriche.
    std::map<int,int> conicalRails, collapsedRails;
    std::map<int,bool> railReversed;
    bool vanishedCorner=false;
    for (int index : collapsed) {
        const FaceId f{index};
        std::vector<FinId> rails;
        int neighbours=0;
        for (LoopId l : body.face(f).loops)
            for (FinId fin : body.loopFins(l)) {
                const EdgeId e = body.fin(fin).edge;
                const auto other = body.otherFin(fin);
                const Vec3 p = body.edge(e).curve->point((body.edge(e).range.lo + body.edge(e).range.hi) * 0.5);
                bool tangent = false;
                if (other.valid() && selected(body.finFace(other))) {
                    ++neighbours;
                    const auto a = projectPoint(*body.face(f).surface, p), b = projectPoint(*body.face(body.finFace(other)).surface, p);
                    Vec3 na = normalAt(*body.face(f).surface, a.u, a.v), nb = normalAt(*body.face(body.finFace(other)).surface, b.u, b.v);
                    if (!body.face(f).sense)
                        na = -na;
                    if (!body.face(body.finFace(other)).sense)
                        nb = -nb;
                    tangent = dot(na, nb) > 1.0 - 1e-6;
                }
                if (tangent)
                    rails.push_back(fin);
                else {
                    removedEdges.insert(e.index);
                    join(body.edgeStart(e).index, body.edgeEnd(e).index);
                }
            }
        if (rails.size() == 2) {
            const auto &fa=body.fin(rails[0]), &fb=body.fin(rails[1]);
            const auto a=fa.edge, b=fb.edge;
            collapsedRails[index]=a.index;
            if (body.face(f).surface->type()==SurfaceType::Cone && specs.at(index).distance<0.)
                conicalRails[index]=a.index;
            auto a0 = body.edgeStart(a), a1 = body.edgeEnd(a), b0 = body.edgeStart(b), b1 = body.edgeEnd(b);
            // Le due sponde sono percorse in versi opposti sul contorno.
            // La corrispondenza resta valida anche su archi oltre 180°.
            railReversed[b.index]=fa.sense==fb.sense;
            if (railReversed.at(b.index)) std::swap(b0,b1);
            join(a0.index, b0.index);
            join(a1.index, b1.index);
            railParent.emplace(a.index, a.index);
            railParent.emplace(b.index, b.index);
            railParent[railRoot(b.index)] = railRoot(a.index);
        } else if (rails.size()==1 && neighbours==1 && (body.face(f).surface->type()==SurfaceType::BSpline ||
                   (body.face(f).surface->type()==SurfaceType::Torus &&
                    (specs.at(index).distance==0. || body.loopFins(body.face(f).loops.front()).size()==4)))) {
            // Si esaurisce anche il raccordo longitudinale. Il quadrilatero
            // di giunzione contrae tutti e quattro i lati allo stesso vertice.
            vanishedCorner=true;
            const auto edge=body.fin(rails.front()).edge;
            removedEdges.insert(edge.index);
            join(body.edgeStart(edge).index,body.edgeEnd(edge).index);
        } else if (!rails.empty() || body.face(f).surface->type()==SurfaceType::BSpline) {
            if (body.face(f).surface->type()==SurfaceType::BSpline)
                throw std::domain_error("guscio: raccordo parzialmente esaurito, transizione fra raggi residui non supportata");
            throw std::domain_error("offset cucito: raccordo collassato con appoggi non riconosciuti");
        }
    }
    // Più pezze consecutive possono terminare sulla stessa coppia di
    // piani. Dopo la contrazione del verticale, un punto di suddivisione
    // non ha più un vincolo lungo la retta e può oltrepassare il vertice.
    // Sopprimere solo i nodi bivalenti interni alla stessa intersezione.
    if (vanishedCorner && !collapsedRails.empty()) {
        std::map<int,std::vector<int>> incident, members, walls;
        for (auto e:body.edges()) {
            if (removedEdges.count(e.index)) continue;
            const int key=railParent.count(e.index) ? railRoot(e.index) : e.index;
            if (key==e.index) {
                incident[root(body.edgeStart(e).index)].push_back(key);
                incident[root(body.edgeEnd(e).index)].push_back(key);
            }
            if (!railParent.count(e.index)) continue;
            members[key].push_back(e.index);
            for (auto fin:{body.edge(e).forward,body.edge(e).backward})
                if (fin.valid() && selected(body.finFace(fin)) && support(body.finFace(fin))->type()==SurfaceType::Plane)
                    walls[key].push_back(body.finFace(fin).index);
        }
        for (auto &[key,faces]:walls) std::sort(faces.begin(),faces.end());
        for (const auto &[v,edges]:incident) {
            if (edges.size()!=2 || edges[0]==edges[1] || !members.count(edges[0]) || !members.count(edges[1])) continue;
            const int a=railRoot(edges[0]), b=railRoot(edges[1]);
            if (a==b || walls[a].size()!=2 || walls[a][0]==walls[a][1] || walls[a]!=walls[b]) continue;
            for (int id:members[b]) {
                removedEdges.insert(id);
                join(body.edgeStart(EdgeId{id}).index,body.edgeEnd(EdgeId{id}).index);
            }
            railParent[b]=a;
        }
    }
    detail::RawModel model;
    // Quando il cono si esaurisce prima della base, le sue generatrici
    // terminano all'apice. Fra l'apice e la base resta lo spigolo vivo.
    std::map<int,Vec3> anchors;
    std::map<std::pair<int,int>,int> splitPoints, redirects;
    // start e end dei raccordi sono indici di vertici originali.
    // Per lo spigolo vivo l'estremo è invece il punto apicale già creato.
    struct TipEdge { int start, end; bool toTip; CurvePtr<3> curve; Interval range; };
    std::vector<TipEdge> additions;
    std::set<int> generators;
    // Gli offset a distanza usano la propria legge di contrazione.
    // Qui i supporti sostitutivi incorporano già lo spostamento.
    const bool draftRounds = (movingRounds || movingCones) && !body.isSheet() &&
        std::all_of(specs.begin(),specs.end(),[](const auto &entry) {
            return entry.second.collapse || entry.second.distance==0.;
        });
    if (draftRounds && movingRounds && movingCones && collapsed.empty())
        for (auto &entry:specs) {
            auto &spec=entry.second;
            if (auto stop=draftedStop(body,spec.face,specs,anchors)) spec.replacement=std::move(stop);
        }
    if (draftRounds) for (const auto &[id,spec] : specs) {
        const auto &face = body.face(spec.face);
        if (face.surface->type()==SurfaceType::Torus && spec.replacement &&
            spec.replacement->type()==SurfaceType::BSpline) {
            const auto &patch=static_cast<const BSplineSurface &>(*spec.replacement);
            const auto loop=body.loopFins(face.loops.front());
            FinId foot;
            for (auto f:loop) if (support(body.finFace(body.otherFin(f)))->type()==SurfaceType::Cone) foot=f;
            if (loop.size()!=4 || !foot.valid())
                throw std::domain_error("sformo: contorno del canale non riconosciuto");
            const Vec2 uv[4]={{0,0},{1,0},{1,1},{0,1}};
            auto f=foot;
            for (int j=0;j<4;++j) {
                const auto &fin=body.fin(f);
                const auto e=fin.edge;
                const bool along=fin.sense==face.sense;
                const auto from=uv[along ? j : (j+1)%4], to=uv[along ? (j+1)%4 : j];
                const auto step=to-from;
                const auto curve=j%2 ? patch.uIsoCurve(from.x()) : patch.vIsoCurve(from.y());
                auto poles=curve.poles();
                auto weights=curve.weights();
                if (step.x()+step.y()<0.) {
                    std::reverse(poles.begin(),poles.end());
                    std::reverse(weights.begin(),weights.end());
                }
                const auto path=std::make_shared<BSplineCurve<3>>(curve.degree(),curve.knots(),poles,weights);
                capUV[f.index]=std::make_shared<Line<2>>(from,step);
                capEdges[e.index]=path;
                anchors[body.edgeStart(e).index]=path->point(0.);
                anchors[body.edgeEnd(e).index]=path->point(1.);
                f=face.sense ? fin.next : fin.previous;
            }
            continue;
        }
        if (face.surface->type()==SurfaceType::Torus && spec.replacement &&
            spec.replacement->type()==SurfaceType::Torus) {
            const auto &torus=static_cast<const ToroidalSurface &>(*spec.replacement);
            const auto &frame=torus.frame();
            const auto &z=frame.zDir();
            std::map<int,Vec2> corners;
            for (auto f : body.loopFins(face.loops.front())) {
                const auto adj=support(body.finFace(body.otherFin(f)));
                const bool foot=adj->type()==SurfaceType::Cone;
                if (!foot && adj->type()!=SurfaceType::Plane) continue;
                const auto *cone=dynamic_cast<const ConicalSurface *>(adj.get());
                const double v=foot ? (dot(cone->frame().zDir(),z)>0. ? -1. : 1.)*cone->semiAngle() : kHalfPi;
                for (auto end : {body.finStart(f),body.finEnd(f)}) {
                    const auto p=frame.toLocal(body.vertex(end).point);
                    corners[end.index]={std::atan2(p.y(),p.x()),v};
                }
            }
            for (auto f : body.loopFins(face.loops.front())) {
                const auto e=body.fin(f).edge;
                const int first=body.edgeStart(e).index, last=body.edgeEnd(e).index;
                const auto uv=corners.at(first), delta=corners.at(last)-uv;
                const bool parallel=std::abs(delta.x())>angularResolution();
                const Vec2 step=parallel ? Vec2(std::copysign(1.,delta.x()),0.) : Vec2(0.,std::copysign(1.,delta.y()));
                const auto iso=parallel ? torus.vIso(uv.y()) : torus.uIso(uv.x());
                const auto &circle=static_cast<const Circle<3>&>(*iso);
                const double phase=parallel ? uv.x() : uv.y();
                const auto p=circle.point(phase);
                const auto tangent=circle.derivative(phase)*(step.x()+step.y());
                anchors[first]=p;
                anchors[last]=torus.point(uv.x()+delta.x(),uv.y()+delta.y());
                capUV[f.index]=std::make_shared<Line<2>>(uv,step);
                capEdges[e.index]=std::make_shared<Circle<3>>(circle.center(),p-circle.center(),tangent,circle.radius());
                capRanges[e.index]={0.,norm(delta)};
            }
            continue;
        }
        if ((face.surface->type()!=SurfaceType::Sphere && face.surface->type()!=SurfaceType::BSpline) || !spec.replacement ||
            spec.replacement->type()!=SurfaceType::BSpline) continue;
        const auto &patch = static_cast<const BSplineSurface &>(*spec.replacement);
        const auto &loop = body.loopFins(face.loops.front());
        if (loop.size()!=3 || patch.uDegree()!=2 || patch.uPoleCount()!=3 ||
            (patch.vDegree()!=2 && patch.vDegree()!=15) || patch.vPoleCount()!=patch.vDegree()+1)
            throw std::domain_error("sformo: contorno della calotta non riconosciuto");
        FinId foot;
        for (auto f : loop)
            if (support(body.finFace(body.otherFin(f)))->type()==SurfaceType::Cone) foot=f;
        if (!foot.valid()) throw std::domain_error("sformo: manca il fianco conico della calotta");
        const auto left = face.sense ? body.fin(foot).previous : body.fin(foot).next;
        // I tre bordi sono isoparametrici. Non proiettare il polo:
        // in quel punto l'intero lato v=1 rappresenta lo stesso punto.
        for (auto f : loop) {
            const auto &fin = body.fin(f);
            const bool along = (fin.sense==face.sense)!=(f==left);
            const Vec2 p = f!=foot && f!=left ? Vec2(1,0) : Vec2(0,0);
            const Vec2 step = f==foot ? Vec2(1,0) : Vec2(0,1);
            const auto pc = std::make_shared<Line<2>>(along ? p : p+step,along ? step : -step);
            const auto curve=f==foot ? patch.vIsoCurve(0) : patch.uIsoCurve(p.x());
            auto poles=curve.poles();
            auto weights=curve.weights();
            if(!along){
                std::reverse(poles.begin(),poles.end());
                std::reverse(weights.begin(),weights.end());
            }
            const auto e = fin.edge;
            anchors[body.edgeStart(e).index] = poles.front();
            anchors[body.edgeEnd(e).index] = poles.back();
            capUV[f.index] = pc;
            // L'arco è estratto dalla stessa rete, senza fit. Una
            // tolleranza di approssimazione indurrebbe l'integratore a
            // invertire il polo, dove la coordinata u non è univoca.
            exactIsos.insert(f.index);
            capEdges[e.index] = std::make_shared<BSplineCurve<3>>(curve.degree(),curve.knots(),poles,weights);
        }
    }
    if (draftRounds) for (const auto &entry : specs) {
        const auto &spec = entry.second;
        const auto *cone = dynamic_cast<const ConicalSurface *>(spec.replacement.get());
        const auto &face = body.face(spec.face);
        const auto *prior = dynamic_cast<const ConicalSurface *>(face.surface.get());
        if (!cone || (!prior && face.surface->type()!=SurfaceType::Cylinder) || face.loops.size()!=1) continue;
        const Vec3 axis = cone->frame().zDir(), origin = cone->frame().origin();
        const double slope = std::tan(cone->semiAngle());
        if (std::abs(slope)<angularResolution()) continue;
        const Vec3 tip = origin-(cone->referenceRadius()/slope)*axis;
        const auto radius = [&](VertexId v) { return dot(body.vertex(v).point-tip,axis)*slope; };
        for (auto fid : body.loopFins(face.loops.front())) {
            const auto &fin = body.fin(fid);
            const auto other = [&](FinId f) { return body.finFace(body.otherFin(f)); };
            auto start = body.finStart(fid), end = body.finEnd(fid);
            // Un apice già presente resta l'intersezione delle due
            // generatrici. Evitare il calcolo di una normale nel polo.
            if (prior && std::abs(std::sin(prior->semiAngle()))>angularResolution() &&
                distance(body.vertex(start).point,prior->apex())<=tolerance) {
                const auto before=fin.previous;
                const auto tangent=[&](FinId f) {
                    const auto *p=dynamic_cast<const Plane *>(support(other(f)).get());
                    return p && body.edge(body.fin(f).edge).curve->type()==CurveType::Line &&
                        std::abs(dot(p->frame().origin()-tip,p->frame().zDir()))<=tolerance &&
                        std::abs(std::abs(dot(p->frame().zDir(),axis))-std::abs(std::sin(cone->semiAngle())))<=angularResolution();
                };
                if (tangent(before) && tangent(fid)) {
                    // Il tratto vivo esistente è comune ai due piani
                    // tangenti. Il suo altro estremo identifica l'arresto.
                    const auto first=body.fin(body.otherFin(fid)).next;
                    const auto second=body.fin(body.otherFin(before)).previous;
                    const auto ridge=body.fin(first).edge;
                    if (body.fin(second).edge!=ridge || body.finStart(first)!=start ||
                        body.edge(ridge).curve->type()!=CurveType::Line) continue;
                    const auto stop=body.finEnd(first);
                    auto left=body.fin(first).next, right=body.fin(second).previous;
                    if (other(left)!=other(right)) continue;
                    const auto limit=other(left);
                    const int pole=start.index, contact=stop.index;
                    const auto generator=[&](FinId f){return body.fin(f).edge.index;};
                    const auto keep=[&] {
                        anchors[pole]=tip;
                        generators.insert(generator(before));
                        generators.insert(generator(fid));
                    };
                    if (radius(start)<-tolerance) { keep(); continue; }
                    if (const auto *plane=dynamic_cast<const Plane *>(support(limit).get())) {
                        if (norm(cross(plane->frame().zDir(),axis))>angularResolution()) continue;
                        const double h=dot(plane->frame().origin()-origin,axis);
                        const double r=cone->referenceRadius()+h*slope;
                        if (r<-tolerance) { keep(); continue; }
                        if (r<=tolerance) throw std::domain_error("sformo: apice coincidente con la base");
                        const auto radial=[&](FinId f) {
                            const auto side=other(f);
                            const auto n=support(side)->normal(0,0)*(body.face(side).sense==face.sense ? 1. : -1.);
                            return normalized(n-dot(n,axis)*axis);
                        };
                        const auto x=radial(fid), y=radial(before), center=origin+h*axis;
                        const auto along=dot(cross(axis,x),y)>0. ? cross(axis,x) : -cross(axis,x);
                        const double arc=std::atan2(dot(along,y),dot(x,y));
                        if (arc<=angularResolution() || arc>=kPi) continue;
                        keep();
                        anchors[pole]=center+r*x;
                        anchors[contact]=center+r*y;
                        redirects[{generator(left),contact}]=pole;
                        redirects[{generator(before),pole}]=contact;
                        removedEdges.insert(ridge.index);
                        additions.push_back({pole,contact,false,std::make_shared<Circle<3>>(center,x,along,r),{0.,arc}});
                    } else if (specs.at(limit.index).replacement && support(limit)->type()==SurfaceType::Cylinder) {
                        // La generatrice e l'arco del cilindro portano
                        // rispettivamente al fianco comune e alla base.
                        auto side=fid, back=before;
                        if (body.edge(body.fin(left).edge).curve->type()!=CurveType::Line) {
                            std::swap(left,right);
                            std::swap(side,back);
                        }
                        if (body.edge(body.fin(left).edge).curve->type()!=CurveType::Line ||
                            body.edge(body.fin(right).edge).curve->type()==CurveType::Line) continue;
                        const auto arc=body.otherFin(right);
                        const bool forward=body.finStart(arc)==stop;
                        const auto far=forward ? body.finEnd(arc) : body.finStart(arc);
                        const auto horizontal=forward ? body.fin(arc).next : body.fin(arc).previous;
                        const auto cap=other(horizontal);
                        const auto &c=static_cast<const CylindricalSurface &>(*support(limit));
                        if (support(cap)->type()!=SurfaceType::Plane) continue;
                        const auto z=support(cap)->normal(0,0)*(body.face(cap).sense==face.sense ? 1. : -1.);
                        const double h=dot(c.frame().origin()-origin,axis)-c.radius()*std::sin(cone->semiAngle());
                        if (cone->referenceRadius()+h*slope < -tolerance && norm(cross(z,axis))<=angularResolution()) {
                            keep();
                            continue;
                        }
                        const MixedCorner data{start,far,other(side),cap,other(back),back,horizontal,{}};
                        auto trim=mixedSupports(body,spec,specs.at(limit.index),data,true,specs,tolerance);
                        if (!trim) throw std::domain_error("sformo: impossibile riaprire la giunzione del raccordo conico");
                        keep();
                        anchors[pole]=trim->contact;
                        anchors[contact]=trim->stop;
                        anchors[far.index]=trim->corner;
                        redirects[{generator(left),contact}]=pole;
                        redirects[{generator(back),pole}]=trim->rail==generator(back) ? contact : far.index;
                        if (trim->rail==generator(horizontal)) redirects[{trim->rail,far.index}]=contact;
                        removedEdges.insert(ridge.index);
                        removedEdges.insert(body.fin(right).edge.index);
                        additions.push_back({pole,contact,false,trim->seam,{0.,1.}});
                        additions.push_back({far.index,contact,false,trim->arc,trim->range});
                    }
                }
            }
            const auto cap = other(fid);
            // Sul cilindro conta la quota di tangenza spostata,
            // non quella del vecchio bordo (asse del cilindro).
            if (support(cap)->type()!=SurfaceType::Cylinder &&
                (radius(start)>=-tolerance || radius(end)>=-tolerance)) continue;
            const auto cornerData = support(cap)->type()==SurfaceType::Cylinder
                ? mixedCorner(body,fin.edge,fid,body.otherFin(fid)) : std::nullopt;
            auto left = fin.previous, right = fin.next;
            if (cornerData) {
                if (cornerData->end==start) left = cornerData->vertical;
                else right = cornerData->vertical;
            }
            if (radius(body.finStart(left))<=tolerance || radius(body.finEnd(right))<=tolerance) continue;
            const auto a = other(left), b = other(right);
            if (support(a)->type()!=SurfaceType::Plane || support(b)->type()!=SurfaceType::Plane) continue;
            const auto rail = [&](FinId f) {
                const auto &edge = body.edge(body.fin(f).edge);
                const auto &plane = static_cast<const Plane &>(*support(other(f))).frame();
                const auto p=edge.curve->point(edge.range.lo), q=edge.curve->point(edge.range.hi);
                if (distance(p,q)<=tolerance) return false;
                const auto direction=normalized(q-p);
                // Anche lo svuotamento di un cilindro può restituire la
                // generatrice come spline. Certificare la retta su tutti i
                // poli prima dei controlli di direzione e tangenza al cono.
                if (edge.curve->type()!=CurveType::Line) {
                    const auto *curve=dynamic_cast<const BSplineCurve<3> *>(edge.curve.get());
                    if (!curve) return false;
                    for (auto pole : curve->poles())
                        if (norm(cross(pole-p,direction))>tolerance) return false;
                }
                return std::abs(norm(cross(direction,axis))-
                             (prior ? std::abs(std::sin(prior->semiAngle())) : 0.))<=angularResolution() &&
                    std::abs(dot(plane.origin()-tip,plane.zDir()))<=tolerance &&
                    std::abs(std::abs(dot(plane.zDir(),axis))-std::abs(std::sin(cone->semiAngle())))<=angularResolution();
            };
            if (!rail(left) || !rail(right)) continue;
            const auto constraint = [&](FaceId f) { return SeamSurface{support(f),{},0.}; };
            Vec3 at;
            if (support(cap)->type()==SurfaceType::Plane) {
                const auto &p = static_cast<const Plane &>(*support(cap)).frame();
                if (norm(cross(p.zDir(),axis))>angularResolution()) continue;
                // Anche il piano della cavità può arretrare oltre la vecchia
                // sezione. Non inserire mai un apice esterno al nuovo limite.
                const double h=dot(p.origin()-origin,axis);
                const double residual=cone->referenceRadius()+h*slope;
                if (residual>=-tolerance) {
                    if (residual<=tolerance)
                        throw std::domain_error("sformo: sezione conica degenere sul piano di arresto");
                    const auto onPlane=[&](FaceId f) {
                        auto n=support(f)->normal(0,0)*(body.face(f).sense==face.sense ? 1. : -1.);
                        return origin+h*axis+residual*normalized(n-dot(n,axis)*axis);
                    };
                    anchors[start.index]=onPlane(a);
                    anchors[end.index]=onPlane(b);
                    const auto center=origin+h*axis;
                    const auto x=normalized(anchors.at(body.edgeStart(fin.edge).index)-center);
                    const auto y=normalized(anchors.at(body.edgeEnd(fin.edge).index)-center);
                    const auto along=dot(cross(axis,x),y)>0. ? cross(axis,x) : -cross(axis,x);
                    const double sweep=std::atan2(dot(along,y),dot(x,y));
                    if (sweep<=angularResolution() || sweep>=kPi)
                        throw std::domain_error("sformo: arco di arresto degenere");
                    capEdges[fin.edge.index]=std::make_shared<Circle<3>>(center,x,along,residual);
                    capRanges[fin.edge.index]={0.,sweep};
                    const auto &frame=cone->frame();
                    const double u=std::atan2(dot(x,frame.yDir()),dot(x,frame.xDir()));
                    capUV[fid.index]=std::make_shared<Line<2>>(Vec2(u,h/std::cos(cone->semiAngle())),
                        Vec2(dot(cross(axis,x),y)>0. ? 1. : -1.,0.));
                    generators.insert(body.fin(left).edge.index);
                    generators.insert(body.fin(right).edge.index);
                    continue;
                }
                at = seamPoint(body.vertex(start).point,{constraint(a),constraint(b),constraint(cap)},tolerance,seamReach);
                join(start.index,end.index);
                anchors[root(start.index)] = at;
            } else if (cornerData && specs.at(cap.index).replacement && body.face(cap).sense==face.sense) {
                const auto &c = static_cast<const CylindricalSurface &>(*support(cap));
                const auto &t = body.fin(body.otherFin(fid));
                start = cornerData->start;
                end = cornerData->end;
                const auto base = cornerData->cap, back = cornerData->back;
                if (support(base)->type()!=SurfaceType::Plane) continue;
                const auto &p = static_cast<const Plane &>(*support(base)).frame();
                if (norm(cross(p.zDir(),axis))>angularResolution()) continue;
                auto cylinder = constraint(cap);
                // A un estremo una delle due normali è ortogonale alla
                // radiale. La fase interna identifica entrambi i versi.
                const auto range3d = body.edge(fin.edge).range;
                cylinder.uv = t.pcurve->point(range3d.lo+.5*range3d.length());
                const auto contact = tangentVertex({cylinder,constraint(a),constraint(b)},body.vertex(start).point,tolerance,seamReach);
                const auto corner = tangentVertex({cylinder,constraint(base),constraint(back)},body.vertex(end).point,tolerance,seamReach);
                if (!contact || !corner || dot(*contact-tip,axis)*slope>=-tolerance) continue;
                Interval range;
                const auto arc = roundTrim(c,*support(back),*contact,*corner,tolerance,range);
                if (!arc) continue;
                if (cornerData->previous.valid()) {
                    const auto old = cornerData->previous;
                    const auto far = body.edgeStart(old)==end ? body.edgeEnd(old) : body.edgeStart(old);
                    if (anchors.count(far.index) || !removedEdges.insert(old.index).second)
                        throw std::domain_error("sformo: arco di arresto condiviso");
                    join(end.index,far.index);
                }
                at = *contact;
                anchors[start.index] = at;
                anchors[end.index] = *corner;
                additions.push_back({start.index,end.index,false,arc,range});
            } else continue;
            removedEdges.insert(fin.edge.index);
            const int point = int(model.points.size());
            model.points.push_back(tip);
            for (auto f : {left,right}) {
                const auto e = body.fin(f).edge;
                generators.insert(e.index);
                splitPoints[{e.index,root(f==left ? body.finEnd(left).index : body.finStart(right).index)}] = point;
            }
            additions.push_back({start.index,point,true,std::make_shared<Line<3>>(at,tip-at),{0.,distance(at,tip)}});
            break;
        }
    }
    std::map<int,CurvePtr<3>> mitreSeams;
    std::vector<MitreCut> cuts;
    std::vector<MitreTip> tips;
    if (draftRounds && movingRounds && collapsed.empty()) for (const auto &[id,spec]:specs) {
        const auto *cone=dynamic_cast<const ConicalSurface *>(spec.replacement.get());
        if (!cone || body.face(spec.face).surface->type()!=SurfaceType::Cylinder) continue;
        for (auto loop:body.face(spec.face).loops) for (auto fin:body.loopFins(loop))
            draftMitre(body,fin,*cone,specs,tolerance,anchors,generators,mitreSeams,cuts,tips);
    }
    for (const auto &t : tips) {
        for (auto edge : {t.first,t.second,t.old})
            if (!removedEdges.insert(edge.index).second) throw std::domain_error("sformo: mitre sovrapposte");
        const auto start=t.start.index;
        join(start,t.end.index);
        join(start,t.joint.index);
        // Se sul grezzo il cono arrivava alla base, anche il primo
        // bordo di testa ora termina al polo della mitra.
        if (t.capRail.valid()) redirects[{t.capRail.index,start}]=t.far.index;
        anchors[start]=t.point;
        anchors[t.far.index]=t.pole;
        const int point=int(model.points.size());
        model.points.push_back(t.tip);
        for (auto e : {t.rail1,t.rail2}) {
            generators.insert(e.index);
            splitPoints[{e.index,start}]=point;
        }
        additions.push_back({start,point,true,std::make_shared<Line<3>>(t.point,t.tip-t.point),{0.,distance(t.point,t.tip)}});
        additions.push_back({start,t.far.index,false,t.arc,t.range});
    }
    for (const auto &cut:cuts) {
        if (!removedEdges.insert(cut.old.index).second)
            throw std::domain_error("sformo: mitre sovrapposte");
        const int from=cut.onCap ? cut.far.index : cut.joint.index;
        const int to=cut.onCap ? cut.joint.index : cut.far.index;
        redirects[{cut.capRail.index,from}]=to;
        redirects[{cut.seam.index,to}]=from;
        additions.push_back({cut.joint.index,cut.far.index,false,cut.arc,cut.range});
    }
    std::map<int,MixedTrim> junctions;
    if (draftRounds) for (auto e : body.edges()) {
        const auto &edge = body.edge(e);
        if (!edge.forward.valid() || !edge.backward.valid() || removedEdges.count(e.index)) continue;
        auto trim = mixedTrim(body,e,edge.forward,edge.backward,specs,tolerance);
        if (!trim) trim = mixedTrim(body,e,edge.backward,edge.forward,specs,tolerance);
        if (!trim) continue;
        if (anchors.count(trim->start) || anchors.count(trim->end))
            throw std::domain_error("sformo: giunzioni di raccordi sovrapposte");
        if (trim->previous.valid()) {
            const auto arc = trim->previous;
            const auto far = body.edgeStart(arc).index==trim->end ? body.edgeEnd(arc) : body.edgeStart(arc);
            if (anchors.count(far.index) || !removedEdges.insert(arc.index).second)
                throw std::domain_error("sformo: arresto condiviso da più raccordi");
            join(trim->end,far.index);
        }
        anchors[trim->start] = trim->contact;
        anchors[trim->end] = trim->corner;
        auto axial = edge.forward;
        if (support(body.finFace(axial))->type()!=SurfaceType::Cone) axial=edge.backward;
        for (auto fin : {body.fin(axial).previous,body.fin(axial).next}) {
            if (body.fin(fin).edge==trim->previous)
                fin = fin==body.fin(axial).previous ? body.fin(fin).previous : body.fin(fin).next;
            generators.insert(body.fin(fin).edge.index);
        }
        junctions.emplace(e.index,std::move(*trim));
    }
    std::map<int, int> pointOf;
    std::map<int, std::vector<SeamSurface>> vertexConstraints;
    std::map<int, Vec3> vertexSeed;
    std::map<int, int> vertexCount;
    std::map<int, double> vertexBudgets;
    std::map<int, std::vector<FinId>> edgeUses;
    for (const auto &[index, spec] : specs) {
        if (spec.collapse)
            continue;
        const FaceId f{index};
        for (LoopId l : body.face(f).loops)
            for (FinId finId : body.loopFins(l)) {
                const auto &fin = body.fin(finId);
                const int v = root(fin.vertex.index);
                const Vec3 p = body.vertex(fin.vertex).point;
                const auto &edge = body.edge(fin.edge);
                const auto &face = body.face(f);
                const SeamSurface at{support(f), supportUV(finId, fin.sense ? edge.range.lo : edge.range.hi),
                                     face.sense ? spec.distance : -spec.distance};
                vertexConstraints[v].push_back(at);
                vertexBudgets[v] = std::max({vertexBudgets[v], body.vertex(fin.vertex).tolerance,
                                             edge.tolerance, fin.pcurveTolerance});
                vertexSeed[v] += spec.distance==0. ? p : p + spec.distance * faceNormal(body, f, at.uv);
                ++vertexCount[v];
                if (!removedEdges.count(fin.edge.index)) {
                    const int e = railParent.count(fin.edge.index) ? railRoot(fin.edge.index) : fin.edge.index;
                    edgeUses[e].push_back(finId);
                }
            }
    }
    // Una cucitura chiusa circolare con soli due appoggi non richiede un
    // solve regolarizzato: il vertice appartiene alla sezione analitica del
    // bordo stesso. Cosi' il budget UV ereditato non sposta il punto esatto.
    std::map<int, Vec3> circularVertices;
    for (const auto &[index, uses] : edgeUses) {
        const EdgeId e{index};
        if (uses.size() != 2 || body.edgeStart(e) != body.edgeEnd(e))
            continue;
        const int v = root(body.edgeStart(e).index);
        if (vertexConstraints.at(v).size() != 2)
            continue;
        const auto first = body.finFace(uses[0]), second = body.finFace(uses[1]);
        const auto &edge = body.edge(e);
        const auto circle = sectionCircle(edge.curve, first, second);
        if (!circle)
            continue;
        const auto point = circle->point(edge.range.lo);
        const double budget = std::max(seamTolerance, vertexBudgets.at(v));
        if (distance(point, circle->point(edge.range.hi)) <= budget &&
            distance(point, vertexSeed.at(v) / double(vertexCount.at(v))) <= seamReach)
            circularVertices.emplace(v, point);
    }
    std::map<std::pair<int, const Surface *>, Vec2> movedVertexUV;
    for (const auto &[v, constraints] : vertexConstraints) {
        pointOf[v] = int(model.points.size());
        if (anchors.count(v)) {
            model.points.push_back(anchors.at(v));
            continue;
        }
        const auto circular = circularVertices.find(v);
        if (circular != circularVertices.end()) {
            model.points.push_back(circular->second);
            continue;
        }
        const Vec3 seed = vertexSeed.at(v) / double(vertexCount.at(v));
        const double localTolerance = std::max(seamTolerance, vertexBudgets.at(v));
        auto active = constraints;
        Vec3 point;
        // Tre piani indipendenti determinano il vertice senza richiamo
        // al seme, anche quando il budget delle SP-curve è più ampio.
        const bool trihedral = active.size() == 3 && std::all_of(active.begin(), active.end(), [](const SeamSurface &at) {
            return at.surface->type() == SurfaceType::Plane;
        }) && std::abs(dot(active[0].surface->normal(0,0),
                          cross(active[1].surface->normal(0,0),active[2].surface->normal(0,0)))) > kSeamAngularStabilization;
        const bool analytic = std::all_of(active.begin(),active.end(),[](const auto &s) {
            return s.surface->type() == SurfaceType::Plane || s.surface->type() == SurfaceType::Cylinder ||
                   s.surface->type() == SurfaceType::Cone;
        });
        const auto junction = movingRounds ? roundJunction(active,tolerance) : std::nullopt;
        if (junction && distance(*junction,seed)<=seamReach) {
            point = *junction;
        } else if (const auto exact = tangentVertex(active,seed,seamTolerance,seamReach)) {
            point = *exact;
        } else if (analytic && !trihedral) {
            // Evita che il budget di una SP-curve decida come sono
            // intersecati gli stessi supporti analitici in due pose.
            // Se il sistema perde rango, minimizza il residuo in 3D.
            try { point = seamPoint(seed,active,seamTolerance,seamReach); }
            catch(const std::domain_error &) { point = tolerantSeamPoint(seed,active,localTolerance,seamReach,1e-10); }
        } else if (localTolerance > seamTolerance && !trihedral) {
            point = tolerantSeamPoint(seed,active,localTolerance,seamReach,
                                      kSeamAngularStabilization*kSeamAngularStabilization,exactShell);
        } else {
            point = seamPoint(seed,active,seamTolerance,seamReach);
        }
        const auto projected = [&](Vec3 p, std::vector<SeamSurface> entries) {
            for (auto &at : entries)
                at.uv = projectLocal(*at.surface, p, at.uv, at.offset);
            return entries;
        };
        auto solved = continueSupports ? projected(point, active) : std::vector<SeamSurface>{};
        if (continueSupports && !std::all_of(solved.begin(), solved.end(), regular)) {
            bool found = false;
            // Procedere verso l'interno del dominio: le due intersezioni
            // vicine a una cuspide possono appartenere a rami diversi.
            for (int axis : {1, 0}) {
                for (double fraction : {.0001, .0005, .001, .002, .005, .01, .02, .05}) {
                    auto trial = constraints;
                    Vec3 start;
                    int count = 0;
                    for (auto &at : trial)
                        if (naturalDomains.count(at.surface.get())) {
                            const auto domains = naturalDomains.at(at.surface.get());
                            const auto range = axis == 0 ? domains.first : domains.second;
                            const double uvBudget = 1e-7 * range.length();
                            if (std::abs(at.uv[axis] - range.hi) < uvBudget)
                                at.uv[axis] -= fraction * range.length();
                            else if (std::abs(at.uv[axis] - range.lo) < uvBudget)
                                at.uv[axis] += fraction * range.length();
                            else
                                continue;
                            Vec3 j[4];
                            seamJet(*at.surface, at.offset, at.uv.x(), at.uv.y(), j);
                            start += j[0];
                            ++count;
                        }
                    if (!count)
                        continue;
                    try {
                        const auto candidate = tolerantSeamPoint(start / double(count), trial, localTolerance, seamReach, 1e-10);
                        auto check = projected(candidate, trial);
                        if (std::all_of(check.begin(), check.end(), regular)) {
                            point = candidate;
                            solved = std::move(check);
                            found = true;
                            break;
                        }
                    } catch (const std::domain_error &) {
                    }
                }
                if (found)
                    break;
            }
            if (!found)
                throw std::domain_error("offset: nessuna intersezione regolare vicino al vertice della cavita'");
            for (const auto &at : solved)
                movedVertexUV[{v, at.surface.get()}] = at.uv;
        }
        model.points.push_back(point);
    }
    // La compressione dei cammini scrive anche in lettura. Congelare i
    // rappresentanti prima dei fit, cosi' i worker leggono solo dati stabili.
    for (int i = 0; i < vertexCapacity; ++i) parent[std::size_t(i)] = root(i);
    const auto representative = [&](int i) { return parent[std::size_t(i)]; };
    const auto fitOrdered = [](std::size_t size, unsigned owners, const auto &fit) {
        // Limitare i fit simultanei: ognuno puo' generare una griglia NURBS.
        if (size < 8 || parallelDepth != 0 || threadCount(0) == 1) {
            for (std::size_t i = 0; i < size; ++i) {
                cancellationPoint();
                fit(i, OffsetWork{});
            }
            return;
        }
        std::vector<std::exception_ptr> errors(size);
        // In presenza di grandi griglie limitare le reti aperte insieme.
        // I worker rimanenti possono calcolare i campioni delle reti attive.
        const unsigned threads = std::min(detail::RangeTeam::maxWorkers, threadCount(0));
        detail::RangeTeam::run(size, threads, owners,
                               [&](std::size_t i, detail::RangeTeam *team, std::size_t worker) {
            try { fit(i, OffsetWork{team, worker}); }
            catch (const OperationCancelled &) { throw; }
            catch (...) { errors[i] = std::current_exception(); }
        });
        for (const auto &error : errors)
            if (error) std::rethrow_exception(error);
    };
    std::map<int, int> rawEdgeOf;
    std::vector<int> edgeIds;
    for (const auto &entry : edgeUses) {
        rawEdgeOf.emplace(entry.first, int(edgeIds.size()));
        edgeIds.push_back(entry.first);
    }
    for (const auto &[key,v] : redirects) splitPoints[key]=pointOf.at(root(v));
    std::map<std::pair<int,int>,int> bridges;
    for (const auto &[id,trim] : junctions) {
        const int point = int(model.points.size());
        splitPoints[{id,trim.end}] = splitPoints[{trim.rail,trim.end}] = point;
        model.points.push_back(trim.stop);
    }
    std::vector<double> edgeBudgets(edgeIds.size());
    std::vector<char> contacts(edgeIds.size()), sameUV(edgeIds.size());
    model.edges.resize(edgeIds.size());
    fitOrdered(edgeIds.size(), detail::RangeTeam::maxWorkers, [&](std::size_t slot, OffsetWork work) {
        const int index = edgeIds[slot];
        const auto &uses = edgeUses.at(index);
        const EdgeId e{index};
        const auto &edge = body.edge(e);
        if (uses.size() != 2)
            throw std::domain_error("offset cucito: appoggio mancante dopo la rimozione del raccordo");
        double localTolerance = seamTolerance;
        for (FinId fin : uses)
            localTolerance = std::max({localTolerance, body.edge(body.fin(fin).edge).tolerance,
                                       body.fin(fin).pcurveTolerance});
        edgeBudgets[slot] = localTolerance;
        detail::RawEdge raw;
        raw.start = pointOf.at(representative(body.edgeStart(e).index));
        raw.end = pointOf.at(representative(body.edgeEnd(e).index));
        const auto change = [&](int v, int &p) {
            auto it = splitPoints.find({index,representative(v)});
            if (it!=splitPoints.end()) p=it->second;
        };
        change(body.edgeStart(e).index,raw.start);
        change(body.edgeEnd(e).index,raw.end);
        if (capEdges.count(index)) {
            raw.curve = capEdges.at(index);
            raw.range = capRanges.count(index) ? capRanges.at(index) : Interval{0.,1.};
            raw.hasRange = true;
            model.edges[slot] = std::move(raw);
            return;
        }
        const auto sourceUV = [&](FinId finId, double t) {
            const auto &fin = body.fin(finId);
            if (fin.edge == e) {
                auto uv = supportUV(finId, t);
                const auto surface = support(body.finFace(finId));
                for (int endpoint = 0; endpoint < 2; ++endpoint) {
                    const int v = representative((endpoint == 0 ? body.edgeStart(e) : body.edgeEnd(e)).index);
                    auto moved = movedVertexUV.find({v, surface.get()});
                    if (moved != movedVertexUV.end()) {
                        double fraction = (t - edge.range.lo) / edge.range.length();
                        uv += (endpoint == 0 ? 1 - fraction : fraction) *
                              (moved->second - supportUV(finId, endpoint == 0 ? edge.range.lo : edge.range.hi));
                    }
                }
                return uv;
            }
            const auto &rail = body.edge(fin.edge);
            double fraction = (t - edge.range.lo) / edge.range.length();
            if (dot(edge.curve->derivative((edge.range.lo + edge.range.hi) * 0.5),
                    rail.curve->derivative((rail.range.lo + rail.range.hi) * 0.5)) < 0.0)
                fraction = 1.0 - fraction;
            return fin.pcurve->point(rail.range.lo + fraction * rail.range.length());
        };
        const auto incident = [&](double t, const Vec3 &seed) {
            std::vector<SeamSurface> surfaces;
            for (FinId fin : uses) {
                const auto f = body.finFace(fin);
                const auto &face = body.face(f);
                surfaces.push_back({support(f), sourceUV(fin, t), face.sense ? specs.at(f.index).distance : -specs.at(f.index).distance});
            }
            Vec3 tangent = normalized(edge.curve->derivative(t));
            Vec3 axis = std::fabs(tangent.x()) < 0.8 ? Vec3(1, 0, 0) : Vec3(0, 1, 0);
            surfaces.push_back({std::make_shared<Plane>(Frame3(seed, tangent, axis)), Vec2()});
            return surfaces;
        };
        const auto initial = [&](double t) {
            const Vec3 p = edge.curve->point(t);
            Vec3 shift;
            for (FinId fin : uses) {
                const auto f = body.finFace(fin);
                const double d=specs.at(f.index).distance;
                if (d!=0.) shift += d * faceNormal(body, f, sourceUV(fin, t));
            }
            if (!movedVertexUV.empty()) {
                Vec3 mean;
                for (FinId fin : uses) {
                    auto f = body.finFace(fin);
                    auto uv = sourceUV(fin, t);
                    Vec3 j[4];
                    seamJet(*support(f), specs.at(f.index).distance * (body.face(f).sense ? 1. : -1.), uv.x(), uv.y(), j);
                    mean += j[0];
                }
                return mean / double(uses.size());
            }
            return p + shift / double(uses.size());
        };
        const Vec3 delta0 = model.points[std::size_t(raw.start)] - initial(edge.range.lo);
        const Vec3 delta1 = model.points[std::size_t(raw.end)] - initial(edge.range.hi);
        // Una scelta per l'intero bordo: alternare i solutori durante il
        // fit introdurrebbe una discontinuita' numerica vicino alla tangenza.
        const bool planar = support(body.finFace(uses[0]))->type() == SurfaceType::Plane &&
                            support(body.finFace(uses[1]))->type() == SurfaceType::Plane;
        const auto analyticEdge = [&](FinId id) {
            const auto t = support(body.finFace(id))->type();
            return t == SurfaceType::Cylinder || t == SurfaceType::Cone || t == SurfaceType::Plane;
        };
        const bool tolerantFit = localTolerance > seamTolerance && !(analyticEdge(uses[0]) && analyticEdge(uses[1]));
        bool stabilize = tolerantFit && !planar;
        // Anche la seconda fase richiede una scelta uniforme. Se il
        // bordo passa vicino alla tangenza, conservare il richiamo al
        // seme su tutta la curva, inclusi i tratti di rango pieno.
        bool refineEdge = exactShell && stabilize &&
            (support(body.finFace(uses[0]))->type() == SurfaceType::BSpline ||
             support(body.finFace(uses[1]))->type() == SurfaceType::BSpline);
        for (int k = 0; k <= 16 && (!stabilize || refineEdge); ++k) {
            const double t = edge.range.lo + edge.range.length() * k / 16.0;
            const auto constraints = incident(t, initial(t));
            const Vec3 a = constraints[0].surface->normal(constraints[0].uv.x(), constraints[0].uv.y());
            const Vec3 b = constraints[1].surface->normal(constraints[1].uv.x(), constraints[1].uv.y());
            if (norm(cross(a, b)) < kSeamAngularStabilization) {
                stabilize = true;
                refineEdge = false;
            }
        }
        const double seamRegularization = (tolerantFit ? 1.0 : .01)
            * kSeamAngularStabilization*kSeamAngularStabilization;
        const auto at = [&](double t) {
            const double fraction = (t - edge.range.lo) / edge.range.length();
            const Vec3 seed = initial(t) + (1.0 - fraction) * delta0 + fraction * delta1;
            return stabilize
                ? tolerantSeamPoint(seed, incident(t, seed), localTolerance, seamReach, seamRegularization,refineEdge)
                : seamPoint(seed, incident(t, seed), seamTolerance, seamReach);
        };
        const bool unchanged = replacing && !specs.at(body.finFace(uses[0]).index).replacement
            && !specs.at(body.finFace(uses[1]).index).replacement
            && specs.at(body.finFace(uses[0]).index).distance == 0.0
            && specs.at(body.finFace(uses[1]).index).distance == 0.0
            && distance(model.points[std::size_t(raw.start)], body.vertex(body.edgeStart(e)).point) < 1e-12
            && distance(model.points[std::size_t(raw.end)], body.vertex(body.edgeEnd(e)).point) < 1e-12;
        // Due piani trasversali determinano una retta. Il fit indipendente
        // in 3D e in UV separava i contatti tangenti al successivo rifilo.
        const Vec3 from = model.points[std::size_t(raw.start)], to = model.points[std::size_t(raw.end)];
        raw.range = edge.range;
        if (replacing && !unchanged && !planar && !generators.count(index) &&
            !junctions.count(index) && !mitreSeams.count(index) && distance(from,to) > linearResolution()) {
            auto a = body.finFace(uses[0]), b = body.finFace(uses[1]);
            if (support(a)->type() == SurfaceType::Plane) std::swap(a,b);
            if (specs.at(a.index).distance == 0. && specs.at(b.index).distance == 0. &&
                support(a)->type() == SurfaceType::Cone && support(b)->type() == SurfaceType::Plane)
                contacts[slot] = tangentGenerator(static_cast<const ConicalSurface &>(*support(a)),
                                                  static_cast<const Plane &>(*support(b)), from, to, tolerance);
        }
        if (generators.count(index) || contacts[slot]) {
            raw.curve = std::make_shared<Line<3>>(from,to-from);
            raw.range = {0.,distance(from,to)};
        } else if (mitreSeams.count(index)) {
            raw.curve=mitreSeams.at(index);
            raw.range={0.,1.};
        } else if (junctions.count(index)) {
            raw.curve = junctions.at(index).seam;
            raw.range = {0.,1.};
        } else if (!unchanged && planar && !stabilize && distance(from, to) > linearResolution()) {
            // Su tratti corti lontani dall'origine, sottrarre gli estremi
            // amplifica l'errore angolare e può spezzare un'unica retta.
            // Le parallele dei due piani conservano invece le loro normali.
            const auto normal = [&](FinId use) {
                return static_cast<const Plane &>(*support(body.finFace(use))).frame().zDir();
            };
            const Vec3 chord = to - from;
            Vec3 direction = cross(normal(uses[0]), normal(uses[1]));
            if (norm(direction) > angularResolution()) {
                direction = normalized(direction);
                if (dot(direction, chord) < 0.) direction = -direction;
                if (norm(direction * norm(chord) - chord) > linearResolution()) direction = chord;
            } else direction = chord;
            raw.curve = std::make_shared<Line<3>>(from, direction);
            raw.range = {0., norm(chord)};
        } else if (unchanged) raw.curve = edge.curve;
        else {
            const auto first = body.finFace(uses[0]), second = body.finFace(uses[1]);
            if (analyticRings && !replacing && !railParent.count(index) &&
                specs.at(first.index).distance==specs.at(second.index).distance) {
                raw.curve=commonOffsetCircle(body,edge,uses,specs.at(first.index).distance,from,to,tolerance);
                sameUV[slot]=bool(raw.curve);
            }
            if (!raw.curve) raw.curve = sectionCircle(edge.curve,first,second);
            // Un supporto spostato puo' cambiare la posizione angolare dei
            // vertici: in quel caso resta il percorso generale parametrico.
            if (raw.curve && (distance(raw.curve->point(edge.range.lo), model.points[std::size_t(raw.start)]) > localTolerance
                || distance(raw.curve->point(edge.range.hi), model.points[std::size_t(raw.end)]) > localTolerance)) {
                raw.curve.reset();
                sameUV[slot]=false;
            }
            // Una sponda NURBS può scomparire lasciando l'intersezione
            // analitica fra piano di fondo e parete cilindrica arretrati.
            if (!raw.curve && railParent.count(index) && !replacing && edge.curve->type()==CurveType::BSpline) {
                auto p=first, c=second;
                if (support(p)->type()!=SurfaceType::Plane) std::swap(p,c);
                if (support(p)->type()==SurfaceType::Plane && support(c)->type()==SurfaceType::Cylinder) {
                    const auto shifted=[&](FaceId f) {
                        const auto s=support(f);
                        const auto d=specs.at(f.index).distance*(body.face(f).sense ? 1. : -1.);
                        return d==0. ? s : offsetSurface(*s,d,s->uDomain(),s->vDomain(),tolerance);
                    };
                    const Vec3 tangent=edge.curve->derivative(edge.range.lo);
                    raw.curve=roundTrim(static_cast<const CylindricalSurface &>(*shifted(c)), *shifted(p),
                                        from,to,tolerance,raw.range,&tangent);
                }
            }
            if (!raw.curve && movingRounds) {
                for (const auto f : {first,second}) {
                    const auto &target = specs.at(f.index).replacement;
                    const auto other = f == first ? second : first;
                    if (target && target->type() == SurfaceType::Cylinder && specs.at(other.index).distance == 0.) {
                        raw.curve = roundTrim(static_cast<const CylindricalSurface &>(*target), *support(other),
                                              from, to, tolerance, raw.range);
                        break;
                    }
                }
            }
            // L'offset di un piano e di un cilindro conserva l'orientamento
            // della loro sezione ellittica. Il piano normale al vecchio
            // bordo, invece, può mancare completamente un raccordo sottile.
            if (!raw.curve && edge.curve->type()==CurveType::Ellipse && !replacing) {
                auto p = first, c = second;
                if (support(p)->type()!=SurfaceType::Plane) std::swap(p,c);
                if (support(p)->type()==SurfaceType::Plane && support(c)->type()==SurfaceType::Cylinder) {
                    const auto &plane = static_cast<const Plane &>(*support(p)).frame();
                    const auto &cylinder = static_cast<const CylindricalSurface &>(*support(c));
                    const auto &ellipse = static_cast<const Ellipse<3> &>(*edge.curve);
                    const Vec3 n = plane.zDir(), axis = cylinder.frame().zDir();
                    const double cosine = dot(n,axis);
                    const double dp = specs.at(p.index).distance*(body.face(p).sense ? 1. : -1.);
                    const double dc = specs.at(c.index).distance*(body.face(c).sense ? 1. : -1.);
                    const double ratio = (cylinder.radius()+dc)/cylinder.radius();
                    if (std::abs(cosine)>angularResolution() && ratio>0.) {
                        const Vec3 center = ellipse.center()+(dp/cosine)*axis;
                        const Vec3 x = (ellipse.xRadius()*ratio)*ellipse.xAxis();
                        const Vec3 y = (ellipse.yRadius()*ratio)*ellipse.yAxis();
                        const auto a = cross(x,axis), b = cross(y,axis);
                        const double r = cylinder.radius()+dc;
                        const double error = std::abs(dot(center-plane.origin(),n)-dp) + std::abs(dot(x,n)) +
                            std::abs(dot(y,n)) + norm(cross(center-cylinder.frame().origin(),axis)) +
                            std::abs(norm(a)-r) + std::abs(norm(b)-r) + 2.*std::abs(dot(a,b))/r;
                        if (error <= tolerance) {
                            auto candidate = std::make_shared<Ellipse<3>>(center,ellipse.xAxis(),ellipse.yAxis(),
                                                                         ratio*ellipse.xRadius(),ratio*ellipse.yRadius());
                            const auto phase = [&](Vec3 v,double near) {
                                const double t = std::atan2(dot(v,y)/squaredNorm(y),dot(v,x)/squaredNorm(x));
                                return t + kTwoPi*std::round((near-t)/kTwoPi);
                            };
                            const double lo = phase(from-center,edge.range.lo), hi = phase(to-center,edge.range.hi);
                            if (hi>lo && hi-lo<=kTwoPi && distance(candidate->point(lo),from)<=tolerance &&
                                distance(candidate->point(hi),to)<=tolerance) {
                                raw.curve = std::move(candidate);
                                raw.range = {lo,hi};
                            }
                        }
                    }
                }
            }
            // Le ellissi dei due cilindri incidenti si riducono per omotetia
            // quando entrambi i raggi cambiano della stessa quantità.
            if (!raw.curve && edge.curve->type() == CurveType::Ellipse &&
                support(first)->type() == SurfaceType::Cylinder && support(second)->type() == SurfaceType::Cylinder) {
                const auto &ellipse = static_cast<const Ellipse<3> &>(*edge.curve);
                const auto &a = static_cast<const CylindricalSurface &>(*support(first));
                const auto &b = static_cast<const CylindricalSurface &>(*support(second));
                const double da = specs.at(first.index).distance * (body.face(first).sense ? 1. : -1.);
                const double db = specs.at(second.index).distance * (body.face(second).sense ? 1. : -1.);
                // La proiezione dell'ellisse su ciascun piano normale
                // all'asse deve essere il cerchio del cilindro, su tutto il giro.
                const auto onCylinder = [&](const CylindricalSurface &c) {
                    const Vec3 axis = c.frame().zDir();
                    const Vec3 x = ellipse.xRadius() * cross(ellipse.xAxis(), axis);
                    const Vec3 y = ellipse.yRadius() * cross(ellipse.yAxis(), axis);
                    const double centerError = norm(cross(ellipse.center() - c.frame().origin(), axis));
                    // Il centro deriva da coordinate globali, i semiassi
                    // sono vettori locali. Certifica separatamente le due
                    // quantità mantenendo il limite geometrico complessivo.
                    const double error = std::abs(norm(x) - c.radius()) + std::abs(norm(y) - c.radius())
                        + 2. * std::abs(dot(x, y)) / c.radius();
                    const double roundoff = 512 * kMachineEpsilon * std::max(1., ellipse.xRadius());
                    const double placement = kMachineEpsilon * (norm(ellipse.center()) + norm(c.frame().origin()));
                    return centerError + error <= tolerance && error <= roundoff && centerError <= roundoff + placement;
                };
                if (da == db && da < 0. && a.radius() + da > tolerance && a.radius() == b.radius()
                    && onCylinder(a) && onCylinder(b)) {
                    const double ratio = (a.radius() + da) / a.radius();
                    auto candidate = std::make_shared<Ellipse<3>>(ellipse.center(), ellipse.xAxis(), ellipse.yAxis(),
                                                                 ratio * ellipse.xRadius(), ratio * ellipse.yRadius());
                    const auto project = [&](const Vec3 &p, double near) {
                        const Vec3 v = p - ellipse.center();
                        const double t = std::atan2(dot(v, ellipse.yAxis()) / ellipse.yRadius(), dot(v, ellipse.xAxis()) / ellipse.xRadius());
                        return t + kTwoPi * std::round((near - t) / kTwoPi);
                    };
                    const double lo = project(from, edge.range.lo), hi = project(to, edge.range.hi);
                    if (hi > lo && hi - lo <= kTwoPi && distance(candidate->point(lo), from) <= localTolerance
                        && distance(candidate->point(hi), to) <= localTolerance) {
                        raw.curve = std::move(candidate);
                        raw.range = {lo, hi};
                    }
                }
            }
            // L'intersezione di due cilindri di pari raggio può essere
            // rappresentata da una spline dopo una booleana. Ricostruire
            // le due sezioni bisettrici dai supporti prima di ridurre il
            // raggio, senza proiettare il vecchio bordo quasi tangente.
            if (!raw.curve && edge.curve && edge.curve->type() == CurveType::BSpline &&
                support(first)->type() == SurfaceType::Cylinder && support(second)->type() == SurfaceType::Cylinder) {
                const auto &a = static_cast<const CylindricalSurface &>(*support(first));
                const auto &b = static_cast<const CylindricalSurface &>(*support(second));
                const double da = specs.at(first.index).distance * (body.face(first).sense ? 1. : -1.);
                const double db = specs.at(second.index).distance * (body.face(second).sense ? 1. : -1.);
                const Vec3 u = a.frame().zDir(), v = b.frame().zDir(), n = cross(u,v);
                const Vec3 delta = b.frame().origin() - a.frame().origin();
                const double scale = norm(a.frame().origin()) + norm(b.frame().origin());
                const double noise = kMachineEpsilon * (scale + 64.*std::max({1., norm(delta), a.radius()}));
                const double radius = a.radius()+da;
                if (da==db && da<0. && radius>tolerance && a.radius()==b.radius() &&
                    norm(n)>=.1 && std::abs(dot(delta,n))<=std::min(noise,tolerance)*norm(n)) {
                    const Vec3 center = a.frame().origin()+u*(dot(cross(delta,v),n)/squaredNorm(n));
                    for (double sign : {-1.,1.}) {
                        // La distanza fra gli assi da sola non limita
                        // l'errore della somma di coordinate lontane.
                        if (norm(cross(center-a.frame().origin(),u)) > tolerance ||
                            norm(cross(center-b.frame().origin(),v)) > tolerance) break;
                        const Vec3 x = normalized(u+sign*v), y = normalized(n);
                        const double ratio = norm(cross(u,x));
                        const auto angle = [&](Vec3 q) {
                            return std::atan2(dot(q-center,y),ratio*dot(q-center,x));
                        };
                        const double lo=angle(from);
                        double end=angle(to);
                        while (end-lo>kPi) end-=kTwoPi;
                        while (end-lo< -kPi) end+=kTwoPi;
                        if (std::abs(end-lo)<=angularResolution()) continue;
                        const bool forward=end>lo;
                        const auto candidate=std::make_shared<Ellipse<3>>(center,x,forward?y:-y,radius/ratio,radius);
                        const Interval range=forward?Interval{lo,end}:Interval{-lo,-end};
                        if (distance(candidate->point(range.lo),from)>localTolerance ||
                            distance(candidate->point(range.hi),to)>localTolerance) continue;
                        const auto *curve=dynamic_cast<const BSplineCurve<3> *>(edge.curve.get());
                        if (!curve) continue;
                        // La curva sorgente deve giacere sullo stesso piano
                        // bisettore. Il limite sui poli copre tutta la spline.
                        const Vec3 normal=cross(x,y);
                        const auto onPlane=[&](Vec3 p) {
                            return std::abs(dot(p-center,normal))<=localTolerance;
                        };
                        if (!std::all_of(curve->poles().begin(),curve->poles().end(),onPlane)) continue;
                        raw.curve=candidate;
                        raw.range=range;
                        break;
                    }
                }
            }
            if (!raw.curve) try {
                raw.curve = fitCurveImpl(at, edge.range, edge.curve->breakpoints(edge.range), tolerance,
                                         nullptr, nullptr, false, work);
            } catch (const CurveFitRefinementLimit &) {
                // In tangenza il sistema di intersezione perde rango.
                // Estrarre la stessa isoparametrica dalla pezza parallela.
                if (!exactShell || replacing || railParent.count(index) || !stabilize ||
                    edge.curve->type()!=CurveType::BSpline) throw;
                auto a=uses[0], b=uses[1];
                if (support(body.finFace(a))->type()!=SurfaceType::BSpline) std::swap(a,b);
                const auto f=body.finFace(a), g=body.finFace(b);
                const auto d=specs.at(f.index).distance;
                if (support(f)->type()!=SurfaceType::BSpline || support(g)->type()!=SurfaceType::Cylinder ||
                    d==0. || d!=specs.at(g.index).distance || body.fin(a).edge!=e || body.fin(b).edge!=e) throw;
                const auto *line=dynamic_cast<const Line<2> *>(body.fin(a).pcurve.get());
                if (!line || line->direction().x()!=1. || line->direction().y()!=0. || line->origin().x()!=0.) throw;
                const auto &surf=static_cast<const BSplineSurface&>(*support(f));
                const double v=line->origin().y();
                if ((v!=surf.vDomain().lo && v!=surf.vDomain().hi) ||
                    edge.range.lo<surf.uDomain().lo || edge.range.hi>surf.uDomain().hi) throw;
                const auto round=detail::circularSectionOffset(surf,body.face(f).sense ? d:-d,tolerance);
                if (!round) throw;
                const auto &cylinder=static_cast<const CylindricalSurface&>(*support(g));
                const double radius=cylinder.radius()+(body.face(g).sense ? d:-d);
                const auto boundary=std::make_shared<BSplineCurve<3>>(round->vIsoCurve(v));
                if (distance(boundary->point(edge.range.lo),from)>tolerance ||
                    distance(boundary->point(edge.range.hi),to)>tolerance ||
                    !onOffsetCylinder(*boundary,cylinder,radius,tolerance)) throw;
                raw.curve=boundary;
            }
        }
        // Un bordo che inverte il proprio verso segnala una cavita' che ha
        // superato le pareti opposte: non accettare un volume ripiegato.
        for (int k = 0; k <= 16; ++k) {
            const double t = edge.range.lo + edge.range.length() * k / 16.0;
            const Vec3 a = edge.curve->derivative(t), b = raw.curve->derivative(raw.range.lo + raw.range.length() * k / 16.0);
            if (dot(a, b) < -1e-8 * norm(a) * norm(b))
                throw std::domain_error("offset cucito: lo spessore inverte un bordo della cavita'");
        }
        raw.hasRange = true;
        model.edges[slot] = std::move(raw);
    });
    for (std::size_t i = 0; i < contacts.size(); ++i)
        if (contacts[i]) generators.insert(edgeIds[i]);
    for (const auto &edge : additions) {
        const int from = pointOf.at(root(edge.start));
        const int to = edge.toTip ? edge.end : pointOf.at(root(edge.end));
        bridges[{from,to}] = int(model.edges.size());
        model.edges.push_back({from,to,edge.curve,true,edge.range});
    }
    for (const auto &[id,trim] : junctions) {
        const int from = pointOf.at(trim.end), to = splitPoints.at({id,trim.end});
        bridges[{from,to}] = int(model.edges.size());
        model.edges.push_back({from,to,trim.arc,true,trim.range});
    }
    std::vector<FaceId> sources;
    for (const auto &[index, spec] : specs)
        if (!spec.collapse) sources.push_back(FaceId{index});
    std::vector<std::vector<PlanePCurveContract>> contracts(sources.size());
    std::vector<detail::RawFace> fitted(sources.size());
    const auto largeGrids = std::count_if(sources.begin(), sources.end(), [&](FaceId id) {
        const auto target = support(id);
        const auto *spline = dynamic_cast<const BSplineSurface *>(target.get());
        return spline && specs.at(id.index).distance != 0. &&
               std::size_t(spline->uPoleCount()) * spline->vPoleCount() >= 4096;
    });
    // Con molte reti grandi conservare il limite di quattro fit simultanei.
    // Negli altri casi si sovrappongono anche i calcoli delle curve UV.
    fitOrdered(sources.size(), largeGrids > 2 ? 4u : 8u, [&](std::size_t slot, OffsetWork work) {
        const int index = sources[slot].index;
        const auto &spec = specs.at(index);
        const auto &face = body.face(FaceId{index});
        detail::RawFace raw;
        raw.sense = face.sense;
        Interval ur{1e300, -1e300}, vr{1e300, -1e300};
        // Prima le SP-curve sull'offset esatto, poi il supporto approssimato.
        // I poli contengono tutto il contorno UV (inviluppo convesso), anche
        // i prolungamenti che la vecchia finestra campionata non comprendeva.
        const double signedDistance = face.sense ? spec.distance : -spec.distance;
        const auto targetSupport = support(FaceId{index});
        std::shared_ptr<const BSplineSurface> round;
        if (signedDistance != 0. && face.surface->type() == SurfaceType::BSpline) {
            try {
                round = detail::circularSectionOffset(static_cast<const BSplineSurface &>(*face.surface), signedDistance, tolerance);
            } catch (const std::domain_error &) {
                // Sezione singolare o non riconosciuta: resta il fit generale.
            }
        }
        const Surface &projectionSupport = round ? *round : *targetSupport;
        const double projectionDistance = round ? 0. : signedDistance;
        const auto planeSupport=targetSupport->type()==SurfaceType::Plane
            ? (spec.distance==0.0 ? targetSupport : offsetSurfaceImpl(*targetSupport,signedDistance,{}, {},tolerance,false,!continueSupports))
            : SurfacePtr{};
        for (LoopId l : face.loops) {
            std::vector<detail::RawFin> loop;
            for (FinId finId : body.loopFins(l)) {
                const auto &fin = body.fin(finId);
                if (removedEdges.count(fin.edge.index))
                    continue;
                const int e = railParent.count(fin.edge.index) ? railRoot(fin.edge.index) : fin.edge.index;
                // Due anelli completi possono avere cuciture diverse.
                // La tangente a meta' intervallo non confronta lo stesso
                // punto geometrico. Il verso e' quello del piano orientato.
                const auto parallelSense = [](const auto &a, const auto &b) {
                    if (a.curve->type()==CurveType::Circle && b.curve->type()==CurveType::Circle &&
                        a.range.length()>=kTwoPi-angularResolution() && b.range.length()>=kTwoPi-angularResolution()) {
                        const auto &x = static_cast<const Circle<3> &>(*a.curve);
                        const auto &y = static_cast<const Circle<3> &>(*b.curve);
                        return dot(cross(x.xAxis(),x.yAxis()),cross(y.xAxis(),y.yAxis())) >= 0.;
                    }
                    return dot(a.curve->derivative((a.range.lo+a.range.hi)*.5),
                               b.curve->derivative((b.range.lo+b.range.hi)*.5)) >= 0.;
                };
                const bool sense = fin.sense != (e != fin.edge.index && railReversed.at(fin.edge.index));
                const auto &targetEdge = model.edges[std::size_t(rawEdgeOf.at(e))];
                const auto &sourceEdge = body.edge(fin.edge);
                if (sameUV.at(rawEdgeOf.at(e))) {
                    const auto pc=circleChart(*face.surface,fin.pcurve,sourceEdge.range);
                    for(double t:{sourceEdge.range.lo,sourceEdge.range.hi}) {
                        auto uv=pc->point(t);
                        ur.lo=std::min(ur.lo,uv.x());ur.hi=std::max(ur.hi,uv.x());
                        vr.lo=std::min(vr.lo,uv.y());vr.hi=std::max(vr.hi,uv.y());
                    }
                    loop.push_back({rawEdgeOf.at(e),sense,pc,tolerance});
                    continue;
                }
                if (capUV.count(finId.index)) {
                    loop.push_back({rawEdgeOf.at(e),sense,capUV.at(finId.index),exactIsos.count(finId.index) ? std::min(tolerance,marchingFitTolerance()) : tolerance});
                    for (double t : {targetEdge.range.lo,targetEdge.range.hi}) {
                        const auto uv=capUV.at(finId.index)->point(t);
                        ur.lo=std::min(ur.lo,uv.x()); ur.hi=std::max(ur.hi,uv.x());
                        vr.lo=std::min(vr.lo,uv.y()); vr.hi=std::max(vr.hi,uv.y());
                    }
                    continue;
                }
                if (generators.count(e) && targetSupport->type()==SurfaceType::Cone) {
                    // All’apice la proiezione non ha longitudine unica.
                    // La generatrice ha u costante e v affine in lunghezza.
                    const auto &cone = static_cast<const ConicalSurface &>(*targetSupport);
                    const Vec3 axis=cone.frame().zDir();
                    const auto p=targetEdge.curve->point(.5*targetEdge.range.length());
                    const auto u=projectPoint(cone,p).u;
                    const auto v=dot(model.points[targetEdge.start]-cone.frame().origin(),axis)/std::cos(cone.semiAngle());
                    const auto slope=dot(targetEdge.curve->derivative(0.),axis)>0. ? 1. : -1.;
                    loop.push_back({rawEdgeOf.at(e),sense,std::make_shared<Line<2>>(Vec2(u,v),Vec2(0.,slope)),tolerance});
                    continue;
                }
                // Vicino al polo pochi ulp sul punto globale diventano
                // rumore angolare. Portare i poli nel sistema del cono
                // prima di valutare la curva, senza cambiare il parametro.
                CurvePtr<3> localSeam;
                if ((junctions.count(e) || mitreSeams.count(e)) && targetSupport->type()==SurfaceType::Cone) {
                    const auto &cone=static_cast<const ConicalSurface &>(*targetSupport);
                    localSeam=transformCurve(targetEdge.curve,Transform3::fromFrame(cone.frame()).inverted());
                }
                const bool aligned = parallelSense(targetEdge,sourceEdge);
                const auto uvAt = [&](double t) {
                    const double fraction = (t - targetEdge.range.lo) / targetEdge.range.length();
                    const double source = sourceEdge.range.lo + (aligned ? fraction : 1.0 - fraction) * sourceEdge.range.length();
                    if (localSeam) {
                        // La vecchia quota può trovarsi oltre l'apice.
                        // Ricavare la fase sul ramo positivo del nuovo bordo.
                        const auto &cone = static_cast<const ConicalSurface &>(*targetSupport);
                        const auto p = localSeam->point(t);
                        const auto mid = localSeam->point(.5);
                        const double phase = std::atan2(mid.y(),mid.x());
                        const double u = phase+std::remainder(std::atan2(p.y(),p.x())-phase,kTwoPi);
                        return Vec3(u,p.z()/std::cos(cone.semiAngle()),0.);
                    }
                    auto seed=supportUV(finId,source);
                    for(int endpoint=0;endpoint<2;++endpoint) {
                        const int v=representative((endpoint==0?body.edgeStart(fin.edge):body.edgeEnd(fin.edge)).index);
                        auto moved=movedVertexUV.find({v,targetSupport.get()});
                        if(moved!=movedVertexUV.end()) {
                            const double part=(source-sourceEdge.range.lo)/sourceEdge.range.length();
                            seed+=(endpoint==0?1-part:part)*(moved->second-supportUV(finId,endpoint==0?sourceEdge.range.lo:sourceEdge.range.hi));
                        }
                    }
                    const Vec2 uv = projectLocal(projectionSupport, targetEdge.curve->point(t), seed, projectionDistance);
                    return Vec3(uv.x(), uv.y(), 0);
                };
                if (planeSupport && targetEdge.curve->type() == CurveType::Line) {
                    const auto pc = exactPCurve(*planeSupport, targetEdge.curve, targetEdge.range, tolerance);
                    if (pc && pc->type() == CurveType::Line) {
                        // La differenza fra due mappe affini ha norma convessa.
                        // I due estremi certificano l'intero intervallo.
                        for (double t : {targetEdge.range.lo, targetEdge.range.hi}) {
                            const Vec2 uv = pc->point(t);
                            if (distance(planeSupport->point(uv.x(), uv.y()), targetEdge.curve->point(t)) > tolerance)
                                throw std::domain_error("offset: proiezione della retta fuori tolleranza");
                            ur.lo = std::min(ur.lo, uv.x()); ur.hi = std::max(ur.hi, uv.x());
                            vr.lo = std::min(vr.lo, uv.y()); vr.hi = std::max(vr.hi, uv.y());
                        }
                        loop.push_back({rawEdgeOf.at(e), sense, pc, tolerance});
                        continue;
                    }
                }
                const auto planeData=planeSupport ? detail::planePCurveErrorBound(targetEdge.curve,planeSupport,targetEdge.range)
                                                   : detail::PlanePCurveFitData{};
                double rate = 1.0;
                for (int k = 0; !planeData.projection && k <= 16; ++k) {
                    const auto uv = uvAt(targetEdge.range.lo + targetEdge.range.length() * k / 16.0);
                    Vec3 jet[4];
                    seamJet(projectionSupport, projectionDistance, uv.x(), uv.y(), jet);
                    rate = std::max({rate, norm(jet[Surface::derivativeIndex(1, 0, 1)]), norm(jet[Surface::derivativeIndex(0, 1, 1)])});
                }
                std::shared_ptr<BSplineCurve<3>> curve;
                if (planeData.projection)
                    curve = fitPlanePCurveCertified(uvAt, targetEdge.range, planeData.breaks, 0.1 * tolerance, planeData.projection);
                else {
                    try {
                        curve = fitCurve(uvAt, targetEdge.range, {}, 0.1 * tolerance / rate);
                    } catch (const CurveFitRefinementLimit &) {
                        // Conservare la fase anche per gli archi parziali vicini all'apice.
                        if (targetSupport->type()==SurfaceType::Cone && targetEdge.curve->type()==CurveType::Circle) {
                            const auto shifted = signedDistance==0. ? targetSupport :
                                offsetSurface(*targetSupport,signedDistance,targetSupport->uDomain(),targetSupport->vDomain(),tolerance);
                            CurvePtr<2> pc;
                            if (targetEdge.start==targetEdge.end)
                                pc=exactPCurve(*shifted,targetEdge.curve,targetEdge.range,tolerance);
                            else if (const auto *cone=dynamic_cast<const ConicalSurface *>(shifted.get()))
                                pc=coneSectionUV(*cone,static_cast<const Circle<3> &>(*targetEdge.curve),tolerance);
                            if (pc && pc->type()==CurveType::Line) {
                                for (double t : {targetEdge.range.lo,targetEdge.range.hi}) {
                                    const Vec2 uv = pc->point(t);
                                    ur.lo = std::min(ur.lo,uv.x()); ur.hi = std::max(ur.hi,uv.x());
                                    vr.lo = std::min(vr.lo,uv.y()); vr.hi = std::max(vr.hi,uv.y());
                                }
                                loop.push_back({rawEdgeOf.at(e),sense,pc,tolerance});
                                continue;
                            }
                        }
                        if (!round) throw;
                        // Derivate unilaterali sui nodi del bordo, stesso budget UV.
                        curve = fitCurve(uvAt, targetEdge.range, targetEdge.curve->breakpoints(targetEdge.range), 0.1 * tolerance / rate);
                    }
                }
                std::vector<Vec2> poles;
                for (const auto &p : curve->poles())
                    poles.emplace_back(p.x(), p.y());
                auto pc = std::make_shared<BSplineCurve<2>>(curve->degree(), curve->knots(), poles);
                const double budget = fin.pcurveTolerance + std::max(edgeBudgets[std::size_t(rawEdgeOf.at(e))], 10.0 * tolerance);
                if(planeData.residual) {
                    requirePlanePCurve(pc,targetEdge.range,planeData.residual,budget);
                    contracts[slot].push_back({int(slot),rawEdgeOf.at(e),budget});
                }
                for (const Vec2 &uv : pc->poles()) {
                    ur.lo = std::min(ur.lo, uv.x()); ur.hi = std::max(ur.hi, uv.x());
                    vr.lo = std::min(vr.lo, uv.y()); vr.hi = std::max(vr.hi, uv.y());
                }
                loop.push_back({rawEdgeOf.at(e), sense, pc, budget});
            }
            if (!loop.empty())
                raw.loops.push_back(std::move(loop));
        }
        if (raw.loops.empty())
            throw std::domain_error("offset cucito: faccia senza contorno dopo la contrazione");
        const auto pad = [](Interval &range) {
            const double margin = 64.0 * kMachineEpsilon * std::max({1.0, std::fabs(range.lo), std::fabs(range.hi)});
            range.lo -= margin; range.hi += margin;
        };
        // Finestra continua del meridiano. La stessa fase può essere
        // scritta a un giro di distanza su due bordi adiacenti.
        if (analyticRings && !replacing && targetSupport->type()==SurfaceType::Torus &&
            raw.loops.size()==1 && signedDistance!=0.) {
            Interval meridian{1e300,-1e300};
            bool valid=true;
            double first=0.,previous=0.;
            for (const auto &fin:raw.loops.front()) {
                const auto *line=dynamic_cast<const Line<2> *>(fin.pcurve.get());
                if(!line){valid=false;break;}
                const auto &r=model.edges.at(fin.edge).range;
                double a=line->point(fin.sense ? r.lo:r.hi).y(), b=line->point(fin.sense ? r.hi:r.lo).y();
                if(meridian.lo>meridian.hi) first=previous=a;
                const auto shift=kTwoPi*std::round((previous-a)/kTwoPi);
                a+=shift;b+=shift;
                if(std::abs(a-previous)>angularResolution()){valid=false;break;}
                meridian.lo=std::min({meridian.lo,a,b});meridian.hi=std::max({meridian.hi,a,b});
                previous=b;
            }
            if(valid && std::abs(previous-first)<=angularResolution())vr=meridian;
        }
        const Interval trimmedV = vr;
        pad(ur); pad(vr);
        if (face.surface->isUPeriodic() && ur.length() >= 0.98 * face.surface->uPeriod())
            ur = face.surface->uDomain();
        if (face.surface->isVPeriodic() && vr.length() >= 0.98 * face.surface->vPeriod())
            vr = face.surface->vDomain();
        const auto followsTrim = [&](const Surface &candidate) {
            for (const auto &loop : raw.loops) for (const auto &fin : loop) {
                const auto &edge = model.edges[std::size_t(fin.edge)];
                for (int k = 0; k <= 64; ++k) {
                    const double t = edge.range.lo + edge.range.length() * k / 64.0;
                    const auto uv = fin.pcurve->point(t);
                    if (distance(candidate.point(uv.x(), uv.y()), edge.curve->point(t)) > fin.pcurveTolerance)
                        return false;
                }
            }
            return true;
        };
        bool trimChecked = false;
        try {
            if (continueSupports) {
                auto trim = raw;
                trim.surface = targetSupport;
                detail::requireRegularOffsetTrim(model, trim, signedDistance, ur, vr, tolerance);
            }
            if (planeSupport)
                raw.surface = planeSupport;
            else if (spec.distance == 0.0)
                raw.surface = targetSupport;
            else if (round) {
                if (!continueSupports) requireOffsetBelowCurvature(*targetSupport, signedDistance, ur, vr);
                requireContinuousNormals(static_cast<const BSplineSurface &>(*targetSupport), signedDistance, ur, vr, tolerance);
                raw.surface = std::make_shared<BSplineSurface>(extendBSplineSurface(*round, ur, vr));
            } else {
                auto fitSupport = targetSupport;
                if (targetSupport->type() == SurfaceType::Revolution) {
                    const auto &revolution = static_cast<const RevolutionSurface &>(*targetSupport);
                    const auto *meridian = dynamic_cast<const BSplineCurve<3> *>(revolution.meridian().get());
                    const auto domain = revolution.vDomain();
                    // La giunzione puo' cadere sul prolungamento del meridiano.
                    // Estendi il tratto sorgente prima del fit certificato, cosi'
                    // anche il supporto emesso include il contorno rifilato.
                    if (meridian && (trimmedV.lo < domain.lo || trimmedV.hi > domain.hi)) {
                        auto extended = std::make_shared<BSplineCurve<3>>(extendBSpline(*meridian, vr.lo, vr.hi));
                        fitSupport = std::make_shared<RevolutionSurface>(extended, revolution.axisPoint(),
                                                                         revolution.axisDirection());
                    }
                }
                if (exactShell && fitSupport->type()==SurfaceType::BSpline &&
                    !fitSupport->isUPeriodic() && !fitSupport->isVPeriodic()) {
                    // L'intersezione ha già determinato le SP-curve su S+dN.
                    // Conservarne la base anche sul dominio prolungato, se
                    // il certificato copre ciascuna campata del supporto.
                    const auto &s=static_cast<const BSplineSurface &>(*fitSupport);
                    requireOffsetBelowCurvature(s,signedDistance,ur,vr);
                    requireContinuousNormals(s,signedDistance,ur,vr,tolerance);
                    // Sulle reti estese le inversioni e le quadrature della
                    // parallela ripetono il jet di ordine superiore della base.
                    // Prova il fit adattivo con gli stessi limiti su celle e
                    // rifili. Se non basta conserva S+dN, come sulle reti corte.
                    if (std::size_t(s.uPoleCount()) * s.vPoleCount() >= 4096) {
                        try {
                            auto fit = offsetSurfaceImpl(s, signedDistance, ur, vr, tolerance, false, false, work);
                            if (followsTrim(*fit)) {
                                raw.surface = std::move(fit);
                                trimChecked = true;
                            }
                        } catch (const std::domain_error &) {
                            // Il fit può esaurire il budget anche su una base regolare.
                        }
                    }
                    if (!raw.surface) try {
                        auto basis=std::static_pointer_cast<const BSplineSurface>(fitSupport);
                        if (ur.lo<s.uDomain().lo || ur.hi>s.uDomain().hi ||
                            vr.lo<s.vDomain().lo || vr.hi>s.vDomain().hi)
                            basis=std::make_shared<BSplineSurface>(extendBSplineSurface(s,ur,vr));
                        raw.surface=std::make_shared<CapOffsetSurface>(basis,signedDistance,CapOffsetSurface::Kind::Freeform);
                    } catch (const std::domain_error &) {
                        // La finestra rettangolare può contenere singolarità
                        // esterne al rifilo. Rimane il percorso preesistente.
                    }
                }
                if (!raw.surface)
                    raw.surface = offsetSurfaceImpl(*fitSupport, signedDistance, ur, vr, tolerance, false, !continueSupports, work);
            }
        } catch (const OffsetCurvatureError &failure) {
            const auto point = spec.replacement ? std::nullopt : curvatureSourcePoint(body, FaceId{index}, failure);
            throw OffsetCurvatureError(failure.what(), failure.radius, {}, point);
        }
        if (spec.distance == 0.0 && raw.surface->type() == SurfaceType::BSpline)
            raw.surface = std::make_shared<BSplineSurface>(extendBSplineSurface(static_cast<const BSplineSurface &>(*raw.surface), ur, vr));
        if (!trimChecked && !followsTrim(*raw.surface))
            throw std::domain_error("offset cucito: bordo rifilato fuori tolleranza");
        fitted[slot] = std::move(raw);
    });
    model.faces = std::move(fitted);
    if (!bridges.empty()) closeDraftLoops(model,bridges);
    for (auto [face,edge] : conicalRails) {
        const auto &cone = static_cast<const ConicalSurface &>(*body.face(FaceId{face}).surface);
        if (trimConeTip(model,rawEdgeOf.at(railRoot(edge)),cone,-specs.at(face).distance,tolerance))
            sources.emplace_back(face);
    }
    std::vector<PlanePCurveContract> planeContracts;
    for (const auto &group : contracts)
        planeContracts.insert(planeContracts.end(), group.begin(), group.end());
    OffsetResult result;
    detail::AssemblyMap emitted;
    result.body = detail::assembleBody(model, false, &result.notes, planeContracts.empty() && collapsedRails.empty() ? nullptr : &emitted);
    requireEmittedPlanePCurves(model,result.body,emitted,planeContracts,tolerance);
    result.history = offsetFaceHistory(input, result.body, sources);
    std::map<int,std::vector<HistoryLink>> origins;
    for (const auto &[face,rail] : collapsedRails) {
        const auto edge=emitted.edges.at(rawEdgeOf.at(railRoot(rail)));
        if (edge.valid()) origins[edge.index].push_back({0,EntityKind::Face,face,HistoryRelation::Generated});
    }
    for (auto &[edge,links]:origins)
        result.history.declareOrigins(EntityKind::Edge,edge,std::move(links));
    result.shells = int(result.body.shells().size());
    return result;
}

}

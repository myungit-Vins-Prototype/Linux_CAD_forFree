#include "fk_mapping_fit.h"
#include "fk_bspline_surface.h"
#include "fk_cancel.h"
#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
namespace ForgeCad::Kernel::detail {
namespace {
void require(bool b, const char *m) {
    if (!b)
        throw std::domain_error(m);
}
}
using Cell = std::array<std::array<Vec3, 6>, 6>;
Vec3 bezierPoint(std::array<Vec3, 6> p, int degree, double t) {
    for (int n = degree; n > 0; --n)
        for (int i = 0; i < n; ++i)
            p[i] = (1 - t) * p[i] + t * p[i + 1];
    return p[0];
}
Vec3 cellPoint(const Cell &p, double u, double v, int degree) {
    std::array<Vec3, 6> rows;
    for (int i = 0; i <= degree; ++i)
        rows[i] = bezierPoint(p[i], degree, v);
    return bezierPoint(rows, degree, u);
}
// P0,D0,P(1/3),P(2/3),D1,P1 -> poli Bezier quintici.
std::array<Vec3, 6> quintic(const std::array<Vec3, 6> &f) {
    // Lavoro rispetto a P0: evita combinazioni di coordinate globali grandi.
    const auto origin = f[0];
    std::array<Vec3, 6> p;
    p[0] = Vec3();
    p[1] = f[1] / 5.;
    p[5] = f[5] - origin;
    p[4] = p[5] - f[4] / 5.;
    const auto a = 243 * (f[2] - origin) - 80 * p[1] - 10 * p[4] - p[5];
    const auto b = 243 * (f[3] - origin) - 10 * p[1] - 80 * p[4] - 32 * p[5];
    p[2] = (2 * a - b) / 120.;
    p[3] = (2 * b - a) / 120.;
    for (auto &q : p)
        q += origin;
    return p;
}
// Fit per celle bicubiche Hermite; i nodi sorgenti restano espliciti.
// La griglia e' raffinata in base allo scarto misurato nello stesso dominio UV.
SurfacePtr fitMappingSurface(std::vector<double> us, std::vector<double> vs,
    const std::function<Vec3(double, double)> &f, const MappingJetFunction &analyticJet, double tolerance,
    double &deviation, double derivativeFraction, int degree, double uPeriod, double vPeriod,
    const MappingWork &work, const MappingPrepareFunction &prepareV) {
    require(us.size() >= 2 && vs.size() >= 2, "Deformazione: dominio senza campate.");
    require(std::isfinite(tolerance) && tolerance > 0, "Deformazione: tolleranza di fit non valida.");
    const auto validGrid = [](const std::vector<double> &grid) {
        for (std::size_t i = 0; i < grid.size(); ++i)
            if (!std::isfinite(grid[i]) || (i && (!(grid[i] > grid[i - 1])
                    || !std::isfinite(grid[i] - grid[i - 1])))) return false;
        return true;
    };
    require(validGrid(us) && validGrid(vs), "Deformazione: griglia di fit non valida.");
    require(std::isfinite(derivativeFraction) && derivativeFraction > 0 && derivativeFraction <= .05,
        "Deformazione: passo delle derivate non valido.");
    require(degree == 3 || degree == 5, "Deformazione: grado di fit non supportato.");
    const auto value = [&](double u, double v) {
        const auto point = f(u, v);
        require(isFinite(point), "Deformazione: valore della mappa non finito.");
        return point;
    };
    const auto finiteDistance = [](const Vec3 &a, const Vec3 &b) {
        const double error = distance(a, b);
        require(std::isfinite(error), "Deformazione: residuo di fit non finito.");
        return error;
    };
    using Jet = MappingJet;
    const auto originalU = us, originalV = vs;
    struct Stencil {
        std::array<double, 5> positions, weights;
    };
    const auto stencil = [derivativeFraction](double t, int side, const std::vector<double> &grid) {
        const auto it = std::lower_bound(grid.begin(), grid.end(), t);
        require(it != grid.end() && *it == t, "Deformazione: nodo del fit assente.");
        const auto k = std::size_t(it - grid.begin());
        const double left = k ? t - grid[k - 1] : 0., right = k + 1 < grid.size() ? grid[k + 1] - t : 0.;
        const double width = side < 0 ? left : side > 0 ? right : std::min(left, right);
        // Un passo sub-ULP può distinguere t da t+h, ma far coincidere
        // due campioni successivi. In quel caso distribuire i cinque
        // campioni nella stessa campata, conservando i nodi del fit.
        const double requested = derivativeFraction * width;
        const double h = requested <= std::numeric_limits<double>::epsilon() * std::abs(t)
                       ? width / 8. : requested;
        require(h > 0 && t + h != t && t - h != t, "Deformazione: campata numericamente degenere.");
        Stencil out;
        if (side) {
            const double c[5] = { -25, 48, -36, 16, -3 };
            for (int i = 0; i < 5; ++i) {
                out.positions[i] = t + side * i * h;
                out.weights[i] = side * c[i] / (12 * h);
            }
        } else {
            const double c[5] = { 1, -8, 0, 8, -1 };
            for (int i = 0; i < 5; ++i) {
                out.positions[i] = t + (i - 2) * h;
                out.weights[i] = c[i] / (12 * h);
            }
        }
        for (int i = 1; i < 5; ++i)
            require(out.positions[i] != out.positions[i - 1], "Deformazione: campata numericamente degenere.");
        return out;
    };
    // Derivate da un lato solo sui nodi sorgenti; altrove il lato non conta.
    const auto computeJet = [&](double u, double v, int su, int sv) {
        if (analyticJet) {
            auto result = analyticJet(u, v, su, sv);
            require(isFinite(result.p) && isFinite(result.pu) && isFinite(result.pv) && isFinite(result.puv),
                "Deformazione: jet analitico non finito.");
            return result;
        }
        const auto a = stencil(u, su, us), b = stencil(v, sv, vs);
        Jet result;
        result.p = value(u, v);
        long double pu[3] = { }, pv[3] = { }, puv[3] = { };
        std::array<Vec3, 5> x, y;
        for (int i = 0; i < 5; ++i) {
            x[i] = value(a.positions[i], v);
            y[i] = value(u, b.positions[i]);
        }
        for (int i = 0; i < 5; ++i) {
            for (int k = 0; k < 3; ++k) {
                pu[k] += static_cast<long double>(a.weights[i]) * (x[i][k] - result.p[k]);
                pv[k] += static_cast<long double>(b.weights[i]) * (y[i][k] - result.p[k]);
            }
            for (int j = 0; j < 5; ++j) {
                const Vec3 q = value(a.positions[i], b.positions[j]);
                for (int k = 0; k < 3; ++k)
                    puv[k] += static_cast<long double>(a.weights[i]) * b.weights[j]
                        * ((static_cast<long double>(q[k]) - x[i][k])
                            - (static_cast<long double>(y[j][k]) - result.p[k]));
            }
        }
        for (int k = 0; k < 3; ++k) {
            result.pu[k] = double(pu[k]);
            result.pv[k] = double(pv[k]);
            result.puv[k] = double(puv[k]);
        }
        require(
            isFinite(result.pu) && isFinite(result.pv) && isFinite(result.puv), "Deformazione: derivate non finite.");
        return result;
    };
    const std::vector<double> probes = degree == 5 ? std::vector<double> { .1, .2, .3, .4, .5, .6, .7, .8, .9 }
                                                   : std::vector<double> { .125, .25, .5, .75, .875 };
    for (int round = 0; round < 24; ++round) {
        cancellationPoint();
        const std::size_t nu = us.size() - 1, nv = vs.size() - 1;
        require(nu <= 65536 / nv && (degree * nu + 1) <= 200000 / (degree * nv + 1),
            "Deformazione: griglia NURBS oltre il budget.");
        // Il passo delle derivate segue il raffinamento: un passo fisso sul
        // dominio iniziale attraversava dettagli NURBS anche nelle celle fini.
        // I jet di un giro si calcolano una volta per nodo e per lato: due posti
        // per nodo in ogni direzione (lato sinistro e destro, lo stesso posto
        // quando il lato non conta).
        struct Side { double at; int side; };
        const auto sidesOf = [](const std::vector<double> &grid, const std::vector<double> &original) {
            std::vector<Side> sides;
            sides.reserve(2 * grid.size());
            for (double t : grid) {
                const bool source = std::binary_search(original.begin(), original.end(), t);
                sides.push_back({ t, source ? -1 : 0 });
                sides.push_back({ t, source ? 1 : 0 });
            }
            return sides;
        };
        const auto sideU = sidesOf(us, originalU), sideV = sidesOf(vs, originalV);
        const auto slot = [](std::size_t node, int side, const std::vector<Side> &sides) {
            return 2 * node + (side > 0 && sides[2 * node].side ? 1 : 0);
        };
        if (prepareV) {
            std::vector<double> needed;
            for (std::size_t j = 0; j <= nv; ++j)
                for (int side : { -1, 1 }) {
                    if (j == (side < 0 ? 0 : nv)) continue;
                    const auto &at = sideV[slot(j, side, sideV)];
                    needed.push_back(at.at);
                    if (!analyticJet)
                        for (double t : stencil(at.at, at.side, vs).positions) needed.push_back(t);
                }
            for (std::size_t j = 0; j < nv; ++j) {
                for (double q : { 0., 1. }) needed.push_back(vs[j] + (vs[j + 1] - vs[j]) * q);
                for (double q : probes) needed.push_back(vs[j] + (vs[j + 1] - vs[j]) * q);
            }
            std::sort(needed.begin(), needed.end());
            needed.erase(std::unique(needed.begin(), needed.end()), needed.end());
            prepareV(needed);
        }
        // Un jet mancato si segnala dalla cella che lo usa, come in sequenza.
        struct Node { Jet jet; std::exception_ptr error; bool ready = false; };
        std::vector<Node> jets;
        const std::size_t jetColumns = sideV.size();
        const auto prepareJet = [&](std::size_t a, std::size_t b) {
            Node &node = jets[a * jetColumns + b];
            if (node.ready) return;
            node.ready = true;
            try { node.jet = computeJet(sideU[a].at, sideV[b].at, sideU[a].side, sideV[b].side); }
            catch (const OperationCancelled &) { throw; }
            catch (...) { node.error = std::current_exception(); }
        };
        jets.resize(sideU.size() * jetColumns);
        // In sequenza ogni jet nasce quando serve; il gruppo li prepara prima.
        if (work.team && nu * nv > 1) {
            // Lati presenti: gli estremi ne hanno uno, i nodi aggiunti uno solo.
            const auto present = [](const std::vector<Side> &sides) {
                std::vector<std::size_t> slots;
                for (std::size_t a = 0; a < sides.size(); ++a)
                    if (a % 2 ? sides[a].side && a + 1 < sides.size() : !sides[a].side || a > 0) slots.push_back(a);
                return slots;
            };
            const auto rows = present(sideU), columns = present(sideV);
            work.share(rows.size() * columns.size(), 4, [&](std::size_t k) {
                prepareJet(rows[k / columns.size()], columns[k % columns.size()]);
            });
        }
        const auto jet = [&](std::size_t i, std::size_t j, int su, int sv) -> Jet {
            const auto a = slot(i, su, sideU), b = slot(j, sv, sideV);
            prepareJet(a, b);
            const Node &node = jets[a * jetColumns + b];
            if (node.error) std::rethrow_exception(node.error);
            return node.jet;
        };
        std::vector<Cell> cells(nu * nv);
        std::vector<bool> splitU(nu, false), splitV(nv, false);
        bool done = true;
        double worst = 0;
        struct Outcome { double worst = 0; bool splitU = false, splitV = false; };
        std::vector<Outcome> outcomes(nu * nv);
        work.share(nu * nv, 1, [&](std::size_t index) {
                const std::size_t i = index / nv, j = index % nv;
                Cell &cell = cells[index];
                const double hu = us[i + 1] - us[i], hv = vs[j + 1] - vs[j];
                require(hu > 0 && hv > 0, "Deformazione: campata nulla.");
                // Hermite: le celle lisce condividono punti e derivate, evitando
                // pieghe artificiali sulle linee della griglia del fit.
                if (degree == 5) {
                    const double at[6] = { 0, 0, 1. / 3., 2. / 3., 1, 1 };
                    Cell functional, rows;
                    for (int a = 0; a < 6; ++a)
                        for (int b = 0; b < 6; ++b) {
                            const double u = a <= 1 ? us[i] : a >= 4 ? us[i + 1] : us[i] + at[a] * hu;
                            const double v = b <= 1 ? vs[j] : b >= 4 ? vs[j + 1] : vs[j] + at[b] * hv;
                            const bool du = a == 1 || a == 4, dv = b == 1 || b == 4;
                            if (!du && !dv)
                                functional[a][b] = value(u, v);
                            else if (du && dv)
                                functional[a][b] = (hu * hv) * jet(a <= 1 ? i : i + 1, b <= 1 ? j : j + 1, a == 1 ? 1 : -1, b == 1 ? 1 : -1).puv;
                            else {
                                const bool derivativeU = du;
                                const double t = du ? u : v;
                                const auto &grid = du ? us : vs;
                                const auto &original = du ? originalU : originalV;
                                int side = du ? (a == 1 ? 1 : -1) : (b == 1 ? 1 : -1);
                                if (!std::binary_search(original.begin(), original.end(), t))
                                    side = 0;
                                const auto weights = stencil(t, side, grid);
                                const auto origin = value(u, v);
                                long double sum[3] = { };
                                for (int k = 0; k < 5; ++k) {
                                    const auto p
                                        = derivativeU ? value(weights.positions[k], v) : value(u, weights.positions[k]);
                                    for (int axis = 0; axis < 3; ++axis)
                                        sum[axis]
                                            += static_cast<long double>(weights.weights[k]) * (p[axis] - origin[axis]);
                                }
                                for (int axis = 0; axis < 3; ++axis)
                                    functional[a][b][axis] = (du ? hu : hv) * double(sum[axis]);
                            }
                        }
                    for (int a = 0; a < 6; ++a) {
                        const auto line = quintic(functional[a]);
                        for (int b = 0; b < 6; ++b)
                            rows[a][b] = line[b];
                    }
                    for (int b = 0; b < 6; ++b) {
                        std::array<Vec3, 6> values;
                        for (int a = 0; a < 6; ++a)
                            values[a] = rows[a][b];
                        const auto line = quintic(values);
                        for (int a = 0; a < 6; ++a)
                            cell[a][b] = line[a];
                    }
                } else
                    for (int cu = 0; cu < 2; ++cu)
                        for (int cv = 0; cv < 2; ++cv) {
                            const int su = cu ? -1 : 1, sv = cv ? -1 : 1;
                            const auto data = jet(i + cu, j + cv, su, sv);
                            const int a = cu ? 3 : 0, b = cv ? 3 : 0, a2 = cu ? 2 : 1, b2 = cv ? 2 : 1;
                            cell[a][b] = data.p;
                            cell[a2][b] = data.p + (su * hu / 3.) * data.pu;
                            cell[a][b2] = data.p + (sv * hv / 3.) * data.pv;
                            cell[a2][b2] = data.p + (su * hu / 3.) * data.pu + (sv * hv / 3.) * data.pv
                                + (su * sv * hu * hv / 9.) * data.puv;
                        }
                for (int a = 0; a <= degree; ++a)
                    for (int b = 0; b <= degree; ++b)
                        require(isFinite(cell[a][b]), "Deformazione: polo del fit non finito.");
                double alongU = 0, alongV = 0, inside = 0;
                for (double q : probes) {
                    for (double r : { 0., 1. }) {
                        alongU = std::max(
                            alongU, finiteDistance(cellPoint(cell, q, r, degree), value(us[i] + hu * q, vs[j] + hv * r)));
                        alongV = std::max(
                            alongV, finiteDistance(cellPoint(cell, r, q, degree), value(us[i] + hu * r, vs[j] + hv * q)));
                    }
                    for (double r : probes)
                        inside = std::max(
                            inside, finiteDistance(cellPoint(cell, q, r, degree), value(us[i] + hu * q, vs[j] + hv * r)));
                }
                Outcome &outcome = outcomes[index];
                outcome.worst = std::max({ alongU, alongV, inside });
                if (outcome.worst > tolerance) {
                    outcome.splitU = alongU > .5 * tolerance;
                    outcome.splitV = alongV > .5 * tolerance;
                    if (!outcome.splitU && !outcome.splitV)
                        outcome.splitU = outcome.splitV = true;
                }
        });
        for (std::size_t index = 0; index < outcomes.size(); ++index) {
            const Outcome &outcome = outcomes[index];
            worst = std::max(worst, outcome.worst);
            if (!outcome.splitU && !outcome.splitV) continue;
            done = false;
            splitU[index / nv] = splitU[index / nv] || outcome.splitU;
            splitV[index % nv] = splitV[index % nv] || outcome.splitV;
        }
        if (done) {
            const auto knots = [degree](const std::vector<double> &grid) {
                std::vector<double> k { grid.front() };
                for (double x : grid)
                    for (int r = 0; r < degree; ++r)
                        k.push_back(x);
                k.push_back(grid.back());
                return k;
            };
            const int npu = int(degree * nu + 1), npv = int(degree * nv + 1);
            std::vector<Vec3> poles(std::size_t(npu) * npv);
            for (std::size_t i = 0; i < nu; ++i)
                for (std::size_t j = 0; j < nv; ++j)
                    for (int a = 0; a <= degree; ++a)
                        for (int b = 0; b <= degree; ++b)
                            poles[(degree * i + a) * npv + degree * j + b] = cells[i * nv + j][a][b];
            // Due anelli di bordo delimitano una fascia solo se il fit
            // conserva il periodo del supporto. Controlliamo anche tutta
            // la cucitura Bézier, senza saldare né spostare i poli.
            const auto periodic = [&](const std::vector<double> &grid, double period,
                                      int count, int stride, std::size_t offset) {
                if (!(period > 0.) || !std::isfinite(period) ||
                    std::abs((grid.back() - grid.front()) - period) >
                        64 * std::numeric_limits<double>::epsilon() * period) return false;
                for (int k = 0; k < count; ++k) {
                    const auto i = std::size_t(k) * stride;
                    if (!(distance(poles[i], poles[i + offset]) <= tolerance)) return false;
                }
                return true;
            };
            const bool closedU = periodic(us, uPeriod, npv, 1, std::size_t(npu - 1) * npv);
            const bool closedV = periodic(vs, vPeriod, npu, npv, npv - 1);
            const auto surface = std::make_shared<BSplineSurface>(degree, degree, knots(us), knots(vs),
                npu, npv, std::move(poles), std::vector<double>{}, closedU, closedV);
            deviation = std::max(deviation, worst);
            return surface;
        }
        const auto refine = [](std::vector<double> &grid, const std::vector<bool> &split) {
            std::vector<double> next;
            for (std::size_t i = 0; i < split.size(); ++i) {
                next.push_back(grid[i]);
                if (split[i])
                    next.push_back(.5 * grid[i] + .5 * grid[i + 1]);
            }
            next.push_back(grid.back());
            grid = std::move(next);
        };
        refine(us, splitU);
        refine(vs, splitV);
    }
    throw std::domain_error("Deformazione: fit della superficie fuori tolleranza.");
}

}

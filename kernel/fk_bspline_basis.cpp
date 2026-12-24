#include "fk_bspline_basis.h"

#include "fk_cancel.h"

#include <algorithm>
#include <cfenv>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>

namespace ForgeCad::Kernel::detail {

void validateKnotVector(const std::vector<double> &knots, int degree, int poleCount, const char *what) {
    const std::string prefix = std::string(what) + ": ";
    const int p = degree;
    if (p < 1) throw std::invalid_argument(prefix + "grado < 1");
    if (poleCount < p + 1) throw std::invalid_argument(prefix + "servono almeno grado + 1 poli");
    if (int(knots.size()) != poleCount + p + 1) throw std::invalid_argument(prefix + "numero di nodi errato");
    for (std::size_t i = 0; i < knots.size(); ++i) {
        if (!std::isfinite(knots[i])) throw std::invalid_argument(prefix + "nodo non finito");
        if (i > 0 && knots[i] < knots[i - 1]) throw std::invalid_argument(prefix + "nodi non crescenti");
    }
    const double first = knots[p], last = knots[poleCount];
    if (!(first < last)) throw std::invalid_argument(prefix + "dominio vuoto");
    for (std::size_t i = 0; i < knots.size();) {
        std::size_t j = i;
        while (j < knots.size() && knots[j] == knots[i]) ++j;
        const int m = int(j - i);
        if (m > p + 1) throw std::invalid_argument(prefix + "molteplicita' > grado + 1");
        if (knots[i] > first && knots[i] < last && m > p)
            throw std::invalid_argument(prefix + "molteplicita' interna > grado (discontinuita')");
        i = j;
    }
}

int findSpan(const std::vector<double> &knots, int degree, int poleCount, double t) {
    const int p = degree;
    const int n = poleCount - 1;
    if (t >= knots[n + 1]) {
        int span = n;
        while (knots[span] >= knots[n + 1]) --span;
        return span;
    }
    // Forma negata: anche NaN usa il primo tratto e produce un risultato NaN,
    // mentre la ricerca darebbe un indice oltre l'ultimo polo.
    if (!(t > knots[p])) {
        int span = p;
        while (knots[span + 1] <= knots[p]) ++span;
        return span;
    }
    const auto begin = knots.begin();
    if (poleCount >= 32) {
        // Un indice è soltanto un suggerimento. Controlla sempre il
        // vettore attuale, anche se un altro oggetto ha lo stesso indirizzo.
        // Il vincolo semiaperto sceglie il lato destro dei nodi multipli.
        static thread_local int recent[64]{};
        const auto key = reinterpret_cast<std::uintptr_t>(knots.data()) >> 4;
        int &span = recent[(key ^ (key >> 7)) & 63];
        if (span >= p && span <= n) {
            if (knots[span] <= t && t < knots[span + 1]) return span;
            if (n - span >= p && knots[span + p] <= t && t < knots[span + p + 1]) return span += p;
            if (span < n && knots[span + 1] <= t && t < knots[span + 2]) return ++span;
        }
        span = int(std::upper_bound(begin + p, begin + n + 2, t) - begin) - 1;
        return span;
    }
    return int(std::upper_bound(begin + p, begin + n + 2, t) - begin) - 1;
}

int findSpanLeft(const std::vector<double> &knots, int degree, int poleCount, double t) {
    const int p = degree;
    const int n = poleCount - 1;
    if (!(t > knots[p] && t <= knots[n + 1])) return findSpan(knots, degree, poleCount, t);
    const auto begin = knots.begin();
    return int(std::lower_bound(begin + p, begin + n + 2, t) - begin) - 1;
}

std::vector<double> knotBreakpoints(const std::vector<double> &knots, const Interval &range) {
    std::vector<double> result{range.lo};
    for (double knot : knots)
        if (knot > range.lo && knot < range.hi && knot != result.back()) result.push_back(knot);
    result.push_back(range.hi);
    return result;
}

// I gradi piccoli e gli ordini comuni mantengono A2.3 e lo stesso ordine
// aritmetico; dimensioni note al compilatore evitano lavoro generico ripetuto.
// Gradi/ordini rimanenti conservano il percorso generale.
namespace {
inline void bezierDerivative(const double *values, int p, double denom, double *d) {
    d[0] = 0.;
    for (int i = 0; i < p; ++i) {
        d[i] += (-1. / denom) * values[i];
        d[i + 1] = (1. / denom) * values[i];
    }
    for (int i = 0; i <= p; ++i) d[i] *= p;
}

// A2.3 per gradi alti e jet al piu' primo. I valori usano solo la
// colonna precedente di NDU. All'ultimo passo le due derivate adiacenti
// usano lo stesso denominatore, con gli stessi prodotti del caso generale.
void evaluateLowOrder(const std::vector<double> &knots, int span, double u, int p, int n, double *ders) {
    cancellationPoint();
    // Su un tratto di Bezier tutti i denominatori della ricorrenza
    // sono uguali. Le divisioni restano identiche, ma indipendenti.
    if (p >= 8 && p <= 64 && knots[span + 1 - p] == knots[span] && knots[span + p] == knots[span + 1]) {
        const double a = u - knots[span], b = knots[span + 1] - u, denom = a + b;
        double temp[65];
        ders[0] = 1.;
        for (int j = 1; j <= p; ++j) {
            if (n == 1 && j == p) bezierDerivative(ders, p, denom, ders + p + 1);
            for (int i = 0; i < j; ++i) temp[i] = ders[i] / denom;
            ders[0] = 0. + b * temp[0];
            for (int i = 1; i < j; ++i) ders[i] = a * temp[i - 1] + b * temp[i];
            ders[j] = a * temp[j - 1];
        }
        return;
    }
    ScratchBuffer<double> left(p + 1), right(p + 1);
    ders[0] = 1.0;
    for (int j = 1; j <= p; ++j) {
        left[j] = u - knots[span + 1 - j];
        right[j] = knots[span + j] - u;
        double saved = 0.0;
        for (int r = 0; r < j; ++r) {
            const double denom = right[r + 1] + left[j - r];
            const double temp = ders[r] / denom;
            if (n == 1 && j == p) {
                double *derivative = ders + p + 1;
                if (r == 0) derivative[0] = 0.0;
                derivative[r] += (-1.0 / denom) * ders[r];
                derivative[r + 1] = (1.0 / denom) * ders[r];
            }
            ders[r] = saved + right[r + 1] * temp;
            saved = left[j - r] * temp;
        }
        ders[j] = saved;
    }
    if (n == 1)
        for (int r = 0; r <= p; ++r) ders[p + 1 + r] *= p;
}

template<int Degree, int Order>
void evaluateBasis(const std::vector<double> &knots, int span, double u, int runtimeDegree, int runtimeOrder, double *ders) {
    cancellationPoint();
    const int p = Degree < 0 ? runtimeDegree : Degree;
    const int n = Order < 0 ? runtimeOrder : Order;
    // Su un tratto Bézier i denominatori sono identici anche nel
    // calcolo delle derivate. Conserva le divisioni della ricorrenza.
    if constexpr (Degree >= 2 && Degree <= 5 && (Order == 0 || Order == 1)) {
        if (knots[span + 1 - p] == knots[span] && knots[span + p] == knots[span + 1]) {
            const double a = u - knots[span], b = knots[span + 1] - u, denom = b + a;
            double current[Degree + 1];
            current[0] = 1.;
            for (int j = 1; j <= Degree; ++j) {
                if constexpr (Order == 1) {
                    if (j == Degree) bezierDerivative(current, Degree, denom, ders + Degree + 1);
                }
                double saved = 0.;
                for (int r = 0; r < j; ++r) {
                    const double temp = current[r] / denom;
                    current[r] = saved + b * temp;
                    saved = a * temp;
                }
                current[j] = saved;
            }
            std::copy_n(current, Degree + 1, ders);
            return;
        }
    }
    ScratchBuffer<double> ndu((p + 1) * (p + 1));
    ScratchBuffer<double, 16> left(p + 1), right(p + 1);
    auto NDU = [&](int row, int column) -> double & { return ndu[row * (p + 1) + column]; };

    NDU(0, 0) = 1.0;
    for (int j = 1; j <= p; ++j) {
        left[j] = u - knots[span + 1 - j];
        right[j] = knots[span + j] - u;
        double saved = 0.0;
        for (int r = 0; r < j; ++r) {
            NDU(j, r) = right[r + 1] + left[j - r];
            const double temp = NDU(r, j - 1) / NDU(j, r);
            NDU(r, j) = saved + right[r + 1] * temp;
            saved = left[j - r] * temp;
        }
        NDU(j, j) = saved;
    }

    std::fill(ders, ders + (n + 1) * (p + 1), 0.0);
    for (int j = 0; j <= p; ++j) ders[j] = NDU(j, p);

    ScratchBuffer<double, 32> a(2 * (p + 1));
    auto A = [&](int row, int column) -> double & { return a[row * (p + 1) + column]; };
    for (int r = 0; r <= p; ++r) {
        int s1 = 0, s2 = 1;
        A(0, 0) = 1.0;
        for (int k = 1; k <= n; ++k) {
            double d = 0.0;
            const int rk = r - k, pk = p - k;
            if (r >= k) {
                A(s2, 0) = A(s1, 0) / NDU(pk + 1, rk);
                d = A(s2, 0) * NDU(rk, pk);
            }
            const int j1 = rk >= -1 ? 1 : -rk;
            const int j2 = r - 1 <= pk ? k - 1 : p - r;
            for (int j = j1; j <= j2; ++j) {
                A(s2, j) = (A(s1, j) - A(s1, j - 1)) / NDU(pk + 1, rk + j);
                d += A(s2, j) * NDU(rk + j, pk);
            }
            if (r <= pk) {
                A(s2, k) = -A(s1, k - 1) / NDU(pk + 1, r);
                d += A(s2, k) * NDU(r, pk);
            }
            ders[k * (p + 1) + r] = d;
            std::swap(s1, s2);
        }
    }
    double factor = p;
    for (int k = 1; k <= n; ++k) {
        for (int j = 0; j <= p; ++j) ders[k * (p + 1) + j] *= factor;
        factor *= p - k;
    }
}

// Il fit di offset e le quadrature percorrono intere righe a U fisso.
// A2.3 legge esattamente i 2p nodi locali: copiamo i valori, mai
// l'indirizzo di una rete che potrebbe non essere più in vita.
void highDegreeBasis(const std::vector<double> &knots, int span, double u, int p, int n, double *ders) {
    cancellationPoint();
    struct Row {
        int degree;
        int rounding;
        double parameter;
        double window[128];
        double values[4 * 65];
    };
    static thread_local Row rows[4]{};
    Row &row = rows[n];
    const int rounding = std::fegetround();
    const double *window = knots.data() + span + 1 - p;
    const auto bytes = 2 * p * sizeof(double);
    const auto resultBytes = (n + 1) * (p + 1) * sizeof(double);
    if (row.degree == p && row.rounding == rounding && rounding >= 0 &&
        std::memcmp(&row.parameter, &u, sizeof(double)) == 0 &&
        std::memcmp(row.window, window, bytes) == 0) {
        std::memcpy(ders, row.values, resultBytes);
        return;
    }
    if (n <= 1) evaluateLowOrder(knots, span, u, p, n, ders);
    else evaluateBasis<-1, -1>(knots, span, u, p, n, ders);
    row.degree = p;
    row.rounding = rounding;
    row.parameter = u;
    std::memcpy(row.window, window, bytes);
    std::memcpy(row.values, ders, resultBytes);
}

}

void basisFunctionDerivatives(const std::vector<double> &knots, int span, double u, int p, int n, double *ders) {
    switch (p) {
    case 1:
        switch (n) {
        case 0: return evaluateBasis<1, 0>(knots, span, u, p, n, ders);
        case 1: return evaluateBasis<1, 1>(knots, span, u, p, n, ders);
        default: return evaluateBasis<1, -1>(knots, span, u, p, n, ders);
        }
    case 2:
        switch (n) {
        case 0: return evaluateBasis<2, 0>(knots, span, u, p, n, ders);
        case 1: return evaluateBasis<2, 1>(knots, span, u, p, n, ders);
        case 2: return evaluateBasis<2, 2>(knots, span, u, p, n, ders);
        default: return evaluateBasis<2, -1>(knots, span, u, p, n, ders);
        }
    case 3:
        switch (n) {
        case 0: return evaluateBasis<3, 0>(knots, span, u, p, n, ders);
        case 1: return evaluateBasis<3, 1>(knots, span, u, p, n, ders);
        case 2: return evaluateBasis<3, 2>(knots, span, u, p, n, ders);
        case 3: return evaluateBasis<3, 3>(knots, span, u, p, n, ders);
        default: return evaluateBasis<3, -1>(knots, span, u, p, n, ders);
        }
    case 4:
        switch (n) {
        case 0: return evaluateBasis<4, 0>(knots, span, u, p, n, ders);
        case 1: return evaluateBasis<4, 1>(knots, span, u, p, n, ders);
        case 2: return evaluateBasis<4, 2>(knots, span, u, p, n, ders);
        case 3: return evaluateBasis<4, 3>(knots, span, u, p, n, ders);
        default: return evaluateBasis<4, -1>(knots, span, u, p, n, ders);
        }
    case 5:
        switch (n) {
        case 0: return evaluateBasis<5, 0>(knots, span, u, p, n, ders);
        case 1: return evaluateBasis<5, 1>(knots, span, u, p, n, ders);
        case 2: return evaluateBasis<5, 2>(knots, span, u, p, n, ders);
        case 3: return evaluateBasis<5, 3>(knots, span, u, p, n, ders);
        default: return evaluateBasis<5, -1>(knots, span, u, p, n, ders);
        }
    default:
        if (p >= 8 && p <= 64 && n >= 0 && n <= 3) return highDegreeBasis(knots, span, u, p, n, ders);
        if (p == 6 && n == 2) return evaluateBasis<6, 2>(knots, span, u, p, n, ders);
        if (p == 6 && n == 3) return evaluateBasis<6, 3>(knots, span, u, p, n, ders);
        if (p > 5 && (n == 0 || n == 1)) return evaluateLowOrder(knots, span, u, p, n, ders);
        return evaluateBasis<-1, -1>(knots, span, u, p, n, ders);
    }
}

double binomial(int n, int k) {
    double result = 1.0;
    for (int i = 1; i <= k; ++i) result = result * (n - k + i) / i;
    return result;
}


}

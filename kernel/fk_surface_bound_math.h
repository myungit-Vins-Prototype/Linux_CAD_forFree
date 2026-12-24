#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace ForgeCad::Kernel::detail::surface_bounds {
// The certificate translation units compile these operations without
// fast-math or FP contraction. Each operation encloses its own roundoff.
inline constexpr double infinity = std::numeric_limits<double>::infinity();
struct I {
    double lo = 0, hi = 0;
    I() = default;
    explicit I(double value) : lo(value), hi(value) {}
    I(double first, double last) : lo(first), hi(last) {}
};
inline bool finite(I value) {
    return std::isfinite(value.lo) && std::isfinite(value.hi) && value.lo <= value.hi;
}
inline bool exact(I value, double number) { return value.lo == number && value.hi == number; }
inline I whole() { return {-infinity, infinity}; }
// Successivo rappresentabile di un estremo finito. Per binary64 il
// modulo cresce di un bit anche al passaggio subnormale/normale.
// Entrambi gli zeri richiedono il primo subnormale nel verso richiesto.
template<bool Up>
inline double adjacentFinite(double x) {
    if constexpr (std::numeric_limits<double>::is_iec559 && sizeof(double) == sizeof(std::uint64_t)) {
        // Senza salti: il segno di un estremo non e' prevedibile. La somma con
        // zero riporta i due zeri a +0, il cui successivo e' il primo subnormale.
        // Il precedente di x e' l'opposto del successivo di -x.
        double y = Up ? x + 0. : 0. - x;
        std::uint64_t bits;
        std::memcpy(&bits, &y, sizeof(bits));
        bits += std::uint64_t{1} - ((bits >> 63) << 1);
        std::memcpy(&y, &bits, sizeof(y));
        return Up ? y : -y;
    }
    return std::nextafter(x, Up ? infinity : -infinity);
}
inline I outward(double lo, double hi) {
    if (!std::isfinite(lo) || !std::isfinite(hi) || lo > hi) return whole();
    return {adjacentFinite<false>(lo), adjacentFinite<true>(hi)};
}
// FastTwoSum recovers the exact addition error for finite binary64
// operands in round-to-nearest, with the larger magnitude first.
inline I pointSum(double a, double b) {
    if (std::abs(a) < std::abs(b)) std::swap(a, b);
    const double sum = a + b;
    if (!std::isfinite(sum)) return whole();
    const double error = b - (sum - a);
    return {error < 0. ? adjacentFinite<false>(sum) : sum,
            error > 0. ? adjacentFinite<true>(sum) : sum};
}
// Vero se tutti i valori sono finiti: infinito e NaN per zero danno NaN.
template<class... T>
inline bool allFinite(T... values) { return (0. + ... + (values * 0.)) == 0.; }
// Intervalli non degeneri: nessuno dei casi esatti qui sotto e' possibile.
inline bool wide(I a, I b) { return (a.lo < a.hi) & (b.lo < b.hi); }
// Estremi di quattro prodotti o quozienti p, q (primo estremo di a) e r, s
// (secondo). Il segno di uno zero non conta: l'arrotondamento verso l'esterno
// lo porta allo stesso valore. Un operando infinito rende infinito almeno un
// valore della propria coppia e al piu' NaN l'altro. std::min e std::max
// restituiscono il primo argomento se il confronto e' falso: con questo ordine
// un NaN in testa a p, q arriva a lo e uno in testa a r, s arriva a hi, mentre
// uno in coda lascia passare l'infinito che lo accompagna.
inline I outward4(double p, double q, double r, double s) {
    const double lo = std::min(std::min(p, q), std::min(r, s));
    const double hi = std::max(std::max(r, s), std::max(p, q));
    return allFinite(lo, hi) ? I{adjacentFinite<false>(lo), adjacentFinite<true>(hi)} : whole();
}
inline I operator+(I a, I b) {
    if (wide(a, b)) {
        // Un operando infinito rende non finita la sua somma.
        const double lo = a.lo + b.lo, hi = a.hi + b.hi;
        return allFinite(lo, hi) ? I{adjacentFinite<false>(lo), adjacentFinite<true>(hi)} : whole();
    }
    if (!finite(a) || !finite(b)) return whole();
    if (exact(a, 0)) return b;
    if (exact(b, 0)) return a;
    if (a.lo == a.hi && b.lo == b.hi && a.lo == -b.lo) return I(0);
    return outward(a.lo + b.lo, a.hi + b.hi);
}
inline I operator-(I a, I b) {
    if (wide(a, b)) {
        const double lo = a.lo - b.hi, hi = a.hi - b.lo;
        return allFinite(lo, hi) ? I{adjacentFinite<false>(lo), adjacentFinite<true>(hi)} : whole();
    }
    if (!finite(a) || !finite(b)) return whole();
    if (exact(b, 0)) return a;
    if (a.lo == a.hi && b.lo == b.hi && a.lo == b.lo) return I(0);
    if (exact(a, 0)) return {-b.hi, -b.lo};
    return outward(a.lo - b.hi, a.hi - b.lo);
}
inline I operator*(I a, I b) {
    // Ogni estremo entra in due prodotti: se sono finiti lo e' anche lui.
    if (wide(a, b)) return outward4(a.lo * b.lo, a.lo * b.hi, a.hi * b.lo, a.hi * b.hi);
    if (!finite(a) || !finite(b)) return whole();
    if (exact(a, 0) || exact(b, 0)) return I(0);
    if (exact(a, 1)) return b;
    if (exact(b, 1)) return a;
    if (exact(a, -1)) return {-b.hi, -b.lo};
    if (exact(b, -1)) return {-a.hi, -a.lo};
    return outward4(a.lo * b.lo, a.lo * b.hi, a.hi * b.lo, a.hi * b.hi);
}
inline I operator/(I a, I b) {
    if (!finite(a) || !finite(b) || !(b.lo > 0)) return whole();
    if (exact(a, 0)) return I(0);
    if (exact(b, 1)) return a;
    return outward4(a.lo / b.lo, a.lo / b.hi, a.hi / b.lo, a.hi / b.hi);
}
// Coefficienti di un polinomio. I gradi usuali stanno nell'oggetto: la prova di
// una campata crea migliaia di polinomi brevi e non deve passare dall'allocatore.
class IntervalPolynomial {
public:
    using value_type = I;
    IntervalPolynomial() = default;
    explicit IntervalPolynomial(std::size_t count, I value = I()) {
        reserve(count);
        std::fill_n(data(), count, value);
        size_ = count;
    }
    IntervalPolynomial(std::initializer_list<I> values) {
        reserve(values.size());
        std::copy(values.begin(), values.end(), data());
        size_ = values.size();
    }
    IntervalPolynomial(const IntervalPolynomial &other) { assign(other); }
    IntervalPolynomial(IntervalPolynomial &&other) noexcept { take(other); }
    IntervalPolynomial &operator=(const IntervalPolynomial &other) {
        if (this != &other) assign(other);
        return *this;
    }
    IntervalPolynomial &operator=(IntervalPolynomial &&other) noexcept {
        if (this != &other) take(other);
        return *this;
    }

    std::size_t size() const { return size_; }
    bool empty() const { return size_ == 0; }
    I *data() { return wide_ ? wide_.get() : local_.data(); }
    const I *data() const { return wide_ ? wide_.get() : local_.data(); }
    I *begin() { return data(); }
    I *end() { return data() + size_; }
    const I *begin() const { return data(); }
    const I *end() const { return data() + size_; }
    I &operator[](std::size_t i) { return data()[i]; }
    const I &operator[](std::size_t i) const { return data()[i]; }
    I &front() { return data()[0]; }
    const I &front() const { return data()[0]; }
    I &back() { return data()[size_ - 1]; }
    const I &back() const { return data()[size_ - 1]; }

    void reserve(std::size_t count) {
        if (count <= capacity_) return;
        count = std::max(count, 2 * capacity_);
        std::unique_ptr<I[]> grown(new I[count]);
        std::copy(begin(), end(), grown.get());
        wide_ = std::move(grown);
        capacity_ = count;
    }
    void push_back(I value) {
        reserve(size_ + 1);
        data()[size_++] = value;
    }

private:
    static constexpr std::size_t kLocal = 12;
    void assign(const IntervalPolynomial &other) {
        size_ = 0;
        reserve(other.size_);
        std::copy(other.begin(), other.end(), data());
        size_ = other.size_;
    }
    void take(IntervalPolynomial &other) noexcept {
        if (other.wide_) {
            wide_ = std::move(other.wide_);
            capacity_ = std::exchange(other.capacity_, kLocal);
        } else {
            // La capacita' propria basta sempre per i coefficienti locali.
            std::copy(other.begin(), other.end(), data());
        }
        size_ = std::exchange(other.size_, 0);
    }
    struct Storage { // non azzerata: vale solo fino a size_
        alignas(I) unsigned char bytes[kLocal * sizeof(I)];
        I *data() { return reinterpret_cast<I *>(bytes); }
        const I *data() const { return reinterpret_cast<const I *>(bytes); }
    } local_;
    std::unique_ptr<I[]> wide_;
    std::size_t size_ = 0, capacity_ = kLocal;
};
using P = IntervalPolynomial;

// Pesi t = i/n e 1 - t dell'elevazione di grado, con la stessa aritmetica.
struct ElevationWeight { I t, rest; };
inline ElevationWeight elevationWeight(std::size_t i, std::size_t n) {
    constexpr std::size_t limit = 32;
    const auto compute = [](std::size_t a, std::size_t b) {
        const I t = I(double(a)) / I(double(b));
        return ElevationWeight{t, I(1) - t};
    };
    if (n >= limit) return compute(i, n);
    static const auto table = [&] {
        std::array<ElevationWeight, limit * limit> weights{};
        for (std::size_t b = 1; b < limit; ++b)
            for (std::size_t a = 0; a < b; ++a) weights[b * limit + a] = compute(a, b);
        return weights;
    }();
    return table[n * limit + i];
}
inline P elevated(P values, std::size_t degree) {
    if (values.size() > degree) return values;
    // Calcolo a ritroso per mantenere entrambi gli operandi originali.
    // Nessuna riallocazione tra due elevazioni successive.
    values.reserve(degree + 1);
    while (values.size() <= degree) {
        const auto n = values.size();
        values.push_back(values.back());
        for (std::size_t i = n - 1; i > 0; --i) {
            const auto weight = elevationWeight(i, n);
            values[i] = values[i - 1] * weight.t + values[i] * weight.rest;
        }
    }
    return values;
}
inline P sum(P a, P b, bool subtract = false) {
    const auto degree = std::max(a.size(), b.size()) - 1;
    a = elevated(std::move(a), degree); b = elevated(std::move(b), degree);
    for (std::size_t i = 0; i < a.size(); ++i) a[i] = subtract ? a[i] - b[i] : a[i] + b[i];
    return a;
}
inline P scaled(P values, I factor) {
    for (I &value : values) value = value * factor;
    return values;
}
// Binomial coefficients through degree 48 fit exactly in double.
// Enclose the Bernstein product factor with interval arithmetic.
inline double choose(int n, int k) {
    std::uint64_t value = 1;
    for (int i = 1; i <= std::min(k, n - k); ++i) value = value * std::uint64_t(n - i + 1) / std::uint64_t(i);
    return double(value);
}
inline I bernsteinProductFactor(int m, int n, int i, int j) {
    // Rettangoli piccoli e ricorrenti nella composizione UV. Stessa
    // aritmetica intervallare, inclusi gli arrotondamenti verso l'esterno.
    constexpr int limit = 12;
    if (m <= limit && n <= limit) {
        constexpr int count = (limit + 1) * (limit + 2) / 2;
        static const auto factors = [] {
            std::array<I, count * count> table{};
            for (int p = 0; p <= limit; ++p)
                for (int q = 0; q <= limit; ++q)
                    for (int a = 0; a <= p; ++a)
                        for (int b = 0; b <= q; ++b)
                            table[(p * (p + 1) / 2 + a) * count + q * (q + 1) / 2 + b] =
                                I(choose(p, a)) * I(choose(q, b)) / I(choose(p + q, a + b));
            return table;
        }();
        return factors[(m * (m + 1) / 2 + i) * count + n * (n + 1) / 2 + j];
    }
    return I(choose(m, i)) * I(choose(n, j)) / I(choose(m + n, i + j));
}
inline constexpr int maxUnivariateProductDegree = 168;
inline I binomialBound(int n, int k) {
    constexpr int integerDegree = 64;
    // Pascal addition is exact in uint64_t through row 64, including
    // the central coefficient. Multiplicative recurrences can overflow
    // an intermediate even when the final coefficient fits.
    static constexpr auto binomials = [] {
        std::array<std::array<std::uint64_t, integerDegree + 1>, integerDegree + 1> table{};
        table[0][0] = 1;
        for (int row = 1; row <= integerDegree; ++row) {
            table[row][0] = table[row][row] = 1;
            for (int col = 1; col < row; ++col)
                table[row][col] = table[row - 1][col - 1] + table[row - 1][col];
        }
        return table;
    }();
    const auto encloseInteger = [](std::uint64_t value) {
        const double rounded = double(value);
        return value <= (std::uint64_t{1} << 53) ? I(rounded) : outward(rounded, rounded);
    };
    if (n <= integerDegree) return encloseInteger(binomials[n][k]);

    // Wider projected products use Pascal addition on outward intervals.
    static const auto wide = [encloseInteger] {
        std::array<std::array<I, maxUnivariateProductDegree + 1>,
                   maxUnivariateProductDegree - integerDegree + 1> table{};
        for (int col = 0; col <= integerDegree; ++col)
            table[0][col] = encloseInteger(binomials[integerDegree][col]);
        for (int n = integerDegree + 1; n <= maxUnivariateProductDegree; ++n) {
            const auto &previous = table[n - integerDegree - 1];
            auto &row = table[n - integerDegree];
            row[0] = row[n] = I(1);
            for (int col = 1; col < n; ++col)
                row[col] = previous[col - 1] + previous[col];
        }
        return table;
    }();
    return wide[n - integerDegree][k];
}
template<int MaxDegree, class ProofFailed>
P product(const P &a, const P &b) {
    const int m = int(a.size()) - 1, n = int(b.size()) - 1;
    static_assert(MaxDegree <= maxUnivariateProductDegree);
    if (m + n > MaxDegree) throw ProofFailed{};
    P values(std::size_t(m + n + 1));
    for (int i = 0; i <= m; ++i)
        for (int j = 0; j <= n; ++j) {
            const I factor = MaxDegree > 48 && m + n > 48
                ? binomialBound(m, i) * binomialBound(n, j) / binomialBound(m + n, i + j)
                : bernsteinProductFactor(m, n, i, j);
            values[std::size_t(i + j)] = values[std::size_t(i + j)] + a[std::size_t(i)] * b[std::size_t(j)] * factor;
        }
    return values;
}
inline I hull(const P &values) {
    I result(infinity, -infinity);
    for (I value : values) {
        if (!finite(value)) return whole();
        result.lo = std::min(result.lo, value.lo); result.hi = std::max(result.hi, value.hi);
    }
    return result;
}
// In a common Bernstein basis with positive denominator coefficients,
// N/W is a convex combination of the individual coefficient ratios.
inline I coefficientRatioHull(const P &numerator, const P &denominator) {
    if (numerator.size() != denominator.size() || denominator.empty()) return whole();
    I bounds(infinity, -infinity);
    for (std::size_t i = 0; i < denominator.size(); ++i) {
        const I ratio = numerator[i] / denominator[i];
        if (!finite(ratio)) return whole();
        bounds.lo = std::min(bounds.lo, ratio.lo);
        bounds.hi = std::max(bounds.hi, ratio.hi);
    }
    return bounds;
}
} // namespace ForgeCad::Kernel::detail::surface_bounds

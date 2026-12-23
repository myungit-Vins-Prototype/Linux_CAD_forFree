#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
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
        if (x == 0.) return Up ? std::numeric_limits<double>::denorm_min() : -std::numeric_limits<double>::denorm_min();
        std::uint64_t bits;
        std::memcpy(&bits, &x, sizeof(bits));
        if ((x > 0.) == Up) ++bits;
        else --bits;
        std::memcpy(&x, &bits, sizeof(x));
        return x;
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
inline I operator+(I a, I b) {
    if (!finite(a) || !finite(b)) return whole();
    if (exact(a, 0)) return b;
    if (exact(b, 0)) return a;
    if (a.lo == a.hi && b.lo == b.hi && a.lo == -b.lo) return I(0);
    return outward(a.lo + b.lo, a.hi + b.hi);
}
inline I operator-(I a, I b) {
    if (!finite(a) || !finite(b)) return whole();
    if (exact(b, 0)) return a;
    if (a.lo == a.hi && b.lo == b.hi && a.lo == b.lo) return I(0);
    if (exact(a, 0)) return {-b.hi, -b.lo};
    return outward(a.lo - b.hi, a.hi - b.lo);
}
inline I operator*(I a, I b) {
    if (!finite(a) || !finite(b)) return whole();
    if (exact(a, 0) || exact(b, 0)) return I(0);
    if (exact(a, 1)) return b;
    if (exact(b, 1)) return a;
    if (exact(a, -1)) return {-b.hi, -b.lo};
    if (exact(b, -1)) return {-a.hi, -a.lo};
    const double products[] = {a.lo * b.lo, a.lo * b.hi, a.hi * b.lo, a.hi * b.hi};
    for (double value : products) if (!std::isfinite(value)) return whole();
    return outward(*std::min_element(products, products + 4), *std::max_element(products, products + 4));
}
inline I operator/(I a, I b) {
    if (!finite(a) || !finite(b) || !(b.lo > 0)) return whole();
    if (exact(a, 0)) return I(0);
    if (exact(b, 1)) return a;
    const double quotients[] = {a.lo / b.lo, a.lo / b.hi, a.hi / b.lo, a.hi / b.hi};
    for (double value : quotients) if (!std::isfinite(value)) return whole();
    return outward(*std::min_element(quotients, quotients + 4), *std::max_element(quotients, quotients + 4));
}
using P = std::vector<I>;

inline P elevated(P values, std::size_t degree) {
    if (values.size() > degree) return values;
    // Calcolo a ritroso per mantenere entrambi gli operandi originali.
    // Nessuna riallocazione tra due elevazioni successive.
    values.reserve(degree + 1);
    while (values.size() <= degree) {
        const auto n = values.size();
        values.push_back(values.back());
        for (std::size_t i = n - 1; i > 0; --i) {
            const I t = I(double(i)) / I(double(n));
            values[i] = values[i - 1] * t + values[i] * (I(1) - t);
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

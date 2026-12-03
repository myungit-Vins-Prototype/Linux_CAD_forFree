#include "fk_predicates.h"
#include "fk_bspline_basis.h"

#include <algorithm>
#include <array>
#include <cfenv>
#include <cstdint>
#include <numeric>
#include <limits>
#include <utility>
#include <vector>

namespace ForgeCad::Kernel {
namespace {

constexpr double kEpsilon = 0x1p-53;  // meta' ulp di 1.0
constexpr double kOrient2dErrorBound = (3.0 + 16.0 * kEpsilon) * kEpsilon;
constexpr double kOrient3dErrorBound = (7.0 + 56.0 * kEpsilon) * kEpsilon;

// Somma esatta: a + b = x + y con x = fl(a + b).
inline void twoSum(double a, double b, double &x, double &y) {
    x = a + b;
    const double bVirtual = x - a;
    const double aVirtual = x - bVirtual;
    y = (a - aVirtual) + (b - bVirtual);
}

// Prodotto esatto: a * b = x + y (fma e' esatto per definizione).
inline void twoProduct(double a, double b, double &x, double &y) {
    x = a * b;
    y = std::fma(a, b, -x);
}

// Numero reale rappresentato esattamente come somma di double non
// sovrapposti, in ordine di modulo crescente e senza zeri: il segno e'
// quello dell'ultima componente.
class Expansion {
public:
    Expansion() = default;
    explicit Expansion(double value) { add(value); }

    // Grow-Expansion con eliminazione degli zeri.
    void add(double value) {
        std::vector<double> result;
        result.reserve(terms_.size() + 1);
        double q = value;
        for (double term : terms_) {
            double sum, error;
            twoSum(q, term, sum, error);
            q = sum;
            if (error != 0.0) result.push_back(error);
        }
        if (q != 0.0) result.push_back(q);
        terms_.swap(result);
    }

    Expansion operator+(const Expansion &other) const {
        Expansion result = *this;
        for (double term : other.terms_) result.add(term);
        return result;
    }

    Expansion operator-() const {
        Expansion result = *this;
        for (double &term : result.terms_) term = -term;
        return result;
    }

    Expansion operator-(const Expansion &other) const { return *this + (-other); }

    Expansion operator*(const Expansion &other) const {
        Expansion result;
        for (double e : terms_) {
            for (double f : other.terms_) {
                double product, error;
                twoProduct(e, f, product, error);
                result.add(error);
                result.add(product);
            }
        }
        return result;
    }

    bool singleComponent() const { return terms_.size() <= 1; }

    double leading() const { return terms_.empty() ? 0. : terms_.back(); }

    bool normalizePolynomialCoefficient(int shift, int minimumBit) {
        for (double &term : terms_) {
            if (std::ilogb(std::abs(term)) + shift - 52 < minimumBit) {
                // A short binary significand can still be an integer
                // multiple of the required unit after common scaling.
                const double units = std::scalbn(term, shift - minimumBit);
                if (std::abs(units) < 1. || units != std::trunc(units)) return false;
            }
            term = std::scalbn(term, shift);
        }
        return true;
    }

    double estimate() const {
        double result = 0.;
        for (double term : terms_) result += term;
        return result;
    }

    int sign() const { return terms_.empty() ? 0 : (terms_.back() > 0.0 ? 1 : -1); }

private:
    std::vector<double> terms_;
};

Expansion difference(double a, double b) { return Expansion(a) - Expansion(b); }
// Lower bound on the least significant bit of a nonzero binary64 input.
int lowestBit(double value) {
    return value == 0. ? 0 : std::ilogb(std::abs(value)) - 52;
}

bool boundedExpansionInput(double value) {
    return std::abs(value) <= 0x1p128;
}

constexpr std::size_t maxRationalSplineBlossomDegree = 12;
static_assert(detail::maxExactSplineLimitDegree <= maxRationalSplineBlossomDegree);
constexpr std::size_t maxRationalSplineBlossomPoles = maxRationalSplineBlossomDegree + 1;

struct RationalSplineValue {
    std::array<Expansion, 3> coordinates;
    int weightBit;
};

std::optional<RationalSplineValue> rationalSplineBlossom(
    const Vec2 *poles, const double *weights, std::size_t count, const double *knots,
    const std::array<double, maxRationalSplineBlossomDegree> &parameters,
    bool commonScale = false) {
    if (count < 2 || count > maxRationalSplineBlossomPoles ||
        std::fegetround() != FE_TONEAREST)
        return {};

    int weightBit = 0, poleBit = 0, magnitudeBits = 256;
    double largestWeight = 0.;
    std::array<std::array<Expansion, 3>, maxRationalSplineBlossomPoles> values;
    constexpr int minBit = std::numeric_limits<double>::min_exponent - 1;
    for (std::size_t i = 0; i < count; ++i) {
        if (!(weights[i] > 0.) || !boundedExpansionInput(weights[i]) ||
            !boundedExpansionInput(poles[i].x()) || !boundedExpansionInput(poles[i].y()))
            return {};
        weightBit = std::min(weightBit, lowestBit(weights[i]));
        largestWeight = std::max(largestWeight, weights[i]);
        poleBit = std::min({poleBit, lowestBit(poles[i].x()), lowestBit(poles[i].y())});
    }
    // A common binary scale preserves the rational curve exactly. Scaling
    // tiny weights up before expanding avoids losing their low bits.
    const int shift = largestWeight < 1. ? -std::ilogb(largestWeight) : 0;
    weightBit += shift;
    if (weightBit + poleBit < minBit) return {};
    for (std::size_t i = 0; i < count; ++i) {
        const Expansion weight(shift == 0 ? weights[i] : std::scalbn(weights[i], shift));
        values[i] = {Expansion(poles[i].x()) * weight, Expansion(poles[i].y()) * weight, weight};
    }

    // Clear the denominators of each de Boor level with a common product.
    // Equal knot intervals contribute one factor. Each coordinate and
    // weight carries the same positive scale, which cancels at the end.
    for (std::size_t step = 1; step < count; ++step) {
        const double parameter = parameters[step - 1];
        if (!boundedExpansionInput(parameter)) return {};
        struct Basis {
            double lo, hi;
            Expansion width;
        };
        std::array<Basis, maxRationalSplineBlossomDegree> bases;
        std::size_t used = 0;
        std::array<int, maxRationalSplineBlossomPoles> basisIndex;
        for (std::size_t k = step; k < count; ++k) {
            const double lo = knots[k - 1], hi = knots[count + k - step - 1];
            if (!boundedExpansionInput(lo) || !boundedExpansionInput(hi) ||
                !(lo < hi && lo <= parameter && parameter <= hi))
                return {};
            basisIndex[k] = -1;
            if (!commonScale && (parameter == lo || parameter == hi)) continue;
            std::size_t basis = 0;
            while (basis < used && (bases[basis].lo != lo || bases[basis].hi != hi)) ++basis;
            if (basis == used) {
                bases[used++] = {lo, hi, difference(hi, lo)};
                weightBit += std::min({lowestBit(lo), lowestBit(hi), lowestBit(parameter)});
                magnitudeBits += std::max(0, std::ilogb(hi - lo) + 2);
            }
            basisIndex[k] = int(basis);
        }
        // Bound both products and their FMA residuals before expanding.
        if (weightBit + poleBit < minBit || magnitudeBits > 960) return {};
        std::array<Expansion, maxRationalSplineBlossomPoles> prefix, suffix;
        prefix[0] = Expansion(1.);
        suffix[used] = Expansion(1.);
        for (std::size_t i = 0; i < used; ++i) {
            prefix[i + 1] = prefix[i] * bases[i].width;
            suffix[used - i - 1] = suffix[used - i] * bases[used - i - 1].width;
        }
        for (std::size_t k = count - 1; k >= step; --k) {
            const int basis = basisIndex[k];
            if (basis < 0) {
                const auto &end = parameter == knots[k - 1] ? values[k - 1] : values[k];
                for (std::size_t j = 0; j < end.size(); ++j)
                    values[k][j] = end[j] * prefix[used];
            } else {
                const auto index = std::size_t(basis);
                const auto &interval = bases[index];
                const auto scale = prefix[index] * suffix[index + 1];
                const auto left = difference(interval.hi, parameter) * scale;
                const auto right = difference(parameter, interval.lo) * scale;
                for (std::size_t j = 0; j < values[k].size(); ++j)
                    values[k][j] = values[k - 1][j] * left + values[k][j] * right;
            }
        }
    }

    return RationalSplineValue{std::move(values[count - 1]), weightBit};
}

// Normalize the common positive scale. The smallest retained bit keeps
// every product of up to six coefficients within the binary64 exponent range.
template<std::size_t N>
// The default reserves enough exponent range for six factors.
bool normalizeTrimPolynomial(std::array<Expansion, N> &polynomial, int minimumBit = -150) {
    double largest = 0.;
    for (const auto &coefficient : polynomial) largest = std::max(largest, std::abs(coefficient.leading()));
    if (largest == 0.) return true;
    const int shift = -std::ilogb(largest);
    for (auto &coefficient : polynomial)
        if (!coefficient.normalizePolynomialCoefficient(shift, minimumBit)) return false;
    return true;
}

constexpr std::size_t maxExactTracePoles = detail::maxExactSplineLimitDegree + 1;
using HomogeneousBezier2 = std::array<Expansion, 3 * maxExactTracePoles>;

std::optional<HomogeneousBezier2> exactHomogeneousBezier(const detail::RationalSplineCell2 &cell) {
    const auto count = cell.count;
    if (count < 2 || count > maxExactTracePoles || !cell.directedRange.isFinite()) return {};
    const double first = cell.directedRange.lo, last = cell.directedRange.hi;
    const double lo = std::min(first, last), hi = std::max(first, last);
    if (!(cell.knots[count - 2] <= lo && lo < hi && hi <= cell.knots[count - 1])) return {};
    HomogeneousBezier2 coefficients;
    for (std::size_t i = 0; i < count; ++i) {
        std::array<double, maxRationalSplineBlossomDegree> parameters;
        parameters.fill(hi);
        std::fill_n(parameters.begin(), count - 1 - i, lo);
        auto value = rationalSplineBlossom(cell.poles, cell.weights, count, cell.knots, parameters, true);
        if (!value || value->coordinates[2].sign() <= 0) return {};
        const auto j = first < last ? i : count - 1 - i;
        for (std::size_t axis = 0; axis < 3; ++axis)
            coefficients[3 * j + axis] = std::move(value->coordinates[axis]);
    }
    if (!normalizeTrimPolynomial(coefficients)) return {};
    return coefficients;
}

// Compare the exact minimum to zero. Endpoints of the span and the
// unique interior stationary point with positive second derivative are
// the only candidates. Squaring is valid after checking both signs.
bool nonnegativeCubic(std::array<Expansion, 4> p) {
    if (!normalizeTrimPolynomial(p)) return false;
    const auto &[d, c, b, a] = p;
    if (d.sign() < 0 || (d + c + b + a).sign() < 0) return false;
    if (a.sign() == 0) {
        const auto twiceB = Expansion(2.) * b;
        if (b.sign() <= 0 || c.sign() >= 0 || (twiceB + c).sign() <= 0) return true;
        return (Expansion(4.) * b * d - c * c).sign() >= 0;
    }
    const auto b2 = b * b, ac = a * c;
    const auto discriminant = b2 - Expansion(3.) * ac;
    if (discriminant.sign() <= 0) return true;
    const auto compareRoot = [&](const Expansion &value) {
        return value.sign() <= 0 ? 1 : (discriminant - value * value).sign();
    };
    const int lower = compareRoot(b), upper = compareRoot(b + Expansion(3.) * a);
    if (a.sign() > 0 ? lower <= 0 || upper >= 0 : lower >= 0 || upper <= 0) return true;
    const auto constant = b * (Expansion(2.) * b2 - Expansion(9.) * ac) + Expansion(27.) * a * a * d;
    return constant.sign() >= 0 &&
           (constant * constant - Expansion(4.) * discriminant * discriminant * discriminant).sign() >= 0;
}

// Use only the first two pseudo-remainders to propose a rational
// common root. Each normalized remainder has the same zeros as before.
std::optional<std::array<Expansion, 2>> quarticRepeatedRoot(const std::array<Expansion, 5> &p) {
    const auto &[e, d, c, b, a] = p;
    // 16a P - (4at+b) P'.
    std::array<Expansion, 3> remainder{
        Expansion(16.) * a * e - b * d,
        Expansion(12.) * a * d - Expansion(2.) * b * c,
        Expansion(8.) * a * c - Expansion(3.) * b * b};
    if (!normalizeTrimPolynomial(remainder)) return {};
    const auto &[C, B, A] = remainder;
    if (A.sign() == 0) {
        if (B.sign() == 0) return {};
        return std::array<Expansion, 2>{-C, B};
    }

    // Remainder of A² P' modulo At²+Bt+C.
    const auto square = A * A;
    const auto linear = Expansion(4.) * a * (B * B - A * C) - Expansion(3.) * b * A * B
                      + Expansion(2.) * c * square;
    const auto constant = Expansion(4.) * a * B * C - Expansion(3.) * b * A * C + d * square;
    if (linear.sign() != 0) return std::array<Expansion, 2>{-constant, linear};
    if (constant.sign() == 0 && (B * B - Expansion(4.) * A * C).sign() == 0)
        return std::array<Expansion, 2>{-B, Expansion(2.) * A};
    return {};
}

bool nonnegativeQuartic(std::array<Expansion, 5> p) {
    if (p[4].sign() == 0)
        return nonnegativeCubic({std::move(p[0]), std::move(p[1]), std::move(p[2]), std::move(p[3])});
    if (!normalizeTrimPolynomial(p)) return false;
    const auto &[e, d, c, b, a] = p;
    if (a.sign() > 0) {
        // Match (8a²t² + 4ab t + 4ac-b²)² = 64a³ P(t).
        // The leading three coefficients match by construction.
        const auto scale = Expansion(64.) * a * a * a;
        const auto linear = Expansion(4.) * a * b;
        const auto constant = Expansion(4.) * a * c - b * b;
        if ((constant * constant - scale * e).sign() == 0 &&
            (Expansion(2.) * linear * constant - scale * d).sign() == 0)
            return true;
    }

    auto root = quarticRepeatedRoot(p);
    if (!root || !normalizeTrimPolynomial(*root)) return false;
    const auto &[u, v] = *root;
    if (v.sign() == 0) return false;
    // Proposed factorization v⁴ P = (vt-u)² Q. Construct the
    // quotient from the leading coefficients and verify both remainders.
    const auto vv = v * v, uv = u * v, uu = u * u;
    const auto q2 = a * vv;
    const auto q1 = b * vv + Expansion(2.) * a * uv;
    const auto q0 = c * vv + Expansion(2.) * b * uv + Expansion(3.) * a * uu;
    const auto scale = vv * vv;
    if ((uu * q0 - scale * e).sign() != 0 ||
        (uu * q1 - Expansion(2.) * uv * q0 - scale * d).sign() != 0)
        return false;
    return nonnegativeCubic({q0, q1, q2, Expansion{}});
}

template<std::size_t N>
int trimPolynomialDegree(const std::array<Expansion, N> &p) {
    for (int degree = int(N) - 1; degree >= 0; --degree)
        if (p[degree].sign() != 0) return degree;
    return -1;
}

// The remainder only multiplies two normalized coefficients at a time.
constexpr int trimFactorMinimumBit = -400;

// Eliminate one power at a time without division. Common binary
// rescalings keep each elimination within the exact product range.
template<std::size_t N>
std::optional<std::array<Expansion, N>> trimPseudoRemainder(std::array<Expansion, N> numerator,
                                                         const std::array<Expansion, N> &divisor,
                                                         int degree, int divisorDegree,
                                                         bool normalizeLast = true) {
    const bool negatedDivisor = divisor[divisorDegree].sign() < 0;
    const auto leading = negatedDivisor ? -divisor[divisorDegree] : divisor[divisorDegree];
    for (int k = degree; k >= divisorDegree; --k) {
        if (numerator[k].sign() == 0) continue;
        const int offset = k - divisorDegree;
        const auto pivot = negatedDivisor ? -numerator[k] : numerator[k];
        for (int i = 0; i < k; ++i) {
            numerator[i] = numerator[i] * leading;
            if (i >= offset) numerator[i] = numerator[i] - pivot * divisor[i - offset];
        }
        numerator[k] = Expansion{};
        // A final constant is used only for its sign. The Sturm path
        // tries to reduce the content of other completed remainders first.
        if (k == 1 || (!normalizeLast && trimPolynomialDegree(numerator) < divisorDegree)) break;
        if (!normalizeTrimPolynomial(numerator, trimFactorMinimumBit)) return {};
    }
    return numerator;
}

// Remove a common odd factor when all coefficients fit on one exact
// binary64 integer lattice. This limits coefficient growth in the
// remainder chain; wide expansions keep their original exact scale.
template<std::size_t N>
bool removeSmallTrimContent(std::array<Expansion, N> &p, int degree) {
    double largest = 0.;
    for (int i = 0; i <= degree; ++i) {
        if (!p[i].singleComponent()) return false;
        largest = std::max(largest, std::abs(p[i].leading()));
    }
    const int shift = 52 - std::ilogb(largest);
    std::array<std::int64_t, N> integers;
    std::int64_t content = 0;
    for (int i = 0; i <= degree; ++i) {
        const double value = p[i].leading();
        const double units = std::scalbn(value, shift);
        if ((units == 0. && value != 0.) || units != std::trunc(units)) return false;
        integers[i] = static_cast<std::int64_t>(units);
        content = std::gcd(content, integers[i]);
    }
    const int scale = -std::ilogb(double(static_cast<std::int64_t>(std::scalbn(largest, shift)) / content));
    for (int i = 0; i <= degree; ++i)
        p[i] = Expansion(std::scalbn(double(integers[i] / content), scale));
    return true;
}

constexpr int maxTrimRatioBits = 22;
constexpr std::int64_t maxTrimRatioTerm = std::int64_t{1} << maxTrimRatioBits;

// Continued fractions propose a compact ratio. Only the exact cross
// product identity permits replacing the expansion's coefficients.
std::optional<std::pair<std::int64_t, std::int64_t>> exactTrimRatio(const Expansion &coefficient,
                                                                   const Expansion &reference) {
    const int sign = coefficient.sign();
    if (sign == 0) return std::pair<std::int64_t, std::int64_t>{0, 1};
    double fraction = std::abs(coefficient.estimate() / reference.estimate());
    std::int64_t p0 = 0, p1 = 1, q0 = 1, q1 = 0;
    for (;;) {
        const double integer = std::floor(fraction);
        if (!(integer <= maxTrimRatioTerm)) return {};
        const auto digit = static_cast<std::int64_t>(integer);
        const auto numerator = digit * p1 + p0, denominator = digit * q1 + q0;
        if (numerator > maxTrimRatioTerm || denominator > maxTrimRatioTerm) return {};
        const auto residual = coefficient * Expansion(double(denominator)) -
                              reference * Expansion(double(sign * numerator));
        if (residual.sign() == 0) return std::pair{sign * numerator, denominator};
        if (fraction == integer) return {};
        fraction = 1. / (fraction - integer);
        p0 = p1;
        p1 = numerator;
        q0 = q1;
        q1 = denominator;
    }
}

using TrimSignPolynomial = std::array<Expansion, detail::maxExactSplineLimitDegree + 1>;

// Exact midpoint subdivision can settle a weak Bernstein hull without
// converting to power coefficients. The caller normalizes the entire
// net first, leaving ample exponent range for all the midpoint products.
bool nonnegativeExactTrimHull(TrimSignPolynomial controls, std::size_t count,
                              unsigned depth, unsigned &nodes) {
    if (nodes == 0) return false;
    --nodes;
    if (controls.front().sign() < 0 || controls[count - 1].sign() < 0) return false;
    if (std::all_of(controls.begin(), controls.begin() + count,
                    [](const Expansion &c) { return c.sign() >= 0; })) return true;
    if (depth == 0) return false;

    TrimSignPolynomial left, right;
    left[0] = controls[0];
    right[count - 1] = controls[count - 1];
    const Expansion half(.5);
    for (std::size_t row = 1; row < count; ++row) {
        for (std::size_t i = 0; i < count - row; ++i)
            controls[i] = (controls[i] + controls[i + 1]) * half;
        left[row] = controls[0];
        right[count - 1 - row] = controls[count - 1 - row];
    }
    return nonnegativeExactTrimHull(std::move(left), count, depth - 1, nodes)
        && nonnegativeExactTrimHull(std::move(right), count, depth - 1, nodes);
}


bool normalizeTrimRootPolynomial(TrimSignPolynomial &polynomial, int degree) {
    if (removeSmallTrimContent(polynomial, degree)) return true;
    // Reconstruction only multiplies an expansion by small integers.
    // The narrower exponent bound is required before multiplying two
    // coefficients in the next pseudo-remainder.
    constexpr int trimReconstructionMinimumBit = 2 * trimFactorMinimumBit;
    if (!normalizeTrimPolynomial(polynomial, trimReconstructionMinimumBit)) return false;
    int pivot = 0;
    for (int i = 1; i <= degree; ++i)
        if (std::abs(polynomial[i].leading()) > std::abs(polynomial[pivot].leading())) pivot = i;
    const auto &coefficient = polynomial[pivot];
    const auto reference = coefficient.sign() > 0 ? coefficient : -coefficient;
    std::array<std::pair<std::int64_t, std::int64_t>, detail::maxExactSplineLimitDegree + 1> ratios;
    std::int64_t common = 1;
    // Inconclusive reconstruction leaves the normalized expansions usable.
    for (int i = 0; i <= degree; ++i) {
        const auto ratio = exactTrimRatio(polynomial[i], reference);
        if (!ratio) return normalizeTrimPolynomial(polynomial, trimFactorMinimumBit);
        common = std::lcm(common, ratio->second);
        if (common > maxTrimRatioTerm) return normalizeTrimPolynomial(polynomial, trimFactorMinimumBit);
        ratios[i] = *ratio;
    }
    for (int i = 0; i <= degree; ++i) {
        const auto [numerator, denominator] = ratios[i];
        polynomial[i] = Expansion(std::scalbn(double(numerator * (common / denominator)), -maxTrimRatioBits));
    }
    return true;
}

// Sturm signs are limits from the interior of [0,1]. At an endpoint
// zero use the first nonzero Taylor coefficient, including its parity
// at the right endpoint. All coefficients arrive on a common binary scale.
template<std::size_t N>
std::array<int, 2> trimEndpointSigns(const std::array<Expansion, N> &p, int degree) {
    std::array<int, 2> signs{};
    for (int order = 0; order <= degree && (!signs[0] || !signs[1]); ++order) {
        if (!signs[0]) signs[0] = p[order].sign();
        if (signs[1]) continue;
        Expansion coefficient;
        for (int i = order; i <= degree; ++i)
            coefficient = coefficient + Expansion(detail::binomial(i, order)) * p[i];
        signs[1] = order % 2 == 0 ? coefficient.sign() : -coefficient.sign();
    }
    return signs;
}

// Exact division by t and (1-t) leaves the sign on (0,1) unchanged.
// Removing endpoint roots reduces the degree before the Sturm chain.
int stripTrimEndpointFactors(TrimSignPolynomial &polynomial) {
    int degree = trimPolynomialDegree(polynomial);
    if (degree < 0) return degree;
    const auto first = std::find_if(polynomial.begin(), polynomial.begin() + degree + 1,
                                    [](const Expansion &c) { return c.sign() != 0; });
    const auto leadingZeros = first - polynomial.begin();
    if (leadingZeros != 0) {
        const auto end = polynomial.begin() + degree + 1;
        const auto last = std::move(first, end, polynomial.begin());
        std::fill(last, end, Expansion{});
        degree -= int(leadingZeros);
    }
    while (degree > 0) {
        Expansion atOne;
        for (int i = 0; i <= degree; ++i) atOne = atOne + polynomial[i];
        if (atOne.sign() != 0) break;
        // The quotient coefficients are the successive partial sums.
        for (int i = 1; i < degree; ++i) polynomial[i] = polynomial[i] + polynomial[i - 1];
        polynomial[degree--] = Expansion{};
    }
    return degree;
}

// Each Sturm chain counts distinct interior roots and ends in gcd(P,P').
// Repeating on that gcd lowers the multiplicity of each root by one.
// The alternating sum counts exactly those with odd multiplicity.
bool nonnegativeTrimByRootCount(TrimSignPolynomial p) {
    int degree = stripTrimEndpointFactors(p);
    if (degree < 0) return true;
    if (!normalizeTrimRootPolynomial(p, degree)) return false;
    const auto endpoints = trimEndpointSigns(p, degree);
    if (endpoints[0] < 0 || endpoints[1] < 0) return false;

    int oddRoots = 0;
    for (int sign = 1; degree > 0; sign = -sign) {
        TrimSignPolynomial divisor;
        for (int i = 1; i <= degree; ++i) divisor[i - 1] = Expansion(double(i)) * p[i];
        int divisorDegree = degree - 1;
        if (!normalizeTrimRootPolynomial(divisor, divisorDegree)) return false;
        auto previous = trimEndpointSigns(p, degree);
        int roots = 0;
        for (;;) {
            const auto next = trimEndpointSigns(divisor, divisorDegree);
            roots += int(previous[0] != next[0]) - int(previous[1] != next[1]);
            if (divisorDegree == 0) break;
            auto remainder = trimPseudoRemainder(std::move(p), divisor, degree, divisorDegree, false);
            if (!remainder) return false;
            const int remainderDegree = trimPolynomialDegree(*remainder);
            if (remainderDegree < 0) break;
            if (remainderDegree > 0 && !normalizeTrimRootPolynomial(*remainder, remainderDegree)) return false;
            p = std::move(divisor);
            degree = divisorDegree;
            divisor = std::move(*remainder);
            for (int i = 0; i <= remainderDegree; ++i) divisor[i] = -divisor[i];
            divisorDegree = remainderDegree;
            previous = next;
        }
        oddRoots += sign * roots;
        if (roots == 0) break;
        p = std::move(divisor);
        degree = divisorDegree;
    }
    return oddRoots == 0;
}

// Find a candidate common factor of P and P', then certify P = G² L
// up to a positive scale. The affine L must be nonnegative on [0,1].
template<std::size_t N>
bool nonnegativeSquareWithAffineCofactor(std::array<Expansion, N> p) {
    static_assert(N == 6 || N == 8);
    constexpr int factorDegree = (N - 2) / 2;
    if (!normalizeTrimPolynomial(p) || p.front().sign() < 0) return false;
    auto numerator = p;
    std::array<Expansion, N> divisor;
    Expansion end = p.front();
    for (std::size_t i = 1; i < N; ++i) {
        divisor[i - 1] = Expansion(double(i)) * p[i];
        end = end + p[i];
    }
    if (end.sign() < 0 || !normalizeTrimPolynomial(divisor)) return false;
    int degree = int(N) - 1, divisorDegree = degree - 1;
    while (divisorDegree > factorDegree) {
        auto remainder = trimPseudoRemainder(std::move(numerator), divisor, degree, divisorDegree);
        if (!remainder) return false;
        numerator = std::move(divisor);
        degree = divisorDegree;
        divisor = std::move(*remainder);
        divisorDegree = trimPolynomialDegree(divisor);
    }
    if (divisorDegree != factorDegree) return false;

    std::array<Expansion, N - 1> square;
    for (int i = 0; i <= factorDegree; ++i)
        for (int j = 0; j <= factorDegree; ++j)
            square[i + j] = square[i + j] + divisor[i] * divisor[j];

    // After scaling G², the identity below has at most two square
    // coefficients and one coefficient of P per product (lowest possible bit at -950).
    if (!normalizeTrimPolynomial(square, trimFactorMinimumBit)) return false;
    // Let B be the scaled square. Match the top two coefficients of
    // B.back()² P = B L, then check every remaining identity.
    const auto scale = square.back() * square.back();
    const auto slope = square.back() * p.back();
    const auto intercept = square.back() * p[N - 2] - square[N - 3] * p.back();
    if (intercept.sign() < 0 || (intercept + slope).sign() < 0) return false;
    for (std::size_t i = 0; i < N - 2; ++i) {
        auto coefficient = square[i] * intercept;
        if (i != 0) coefficient = coefficient + square[i - 1] * slope;
        if ((coefficient - scale * p[i]).sign() != 0) return false;
    }
    return true;
}

bool nonnegativeQuintic(std::array<Expansion, 6> p) {
    if (p[5].sign() == 0)
        return nonnegativeQuartic({std::move(p[0]), std::move(p[1]), std::move(p[2]), std::move(p[3]), std::move(p[4])});
    return nonnegativeSquareWithAffineCofactor(std::move(p));
}

bool nonnegativeSextic(std::array<Expansion, 7> p) {
    if (p[6].sign() == 0)
        return nonnegativeQuintic({std::move(p[0]), std::move(p[1]), std::move(p[2]),
                                   std::move(p[3]), std::move(p[4]), std::move(p[5])});
    if (p[6].sign() < 0 || !normalizeTrimPolynomial(p)) return false;
    const auto &a = p[6], &b = p[5], &c = p[4], &d = p[3];
    // Match the four highest powers in 256 a⁵ P = (A t³ + B t² + C t + D)².
    // The remaining three identities certify the square without root isolation.
    const auto a2 = a * a, a3 = a2 * a, b2 = b * b;
    const auto B = Expansion(8.) * a2 * b;
    const auto C = Expansion(8.) * a2 * c - Expansion(2.) * a * b2;
    const auto D = Expansion(8.) * a2 * d - Expansion(4.) * a * b * c + b2 * b;
    const auto scale = Expansion(256.) * a3 * a2;
    return (C * C + Expansion(2.) * B * D - scale * p[2]).sign() == 0
        && (Expansion(2.) * C * D - scale * p[1]).sign() == 0
        && (D * D - scale * p[0]).sign() == 0;
}

}

std::optional<Vec2> detail::exactRationalSplinePoint(const Vec2 *poles, const double *weights,
                                                    std::size_t count, const double *knots, double parameter) {
    constexpr std::size_t maxPointPoles = maxExactSplineLimitDegree + 1;
    if (count > maxPointPoles) return {};
    std::array<double, maxRationalSplineBlossomDegree> parameters;
    parameters.fill(parameter);
    const auto value = rationalSplineBlossom(poles, weights, count, knots, parameters);
    if (!value) return {};
    constexpr int minBit = std::numeric_limits<double>::min_exponent - 1;
    const auto &w = value->coordinates[2];
    Vec2 result;
    for (std::size_t j = 0; j < 2; ++j) {
        const auto &numerator = value->coordinates[j];
        const double nearest = numerator.estimate() / w.estimate();
        // Candidate division is rounded. Only the exact product identity
        // can publish a Cartesian coordinate.
        bool found = false;
        for (double candidate : {nearest, std::nextafter(nearest, -INFINITY), std::nextafter(nearest, INFINITY)}) {
            if (!boundedExpansionInput(candidate) || value->weightBit + lowestBit(candidate) < minBit ||
                (numerator - Expansion(candidate) * w).sign() != 0)
                continue;
            result[j] = candidate;
            found = true;
            break;
        }
        if (!found) return {};
    }
    return result;
}

int detail::exactRationalSplineRangeSide(const Vec2 *poles, const double *weights,
                                          std::size_t count, const double *knots,
                                          Interval range, std::size_t axis, double limit) {
    if (count < 2 || count > maxRationalSplineBlossomPoles || axis >= 2 || !range.isFinite() || range.lo > range.hi
        || !boundedExpansionInput(limit)) return 0;
    constexpr int minBit = std::numeric_limits<double>::min_exponent - 1;
    int side = 0;
    // These blossom values are the controls of the restricted Bezier
    // curve. Positive weights give the same strict sign on its whole range.
    for (std::size_t i = 0; i < count; ++i) {
        std::array<double, maxRationalSplineBlossomDegree> parameters;
        parameters.fill(range.hi);
        std::fill_n(parameters.begin(), count - 1 - i, range.lo);
        const auto value = rationalSplineBlossom(poles, weights, count, knots, parameters);
        if (!value || value->weightBit + lowestBit(limit) < minBit) return 0;
        const auto &coordinates = value->coordinates;
        const int sign = (coordinates[axis] - coordinates[2] * Expansion(limit)).sign();
        if (sign == 0 || (side != 0 && side != sign)) return 0;
        side = sign;
    }
    return side;
}

bool detail::exactRationalSplineCellTrace(const RationalSplineCell2 &a, const RationalSplineCell2 &b) {
    const auto p = exactHomogeneousBezier(a), q = exactHomogeneousBezier(b);
    if (!p || !q) return false;
    const int degreeA = int(a.count) - 1, degreeB = int(b.count) - 1;
    // The Bernstein product denominator C(degreeA + degreeB, k) is
    // common to all terms of each residual, so compare only its numerator.
    for (int k = 0; k <= degreeA + degreeB; ++k) {
        std::array<Expansion, 2> residual;
        for (int i = std::max(0, k - degreeB); i <= std::min(k, degreeA); ++i) {
            const int j = k - i;
            const Expansion factor(binomial(degreeA, i) * binomial(degreeB, j));
            for (int axis = 0; axis < 2; ++axis)
                residual[axis] = residual[axis] + factor * ((*p)[3 * i + axis] * (*q)[3 * j + 2]
                                                           - (*p)[3 * i + 2] * (*q)[3 * j + axis]);
        }
        if (residual[0].sign() != 0 || residual[1].sign() != 0) return false;
    }
    return true;
}

bool detail::exactRationalSplineEndpointsMatch(const RationalSplineCell2 &a, const RationalSplineCell2 &b) {
    const auto at = [](const RationalSplineCell2 &cell, double t) {
        std::array<double, maxRationalSplineBlossomDegree> parameters;
        parameters.fill(t);
        return rationalSplineBlossom(cell.poles, cell.weights, cell.count, cell.knots, parameters);
    };
    auto p = at(a, a.directedRange.hi), q = at(b, b.directedRange.lo);
    if (!p || !q || p->coordinates[2].sign() <= 0 || q->coordinates[2].sign() <= 0
        || !normalizeTrimPolynomial(p->coordinates) || !normalizeTrimPolynomial(q->coordinates)) return false;
    for (std::size_t axis = 0; axis < 2; ++axis)
        if ((p->coordinates[axis] * q->coordinates[2] - p->coordinates[2] * q->coordinates[axis]).sign() != 0)
            return false;
    return true;
}

bool detail::exactRationalSplineStraightCell(const RationalSplineCell2 &cell, const Vec2 &start, const Vec2 &end) {
    for (double coordinate : {start.x(), start.y(), end.x(), end.y()})
        if (!boundedExpansionInput(coordinate) || lowestBit(coordinate) < -150) return false;
    const auto controls = exactHomogeneousBezier(cell);
    if (!controls) return false;
    const auto dx = difference(end.x(), start.x()), dy = difference(end.y(), start.y());
    const int axis = dx.sign() != 0 ? 0 : 1;
    const int direction = axis == 0 ? dx.sign() : dy.sign();
    if (direction == 0) return false;
    for (std::size_t i = 0; i < cell.count; ++i) {
        const auto &w = (*controls)[3 * i + 2];
        const auto x = (*controls)[3 * i] - w * Expansion(start.x());
        const auto y = (*controls)[3 * i + 1] - w * Expansion(start.y());
        if ((dx * y - dy * x).sign() != 0) return false;
        if (i == 0) continue;
        const auto step = (*controls)[3 * i + axis] * (*controls)[3 * (i - 1) + 2]
                        - (*controls)[3 * (i - 1) + axis] * w;
        if (step.sign() != direction) return false;
    }
    return true;
}

bool detail::exactGeometricWeights(const double *weights, std::size_t count) {
    if (count < 2 || std::fegetround() != FE_TONEAREST) return false;
    int bit = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (!(weights[i] > 0.) || !boundedExpansionInput(weights[i])) return false;
        bit = std::min(bit, lowestBit(weights[i]));
    }
    if (2 * bit < std::numeric_limits<double>::min_exponent - 1) return false;
    const Expansion first(weights[0]), second(weights[1]);
    for (std::size_t i = 2; i < count; ++i)
        if ((first * Expansion(weights[i]) - second * Expansion(weights[i - 1])).sign() != 0)
            return false;
    return true;
}

bool detail::exactSplineOnLimitSide(const Vec2 *poles, const double *weights, std::size_t count,
                                  const double *knots, Interval range, std::size_t axis, double limit, bool above) {
    constexpr int minBit = std::numeric_limits<double>::min_exponent - 1;
    constexpr std::size_t maxControls = maxExactSplineLimitDegree + 1;
    if (count < 4 || count > maxControls || axis >= 2 || !boundedExpansionInput(limit)) return false;
    const double lo = range.lo, hi = range.hi;
    if (!(knots[count - 2] <= lo && lo < hi && hi <= knots[count - 1])) return false;
    // On the complete clamped cell, geometric weights give a bijective
    // Möbius parameter change. The sign is that of the unweighted
    // Bernstein polynomial over the whole interval.
    const auto middle = knots + count - 1;
    const bool projective = count >= 8
        && std::all_of(knots, middle, [lo](double knot) { return knot == lo; })
        && std::all_of(middle, middle + count - 1, [hi](double knot) { return knot == hi; })
        && exactGeometricWeights(weights, count);
    std::array<Expansion, maxControls> b;
    for (std::size_t i = 0; i < count; ++i) {
        if (projective) {
            if (!boundedExpansionInput(poles[i][axis])) return false;
            b[i] = above ? difference(poles[i][axis], limit) : difference(limit, poles[i][axis]);
            continue;
        }
        std::array<double, maxRationalSplineBlossomDegree> parameters;
        parameters.fill(hi);
        std::fill_n(parameters.begin(), count - 1 - i, lo);
        // Include all active widths even at exact endpoints. All
        // controls then carry the same positive scale, also across odd knot widths.
        const auto value = rationalSplineBlossom(poles, weights, count, knots, parameters, true);
        if (!value || value->weightBit + lowestBit(limit) < minBit) return false;
        const auto offset = value->coordinates[axis] - value->coordinates[2] * Expansion(limit);
        b[i] = above ? offset : -offset;
    }
    if (count > 10) {
        auto controls = b;
        unsigned nodes = 16;
        if (normalizeTrimPolynomial(controls, trimFactorMinimumBit)
            && nonnegativeExactTrimHull(std::move(controls), count, 4, nodes)) return true;
    }
    // With a zero at the last endpoint, reverse the parameter to use
    // the same division by t as for a zero at the first endpoint.
    if (count >= 8 && b.front().sign() != 0 && b[count - 1].sign() == 0)
        std::reverse(b.begin(), b.begin() + count);
    // Convert the signed Bernstein controls to power coefficients using forward differences.
    std::array<Expansion, maxControls> p;
    std::size_t binomial = 1;
    for (std::size_t order = 0; order < count; ++order) {
        p[order] = Expansion(double(binomial)) * b[0];
        for (std::size_t j = 0; j + order + 1 < count; ++j) b[j] = b[j + 1] - b[j];
        binomial = binomial * (count - 1 - order) / (order + 1);
    }
    if (count == 4) return nonnegativeCubic({std::move(p[0]), std::move(p[1]), std::move(p[2]), std::move(p[3])});
    if (count == 5) return nonnegativeQuartic({std::move(p[0]), std::move(p[1]), std::move(p[2]),
                                             std::move(p[3]), std::move(p[4])});
    if (count == 6) return nonnegativeQuintic({std::move(p[0]), std::move(p[1]), std::move(p[2]),
                                             std::move(p[3]), std::move(p[4]), std::move(p[5])});
    std::array<Expansion, 7> sextic;
    if (count == 7) {
        std::move(p.begin(), p.begin() + sextic.size(), sextic.begin());
        return nonnegativeSextic(std::move(sextic));
    }
    if (trimPolynomialDegree(p) <= 7) {
        // An exact endpoint factor t preserves the quotient's sign on (0,1].
        if (p[7].sign() == 0 || p.front().sign() == 0) {
            const auto first = p[7].sign() == 0 ? p.begin() : p.begin() + 1;
            std::copy_n(first, sextic.size(), sextic.begin());
            if (nonnegativeSextic(std::move(sextic))) return true;
        }
        if (p[7].sign() != 0) {
            std::array<Expansion, 8> septic;
            std::copy_n(p.begin(), septic.size(), septic.begin());
            if (nonnegativeSquareWithAffineCofactor(std::move(septic))) return true;
        }
    }
    return nonnegativeTrimByRootCount(std::move(p));
}

int orient2d(const Vec2 &a, const Vec2 &b, const Vec2 &c) {
    const double left = (a.x() - c.x()) * (b.y() - c.y());
    const double right = (a.y() - c.y()) * (b.x() - c.x());
    const double determinant = left - right;
    const double bound = kOrient2dErrorBound * (std::fabs(left) + std::fabs(right));
    if (determinant > bound) return 1;
    if (-determinant > bound) return -1;

    const Expansion exact = difference(a.x(), c.x()) * difference(b.y(), c.y())
                          - difference(a.y(), c.y()) * difference(b.x(), c.x());
    return exact.sign();
}

// Formula di Shewchuk con d come riferimento: il suo segno e' opposto alla
// convenzione di orient3d (d dalla parte della normale -> positivo).
int orient3d(const Vec3 &a, const Vec3 &b, const Vec3 &c, const Vec3 &d) {
    const double adx = a.x() - d.x(), ady = a.y() - d.y(), adz = a.z() - d.z();
    const double bdx = b.x() - d.x(), bdy = b.y() - d.y(), bdz = b.z() - d.z();
    const double cdx = c.x() - d.x(), cdy = c.y() - d.y(), cdz = c.z() - d.z();
    const double bdxcdy = bdx * cdy, cdxbdy = cdx * bdy;
    const double cdxady = cdx * ady, adxcdy = adx * cdy;
    const double adxbdy = adx * bdy, bdxady = bdx * ady;
    const double determinant = adz * (bdxcdy - cdxbdy) + bdz * (cdxady - adxcdy) + cdz * (adxbdy - bdxady);
    const double permanent = (std::fabs(bdxcdy) + std::fabs(cdxbdy)) * std::fabs(adz)
                           + (std::fabs(cdxady) + std::fabs(adxcdy)) * std::fabs(bdz)
                           + (std::fabs(adxbdy) + std::fabs(bdxady)) * std::fabs(cdz);
    const double bound = kOrient3dErrorBound * permanent;
    if (determinant > bound) return -1;
    if (-determinant > bound) return 1;

    const Expansion eadx = difference(a.x(), d.x()), eady = difference(a.y(), d.y()), eadz = difference(a.z(), d.z());
    const Expansion ebdx = difference(b.x(), d.x()), ebdy = difference(b.y(), d.y()), ebdz = difference(b.z(), d.z());
    const Expansion ecdx = difference(c.x(), d.x()), ecdy = difference(c.y(), d.y()), ecdz = difference(c.z(), d.z());
    const Expansion exact = eadz * (ebdx * ecdy - ecdx * ebdy)
                          + ebdz * (ecdx * eady - eadx * ecdy)
                          + ecdz * (eadx * ebdy - ebdx * eady);
    return -exact.sign();
}

}

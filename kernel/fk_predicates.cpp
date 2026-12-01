#include "fk_predicates.h"

#include <algorithm>
#include <array>
#include <cfenv>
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

    double leading() const { return terms_.empty() ? 0. : terms_.back(); }

    bool normalizePolynomialCoefficient(int shift) {
        for (double &term : terms_) {
            // Reserve enough exponent range for products of six coefficients.
            if (std::ilogb(std::abs(term)) + shift - 52 < -150) return false;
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
bool normalizeTrimPolynomial(std::array<Expansion, N> &polynomial) {
    double largest = 0.;
    for (const auto &coefficient : polynomial) largest = std::max(largest, std::abs(coefficient.leading()));
    if (largest == 0.) return true;
    const int shift = -std::ilogb(largest);
    for (auto &coefficient : polynomial)
        if (!coefficient.normalizePolynomialCoefficient(shift)) return false;
    return true;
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

using QuinticPolynomial = std::array<Expansion, 6>;

int trimPolynomialDegree(const QuinticPolynomial &p) {
    for (int degree = 5; degree >= 0; --degree)
        if (p[degree].sign() != 0) return degree;
    return -1;
}

// Eliminate one power at a time without division. Common binary
// rescalings keep each elimination within the exact product range.
std::optional<QuinticPolynomial> trimPseudoRemainder(QuinticPolynomial numerator,
                                                    const QuinticPolynomial &divisor,
                                                    int degree, int divisorDegree) {
    for (int k = degree; k >= divisorDegree; --k) {
        if (numerator[k].sign() == 0) continue;
        const int offset = k - divisorDegree;
        for (int i = 0; i < k; ++i) {
            numerator[i] = numerator[i] * divisor[divisorDegree];
            if (i >= offset) numerator[i] = numerator[i] - numerator[k] * divisor[i - offset];
        }
        numerator[k] = Expansion{};
        if (!normalizeTrimPolynomial(numerator)) return {};
    }
    return numerator;
}

// Propose the quadratic common factor of P and P'. The candidate
// authorizes nothing until its squared factorization is verified.
std::optional<QuinticPolynomial> quinticQuadraticFactor(const QuinticPolynomial &p) {
    QuinticPolynomial numerator = p, divisor;
    for (int i = 1; i <= 5; ++i) divisor[i - 1] = Expansion(double(i)) * p[i];
    if (!normalizeTrimPolynomial(divisor)) return {};
    int degree = 5, divisorDegree = 4;
    while (divisorDegree > 2) {
        auto remainder = trimPseudoRemainder(std::move(numerator), divisor, degree, divisorDegree);
        if (!remainder) return {};
        numerator = std::move(divisor);
        degree = divisorDegree;
        divisor = std::move(*remainder);
        divisorDegree = trimPolynomialDegree(divisor);
    }
    if (divisorDegree != 2) return {};
    return divisor;
}

bool nonnegativeQuintic(QuinticPolynomial p) {
    if (p[5].sign() == 0)
        return nonnegativeQuartic({std::move(p[0]), std::move(p[1]), std::move(p[2]), std::move(p[3]), std::move(p[4])});
    if (!normalizeTrimPolynomial(p)) return false;
    const auto factor = quinticQuadraticFactor(p);
    if (!factor) return false;
    const auto &c = (*factor)[0], &b = (*factor)[1], &a = (*factor)[2];
    const std::array<Expansion, 5> square{c * c, Expansion(2.) * b * c, b * b + Expansion(2.) * a * c,
                                          Expansion(2.) * a * b, a * a};
    // a⁴ P = G² L. Determine L from the two leading terms, then
    // verify the other four terms and its sign on the closed interval.
    const auto scale = square[4] * square[4];
    const auto slope = square[4] * p[5];
    const auto intercept = square[4] * p[4] - square[3] * p[5];
    if (intercept.sign() < 0 || (intercept + slope).sign() < 0) return false;
    for (std::size_t i = 0; i < 4; ++i) {
        auto coefficient = square[i] * intercept;
        if (i != 0) coefficient = coefficient + square[i - 1] * slope;
        if ((coefficient - scale * p[i]).sign() != 0) return false;
    }
    return true;
}

}

std::optional<Vec2> detail::exactRationalSplinePoint(const Vec2 *poles, const double *weights,
                                                    std::size_t count, const double *knots, double parameter) {
    constexpr std::size_t maxPointPoles = 9;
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

bool detail::exactSplineOnLimitSide(const Vec2 *poles, const double *weights, std::size_t count,
                                  const double *knots, std::size_t axis, double limit, bool above) {
    constexpr int minBit = std::numeric_limits<double>::min_exponent - 1;
    if (count < 4 || count > 6 || axis >= 2 || !boundedExpansionInput(limit)) return false;
    const double lo = knots[count - 2], hi = knots[count - 1];
    if (!(lo < hi)) return false;
    std::array<Expansion, 6> b;
    for (std::size_t i = 0; i < count; ++i) {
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
    const auto first = b[1] - b[0], second = b[2] - b[1], third = b[3] - b[2];
    const auto difference2 = second - first, difference3 = third - second - difference2;
    if (count == 4)
        return nonnegativeCubic({b[0], Expansion(3.) * first, Expansion(3.) * difference2, difference3});
    const auto fourth = b[4] - b[3];
    const auto secondDifference3 = fourth - third - (third - second);
    const auto difference4 = secondDifference3 - difference3;
    if (count == 5)
        return nonnegativeQuartic({b[0], Expansion(4.) * first, Expansion(6.) * difference2,
            Expansion(4.) * difference3, difference4});
    const auto fifth = b[5] - b[4];
    const auto thirdDifference3 = fifth - fourth - (fourth - third);
    return nonnegativeQuintic({b[0], Expansion(5.) * first, Expansion(10.) * difference2,
        Expansion(10.) * difference3, Expansion(5.) * difference4, thirdDifference3 - secondDifference3 - difference4});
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

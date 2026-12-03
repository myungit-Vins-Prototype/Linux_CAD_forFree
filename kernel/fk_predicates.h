#ifndef FORGECAD_FK_PREDICATES_H
#define FORGECAD_FK_PREDICATES_H

#include "fk_math.h"
#include <cstddef>
#include <optional>

// Predicati geometrici esatti (Shewchuk, "Adaptive Precision Floating-Point
// Arithmetic and Fast Robust Geometric Predicates", 1997): un filtro in
// virgola mobile con limite d'errore garantito e, solo se il segno e'
// incerto, il calcolo esatto con espansioni di double. Il segno restituito e'
// esatto per qualunque input finito (senza overflow/underflow).
namespace ForgeCad::Kernel {

// +1 se a, b, c sono in senso antiorario (c a sinistra di a->b),
// -1 se in senso orario, 0 se allineati.
int orient2d(const Vec2 &a, const Vec2 &b, const Vec2 &c);

// +1 se d sta dalla parte della normale (b - a) x (c - a) del piano abc,
// -1 dalla parte opposta, 0 se i quattro punti sono complanari.
int orient3d(const Vec3 &a, const Vec3 &b, const Vec3 &c, const Vec3 &d);

namespace detail {
// Verify a positive geometric progression by exact cross products.
bool exactGeometricWeights(const double *weights, std::size_t count);
// Exact Cartesian value on a nonempty rational spline knot cell. The
// knot array contains the 2 * degree active knots, with the cell at its
// center. Empty means the point could not be proved in binary64.
std::optional<Vec2> exactRationalSplinePoint(const Vec2 *poles, const double *weights,
                                            std::size_t count, const double *knots, double parameter);
// For spline degree up to twelve, -1 or +1 if the subrange is strictly below or above limit in
// the selected axis. Zero includes boundary contact and inconclusive proof.
int exactRationalSplineRangeSide(const Vec2 *poles, const double *weights, std::size_t count,
                                const double *knots, Interval range, std::size_t axis, double limit);
// Two restrictions of native knot cells, each given by its active data.
struct RationalSplineCell2 {
    const Vec2 *poles;
    const double *weights;
    std::size_t count;
    const double *knots;
    Interval directedRange;
};
// Compare both Cartesian coordinates over matched directed ranges.
// The result is conservative and supports degrees up to twelve.
bool exactRationalSplineCellTrace(const RationalSplineCell2 &a, const RationalSplineCell2 &b);
// Compare the end of A and the start of B without Cartesian division.
bool exactRationalSplineEndpointsMatch(const RationalSplineCell2 &a, const RationalSplineCell2 &b);
// Prove collinearity with the chord and strict progression in its direction.
bool exactRationalSplineStraightCell(const RationalSplineCell2 &cell, const Vec2 &start, const Vec2 &end);
// Prove the closed half-plane on a subrange of a cubic or higher-degree cell
// with a verified square factor and nonnegative cofactor. The quartic
// cofactor can be quadratic, the quintic proof uses an affine one,
// the sextic proof recognizes a cubic square, and the general proof
// through degree twelve counts interior roots of odd multiplicity when exact remainders
// fit the exponent budget. Higher-degree representations of supported
// lower-degree polynomials are recognized.
// Uses active poles, positive weights and 2 * degree knots as above.
constexpr int maxExactSplineLimitDegree = 12;
bool exactSplineOnLimitSide(const Vec2 *poles, const double *weights, std::size_t count,
                          const double *knots, Interval range, std::size_t axis, double limit, bool above);
}

}

#endif

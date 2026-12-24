#include "fk_surface_curve_bounds.h"
#include "fk_predicates.h"
#include "fk_surface_bound_math.h"
#include "fk_bspline.h"
#include "fk_bspline_surface.h"
#include "fk_cancel.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <stdexcept>
#include <vector>

namespace ForgeCad::Kernel::detail {
namespace {
// Fixed work/storage limits, independent of the requested geometric budget.
constexpr std::size_t maxScalars = 2000000;
constexpr std::size_t maxVisits = 16384;
constexpr std::size_t maxCellsPerNode = 256;
constexpr int maxDepth = 24;
constexpr int maxUVSplineDegree = 6;
constexpr int maxSewUVSplineDegree = 12;
// A bicubic carrier contributes up to 6p along a degree-p UV trace.
// Cross-multiplication against the rational edge adds up to its degree.
constexpr int legacyPhysicalResidualDegree = 6 * maxUVSplineDegree + 3;
constexpr int maxPhysicalResidualDegree = 7 * maxSewUVSplineDegree;
struct ProofFailed {};
struct Work {
    std::size_t remaining = maxVisits;
    void visit(std::size_t cost) {
        cancellationPoint();
        if (cost > remaining) throw ProofFailed{};
        remaining -= cost;
    }
};
using surface_bounds::I;
using surface_bounds::P;
using surface_bounds::infinity;
using surface_bounds::scaled;
using surface_bounds::sum;
using surface_bounds::hull;
template<int N> using VP = std::array<P, N>;
template<int N> using Point = std::array<I, N>;

P product(const P &a, const P &b) {
    return surface_bounds::product<maxPhysicalResidualDegree, ProofFailed>(a, b);
}

// For a convex interpolation the extrema over the two input intervals
// use their corresponding endpoints. Only the parameter endpoint depends
// on the direction. Enclose the endpoint interpolation with one FMA.
I interpolate(I a, I b, I t) {
    if (!finite(a) || !finite(b) || !finite(t)) return surface_bounds::whole();
    if (t.lo < 0. || t.hi > 1.) return a * (I(1.) - t) + b * t;
    const auto at = [](double first, double last, double parameter, bool lower) {
        if (parameter > .5) {
            std::swap(first, last);
            parameter = 1. - parameter; // exact by Sterbenz's lemma
        }
        if (parameter == 0. || first == last) return first;
        const I difference = surface_bounds::pointSum(last, -first);
        const double value = std::fma(parameter, lower ? difference.lo : difference.hi, first);
        return std::nextafter(value, lower ? -infinity : infinity);
    };
    return {at(a.lo, b.lo, a.lo <= b.lo ? t.lo : t.hi, true),
            at(a.hi, b.hi, a.hi <= b.hi ? t.hi : t.lo, false)};
}
// Polar form, retaining original parameter anchors. It also encloses
// roundoff slivers outside [0,1]; no rounded Bezier conversion is trusted.
P restrictP(const P &original, I first, I last) {
    if (exact(first, 0) && exact(last, 1)) return original;
    const int degree = int(original.size()) - 1;
    P result(original.size());
    for (int pole = 0; pole <= degree; ++pole) {
        P values = original;
        for (int r = 1; r <= degree; ++r) {
            const I t = r <= degree - pole ? first : last;
            for (int j = 0; j <= degree - r; ++j)
                values[std::size_t(j)] = interpolate(values[std::size_t(j)], values[std::size_t(j + 1)], t);
        }
        result[std::size_t(pole)] = values.front();
    }
    return result;
}
I parameter(double value, double lo, double hi) {
    if (value == lo) return I(0);
    if (value == hi) return I(1);
    return surface_bounds::pointSum(value, -lo) / surface_bounds::pointSum(hi, -lo);
}
double splitParameter(Interval range, const P &weight) {
    const double width = range.hi - range.lo;
    const double middle = range.lo + .5 * width;
    if (weight.size() < 2) return middle;

    const I first = weight.front(), last = weight.back();
    const bool smallAtStart = first.hi < last.hi;
    const double small = smallAtStart ? first.hi : last.hi;
    const double large = smallAtStart ? last.lo : first.lo;
    if (!(0. < small && small < large)) return middle;

    // In a projective reparameterization of degree p the weight ratio
    // scales as r^p. Its inverse p-th root estimates the parameter length
    // over which the curve can leave the low-weight endpoint. This only
    // chooses a split. Both children still require the full interval proof.
    const double scale = std::exp2((std::log2(small) - std::log2(large)) / double(weight.size() - 1));
    const double fraction = scale / (1. + scale);
    if (!(fraction < .125)) return middle;
    const double split = smallAtStart ? std::fma(fraction, width, range.lo)
                                     : std::fma(-fraction, width, range.hi);
    return range.lo < split && split < range.hi ? split : middle;
}
bool validKnots(const std::vector<double> &knots, int degree, int count) {
    if (count <= degree || knots.size() != std::size_t(count + degree + 1)) return false;
    for (std::size_t i = 0; i < knots.size(); ++i)
        if (!std::isfinite(knots[i]) || (i && knots[i] < knots[i - 1])) return false;
    if (!(knots[std::size_t(degree)] < knots[std::size_t(count)])) return false;
    // The supported curves/carriers are position-continuous at internal knots.
    for (int i = degree + 1, multiplicity = 1; i < count; ++i) {
        multiplicity = knots[std::size_t(i)] == knots[std::size_t(i - 1)] ? multiplicity + 1 : 1;
        if (multiplicity > degree) return false;
    }
    return true;
}
template<int N> struct Source {
    int degree = 1;
    std::vector<double> knots;
    std::vector<Point<N>> poles;
    std::array<I, N> originalHull;
};
template<int N> Source<N> snapshot(const BSplineCurve<N> &curve, const Point<N> &origin) {
    Source<N> result; result.degree = curve.degree(); result.knots = curve.knots();
    for (int axis = 0; axis < N; ++axis) result.originalHull[std::size_t(axis)] = I(infinity, -infinity);
    result.poles.reserve(std::size_t(curve.poleCount()));
    for (const auto &pole : curve.poles()) {
        cancellationPoint();
        Point<N> point;
        for (int axis = 0; axis < N; ++axis) {
            const I value(pole[axis]);
            point[std::size_t(axis)] = value - origin[std::size_t(axis)];
            auto &bound = result.originalHull[std::size_t(axis)];
            bound.lo = std::min(bound.lo, pole[axis]); bound.hi = std::max(bound.hi, pole[axis]);
        }
        result.poles.push_back(point);
    }
    return result;
}
int spanAt(const std::vector<double> &knots, int degree, int count, double parameter) {
    return std::clamp(int(std::upper_bound(knots.begin(), knots.end(), parameter) - knots.begin()) - 1,
                      degree, count - 1);
}

template<int N> VP<N> onSpan(const Source<N> &source, int k, I first, I last) {
    const int p = source.degree;
    const double lo = source.knots[std::size_t(k)], hi = source.knots[std::size_t(k + 1)];
    bool bezier = true;
    for (int j = 1; j <= p; ++j)
        bezier = bezier && source.knots[std::size_t(k - p + j)] == lo && source.knots[std::size_t(k + j)] == hi;
    VP<N> values;
    for (int pole = 0; pole <= p; ++pole) {
        auto point = source.poles[std::size_t(k - p + pole)];
        if (!bezier) {
            std::vector<Point<N>> original(source.poles.begin() + k - p, source.poles.begin() + k + 1);
            for (int r = 1; r <= p; ++r) {
                const double t = r <= p - pole ? lo : hi;
                for (int j = p; j >= r; --j) {
                    const I alpha = parameter(t, source.knots[std::size_t(k - p + j)],
                                                 source.knots[std::size_t(k + j - r + 1)]);
                    for (int axis = 0; axis < N; ++axis)
                        original[std::size_t(j)][std::size_t(axis)] = interpolate(
                            original[std::size_t(j - 1)][std::size_t(axis)],
                            original[std::size_t(j)][std::size_t(axis)], alpha);
                }
            }
            point = original.back();
        }
        for (int axis = 0; axis < N; ++axis) values[std::size_t(axis)].push_back(point[std::size_t(axis)]);
    }
    for (auto &value : values) value = restrictP(value, first, last);
    return values;
}
template<int N> VP<N> onRange(const Source<N> &source, const Interval &query) {
    const int count = int(source.poles.size()), p = source.degree;
    const int k = spanAt(source.knots, p, count, query.lo);
    const double lo = source.knots[std::size_t(k)], hi = source.knots[std::size_t(k + 1)];
    if (!(lo <= query.lo && query.hi <= hi && lo < hi)) throw ProofFailed{};
    return onSpan(source, k, parameter(query.lo, lo, hi), parameter(query.hi, lo, hi));
}
// Original local Cox basis polynomial on one selected carrier knot cell.
// Q is polynomial on this t interval; all neighboring cell polynomials are
// checked, including their extensions over the remainder of the interval.
template<int MaxDegree = maxPhysicalResidualDegree>
std::vector<P> basis(const std::vector<double> &knots, int cell, const P &q, int order) {
    std::vector<P> previous(1, P{I(1)});
    for (int degree = 1; degree <= order; ++degree) {
        std::vector<P> current(std::size_t(degree + 1), P{I(0)});
        for (int r = 0; r <= degree; ++r) {
            const int i = cell - degree + r;
            const double a = knots[std::size_t(i)], b = knots[std::size_t(i + degree)];
            const double c = knots[std::size_t(i + 1)], d = knots[std::size_t(i + degree + 1)];
            if (r && a < b)
                current[std::size_t(r)] = sum(current[std::size_t(r)], surface_bounds::product<MaxDegree, ProofFailed>(
                    previous[std::size_t(r - 1)],
                    scaled(sum(q, P{I(a)}, true), I(1) / (I(b) - I(a)))));
            if (r < degree && c < d)
                current[std::size_t(r)] = sum(current[std::size_t(r)], surface_bounds::product<MaxDegree, ProofFailed>(
                    previous[std::size_t(r)],
                    scaled(sum(P{I(d)}, q, true), I(1) / (I(d) - I(c)))));
        }
        previous = std::move(current);
    }
    return previous;
}
// Homogeneous Cox polynomial: B_i,p(U/D) * D^p.
std::vector<P> homogeneousBasis(const std::vector<double> &knots, int cell,
                                const P &numerator, const P &denominator, int order) {
    std::vector<P> previous(1, P{I(1)});
    for (int degree = 1; degree <= order; ++degree) {
        std::vector<P> current(std::size_t(degree + 1), P{I(0)});
        for (int r = 0; r <= degree; ++r) {
            const int i = cell - degree + r;
            const double a = knots[std::size_t(i)], b = knots[std::size_t(i + degree)];
            const double c = knots[std::size_t(i + 1)], d = knots[std::size_t(i + degree + 1)];
            if (r && a < b)
                current[std::size_t(r)] = sum(current[std::size_t(r)], product(previous[std::size_t(r - 1)],
                    scaled(sum(numerator, scaled(denominator, I(a)), true), I(1) / (I(b) - I(a)))));
            if (r < degree && c < d)
                current[std::size_t(r)] = sum(current[std::size_t(r)], product(previous[std::size_t(r)],
                    scaled(sum(scaled(denominator, I(d)), numerator, true), I(1) / (I(d) - I(c)))));
        }
        previous = std::move(current);
    }
    return previous;
}
std::vector<int> cells(const std::vector<double> &knots, int count, I image, int degree) {
    std::vector<int> result;
    int i = int(std::lower_bound(knots.begin() + degree, knots.begin() + count + 1, image.lo) - knots.begin()) - 1;
    for (i = std::max(degree, i); i < count && knots[std::size_t(i)] <= image.hi; ++i)
        if (knots[std::size_t(i)] < knots[std::size_t(i + 1)] && knots[std::size_t(i + 1)] >= image.lo) {
            result.push_back(i);
            if (result.size() > maxCellsPerNode) break;
        }
    return result;
}
// Read placement links BEFORE any recursive knot/weight/pole accessor.
// The public constructor already canonicalizes to one native base. This
// bounded walk also fails closed if a future representation adds links.
struct CarrierSource {
    const BSplineSurface *base = nullptr;
    std::array<const Transform3 *, 32> placements{};
    std::size_t count = 0;
};
bool carrierSource(const BSplineSurface &surface, CarrierSource &source) {
    source.base = &surface;
    while (source.base->basis()) {
        cancellationPoint();
        if (source.count == source.placements.size()) return false;
        const auto &placement = source.base->placement();
        if (!isFinite(placement.translationPart())) return false;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                if (!std::isfinite(placement.matrix(i, j))) return false;
        source.placements[source.count++] = &placement;
        source.base = source.base->basis().get();
    }
    return true;
}
bool centeredCarrierPole(const CarrierSource &source, int u, int v,
                         const Point<3> &origin, Point<3> &point) {
    const auto original = source.base->pole(u, v);
    for (int axis = 0; axis < 3; ++axis) {
        if (!std::isfinite(original[axis])) return false;
        point[std::size_t(axis)] = I(original[axis]);
    }
    // Original IEEE matrices and base coefficients, NOT the rounded public
    // pole() image. No double matrix composition or similarity-scale bound.
    for (std::size_t level = source.count; level > 0; --level) {
        cancellationPoint();
        const auto &placement = *source.placements[level - 1];
        Point<3> transformed;
        for (int row = 0; row < 3; ++row) {
            I value(placement.translationPart()[row]);
            // Center the outermost affine expression before its sums. This
            // is exactly M*P+(t-origin), with outward rounding throughout.
            if (level == 1) value = value - origin[std::size_t(row)];
            for (int column = 0; column < 3; ++column)
                value = value + I(placement.matrix(row, column)) * point[std::size_t(column)];
            if (!finite(value)) return false;
            transformed[std::size_t(row)] = value;
        }
        point = transformed;
    }
    if (!source.count)
        for (int axis = 0; axis < 3; ++axis)
            point[std::size_t(axis)] = point[std::size_t(axis)] - origin[std::size_t(axis)];
    return std::all_of(point.begin(), point.end(), [](I value) { return finite(value); });
}
// The certificate reads the original poles of the visited cells only. One edge
// crosses a few cells of a carrier that can have hundreds of thousands of
// poles: centering all of them for every edge use cost more than the proof.
struct Carrier {
    const std::vector<double> &u, &v;
    int nu = 0, nv = 0, pu = 3, pv = 3;
    CarrierSource source;
    Point<3> origin;
    bool rational = false; // false preserves the polynomial fast path.
    double minimumWeight = 1;

    I weight(std::size_t index) const {
        return I(source.base->weight(int(index) / nv, int(index) % nv));
    }
    // Centered on the common origin, times its original weight if rational.
    Point<3> pole(std::size_t index) const {
        Point<3> point;
        if (!centeredCarrierPole(source, int(index) / nv, int(index) % nv, origin, point)) throw ProofFailed{};
        if (rational) {
            const I factor = weight(index);
            for (I &coordinate : point) coordinate = coordinate * factor;
        }
        return point;
    }
};
// Refine ambiguous cell selection with the original binary64 data.
bool disjointCell(const Carrier &surface, int ku, int kv, const BSplineCurve<2> &trace,
                  const Interval &range, const std::array<I, 2> &image, const VP<2> &uv,
                  const P &denominator, Work &work, std::size_t nodeCost) {
    const int degree = trace.degree(), count = trace.poleCount();
    const auto &traceKnots = trace.knots();
    const int span = spanAt(traceKnots, degree, count, range.lo);
    const int first = span - degree;
    std::array<double, maxSewUVSplineDegree + 1> weights;
    for (int i = 0; i <= degree; ++i) weights[std::size_t(i)] = trace.weight(first + i);
    for (std::size_t axis = 0; axis < image.size(); ++axis) {
        const auto &knots = axis == 0 ? surface.u : surface.v;
        const int cell = axis == 0 ? ku : kv;
        const auto beyond = [&](double knot, int side) {
            // If an interval already proves a coefficient on the other
            // side, the exact control hull cannot exclude this cell.
            for (std::size_t i = 0; i < uv[axis].size(); ++i) {
                const I w = denominator.empty() ? I(1.) : denominator[i];
                const I coefficient = uv[axis][i] - I(knot) * w;
                if (side < 0 ? coefficient.lo >= 0. : coefficient.hi <= 0.) return false;
            }
            work.visit(nodeCost * std::size_t(degree + 1));
            return detail::exactRationalSplineRangeSide(trace.poles().data() + first, weights.data(),
                std::size_t(degree + 1), traceKnots.data() + first + 1, range, axis, knot) == side;
        };
        const double lo = knots[std::size_t(cell)], hi = knots[std::size_t(cell + 1)];
        if (image[axis].lo <= lo && beyond(lo, -1)) return true;
        if (image[axis].hi >= hi && beyond(hi, 1)) return true;
    }
    return false;
}
double normUpperFromMaxCoordinate(double largest) {
    // Bound the Euclidean norm without squaring small values into underflow.
    if (largest == 0.) return 0.;
    return std::nextafter(largest * std::nextafter(std::sqrt(3.), infinity), infinity);
}
// Use partition of unity on each axis (D^degree in homogeneous UV).
// The cell basis multiplies only first and mixed differences of the
// control net. Apply the same expansion to the carrier weights.
std::pair<VP<3>, P> composeCarrier(const Carrier &surface, int ku, int kv,
                                   std::vector<P> u, std::vector<P> v, const P &uvDenominator) {
    const bool rationalCarrier = surface.rational;
    const auto basisSum = [&](int degree) {
        P result{I(1.)};
        if (!uvDenominator.empty())
            for (int i = 0; i < degree; ++i) result = product(result, uvDenominator);
        return result;
    };
    u.front() = basisSum(surface.pu);
    v.front() = basisSum(surface.pv);
    const auto index = [&](int i, int j) {
        return std::size_t((ku - surface.pu + i) * surface.nv + kv - surface.pv + j);
    };
    const auto coefficient = [&](int i, int j, const auto &values) {
        I value = values(i, j);
        if (i) value = value - values(0, j);
        if (j) {
            I reference = values(i, 0);
            if (i) reference = reference - values(0, 0);
            value = value - reference;
        }
        return value;
    };
    std::array<Point<3>, 16> poles;
    if ((surface.pu + 1) * (surface.pv + 1) > int(poles.size())) throw ProofFailed{};
    const auto local = [&](int i, int j) { return std::size_t(i * (surface.pv + 1) + j); };
    for (int i = 0; i <= surface.pu; ++i)
        for (int j = 0; j <= surface.pv; ++j)
            poles[local(i, j)] = surface.pole(index(i, j));
    VP<3> composed{P{I(0)}, P{I(0)}, P{I(0)}};
    P denominator{I(0)};
    const auto accumulate = [](P &to, const P &factor, I multiplier) {
        if (to.size() == factor.size()) {
            for (std::size_t k = 0; k < to.size(); ++k) to[k] = to[k] + factor[k] * multiplier;
        } else {
            to = sum(std::move(to), scaled(factor, multiplier));
        }
    };
    for (int i = 0; i <= surface.pu; ++i)
        for (int j = 0; j <= surface.pv; ++j) {
            const P factor = product(u[std::size_t(i)], v[std::size_t(j)]);
            if (rationalCarrier) {
                const I weight = coefficient(i, j, [&](int a, int b) { return surface.weight(index(a, b)); });
                accumulate(denominator, factor, weight);
            } else if (i == 0 && j == 0) {
                denominator = factor;
            }
            for (std::size_t axis = 0; axis < composed.size(); ++axis) {
                const I pole = coefficient(i, j, [&](int a, int b) { return poles[local(a, b)][axis]; });
                accumulate(composed[axis], factor, pole);
            }
        }
    return {std::move(composed), std::move(denominator)};
}
double residual(const Carrier &surface, int ku, int kv, const VP<2> &uv, const VP<3> &edge,
                const P *edgeDenominator, double edgeLower, double budget) {
    const auto [composed, denominator] = composeCarrier(surface, ku, kv,
        basis(surface.u, ku, uv[0], surface.pu), basis(surface.v, kv, uv[1], surface.pv), {});
    const bool rational = surface.rational;
    double lower = 1;
    if (rational) {
        const I bounds = hull(denominator);
        if (!finite(bounds)) return infinity;
        // Only the subset where this cell is ACTIVE is relevant. Q has
        // already been proved inside the natural domain, where the original
        // B-spline basis is nonnegative and sums to one. Hence W>=min(w).
        // The cell polynomial may be negative outside that subset; its full
        // interval hull is a second enclosure, not the positivity argument.
        lower = std::max(surface.minimumWeight, bounds.lo);
        if (!(lower > 0) || !std::isfinite(lower)) return infinity;
    }
    VP<3> differences;
    double largest = 0.;
    for (std::size_t axis = 0; axis < differences.size(); ++axis) {
        const P projected = rational ? product(edge[axis], denominator) : edge[axis];
        differences[axis] = edgeDenominator
            ? sum(product(composed[axis], *edgeDenominator), projected, true)
            : sum(composed[axis], projected, true);
        const I value = hull(differences[axis]);
        if (!finite(value)) return infinity;
        largest = std::max({largest, std::fabs(value.lo), std::fabs(value.hi)});
    }
    // Divide out the two weight bounds separately with outward rounding.
    const double numerator = normUpperFromMaxCoordinate(largest);
    const double upper = ((I(numerator) / I(lower)) / I(edgeLower)).hi;
    if (upper <= budget || (!rational && !edgeDenominator)) return upper;

    // Correlate numerator and denominator coefficients before subdividing.
    // For a polynomial carrier, elevate the edge weight to the common
    // Bernstein degree by multiplying by the unit polynomial.
    const P commonDenominator = edgeDenominator
        ? product(rational ? denominator : P(composed.front().size(), I(1.)), *edgeDenominator)
        : denominator;
    double correlatedLargest = 0.;
    for (const auto &difference : differences) {
        const I ratio = surface_bounds::coefficientRatioHull(difference, commonDenominator);
        correlatedLargest = std::max({correlatedLargest, std::fabs(ratio.lo), std::fabs(ratio.hi)});
    }
    return std::min(upper, normUpperFromMaxCoordinate(correlatedLargest));
}
I affineCellParameters(const Carrier &surface, int ku, int kv, const VP<2> &uv) {
    const auto difference = [](I a, I b) {
        if (a.lo == a.hi && b.lo == b.hi) return surface_bounds::pointSum(a.lo, -b.lo);
        return a - b;
    };
    I active(0., 1.);
    for (std::size_t axis = 0; axis < uv.size(); ++axis) {
        const auto &knots = axis == 0 ? surface.u : surface.v;
        const int cell = axis == 0 ? ku : kv;
        const I first = uv[axis].front(), last = uv[axis].back();
        const I slope = difference(last, first);
        const I lo(knots[std::size_t(cell)]), hi(knots[std::size_t(cell + 1)]);
        I enter, leave;
        if (slope.lo > 0.) {
            enter = difference(lo, first) / slope;
            leave = difference(hi, first) / slope;
        } else if (slope.hi < 0.) {
            const I speed(-slope.hi, -slope.lo);
            enter = difference(first, hi) / speed;
            leave = difference(first, lo) / speed;
        } else {
            continue;
        }
        active.lo = std::max(active.lo, enter.lo);
        active.hi = std::min(active.hi, leave.hi);
    }
    return active;
}

I nonnegativeParameterHull(const P &polynomial) {
    if (!finite(hull(polynomial))) return {0., 1.};
    if (polynomial.front().hi >= 0. && polynomial.back().hi >= 0.) return {0., 1.};

    // Bernstein weights express (t, upper(t)) as a convex combination
    // of (i/degree, p[i].hi). The true polynomial is <= upper(t).
    // Project the hull above zero using vertices and crossings at y=0.
    I range(1., 0.);
    const auto include = [&](I position) {
        range.lo = std::min(range.lo, std::max(0., position.lo));
        range.hi = std::max(range.hi, std::min(1., position.hi));
    };
    const auto position = [&](std::size_t index) {
        return parameter(double(index), 0., double(polynomial.size() - 1));
    };
    for (std::size_t i = 0; i < polynomial.size(); ++i) {
        const double positive = polynomial[i].hi;
        if (positive < 0.) continue;
        const I x = position(i);
        include(x);
        if (positive == 0.) continue;
        for (std::size_t j = 0; j < polynomial.size(); ++j) {
            const double negative = polynomial[j].hi;
            if (negative >= 0.) continue;
            include((I(-negative) * x + I(positive) * position(j)) / (I(positive) - I(negative)));
        }
    }
    return range;
}

I clipCellParameters(const Carrier &surface, int ku, int kv, const VP<2> &uv, const P &denominator,
                     Work &work, std::size_t nodeCost) {
    I active(0., 1.);
    // A bounded number of contractions per cell leaves the outer
    // subdivision available for disconnected preimages and weak bounds.
    constexpr int maxContractions = 8;
    for (int pass = 0; pass < maxContractions; ++pass) {
        work.visit(nodeCost);
        const I first(active.lo), last(active.hi);
        const P weight = denominator.empty() ? P{} : restrictP(denominator, first, last);
        I local(0., 1.);
        for (std::size_t axis = 0; axis < uv.size(); ++axis) {
            const auto &knots = axis == 0 ? surface.u : surface.v;
            const int cell = axis == 0 ? ku : kv;
            const I lo(knots[std::size_t(cell)]), hi(knots[std::size_t(cell + 1)]);
            const P coordinate = restrictP(uv[axis], first, last);
            // The UV denominator is positive on the entire node, so
            // these inequalities enclose the same closed cell preimage.
            P aboveLower(coordinate.size()), belowUpper(coordinate.size());
            for (std::size_t k = 0; k < coordinate.size(); ++k) {
                const I w = weight.empty() ? I(1.) : weight[k];
                aboveLower[k] = coordinate[k] - lo * w;
                belowUpper[k] = hi * w - coordinate[k];
            }
            const I enter = nonnegativeParameterHull(aboveLower);
            const I leave = nonnegativeParameterHull(belowUpper);
            local.lo = std::max({local.lo, enter.lo, leave.lo});
            local.hi = std::min({local.hi, enter.hi, leave.hi});
            if (local.lo > local.hi) return local;
        }
        const I mapped = first + local * (last - first);
        const I tighter(std::max(active.lo, mapped.lo), std::min(active.hi, mapped.hi));
        if (tighter.lo == active.lo && tighter.hi == active.hi) break;
        active = tighter;
        if (active.lo >= active.hi) break;
    }
    return active;
}
// Both tensor axes share D. The common denominator is D^(pu+pv)
// for a polynomial carrier and the composed homogeneous weight otherwise.
double rationalUVResidual(const Carrier &surface, int ku, int kv,
                          const VP<2> &uvNumerator, const P &uvDenominator, double uvLower,
                          const VP<3> &edge, const P *edgeDenominator, double edgeLower) {
    const auto [composed, denominator] = composeCarrier(surface, ku, kv,
        homogeneousBasis(surface.u, ku, uvNumerator[0], uvDenominator, surface.pu),
        homogeneousBasis(surface.v, kv, uvNumerator[1], uvDenominator, surface.pv),
        uvDenominator);
    const bool rational = surface.rational;
    const int power = surface.pu + surface.pv;
    const I denominatorHull = hull(denominator);
    if (!finite(denominatorHull)) return infinity;
    const P commonDenominator = edgeDenominator ? product(denominator, *edgeDenominator) : denominator;
    double largest = 0, correlatedLargest = 0;
    for (int axis = 0; axis < 3; ++axis) {
        const P projected = product(edge[std::size_t(axis)], denominator);
        const P difference = edgeDenominator
            ? sum(product(composed[std::size_t(axis)], *edgeDenominator), projected, true)
            : sum(composed[std::size_t(axis)], projected, true);
        const I value = hull(difference);
        if (!finite(value)) return infinity;
        largest = std::max({largest, std::fabs(value.lo), std::fabs(value.hi)});
        const I ratio = surface_bounds::coefficientRatioHull(difference, commonDenominator);
        correlatedLargest = std::max({correlatedLargest, std::fabs(ratio.lo), std::fabs(ratio.hi)});
    }
    if (largest == 0) return 0;
    const double correlatedUpper = normUpperFromMaxCoordinate(correlatedLargest);
    const double numerator = normUpperFromMaxCoordinate(largest);
    // On the ACTIVE portion of this cell, W_Sbar >= effectiveMinSW * D^power.
    // A constant carrier weight was normalized away by the original snapshot:
    // its effective minimum is ONE, not that discarded common weight.
    I upper = I(numerator) / I(rational ? surface.minimumWeight : 1);
    for (int degree = 0; degree < power; ++degree) upper = upper / I(uvLower);
    if (edgeDenominator) upper = upper / I(edgeLower);
    // The full cell polynomial hull supplies a second independent bound.
    // The correlated bound requires positive Bernstein coefficients over
    // the entire node. Keep the active-cell bound when extrapolation
    // outside the active part prevents that proof.
    if (denominatorHull.lo > 0) {
        I alternative = I(numerator) / I(denominatorHull.lo);
        if (edgeDenominator) alternative = alternative / I(edgeLower);
        return std::min({upper.hi, alternative.hi, correlatedUpper});
    }
    return std::min(upper.hi, correlatedUpper);
}
// On the active knot cell, polynomial basis functions are nonnegative
// and sum to one. Positive weights preserve that convex hull in Cartesian
// space. A small control net can therefore certify the residual without
// evaluating either basis on the clipped parameter interval.
double carrierPoleResidual(const Carrier &surface, int ku, int kv, const VP<3> &edge,
                           const P *edgeDenominator, double edgeLower, Work &work) {
    work.visit(1);
    Point<3> carrierHull{I(infinity, -infinity), I(infinity, -infinity), I(infinity, -infinity)};
    const bool rational = surface.rational;
    for (int i = ku - surface.pu; i <= ku; ++i)
        for (int j = kv - surface.pv; j <= kv; ++j) {
            const auto index = std::size_t(i * surface.nv + j);
            const auto point = surface.pole(index);
            for (std::size_t axis = 0; axis < point.size(); ++axis) {
                const I value = rational ? point[axis] / surface.weight(index) : point[axis];
                auto &bounds = carrierHull[axis];
                bounds.lo = std::min(bounds.lo, value.lo);
                bounds.hi = std::max(bounds.hi, value.hi);
            }
        }

    const I edgeWeights(edgeLower, edgeDenominator ? hull(*edgeDenominator).hi : 1.);
    double largest = 0.;
    for (std::size_t axis = 0; axis < carrierHull.size(); ++axis) {
        I coordinate = hull(edge[axis]) / edgeWeights;
        if (edgeDenominator) {
            const I correlated = surface_bounds::coefficientRatioHull(edge[axis], *edgeDenominator);
            coordinate.lo = std::max(coordinate.lo, correlated.lo);
            coordinate.hi = std::min(coordinate.hi, correlated.hi);
        }
        const I difference = carrierHull[axis] - coordinate;
        largest = std::max({largest, std::fabs(difference.lo), std::fabs(difference.hi)});
    }
    return normUpperFromMaxCoordinate(largest);
}
// On the active cell the carrier is a convex combination of its
// rational rows evaluated at the other parameter. Each row's coefficient
// before normalization is its positive weight polynomial times its
// narrow-axis basis. Enclose every row's distance to the same edge
// before combining them, so the narrow-axis basis need not be evaluated.
double carrierRowResidual(const Carrier &surface, int ku, int kv, const VP<2> &uv,
                          const P &uvDenominator, double uvLower,
                          const VP<3> &edge, const P *edgeDenominator, double edgeLower,
                          Work &work, std::size_t cellCost, double budget) {
    const auto relativeWidth = [](const std::vector<double> &knots, int cell, int degree, int count) {
        return (knots[std::size_t(cell + 1)] - knots[std::size_t(cell)]) /
               (knots[std::size_t(count)] - knots[std::size_t(degree)]);
    };
    const bool fixedU = relativeWidth(surface.u, ku, surface.pu, surface.nu)
                       <= relativeWidth(surface.v, kv, surface.pv, surface.nv);
    const auto &knots = fixedU ? surface.v : surface.u;
    const int cell = fixedU ? kv : ku;
    const int degree = fixedU ? surface.pv : surface.pu;
    const auto &coordinate = uv[fixedU ? 1 : 0];
    const auto rowBasis = uvDenominator.empty() ? basis(knots, cell, coordinate, degree)
        : homogeneousBasis(knots, cell, coordinate, uvDenominator, degree);
    const int rowCount = (fixedU ? surface.pu : surface.pv) + 1;
    const int firstPole = (ku - surface.pu) * surface.nv + kv - surface.pv;
    const int rowStride = fixedU ? surface.nv : 1;
    const int columnStride = fixedU ? 1 : surface.nv;
    I minimumDenominatorFactor(edgeLower);
    for (int i = 0; i < degree; ++i) minimumDenominatorFactor = minimumDenominatorFactor * I(uvLower);
    double bound = 0.;
    for (int row = 0; row < rowCount; ++row) {
        work.visit(cellCost);
        VP<3> numerator{P{I(0)}, P{I(0)}, P{I(0)}};
        P denominator{I(0)};
        double minimumWeight = infinity;
        for (int col = 0; col <= degree; ++col) {
            const auto index = std::size_t(firstPole + row * rowStride + col * columnStride);
            const auto &factor = rowBasis[std::size_t(col)];
            const I weight = surface.weight(index);
            const auto pole = surface.pole(index);
            minimumWeight = std::min(minimumWeight, weight.lo);
            denominator = sum(denominator, scaled(factor, weight));
            for (std::size_t axis = 0; axis < numerator.size(); ++axis)
                numerator[axis] = sum(numerator[axis], scaled(factor, pole[axis]));
        }
        const I lower = I(minimumWeight) * minimumDenominatorFactor;
        const P commonDenominator = edgeDenominator ? product(denominator, *edgeDenominator) : denominator;
        double largest = 0.;
        for (std::size_t axis = 0; axis < numerator.size(); ++axis) {
            const P projected = product(denominator, edge[axis]);
            const P difference = sum(edgeDenominator ? product(numerator[axis], *edgeDenominator) : numerator[axis],
                                     projected, true);
            const I ratio = hull(difference) / lower;
            const I correlated = surface_bounds::coefficientRatioHull(difference, commonDenominator);
            const double absoluteBound = std::max(std::fabs(ratio.lo), std::fabs(ratio.hi));
            const double correlatedBound = std::max(std::fabs(correlated.lo), std::fabs(correlated.hi));
            largest = std::max(largest, std::min(absoluteBound, correlatedBound));
        }
        bound = std::max(bound, normUpperFromMaxCoordinate(largest));
        if (!(bound <= budget)) return infinity;
    }
    return bound;
}
double clippedCellResidual(const Carrier &surface, int ku, int kv,
                           const VP<2> &uv, const P &uvDenominator, double uvLower,
                           const VP<3> &edge, const P *edgeDenominator, double edgeLower,
                           Work &work, std::size_t nodeCost, std::size_t cellCost, double budget) {
    const bool affine = uvDenominator.empty() && uv[0].size() == 2 && uv[1].size() == 2;
    const I active = affine ? affineCellParameters(surface, ku, kv, uv)
                            : clipCellParameters(surface, ku, kv, uv, uvDenominator, work, nodeCost);
    // Skip only a proved empty preimage, retaining one-point contacts.
    if (active.lo > active.hi) return 0.;
    if (active.lo == 0. && active.hi == 1.)
        return carrierPoleResidual(surface, ku, kv, edge, edgeDenominator, edgeLower, work);

    const I first(active.lo), last(active.hi);
    VP<2> localUV;
    for (std::size_t axis = 0; axis < uv.size(); ++axis) {
        if (affine) {
            const auto at = [&](double t) {
                // Preserve an exact complement on a reversed trace.
                return uv[axis].front() * surface_bounds::pointSum(1., -t) + uv[axis].back() * I(t);
            };
            localUV[axis] = {at(active.lo), at(active.hi)};
        } else {
            localUV[axis] = restrictP(uv[axis], first, last);
        }
    }
    VP<3> localEdge;
    for (std::size_t axis = 0; axis < edge.size(); ++axis)
        localEdge[axis] = restrictP(edge[axis], first, last);
    const P localWeight = edgeDenominator ? restrictP(*edgeDenominator, first, last) : P{};
    const P *weight = edgeDenominator ? &localWeight : nullptr;
    const P localDenominator = uvDenominator.empty() ? P{} : restrictP(uvDenominator, first, last);
    const double bound = localDenominator.empty()
        ? residual(surface, ku, kv, localUV, localEdge, weight, edgeLower, budget)
        : rationalUVResidual(surface, ku, kv, localUV, localDenominator, uvLower, localEdge, weight, edgeLower);
    if (bound <= budget) return bound;
    const double poleBound = carrierPoleResidual(surface, ku, kv, localEdge, weight, edgeLower, work);
    if (poleBound <= budget || !surface.rational) return poleBound;
    return carrierRowResidual(surface, ku, kv, localUV, localDenominator, uvLower, localEdge, weight,
                              edgeLower, work, cellCost, budget);
}
template<int N> bool finitePoles(const BSplineCurve<N> &curve) {
    for (const auto &pole : curve.poles()) {
        cancellationPoint();
        for (int axis = 0; axis < N; ++axis) if (!std::isfinite(pole[axis])) return false;
    }
    return true;
}
template<class Weight> int weights(int count, Weight weight) {
    bool equal = true;
    const double first = weight(0);
    for (int i = 0; i < count; ++i) {
        cancellationPoint();
        const double value = weight(i);
        if (!(value > 0) || !std::isfinite(value)) return -1;
        equal = equal && value == first;
    }
    return equal ? 1 : 0;
}
// Candidate construction, before the ONE continuous acceptance check.
// Source E/S, the edge parameter and the caller's fixed budget are unchanged.
// Unsupported families retain their exact original pcurve pointer.
// Inspect only LOCAL wrapper metadata, before recursive virtual methods.
// Native-family recognition follows the walk: a valid periodic unsupported
// base must not be rejected by a nonperiodic native-domain assumption.
template<int N> struct CurveSource {
    const Curve<N> *base = nullptr;
    std::array<const Transform3 *, 32> placements{};
    std::size_t count = 0, links = 0;
};
template<int N> bool curveSource(const Curve<N> *curve, const Interval &range, CurveSource<N> &source) {
    source.base = curve;
    while (source.base) {
        cancellationPoint();
        if (const auto *trim = dynamic_cast<const TrimmedCurve<N> *>(source.base)) {
            if (source.links == 32) return false;
            ++source.links;
            const Interval domain = trim->domain(); // Stored endpoints, no recursive accessor.
            if (!domain.isFinite() || !(domain.lo < domain.hi) || !std::isfinite(domain.length())
                || range.lo < domain.lo || range.hi > domain.hi) return false;
            source.base = trim->basis().get();
            continue;
        }
        if constexpr (N == 3) {
            if (const auto *image = dynamic_cast<const TransformedCurve *>(source.base)) {
                if (source.links == 32) return false;
                ++source.links;
                const auto &placement = image->transform();
                if (!isFinite(placement.translationPart())) return false;
                for (int row = 0; row < 3; ++row)
                    for (int column = 0; column < 3; ++column)
                        if (!std::isfinite(placement.matrix(row, column))) return false;
                source.placements[source.count++] = &placement;
                source.base = image->basis().get();
                continue;
            }
        }
        return true;
    }
    return false;
}
// Center the OUTERMOST affine expression before its sums. The rounded anchor
// is only a common origin, never a replacement for original E coefficients.
bool centeredEdgePoint(const CurveSource<3> &source, const Point<3> &origin, Point<3> &point) {
    for (std::size_t level = source.count; level > 0; --level) {
        cancellationPoint();
        const auto &placement = *source.placements[level - 1];
        Point<3> transformed;
        for (int row = 0; row < 3; ++row) {
            I value(placement.translationPart()[row]);
            if (level == 1) value = value - origin[std::size_t(row)];
            for (int column = 0; column < 3; ++column)
                value = value + I(placement.matrix(row, column)) * point[std::size_t(column)];
            if (!finite(value)) return false;
            transformed[std::size_t(row)] = value;
        }
        point = transformed;
    }
    return true;
}
}

bool splineOverlapBound(const BSplineCurve<2> &a, double a0, double a1,
                        const BSplineCurve<2> &b, double b0, double b1,
                        double tolerance, double extentTolerance,
                        const SplineOverlapMap &map) {
    using surface_bounds::pointSum;
    const auto *polynomial = std::get_if<PolynomialSplineOverlapMap>(&map);
    const int degreeLimit = splineOverlapMapDegreeLimit(a.degree(), b.degree());
    if (degreeLimit == 0) return false;
    P polynomialControls;
    double projectiveScale = 1.;
    if (polynomial) {
        const auto &controls = polynomial->bernstein;
        if (controls.size() < 3 || controls.size() > std::size_t(degreeLimit + 1) ||
            controls.front() != 0. || controls.back() != 1. ||
            !std::is_sorted(controls.begin(), controls.end())) return false;
        for (double control : controls) {
            if (!std::isfinite(control)) return false;
            polynomialControls.push_back(I(control));
        }
    } else {
        projectiveScale = std::get<ProjectiveSplineOverlapMap>(map).scale;
        if (!(projectiveScale > 0.) || !std::isfinite(projectiveScale)) return false;
    }
    const int mapDegree = polynomial ? int(polynomialControls.size()) - 1 : 1;
    const int composedDegree = mapDegree * b.degree();
    if (!(a0 < a1) || !(tolerance > 0.) || !std::isfinite(tolerance) ||
        !(extentTolerance >= 0.) || !std::isfinite(extentTolerance)) return false;
    const bool projective = projectiveScale != 1.;
    const I scale(projectiveScale);
    // q(x) = r*x/(1-x+r*x) maps the normalized parameter of A to B.
    const auto denominatorAt = [scale](I x) { return interpolate(I(1.), scale, x); };
    const auto toB = [&](I x) {
        return exact(x, 0.) || exact(x, 1.) ? x : scale * x / denominatorAt(x);
    };
    const auto fromB = [scale](I q) {
        return exact(q, 0.) || exact(q, 1.) ? q : q / interpolate(scale, I(1.), q);
    };
    struct Span {
        int index;
        I first, last;
    };
    const auto prepare = [&](const BSplineCurve<2> &curve, double first, double last,
                             const Point<2> &origin, Source<3> &source, std::vector<Span> &spans,
                             bool reparameterize) {
        const int degree = curve.degree(), count = curve.poleCount();
        const auto &knots = curve.knots();
        if (count > int(maxVisits) ||
            !validKnots(knots, degree, count) || !std::isfinite(first) || !std::isfinite(last) ||
            !(std::min(first, last) >= knots[degree] && std::max(first, last) <= knots[count]) ||
            first == last) return false;
        source.degree = degree;
        source.knots = knots;
        for (int i = 0; i < count; ++i) {
            cancellationPoint();
            const I weight(curve.weight(i));
            if (!finite(weight) || !(weight.lo > 0.)) return false;
            source.poles.push_back({(I(curve.poles()[i].x()) - origin[0]) * weight,
                                    (I(curve.poles()[i].y()) - origin[1]) * weight, weight});
        }
        const double low = std::min(first, last), high = std::max(first, last);
        const auto fraction = [&](double value) {
            const I forward = parameter(value, low, high);
            const I directed = first < last ? forward : I(1.) - forward;
            return reparameterize ? fromB(directed) : directed;
        };
        for (int k = spanAt(knots, degree, count, low); k < count && knots[k] < high; ++k) {
            if (!(knots[k] < knots[k + 1])) continue;
            const I x = fraction(std::max(knots[k], low)), y = fraction(std::min(knots[k + 1], high));
            if (!finite(x) || !finite(y)) return false;
            spans.push_back(first < last ? Span{k, x, y} : Span{k, y, x});
        }
        return !spans.empty();
    };
    Source<3> sourceA, sourceB;
    std::vector<Span> spansA, spansB;
    const Point<2> origin{I(a.poles().front().x()), I(a.poles().front().y())};
    if (!prepare(a, a0, a1, origin, sourceA, spansA, false) ||
        !prepare(b, b0, b1, origin, sourceB, spansB, projective)) return false;

    const auto coefficients = [](const Source<3> &source, int k, double first, double last, I x, I y) {
        const double lo = source.knots[k], hi = source.knots[k + 1];
        const I length = pointSum(hi, -lo);
        const I delta = pointSum(last, -first);
        const I base = pointSum(first, -lo);
        return onSpan(source, k, (base + x * delta) / length, (base + y * delta) / length);
    };
    const auto cost = [](std::size_t degree) { return degree * degree * degree; };
    const std::size_t extentCost = cost(a.degree());
    const bool piecewisePolynomial = polynomial && spansB.size() > 1;
    std::size_t compositionCost = (polynomial ? 2 * mapDegree + 1 : 1) * cost(b.degree());
    const bool wideResidual = a.degree() + composedDegree > 2 * maxSplineOverlapCurveDegree;
    if (composedDegree > legacyPhysicalResidualDegree || wideResidual) {
        const auto elevationCost = [](std::size_t n) { return n * (n - 1) / 2; };
        const std::size_t mapSize = mapDegree + 1;
        const std::size_t imageSize = composedDegree + 1;
        compositionCost += cost(mapDegree);
        for (int degree = 1; degree <= b.degree(); ++degree) {
            const std::size_t previousSize = (degree - 1) * mapDegree + 1;
            compositionCost += 2 * degree * previousSize * mapSize;
            if (wideResidual) {
                // Account for the coefficient sums and degree elevations as well as the products.
                const std::size_t size = degree * mapDegree + 1;
                compositionCost += 2 * degree * (elevationCost(mapSize) + elevationCost(size) + 2 * mapSize + size);
            }
        }
        if (wideResidual)
            compositionCost += 2 * mapSize + 3 * (elevationCost(imageSize) + 2 * (b.degree() + 1) * imageSize);
    }
    const std::size_t homogeneousCost = 5 * (a.degree() + 1) * (composedDegree + 1);
    const std::size_t differenceCost = 2 * (std::max(a.degree(), composedDegree) + 1) *
                                       (2 + std::abs(a.degree() - composedDegree));
    // Partition of unity gives both polynomial curves a unit denominator.
    // Keep the homogeneous calculation if degree elevation costs more.
    const bool polynomialResidual = !projective && !a.isRational() && !b.isRational() &&
                                    differenceCost <= homogeneousCost;
    const std::size_t residualCost = polynomialResidual ? differenceCost : homogeneousCost;
    const std::size_t cellCost = extentCost + compositionCost + residualCost;
    std::size_t remaining = maxScalars;
    if (b0 > b1) std::reverse(spansB.begin(), spansB.end());
    if (piecewisePolynomial) {
        constexpr int iterations = 48;
        const std::size_t sampleCost = mapDegree * (mapDegree + 1) / 2;
        const auto imageAt = [&](double x) {
            P work = polynomialControls;
            for (int count = mapDegree; count > 0; --count)
                for (int i = 0; i < count; ++i)
                    work[i] = interpolate(work[i], work[i + 1], I(x));
            return work.front();
        };
        struct Sample {
            double parameter = -1.;
            I image;
        };
        std::array<std::array<Sample, 2>, iterations> previousSamples{};
        // Adjacent cuts share dyadic search prefixes. At each depth retain
        // the evaluations for the previous cut's lower and upper searches.
        // Monotonicity still determines each certified outer endpoint.
        constexpr double grid = 0x1p48;
        const auto midpoint = [](I bracket) {
            return std::floor((bracket.lo + bracket.hi) * (.5 * grid)) / grid;
        };
        bool tryPairedCuts = spansA.size() == spansB.size();
        for (std::size_t i = 1; i < spansB.size(); ++i) {
            cancellationPoint();
            const I knot = spansB[i].first;
            I lower(0., 1.), upper(0., 1.);
            if (tryPairedCuts && remaining >= 2 * sampleCost) {
                // Corresponding source knots can suggest a smaller search.
                // Accept the bracket only after enclosing its forward image
                // on both sides of the target knot.
                constexpr double radius = 256.;
                const I hint = spansA[i].first;
                const double first = std::max(0., std::floor(hint.lo * grid) - radius) / grid;
                const double last = std::min(grid, std::ceil(hint.hi * grid) + radius) / grid;
                remaining -= 2 * sampleCost;
                const I mappedFirst = imageAt(first), mappedLast = imageAt(last);
                if (mappedFirst.hi < knot.lo && knot.hi < mappedLast.lo)
                    lower = upper = I(first, last);
                else
                    tryPairedCuts = false;
            }
            for (int j = 0; j < iterations && (lower.hi - lower.lo > 1. / grid ||
                                               upper.hi - upper.lo > 1. / grid); ++j) {
                cancellationPoint();
                const double left = midpoint(lower), right = midpoint(upper);
                auto &samples = previousSamples[j];
                const auto find = [&](double parameter) -> const Sample * {
                    for (const Sample &sample : samples)
                        if (sample.parameter == parameter) return &sample;
                    return nullptr;
                };
                const Sample *leftSample = find(left);
                const Sample *rightSample = left == right ? leftSample : find(right);
                const std::size_t stepCost =
                    (std::size_t(!leftSample) + std::size_t(left != right && !rightSample)) * sampleCost;
                if (remaining < stepCost) return false;
                remaining -= stepCost;
                const I qLeft = leftSample ? leftSample->image : imageAt(left);
                const I qRight = left == right ? qLeft : rightSample ? rightSample->image : imageAt(right);
                samples = {Sample{left, qLeft}, Sample{right, qRight}};
                if (qLeft.hi < knot.lo) lower.lo = left;
                else lower.hi = left;
                if (qRight.lo <= knot.hi) upper.lo = right;
                else upper.hi = right;
            }
            spansB[i - 1].last = spansB[i].first = I(lower.lo, upper.hi);
        }
    }
    // Exact cuts are ordered even when rounding makes the ends of their
    // enclosures unordered. Intersect with certified bounds from neighbors.
    const auto orderCuts = [](std::vector<Span> &spans) {
        for (std::size_t i = 1; i < spans.size(); ++i) {
            const double lo = std::max(spans[i].first.lo, spans[i - 1].first.lo);
            spans[i].first.lo = spans[i - 1].last.lo = lo;
        }
        for (std::size_t i = spans.size() - 1; i > 0; --i) {
            const double hi = std::min(spans[i - 1].last.hi, spans[i].last.hi);
            spans[i - 1].last.hi = spans[i].first.hi = hi;
        }
    };
    orderCuts(spansA);
    orderCuts(spansB);
    const auto first = coefficients(sourceA, spansA.front().index, a0, a1, I(0.), I(0.));
    const auto separated = [&](int index, I parameter) {
        const auto point = coefficients(sourceA, index, a0, a1, parameter, parameter);
        for (int axis = 0; axis < 2; ++axis) {
            const I difference = first[axis].front() / first[2].front() - point[axis].front() / point[2].front();
            if (finite(difference) && (difference.lo > extentTolerance || difference.hi < -extentTolerance))
                return true;
        }
        return false;
    };
    bool distinct = separated(spansA.back().index, I(1.));
    // Su un contorno chiuso i tre punti a 1/4, 1/2 e 3/4 possono
    // coincidere con la giuntura. Su una campata di grado p, p+1 punti
    // distinti non possono essere tutte radici di una coordinata omogenea
    // meno la coordinata della giuntura per il peso, salvo identita'.
    // Le sonde cercano un testimone; solo separated certifica l'estensione.
    const int interiorCount = std::max(3, a.degree() + 1);
    for (const Span &span : spansA) {
        if (distinct) break;
        for (int denominator = 2; !distinct && denominator / 2 <= interiorCount; denominator *= 2) {
            for (int numerator = 1; numerator < denominator; numerator += 2) {
                cancellationPoint();
                if (remaining < extentCost) return false;
                remaining -= extentCost;
                if (separated(span.index,
                              interpolate(span.first, span.last, I(double(numerator) / denominator)))) {
                    distinct = true;
                    break;
                }
            }
        }
    }
    if (!distinct) return false;

    VP<3> targetControls;
    std::vector<double> unitKnots;
    if (polynomial) {
        if (!piecewisePolynomial)
            targetControls = coefficients(sourceB, spansB.front().index, b0, b1, I(0.), I(1.));
        unitKnots.resize(2 * std::size_t(b.degree() + 1), 1.);
        std::fill_n(unitKnots.begin(), b.degree() + 1, 0.);
    }
    struct TargetSpanControls {
        int index = -1;
        VP<3> controls;
    };
    std::array<TargetSpanControls, 3> cachedTargetSpans;
    const auto polynomialImage = [&](int index, I lo, I hi, TargetSpanControls &cached) {
        P q = restrictP(polynomialControls, lo, hi);
        if (piecewisePolynomial) {
            const double first = std::max(std::min(b0, b1), sourceB.knots[index]);
            const double last = std::min(std::max(b0, b1), sourceB.knots[index + 1]);
            if (cached.index != index) {
                cached.controls = coefficients(sourceB, index, first, last, I(0.), I(1.));
                cached.index = index;
            }
            const I base = pointSum(b0, -first), delta = pointSum(b1, -b0);
            const I length = pointSum(last, -first);
            for (I &value : q) value = (base + value * delta) / length;
        }
        // Evaluate the selected span polynomial, including its extension
        // through the enclosure of an uncertain knot preimage.
        const auto &controls = piecewisePolynomial ? cached.controls : targetControls;
        const auto values = basis<maxSplineOverlapResidualDegree>(unitKnots, b.degree(), q, b.degree());
        VP<3> image;
        for (std::size_t axis = 0; axis < image.size(); ++axis) {
            image[axis] = {I(0.)};
            for (std::size_t i = 0; i < values.size(); ++i)
                image[axis] = sum(image[axis], scaled(values[i], controls[axis][i]));
        }
        return image;
    };
    const auto absUpper = [](I interval) { return std::max(std::fabs(interval.lo), std::fabs(interval.hi)); };
    bool active = false;
    std::size_t firstB = 0;
    for (const Span &sa : spansA) {
        cancellationPoint();
        // Eliminate only pairs disjoint even at their outer endpoints.
        while (firstB < spansB.size() && spansB[firstB].last.hi <= sa.first.lo)
            ++firstB;
        for (std::size_t j = firstB; j < spansB.size() && spansB[j].first.lo < sa.last.hi; ++j) {
            const Span &sb = spansB[j];
            cancellationPoint();
            if (remaining == 0) return false;
            --remaining;
            // Both uncertain knot orderings are enclosed. A cell that may
            // be empty is harmless, provided its polynomial pair is proved.
            const I lo(std::max(sa.first.lo, sb.first.lo), std::max(sa.first.hi, sb.first.hi));
            const I hi(std::min(sa.last.lo, sb.last.lo), std::min(sa.last.hi, sb.last.hi));
            if (lo.lo >= hi.hi) continue;
            // Adjacent source cells can revisit the target spans on either
            // side of a knot enclosure. Charge conversion only on a cache miss.
            auto &cached = cachedTargetSpans[j % cachedTargetSpans.size()];
            const std::size_t work = cellCost +
                (piecewisePolynomial && cached.index != sb.index ? cost(b.degree()) : 0);
            if (remaining < work) return false;
            remaining -= work;
            active = active || lo.hi < hi.lo;
            const auto ca = coefficients(sourceA, sa.index, a0, a1, lo, hi);
            auto cb = polynomial ? polynomialImage(sb.index, lo, hi, cached) :
                coefficients(sourceB, sb.index, b0, b1, projective ? toB(lo) : lo, projective ? toB(hi) : hi);
            if (projective) {
                const I d0 = denominatorAt(lo), d1 = denominatorAt(hi);
                if (!(d0.lo > 0. && d1.lo > 0.) || !finite(d0) || !finite(d1)) return false;
                // On this cell, q in its local Bernstein basis has
                // homogeneous linear coefficients d0*(1-z), d1*z.
                // Divide both by the larger endpoint to bound the powers.
                const bool forward = projectiveScale < 1.;
                const I ratio = forward ? d1 / d0 : d0 / d1;
                I multiplier(1.);
                for (int i = 0; i <= sourceB.degree; ++i) {
                    const int index = forward ? i : sourceB.degree - i;
                    for (auto &component : cb) component[index] = component[index] * multiplier;
                    if (i < sourceB.degree) multiplier = multiplier * ratio;
                }
            }
            const auto overlapProduct = surface_bounds::product<maxSplineOverlapResidualDegree, ProofFailed>;
            const P denominator = polynomialResidual ? P{} : overlapProduct(ca[2], cb[2]);
            I total;
            for (int axis = 0; axis < 2; ++axis) {
                I bound;
                if (polynomialResidual)
                    bound = hull(sum(ca[axis], cb[axis], true));
                else {
                    const P residual = sum(overlapProduct(ca[axis], cb[2]), overlapProduct(cb[axis], ca[2]), true);
                    bound = surface_bounds::coefficientRatioHull(residual, denominator);
                }
                if (!finite(bound)) return false;
                total = total + I(absUpper(bound));
            }
            if (!finite(total) || total.hi > tolerance) return false;
        }
    }
    return active;
}

CurvePtr<2> surfaceCurvePCurveCandidate(const CurvePtr<3> &curve, const SurfacePtr &surface,
                                         const CurvePtr<2> &original, const Interval &range) {
    cancellationPoint();
    if (!range.isFinite() || !(range.lo < range.hi) || !std::isfinite(range.length())) return original;
    CurveSource<3> edgeSource;
    CurveSource<2> uvSource;
    // Do not let an unwrapped/clamped surrogate bypass ORIGINAL trim limits.
    // Invalid wrapper data stays original, so the one residual proof fails.
    if (!curveSource(curve.get(), range, edgeSource) || !curveSource(original.get(), range, uvSource)) return original;
    const auto *e = dynamic_cast<const BSplineCurve<3> *>(edgeSource.base);
    const auto *s = dynamic_cast<const BSplineSurface *>(surface.get());
    const auto *q = dynamic_cast<const BSplineCurve<2> *>(uvSource.base);
    const auto *line = dynamic_cast<const Line<2> *>(uvSource.base);
    if (!e || !s || (!q && !line) || e->degree() != 3
        || (q && q->degree() != 1 && q->degree() != 3)
        || (s->uDegree() != 2 && s->uDegree() != 3) || (s->vDegree() != 2 && s->vDegree() != 3)
        || s->isUPeriodic() || s->isVPeriodic()) return original;
    CarrierSource source;
    if (!carrierSource(*s, source)) return original;
    const auto *base = source.base;
    const int ne = e->poleCount(), nq = q ? q->poleCount() : 0;
    const int nu = base->uPoleCount(), nv = base->vPoleCount();
    // Bound setup BEFORE scans or copies, including a fourth carrier scalar.
    constexpr std::size_t maxScalars = 2000000;
    if (ne < 4 || ne > 100000 || (q && (nq <= q->degree() || nq > 100000))
        || nu <= s->uDegree() || nv <= s->vDegree()
        || std::size_t(nu) > maxScalars / (4 * std::size_t(nv))
        || 4 * std::size_t(nu) * std::size_t(nv) + 16 * std::size_t(ne + nq) > maxScalars
        || !range.isFinite() || !(range.lo < range.hi)
        || !std::isfinite(range.length())) return original;
    if (range.lo < e->domain().lo || range.hi > e->domain().hi
        || (q && (range.lo < q->domain().lo || range.hi > q->domain().hi))) return original;
    if (weights(ne, [&](int i) { return e->weight(i); }) < 0
        || (q && weights(nq, [&](int i) { return q->weight(i); }) < 0)) return original;
    if (base->isRational() && weights(nu * nv, [&](int i) { return base->weight(i / nv, i % nv); }) < 0) return original;
    const Interval domain[] = {base->uDomain(), base->vDomain()};
    for (const auto &range : domain)
        if (!range.isFinite() || !(range.lo < range.hi)) return original;
    const auto bounded = [&](Vec2 value) {
        for (int axis = 0; axis < 2; ++axis) {
            if (!std::isfinite(value[axis])) throw std::domain_error("SP-curve: candidato UV non finito");
            value[axis] = std::clamp(value[axis], domain[axis].lo, domain[axis].hi);
        }
        return value;
    };
    if (line) {
        // Always build endpoint Bernstein data: rounded endpoint containment
        // alone does not prove the exact affine expression o+d*t is inside.
        // Line would normalize the new velocity, losing the edge parameter.
        const auto first = bounded(line->origin() + line->direction() * range.lo);
        const auto last = bounded(line->origin() + line->direction() * range.hi);
        return std::make_shared<BSplineCurve<2>>(1,
            std::vector<double>{range.lo, range.lo, range.hi, range.hi},
            std::vector<Vec2>{first, last});
    }
    bool changed = false;
    for (const auto &pole : q->poles()) {
        cancellationPoint();
        const auto candidate = bounded(pole);
        changed = changed || candidate[0] != pole[0] || candidate[1] != pole[1];
    }
    if (!changed) return original;
    std::vector<Vec2> poles;
    poles.reserve(std::size_t(nq));
    for (const auto &pole : q->poles()) {
        cancellationPoint();
        poles.push_back(bounded(pole));
    }
    const auto candidate = std::make_shared<BSplineCurve<2>>(q->degree(), q->knots(), std::move(poles), q->weights());
    if (uvSource.links) return std::make_shared<TrimmedCurve<2>>(candidate, range.lo, range.hi);
    return candidate;
}
SurfaceCurveBoundResult surfaceCurveResidualBound(const CurvePtr<3> &edge, const SurfacePtr &surface,
                                                  const CurvePtr<2> &pcurve, const Interval &range,
                                                  double budget, SurfaceCurveEdgeDegree edgeDegree) {
    cancellationPoint();
    const SurfaceCurveBoundResult failed;
    const SurfaceCurveBoundResult unsupported{SurfaceCurveBoundStatus::Unsupported, infinity};
    if (!edge || !surface || !pcurve || !range.isFinite() || !(range.lo < range.hi)
        || !std::isfinite(range.length()) || !(budget > 0) || !std::isfinite(budget)) return failed;
    CurveSource<3> edgeSource;
    CurveSource<2> uvSource;
    if (!curveSource(edge.get(), range, edgeSource) || !curveSource(pcurve.get(), range, uvSource)) return failed;
    const auto *e = dynamic_cast<const BSplineCurve<3> *>(edgeSource.base);
    const auto *q = dynamic_cast<const BSplineCurve<2> *>(uvSource.base);
    const auto *line = dynamic_cast<const Line<2> *>(uvSource.base);
    const auto *s = dynamic_cast<const BSplineSurface *>(surface.get());
    const bool allowQuartic = edgeDegree != SurfaceCurveEdgeDegree::Cubic && q &&
                              (q->degree() == 2 || q->degree() == 4);
    const bool fullSewing = edgeDegree == SurfaceCurveEdgeDegree::Sewing;
    const bool allowDecic = edgeDegree == SurfaceCurveEdgeDegree::CubicQuarticSexticOcticOrDecic || fullSewing;
    const bool allowOctic = edgeDegree == SurfaceCurveEdgeDegree::CubicQuarticSexticOrOctic || allowDecic;
    const bool allowSextic = edgeDegree == SurfaceCurveEdgeDegree::CubicQuarticOrSextic || allowOctic;
    const bool sewingPair = fullSewing && q && e &&
                            q->degree() == maxSewUVSplineDegree && e->degree() == maxSewUVSplineDegree;
    const bool decicPair = allowDecic && q && q->degree() == 10 && e && e->degree() == 10;
    const bool octicPair = allowOctic && q && q->degree() == 8 && e && e->degree() == 8;
    const bool sexticPair = allowSextic && q && q->degree() == 6 && e && e->degree() == 6;
    if (!e || !s || (!q && !line) ||
        (e->degree() != 3 && !(allowQuartic && e->degree() == 4) && !sexticPair && !octicPair && !decicPair && !sewingPair)
        || (q && q->degree() > maxUVSplineDegree && !octicPair && !decicPair && !sewingPair)
        || (s->uDegree() != 2 && s->uDegree() != 3) || (s->vDegree() != 2 && s->vDegree() != 3) || s->isUPeriodic() || s->isVPeriodic()) return unsupported;
    CarrierSource source;
    if (!carrierSource(*s, source)) return failed;
    const auto *base = source.base;
    const int ne = e->poleCount(), nq = q ? q->poleCount() : 0, nu = base->uPoleCount(), nv = base->vPoleCount();
    if (ne <= e->degree() || (q && nq <= q->degree()) || nu <= base->uDegree() || nv <= base->vDegree() || ne > 100000 || nq > 100000
        || std::size_t(nu) > maxScalars / (3 * std::size_t(nv))
        || 3 * std::size_t(nu) * std::size_t(nv) + 16 * std::size_t(ne + nq) > maxScalars) return failed;
    if (!validKnots(e->knots(), e->degree(), ne) || !validKnots(base->uKnots(), base->uDegree(), nu) || !validKnots(base->vKnots(), base->vDegree(), nv)
        || (q && !validKnots(q->knots(), q->degree(), nq)) || !finitePoles(*e) || (q && !finitePoles(*q))) return failed;
    if (range.lo < e->domain().lo || range.hi > e->domain().hi
        || (q && (range.lo < q->domain().lo || range.hi > q->domain().hi))) return failed;
    const int ew = weights(ne, [&](int i) { return e->weight(i); });
    const int qw = q ? weights(nq, [&](int i) { return q->weight(i); }) : 1;
    // The surface constructor accepts only positive finite weights: without
    // stored weights they are all one.
    const int sw = base->isRational() ? weights(nu * nv, [&](int i) { return base->weight(i / nv, i % nv); }) : 1;
    if (ew < 0 || qw < 0 || sw < 0) return failed;
    // A rational E adds Source<1>: two interval scalars and one copied knot
    // per pole, plus the remaining knots and its two hull scalars.
    // Charge all additional storage BEFORE any snapshot allocation.
    const std::size_t edgeWeightScalars = ew ? 0 : 3 * std::size_t(ne) + std::size_t(e->degree()) + 3;
    const std::size_t uvWeightScalars = qw ? 0 : 3 * std::size_t(nq) + std::size_t(q->degree()) + 3;
    const std::size_t carrierScalars = (sw ? 3 : 4) * std::size_t(nu) * std::size_t(nv);
    if (carrierScalars + 16 * std::size_t(ne + nq) + edgeWeightScalars + uvWeightScalars > maxScalars) return failed;
    // Polynomial partition of unity allows one ORIGINAL translation to be
    // subtracted from both E and S, retaining small residuals at large poses.
    auto anchor = e->poles().front();
    for (std::size_t level = edgeSource.count; level > 0; --level) {
        cancellationPoint();
        anchor = edgeSource.placements[level - 1]->applyToPoint(anchor);
        if (!isFinite(anchor)) return failed;
    }
    Point<3> origin{I(anchor[0]), I(anchor[1]), I(anchor[2])};
    auto edgeData = snapshot<3>(*e, edgeSource.count ? Point<3>{I(0), I(0), I(0)} : origin);
    if (edgeSource.count)
        for (auto &point : edgeData.poles)
            if (!centeredEdgePoint(edgeSource, origin, point)) return failed;
    Source<1> edgeWeightData;
    double minimumEdgeWeight = infinity;
    if (!ew) {
        edgeWeightData.degree = e->degree();
        edgeWeightData.knots = e->knots();
        edgeWeightData.poles.reserve(std::size_t(ne));
        for (int i = 0; i < ne; ++i) {
            cancellationPoint();
            const double weight = e->weight(i);
            minimumEdgeWeight = std::min(minimumEdgeWeight, weight);
            edgeWeightData.poles.push_back(Point<1>{I(weight)});
            // Original Euclidean pole minus the SAME anchor, then its
            // original weight. No division or rounded homogeneous conversion.
            for (I &coordinate : edgeData.poles[std::size_t(i)]) coordinate = coordinate * I(weight);
        }
    }
    auto uvData = q ? snapshot<2>(*q, Point<2>{I(0), I(0)}) : Source<2>{};
    Source<1> uvWeightData;
    double minimumUVWeight = infinity;
    if (!qw) {
        uvWeightData.degree = q->degree();
        uvWeightData.knots = q->knots();
        uvWeightData.poles.reserve(std::size_t(nq));
        for (int i = 0; i < nq; ++i) {
            cancellationPoint();
            const double weight = q->weight(i);
            minimumUVWeight = std::min(minimumUVWeight, weight);
            uvWeightData.poles.push_back(Point<1>{I(weight)});
            // Keep originalHull Euclidean: its positive-weight convex hull
            // is an independent enclosure of the RATIONAL UV image.
            for (I &coordinate : uvData.poles[std::size_t(i)]) coordinate = coordinate * I(weight);
        }
    }
    Carrier carrier{base->uKnots(), base->vKnots(), nu, nv, base->uDegree(), base->vDegree(), source, origin, !sw, infinity};
    if (!sw)
        for (int i = 0; i < nu; ++i)
            for (int j = 0; j < nv; ++j) {
                cancellationPoint();
                carrier.minimumWeight = std::min(carrier.minimumWeight, base->weight(i, j));
            }
    std::array<I, 2> uvHull;
    if (q) uvHull = uvData.originalHull;
    else {
        const auto o = line->origin(), d = line->direction();
        for (int axis = 0; axis < 2; ++axis) {
            if (!std::isfinite(o[axis]) || !std::isfinite(d[axis])) return failed;
            uvHull[std::size_t(axis)] = hull(P{I(o[axis]) + I(d[axis]) * I(range.lo), I(o[axis]) + I(d[axis]) * I(range.hi)});
        }
    }
    std::vector<double> cuts{range.lo, range.hi};
    const auto &edgeKnots = std::as_const(edgeData.knots);
    const auto &uvKnots = std::as_const(uvData.knots);
    for (const auto *knots : {&edgeKnots, &uvKnots})
        for (double value : *knots) if (value > range.lo && value < range.hi) cuts.push_back(value);
    std::sort(cuts.begin(), cuts.end()); cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    if (cuts.size() > maxVisits) return failed;
    struct Node { Interval range; int depth; };
    // Keep the cubic costs and account for the growth of the polar form
    // per node and the Bernstein products per carrier cell above degree 3.
    // For an edge above degree three, charge the extra polar-form work
    // in the same degree cubed units, rounding up.
    const int uvDegree = q ? q->degree() : 1;
    const int actualEdgeDegree = e->degree();
    const std::size_t nodeCost = (uvDegree * uvDegree * uvDegree + 26) / 27
                               + (actualEdgeDegree * actualEdgeDegree * actualEdgeDegree - 1) / 27;
    const int uCompositionDegree = carrier.pu * uvDegree;
    const int vCompositionDegree = carrier.pv * uvDegree;
    const int compositionDegree = uCompositionDegree + vCompositionDegree;
    // Charge wide convolutions separately in units of a cubic/bicubic
    // tensor product (sixteen 10-by-10 products). Each residual uses at
    // most six cross products, plus one common denominator product.
    constexpr int productWorkUnit = 16 * 10 * 10;
    std::size_t wideProductTerms = 0;
    if (compositionDegree > legacyPhysicalResidualDegree)
        wideProductTerms += (carrier.pu + 1) * (carrier.pv + 1) *
                            (uCompositionDegree + 1) * (vCompositionDegree + 1);
    if ((!ew || !qw || !sw) && compositionDegree + actualEdgeDegree > legacyPhysicalResidualDegree)
        wideProductTerms += 7 * (compositionDegree + 1) * (actualEdgeDegree + 1);
    const std::size_t cellCost = (uvDegree * uvDegree + 8) / 9 +
                                 (wideProductTerms + productWorkUnit - 1) / productWorkUnit;
    Work work; double upper = 0;
    try {
        for (std::size_t cut = 1; cut < cuts.size(); ++cut) {
            std::vector<Node> stack{{{cuts[cut - 1], cuts[cut]}, 0}};
            while (!stack.empty()) {
                work.visit(nodeCost);
                const Node node = stack.back(); stack.pop_back();
                const auto actual = onRange(edgeData, node.range);
                P edgeDenominator;
                double edgeLower = 1;
                if (!ew) {
                    edgeDenominator = onRange(edgeWeightData, node.range)[0];
                    const I bounds = hull(edgeDenominator);
                    if (!finite(bounds)) return failed;
                    // This entire node is inside E's original natural domain:
                    // its positive B-spline basis gives W_E >= min(original w).
                    edgeLower = std::max(minimumEdgeWeight, bounds.lo);
                    if (!(edgeLower > 0) || !std::isfinite(edgeLower)) return failed;
                }
                VP<2> uv;
                if (q) uv = onRange(uvData, node.range);
                else {
                    const auto o = line->origin(), d = line->direction();
                    for (int axis = 0; axis < 2; ++axis)
                        uv[std::size_t(axis)] = {I(o[axis]) + I(d[axis]) * I(node.range.lo), I(o[axis]) + I(d[axis]) * I(node.range.hi)};
                }
                P uvDenominator;
                I uvDenominatorHull;
                double uvLower = 1;
                if (!qw) {
                    uvDenominator = onRange(uvWeightData, node.range)[0];
                    uvDenominatorHull = hull(uvDenominator);
                    uvLower = std::max(minimumUVWeight, uvDenominatorHull.lo);
                    if (!finite(uvDenominatorHull) || !(uvLower > 0)
                        || uvLower > uvDenominatorHull.hi || !std::isfinite(uvLower)) return failed;
                }
                std::array<I, 2> image;
                bool inDomain = true;
                const Interval domains[] = {base->uDomain(), base->vDomain()};
                for (int axis = 0; axis < 2; ++axis) {
                    const auto &coordinate = uv[std::size_t(axis)];
                    auto &value = image[std::size_t(axis)];
                    value = hull(coordinate);
                    if (!qw) {
                        value = value / I(uvLower, uvDenominatorHull.hi);
                        const I correlated = surface_bounds::coefficientRatioHull(coordinate, uvDenominator);
                        value.lo = std::max(value.lo, correlated.lo);
                        value.hi = std::min(value.hi, correlated.hi);
                    }
                    // Intersection with the exact ORIGINAL pole hull is a
                    // second independent enclosure, not a clamp to the domain.
                    value.lo = std::max(value.lo, uvHull[std::size_t(axis)].lo);
                    value.hi = std::min(value.hi, uvHull[std::size_t(axis)].hi);
                    inDomain = inDomain && finite(value) && value.lo >= domains[axis].lo && value.hi <= domains[axis].hi;
                }
                bool passed = inDomain; double local = 0;
                if (inDomain) {
                    const auto us = cells(carrier.u, nu, image[0], carrier.pu), vs = cells(carrier.v, nv, image[1], carrier.pv);
                    passed = !us.empty() && !vs.empty() && us.size() <= maxCellsPerNode / vs.size();
                    if (passed) {
                        const bool multipleCells = us.size() > 1 || vs.size() > 1;
                        const P *edgeWeight = ew ? nullptr : &edgeDenominator;
                        for (int ku : us) {
                            for (int kv : vs) {
                                work.visit(cellCost);
                                double bound = qw ? residual(carrier, ku, kv, uv, actual, edgeWeight, edgeLower, budget)
                                    : rationalUVResidual(carrier, ku, kv, uv, uvDenominator, uvLower,
                                                         actual, edgeWeight, edgeLower);
                                if (!(bound <= budget)) {
                                    if (multipleCells) work.visit(cellCost);
                                    bound = multipleCells
                                        ? clippedCellResidual(carrier, ku, kv, uv, uvDenominator, uvLower,
                                                              actual, edgeWeight, edgeLower, work, nodeCost, cellCost, budget)
                                        : carrierPoleResidual(carrier, ku, kv, actual, edgeWeight, edgeLower, work);
                                }
                                if (multipleCells && q && !(bound <= budget)
                                    && disjointCell(carrier, ku, kv, *q, node.range, image, uv,
                                                    uvDenominator, work, nodeCost))
                                    bound = 0.;
                                local = std::max(local, bound);
                                if (!std::isfinite(bound) || bound > budget) { passed = false; break; }
                            }
                            if (!passed) break;
                        }
                    }
                }
                if (passed) { upper = std::max(upper, local); continue; }
                const double mid = splitParameter(node.range, uvDenominator);
                if (node.depth >= maxDepth || !(node.range.lo < mid && mid < node.range.hi)) return failed;
                stack.push_back({{mid, node.range.hi}, node.depth + 1});
                stack.push_back({{node.range.lo, mid}, node.depth + 1});
            }
        }
    } catch (const ProofFailed &) { return failed; }
    return {SurfaceCurveBoundStatus::Certified, upper};
}
}

#include "fk_surface_mapping_bounds.h"
#include "fk_surface_bound_math.h"
#include "fk_angular_bounds.h"
#include "fk_bspline_surface.h"
#include "fk_bspline.h"
#include "fk_cancel.h"
#include "fk_predicates.h"
#include <algorithm>
#include <array>
#include <cfenv>
#include <cmath>
#include <iterator>
#include <optional>
#include <type_traits>
#include <vector>

namespace ForgeCad::Kernel::detail {
namespace {
constexpr std::size_t maxPoles = 100000;
constexpr std::size_t maxVisits = 16384;
constexpr std::size_t maxCells = 256;
constexpr int maxDepth = 24;
constexpr int maxGrevilleDegree = 8;
constexpr int maxMappingImageDegree = 5;
constexpr int maxPolynomialDegree = 20; // per source parameter, including products
constexpr int maxCanonicalProjectionDegree = 21;
struct ProofFailed {};
struct Unsupported {};
struct Work {
    std::size_t left = maxVisits;
    void visit(std::size_t cost = 1) {
        cancellationPoint();
        if (cost > left) throw ProofFailed{};
        left -= cost;
    }
};
using surface_bounds::I;
using surface_bounds::P;
using surface_bounds::infinity;
using surface_bounds::scaled;
using surface_bounds::sum;
using surface_bounds::elevated;
using surface_bounds::hull;
using surface_bounds::outward;

P product(const P &a, const P &b) {
    return surface_bounds::product<maxPolynomialDegree, ProofFailed>(a, b);
}

template<int DegreeLimit = maxPolynomialDegree, class Q>
std::vector<Q> basis(const std::vector<double> &knots, int cell, const Q &q, int order, const Q *weight = nullptr) {
    const auto multiply = [](const Q &a, const Q &b) {
        if constexpr (std::is_same_v<Q, P> && DegreeLimit != maxPolynomialDegree)
            return surface_bounds::product<DegreeLimit, ProofFailed>(a, b);
        else
            return product(a, b);
    };
    const auto knot = [&](double value) { return weight ? scaled(*weight, I(value)) : Q{I(value)}; };
    std::vector<Q> previous(1, Q{I(1)});
    for (int degree = 1; degree <= order; ++degree) {
        std::vector<Q> current(std::size_t(degree + 1), Q{I(0)});
        for (int r = 0; r <= degree; ++r) {
            const int i = cell - degree + r;
            const double a = knots[std::size_t(i)], b = knots[std::size_t(i + degree)];
            const double c = knots[std::size_t(i + 1)], d = knots[std::size_t(i + degree + 1)];
            if (r && a < b)
                current[std::size_t(r)] = sum(current[std::size_t(r)], multiply(previous[std::size_t(r - 1)],
                    scaled(sum(q, knot(a), true), I(1) / (I(b) - I(a)))));
            if (r < degree && c < d)
                current[std::size_t(r)] = sum(current[std::size_t(r)], multiply(previous[std::size_t(r)],
                    scaled(sum(knot(d), q, true), I(1) / (I(d) - I(c)))));
        }
        previous = std::move(current);
    }
    return previous;
}

using IP = std::array<I, 3>;
IP point(const Vec3 &p) {
    IP out;
    for (int a = 0; a < 3; ++a) {
        if (!std::isfinite(p[a])) throw ProofFailed{};
        out[std::size_t(a)] = I(p[a]);
    }
    return out;
}
I scalar(const IP &a, const IP &b) {
    I value;
    for (int k = 0; k < 3; ++k) value = value + a[std::size_t(k)] * b[std::size_t(k)];
    return value;
}
struct Affine { I origin, du, dv; };
I at(const Affine &f, double u, double v) { return f.origin + f.du * I(u) + f.dv * I(v); }
// Exact zeros are required to establish the family; uncertain near-zero
// coefficients never become an angular/UV tolerance.
bool constant(const Affine &f) { return exact(f.du, 0) && exact(f.dv, 0); }
bool strictSign(I x) { return finite(x) && (x.lo > 0 || x.hi < 0); }
I range(const Affine &f, Interval u, Interval v) {
    return hull({at(f, u.lo, v.lo), at(f, u.lo, v.hi), at(f, u.hi, v.lo), at(f, u.hi, v.hi)});
}
enum class UVLayout { Direct, Swapped, DiagonalU, DiagonalV, Oblique };
bool diagonal(UVLayout layout) {
    return layout == UVLayout::DiagonalU || layout == UVLayout::DiagonalV;
}
struct SourceGraph {
    const BSplineSurface *surface;
    I zHeight;
    std::array<I, 2> zUV;
    // A negative index resolves shifted periodic cells at the current box.
    std::optional<std::array<int, 2>> spans{};
    // The full spline projection uses control points relative to this origin.
    std::optional<IP> projectionOrigin{};
    const Transform3 *projectionPlacement = nullptr;
};
struct Mapping {
    std::array<Affine, 2> uv;
    Affine height;
    UVLayout layout;
    std::optional<SourceGraph> sourceGraph{};
};
bool smallTransverseSlope(I transverse, I main) {
    if (exact(transverse, 0)) return true;
    if (!strictSign(main)) return false;
    // This threshold chooses an enclosure representation. The transverse
    // coefficient still contributes to every Bernstein evaluation.
    return std::max(std::abs(transverse.lo), std::abs(transverse.hi))
        <= 8 * std::numeric_limits<double>::epsilon() * std::min(std::abs(main.lo), std::abs(main.hi));
}
Mapping mapping(const Plane &plane, const SurfaceWrapOptions &o, double su, double sv) {
    const auto &f = plane.frame(); const auto &g = o.sourcePlane;
    auto delta = point(f.origin()); const auto go = point(g.origin());
    for (int a = 0; a < 3; ++a) delta[std::size_t(a)] = delta[std::size_t(a)] - go[std::size_t(a)];
    const auto x = point(f.xDir()), y = point(f.yDir());
    const auto gx = point(g.xDir()), gy = point(g.yDir()), gz = point(g.zDir());
    const Affine height{scalar(delta, gz) + I(o.normalOffset), scalar(x, gz), scalar(y, gz)};
    if (!finite(height.origin) || !finite(height.du) || !finite(height.dv)) throw ProofFailed{};
    const bool constantHeight = constant(height);
    if (constantHeight && !exact(height.origin, 0) && !strictSign(height.origin)) throw ProofFailed{};
    const I c(std::cos(o.angle)), s(std::sin(o.angle));
    Affine a{I(o.anchor.x()) + (c * scalar(delta, gx) - s * scalar(delta, gy) + I(o.shift.x())) / I(su),
        (c * scalar(x, gx) - s * scalar(x, gy)) / I(su),
        (c * scalar(y, gx) - s * scalar(y, gy)) / I(su)};
    Affine b{I(o.anchor.y()) + (s * scalar(delta, gx) + c * scalar(delta, gy) + I(o.shift.y())) / I(sv),
        (s * scalar(x, gx) + c * scalar(x, gy)) / I(sv),
        (s * scalar(y, gx) + c * scalar(y, gy)) / I(sv)};
    for (auto f2 : {a, b}) if (!finite(f2.origin) || !finite(f2.du) || !finite(f2.dv)) throw ProofFailed{};
    const bool constantU = constant(a), constantV = constant(b);
    const bool normal = smallTransverseSlope(a.dv, a.du) && smallTransverseSlope(b.du, b.dv);
    const bool swapped = smallTransverseSlope(a.du, a.dv) && smallTransverseSlope(b.dv, b.du);
    if (constantU && constantV) throw Unsupported{};
    if (!normal && !swapped) {
        if (exact(a.dv, 0) && exact(b.dv, 0) && strictSign(a.du) && strictSign(b.du))
            return {{a, b}, height, UVLayout::DiagonalU};
        if (exact(a.du, 0) && exact(b.du, 0) && strictSign(a.dv) && strictSign(b.dv))
            return {{a, b}, height, UVLayout::DiagonalV};
        // Position uses the forward affine composition, which remains
        // defined when the UV determinant is zero or its sign is uncertain.
        // The natural target normal is checked independently.
        return {{a, b}, height, UVLayout::Oblique};
    }
    if (!constantHeight || constantU || constantV) {
        if ((!constantU && !strictSign(swapped ? a.dv : a.du))
            || (!constantV && !strictSign(swapped ? b.du : b.dv))) throw Unsupported{};
    }
    return {{a, b}, height, swapped ? UVLayout::Swapped : UVLayout::Direct};
}
bool knotsValid(const std::vector<double> &k, int p, int n) {
    if (n <= p || k.size() != std::size_t(n + p + 1)) return false;
    for (std::size_t i = 0; i < k.size(); ++i) {
        cancellationPoint();
        if (!std::isfinite(k[i]) || (i && k[i] < k[i - 1])) return false;
    }
    if (!(k[std::size_t(p)] < k[std::size_t(n)])) return false;
    for (int i = p + 1, repeat = 1; i < n; ++i) {
        repeat = k[std::size_t(i)] == k[std::size_t(i - 1)] ? repeat + 1 : 1;
        if (repeat > p) return false;
    }
    return true;
}
enum class SplineRole { Support, BicubicImage, MappingImage, PlanarMappingImage, PlaneToPlaneImage };

// Return true when the validated coefficients need a homogeneous denominator.
bool validate(const BSplineSurface &s, SplineRole role) {
    if (s.basis()) throw Unsupported{}; // Require native coefficients before recursive accessors.
    const bool traceImage = role == SplineRole::BicubicImage || role == SplineRole::MappingImage;
    if (traceImage && (s.isUPeriodic() || s.isVPeriodic())) throw Unsupported{};
    if (role == SplineRole::BicubicImage && (s.uDegree() != 3 || s.vDegree() != 3)) throw Unsupported{};
    if ((role == SplineRole::MappingImage || role == SplineRole::PlanarMappingImage) &&
        std::max(s.uDegree(), s.vDegree()) > maxMappingImageDegree) throw Unsupported{};
    // Between planes an affine numerator times the image weight adds
    // at most one degree. Leave room to square the residual in either
    // parameter within the same product cap.
    if (role == SplineRole::PlaneToPlaneImage &&
        std::max(s.uDegree(), s.vDegree()) > maxPolynomialDegree / 2 - 1)
        throw Unsupported{};
    if (s.uDegree() > maxPolynomialDegree || s.vDegree() > maxPolynomialDegree) throw ProofFailed{};
    const auto nu = s.uPoleCount(), nv = s.vPoleCount();
    if (nu <= 0 || nv <= 0 || std::size_t(nu) > maxPoles / std::size_t(nv)) throw ProofFailed{};
    if (!knotsValid(s.uKnots(), s.uDegree(), nu) || !knotsValid(s.vKnots(), s.vDegree(), nv)) throw ProofFailed{};
    const double w = s.weight(0, 0);
    if (!std::isfinite(w) || !(w > 0)) throw ProofFailed{};
    bool constant = true;
    for (int i = 0; i < nu; ++i) for (int j = 0; j < nv; ++j) {
        cancellationPoint();
        const double wi = s.weight(i, j);
        if (!std::isfinite(wi) || !(wi > 0)) throw ProofFailed{};
        constant = constant && wi == w;
        point(s.pole(i, j));
    }
    if (role == SplineRole::BicubicImage && !constant) throw Unsupported{};
    return !constant;
}
IP placedVector(const Transform3 &placement, const IP &vector, IP result = {}) {
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column)
            result[row] = result[row] + I(placement.matrix(row, column)) * vector[column];
        if (!finite(result[row])) throw ProofFailed{};
    }
    return result;
}
struct TargetSurface {
    const BSplineSurface &base;
    const Transform3 *placement;
    IP nativeOrigin, worldOrigin;
    bool rational;
    // A projected graph can restrict the source box to one already selected
    // closed knot cell. Keep other cells from extrapolating over that box.
    std::optional<std::array<int, 2>> graphSpans;
    bool usesCone() const { return rational || base.uDegree() > 3 || base.vDegree() > 3; }
};
TargetSurface targetSurface(const BSplineSurface &s) {
    cancellationPoint();
    // BSplineSurface canonicalizes composed instances to one native base.
    // Validate that base before reading knots, weights or poles.
    const auto *placement = s.basis() ? &s.placement() : nullptr;
    const auto &base = placement ? *s.basis() : s;
    const bool rational = validate(base, SplineRole::Support);
    const auto origin = point(base.pole(0, 0));
    if (!placement) return {base, nullptr, origin, origin, rational, {}};
    for (int row = 0; row < 3; ++row)
        for (int column = 0; column < 3; ++column)
            if (!std::isfinite(placement->matrix(row, column))) throw ProofFailed{};
    return {base, placement, origin, placedVector(*placement, origin, point(placement->translationPart())),
        rational, {}};
}
struct TargetCell {
    int span;
    I translation;
};
void appendCells(const std::vector<double> &k, int p, int n, Interval domain, I query,
                 I translation, std::vector<TargetCell> &out) {
    if (!finite(query)) throw ProofFailed{};
    // Clamp only for span selection. A periodic trim can expose a knot as
    // its low endpoint: findSpan selects the right span there, and wrap
    // cannot reach any parameter to its left.
    // A TrimmedCurve may extend just beyond its basis under the constructor's
    // endpoint tolerance. findSpan extrapolates the terminal polynomial there.
    const double firstKnot = k[std::size_t(p)], lastKnot = k[std::size_t(n)];
    const auto select = [&](double t) {
        return std::clamp(std::clamp(t, domain.lo, domain.hi), firstKnot, lastKnot);
    };
    const double lo = select(query.lo), hi = select(query.hi);
    // Begin on the left of the FIRST equal knot, preserving closed-cell
    // coverage at repeated knots; otherwise begin at the containing cell.
    const int first = std::max(p, int(std::lower_bound(k.begin() + p, k.begin() + n + 1, lo) - k.begin()) - 1);
    for (int i = first; i < n && k[std::size_t(i)] <= hi; ++i) {
        cancellationPoint();
        if (domain.lo < lastKnot && k[std::size_t(i + 1)] <= domain.lo) continue;
        if (k[std::size_t(i)] < k[std::size_t(i + 1)] && lo <= k[std::size_t(i + 1)]) {
            if (out.size() == maxCells) throw ProofFailed{};
            out.push_back({i, translation});
        }
    }
}
enum class ParameterWrap { None, Remainder, ClampedFloor };
template<class Visitor>
void forEachPeriodTranslation(I query, Interval domain, ParameterWrap wrap, Visitor visit) {
    if (domain.lo <= query.lo && query.hi <= domain.hi) {
        // Both evaluators preserve the closed native domain, including hi.
        visit(I(0));
        return;
    }
    const double period = domain.length();
    if (!(period > 0) || !std::isfinite(period)) throw ProofFailed{};
    const I delta = query - I(domain.lo);
    const I tiles = delta / I(period);
    constexpr double integerLimit = 0x1p52;
    if (!finite(tiles) || tiles.lo <= -integerLimit || tiles.hi >= integerLimit) throw ProofFailed{};
    double first = std::ceil(tiles.lo) - 1, last = std::floor(tiles.hi);
    if (query.lo <= domain.hi && domain.lo <= query.hi) {
        first = std::min(first, 0.);
        last = std::max(last, 0.);
    }
    if (last - first >= double(maxCells)) throw ProofFailed{};
    // The B-spline evaluator reduces fl(t-lo) by fmod, corrects negative
    // remainders and adds lo. The extrusion instead forms
    // k=floor(fl(fl(t-lo)/period)), then clamps fl(t-fl(k*period)).
    // In the latter case the rounded quotient is in [k,k+1), so the
    // exact t-k*period can exceed either endpoint only by the rounding
    // of the subtraction, division, and the stored period hi-lo.
    // Eight epsilons at this scale also cover the product and final
    // subtraction. Clamping cannot increase error to the nearest endpoint.
    const I scale = I(std::max(std::abs(delta.lo), std::abs(delta.hi))) + I(period)
        + I(std::max(std::abs(domain.lo), std::abs(domain.hi)));
    I error = scale * I(std::numeric_limits<double>::epsilon())
        + I(3 * std::numeric_limits<double>::denorm_min());
    if (wrap == ParameterWrap::ClampedFloor) error = error * I(8);
    if (!finite(error) || !(error.hi < period / 8)) throw ProofFailed{};
    for (double tile = first; tile <= last; ++tile) {
        cancellationPoint();
        const I translation = I(-tile) * I(period) + I(-error.hi, error.hi);
        visit(translation);
    }
}
std::vector<TargetCell> cells(const std::vector<double> &k, int p, int n, I query,
                              Interval domain, ParameterWrap wrap) {
    const Interval basisDomain{k[std::size_t(p)], k[std::size_t(n)]};
    if (!finite(query)) throw ProofFailed{};
    std::vector<TargetCell> out;
    if (wrap == ParameterWrap::None) {
        if (!domain.contains(query.lo, wrapTargetParameterSlack)
            || !domain.contains(query.hi, wrapTargetParameterSlack)
            || !basisDomain.contains(query.lo, wrapTargetParameterSlack)
            || !basisDomain.contains(query.hi, wrapTargetParameterSlack)) throw ProofFailed{};
        appendCells(k, p, n, basisDomain, query, I(0), out);
    } else {
        forEachPeriodTranslation(query, domain, wrap, [&](I translation) {
            appendCells(k, p, n, domain, query + translation, translation, out);
        });
    }
    if (out.empty()) throw ProofFailed{};
    return out;
}
// For bicubic targets C=Tu cross Tv has bidegree at most (5,5).
// Affine composition can combine both degrees on a source axis, so C dot C
// can reach degree 20 on either axis.
struct Polynomial {
    int u = 0, v = 0;
    std::vector<I> values{I(0)};
    Polynomial() = default;
    explicit Polynomial(I value) : values{value} {}
    Polynomial(int du, int dv, int limit = maxPolynomialDegree)
        : u(du), v(dv), values(std::size_t((du + 1) * (dv + 1))) {
        if (du < 0 || dv < 0 || du > limit || dv > limit) throw ProofFailed{};
    }
    I &at(int i, int j) { return values[std::size_t(i * (v + 1) + j)]; }
    I at(int i, int j) const { return values[std::size_t(i * (v + 1) + j)]; }
};
template<std::size_t N> using PolynomialTuple = std::array<Polynomial, N>;
using VectorPolynomial = PolynomialTuple<3>;
Polynomial elevated(Polynomial p, int u, int v, int limit = maxPolynomialDegree) {
    while (p.u < u) {
        cancellationPoint();
        Polynomial q(p.u + 1, p.v, limit);
        for (int j = 0; j <= p.v; ++j) {
            q.at(0, j) = p.at(0, j); q.at(q.u, j) = p.at(p.u, j);
            for (int i = 1; i <= p.u; ++i) {
                const I t = I(double(i)) / I(double(q.u));
                q.at(i, j) = p.at(i - 1, j) * t + p.at(i, j) * (I(1) - t);
            }
        }
        p = std::move(q);
    }
    while (p.v < v) {
        cancellationPoint();
        Polynomial q(p.u, p.v + 1, limit);
        for (int i = 0; i <= p.u; ++i) {
            q.at(i, 0) = p.at(i, 0); q.at(i, q.v) = p.at(i, p.v);
            for (int j = 1; j <= p.v; ++j) {
                const I t = I(double(j)) / I(double(q.v));
                q.at(i, j) = p.at(i, j - 1) * t + p.at(i, j) * (I(1) - t);
            }
        }
        p = std::move(q);
    }
    return p;
}
Polynomial sum(Polynomial a, Polynomial b, bool subtract = false) {
    const int u = std::max(a.u, b.u), v = std::max(a.v, b.v);
    // The result needs only degrees already validated by its operands.
    const int limit = std::max({maxPolynomialDegree, u, v});
    a = elevated(std::move(a), u, v, limit);
    b = elevated(std::move(b), u, v, limit);
    for (std::size_t k = 0; k < a.values.size(); ++k)
        a.values[k] = subtract ? a.values[k] - b.values[k] : a.values[k] + b.values[k];
    return a;
}
Polynomial scaled(Polynomial p, I factor) {
    for (auto &value : p.values) value = value * factor;
    return p;
}
template<std::size_t N>
void placeVectors(PolynomialTuple<N> &polynomial, const Transform3 *placement) {
    static_assert(N == 3 || N == 4);
    if (!placement) return;
    // Only spatial components transform, including for homogeneous data.
    // All components from weightedSurface have the same Bernstein degrees.
    for (std::size_t k = 0; k < polynomial[0].values.size(); ++k) {
        cancellationPoint();
        const IP vector{polynomial[0].values[k], polynomial[1].values[k], polynomial[2].values[k]};
        const auto placed = placedVector(*placement, vector);
        for (std::size_t axis = 0; axis < placed.size(); ++axis)
            polynomial[axis].values[k] = placed[axis];
    }
}
template<int DegreeLimit = maxPolynomialDegree>
Polynomial product(const Polynomial &a, const Polynomial &b) {
    if (!a.u && !a.v) return scaled(b, a.at(0, 0));
    if (!b.u && !b.v) return scaled(a, b.at(0, 0));
    Polynomial p(a.u + b.u, a.v + b.v, DegreeLimit);
    // Reuse the factors on the second axis across first-axis pairs.
    std::array<std::array<I, DegreeLimit + 1>, DegreeLimit + 1> factorsV;
    for (int j = 0; j <= a.v; ++j) for (int l = 0; l <= b.v; ++l)
        factorsV[j][l] = surface_bounds::bernsteinProductFactor(a.v, b.v, j, l);
    for (int i = 0; i <= a.u; ++i) for (int k = 0; k <= b.u; ++k) {
        cancellationPoint();
        const I fu = surface_bounds::bernsteinProductFactor(a.u, b.u, i, k);
        for (int j = 0; j <= a.v; ++j) for (int l = 0; l <= b.v; ++l) {
            const I fv = factorsV[j][l];
            p.at(i + k, j + l) = p.at(i + k, j + l) + a.at(i, j) * b.at(k, l) * fu * fv;
        }
    }
    return p;
}
template<class Q, class Multiply>
Q polynomialDot(const std::array<Q, 3> &a, const std::array<Q, 3> &b, Multiply multiply) {
    Q out{I(0)};
    for (std::size_t k = 0; k < a.size(); ++k) out = sum(std::move(out), multiply(a[k], b[k]));
    return out;
}
Polynomial dot(const VectorPolynomial &a, const VectorPolynomial &b) {
    return polynomialDot(a, b, [](const Polynomial &x, const Polynomial &y) { return product(x, y); });
}
template<class Q, class Multiply>
std::array<Q, 3> polynomialCross(const std::array<Q, 3> &a, const std::array<Q, 3> &b, Multiply multiply) {
    std::array<Q, 3> out;
    for (int k = 0; k < 3; ++k) {
        const auto i = std::size_t((k + 1) % 3), j = std::size_t((k + 2) % 3);
        out[std::size_t(k)] = sum(multiply(a[i], b[j]), multiply(a[j], b[i]), true);
    }
    return out;
}
VectorPolynomial cross(const VectorPolynomial &a, const VectorPolynomial &b) {
    return polynomialCross(a, b, [](const Polynomial &x, const Polynomial &y) { return product(x, y); });
}
I hull(const Polynomial &p) { return hull(p.values); }
// With positive denominator coefficients the rational value lies in the
// convex hull of coefficient ratios in a common Bernstein basis.
I rationalHull(const Polynomial &numerator, const Polynomial &denominator) {
    const int u = std::max(numerator.u, denominator.u), v = std::max(numerator.v, denominator.v);
    const auto n = elevated(numerator, u, v), w = elevated(denominator, u, v);
    if (!(hull(w).lo > 0.)) return hull(numerator) / hull(denominator);
    I range(infinity, -infinity);
    for (std::size_t i = 0; i < n.values.size(); ++i) {
        const I value = n.values[i] / w.values[i];
        range.lo = std::min(range.lo, value.lo);
        range.hi = std::max(range.hi, value.hi);
    }
    return range;
}

double magnitude(I h) {
    if (!finite(h)) throw ProofFailed{};
    return std::max(std::abs(h.lo), std::abs(h.hi));
}
template<class Q> I squaredUpper(const std::array<Q, 3> &p) {
    I result;
    for (const auto &component : p) { const I m(magnitude(hull(component))); result = result + m * m; }
    if (!finite(result)) throw ProofFailed{};
    return result;
}
// Enclose the polynomial of each active target cell on the whole source
// rectangle. The caller retains all intersected closed cells.
template<std::size_t N = 3, int DegreeLimit = maxPolynomialDegree, class Pole>
PolynomialTuple<N> weightedSurface(const std::vector<P> &bu, const std::vector<P> &bv,
                                 UVLayout layout, Pole pole) {
    const int du = int(bu.front().size()) - 1, dv = int(bv.front().size()) - 1;
    const bool sharedAxis = diagonal(layout);
    const bool swapped = layout == UVLayout::Swapped;
    int sourceU = swapped ? dv : du, sourceV = swapped ? du : dv;
    if (sharedAxis) {
        sourceU = layout == UVLayout::DiagonalU ? du + dv : 0;
        sourceV = layout == UVLayout::DiagonalV ? du + dv : 0;
    }
    PolynomialTuple<N> out;
    for (auto &component : out) component = Polynomial(sourceU, sourceV, sharedAxis ? DegreeLimit : maxPolynomialDegree);
    for (int i = 0; i < int(bu.size()); ++i) for (int j = 0; j < int(bv.size()); ++j) {
        cancellationPoint();
        const auto p = pole(i, j);
        const auto &u = bu[std::size_t(i)], &v = bv[std::size_t(j)];
        if (sharedAxis) {
            // Both bases use the same source parameter, even if their slopes
            // have opposite signs. Multiply them as univariate polynomials.
            const auto weights = surface_bounds::product<DegreeLimit, ProofFailed>(u, v);
            for (std::size_t a = 0; a < p.size(); ++a)
                for (std::size_t k = 0; k < weights.size(); ++k)
                    out[a].values[k] = out[a].values[k] + p[a] * weights[k];
        } else {
            for (int x = 0; x <= du; ++x) for (int y = 0; y <= dv; ++y) {
                const I weight = u[std::size_t(x)] * v[std::size_t(y)];
                for (std::size_t a = 0; a < p.size(); ++a) {
                    auto &value = out[a].at(swapped ? y : x, swapped ? x : y);
                    value = value + p[a] * weight;
                }
            }
        }
    }
    return out;
}
template<std::size_t N = 3, int DegreeLimit = maxPolynomialDegree, class Pole>
PolynomialTuple<N> weightedSurface(const std::vector<Polynomial> &bu, const std::vector<Polynomial> &bv,
                                 UVLayout, Pole pole) {
    PolynomialTuple<N> out;
    for (int i = 0; i < int(bu.size()); ++i) for (int j = 0; j < int(bv.size()); ++j) {
        cancellationPoint();
        const auto weights = product(bu[std::size_t(i)], bv[std::size_t(j)]);
        const auto p = pole(i, j);
        for (std::size_t a = 0; a < p.size(); ++a)
            out[a] = sum(std::move(out[a]), scaled(weights, p[a]));
    }
    return out;
}
template<int DegreeLimit = maxPolynomialDegree, class Q>
VectorPolynomial surfaceOn(const BSplineSurface &s, int cu, int cv, const Q &u, const Q &v,
                           const IP &origin, UVLayout layout, const Q *weight = nullptr) {
    auto bu = basis<DegreeLimit>(s.uKnots(), cu, u, s.uDegree(), weight);
    auto bv = basis<DegreeLimit>(s.vKnots(), cv, v, s.vDegree(), weight);
    if constexpr (std::is_same_v<Q, P>) {
        if (!diagonal(layout)) {
            for (auto &b : bu) b = elevated(std::move(b), 3);
            for (auto &b : bv) b = elevated(std::move(b), 3);
        }
    }
    return weightedSurface<3, DegreeLimit>(bu, bv, layout, [&](int i, int j) {
        auto p = point(s.pole(cu - s.uDegree() + i, cv - s.vDegree() + j));
        for (std::size_t a = 0; a < p.size(); ++a) p[a] = p[a] - origin[a];
        return p;
    });
}
template<class Q>
Polynomial graphZOn(const SourceGraph &graph, const Q &u, const Q &v, const Q *weight = nullptr) {
    const auto &s = *graph.surface;
    const int pu = s.uDegree(), pv = s.vDegree();
    const auto spans = graph.spans.value_or(std::array{pu, pv});
    const int cu = spans[0], cv = spans[1];
    const auto bu = basis(s.uKnots(), cu, u, pu, weight);
    const auto bv = basis(s.vKnots(), cv, v, pv, weight);
    return weightedSurface<1>(bu, bv, UVLayout::Direct, [&](int i, int j) {
        return std::array<I, 1>{I(s.pole(cu - pu + i, cv - pv + j).z())};
    })[0];
}
// Derivative poles are differences of original target poles. These are the
// natural target derivatives, with no source-to-target rates in the cross product.
template<std::size_t N, int DegreeLimit = maxPolynomialDegree, class Q, class Pole>
PolynomialTuple<N> derivativeTensor(const BSplineSurface &s, int cu, int cv, const Q &u, const Q &v,
                                  bool alongU, UVLayout layout, Pole pole, const Q *weight = nullptr) {
    const int pu = s.uDegree(), pv = s.vDegree(), du = pu - int(alongU), dv = pv - int(!alongU);
    const auto bu = basis<DegreeLimit>(s.uKnots(), cu, u, du, weight);
    const auto bv = basis<DegreeLimit>(s.vKnots(), cv, v, dv, weight);
    return weightedSurface<N, DegreeLimit>(bu, bv, layout, [&](int i, int j) {
        const int pi = cu - pu + i, pj = cv - pv + j;
        auto a = pole(pi, pj);
        const auto b = pole(pi + int(alongU), pj + int(!alongU));
        const auto &knots = alongU ? s.uKnots() : s.vKnots();
        const int degree = alongU ? pu : pv, first = alongU ? pi : pj;
        const I factor = I(double(degree)) / (I(knots[std::size_t(first + degree + 1)]) - I(knots[std::size_t(first + 1)]));
        if (!finite(factor)) throw ProofFailed{};
        for (std::size_t axis = 0; axis < a.size(); ++axis) a[axis] = (b[axis] - a[axis]) * factor;
        return a;
    });
}
struct Rectangle { Interval u, v; };

// In each transverse Bernstein row the graph of the level polynomial
// lies in the convex hull of (i/degree, coefficient[i]). Use upper
// coefficients to enclose its nonnegative set, including exact zeros.
bool clipPositiveBernsteinAxis(const Polynomial &level, bool alongU, Interval &range) {
    const int degree = alongU ? level.u : level.v;
    if (!degree) return true;
    Interval covered{infinity, -infinity};
    const auto include = [&](I value) {
        covered.lo = std::min(covered.lo, value.lo);
        covered.hi = std::max(covered.hi, value.hi);
    };
    const int transverseDegree = alongU ? level.v : level.u;
    for (int j = 0; j <= transverseDegree; ++j) {
        const auto upper = [&](int i) { return (alongU ? level.at(i, j) : level.at(j, i)).hi; };
        for (int i = 0; i <= degree; ++i) {
            const double a = upper(i);
            if (!std::isfinite(a)) return true;
            if (a >= 0.) include(I(double(i)) / I(double(degree)));
        }
        if (covered.lo <= range.lo && covered.hi >= range.hi) return true;
        // Extrema after intersection with the positive half-plane occur
        // at a retained vertex or where an edge crosses the zero line.
        // Enumerating all pairs includes every hull edge.
        for (int i = 0; i <= degree; ++i) {
            const double a = upper(i);
            if (a >= 0.) continue;
            for (int k = 0; k <= degree; ++k) {
                const double b = upper(k);
                if (b < 0.) continue;
                const I rise = I(b) - I(a);
                if (!finite(rise)) return true;
                const I zero = (I(double(i)) + I(double(k - i)) * (I(-a) / rise)) / I(double(degree));
                if (!finite(zero)) return true;
                include(zero);
            }
        }
    }
    range = {std::max(range.lo, covered.lo), std::min(range.hi, covered.hi)};
    return range.lo <= range.hi;
}

P bernsteinSide(P coefficients, I t, bool right) {
    const I complement = I(1.) - t;
    P side(coefficients.size());
    for (std::size_t width = coefficients.size(); width > 0; --width) {
        const std::size_t last = width - 1;
        side[right ? last : coefficients.size() - width] = coefficients[right ? last : 0];
        for (std::size_t i = 0; i < last; ++i)
            coefficients[i] = coefficients[i] * complement + coefficients[i + 1] * t;
    }
    return side;
}

Polynomial restrictPolynomial(Polynomial p, Rectangle box) {
    const auto restrictAxis = [&](Interval range, bool alongU) {
        const int degree = alongU ? p.u : p.v;
        if (!degree || (range.lo == 0. && range.hi == 1.)) return;
        for (int j = 0; j <= (alongU ? p.v : p.u); ++j) {
            P row(degree + 1);
            for (int i = 0; i <= degree; ++i) row[i] = alongU ? p.at(i, j) : p.at(j, i);
            if (range.hi != 1.) row = bernsteinSide(std::move(row), I(range.hi), false);
            if (range.lo > 0.) row = bernsteinSide(std::move(row), I(range.lo) / I(range.hi), true);
            for (int i = 0; i <= degree; ++i) (alongU ? p.at(i, j) : p.at(j, i)) = row[i];
        }
    };
    restrictAxis(box.u, true);
    restrictAxis(box.v, false);
    return p;
}
// The two closed inequalities use the same homogeneous parameter as
// the composed profile. Terminal spans retain the existing UV slack.
std::array<std::optional<Polynomial>, 2> profileSpanLimits(const BSplineCurve<3> &curve, int span,
                                                           const Polynomial &u, const Polynomial *sourceWeight) {
    const auto &knots = curve.knots();
    const auto level = [&](double knot) {
        return sourceWeight ? scaled(*sourceWeight, I(knot)) : Polynomial(I(knot));
    };
    std::array<std::optional<Polynomial>, 2> limits;
    if (knots[span] != curve.domain().lo) limits[0] = sum(u, level(knots[span]), true);
    if (knots[span + 1] != curve.domain().hi) limits[1] = sum(level(knots[span + 1]), u, true);
    return limits;
}

struct ProfileClipRefinement {
    double budget;
    double changeU = 0., changeV = 0.;
};

void measureOutsideSpanVariation(const std::array<std::optional<Polynomial>, 2> &limits, Rectangle active,
                      ProfileClipRefinement &refinement) {
    for (const auto &limit : limits) {
        if (!limit) continue;
        const auto local = restrictPolynomial(*limit, active);
        if (hull(local).lo >= 0.) continue;
        // Differences of Bernstein coefficients enclose variation along
        // each axis of the active box. Use them only to order subdivision.
        for (int i = 0; i <= local.u; ++i) for (int j = 0; j <= local.v; ++j) {
            if (i < local.u)
                refinement.changeU = std::max(refinement.changeU,
                    local.u * magnitude(local.at(i + 1, j) - local.at(i, j)));
            if (j < local.v)
                refinement.changeV = std::max(refinement.changeV,
                    local.v * magnitude(local.at(i, j + 1) - local.at(i, j)));
        }
    }
}

Polynomial affineOn(const Affine &f, Rectangle r) {
    // The corner values are the tensor Bernstein coefficients of an affine
    // function. Keep both source variables in every subsequent Cox product.
    Polynomial p(int(!exact(f.du, 0)), int(!exact(f.dv, 0)));
    for (int i = 0; i <= p.u; ++i)
        for (int j = 0; j <= p.v; ++j)
            p.at(i, j) = at(f, i ? r.u.hi : r.u.lo, j ? r.v.hi : r.v.lo);
    return p;
}
P affineAlong(const Affine &f, Rectangle r, bool alongU) {
    const Interval main = alongU ? r.u : r.v, other = alongU ? r.v : r.u;
    const I slope = alongU ? f.du : f.dv;
    const I transverse = (alongU ? f.dv : f.du) * I(other.lo, other.hi);
    // For each fixed transverse coordinate the same translation applies
    // to both coefficients. Their intervals enclose every such polynomial.
    return {f.origin + slope * I(main.lo) + transverse,
            f.origin + slope * I(main.hi) + transverse};
}

struct HeightPatch {
    I range;
    Polynomial polynomial; // h for the scaled bounds, h^2 for the signed bound, hW for a rational height.
    std::optional<Polynomial> weight{};
};
double scaledNormalUpper(const VectorPolynomial &d, const VectorPolynomial &c,
                         const HeightPatch &height, double lowerC) {
    // For any positive reference length rho, replace |C|D by rho*D,
    // bounding the difference with (|C|²-rho²)/(|C|+rho). Take rho
    // from the squared norm polynomial: a rotating cylindrical normal
    // has constant length even though each of its components varies.
    const auto normSquared = dot(c, c);
    const I lengths = hull(normSquared);
    if (!finite(lengths)) throw ProofFailed{};
    const I rho(std::max(lowerC, std::sqrt(std::max(0., .5 * lengths.lo + .5 * lengths.hi))));
    Polynomial scale;
    scale.values[0] = rho;
    VectorPolynomial residual;
    for (std::size_t i = 0; i < residual.size(); ++i)
        residual[i] = sum(product(d[i], scale), product(c[i], height.polynomial), true);
    const double difference = std::nextafter(std::sqrt(squaredUpper(residual).hi), infinity);
    scale.values[0] = rho * rho;
    const I normSquaredError(magnitude(hull(sum(normSquared, scale, true))));
    const I normalError = normSquaredError / (I(lowerC) + rho);
    const I upper = (I(difference) + I(magnitude(height.range)) * normalError) / rho;
    if (!finite(upper)) throw ProofFailed{};
    return upper.hi;
}
I squareRoot(I value) {
    if (!finite(value) || value.hi < 0) throw ProofFailed{};
    return outward(std::sqrt(std::max(0.0, value.lo)), std::sqrt(value.hi));
}

template<class Q> Q projection(const std::array<Q, 3> &p, const IP &direction) {
    Q result{I(0)};
    for (std::size_t i = 0; i < p.size(); ++i)
        result = sum(std::move(result), scaled(p[i], direction[i]));
    return result;
}

bool unitDirection(const Vec3 &seed, IP &direction) {
    const double scale = std::max({std::abs(seed[0]), std::abs(seed[1]), std::abs(seed[2])});
    if (!(scale > 0) || !std::isfinite(scale)) return false;
    direction = point(seed / scale);
    const I length = squareRoot(scalar(direction, direction));
    for (I &x : direction) x = x / length;
    return true;
}

// The midpoints choose a reference direction only. Its normalization,
// orientation and angle to every natural normal are enclosed below.
bool normalCone(const VectorPolynomial &u, const VectorPolynomial &v, IP &direction, I &chord) {
    IP uh, vh, c;
    Vec3 um, vm;
    for (int i = 0; i < 3; ++i) {
        uh[i] = hull(u[i]); vh[i] = hull(v[i]);
        if (!finite(uh[i]) || !finite(vh[i])) throw ProofFailed{};
        um[i] = .5 * uh[i].lo + .5 * uh[i].hi;
        vm[i] = .5 * vh[i].lo + .5 * vh[i].hi;
    }
    Vec3 seed = cross(um, vm);
    if (!unitDirection(seed, direction)) return false;
    for (int i = 0; i < 3; ++i) {
        const int j = (i + 1) % 3, k = (i + 2) % 3;
        c[i] = uh[j] * vh[k] - uh[k] * vh[j];
    }
    // The common quotient denominator of both tangents cancels in this
    // relative regularity test. The projection also proves the orientation.
    const I forward = scalar(c, direction);
    const I uu = squaredUpper(u), vv = squaredUpper(v);
    const I threshold = I(angularResolution()) * I(std::max(uu.hi, vv.hi));
    if (!finite(forward) || !finite(threshold)) throw ProofFailed{};
    if (!(forward.lo > threshold.hi)) return false;
    // n0 x (u x v) = u*(n0.v) - v*(n0.u). Project the polynomials before
    // taking their hulls, retaining a constant normal on inclined planes.
    const I tangent = squareRoot(uu) * I(magnitude(hull(projection(v, direction))))
                    + squareRoot(vv) * I(magnitude(hull(projection(u, direction))));
    // In this hemisphere the unit-normal chord is at most sqrt(2)*sin(theta).
    chord = squareRoot(I(2)) * tangent / I(forward.lo);
    return finite(chord);
}

template<class Q, class Multiply>
double projectedNormalUpper(const std::array<Q, 3> &d, const std::array<Q, 3> &c,
                            I heightRange, const Q &height, double lowerC, Multiply multiply,
                            bool useCone = false) {
    Vec3 seed;
    for (std::size_t i = 0; i < c.size(); ++i) {
        const I h = hull(c[i]);
        seed[i] = .5 * h.lo + .5 * h.hi;
    }
    IP direction;
    if (!unitDirection(seed, direction)) return infinity;
    const auto rho = projection(c, direction);
    const I rhoRange = hull(rho);
    if (!finite(rhoRange) || !(rhoRange.lo > 0)) return infinity;
    const std::array<Q, 3> n{Q{direction[0]}, Q{direction[1]}, Q{direction[2]}};
    const I transverseSquared = squaredUpper(polynomialCross(c, n, multiply));
    std::array<Q, 3> residual;
    if (useCone) {
        // The positive projection gives a hemisphere. The unit-normal
        // chord is bounded by sqrt(2)*sin(theta), without multiplying D by C.
        const I chord = squareRoot(I(2.) * transverseSquared) / I(std::max(lowerC, rhoRange.lo));
        for (std::size_t i = 0; i < residual.size(); ++i)
            residual[i] = sum(d[i], scaled(height, direction[i]), true);
        const I upper = squareRoot(squaredUpper(residual)) + I(magnitude(heightRange)) * chord;
        if (!finite(upper)) throw ProofFailed{};
        return upper.hi;
    }
    // With unit n0 and rho=C dot n0>0, |C|-rho equals
    // |C cross n0|^2 / (|C|+rho). Keeping rho polynomial captures
    // the changing normal scale without dividing by the signed height.
    const I normalError = transverseSquared / (I(lowerC) + I(rhoRange.lo));
    for (std::size_t i = 0; i < residual.size(); ++i)
        residual[i] = sum(multiply(d[i], rho), multiply(c[i], height), true);
    const I upper = (squareRoot(squaredUpper(residual)) + I(magnitude(heightRange)) * normalError)
        / I(rhoRange.lo);
    if (!finite(upper)) throw ProofFailed{};
    return upper.hi;
}

double projectedNormalUpper(const VectorPolynomial &d, const VectorPolynomial &c,
                            const HeightPatch &height, double lowerC) {
    return projectedNormalUpper(d, c, height.range, height.polynomial, lowerC,
        [](const Polynomial &a, const Polynomial &b) { return product(a, b); });
}

template<class Q>
double regularNormalLower(const std::array<Q, 3> &su, const std::array<Q, 3> &sv,
                          const std::array<Q, 3> &c, double crossScaleLower = 1.) {
    I lowerSquared;
    for (const auto &component : c) {
        const I h = hull(component);
        if (!finite(h)) throw ProofFailed{};
        const double m = h.lo > 0 ? h.lo : (h.hi < 0 ? -h.hi : 0);
        lowerSquared = lowerSquared + I(m) * I(m);
    }
    if (!finite(lowerSquared)) throw ProofFailed{};
    const double lowerC = std::nextafter(std::sqrt(std::max(0.0, lowerSquared.lo)), -infinity);
    if (!(lowerC > 0)) return 0.;
    // Match the EXISTING relative regularity policy of Surface::normal,
    // using original-coefficient bounds rather than rounded evaluations.
    // This does not certify bit-for-bit behavior of that evaluator.
    const I threshold = I(angularResolution()) * I(std::max(squaredUpper(su).hi, squaredUpper(sv).hi));
    // If su x sv is a positive multiple of c, restore a lower bound on
    // that scale for the regularity test only. The caller normalizes c.
    const I crossLower = I(lowerC) * I(crossScaleLower);
    if (!finite(threshold) || !finite(crossLower)) throw ProofFailed{};
    return crossLower.lo > threshold.hi ? lowerC : 0.;
}

double signedOffsetComponentsUpper(I transverseSquared, I lengthError, I axialDenominator) {
    // If A is D projected onto the correctly oriented unit normal, then
    // A^2-h^2 = |D|^2-h^2-|D_perp|^2 and A+|h| has a positive lower bound.
    const I axial = (lengthError + transverseSquared) / axialDenominator;
    const I squared = transverseSquared + axial * axial;
    if (!finite(transverseSquared) || !finite(axial) || !finite(squared)) throw ProofFailed{};
    return std::nextafter(std::sqrt(squared.hi), infinity);
}

double polynomialNormalUpper(const VectorPolynomial &d, const VectorPolynomial &su,
                             const VectorPolynomial &sv, const HeightPatch &height,
                             bool useScaledBound, UVLayout layout) {
    // Crossing the placed natural derivatives also accounts for reflections.
    const auto c = cross(su, sv);
    const double lowerC = regularNormalLower(su, sv, c);
    if (!(lowerC > 0.)) return infinity;
    if (useScaledBound) {
        // For polynomial patches within the signed bound's degree limits,
        // D and C have degrees at most 6 and 10 per source axis.
        // Two angular parameters can produce a normal whose square exceeds
        // the degree budget. The projected bound does not square it.
        const bool highDegree = 2 * std::max(c[0].u, c[0].v) > maxPolynomialDegree;
        if (diagonal(layout) || layout == UVLayout::Oblique || highDegree) {
            const double upper = projectedNormalUpper(d, c, height, lowerC);
            if (std::isfinite(upper) || highDegree) return upper;
        }
        return scaledNormalUpper(d, c, height, lowerC);
    }
    // A fixed sign of h reduces h(D dot C) >= 0 to a sign check on D dot C.
    const I orientation = hull(dot(d, c));
    if (!finite(orientation)) throw ProofFailed{};
    const bool positive = height.range.lo > 0;
    if (positive ? orientation.lo < 0 : orientation.hi > 0) return infinity;
    const I b2 = squaredUpper(cross(d, c)) / I(lowerC) / I(lowerC);
    const I r(magnitude(hull(sum(dot(d, d), height.polynomial, true))));
    const double lowerH = positive ? height.range.lo : -height.range.hi;
    return signedOffsetComponentsUpper(b2, r, I(lowerH));
}
// W=1 for a polynomial target. The cone avoids squaring a high-degree
// cross product while bounding the same oriented normal offset.
double coneUpper(VectorPolynomial residual, const VectorPolynomial &su, const VectorPolynomial &sv,
                 const HeightPatch &height, const Polynomial &w, double lowerW,
                 const Polynomial *denominator = nullptr, bool projectHomogeneous = false) {
    IP direction;
    I chord;
    if (!normalCone(su, sv, direction, chord)) return infinity;
    std::optional<Polynomial> commonWeight;
    if (height.weight) {
        // D already carries the target weight. Multiply it by the source
        // weight before subtracting the source height numerator times W.
        commonWeight = product(denominator ? *denominator : w, *height.weight);
        for (auto &component : residual) component = product(component, *height.weight);
        denominator = &*commonWeight;
    }
    const auto hw = product(height.polynomial, w);
    // Carry the changing normal through the polynomial residual before
    // taking hulls. If the extra product exceeds the degree budget, the
    // oriented cone below still bounds the same homogeneous residual.
    double projected = infinity;
    if (denominator && (commonWeight || projectHomogeneous)) {
        const I range = hull(*denominator);
        if (!(range.lo > 0.) || !finite(range)) return infinity;
        try {
            const auto c = cross(su, sv);
            const double lowerC = regularNormalLower(su, sv, c);
            if (lowerC > 0.) {
                const HeightPatch homogeneous{hull(hw), hw};
                const double upper = projectedNormalUpper(residual, c, homogeneous, lowerC);
                if (std::isfinite(upper)) {
                    projected = (I(upper) / I(range.lo)).hi;
                }
            }
        } catch (const ProofFailed &) {
            // The cone requires fewer polynomial products.
        }
    }
    for (int i = 0; i < 3; ++i) residual[i] = sum(std::move(residual[i]), scaled(hw, direction[i]), true);
    if (denominator) {
        I squared;
        for (const auto &component : residual) {
            const I e(magnitude(rationalHull(component, *denominator)));
            squared = squared + e * e;
        }
        const I bound = squareRoot(squared) + I(magnitude(rationalHull(hw, *denominator))) * chord;
        return std::min(projected, bound.hi);
    }
    const I bound = squareRoot(squaredUpper(residual)) / I(lowerW) + I(magnitude(height.range)) * chord;
    if (!finite(bound)) throw ProofFailed{};
    return bound.hi;
}

template<class Q>
double normalUpper(const VectorPolynomial &d, const TargetSurface &target, int tu, int tv,
                   const Q &uq, const Q &vq, UVLayout layout, const HeightPatch &height, bool useScaledBound) {
    const auto pole = [&](int i, int j) { return point(target.base.pole(i, j)); };
    auto su = derivativeTensor<3>(target.base, tu, tv, uq, vq, true, layout, pole);
    auto sv = derivativeTensor<3>(target.base, tu, tv, uq, vq, false, layout, pole);
    placeVectors(su, target.placement);
    placeVectors(sv, target.placement);
    if (target.usesCone() || height.weight) return coneUpper(d, su, sv, height, Polynomial(I(1)), 1.);
    return polynomialNormalUpper(d, su, sv, height, useScaledBound, layout);
}
auto homogeneousSpanPoles(const BSplineSurface &s, int cu, int cv, const IP &origin) {
    // Use the same scale for position and derivatives. Weights from distant
    // spans have no effect on the active coefficients.
    double scale = 1.;
    if (s.isRational()) {
        scale = 0.;
        for (int i = cu - s.uDegree(); i <= cu; ++i)
            for (int j = cv - s.vDegree(); j <= cv; ++j)
                scale = std::max(scale, s.weight(i, j));
    }
    return [&s, origin, scale](int i, int j) {
        const I w = I(s.weight(i, j)) / I(scale);
        const auto p = point(s.pole(i, j));
        return std::array<I, 4>{(p[0] - origin[0]) * w, (p[1] - origin[1]) * w, (p[2] - origin[2]) * w, w};
    };
}

template<int DegreeLimit = maxPolynomialDegree, class Q, class Pole>
PolynomialTuple<4> homogeneousSurfaceOn(const BSplineSurface &s, int cu, int cv, const Q &u, const Q &v,
                                        UVLayout layout, Pole pole, const Q *weight = nullptr) {
    const auto bu = basis<DegreeLimit>(s.uKnots(), cu, u, s.uDegree(), weight);
    const auto bv = basis<DegreeLimit>(s.vKnots(), cv, v, s.vDegree(), weight);
    return weightedSurface<4, DegreeLimit>(bu, bv, layout, [&](int i, int j) {
        return pole(cu - s.uDegree() + i, cv - s.vDegree() + j);
    });
}

template<class Q>
double rationalUpper(const TargetSurface &target, const VectorPolynomial &actual, int cu, int cv,
                     const Q &uq, const Q &vq, UVLayout layout, const HeightPatch *offset,
                     const Q *parameterWeight = nullptr, const Polynomial *imageWeight = nullptr) {
    const auto &s = target.base;
    const auto pole = homogeneousSpanPoles(s, cu, cv, target.nativeOrigin);
    const auto h = homogeneousSurfaceOn(s, cu, cv, uq, vq, layout, pole, parameterWeight);
    const auto &w = h[3];
    const I denominator = hull(w);
    if (!finite(denominator)) throw ProofFailed{};
    // Adjacent spans are extended over this rectangle; W must be positive
    // there too, including the end-span extrapolation allowed by the mapper.
    if (!(denominator.lo > 0)) return infinity;
    VectorPolynomial numerator{h[0], h[1], h[2]};
    placeVectors(numerator, target.placement);
    VectorPolynomial residual;
    for (int i = 0; i < 3; ++i)
        residual[i] = sum(product(actual[i], w), imageWeight ? product(numerator[i], *imageWeight) : numerator[i], true);
    const auto commonWeight = imageWeight ? std::optional<Polynomial>(product(w, *imageWeight)) : std::nullopt;
    const auto &positionWeight = commonWeight ? *commonWeight : w;
    const I physicalWeight = commonWeight ? hull(positionWeight) : denominator;
    if (!finite(physicalWeight) || !(physicalWeight.lo > 0.)) return infinity;
    const double lower = physicalWeight.lo;
    if (offset) {
        const auto tangent = [&](bool alongU) {
            const auto d = derivativeTensor<4>(s, cu, cv, uq, vq, alongU, layout, pole, parameterWeight);
            VectorPolynomial t;
            for (int i = 0; i < 3; ++i) t[i] = sum(product(w, d[i]), product(h[i], d[3]), true);
            placeVectors(t, target.placement);
            return t;
        };
        return coneUpper(std::move(residual), tangent(true), tangent(false), *offset, positionWeight, lower,
                         commonWeight ? &*commonWeight : nullptr, bool(commonWeight));
    }
    const I bound = squareRoot(squaredUpper(residual)) / I(lower);
    if (!finite(bound)) throw ProofFailed{};
    return bound.hi;
}
Polynomial polynomialPower(const Polynomial &p, int exponent) {
    if (!exponent) return Polynomial(I(1.));
    if (exponent == 1) return p;
    const auto half = polynomialPower(p, exponent / 2);
    auto squared = product(half, half);
    return exponent % 2 ? product(squared, p) : std::move(squared);
}

template<class Q>
std::optional<Q> translated(const Q &parameter, I translation) {
    if (exact(translation, 0)) return {};
    Q local = parameter;
    if constexpr (std::is_same_v<Q, P>) {
        for (I &value : local) value = value + translation;
    } else {
        for (I &value : local.values) value = value + translation;
    }
    return local;
}
double shortestSpan(const std::vector<TargetCell> &cells, const std::vector<double> &knots, Interval domain) {
    double width = infinity;
    for (const auto &cell : cells) {
        const double lo = std::max(domain.lo, knots[std::size_t(cell.span)]);
        const double hi = std::min(domain.hi, knots[std::size_t(cell.span + 1)]);
        // A trim endpoint can use the derivative of a span whose only
        // exposed parameter is that endpoint. Keep refining its active axis.
        width = std::min(width, std::max(0., hi - lo));
    }
    return width;
}
template<class Q>
double cellsUpper(const TargetSurface &target, const VectorPolynomial &actual, const Q &uq, const Q &vq,
                  UVLayout layout, const std::optional<HeightPatch> &offset,
                  bool useScaledBound, Work &work, std::array<double, 2> &periodicSpans) {
    // A closed source rectangle can touch either side of a repeated knot.
    // Query each coordinate independently, then check all candidate pairs.
    const auto &base = target.base;
    const auto uc = target.graphSpans ? std::vector<TargetCell>{{(*target.graphSpans)[0], I(0)}}
        : cells(base.uKnots(), base.uDegree(), base.uPoleCount(), hull(uq), base.uDomain(),
            base.isUPeriodic() ? ParameterWrap::Remainder : ParameterWrap::None);
    const auto vc = target.graphSpans ? std::vector<TargetCell>{{(*target.graphSpans)[1], I(0)}}
        : cells(base.vKnots(), base.vDegree(), base.vPoleCount(), hull(vq), base.vDomain(),
            base.isVPeriodic() ? ParameterWrap::Remainder : ParameterWrap::None);
    if (uc.size() > maxCells / vc.size()) throw ProofFailed{};
    if (layout != UVLayout::Oblique) {
        if (base.isUPeriodic()) periodicSpans[0] = shortestSpan(uc, base.uKnots(), base.uDomain());
        if (base.isVPeriodic()) periodicSpans[1] = shortestSpan(vc, base.vKnots(), base.vDomain());
    }
    const std::size_t support = std::size_t(base.uDegree() + 1) * (base.vDegree() + 1);
    const std::size_t cost = ((support + 15) / 16) * (layout == UVLayout::Oblique ? (offset ? 16 : 4) : 1);
    double upper = 0;
    for (const auto &cu : uc) for (const auto &cv : vc) {
        work.visit(target.rational ? 2 * cost : cost);
        const auto wrappedU = translated(uq, cu.translation), wrappedV = translated(vq, cv.translation);
        const auto &u = wrappedU ? *wrappedU : uq, &v = wrappedV ? *wrappedV : vq;
        const int tu = cu.span, tv = cv.span;
        if (target.rational) {
            upper = std::max(upper, rationalUpper(target, actual, tu, tv, u, v, layout, offset ? &*offset : nullptr));
            continue;
        }
        // T - worldOrigin = M * (base - nativeOrigin). Keep the original
        // pole differences and avoid materializing rounded world poles.
        auto wanted = surfaceOn(base, tu, tv, u, v, target.nativeOrigin, layout);
        placeVectors(wanted, target.placement);
        VectorPolynomial residual;
        for (std::size_t a = 0; a < residual.size(); ++a)
            residual[a] = sum(actual[a], std::move(wanted[a]), true);
        if (offset)
            upper = std::max(upper, normalUpper(residual, target, tu, tv, u, v, layout, *offset, useScaledBound));
        else
            upper = std::max(upper, std::nextafter(std::sqrt(squaredUpper(residual).hi), infinity));
    }
    return upper;
}
struct ProfileBasis {
    const Curve<3> *curve = nullptr;
    std::optional<Interval> trim;
    std::vector<const Transform3 *> placements;
};

ProfileBasis profileBasis(const Curve<3> &curve) {
    ProfileBasis basis;
    basis.curve = &curve;
    for (;;) {
        cancellationPoint();
        if (const auto *trim = dynamic_cast<const TrimmedCurve<3> *>(basis.curve)) {
            if (!basis.trim) basis.trim = trim->domain();
            basis.curve = trim->basis().get();
        } else if (const auto *image = dynamic_cast<const TransformedCurve *>(basis.curve)) {
            if (basis.placements.size() == 32) throw ProofFailed{};
            basis.placements.push_back(&image->transform());
            basis.curve = image->basis().get();
        } else break;
    }
    // The evaluator applies the innermost placement first.
    std::reverse(basis.placements.begin(), basis.placements.end());
    return basis;
}

// The basis outlives every subdivision of this call to proveImage.
struct ProfilePlacement {
    IP nativeOrigin, worldOrigin;
    const std::vector<const Transform3 *> &placements;

    ProfilePlacement(const Vec3 &center, const ProfileBasis &basis)
        : nativeOrigin(point(center)), worldOrigin(nativeOrigin), placements(basis.placements) {
        for (const auto *placement : placements)
            worldOrigin = placedVector(*placement, worldOrigin, point(placement->translationPart()));
    }
};

struct ExtrudedProfile : ProfilePlacement {
    const BSplineCurve<3> &curve;
    IP direction;
    Interval domain;
    bool periodic;
    bool usesCone() const { return true; }
};

const BSplineCurve<3> &splineBasis(const ProfileBasis &profile) {
    const auto *basis = dynamic_cast<const BSplineCurve<3> *>(profile.curve);
    if (!basis) throw Unsupported{};
    if (basis->degree() > maxPolynomialDegree || basis->poles().size() > maxPoles ||
        !knotsValid(basis->knots(), basis->degree(), basis->poleCount())) throw ProofFailed{};
    return *basis;
}

ExtrudedProfile extrudedProfile(const ExtrusionSurface &surface, const ProfileBasis &profile) {
    const auto &basis = splineBasis(profile);
    return {{basis.poles().front(), profile}, basis, point(surface.direction()),
            surface.uDomain(), surface.isUPeriodic()};
}

// Numerator/weight is either the centered curve position or its derivative.
// Enclose each binary64 placement as evaluated by TransformedCurve. For example,
// adding a large translation and subtracting it in the next wrapper need not
// recover a small coordinate. Derivatives go through the linear parts only.
void placeProfile(VectorPolynomial &numerator, I weightRange,
                  const ProfilePlacement &target, bool position, Work &work) {
    IP origin = position ? target.nativeOrigin : IP{};
    for (const auto *placement : target.placements) {
        work.visit(numerator[0].values.size());
        const IP translation = position ? point(placement->translationPart()) : IP{};
        IP input, error;
        for (int i = 0; i < 3; ++i) {
            input[i] = hull(numerator[i]) / weightRange + origin[i];
            if (!finite(input[i])) throw ProofFailed{};
        }
        for (int row = 0; row < 3; ++row) {
            I scale(magnitude(translation[row]));
            int terms = 0;
            bool exactRow = exact(translation[row], 0.);
            for (int col = 0; col < 3; ++col) {
                const double factor = std::abs(placement->matrix(row, col));
                if (factor == 0.) continue;
                ++terms;
                exactRow = exactRow && factor == 1.;
                scale = scale + I(factor) * I(magnitude(input[col]));
            }
            if (terms == 0 || (terms == 1 && exactRow)) continue;
            // Three products, two sums and the optional translation. Eight
            // epsilons enclose their accumulated roundoff, including subnormals.
            const I radius = I(8.) * (scale * I(std::numeric_limits<double>::epsilon())
                + I(std::numeric_limits<double>::denorm_min()));
            if (!finite(scale + radius)) throw ProofFailed{};
            error[row] = {-radius.hi, radius.hi};
        }
        placeVectors(numerator, placement);
        for (int i = 0; i < 3; ++i) {
            if (exact(error[i], 0.)) continue;
            // Add a uniform numerator error on this rectangle. Keeping each
            // component's Bernstein degree also preserves the alignment of
            // vector coefficients for the next placement in the chain.
            const I allowance = error[i] * I(weightRange.hi);
            for (auto &coefficient : numerator[i].values)
                coefficient = coefficient + allowance;
        }
        if (position) origin = placedVector(*placement, origin, translation);
    }
}

struct ProfileJet {
    VectorPolynomial position, tangent; // numerators of C-O and dC/dt
    Polynomial weight;
    I denominator;
};

std::optional<ProfileJet> splineJet(const BSplineCurve<3> &curve, const ProfilePlacement &placement,
                                    int span, const Polynomial &u, bool needTangent, Work &work,
                                    const Polynomial *parameterWeight = nullptr) {
    const auto &knots = curve.knots();
    const int degree = curve.degree(), first = span - degree;
    double gauge = curve.weight(first);
    bool variable = false;
    for (int i = first + 1; i <= span; ++i) {
        variable = variable || curve.weight(i) != curve.weight(first);
        gauge = std::max(gauge, curve.weight(i));
    }
    const auto values = basis(knots, span, u, degree, parameterWeight);
    const auto derivatives = needTangent ? basis(knots, span, u, degree - 1, parameterWeight)
                                         : std::vector<Polynomial>{};
    PolynomialTuple<4> h, dh;
    std::array<I, 4> previous{};
    for (int j = 0; j <= degree; ++j) {
        cancellationPoint();
        const int i = first + j;
        const I w = variable ? I(curve.weight(i)) / I(gauge) : I(1);
        auto pole = point(curve.poles()[i]);
        for (std::size_t k = 0; k < pole.size(); ++k)
            pole[k] = pole[k] - placement.nativeOrigin[k];
        const std::array<I, 4> homogeneous{pole[0] * w, pole[1] * w, pole[2] * w, w};
        I factor;
        if (needTangent && j > 0) factor = I(double(degree)) / (I(knots[i + degree]) - I(knots[i]));
        for (int k = 0; k < (variable ? 4 : 3); ++k) {
            h[k] = sum(std::move(h[k]), scaled(values[j], homogeneous[k]));
            if (needTangent && j > 0)
                dh[k] = sum(std::move(dh[k]), scaled(derivatives[j - 1], (homogeneous[k] - previous[k]) * factor));
        }
        previous = homogeneous;
    }
    if (!variable) h[3] = parameterWeight ? polynomialPower(*parameterWeight, degree) : Polynomial(I(1));
    const auto &w = h[3];
    const I denominator = hull(w);
    if (!finite(denominator)) throw ProofFailed{};
    if (!(denominator.lo > 0)) return {};
    VectorPolynomial position{std::move(h[0]), std::move(h[1]), std::move(h[2])};
    VectorPolynomial tangent;
    if (needTangent) {
        // Tu = (W*H' - H*W')/W^2. Construct its numerator before placing
        // the position, because the evaluator transforms derivatives separately.
        // Composing the degree-(d-1) derivative has one fewer factor
        // of the source weight than the degree-d position. Restore it
        // so the tangent and the extrusion direction share w^2.
        const auto derivativeLift = parameterWeight
            ? polynomialPower(*parameterWeight, variable ? 1 : degree + 1) : Polynomial(I(1.));
        for (int i = 0; i < 3; ++i) {
            auto numerator = variable ? sum(product(w, dh[i]), product(position[i], dh[3]), true) : std::move(dh[i]);
            tangent[i] = parameterWeight ? product(numerator, derivativeLift) : std::move(numerator);
        }
        placeProfile(tangent, denominator * denominator, placement, false, work);
    }
    placeProfile(position, denominator, placement, true, work);
    return ProfileJet{std::move(position), std::move(tangent), std::move(h[3]), denominator};
}

double factoredExtrusionUpper(VectorPolynomial residual, const VectorPolynomial &su, const IP &direction,
                             const Polynomial &directionWeight, const HeightPatch &height,
                             const Polynomial &denominator) {
    const I weight = hull(denominator);
    if (!(weight.lo > 0.) || !finite(weight)) return infinity;
    const VectorPolynomial d{Polynomial(direction[0]), Polynomial(direction[1]), Polynomial(direction[2])};
    const VectorPolynomial sv{scaled(directionWeight, direction[0]), scaled(directionWeight, direction[1]),
                              scaled(directionWeight, direction[2])};
    // Leave the positive weight of the extrusion direction out of the
    // normal polynomial. Restore it in the relative regularity check.
    const auto normal = cross(su, d);
    const double lower = regularNormalLower(su, sv, normal, hull(directionWeight).lo);
    if (lower > 0.) {
        try {
            const double bound = projectedNormalUpper(residual, normal, height, lower);
            if (std::isfinite(bound)) return (I(bound) / I(weight.lo)).hi;
        } catch (const ProofFailed &) {
            // The cone covers the same residual with fewer products.
        }
    }
    return coneUpper(std::move(residual), su, sv, height, Polynomial(I(1.)), weight.lo, &denominator);
}

// Center the original homogeneous poles before composing the curve with U.
double extrusionSpanUpper(const ExtrudedProfile &target, int span, const Polynomial &u,
                          const VectorPolynomial &profileImage, const std::optional<HeightPatch> &offset, Work &work,
                          const Polynomial &axialNumerator, const Polynomial *imageWeight) {
    const auto *sourceWeight = offset && offset->weight ? &*offset->weight : nullptr;
    auto jet = splineJet(target.curve, target, span, u, bool(offset), work, sourceWeight);
    if (!jet) return infinity;
    const auto &w = jet->weight;
    VectorPolynomial residual;
    for (int i = 0; i < 3; ++i) {
        const auto &position = jet->position[i];
        residual[i] = sum(product(profileImage[i], w), imageWeight ? product(position, *imageWeight) : position, true);
    }
    if (!offset) return (squareRoot(squaredUpper(residual)) / I(jet->denominator.lo)).hi;
    const auto w2 = product(w, w);
    if (sourceWeight || imageWeight) {
        // The axial parameter and height share the source denominator.
        // The natural tangents keep the squared weight of the profile.
        auto denominator = sourceWeight ? product(w, *sourceWeight) : w;
        auto axial = product(axialNumerator, w);
        auto height = product(offset->polynomial, w);
        if (imageWeight) {
            denominator = product(denominator, *imageWeight);
            axial = product(axial, *imageWeight);
            height = product(height, *imageWeight);
        }
        for (int i = 0; i < 3; ++i) {
            if (sourceWeight) residual[i] = product(residual[i], *sourceWeight);
            residual[i] = sum(std::move(residual[i]), scaled(axial, target.direction[i]), true);
        }
        const HeightPatch homogeneous{hull(height), std::move(height)};
        return factoredExtrusionUpper(std::move(residual), jet->tangent, target.direction, w2,
                                      homogeneous, denominator);
    }
    VectorPolynomial sv;
    for (int i = 0; i < 3; ++i) sv[i] = scaled(w2, target.direction[i]);
    return coneUpper(std::move(residual), jet->tangent, sv, *offset, w, jet->denominator.lo);
}

double patchUpper(const ExtrudedProfile &target, VectorPolynomial actual, const Mapping &map, Rectangle r,
                  const std::optional<HeightPatch> &offset, bool, Work &work,
                  std::array<double, 2> &periodicSpans, const std::array<Polynomial, 2> *sourceUV = nullptr,
                  const Polynomial *imageWeight = nullptr, ProfileClipRefinement *refinement = nullptr) {
    const auto u = sourceUV ? (*sourceUV)[0] : affineOn(map.uv[0], r);
    const auto v = sourceUV ? (*sourceUV)[1] : affineOn(map.uv[1], r);
    const auto *sourceWeight = offset && offset->weight ? &*offset->weight : nullptr;
    if (sourceWeight) {
        if (!(hull(*sourceWeight).lo > 0.)) return infinity;
    } else if (!imageWeight) {
        for (int i = 0; i < 3; ++i)
            actual[i] = sum(std::move(actual[i]), scaled(v, target.direction[i]), true);
    }
    const auto &curve = target.curve;
    const I ur = sourceWeight ? rationalHull(u, *sourceWeight) : hull(u);
    if (sourceUV && !target.periodic && (!target.domain.contains(ur.lo, wrapTargetParameterSlack)
        || !target.domain.contains(ur.hi, wrapTargetParameterSlack))) return infinity;
    const auto spans = cells(curve.knots(), curve.degree(), curve.poleCount(), ur, target.domain,
        target.periodic ? ParameterWrap::ClampedFloor : ParameterWrap::None);
    if (target.periodic && map.layout != UVLayout::Oblique)
        periodicSpans[0] = shortestSpan(spans, curve.knots(), target.domain);
    double upper = 0.;
    bool visited = false;
    for (const auto &cell : spans) {
        work.visit((1 + curve.degree()) * (u.u && u.v ? 4 : 1));
        std::optional<Polynomial> local;
        if (sourceWeight && !exact(cell.translation, 0.))
            local = sum(u, scaled(*sourceWeight, cell.translation));
        else
            local = translated(u, cell.translation);
        const auto &parameter = local ? *local : u;
        if (!target.periodic && spans.size() > 1) {
            Rectangle active{{0., 1.}, {0., 1.}};
            const auto limits = profileSpanLimits(curve, cell.span, parameter, sourceWeight);
            const auto clipped = [&](const std::optional<Polynomial> &limit) {
                return !limit || (clipPositiveBernsteinAxis(*limit, true, active.u)
                    && clipPositiveBernsteinAxis(*limit, false, active.v));
            };
            if (!clipped(limits[0]) || !clipped(limits[1])) continue;
            const auto restrict = [&](const Polynomial &p) { return restrictPolynomial(p, active); };
            const VectorPolynomial position{restrict(actual[0]), restrict(actual[1]), restrict(actual[2])};
            const auto weight = imageWeight ? std::optional<Polynomial>{restrict(*imageWeight)} : std::nullopt;
            const auto height = offset ? std::optional<HeightPatch>{HeightPatch{offset->range,
                restrict(offset->polynomial),
                sourceWeight ? std::optional<Polynomial>{restrict(*sourceWeight)} : std::nullopt}} : std::nullopt;
            const double value = extrusionSpanUpper(target, cell.span, restrict(parameter), position, height, work,
                                                    restrict(v), weight ? &*weight : nullptr);
            if (refinement && value > refinement->budget) measureOutsideSpanVariation(limits, active, *refinement);
            upper = std::max(upper, value);
        } else {
            upper = std::max(upper, extrusionSpanUpper(target, cell.span, parameter, actual, offset, work, v, imageWeight));
        }
        visited = true;
    }
    if (!visited) throw ProofFailed{};
    return upper;
}

struct AngularExtrusion : ProfilePlacement {
    IP cosineAxis, sineAxis, direction;
    std::optional<Interval> trim;
    bool repeatTrim;
    bool usesCone() const { return false; }
};

// In the original parameter the meridian is either O + t X or
// O + cos(t) X + sin(t) Y. The axes retain their physical lengths.
struct AnalyticProfile {
    Vec3 center;
    IP x, y;
    bool linear;
};

AnalyticProfile conicProfile(const Vec3 &center, const Vec3 &x, double a, const Vec3 &y, double b) {
    AnalyticProfile profile{center, point(x), point(y), false};
    for (int i = 0; i < 3; ++i) {
        profile.x[i] = profile.x[i] * I(a);
        profile.y[i] = profile.y[i] * I(b);
    }
    return profile;
}

std::optional<AnalyticProfile> analyticProfile(const Curve<3> *curve) {
    if (const auto *line = dynamic_cast<const Line<3> *>(curve))
        return AnalyticProfile{line->origin(), point(line->direction()), {}, true};
    if (const auto *circle = dynamic_cast<const Circle<3> *>(curve))
        return conicProfile(circle->center(), circle->xAxis(), circle->radius(), circle->yAxis(), circle->radius());
    if (const auto *ellipse = dynamic_cast<const Ellipse<3> *>(curve))
        return conicProfile(ellipse->center(), ellipse->xAxis(), ellipse->xRadius(), ellipse->yAxis(), ellipse->yRadius());
    return {};
}

std::optional<AngularExtrusion> angularExtrusion(const Surface &surface, const ProfileBasis &basis) {
    if (const auto *cylinder = dynamic_cast<const CylindricalSurface *>(&surface)) {
        const auto &f = cylinder->frame();
        const auto p = conicProfile(f.origin(), f.xDir(), cylinder->radius(), f.yDir(), cylinder->radius());
        return AngularExtrusion{{p.center, basis}, p.x, p.y, point(f.zDir()), {}, false};
    }
    const auto *extrusion = dynamic_cast<const ExtrusionSurface *>(&surface);
    if (!extrusion) return {};
    const auto p = analyticProfile(basis.curve);
    if (!p || p->linear) return {};
    return AngularExtrusion{{p->center, basis}, p->x, p->y, point(extrusion->direction()),
        basis.trim, basis.trim && extrusion->isUPeriodic()};
}

struct AngularSeries {
    Polynomial sine, cosine;
    Polynomial weight, linearLift;
};

std::optional<AngularSeries> angularSeries(const Polynomial &u, Work &work,
                                          int order = 3, const Polynomial *sourceWeight = nullptr) {
    const I angles = sourceWeight ? rationalHull(u, *sourceWeight) : hull(u);
    if (!finite(angles)) throw ProofFailed{};
    const double center = .5 * angles.lo + .5 * angles.hi;
    const auto delta = sum(u, sourceWeight ? scaled(*sourceWeight, I(center)) : Polynomial(I(center)), true);
    const I width(magnitude(sourceWeight ? rationalHull(delta, *sourceWeight) : hull(delta)));
    if (width.hi > 1.) return {};
    const auto phase = boundedSineCosine(I(center));
    if (!phase) throw ProofFailed{};
    // Taylor in the original angle, including across multiples of 2*pi.
    // Every derivative of sin/cos has magnitude at most one.
    const I width2 = width * width;
    I tail = width2 / I(2.);
    Polynomial quadratic, cubic;
    if (order >= 2) {
        quadratic = product(delta, delta);
        tail = width2 * width / I(6.);
    }
    if (order == 3) {
        cubic = product(quadratic, delta);
        tail = width2 * width2 / I(24.);
    }
    // When u = A/W, delta represents A - center*W. Lift every
    // Taylor term and the outward remainder to the common power W^order.
    const Polynomial one(I(1.));
    const auto &w = sourceWeight ? *sourceWeight : one;
    auto linearLift = polynomialPower(w, order - 1);
    auto weight = product(linearLift, w);
    const auto linear = product(delta, linearLift);
    if (order == 3 && sourceWeight) quadratic = product(quadratic, w);
    const auto series = [&](I value, I derivative) {
        auto p = sum(scaled(weight, value + I(-tail.hi, tail.hi)), scaled(linear, derivative));
        if (order >= 2) p = sum(std::move(p), scaled(quadratic, value / I(2.)), true);
        if (order == 3) p = sum(std::move(p), scaled(cubic, derivative / I(6.)), true);
        return p;
    };
    auto sine = series(phase->first, phase->second);
    auto cosine = series(phase->second, I(0) - phase->first);
    work.visit(sine.values.size());
    return AngularSeries{std::move(sine), std::move(cosine), std::move(weight), std::move(linearLift)};
}

Polynomial roundoff(I scale, double operations = 8.) {
    const I radius = I(operations) * (scale * I(std::numeric_limits<double>::epsilon())
        + I(std::numeric_limits<double>::denorm_min()));
    if (!finite(scale + radius)) throw ProofFailed{};
    return Polynomial(I(-radius.hi, radius.hi));
}

double angularResidual(const VectorPolynomial &residual, const VectorPolynomial &su, const VectorPolynomial &sv,
                       const std::optional<HeightPatch> &offset, bool useScaledBound, UVLayout layout) {
    // The public wrap evaluates the normal even when height is zero.
    if (!offset) return regularNormalLower(su, sv, cross(su, sv)) > 0.
        ? squareRoot(squaredUpper(residual)).hi : infinity;
    return polynomialNormalUpper(residual, su, sv, *offset, useScaledBound, layout);
}

std::array<int, 2> imageDegrees(const VectorPolynomial &image) {
    return {std::max({image[0].u, image[1].u, image[2].u}),
            std::max({image[0].v, image[1].v, image[2].v})};
}

double angularPatchUpper(const AngularExtrusion &target, VectorPolynomial residual, const Polynomial &u,
                         const Polynomial &v, const std::optional<HeightPatch> &offset,
                         bool useScaledBound, UVLayout layout, Work &work, const Polynomial *imageWeight) {
    const auto *sourceWeight = offset && offset->weight ? &*offset->weight : nullptr;
    int order = 3;
    if (sourceWeight || imageWeight) {
        // The position and factored normal each carry the angular order.
        // Cross-multiplication adds the degree of the image numerator or weight.
        const auto [pu, pv] = imageDegrees(residual);
        const auto fits = [&](int a, int b, int source, int height, int degree) {
            const int angular = order * std::max(a, source);
            const int lift = (order - 1) * source;
            return degree + std::max({angular, b + lift, height + lift}) + angular <= maxPolynomialDegree;
        };
        const int hu = offset ? offset->polynomial.u : 0, hv = offset ? offset->polynomial.v : 0;
        const int wu = sourceWeight ? sourceWeight->u : 0, wv = sourceWeight ? sourceWeight->v : 0;
        while (order > 1 && (!fits(u.u, v.u, wu, hu, pu) || !fits(u.v, v.v, wv, hv, pv)))
            --order;
    }
    const auto phase = angularSeries(u, work, order, sourceWeight);
    if (!phase) return infinity;
    const auto &[sine, cosine, weight, linearLift] = *phase;
    const I weightRange = hull(weight);
    if (!(weightRange.lo > 0.) || !finite(weightRange)) return infinity;
    VectorPolynomial radial, su, sv;
    const I axialRange(magnitude(sourceWeight ? rationalHull(v, *sourceWeight) : hull(v)));
    const auto axial = product(v, linearLift);
    for (int i = 0; i < 3; ++i) {
        const I x = target.cosineAxis[i], y = target.sineAxis[i], d = target.direction[i];
        const I axes = I(magnitude(x)) + I(magnitude(y));
        radial[i] = sum(sum(scaled(cosine, x), scaled(sine, y)),
                        product(weight, roundoff(axes + I(magnitude(target.nativeOrigin[i])))));
        su[i] = sum(sum(scaled(cosine, y), scaled(sine, x), true), product(weight, roundoff(axes)));
        sv[i] = Polynomial(d);
    }
    // Only the generator is placed. Its tangent and the unchanged world
    // extrusion direction determine the natural normal, including reflections.
    placeProfile(radial, weightRange, target, true, work);
    placeProfile(su, weightRange, target, false, work);
    for (int i = 0; i < 3; ++i) {
        const I d = target.direction[i];
        const I scale = I(magnitude(target.worldOrigin[i])) + I(magnitude(hull(radial[i]) / weightRange))
            + axialRange * I(magnitude(d));
        if (sourceWeight) residual[i] = product(residual[i], weight);
        auto wanted = sum(std::move(radial[i]), scaled(axial, d));
        auto rounding = product(weight, roundoff(scale));
        if (imageWeight) {
            wanted = product(wanted, *imageWeight);
            rounding = product(rounding, *imageWeight);
        }
        residual[i] = sum(std::move(residual[i]), std::move(wanted), true);
        residual[i] = sum(std::move(residual[i]), std::move(rounding));
    }
    if (sourceWeight || imageWeight) {
        auto h = offset ? product(offset->polynomial, linearLift) : Polynomial(I(0.));
        const auto combined = imageWeight ? std::optional<Polynomial>{product(weight, *imageWeight)} : std::nullopt;
        if (imageWeight) h = product(h, *imageWeight);
        const HeightPatch homogeneous{hull(h), std::move(h)};
        return factoredExtrusionUpper(std::move(residual), su, target.direction, weight, homogeneous,
                                      combined ? *combined : weight);
    }
    return angularResidual(residual, su, sv, offset, useScaledBound, layout);
}

double patchUpper(const AngularExtrusion &target, const VectorPolynomial &actual, const Mapping &map, Rectangle r,
                  const std::optional<HeightPatch> &offset, bool useScaledBound, Work &work,
                  std::array<double, 2> &periodicSpans, const std::array<Polynomial, 2> *sourceUV = nullptr,
                  const Polynomial *imageWeight = nullptr) {
    const auto u = sourceUV ? (*sourceUV)[0] : affineOn(map.uv[0], r);
    const auto v = sourceUV ? (*sourceUV)[1] : affineOn(map.uv[1], r);
    periodicSpans[0] = .25;
    const auto *sourceWeight = offset && offset->weight ? &*offset->weight : nullptr;
    if (sourceWeight && !(hull(*sourceWeight).lo > 0.)) return infinity;
    const I angles = sourceWeight ? rationalHull(u, *sourceWeight) : hull(u);
    if (!finite(angles)) throw ProofFailed{};
    if (!target.repeatTrim) {
        if (target.trim && (!target.trim->contains(angles.lo, wrapTargetParameterSlack)
            || !target.trim->contains(angles.hi, wrapTargetParameterSlack))) {
            if (sourceUV) return infinity;
            throw ProofFailed{};
        }
        return angularPatchUpper(target, actual, u, v, offset, useScaledBound, map.layout, work, imageWeight);
    }
    // Closure within linear resolution can give a trimmed conic a period
    // different from 2*pi. Use the same reduction as a closed spline profile.
    periodicSpans[0] = std::min(periodicSpans[0], target.trim->length());
    double upper = 0.;
    forEachPeriodTranslation(angles, *target.trim, ParameterWrap::ClampedFloor, [&](I translation) {
        const auto local = sourceWeight ? std::optional<Polynomial>{sum(u, scaled(*sourceWeight, translation))}
                                        : translated(u, translation);
        upper = std::max(upper, angularPatchUpper(target, actual, local ? *local : u, v, offset,
                                                   useScaledBound, map.layout, work, imageWeight));
    });
    return upper;
}

// The correlated residual can multiply position by a cross product of
// the natural tangents. For nonlinear UVs lower the Taylor order before
// composing if those products would exceed the Bernstein degree limit.
// A zero meridian degree denotes a second angle. The remainder remains
// outward at every order, and subdivision can tighten it.
enum class RotationNormal { FromTangents, Canonical, RotatedMeridian };

int rotationTaylorOrder(const Polynomial &u, const Polynomial &v, const VectorPolynomial &image,
                        int meridianDegree, RotationNormal normalForm) {
    const auto [pu, pv] = imageDegrees(image);
    for (int order = 3; order > 1; --order) {
        const auto fits = [&](int a, int b, int degree) {
            const int position = order * a + (meridianDegree ? meridianDegree : order) * b;
            int normal = 2 * position;
            if (normalForm == RotationNormal::Canonical) normal = position;
            if (normalForm == RotationNormal::RotatedMeridian)
                normal = order * a + (meridianDegree ? 2 * meridianDegree - 1 : 2 * order) * b;
            return std::max(degree, position) + normal <= maxPolynomialDegree;
        };
        if (fits(u.u, v.u, pu) && fits(u.v, v.v, pv)) return order;
    }
    return 1;
}

// For a homogeneous residual, the image term is lifted to the position weight.
// A spline jet shares the square of the meridian weight for its tangents.
int rationalRotationOrder(const Polynomial &u, const Polynomial &v, const VectorPolynomial &image,
                          int meridianDegree, bool squaredMeridianWeight, bool rotateNormal) {
    const auto [pu, pv] = imageDegrees(image);
    for (int order = 3; order > 1; --order) {
        const auto fits = [&](int a, int b, int degree) {
            const int meridian = (meridianDegree ? meridianDegree : order) * b;
            const int tangent = squaredMeridianWeight ? 2 * meridian : meridian;
            const int azimuth = order * a;
            const int normal = rotateNormal ? azimuth + meridian + tangent : 2 * (azimuth + tangent);
            return degree + azimuth + meridian + normal <= maxPolynomialDegree;
        };
        if (fits(u.u, v.u, pu) && fits(u.v, v.v, pv)) return order;
    }
    return 1;
}

struct RevolvedMeridian {
    IP worldOrigin, axis;
    ProfilePlacement placement;
    AnalyticProfile profile;
    std::optional<Interval> trim;
    bool usesCone() const { return false; }
};

// Rotate the value and the meridian derivative just as RevolutionSurface
// does. The angular derivative has no component parallel to the axis.
VectorPolynomial rotateMeridian(const VectorPolynomial &w, const IP &axis, const AngularSeries &phase,
                                const IP &axisOrigin, VectorPolynomial *angularDerivative) {
    const auto height = projection(w, axis);
    const VectorPolynomial a{Polynomial(axis[0]), Polynomial(axis[1]), Polynomial(axis[2])};
    const auto side = cross(a, w);
    I scale;
    for (const auto &component : w) scale = scale + I(magnitude(hull(component)));
    VectorPolynomial out;
    for (int i = 0; i < 3; ++i) {
        const auto parallel = scaled(height, axis[i]);
        const auto perpendicular = sum(w[i], parallel, true);
        out[i] = sum(sum(product(phase.cosine, perpendicular), product(phase.sine, side[i])),
                     product(phase.weight, parallel));
        // Roundoff of projection, cross product, rotation, and final recentering.
        out[i] = sum(std::move(out[i]), product(phase.weight, roundoff(scale + I(magnitude(axisOrigin[i])), 64.)));
        if (angularDerivative) {
            auto du = sum(product(phase.cosine, side[i]), product(phase.sine, perpendicular), true);
            (*angularDerivative)[i] = sum(std::move(du), product(phase.weight, roundoff(scale, 64.)));
        }
    }
    return out;
}

// The position is centered on the generating curve. Change the center to
// the rotation axis in homogeneous coordinates before rotating it. Both
// natural tangents must have the same scale for the regularity test.
double revolvedResidual(ProfileJet &jet, const IP &center, const IP &axisOrigin, const IP &axis,
                        const AngularSeries &phase, VectorPolynomial residual,
                        const std::optional<HeightPatch> &offset, bool squaredMeridianWeight, bool useScaledBound,
                        UVLayout layout, bool rotateNormal, const Polynomial *imageWeight) {
    const auto &w = jet.weight;
    const bool weightedResidual = (offset && offset->weight) || imageWeight;
    IP originScale;
    for (int i = 0; i < 3; ++i) {
        auto &p = jet.position[i];
        p = sum(std::move(p), scaled(w, center[i] - axisOrigin[i]));
        const auto differenceError = roundoff(I(magnitude(hull(p))));
        p = sum(std::move(p), differenceError);
        originScale[i] = axisOrigin[i] * I(jet.denominator.hi);
    }
    VectorPolynomial su;
    const auto position = rotateMeridian(jet.position, axis, phase, originScale, &su);
    const auto sv = rotateMeridian(jet.tangent, axis, phase, {}, nullptr);
    const auto weight = product(w, phase.weight);
    const auto combined = imageWeight ? std::optional<Polynomial>{product(weight, *imageWeight)} : std::nullopt;
    const auto &commonWeight = combined ? *combined : weight;
    const I denominator = hull(commonWeight);
    if (!(denominator.lo > 0.) || !finite(denominator)) return infinity;
    for (int i = 0; i < 3; ++i) {
        if (weightedResidual || squaredMeridianWeight) residual[i] = product(residual[i], weight);
        if (squaredMeridianWeight) su[i] = product(su[i], w);
        residual[i] = sum(std::move(residual[i]), imageWeight ? product(position[i], *imageWeight) : position[i], true);
    }
    std::optional<HeightPatch> homogeneous;
    if (weightedResidual && offset) {
        auto numerator = product(offset->polynomial, product(w, phase.linearLift));
        if (imageWeight) numerator = product(numerator, *imageWeight);
        homogeneous = HeightPatch{hull(numerator), std::move(numerator)};
    }
    if (rotateNormal && offset) {
        // For an exactly unit axis, rotating the meridian cross product
        // gives the natural normal. This uses only one angular factor.
        const auto projected = [&] {
            const VectorPolynomial axisVector{Polynomial(axis[0]), Polynomial(axis[1]), Polynomial(axis[2])};
            const auto nativeNormal = cross(cross(axisVector, jet.position), jet.tangent);
            const auto c = rotateMeridian(nativeNormal, axis, phase, {}, nullptr);
            // The cross product of the scaled tangents has one extra
            // angular weight, and a meridian weight for a squared jet.
            const I scale = hull(phase.weight) * (squaredMeridianWeight ? jet.denominator : I(1.));
            const double lower = regularNormalLower(su, sv, c, scale.lo);
            return lower > 0. ? projectedNormalUpper(residual, c, homogeneous ? *homogeneous : *offset, lower)
                              : infinity;
        };
        if (!weightedResidual) return projected();
        try {
            const double bound = projected();
            if (std::isfinite(bound)) return (I(bound) / I(denominator.lo)).hi;
        } catch (const ProofFailed &) {
            // The cone uses hulls in place of the high-degree normal products.
        }
    }
    if (homogeneous)
        return coneUpper(std::move(residual), su, sv, *homogeneous, Polynomial(I(1.)), denominator.lo, &commonWeight,
                         !rotateNormal);
    if (!squaredMeridianWeight) return angularResidual(residual, su, sv, offset, useScaledBound, layout);
    if (offset) return coneUpper(std::move(residual), su, sv, *offset, w, jet.denominator.lo);
    IP direction;
    I chord;
    if (!normalCone(su, sv, direction, chord)) return infinity;
    return (squareRoot(squaredUpper(residual)) / I(jet.denominator.lo)).hi;
}

double patchUpper(const RevolvedMeridian &target, VectorPolynomial residual, const Mapping &map, Rectangle r,
                  const std::optional<HeightPatch> &offset, bool useScaledBound, Work &work,
                  std::array<double, 2> &periodicSpans, const std::array<Polynomial, 2> *sourceUV = nullptr,
                  const Polynomial *imageWeight = nullptr) {
    const auto u = sourceUV ? (*sourceUV)[0] : affineOn(map.uv[0], r);
    const auto v = sourceUV ? (*sourceUV)[1] : affineOn(map.uv[1], r);
    const auto *sourceWeight = offset && offset->weight ? &*offset->weight : nullptr;
    const I vr = sourceWeight ? rationalHull(v, *sourceWeight) : hull(v);
    if (target.trim && (!target.trim->contains(vr.lo, wrapTargetParameterSlack)
        || !target.trim->contains(vr.hi, wrapTargetParameterSlack))) {
        if (sourceUV) return infinity;
        throw ProofFailed{};
    }
    periodicSpans[0] = .25;
    const bool rotateNormal = sourceUV && exact(scalar(target.axis, target.axis), 1.);
    const auto form = rotateNormal ? RotationNormal::RotatedMeridian : RotationNormal::FromTangents;
    const int degree = target.profile.linear ? 1 : 0;
    const int order = (sourceWeight || imageWeight) ? rationalRotationOrder(u, v, residual, degree, false, rotateNormal)
        : sourceUV ? rotationTaylorOrder(u, v, residual, degree, form) : 3;
    const auto angle = angularSeries(u, work, order, sourceWeight);
    if (!angle) return infinity;
    std::optional<AngularSeries> meridianAngle;
    if (!target.profile.linear) {
        periodicSpans[1] = .25;
        meridianAngle = angularSeries(v, work, order, sourceWeight);
        if (!meridianAngle) return infinity;
    }
    const Polynomial one(I(1.));
    const auto &weight = meridianAngle ? meridianAngle->weight : sourceWeight ? *sourceWeight : one;
    const I denominator = hull(weight);
    if (!(denominator.lo > 0.) || !finite(denominator)) return infinity;
    ProfileJet jet{{}, {}, weight, denominator};
    auto &w = jet.position;
    auto &dv = jet.tangent;
    for (int i = 0; i < 3; ++i) {
        const I x = target.profile.x[i], y = target.profile.y[i];
        I scale;
        if (meridianAngle) {
            const auto &sine = meridianAngle->sine;
            const auto &cosine = meridianAngle->cosine;
            w[i] = sum(scaled(cosine, x), scaled(sine, y));
            scale = I(magnitude(x)) + I(magnitude(y));
            dv[i] = sum(sum(scaled(cosine, y), scaled(sine, x), true), product(weight, roundoff(scale)));
        } else {
            w[i] = scaled(v, x);
            scale = I(magnitude(vr)) * I(magnitude(x));
            dv[i] = scaled(weight, x);
        }
        w[i] = sum(std::move(w[i]), product(weight, roundoff(scale + I(magnitude(target.placement.nativeOrigin[i])))));
    }
    placeProfile(w, denominator, target.placement, true, work);
    placeProfile(dv, denominator, target.placement, false, work);
    return revolvedResidual(jet, target.placement.worldOrigin, target.worldOrigin, target.axis, *angle,
                            std::move(residual), offset, false, useScaledBound, map.layout, rotateNormal, imageWeight);
}

struct RevolvedSpline {
    IP worldOrigin, axis;
    ProfilePlacement placement;
    const BSplineCurve<3> &curve;
    Interval domain;
    bool usesCone() const { return curve.isRational() || curve.degree() > 3; }
};

double patchUpper(const RevolvedSpline &target, const VectorPolynomial &actual, const Mapping &map, Rectangle r,
                  const std::optional<HeightPatch> &offset, bool useScaledBound, Work &work,
                  std::array<double, 2> &periodicSpans, const std::array<Polynomial, 2> *sourceUV = nullptr,
                  const Polynomial *imageWeight = nullptr) {
    const auto u = sourceUV ? (*sourceUV)[0] : affineOn(map.uv[0], r);
    const auto v = sourceUV ? (*sourceUV)[1] : affineOn(map.uv[1], r);
    periodicSpans[0] = .25;
    const auto &curve = target.curve;
    const auto *sourceWeight = offset && offset->weight ? &*offset->weight : nullptr;
    const bool squaredMeridianWeight = sourceWeight || target.usesCone();
    const bool rotateNormal = sourceUV && (sourceWeight || imageWeight || !squaredMeridianWeight)
        && exact(scalar(target.axis, target.axis), 1.);
    const auto form = rotateNormal ? RotationNormal::RotatedMeridian : RotationNormal::FromTangents;
    const int order = (sourceWeight || imageWeight)
        ? rationalRotationOrder(u, v, actual, curve.degree(), squaredMeridianWeight, rotateNormal)
        : sourceUV ? rotationTaylorOrder(u, v, actual, curve.degree(), form) : 3;
    const auto phase = angularSeries(u, work, order, sourceWeight);
    if (!phase) return infinity;
    const I vr = sourceWeight ? rationalHull(v, *sourceWeight) : hull(v);
    if (sourceUV && (!target.domain.contains(vr.lo, wrapTargetParameterSlack)
        || !target.domain.contains(vr.hi, wrapTargetParameterSlack))) return infinity;
    const auto spans = cells(curve.knots(), curve.degree(), curve.poleCount(), vr,
        target.domain, ParameterWrap::None);
    periodicSpans[1] = shortestSpan(spans, curve.knots(), target.domain);
    double upper = 0.;
    for (const auto &cell : spans) {
        work.visit((curve.degree() + 1) * (v.u && v.v ? 4 : 1));
        auto jet = splineJet(curve, target.placement, cell.span, v, true, work, sourceWeight);
        if (!jet) return infinity;
        upper = std::max(upper, revolvedResidual(*jet, target.placement.worldOrigin, target.worldOrigin,
            target.axis, *phase, actual, offset, squaredMeridianWeight, useScaledBound, map.layout, rotateNormal,
            imageWeight));
    }
    return upper;
}

// The canonical faces emitted by makeRevolution keep the axes of their
// stored frame. Radius is signed on the other side of a cone or spindle torus.
struct CanonicalRevolution {
    const Frame3 &frame;
    IP worldOrigin;
    double baseRadius, minorRadius;
    std::optional<double> semiAngle;
    std::optional<Interval> latitude;
    bool usesCone() const { return false; }
};
std::optional<CanonicalRevolution> canonicalRevolution(const Surface &surface) {
    if (const auto *cone = dynamic_cast<const ConicalSurface *>(&surface))
        return CanonicalRevolution{cone->frame(), point(cone->frame().origin()), cone->referenceRadius(),
            0., cone->semiAngle(), {}};
    if (const auto *sphere = dynamic_cast<const SphericalSurface *>(&surface))
        return CanonicalRevolution{sphere->frame(), point(sphere->frame().origin()), 0.,
            sphere->radius(), {}, sphere->vDomain()};
    if (const auto *torus = dynamic_cast<const ToroidalSurface *>(&surface))
        return CanonicalRevolution{torus->frame(), point(torus->frame().origin()), torus->majorRadius(),
            torus->minorRadius(), {}, {}};
    return {};
}

double patchUpper(const CanonicalRevolution &target, VectorPolynomial residual, const Mapping &map, Rectangle r,
                  const std::optional<HeightPatch> &offset, bool useScaledBound, Work &work,
                  std::array<double, 2> &periodicSpans, const std::array<Polynomial, 2> *sourceUV = nullptr,
                  const Polynomial *imageWeight = nullptr) {
    const auto u = sourceUV ? (*sourceUV)[0] : affineOn(map.uv[0], r);
    const auto v = sourceUV ? (*sourceUV)[1] : affineOn(map.uv[1], r);
    const auto *sourceWeight = offset && offset->weight ? &*offset->weight : nullptr;
    const I vr = sourceWeight ? rationalHull(v, *sourceWeight) : hull(v);
    if (target.latitude && (!target.latitude->contains(vr.lo, wrapTargetParameterSlack)
        || !target.latitude->contains(vr.hi, wrapTargetParameterSlack))) {
        if (sourceUV) return infinity;
        throw ProofFailed{};
    }
    periodicSpans[0] = .25;
    int order = sourceUV ? rotationTaylorOrder(u, v, residual, target.semiAngle ? 1 : 0, RotationNormal::Canonical) : 3;
    if (sourceWeight || imageWeight) {
        // The residual and the factored normal carry the product of
        // the angular and meridian weights. Allow for the actual image degree.
        const auto [pu, pv] = imageDegrees(residual);
        const auto fits = [&](int a, int b, int imageDegree) {
            const int position = order * a + (target.semiAngle ? 1 : order) * b;
            return imageDegree + 2 * position <= maxCanonicalProjectionDegree;
        };
        while (order > 1 && (!fits(u.u, v.u, pu) || !fits(u.v, v.v, pv))) --order;
    }
    const auto phase = angularSeries(u, work, order, sourceWeight);
    if (!phase) return infinity;
    const auto &angularWeight = phase->weight;
    Polynomial dr, dz, z, radius, meridianWeight(I(1.));
    I scale, derivativeScale;
    if (target.semiAngle) {
        const auto slope = boundedSineCosine(I(*target.semiAngle));
        if (!slope) throw ProofFailed{};
        const auto &[sa, ca] = *slope;
        if (sourceWeight) meridianWeight = *sourceWeight;
        dr = scaled(meridianWeight, sa);
        dz = scaled(meridianWeight, ca);
        radius = sum(scaled(meridianWeight, I(target.baseRadius)), scaled(v, sa));
        z = scaled(v, ca);
        scale = I(target.baseRadius) + I(magnitude(vr));
        derivativeScale = I(1);
    } else {
        periodicSpans[1] = .25;
        const auto meridian = angularSeries(v, work, order, sourceWeight);
        if (!meridian) return infinity;
        const I minor(target.minorRadius);
        dz = scaled(meridian->cosine, minor);
        z = scaled(meridian->sine, minor);
        meridianWeight = meridian->weight;
        radius = sum(scaled(meridianWeight, I(target.baseRadius)), dz);
        dr = scaled(z, I(-1));
        scale = I(target.baseRadius) + minor;
        derivativeScale = minor;
    }
    // The radius, height and meridian derivatives carry the meridian
    // weight. Position and both natural tangents carry the product.
    const auto weight = product(angularWeight, meridianWeight);
    const I denominator = hull(weight);
    if (!(denominator.lo > 0.) || !finite(denominator)) return infinity;
    const auto axial = product(z, angularWeight);
    const auto axialDerivative = product(dz, angularWeight);
    const auto &f = target.frame;
    VectorPolynomial su, sv, azimuth;
    for (int i = 0; i < 3; ++i) {
        const I x(f.xDir()[i]), y(f.yDir()[i]), axis(f.zDir()[i]);
        const auto radial = sum(scaled(phase->cosine, x), scaled(phase->sine, y));
        const auto tangent = sum(scaled(phase->cosine, y), scaled(phase->sine, x), true);
        if (sourceUV) azimuth[i] = tangent;
        if (sourceWeight) residual[i] = product(residual[i], weight);
        auto wanted = sum(product(radius, radial), scaled(axial, axis));
        auto rounding = product(weight, roundoff(scale + I(magnitude(target.worldOrigin[i])), 16.));
        if (imageWeight) {
            wanted = product(wanted, *imageWeight);
            rounding = product(rounding, *imageWeight);
        }
        residual[i] = sum(std::move(residual[i]), std::move(wanted), true);
        residual[i] = sum(std::move(residual[i]), std::move(rounding));
        su[i] = sum(product(radius, tangent), product(weight, roundoff(scale, 16.)));
        sv[i] = sum(sum(product(radial, dr), scaled(axialDerivative, axis)),
                    product(weight, roundoff(derivativeScale, 16.)));
    }
    if (sourceUV && offset) {
        const I radiusRange = hull(radius);
        if (!strictSign(radiusRange)) return infinity;
        const auto constantVector = [](const Vec3 &vector) {
            return VectorPolynomial{Polynomial(I(vector.x())), Polynomial(I(vector.y())), Polynomial(I(vector.z()))};
        };
        auto c = cross(azimuth, constantVector(f.zDir()));
        const auto xy = cross(constantVector(f.xDir()), constantVector(f.yDir()));
        // If T and R are the azimuth tangent and radial direction, then
        // T cross R = -X cross Y, even for rounded frame coefficients.
        // Su cross Sv = radius * (dz * T cross Z - dr * X cross Y).
        // With homogeneous tangents, the factored cross product carries
        // one copy of the combined weight instead of two. The signed
        // radius numerator times the azimuth weight restores the scale.
        const auto radialDerivative = product(dr, angularWeight);
        const bool positiveRadius = radiusRange.lo > 0.;
        for (int k = 0; k < 3; ++k)
            c[k] = scaled(sum(product(dz, c[k]), product(radialDerivative, xy[k]), true), I(positiveRadius ? 1. : -1.));
        const I crossScale = I(positiveRadius ? radiusRange.lo : -radiusRange.hi) * I(hull(angularWeight).lo);
        const double lower = regularNormalLower(su, sv, c, crossScale.lo);
        if (!(lower > 0.)) return infinity;
        if (!sourceWeight && !imageWeight) return projectedNormalUpper(residual, c, *offset, lower);
        auto h = product(offset->polynomial, product(phase->linearLift, meridianWeight));
        const I common = imageWeight ? hull(product(weight, *imageWeight)) : denominator;
        if (!finite(common) || !(common.lo > 0.)) return infinity;
        if (imageWeight) h = product(h, *imageWeight);
        const I heightRange = hull(h);
        // Two quartic angle numerators at Taylor order one give a degree-eight
        // normal and common weight. A quintic image adds five to the residual
        // degree. Only the final correlated normal projection needs degree 21.
        const double bound = projectedNormalUpper(residual, c, heightRange, h, lower,
            [](const Polynomial &a, const Polynomial &b) { return product<maxCanonicalProjectionDegree>(a, b); });
        return std::isfinite(bound) ? (I(bound) / I(common.lo)).hi : infinity;
    }
    return angularResidual(residual, su, sv, offset, useScaledBound, map.layout);
}

std::array<bool, 2> targetAxesAlongU(UVLayout layout) {
    return {layout == UVLayout::Direct || layout == UVLayout::DiagonalU,
            layout == UVLayout::Swapped || layout == UVLayout::DiagonalU};
}
bool hasNonlinearProjection(const Mapping &map) {
    return map.sourceGraph && (!exact(map.sourceGraph->zUV[0], 0.) || !exact(map.sourceGraph->zUV[1], 0.));
}

Polynomial graphUVOn(const Mapping &map, int axis, Rectangle r) {
    auto uv = affineOn(map.uv[axis], r);
    if (!exact(map.sourceGraph->zUV[axis], 0.))
        uv = sum(std::move(uv), scaled(graphZOn(*map.sourceGraph, P{I(r.u.lo), I(r.u.hi)},
            P{I(r.v.lo), I(r.v.hi)}), map.sourceGraph->zUV[axis]));
    return uv;
}

double patchUpper(const TargetSurface &target, const VectorPolynomial &actual, const Mapping &mapping, Rectangle r,
                  const std::optional<HeightPatch> &offset, bool useScaledBound, Work &work,
                  std::array<double, 2> &periodicSpans) {
    const auto &map = mapping.uv;
    const auto layout = mapping.layout;
    const auto alongU = targetAxesAlongU(layout);
    if (hasNonlinearProjection(mapping))
        return cellsUpper(target, actual, graphUVOn(mapping, 0, r), graphUVOn(mapping, 1, r),
                          layout, offset, useScaledBound, work, periodicSpans);
    return layout == UVLayout::Oblique
        ? cellsUpper(target, actual, affineOn(map[0], r), affineOn(map[1], r),
              layout, offset, useScaledBound, work, periodicSpans)
        : cellsUpper(target, actual, affineAlong(map[0], r, alongU[0]), affineAlong(map[1], r, alongU[1]),
              layout, offset, useScaledBound, work, periodicSpans);
}
struct ProjectedCell {
    std::array<Interval, 2> domains;
    bool canReject;
};
struct ProjectedResidualExceeded {};

I signedQuotient(I numerator, I denominator) {
    return denominator.lo > 0 ? numerator / denominator
        : (I(0) - numerator) / (I(0) - denominator);
}

bool intersectProjectedRange(Interval &range, I projection) {
    // An unusable inverse contributes no restriction to the forward proof.
    if (finite(projection)) {
        range = {std::max(range.lo, projection.lo), std::min(range.hi, projection.hi)};
    }
    return range.lo <= range.hi;
}

void encloseDegenerateInterval(Interval &range, Interval within) {
    if (range.lo != range.hi) return;
    range.lo = std::max(within.lo, std::nextafter(range.lo, -infinity));
    range.hi = std::min(within.hi, std::nextafter(range.hi, infinity));
}

bool clipObliqueCell(const std::array<Affine, 2> &map, const ProjectedCell &cell, Rectangle &box) {
    const Rectangle original = box;
    const auto &[a, b] = map;
    const I x = I(cell.domains[0].lo, cell.domains[0].hi) - a.origin;
    const I y = I(cell.domains[1].lo, cell.domains[1].hi) - b.origin;
    const I determinant = a.du * b.dv - a.dv * b.du;
    if (strictSign(determinant)) {
        if (!intersectProjectedRange(box.u, signedQuotient(b.dv * x - a.dv * y, determinant)) ||
            !intersectProjectedRange(box.v, signedQuotient(a.du * y - b.du * x, determinant))) return false;
    }
    // Contract each strip using the current range of its transverse source
    // coordinate. This also applies when the two rows have dependent slopes.
    const std::array<I, 2> delta{x, y};
    for (int pass = 0; pass < 2; ++pass) for (int axis = 0; axis < 2; ++axis) {
        const auto &f = map[axis];
        const auto domain = cell.domains[axis];
        const I span = range(f, box.u, box.v);
        if (finite(span) && (span.hi < domain.lo || domain.hi < span.lo)) return false;
        if (strictSign(f.du) &&
            !intersectProjectedRange(box.u,
                signedQuotient(delta[axis] - f.dv * I(box.v.lo, box.v.hi), f.du))) return false;
        if (strictSign(f.dv) &&
            !intersectProjectedRange(box.v,
                signedQuotient(delta[axis] - f.du * I(box.u.lo, box.u.hi), f.dv))) return false;
    }
    encloseDegenerateInterval(box.u, original.u);
    encloseDegenerateInterval(box.v, original.v);
    return true;
}

bool clipGraphCell(const Mapping &map, const ProjectedCell &cell, Rectangle &box) {
    ProjectedCell affineCell = cell;
    const I z = hull(graphZOn(*map.sourceGraph,
        P{I(box.u.lo), I(box.u.hi)}, P{I(box.v.lo), I(box.v.hi)}));
    for (int axis = 0; axis < 2; ++axis) {
        if (!exact(map.sourceGraph->zUV[axis], 0.)) {
            // A contact's affine coordinates lie in the target cell minus
            // the interval of its nonlinear correction over this source box.
            const auto domain = cell.domains[axis];
            const I expanded = I(domain.lo, domain.hi) - map.sourceGraph->zUV[axis] * z;
            if (!finite(expanded)) throw ProofFailed{};
            affineCell.domains[axis] = {expanded.lo, expanded.hi};
        }
    }
    return clipObliqueCell(map.uv, affineCell, box);
}

std::optional<IP> projectedPointOffset(const VectorPolynomial &su, const VectorPolynomial &sv, I height) {
    const auto c = cross(su, sv);
    if (!(regularNormalLower(su, sv, c) > 0.)) return {};
    const I length = squareRoot(hull(dot(c, c)));
    if (!(length.lo > 0.)) return {};
    IP offset;
    for (int k = 0; k < 3; ++k) offset[k] = height * (hull(c[k]) / length);
    return offset;
}

void checkProjectedPointResidual(const VectorPolynomial &actual, const VectorPolynomial &wanted,
                                 const IP &offset, double budget) {
    I lowerSquared;
    for (int k = 0; k < 3; ++k) {
        const I r = hull(actual[k]) - hull(wanted[k]) - offset[k];
        if (!finite(r)) return;
        const I lower(std::max({0., r.lo, -r.hi}));
        lowerSquared = lowerSquared + lower * lower;
    }
    if (finite(lowerSquared) && squareRoot(lowerSquared).lo > budget) throw ProjectedResidualExceeded{};
}

void checkProjectedRationalPoint(const TargetSurface &target, int tu, int tv,
                                 const Polynomial &u, const Polynomial &v, I height,
                                 const VectorPolynomial &actual, double budget) {
    const auto &s = target.base;
    constexpr auto layout = UVLayout::Direct;
    const auto pole = [&](int i, int j) {
        const I weight(s.weight(i, j));
        const auto p = point(s.pole(i, j));
        return std::array<I, 4>{weight * (p[0] - target.nativeOrigin[0]),
                                weight * (p[1] - target.nativeOrigin[1]),
                                weight * (p[2] - target.nativeOrigin[2]), weight};
    };
    const auto bu = basis(s.uKnots(), tu, u, s.uDegree());
    const auto bv = basis(s.vKnots(), tv, v, s.vDegree());
    const auto h = weightedSurface<4>(bu, bv, layout, [&](int i, int j) {
        return pole(tu - s.uDegree() + i, tv - s.vDegree() + j);
    });
    const I weight = hull(h[3]);
    if (!(weight.lo > 0.) || !finite(weight)) return;
    const VectorPolynomial wanted{Polynomial(hull(h[0]) / weight), Polynomial(hull(h[1]) / weight),
                                  Polynomial(hull(h[2]) / weight)};
    IP offset{};
    if (!exact(height, 0.)) {
        // Both natural derivatives share the same positive denominator W²;
        // the oriented unit normal depends only on their numerators.
        const auto tangent = [&](bool alongU) {
            const auto d = derivativeTensor<4>(s, tu, tv, u, v, alongU, layout, pole);
            VectorPolynomial result;
            for (int k = 0; k < 3; ++k)
                result[k] = sum(product(h[3], d[k]), product(h[k], d[3]), true);
            return result;
        };
        const auto normalOffset = projectedPointOffset(tangent(true), tangent(false), height);
        if (!normalOffset) return;
        offset = *normalOffset;
    }
    checkProjectedPointResidual(actual, wanted, offset, budget);
}

void checkProjectedResidualWitness(const TargetSurface &target, const BSplineSurface &image,
    const Mapping &map, int iu, int iv, Rectangle box, const ProjectedCell &cell, double budget, Work &work) {
    if (!cell.canReject) return;
    const double u = .5 * box.u.lo + .5 * box.u.hi, v = .5 * box.v.lo + .5 * box.v.hi;
    I a = at(map.uv[0], u, v), b = at(map.uv[1], u, v);
    I z;
    if (map.sourceGraph) {
        z = hull(graphZOn(*map.sourceGraph, P{I(u)}, P{I(v)}));
        a = a + map.sourceGraph->zUV[0] * z;
        b = b + map.sourceGraph->zUV[1] * z;
    }
    if (!(cell.domains[0].lo < a.lo && a.hi < cell.domains[0].hi &&
          cell.domains[1].lo < b.lo && b.hi < cell.domains[1].hi)) return;
    work.visit();
    const auto [tu, tv] = *target.graphSpans;
    const auto &base = target.base;
    const Polynomial ua(a), va(b);
    constexpr auto layout = UVLayout::Direct;
    const auto actual = surfaceOn(image, iu, iv, Polynomial(I(u)), Polynomial(I(v)),
        target.worldOrigin, layout);
    const I height = at(map.height, u, v) + (map.sourceGraph ? map.sourceGraph->zHeight * z : I(0.));
    if (target.rational) {
        checkProjectedRationalPoint(target, tu, tv, ua, va, height, actual, budget);
        return;
    }
    const auto wanted = surfaceOn(base, tu, tv, ua, va, target.nativeOrigin, layout);
    IP offset{};
    if (!exact(height, 0)) {
        const auto pole = [&](int i, int j) { return point(base.pole(i, j)); };
        const auto su = derivativeTensor<3>(base, tu, tv, ua, va, true, layout, pole);
        const auto sv = derivativeTensor<3>(base, tu, tv, ua, va, false, layout, pole);
        const auto normalOffset = projectedPointOffset(su, sv, height);
        if (!normalOffset) return;
        offset = *normalOffset;
    }
    checkProjectedPointResidual(actual, wanted, offset, budget);
}

HeightPatch rationalSourceHeight(const SourceGraph &graph, const Affine &height, Rectangle box) {
    if (!graph.spans) throw ProofFailed{};
    const auto &source = *graph.surface;
    const int cu = (*graph.spans)[0], cv = (*graph.spans)[1];
    const int pu = source.uDegree(), pv = source.vDegree();
    const auto pole = homogeneousSpanPoles(source, cu, cv, {});
    const auto u = basis(source.uKnots(), cu, P{I(box.u.lo), I(box.u.hi)}, pu);
    const auto v = basis(source.vKnots(), cv, P{I(box.v.lo), I(box.v.hi)}, pv);
    auto [z, w] = weightedSurface<2>(u, v, UVLayout::Direct, [&](int i, int j) {
        const auto h = pole(cu - pu + i, cv - pv + j);
        return std::array<I, 2>{h[2], h[3]};
    });
    auto numerator = sum(product(affineOn(height, box), w), scaled(std::move(z), graph.zHeight));
    const I span = rationalHull(numerator, w);
    return {span, std::move(numerator), std::move(w)};
}

double polynomialProjectionUpper(const TargetSurface &target, const VectorPolynomial &actual,
                                 int tu, int tv, const Polynomial &u, const Polynomial &v,
                                 const Polynomial &w, const Polynomial &denominator, const HeightPatch &height,
                                 const Polynomial *imageWeight) {
    const auto &s = target.base;
    constexpr auto layout = UVLayout::Oblique;
    auto wanted = surfaceOn(s, tu, tv, u, v, target.nativeOrigin, layout, &w);
    placeVectors(wanted, target.placement);
    VectorPolynomial residual;
    for (int k = 0; k < 3; ++k)
        residual[k] = sum(product(actual[k], denominator),
                          imageWeight ? product(wanted[k], *imageWeight) : std::move(wanted[k]), true);
    const auto pole = [&](int i, int j) { return point(s.pole(i, j)); };
    auto su = derivativeTensor<3>(s, tu, tv, u, v, true, layout, pole, &w);
    auto sv = derivativeTensor<3>(s, tu, tv, u, v, false, layout, pole, &w);
    placeVectors(su, target.placement);
    placeVectors(sv, target.placement);
    // Each natural tangent carries W^(pu+pv-1). This common positive
    // factor cancels in the normal direction and relative regularity test.
    const Polynomial one(I(1.));
    const auto &weight = imageWeight ? *imageWeight : one;
    const auto combined = imageWeight ? std::optional<Polynomial>(product(denominator, weight)) : std::nullopt;
    const auto &commonWeight = combined ? *combined : denominator;
    return coneUpper(std::move(residual), su, sv, height, weight, hull(commonWeight).lo, &commonWeight, true);
}

PolynomialTuple<4> splineProjectionOn(const Mapping &map, Rectangle box, TargetCell u, TargetCell v, Work &work) {
    const auto &graph = *map.sourceGraph;
    const auto &source = *graph.surface;
    const int cu = u.span, cv = v.span;
    const int pu = source.uDegree(), pv = source.vDegree();
    work.visit(std::size_t(pu + 1) * (pv + 1));
    const auto &origin = *graph.projectionOrigin;
    const auto *placement = graph.projectionPlacement;
    const bool rational = source.isRational();
    IP translation;
    if (placement) {
        translation = point(placement->translationPart());
        for (int k = 0; k < 3; ++k) translation[k] = translation[k] - origin[k];
    }
    const auto homogeneousPole = homogeneousSpanPoles(source, cu, cv, placement ? IP{} : origin);
    const auto bu = basis(source.uKnots(), cu, P{I(box.u.lo) + u.translation, I(box.u.hi) + u.translation}, pu);
    const auto bv = basis(source.vKnots(), cv, P{I(box.v.lo) + v.translation, I(box.v.hi) + v.translation}, pv);
    const auto projected = [](const Affine &f, I zSlope, const IP &p, I weight) {
        return f.origin * weight + f.du * p[0] + f.dv * p[1] + zSlope * p[2];
    };
    auto result = weightedSurface<4>(bu, bv, UVLayout::Direct, [&](int i, int j) {
        i += cu - pu;
        j += cv - pv;
        const auto [x, y, z, weight] = homogeneousPole(i, j);
        IP p{x, y, z};
        if (placement) {
            const IP shift{translation[0] * weight, translation[1] * weight, translation[2] * weight};
            p = placedVector(*placement, p, shift);
        }
        return std::array<I, 4>{projected(map.uv[0], graph.zUV[0], p, weight),
                                projected(map.uv[1], graph.zUV[1], p, weight),
                                projected(map.height, graph.zHeight, p, weight), weight};
    });
    if (!rational) result[3] = Polynomial(I(1.));
    return result;
}

// A rounded period shift can make several closed cells reachable at
// the same cut. Bound each one only on the part where it can be selected.
Interval shiftedCellWindow(const std::vector<double> &knots, Interval domain, Interval box, TargetCell cell) {
    const double hi = knots[cell.span + 1];
    // The final addition in wrapped() can round slightly above domain.hi.
    const double end = hi == domain.hi ? std::max(hi, (I(domain.lo) + I(domain.length())).hi) : hi;
    const I window = I(knots[cell.span], end) - cell.translation;
    if (!finite(window)) throw ProofFailed{};
    return {std::max(box.lo, window.lo), std::min(box.hi, window.hi)};
}

std::vector<TargetCell> sourceProjectionCells(const std::vector<double> &knots, int degree, int count,
                                              Interval domain, Interval box, int span, Interval imageDomain,
                                              bool imagePeriodic, const std::vector<double> &imageKnots,
                                              TargetCell imageCell) {
    if (span >= 0) return {{span, I(0)}};
    const I query(box.lo, box.hi);
    if (!imagePeriodic || domain.lo != imageDomain.lo || domain.hi != imageDomain.hi)
        return cells(knots, degree, count, query, domain, ParameterWrap::Remainder);

    // Identical native domains use the same rounded remainder and retain
    // the same closed endpoints. Pair spans in that common parameter.
    const auto first = imageKnots[imageCell.span], last = imageKnots[imageCell.span + 1];
    std::vector<TargetCell> out;
    appendCells(knots, degree, count, domain, query + imageCell.translation, imageCell.translation, out);
    out.erase(std::remove_if(out.begin(), out.end(), [&](TargetCell cell) {
        // Interior knots select the right span in both splines. Spans that
        // merely touch cannot be selected together, including at a knot.
        return knots[cell.span + 1] <= first || last <= knots[cell.span];
    }), out.end());
    if (out.empty()) throw ProofFailed{};
    return out;
}

template<class Bound>
double sourceProjectionUpper(const Mapping &map, const BSplineSurface &image, TargetCell imageU, TargetCell imageV,
                             Rectangle box, Work &work, Bound bound) {
    const auto &graph = *map.sourceGraph;
    const auto &source = *graph.surface;
    if (!graph.spans) throw ProofFailed{};
    const auto [u, v] = *graph.spans;
    if (u >= 0 && v >= 0)
        return bound(splineProjectionOn(map, box, {u, I(0)}, {v, I(0)}, work), box);

    const auto &uk = source.uKnots(), &vk = source.vKnots();
    const auto ud = source.uDomain(), vd = source.vDomain();
    const auto us = sourceProjectionCells(uk, source.uDegree(), source.uPoleCount(), ud, box.u, u,
        image.uDomain(), image.isUPeriodic(), image.uKnots(), imageU);
    const auto vs = sourceProjectionCells(vk, source.vDegree(), source.vPoleCount(), vd, box.v, v,
        image.vDomain(), image.isVPeriodic(), image.vKnots(), imageV);
    if (us.size() > maxCells / vs.size()) throw ProofFailed{};
    double upper = 0.;
    bool visited = false;
    for (const auto &a : us) for (const auto &b : vs) {
        const Rectangle active{u >= 0 ? box.u : shiftedCellWindow(uk, ud, box.u, a),
                               v >= 0 ? box.v : shiftedCellWindow(vk, vd, box.v, b)};
        if (active.u.lo > active.u.hi || active.v.lo > active.v.hi) continue;
        const double value = bound(splineProjectionOn(map, active, a, b, work), active);
        if (!std::isfinite(value)) return infinity;
        upper = std::max(upper, value);
        visited = true;
    }
    if (!visited) throw ProofFailed{};
    return upper;
}

struct FlatTarget {
    const Frame3 &frame;
    IP worldOrigin;
    bool usesCone() const { return true; }
};

double flatProjectionUpper(const FlatTarget &target, const VectorPolynomial &actual,
                           const Polynomial &u, const Polynomial &v, const Polynomial &h, const Polynomial &w,
                           const Polynomial *imageWeight = nullptr) {
    const I weight = hull(w);
    if (!finite(weight) || !(weight.lo > 0.)) return infinity;
    const auto x = point(target.frame.xDir()), y = point(target.frame.yDir());
    VectorPolynomial residual, su, sv;
    for (int k = 0; k < 3; ++k) {
        auto wanted = sum(scaled(u, x[k]), scaled(v, y[k]));
        if (imageWeight) wanted = product(wanted, *imageWeight);
        residual[k] = sum(product(actual[k], w), std::move(wanted), true);
        su[k] = Polynomial(x[k]);
        sv[k] = Polynomial(y[k]);
    }
    const Polynomial one(I(1.));
    const auto &lift = imageWeight ? *imageWeight : one;
    const auto combined = imageWeight ? std::optional<Polynomial>(product(w, lift)) : std::nullopt;
    const auto &denominator = combined ? *combined : w;
    return coneUpper(std::move(residual), su, sv, HeightPatch{hull(h), h}, lift, hull(denominator).lo, &denominator);
}

double patchUpper(const FlatTarget &target, const VectorPolynomial &actual, const Mapping &map, Rectangle box,
                  const std::optional<HeightPatch> &offset, bool, Work &, std::array<double, 2> &) {
    const auto u = affineOn(map.uv[0], box), v = affineOn(map.uv[1], box);
    return flatProjectionUpper(target, actual, u, v, offset ? offset->polynomial : Polynomial{}, Polynomial(I(1.)));
}

double splineProjectionUpper(const TargetSurface &target, const VectorPolynomial &actual,
                             PolynomialTuple<4> projection, Work &work, const Polynomial *imageWeight = nullptr) {
    auto &[uNumerator, vNumerator, heightNumerator, sourceWeight] = projection;
    if (!(hull(sourceWeight).lo > 0.)) return infinity;
    const auto &base = target.base;
    const I ur = rationalHull(uNumerator, sourceWeight);
    const I vr = rationalHull(vNumerator, sourceWeight);
    // An interval enclosure can straddle the domain without the projection
    // leaving it. Let subdivision refine the enclosure before querying spans.
    const auto enclosed = [](Interval domain, I q, bool periodic) {
        if (!finite(q)) throw ProofFailed{};
        return periodic || (domain.contains(q.lo, wrapTargetParameterSlack)
                            && domain.contains(q.hi, wrapTargetParameterSlack));
    };
    if (!enclosed(base.uDomain(), ur, base.isUPeriodic()) || !enclosed(base.vDomain(), vr, base.isVPeriodic()))
        return infinity;
    const auto us = cells(base.uKnots(), base.uDegree(), base.uPoleCount(), ur, base.uDomain(),
                          base.isUPeriodic() ? ParameterWrap::Remainder : ParameterWrap::None);
    const auto vs = cells(base.vKnots(), base.vDegree(), base.vPoleCount(), vr, base.vDomain(),
                          base.isVPeriodic() ? ParameterWrap::Remainder : ParameterWrap::None);
    if (us.size() > maxCells / vs.size()) throw ProofFailed{};

    const int degree = base.uDegree() + base.vDegree();
    // For a polynomial target, the homogeneous Cox composition carries
    // W^(pu+pv), so lift the source height to that same denominator once.
    const auto heightLift = target.rational ? Polynomial(I(1.)) : polynomialPower(sourceWeight, degree - 1);
    const auto denominator = target.rational ? Polynomial(I(1.)) : product(sourceWeight, heightLift);
    const I heightRange = rationalHull(heightNumerator, sourceWeight);
    const HeightPatch height{heightRange, target.rational ? std::move(heightNumerator) : product(heightNumerator, heightLift),
                             target.rational ? std::optional<Polynomial>{sourceWeight} : std::nullopt};
    const auto cost = std::size_t(degree) * uNumerator.values.size();
    double upper = 0.;
    for (const auto &uc : us) for (const auto &vc : vs) {
        work.visit(target.rational ? 2 * cost : cost);
        const auto localU = sum(uNumerator, scaled(sourceWeight, uc.translation));
        const auto localV = sum(vNumerator, scaled(sourceWeight, vc.translation));
        const double bound = target.rational
            ? rationalUpper(target, actual, uc.span, vc.span, localU, localV, UVLayout::Oblique, &height, &sourceWeight, imageWeight)
            : polynomialProjectionUpper(target, actual, uc.span, vc.span, localU, localV, sourceWeight, denominator, height, imageWeight);
        upper = std::max(upper, bound);
    }
    return upper;
}

struct ImagePlacement {
    const Transform3 &transform;
    IP nativeOrigin, worldOffset;
};

template<class Target>
ImagePlacement centeredImagePlacement(const BSplineSurface &image, const Transform3 &placement, const Target &target) {
    const auto origin = point(image.pole(0, 0));
    auto offset = point(placement.translationPart());
    if constexpr (std::is_same_v<Target, TargetSurface>) {
        if (target.placement) {
            // Subtract the two translations before adding native terms.
            // Equal matrix entries can also share the native subtraction.
            const auto translation = point(target.placement->translationPart());
            for (int row = 0; row < 3; ++row) {
                offset[row] = offset[row] - translation[row];
                for (int column = 0; column < 3; ++column) {
                    const double a = placement.matrix(row, column);
                    const double b = target.placement->matrix(row, column);
                    const I x = origin[column], y = target.nativeOrigin[column];
                    offset[row] = offset[row] + (a == b ? I(a) * (x - y) : I(a) * x - I(b) * y);
                }
                if (!finite(offset[row])) throw ProofFailed{};
            }
            return {placement, origin, offset};
        }
    }
    for (int row = 0; row < 3; ++row)
        offset[row] = offset[row] - target.worldOrigin[row];
    return {placement, origin, placedVector(placement, origin, offset)};
}

template<std::size_t N>
void placeImage(PolynomialTuple<N> &image, const ImagePlacement *placement,
                const Polynomial *denominator = nullptr) {
    if (!placement) return;
    if constexpr (N == 4) denominator = &image[3];
    // The numerator carries the affine offset times the native denominator.
    // All arithmetic on the placement is outward rounded like the spline
    // coefficients, retaining contributions below a world-coordinate ulp.
    placeVectors(image, &placement->transform);
    for (int axis = 0; axis < 3; ++axis) {
        const I offset = placement->worldOffset[axis];
        if (exact(offset, 0.)) continue;
        if (denominator)
            image[axis] = sum(std::move(image[axis]), scaled(*denominator, offset));
        else
            for (I &value : image[axis].values) value = value + offset;
    }
}

template<class Target>
double node(const Target &target, const BSplineSurface &image,
            const Mapping &mapping, TargetCell imageU, TargetCell imageV, Rectangle r,
            double budget, int depth, Work &work, bool useScaledBound, const ProjectedCell *projected, bool rationalImage,
            const ImagePlacement *imagePlacement) {
    work.visit();
    const auto &map = mapping.uv;
    if (projected && !(hasNonlinearProjection(mapping) ? clipGraphCell(mapping, *projected, r) :
                       clipObliqueCell(map, *projected, r))) return 0.;
    const auto &height = mapping.height;
    const auto layout = mapping.layout;
    const bool fullProjection = mapping.sourceGraph && mapping.sourceGraph->projectionOrigin;
    const int iu = imageU.span, iv = imageV.span;
    const auto &imageOrigin = imagePlacement ? imagePlacement->nativeOrigin : target.worldOrigin;
    const auto imageParameter = [](Interval box, TargetCell cell) {
        return P{I(box.lo) + cell.translation, I(box.hi) + cell.translation};
    };
    const auto imageOn = [&](Rectangle box) {
        auto native = surfaceOn(image, iu, iv, imageParameter(box.u, imageU), imageParameter(box.v, imageV),
                                imageOrigin, UVLayout::Direct);
        placeImage(native, imagePlacement);
        return native;
    };
    std::array<double, 2> periodicSpans{infinity, infinity};
    ProfileClipRefinement clipRefinement{budget};
    const double upper = [&] {
        const auto boundProjection = [&](PolynomialTuple<4> projection, Rectangle active) {
            VectorPolynomial actual;
            std::optional<Polynomial> imageWeight;
            if (rationalImage) {
                const auto pole = homogeneousSpanPoles(image, iu, iv, imageOrigin);
                auto h = homogeneousSurfaceOn(image, iu, iv, imageParameter(active.u, imageU),
                                              imageParameter(active.v, imageV), UVLayout::Direct, pole);
                const I weight = hull(h[3]);
                if (!finite(weight) || !(weight.lo > 0.)) return infinity;
                placeImage(h, imagePlacement);
                actual = {std::move(h[0]), std::move(h[1]), std::move(h[2])};
                imageWeight = std::move(h[3]);
            } else {
                actual = imageOn(active);
            }
            const auto *weight = imageWeight ? &*imageWeight : nullptr;
            if constexpr (std::is_same_v<Target, TargetSurface> || std::is_same_v<Target, FlatTarget>) {
                if constexpr (std::is_same_v<Target, TargetSurface>) {
                    return splineProjectionUpper(target, actual, std::move(projection), work, weight);
                } else {
                    const auto &[u, v, h, w] = projection;
                    return flatProjectionUpper(target, actual, u, v, h, w, weight);
                }
            } else if constexpr (std::is_same_v<Target, AngularExtrusion> || std::is_same_v<Target, ExtrudedProfile>
                                 || std::is_same_v<Target, RevolvedMeridian> || std::is_same_v<Target, RevolvedSpline>
                                 || std::is_same_v<Target, CanonicalRevolution>) {
                const std::array<Polynomial, 2> uv{std::move(projection[0]), std::move(projection[1])};
                std::optional<Polynomial> sourceWeight;
                if (mapping.sourceGraph && mapping.sourceGraph->surface->isRational())
                    sourceWeight = std::move(projection[3]);
                if (sourceWeight && !(hull(*sourceWeight).lo > 0.)) return infinity;
                const I heightRange = sourceWeight ? rationalHull(projection[2], *sourceWeight) : hull(projection[2]);
                const HeightPatch offset{heightRange, std::move(projection[2]), std::move(sourceWeight)};
                if constexpr (std::is_same_v<Target, ExtrudedProfile>)
                    return patchUpper(target, std::move(actual), mapping, active, offset, true, work, periodicSpans,
                                      &uv, weight, &clipRefinement);
                else
                    return patchUpper(target, std::move(actual), mapping, active, offset, true, work, periodicSpans,
                                      &uv, weight);
            } else {
                throw Unsupported{};
            }
        };
        if (fullProjection) return sourceProjectionUpper(mapping, image, imageU, imageV, r, work, boundProjection);
        if (rationalImage)
            return boundProjection({affineOn(map[0], r), affineOn(map[1], r), affineOn(height, r), Polynomial(I(1.))}, r);
        std::optional<HeightPatch> offset;
        if (mapping.sourceGraph && mapping.sourceGraph->surface->isRational()) {
            offset = rationalSourceHeight(*mapping.sourceGraph, height, r);
        } else if (mapping.sourceGraph || !constant(height) || !exact(height.origin, 0)) {
            auto h = affineOn(height, r);
            if (mapping.sourceGraph)
                h = sum(std::move(h), scaled(graphZOn(*mapping.sourceGraph, P{I(r.u.lo), I(r.u.hi)},
                    P{I(r.v.lo), I(r.v.hi)}), mapping.sourceGraph->zHeight));
            const I heightRange = hull(h);
            if (!finite(heightRange)) throw ProofFailed{};
            useScaledBound = useScaledBound || !strictSign(heightRange);
            offset = HeightPatch{heightRange, target.usesCone() || useScaledBound ? std::move(h) : product(h, h)};
        }
        if constexpr (std::is_same_v<Target, ExtrudedProfile>)
            return patchUpper(target, imageOn(r), mapping, r, offset, useScaledBound, work, periodicSpans,
                              nullptr, nullptr, &clipRefinement);
        else
            return patchUpper(target, imageOn(r), mapping, r, offset, useScaledBound, work, periodicSpans);
    }();
    if (upper <= budget) return upper;
    if constexpr (std::is_same_v<Target, TargetSurface>) {
        if (projected) checkProjectedResidualWitness(target, image, mapping, iu, iv, r, *projected, budget, work);
    }
    if (depth == maxDepth) throw ProofFailed{};
    bool splitU = layout == UVLayout::Oblique
        ? r.u.hi - r.u.lo >= r.v.hi - r.v.lo : depth % 2 == 0;
    // On a diagonal UV map, only its active source coordinate changes
    // the natural normal. Refine it more often while still shrinking the
    // transverse range of the height and emitted surface.
    if (useScaledBound && diagonal(layout) && !target.usesCone())
        splitU = (layout == UVLayout::DiagonalU) == (depth % 4 != 3);
    // The span polynomial of a short periodic cell may be extended across
    // several whole turns. Shrink its source axis first, then resume the
    // usual subdivision once each mapped width fits its active spans.
    double largestRatio = 1;
    for (std::size_t axis = 0; axis < map.size(); ++axis) {
        if (fullProjection || !std::isfinite(periodicSpans[axis]) || constant(map[axis])) continue;
        const double changeU = magnitude(map[axis].du) * r.u.length();
        const double changeV = magnitude(map[axis].dv) * r.v.length();
        const bool sourceU = changeU >= changeV;
        const double ratio = periodicSpans[axis] == 0. ? infinity : std::max(changeU, changeV) / periodicSpans[axis];
        if (ratio > largestRatio) {
            largestRatio = ratio;
            splitU = sourceU;
        }
    }
    // When an unresolved profile span still extrapolates outside its
    // reachable domain, split the axis which reduces that spill fastest.
    // Keep the regular split every fourth level to refine transverse error.
    if (depth % 4 != 3) {
        if (clipRefinement.changeU > 2. * clipRefinement.changeV) splitU = true;
        if (clipRefinement.changeV > 2. * clipRefinement.changeU) splitU = false;
    }
    const auto midpoint = [](Interval side) { return .5 * side.lo + .5 * side.hi; };
    auto side = splitU ? r.u : r.v;
    double mid = midpoint(side);
    if (!(side.lo < mid && mid < side.hi)) {
        splitU = !splitU;
        side = splitU ? r.u : r.v;
        mid = midpoint(side);
        if (!(side.lo < mid && mid < side.hi)) throw ProofFailed{};
    }
    Rectangle left = r, right = r;
    (splitU ? left.u : left.v).hi = mid;
    (splitU ? right.u : right.v).lo = mid;
    const double leftUpper = node(target, image, mapping, imageU, imageV, left, budget, depth + 1, work,
        useScaledBound, projected, rationalImage, imagePlacement);
    return std::max(leftUpper, node(target, image, mapping, imageU, imageV, right, budget, depth + 1, work,
        useScaledBound, projected, rationalImage, imagePlacement));
}
std::vector<double> cuts(const std::vector<double> &knots, Interval range) {
    std::vector<double> out{range.lo};
    for (double k : knots) if (range.lo < k && k < range.hi && out.back() != k) out.push_back(k);
    out.push_back(range.hi);
    return out;
}
std::vector<double> combinedCuts(const std::vector<double> &image, const std::vector<double> &source,
                                 Interval range) {
    const auto a = cuts(image, range), b = cuts(source, range);
    std::vector<double> result;
    result.reserve(a.size() + b.size());
    std::set_union(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(result));
    return result;
}
int containing(const std::vector<double> &k, int degree, int count, Interval r) {
    int cell = int(std::upper_bound(k.begin(), k.end(), r.lo) - k.begin()) - 1;
    cell = std::clamp(cell, degree, count - 1);
    if (!(k[std::size_t(cell)] <= r.lo && r.hi <= k[std::size_t(cell + 1)])) throw ProofFailed{};
    return cell;
}
template<class Target>
SurfaceMappingBoundResult proveImageRectangle(const Target &target, const BSplineSurface &image, const Mapping &mapped,
                                              Interval u, Interval v, double budget, bool useScaledBound, Work &work,
                                              const ProjectedCell *projected = nullptr, bool rationalImage = false,
                                              const ImagePlacement *imagePlacement = nullptr) {
    const auto axisKnots = [](const BSplineSurface &s, bool alongU) -> const std::vector<double> & {
        return alongU ? s.uKnots() : s.vKnots();
    };
    const auto axisDomain = [](const BSplineSurface &s, bool alongU) {
        return alongU ? s.uDomain() : s.vDomain();
    };
    const auto axisPeriodic = [](const BSplineSurface &s, bool alongU) {
        return alongU ? s.isUPeriodic() : s.isVPeriodic();
    };
    for (bool alongU : {true, false}) {
        const auto range = alongU ? u : v;
        const auto domain = axisDomain(image, alongU);
        if (!axisPeriodic(image, alongU) && (!domain.contains(range.lo) || !domain.contains(range.hi)))
            throw ProofFailed{};
    }
    const auto partition = [&](const BSplineSurface &s, Interval range, bool alongU) {
        const auto &knots = axisKnots(s, alongU);
        if (!axisPeriodic(s, alongU)) return cuts(knots, range);
        // Bound the work before generating the grid and reject ambiguous
        // period indices before evaluating their shifted knot locations.
        forEachPeriodTranslation(I(range.lo, range.hi), axisDomain(s, alongU), ParameterWrap::Remainder,
            [&](I) { work.visit(knots.size()); });
        return alongU ? s.uBreakpoints(range) : s.vBreakpoints(range);
    };
    const auto *source = mapped.sourceGraph ? mapped.sourceGraph->surface : nullptr;
    const auto grid = [&](Interval range, bool alongU) {
        auto breaks = partition(image, range, alongU);
        if (!source) return breaks;
        const auto sourceBreaks = partition(*source, range, alongU);
        return combinedCuts(breaks, sourceBreaks, range);
    };
    const auto imageCells = [&](Interval range, bool alongU) {
        const auto domain = axisDomain(image, alongU);
        const auto &knots = axisKnots(image, alongU);
        const int degree = alongU ? image.uDegree() : image.vDegree();
        const int count = alongU ? image.uPoleCount() : image.vPoleCount();
        if (domain.contains(range.lo) && domain.contains(range.hi))
            return std::vector<TargetCell>{{containing(knots, degree, count, range), I(0)}};
        return cells(knots, degree, count, I(range.lo, range.hi), domain, ParameterWrap::Remainder);
    };
    const auto window = [&](Interval range, TargetCell cell, bool alongU) {
        if (exact(cell.translation, 0.)) return range;
        return shiftedCellWindow(axisKnots(image, alongU), axisDomain(image, alongU), range, cell);
    };
    const auto us = grid(u, true), vs = grid(v, false);
    if ((us.size() - 1) > maxVisits / (vs.size() - 1)) throw ProofFailed{};
    auto local = mapped;
    double upper = 0;
    for (std::size_t i = 1; i < us.size(); ++i) for (std::size_t j = 1; j < vs.size(); ++j) {
        Rectangle r{{us[i - 1], us[i]}, {vs[j - 1], vs[j]}};
        if (source) {
            // A native rectangle uses the source cell on its interior
            // and closed endpoints. Outside the native domain the source
            // projection resolves all applicable shifted cells per node.
            const auto span = [](const std::vector<double> &knots, int degree, int count, Interval range,
                                 Interval domain, bool periodic) {
                if (periodic && (!domain.contains(range.lo) || !domain.contains(range.hi))) return -1;
                return containing(knots, degree, count, range);
            };
            local.sourceGraph->spans = std::array{
                span(source->uKnots(), source->uDegree(), source->uPoleCount(), r.u, source->uDomain(), source->isUPeriodic()),
                span(source->vKnots(), source->vDegree(), source->vPoleCount(), r.v, source->vDomain(), source->isVPeriodic())};
        }
        const auto iu = imageCells(r.u, true), iv = imageCells(r.v, false);
        if (iu.size() > maxCells / iv.size()) throw ProofFailed{};
        bool visited = false;
        for (const auto &a : iu) for (const auto &b : iv) {
            const Rectangle active{window(r.u, a, true), window(r.v, b, false)};
            if (active.u.lo > active.u.hi || active.v.lo > active.v.hi) continue;
            upper = std::max(upper, node(target, image, local, a, b, active, budget, 0,
                work, useScaledBound, projected, rationalImage, imagePlacement));
            visited = true;
        }
        if (!visited) throw ProofFailed{};
    }
    return {SurfaceMappingBoundStatus::Certified, upper};
}

template<class Target>
SurfaceMappingBoundResult proveImage(const Target &target, const BSplineSurface &image, const Mapping &mapped,
                                     Interval u, Interval v, double budget, bool useScaledBound, bool rationalImage,
                                     const Transform3 *placement) {
    Work work;
    const auto centered = placement ? std::optional<ImagePlacement>{centeredImagePlacement(image, *placement, target)}
                                    : std::nullopt;
    return proveImageRectangle(target, image, mapped, u, v, budget, useScaledBound, work, nullptr, rationalImage,
                               centered ? &*centered : nullptr);
}
bool graphCoordinates(const BSplineSurface &surface, int axisU, int axisV);
bool rationalGraphCoordinate(const BSplineSurface &surface, bool alongU);

enum class SourceGraphFamily { PolynomialBezier, FullProjection };

const BSplineSurface *mappingSourceSpline(const Surface &source, Interval u, Interval v,
                                       int maxDegree, SourceGraphFamily family) {
    const auto *graph = dynamic_cast<const BSplineSurface *>(&source);
    if (!graph || graph->basis()) return nullptr;
    const bool bezierOnly = family == SourceGraphFamily::PolynomialBezier;
    const bool full = family == SourceGraphFamily::FullProjection;
    if (!full && (graph->isUPeriodic() || graph->isVPeriodic())) return nullptr;
    if (bezierOnly && graph->isRational()) return nullptr;
    const auto validAxis = [&](int degree, int count, const std::vector<double> &knots,
                               Interval domain, Interval query, bool periodic) {
        return degree >= 1 && degree <= maxDegree &&
            (periodic || (domain.contains(query.lo) && domain.contains(query.hi))) &&
            (!bezierOnly || (count == degree + 1 && knots.front() == domain.lo && knots.back() == domain.hi));
    };
    if (!validAxis(graph->uDegree(), graph->uPoleCount(), graph->uKnots(), graph->uDomain(), u, graph->isUPeriodic()) ||
        !validAxis(graph->vDegree(), graph->vPoleCount(), graph->vKnots(), graph->vDomain(), v, graph->isVPeriodic()))
        return nullptr;
    (void)validate(*graph, SplineRole::Support);
    return full || graphCoordinates(*graph, 0, 1) ? graph : nullptr;
}

bool sameNativePeriodicGraph(const BSplineSurface &a, const BSplineSurface &b) {
    if ((!a.isUPeriodic() && !a.isVPeriodic()) ||
        a.isUPeriodic() != b.isUPeriodic() || a.isVPeriodic() != b.isVPeriodic() ||
        a.isRational() != b.isRational() || a.uDegree() != b.uDegree() || a.vDegree() != b.vDegree() ||
        a.uPoleCount() != b.uPoleCount() || a.vPoleCount() != b.vPoleCount() ||
        a.uKnots() != b.uKnots() || a.vKnots() != b.vKnots()) return false;
    if (&a == &b) return true;
    // A common exact binary scale cancels from the homogeneous spline.
    // Verify the inverse scale too, so a rounded subnormal cannot match.
    const int shift = std::ilogb(b.weight(0, 0)) - std::ilogb(a.weight(0, 0));
    for (int i = 0; i < a.uPoleCount(); ++i) for (int j = 0; j < a.vPoleCount(); ++j) {
        cancellationPoint();
        const auto left = a.pole(i, j), right = b.pole(i, j);
        if (!std::equal(std::begin(left.c), std::end(left.c), std::begin(right.c))) return false;
        const double aw = a.weight(i, j), bw = b.weight(i, j);
        if (shift == 0 ? aw != bw : std::scalbn(aw, shift) != bw || std::scalbn(bw, -shift) != aw)
            return false;
    }
    return true;
}

int cartesianAxis(const Vec3 &axis);

bool sameCartesianFrame(const Frame3 &a, const Frame3 &b) {
    const auto equal = [](const Vec3 &x, const Vec3 &y) {
        return std::equal(std::begin(x.c), std::end(x.c), std::begin(y.c));
    };
    return cartesianAxis(a.xDir()) >= 0 && cartesianAxis(a.yDir()) >= 0 &&
           cartesianAxis(a.zDir()) >= 0 && equal(cross(a.xDir(), a.yDir()), a.zDir()) &&
           equal(a.origin(), b.origin()) && equal(a.xDir(), b.xDir()) &&
           equal(a.yDir(), b.yDir()) && equal(a.zDir(), b.zDir());
}

}
SurfaceMappingBoundResult planarMappingResidualBound(
    const Surface &source, const Surface &target, const SurfaceWrapOptions &options,
    double scaleU, double scaleV, const Surface &image, Interval u, Interval v, double budget) {
    cancellationPoint();
    try {
        if (!std::isfinite(u.lo) || !std::isfinite(u.hi) || !(u.lo < u.hi) ||
            !std::isfinite(v.lo) || !std::isfinite(v.hi) || !(v.lo < v.hi) ||
            !std::isfinite(budget) || !(budget > 0) || !std::isfinite(scaleU) || !(scaleU > 0) ||
            !std::isfinite(scaleV) || !(scaleV > 0) || !std::isfinite(options.angle) ||
            !std::isfinite(options.normalOffset) || !std::isfinite(options.anchor.x()) ||
            !std::isfinite(options.anchor.y()) || !std::isfinite(options.shift.x()) || !std::isfinite(options.shift.y())) throw ProofFailed{};
        const auto *plane = dynamic_cast<const Plane *>(&source);
        const auto *t = dynamic_cast<const BSplineSurface *>(&target);
        const auto *flat = dynamic_cast<const Plane *>(&target);
        const auto *emitted = dynamic_cast<const BSplineSurface *>(&image);
        if (!emitted || options.rigid) throw Unsupported{};
        const auto *imagePlacement = emitted->basis() ? &emitted->placement() : nullptr;
        const auto *f = imagePlacement ? emitted->basis().get() : emitted;
        const auto role = flat && plane ? SplineRole::PlaneToPlaneImage : SplineRole::PlanarMappingImage;
        const bool rationalImage = validate(*f, role);
        const BSplineSurface *graph = nullptr;
        const Transform3 *sourcePlacement = nullptr;
        bool fullProjection = false;
        const auto &frame = options.sourcePlane;
        const bool inclined = frame.xDir().z() != 0. || frame.yDir().z() != 0.;
        if (!plane) {
            const auto *spline = dynamic_cast<const BSplineSurface *>(&source);
            if (!spline) throw Unsupported{};
            const auto *native = spline->basis().get();
            sourcePlacement = native ? &spline->placement() : nullptr;
            graph = mappingSourceSpline(native ? *native : *spline, u, v, maxGrevilleDegree,
                                        SourceGraphFamily::FullProjection);
            if (!graph) throw Unsupported{};
            fullProjection = !t || inclined || sourcePlacement || rationalImage || graph->isUPeriodic() || graph->isVPeriodic();
            if (!fullProjection) {
                const bool cartesian = graph->isRational()
                    ? rationalGraphCoordinate(*graph, true) && rationalGraphCoordinate(*graph, false)
                    : graphCoordinates(*graph, 0, 1);
                fullProjection = !cartesian;
            }
        }
        if (flat && graph && !sourcePlacement && !imagePlacement &&
            scaleU == 1. && scaleV == 1. && options.angle == 0. && options.normalOffset == 0. &&
            options.anchor.x() == 0. && options.anchor.y() == 0. &&
            options.shift.x() == 0. && options.shift.y() == 0. &&
            sameCartesianFrame(frame, flat->frame()) && sameNativePeriodicGraph(*graph, *f)) {
            // Position is preserved exactly on the identity plane. Identical
            // native coefficients use the same reduction on both sides of
            // each seam. Check the extreme phases with the usual
            // representability guard, without enumerating the interior turns.
            for (bool alongU : {true, false}) {
                if (!(alongU ? graph->isUPeriodic() : graph->isVPeriodic())) continue;
                const auto interval = alongU ? u : v;
                const auto domain = alongU ? graph->uDomain() : graph->vDomain();
                for (double end : {interval.lo, interval.hi})
                    forEachPeriodTranslation(I(end), domain, ParameterWrap::Remainder, [](I) {});
            }
            return {SurfaceMappingBoundStatus::Certified, 0.};
        }
        const auto *extrusion = dynamic_cast<const ExtrusionSurface *>(&target);
        const auto *revolution = dynamic_cast<const RevolutionSurface *>(&target);
        const auto canonical = canonicalRevolution(target);
        const auto basis = extrusion ? profileBasis(*extrusion->curve())
            : revolution ? profileBasis(*revolution->meridian()) : ProfileBasis{};
        const auto angular = t ? std::nullopt : angularExtrusion(target, basis);
        if (!t && !flat && !extrusion && !angular && !revolution && !canonical) throw Unsupported{};
        const Plane xy{Frame3(fullProjection ? frame.origin() : Vec3{}, Vec3(0., 0., 1.), Vec3(1., 0., 0.))};
        auto mapped = mapping(plane ? *plane : xy, options, scaleU, scaleV);
        if (fullProjection) {
            const I c(std::cos(options.angle)), s(std::sin(options.angle));
            const I x(frame.xDir().z()), y(frame.yDir().z());
            mapped.sourceGraph = SourceGraph{graph, I(frame.zDir().z()),
                {(c * x - s * y) / I(scaleU), (s * x + c * y) / I(scaleV)}, {}, point(frame.origin()), sourcePlacement};
            mapped.layout = UVLayout::Oblique;
        } else if (graph) {
            mapped.sourceGraph = SourceGraph{graph, I(frame.zDir().z()), {I(0.), I(0.)}};
        }
        const I heightRange = range(mapped.height, u, v);
        if (!finite(heightRange)) throw ProofFailed{};
        const bool useScaledBound = !constant(mapped.height) && !strictSign(heightRange);
        if (t) return proveImage(targetSurface(*t), *f, mapped, u, v, budget, useScaledBound, rationalImage, imagePlacement);
        if (flat) return proveImage(FlatTarget{flat->frame(), point(flat->frame().origin())}, *f,
                                    mapped, u, v, budget, useScaledBound, rationalImage, imagePlacement);
        if (angular)
            return proveImage(*angular, *f, mapped, u, v, budget, useScaledBound, rationalImage, imagePlacement);
        if (canonical)
            return proveImage(*canonical, *f, mapped, u, v, budget, useScaledBound, rationalImage, imagePlacement);
        if (revolution) {
            const auto p = analyticProfile(basis.curve);
            if (!p) {
                const auto &spline = splineBasis(basis);
                const RevolvedSpline meridian{point(revolution->axisPoint()), point(revolution->axisDirection()),
                    {spline.poles().front(), basis}, spline, revolution->vDomain()};
                return proveImage(meridian, *f, mapped, u, v, budget, useScaledBound, rationalImage, imagePlacement);
            }
            const RevolvedMeridian meridian{point(revolution->axisPoint()), point(revolution->axisDirection()),
                {p->center, basis}, *p, basis.trim};
            return proveImage(meridian, *f, mapped, u, v, budget, useScaledBound, rationalImage, imagePlacement);
        }
        const auto profile = extrudedProfile(*extrusion, basis);
        return proveImage(profile, *f, mapped, u, v, budget, useScaledBound, rationalImage, imagePlacement);
    } catch (const Unsupported &) { return {}; }
      catch (const ProofFailed &) { return {SurfaceMappingBoundStatus::Failed, infinity}; }
}
namespace {
constexpr int maxTraceSplineDegree = 8;
constexpr int maxTraceSupportDegree = 5;
// Along a degree-p trace the surface with total degree s composes to
// degree sp, and the factored rational normal to at most (3s-2)p.
constexpr int maxTraceSurfaceDegree = 48;
constexpr int maxTraceResidualDegree = 3 * maxTraceSurfaceDegree;
constexpr int maxTraceProjectionDegree = surface_bounds::maxUnivariateProductDegree;
constexpr std::size_t directTraceProjectionLimit = 64;
constexpr std::size_t linearProjectionCostLimit = 112;
bool exactProduct(double a, double b, double &result);
bool exactZeroSum(const double *first, std::size_t count);

template<class Coordinate, class Weight, class Visit>
bool affineBezierCoordinate(int degree, Coordinate x, Weight w, Visit visit) {
    const double first = x(0), last = x(degree);
    // Degree-elevate XW to degree p+1 and compare it with W times the
    // affine coordinate. The first and last coefficients already agree.
    for (int i = 1; i <= degree; ++i) {
        visit();
        double wi, previous, a, b, c, d;
        if (!exactProduct(w(i), double(degree + 1 - i), wi) ||
            !exactProduct(w(i - 1), double(i), previous) ||
            !exactProduct(wi, x(i), a) || !exactProduct(wi, first, b) ||
            !exactProduct(previous, x(i - 1), c) || !exactProduct(previous, last, d))
            return false;
        const double terms[]{a, -b, c, -d};
        if (!exactZeroSum(terms, 4)) return false;
    }
    return true;
}

// Reduce only after proving the same affine parameterization on the
// whole Bezier span, with or without an explicit denominator.
std::optional<BSplineCurve<2>> affineTrace(const BSplineCurve<2> &s, Work &work) {
    const int degree = s.degree();
    if (s.poleCount() > int(maxPoles) || s.poleCount() != degree + 1) return {};
    const auto &k = s.knots();
    const auto domain = s.domain();
    if (!knotsValid(k, degree, s.poleCount()) || k.front() != domain.lo || k.back() != domain.hi) return {};
    const auto &p = s.poles();
    if (degree > maxGrevilleDegree || s.isRational()) {
        const auto weight = [&](int i) { return s.weight(i); };
        for (int axis = 0; axis < 2; ++axis) {
            const auto coordinate = [&](int i) { return p[i][axis]; };
            if (!affineBezierCoordinate(degree, coordinate, weight, [&] { work.visit(); })) return {};
        }
    } else {
        // Preserve the exact sum for low-degree polynomial controls,
        // even when multiplying by the integer coefficient would round.
        for (int i = 1; i < degree; ++i) {
            cancellationPoint();
            for (int axis = 0; axis < 2; ++axis) {
                std::array<double, 2 * maxGrevilleDegree> terms;
                std::fill_n(terms.begin(), degree - i, p.front()[axis]);
                std::fill_n(terms.begin() + degree - i, i, p.back()[axis]);
                std::fill_n(terms.begin() + degree, degree, -p[i][axis]);
                if (!exactZeroSum(terms.data(), std::size_t(2 * degree))) return {};
            }
        }
    }
    return BSplineCurve<2>{1, {domain.lo, domain.lo, domain.hi, domain.hi}, {p.front(), p.back()}};
}

I traceRationalHull(const P &numerator, const P &weight, double minimumWeight) {
    if (numerator.size() != weight.size()) throw ProofFailed{};
    const I correlated = surface_bounds::coefficientRatioHull(numerator, weight);
    if (finite(correlated)) return correlated;
    const I interval = hull(weight);
    return hull(numerator) / I(std::max(minimumWeight, interval.lo), interval.hi);
}

struct TraceCoordinates {
    std::array<P, 2> uv;
    P weight;
    double minimumWeight = 1.;
    std::array<I, 2> poleBounds{surface_bounds::whole(), surface_bounds::whole()};

    I range(int axis) const {
        // On a native knot span the B-spline basis is nonnegative. Positive
        // weights preserve the convex hull of the Euclidean poles, even if
        // the outward-rounded Bernstein range straddles the support boundary.
        const auto restrictToPoles = [&](I bounds) {
            return I(std::max(bounds.lo, poleBounds[axis].lo), std::min(bounds.hi, poleBounds[axis].hi));
        };
        if (weight.empty()) return restrictToPoles(hull(uv[axis]));
        return restrictToPoles(traceRationalHull(uv[axis], weight, minimumWeight));
    }
};

struct OffsetTrace {
    const Line<2> *line;
    const BSplineCurve<2> *spline;

    TraceCoordinates coordinates(Interval t) const {
        if (line) {
            // An affine trace has just its two endpoint values as Bernstein
            // coefficients. Preserve exact endpoints and bound inexact ones.
            const auto at = [&](int axis, double value) {
                const double origin = line->origin()[axis], direction = line->direction()[axis];
                double product;
                if (exactProduct(direction, value, product))
                    return surface_bounds::pointSum(origin, product);
                const double coordinate = std::fma(direction, value, origin);
                return outward(coordinate, coordinate);
            };
            return {{P{at(0, t.lo), at(0, t.hi)}, P{at(1, t.lo), at(1, t.hi)}}, {}};
        }

        const auto &knots = spline->knots();
        const int degree = spline->degree();
        const int cell = containing(knots, degree, spline->poleCount(), t);
        const auto b = basis(knots, cell, P{I(t.lo), I(t.hi)}, degree);
        TraceCoordinates trace{{P{I(0)}, P{I(0)}}, {}};
        const bool rational = spline->isRational();
        double scale = 1.;
        if (rational) {
            const auto first = spline->weights().begin() + cell - degree;
            scale = *std::max_element(first, first + degree + 1);
            trace.weight = P{I(0)};
        }
        const auto &firstPole = spline->poles()[std::size_t(cell - degree)];
        trace.poleBounds = {I(firstPole.x()), I(firstPole.y())};
        for (int i = 0; i <= degree; ++i) {
            const int index = cell - degree + i;
            const Vec2 &pole = spline->poles()[std::size_t(index)];
            const I weight = rational ? I(spline->weight(index)) / I(scale) : I(1);
            const auto value = scaled(b[std::size_t(i)], weight);
            for (int axis = 0; axis < 2; ++axis) {
                trace.uv[axis] = sum(std::move(trace.uv[axis]), scaled(value, I(pole[axis])));
                auto &bounds = trace.poleBounds[axis];
                bounds.lo = std::min(bounds.lo, pole[axis]);
                bounds.hi = std::max(bounds.hi, pole[axis]);
            }
            if (rational) {
                trace.weight = sum(std::move(trace.weight), value);
                trace.minimumWeight = std::min(trace.minimumWeight, weight.lo);
            }
        }
        return trace;
    }
};

struct TraceSpanPair { int source, image; };
std::vector<TraceSpanPair> traceSpanPairs(const BSplineSurface &source, const BSplineSurface &image,
                                        bool alongU, I query, Work &work) {
    const auto sourceDomain = alongU ? source.uDomain() : source.vDomain();
    const auto imageDomain = alongU ? image.uDomain() : image.vDomain();
    if (!sourceDomain.contains(query.lo) || !sourceDomain.contains(query.hi) ||
        !imageDomain.contains(query.lo) || !imageDomain.contains(query.hi)) return {};

    const auto &a = alongU ? source.uKnots() : source.vKnots();
    const auto &b = alongU ? image.uKnots() : image.vKnots();
    std::vector<TargetCell> first, second;
    try {
        first = cells(a, alongU ? source.uDegree() : source.vDegree(),
            alongU ? source.uPoleCount() : source.vPoleCount(), query, sourceDomain, ParameterWrap::None);
        second = cells(b, alongU ? image.uDegree() : image.vDegree(),
            alongU ? image.uPoleCount() : image.vPoleCount(), query, imageDomain, ParameterWrap::None);
    } catch (const ProofFailed &) {
        // Too many candidate spans for this node: split the trace first.
        return {};
    }
    std::vector<TraceSpanPair> pairs;
    auto start = second.begin();
    for (const auto &x : first) {
        while (start != second.end() && b[start->span + 1] < a[x.span]) ++start;
        for (auto y = start; y != second.end() && b[y->span] <= a[x.span + 1]; ++y) {
            work.visit();
            if (pairs.size() == maxCells) return {};
            pairs.push_back({x.span, y->span});
        }
    }
    return pairs;
}

P traceProduct(const P &a, const P &b) {
    if (a.size() == 1) return scaled(b, a.front());
    if (b.size() == 1) return scaled(a, b.front());
    return surface_bounds::product<maxTraceResidualDegree, ProofFailed>(a, b);
}

double traceNormalOffsetUpper(const std::array<P, 3> &delta, const std::array<P, 3> &su,
                              const std::array<P, 3> &sv, const std::array<P, 3> &normal,
                              const P &height) {
    const double lower = regularNormalLower(su, sv, normal);
    if (!(lower > 0.)) return infinity;
    return projectedNormalUpper(delta, normal, hull(height), height, lower, traceProduct);
}

template<class Multiply>
double signedTraceNormalUpper(const std::array<P, 3> &delta, const std::array<P, 3> &normal,
                              const P &weight, double lowerWeight, double distance,
                              Multiply multiply) {
    const double lowerSquaredWeight = (I(lowerWeight) * I(lowerWeight)).lo;
    if (!(lowerSquaredWeight > 0.)) return infinity;
    // A signed component of C is a positive pointwise lower bound on |C|.
    // Keep that component in the denominator instead of dividing by its
    // minimum, which can be tiny near the low-weight end of a rational trace.
    std::size_t axis = 0;
    double componentLower = 0.;
    double sign = 1.;
    for (std::size_t i = 0; i < normal.size(); ++i) {
        const I range = hull(normal[i]);
        const double lower = std::max(range.lo, -range.hi);
        if (lower > componentLower) {
            axis = i;
            componentLower = lower;
            sign = range.lo > 0. ? 1. : -1.;
        }
    }
    if (!(componentLower > 0.)) return infinity;
    const P component = scaled(normal[axis], I(sign));
    const P projectedWeight = multiply(weight, component);
    const double lowerProjectedWeight = (I(lowerWeight) * I(componentLower)).lo;
    const I alignment = traceRationalHull(polynomialDot(delta, normal, multiply),
                                         projectedWeight, lowerProjectedWeight);
    const double forward = distance > 0. ? alignment.lo : -alignment.hi;
    if (!finite(alignment) || forward < 0.) return infinity;

    I transverseSquared;
    for (const auto &crossComponent : polynomialCross(delta, normal, multiply)) {
        const I m(magnitude(traceRationalHull(crossComponent, projectedWeight, lowerProjectedWeight)));
        transverseSquared = transverseSquared + m * m;
    }
    const P squaredWeight = multiply(weight, weight);
    const I intendedLengthSquared = I(distance) * I(distance);
    const P squaredResidual = sum(polynomialDot(delta, delta, multiply),
                                  scaled(squaredWeight, intendedLengthSquared), true);
    const I lengthError(magnitude(traceRationalHull(squaredResidual, squaredWeight, lowerSquaredWeight)));

    // Divide by an upper bound on |C|/component to recover a lower
    // bound on the signed axial component of the physical displacement.
    I squaredNormalRatio(1.);
    for (std::size_t i = 0; i < normal.size(); ++i) {
        if (i == axis) continue;
        const I m(magnitude(traceRationalHull(normal[i], component, componentLower)));
        squaredNormalRatio = squaredNormalRatio + m * m;
    }
    const I parallel = I(forward) / I(squareRoot(squaredNormalRatio).hi);
    return signedOffsetComponentsUpper(transverseSquared, lengthError,
                                       I(std::abs(distance)) + I(std::max(0., parallel.lo)));
}

double rationalTraceUpper(const TargetSurface &support, int cu, int cv, const TraceCoordinates &trace,
                          const VectorPolynomial &image, const P &imageDenominator,
                          double minimumImageDenominator, double distance, double budget, Work &work) {
    const auto &s = support.base;
    const auto pole = homogeneousSpanPoles(s, cu, cv, support.nativeOrigin);
    const P *weight = trace.weight.empty() ? nullptr : &trace.weight;
    constexpr auto layout = UVLayout::DiagonalU;
    auto h = homogeneousSurfaceOn<maxTraceSurfaceDegree>(s, cu, cv, trace.uv[0], trace.uv[1], layout, pole, weight);
    placeVectors(h, support.placement);
    const auto &w = h[3].values;
    const I supportWeight = hull(w);
    // Each candidate span is evaluated over the whole trace subinterval.
    // Its positive native weights alone do not cover that extrapolation.
    if (!finite(supportWeight) || !(supportWeight.lo > 0.)) return infinity;
    const double denominatorLower = (I(supportWeight.lo) * I(minimumImageDenominator)).lo;
    if (!(denominatorLower > 0.)) return infinity;

    // The image and support carry their composed denominators. On
    // a rational trace the image also carries the UV weight to the
    // total degree of its native surface.
    std::array<P, 3> delta;
    for (int k = 0; k < 3; ++k)
        delta[k] = sum(traceProduct(image[k].values, w), traceProduct(h[k].values, imageDenominator), true);
    if (distance == 0.) return (squareRoot(squaredUpper(delta)) / I(denominatorLower)).hi;

    const auto homogeneousDerivative = [&](bool alongU) {
        return derivativeTensor<4, maxTraceSurfaceDegree>(s, cu, cv, trace.uv[0], trace.uv[1],
                                                         alongU, layout, pole, weight);
    };
    auto du = homogeneousDerivative(true), dv = homogeneousDerivative(false);
    placeVectors(du, support.placement);
    placeVectors(dv, support.placement);
    const auto numerator = [](PolynomialTuple<4> &jet) {
        return std::array<P, 3>{std::move(jet[0].values), std::move(jet[1].values), std::move(jet[2].values)};
    };
    const auto pointNumerator = numerator(h), hu = numerator(du), hv = numerator(dv);
    const auto &wu = du[3].values;
    const auto &wv = dv[3].values;
    const auto uvCross = polynomialCross(hu, hv, traceProduct);
    const auto uPointCross = polynomialCross(hu, pointNumerator, traceProduct);
    const auto pointVCross = polynomialCross(pointNumerator, hv, traceProduct);

    // Tu = W Hu - Wu H and Tv = W Hv - Wv H. Expand (Tu x Tv)/W
    // before taking bounds, dropping one positive W from the normal.
    std::array<P, 3> tu, tv, normal;
    for (int k = 0; k < 3; ++k) {
        tu[k] = sum(traceProduct(w, hu[k]), traceProduct(wu, pointNumerator[k]), true);
        tv[k] = sum(traceProduct(w, hv[k]), traceProduct(wv, pointNumerator[k]), true);
        normal[k] = sum(sum(traceProduct(w, uvCross[k]), traceProduct(wv, uPointCross[k]), true),
                        traceProduct(wu, pointVCross[k]), true);
    }
    const double lower = regularNormalLower(tu, tv, normal, supportWeight.lo);
    if (!(lower > 0.)) return infinity;
    const P denominator = traceProduct(w, imageDenominator);
    const P height = scaled(denominator, I(distance));
    const I heightRange = hull(height);
    const auto physicalBound = [denominatorLower](double bound) {
        return (I(bound) / I(denominatorLower)).hi;
    };
    // The homogeneous residual (including height) uses both composed
    // denominators. The factored normal has degree at most (3s-2)p. Try the cheaper cone before
    // spending work on the wide product that retains their correlation.
    const auto residualSize = std::max({delta[0].size(), delta[1].size(), delta[2].size(), height.size()});
    const auto normalSize = std::max({normal[0].size(), normal[1].size(), normal[2].size()});
    const auto projectedDegree = residualSize + normalSize - 2;
    const auto multiply = [](const P &a, const P &b) {
        if (a.size() + b.size() - 2 <= maxTraceResidualDegree) return traceProduct(a, b);
        return surface_bounds::product<maxTraceProjectionDegree, ProofFailed>(a, b);
    };
    double oriented = infinity;
    if (projectedDegree > directTraceProjectionLimit) {
        const double cone = physicalBound(projectedNormalUpper(delta, normal, heightRange, height,
                                                               lower, traceProduct, true));
        if (cone <= budget || projectedDegree > maxTraceProjectionDegree) return cone;
        // Beyond the original limit, charge for the quadratic growth
        // of Bernstein products while retaining the same total work budget.
        const auto projectionCost = (projectedDegree * projectedDegree + linearProjectionCostLimit - 1)
            / linearProjectionCostLimit;
        work.visit(std::max(projectedDegree, projectionCost));
        if (residualSize - 1 <= maxTraceProjectionDegree / 2)
            oriented = signedTraceNormalUpper(delta, normal, denominator, denominatorLower, distance, multiply);
        if (oriented <= budget) return oriented;
    }
    return std::min(oriented, physicalBound(projectedNormalUpper(delta, normal, heightRange, height,
                                                                lower, multiply)));
}

double traceUpper(const TargetSurface &support, const BSplineSurface &image,
                  double distance, const TraceCoordinates &trace, double budget, Work &work,
                  bool rationalImage, const ImagePlacement *imagePlacement) {
    const auto &source = support.base;
    const auto &imageOrigin = imagePlacement ? imagePlacement->nativeOrigin : support.worldOrigin;
    const auto &uv = trace.uv;
    const auto us = traceSpanPairs(source, image, true, trace.range(0), work);
    const auto vs = traceSpanPairs(source, image, false, trace.range(1), work);
    if (us.empty() || vs.empty() || us.size() > maxCells / vs.size()) return infinity;

    constexpr auto layout = UVLayout::DiagonalU;
    const auto pole = [&](int i, int j) { return point(source.pole(i, j)); };
    const P *weight = trace.weight.empty() ? nullptr : &trace.weight;
    Polynomial imageWeight(I(1));
    P promoteSource{I(1)};
    double denominatorLower = 1.;
    const int sourceDegree = source.uDegree() + source.vDegree();
    const int imageDegree = image.uDegree() + image.vDegree();
    if (weight && !rationalImage) {
        const I range = hull(*weight);
        const double lowerW = std::max(trace.minimumWeight, range.lo);
        if (!(lowerW > 0.) || !finite(range) || lowerW > range.hi) return infinity;
        I lower(1.);
        for (int degree = 1; degree <= imageDegree; ++degree) {
            imageWeight.values = traceProduct(imageWeight.values, *weight);
            lower = lower * I(lowerW);
            if (!support.rational && degree == imageDegree - sourceDegree) promoteSource = imageWeight.values;
        }
        imageWeight.u = int(imageWeight.values.size()) - 1;
        denominatorLower = std::max(lower.lo, hull(imageWeight).lo);
        if (!(denominatorLower > 0.)) return infinity;
    }
    double upper = 0.;
    const auto degree = uv[0].size() - 1;
    const auto degreeCost = degree < 4 ? 1 : degree - 2;
    constexpr std::size_t bicubicSexticDegree = 36;
    const auto compositionDegree = std::size_t(std::max(sourceDegree, imageDegree)) * degree;
    const auto baseCost = (weight ? 24 : (degree > 1 ? 16 : 4)) * degreeCost;
    const auto unitCost = bicubicSexticDegree * bicubicSexticDegree;
    const auto cost = baseCost * std::max(std::size_t(1),
        (compositionDegree * compositionDegree + unitCost - 1) / unitCost);
    // A rational trace gives even a polynomial support its own
    // denominator. Cross-multiply when the image has native weights or
    // its trace weight needs fewer powers than the support's.
    const bool homogeneousSupport = support.rational ||
        (weight && (rationalImage || sourceDegree > imageDegree));
    for (const auto u : us) for (const auto v : vs) {
        work.visit(homogeneousSupport ? 2 * cost : cost);
        VectorPolynomial actual;
        P nativeWeight;
        if (rationalImage) {
            const auto pole = homogeneousSpanPoles(image, u.image, v.image, imageOrigin);
            auto h = homogeneousSurfaceOn<maxTraceSurfaceDegree>(image, u.image, v.image, uv[0], uv[1],
                                                                layout, pole, weight);
            placeImage(h, imagePlacement);
            actual = {std::move(h[0]), std::move(h[1]), std::move(h[2])};
            nativeWeight = std::move(h[3].values);
        } else {
            actual = surfaceOn<maxTraceSurfaceDegree>(image, u.image, v.image, uv[0], uv[1],
                                                      imageOrigin, layout, weight);
            // A rational trace makes even a polynomial image homogeneous.
            // Its translation must carry the same denominator as the poles.
            placeImage(actual, imagePlacement, weight ? &imageWeight : nullptr);
        }
        const auto &denominator = rationalImage ? nativeWeight : imageWeight.values;
        const I nativeRange = rationalImage ? hull(denominator) : I(denominatorLower);
        if (!finite(nativeRange) || !(nativeRange.lo > 0.)) return infinity;
        const double lower = nativeRange.lo;
        if (homogeneousSupport) {
            const double bound = rationalTraceUpper(support, u.source, v.source, trace, actual,
                                                   denominator, lower, distance, budget, work);
            if (!(bound <= budget)) return infinity;
            upper = std::max(upper, bound);
            continue;
        }
        auto wanted = surfaceOn<maxTraceSurfaceDegree>(source, u.source, v.source, uv[0], uv[1],
                                                       support.nativeOrigin, layout, weight);
        placeVectors(wanted, support.placement);
        std::array<P, 3> delta;
        const auto &lift = rationalImage ? nativeWeight : promoteSource;
        for (int axis = 0; axis < 3; ++axis)
            delta[axis] = sum(std::move(actual[axis].values),
                rationalImage || lift.size() > 1 ? traceProduct(wanted[axis].values, lift) : std::move(wanted[axis].values), true);

        double bound = squareRoot(squaredUpper(delta)).hi;
        if (distance != 0.) {
            const auto derivatives = [&](bool alongU) {
                // Both natural tangent numerators carry the same positive
                // W power. This factor cancels in the oriented normal.
                auto jet = derivativeTensor<3, maxTraceSurfaceDegree>(source, u.source, v.source, uv[0], uv[1],
                                                                     alongU, layout, pole, weight);
                placeVectors(jet, support.placement);
                return std::array<P, 3>{std::move(jet[0].values), std::move(jet[1].values), std::move(jet[2].values)};
            };
            const auto su = derivatives(true), sv = derivatives(false);
            bound = traceNormalOffsetUpper(delta, su, sv, polynomialCross(su, sv, traceProduct),
                                           scaled(denominator, I(distance)));
        }
        if (weight || rationalImage) bound = (I(bound) / I(lower)).hi;
        if (!(bound <= budget)) return infinity;
        upper = std::max(upper, bound);
    }
    return upper;
}

double proveTrace(const TargetSurface &support, const BSplineSurface &image,
                  const OffsetTrace &trace, Interval t, double distance, double budget, int depth, Work &work,
                  bool rationalImage, const ImagePlacement *imagePlacement) {
    work.visit();
    const double upper = traceUpper(support, image, distance, trace.coordinates(t), budget, work,
                                    rationalImage, imagePlacement);
    if (upper <= budget) return upper;
    const double middle = .5 * t.lo + .5 * t.hi;
    if (depth == maxDepth || !(t.lo < middle && middle < t.hi)) throw ProofFailed{};
    const double left = proveTrace(support, image, trace, {t.lo, middle}, distance, budget,
                                   depth + 1, work, rationalImage, imagePlacement);
    return std::max(left, proveTrace(support, image, trace, {middle, t.hi}, distance, budget,
                                     depth + 1, work, rationalImage, imagePlacement));
}
}

SurfaceMappingBoundResult offsetTraceResidualBound(
    const Surface &source, const Surface &image, const Curve<2> &pcurve,
    Interval range, double distance, double budget) {
    cancellationPoint();
    try {
        if (!range.isFinite() || !(range.lo < range.hi) || !std::isfinite(distance)
            || !std::isfinite(budget) || !(budget > 0.)) throw ProofFailed{};
        const auto *a = dynamic_cast<const BSplineSurface *>(&source);
        const auto *emitted = dynamic_cast<const BSplineSurface *>(&image);
        if (!a || !emitted || a->isUPeriodic() || a->isVPeriodic() ||
            a->uDegree() > maxTraceSupportDegree || a->vDegree() > maxTraceSupportDegree) throw Unsupported{};

        // TrimmedCurve preserves the native parameter. Walk each domain
        // iteratively and charge the wrappers to the same proof budget.
        Work work;
        const Curve<2> *curve = &pcurve;
        while (const auto *trim = dynamic_cast<const TrimmedCurve<2> *>(curve)) {
            work.visit();
            const auto domain = trim->domain();
            if (!domain.contains(range.lo) || !domain.contains(range.hi)) throw ProofFailed{};
            curve = trim->basis().get();
        }
        OffsetTrace trace{dynamic_cast<const Line<2> *>(curve), dynamic_cast<const BSplineCurve<2> *>(curve)};
        std::optional<BSplineCurve<2>> reduced;
        if (trace.spline && trace.spline->degree() > 6) {
            reduced = affineTrace(*trace.spline, work);
            if (reduced) trace.spline = &*reduced;
        }
        if (!trace.line && (!trace.spline || trace.spline->degree() > maxTraceSplineDegree))
            throw Unsupported{};
        const auto support = targetSurface(*a);
        const auto &skin = emitted->basis() ? *emitted->basis() : *emitted;
        const bool rationalImage = validate(skin, SplineRole::MappingImage);
        const int traceDegree = trace.spline ? trace.spline->degree() : 1;
        const int surfaceDegree = std::max(a->uDegree() + a->vDegree(), skin.uDegree() + skin.vDegree());
        if (traceDegree * surfaceDegree > maxTraceSurfaceDegree) throw Unsupported{};
        const auto centered = emitted->basis() ? std::optional<ImagePlacement>{
            centeredImagePlacement(skin, emitted->placement(), support)} : std::nullopt;

        std::vector<double> intervals{range.lo, range.hi};
        if (trace.spline) {
            const auto &q = *trace.spline;
            if (q.poleCount() > int(maxPoles) || !knotsValid(q.knots(), q.degree(), q.poleCount())
                || !q.domain().contains(range.lo) || !q.domain().contains(range.hi)) throw ProofFailed{};
            intervals = cuts(q.knots(), range);
            if (intervals.size() > maxVisits) throw ProofFailed{};
        }
        double upper = 0.;
        for (std::size_t i = 1; i < intervals.size(); ++i)
            upper = std::max(upper, proveTrace(support, skin, trace, {intervals[i - 1], intervals[i]},
                distance, budget, 0, work, rationalImage, centered ? &*centered : nullptr));
        return {SurfaceMappingBoundStatus::Certified, upper};
    } catch (const Unsupported &) { return {}; }
      catch (const ProofFailed &) { return {SurfaceMappingBoundStatus::Failed, infinity}; }
}

namespace {
// Expansion addition keeps the exact sum of the binary64 data. A projected
// pole must reproduce its Greville parameter exactly, even on a long chart.
bool proveExpansionSum(const double *first, std::size_t count, bool allowPositive) {
    std::array<double, 16> expansion{};
    if (count > expansion.size()) return false;
    std::size_t size = 0;
    for (const double *value = first; value != first + count; ++value) {
        double term = *value;
        if (!std::isfinite(term) || std::abs(term) > std::numeric_limits<double>::max() / 16)
            return false;
        std::size_t next = 0;
        for (std::size_t j = 0; j < size; ++j) {
            const double sum = term + expansion[j];
            const double high = sum - term;
            const double low = (term - (sum - high)) + (expansion[j] - high);
            if (low != 0.) expansion[next++] = low;
            term = sum;
        }
        if (term != 0.) expansion[next++] = term;
        size = next;
    }
    if (size == 0) return true;
    if (!allowPositive || !(expansion[size - 1] > 0.)) return false;
    // The expansion represents the sum exactly. Compare its positive
    // head against an outward bound for all the smaller terms.
    I tail;
    for (std::size_t j = 0; j + 1 < size; ++j) tail = tail + I(std::abs(expansion[j]));
    return expansion[size - 1] > tail.hi;
}
bool exactZeroSum(const double *first, std::size_t count) {
    return proveExpansionSum(first, count, false);
}
bool exactNonnegativeSum(std::initializer_list<double> terms) {
    return proveExpansionSum(terms.begin(), terms.size(), true);
}
bool exactZeroSum(std::initializer_list<double> terms) {
    return exactZeroSum(terms.begin(), terms.size());
}

int cartesianAxis(const Vec3 &axis) {
    int coordinate = -1;
    for (int k = 0; k < 3; ++k) {
        if (axis[k] == 0.) continue;
        if (coordinate >= 0 || std::abs(axis[k]) != 1.) return -1;
        coordinate = k;
    }
    return coordinate;
}

bool grevilleCoordinate(double pole, const std::vector<double> &knots, int index, int degree) {
    if (degree == 1) return pole == knots[index + 1];
    std::array<double, 2 * maxGrevilleDegree> terms;
    if (degree < 2 || degree > maxGrevilleDegree) return false;
    for (int i = 0; i < degree; ++i) {
        terms[2 * i] = knots[index + i + 1];
        terms[2 * i + 1] = -pole;
    }
    return exactZeroSum(terms.data(), 2 * std::size_t(degree));
}

// Return false when a product cannot be represented exactly. Retain a
// margin from underflow so the FMA residual cannot round a nonzero error to 0.
bool exactProduct(double a, double b, double &result) {
    result = a * b;
    return a == 0. || b == 0. ||
           (std::isfinite(result) && std::abs(result) > 0x1p-900 && std::fma(a, b, -result) == 0.);
}

bool affineRationalCoordinate(const BSplineSurface &s, bool alongU, int coordinate) {
    const int degree = alongU ? s.uDegree() : s.vDegree();
    const auto &knots = alongU ? s.uKnots() : s.vKnots();
    const auto domain = alongU ? s.uDomain() : s.vDomain();
    const int count = alongU ? s.uPoleCount() : s.vPoleCount();
    const int rows = alongU ? s.vPoleCount() : s.uPoleCount();
    if (knots.front() != domain.lo || knots.back() != domain.hi) return false;
    if (count != degree + 1) {
        // Weights constant in this direction cancel from the affine
        // coordinate even when they vary along the other direction.
        for (int row = 0; row < rows; ++row) {
            const double weight = alongU ? s.weight(0, row) : s.weight(row, 0);
            for (int i = 0; i < count; ++i) {
                cancellationPoint();
                const auto p = alongU ? s.pole(i, row) : s.pole(row, i);
                if ((alongU ? s.weight(i, row) : s.weight(row, i)) != weight ||
                    !grevilleCoordinate(p[coordinate], knots, i, degree))
                    return false;
            }
        }
        return true;
    }
    for (int row = 0; row < rows; ++row) {
        cancellationPoint();
        const auto x = [&](int i) { return (alongU ? s.pole(i, row) : s.pole(row, i))[coordinate]; };
        const auto w = [&](int i) { return alongU ? s.weight(i, row) : s.weight(row, i); };
        if (x(0) != domain.lo || x(degree) != domain.hi) return false;
        if (!affineBezierCoordinate(degree, x, w, [] { cancellationPoint(); })) return false;
    }
    return true;
}

I rationalLinearRate(double w0, double w1, I width) {
    const I low(std::min(w0, w1)), high(std::max(w0, w1));
    // The derivative is w0*w1/W(t)^2 divided by the knot width.
    // Its extrema are at the endpoints.
    return I((low / high).lo, (high / low).hi) / width;
}

// For this tensor form the common weight is independent of U. On a
// linear V span it reparametrizes the straight (Y,Z) segment by a
// strictly increasing fractional linear map. Bound actual derivatives
// on all spans, including those outside the requested Wrap footprint.
bool regularSeparableLinearProjection(const BSplineSurface &s, int axisX, int axisY, int axisZ) {
    const auto &ku = s.uKnots(), &kv = s.vKnots();
    I dx{infinity, -infinity};
    for (int i = 1; i < s.uPoleCount(); ++i) {
        cancellationPoint();
        const I slope = (I(s.pole(i, 0)[axisX]) - I(s.pole(i - 1, 0)[axisX]))
                      / (I(ku[i + 1]) - I(ku[i]));
        if (!finite(slope) || !(slope.lo > 0.)) return false;
        dx = {std::min(dx.lo, slope.lo), std::max(dx.hi, slope.hi)};
    }
    for (int j = 1; j < s.vPoleCount(); ++j) {
        cancellationPoint();
        const auto left = s.pole(0, j - 1), right = s.pole(0, j);
        const I dy = I(right[axisY]) - I(left[axisY]);
        const I dz = I(right[axisZ]) - I(left[axisZ]);
        const I section2 = dy * dy + dz * dz;
        if (!finite(section2) || !(dy.lo > 0.)) return false;
        const I facing = I(1e-6) * squareRoot(section2);
        if (!finite(facing) || !(dy.lo > facing.hi)) return false;

        const double w0 = s.weight(0, j - 1), w1 = s.weight(0, j);
        const I rate = rationalLinearRate(w0, w1, I(kv[j + 1]) - I(kv[j]));
        const I sy = dy * rate, sz = dz * rate, det = dx * sy;
        const I su2 = dx * dx, sv2 = sy * sy + sz * sz;
        if (!finite(su2) || !finite(sv2) || !finite(det)) return false;
        const I threshold = I(angularResolution()) * I(std::max(su2.hi, sv2.hi));
        if (!finite(threshold) || !(det.lo > threshold.hi)) return false;
    }
    return true;
}

// At fixed physical Y, the U tangent has zero Y component. The
// change back to native UV adds a term parallel to the transverse
// tangent, which cancels from the normal.
bool regularAlignedProjectionCell(IP du, const IP &transverse, I shear, I rateV) {
    if (!(du[0].lo > 0.) || !(transverse[1].lo > 0.)) return false;
    const IP normal{I(0.) - du[2] * transverse[1], du[2] * transverse[0] - du[0] * transverse[2],
                    du[0] * transverse[1]};
    const I normal2 = scalar(normal, normal);
    if (!finite(normal2) || !(normal[2].lo > (I(1e-6) * squareRoot(normal2)).hi)) return false;

    IP dv;
    for (std::size_t k = 0; k < du.size(); ++k) {
        du[k] = du[k] + shear * transverse[k];
        dv[k] = rateV * transverse[k];
    }
    const I su2 = scalar(du, du), sv2 = scalar(dv, dv), det = normal[2] * rateV;
    const I threshold = I(angularResolution()) * I(std::max(su2.hi, sv2.hi));
    return finite(su2) && finite(sv2) && finite(det) && det.lo > threshold.hi;
}

// Common Y coordinates on the two V edges let us use physical Y as
// the transverse coordinate. At fixed Y the patch interpolates between
// two rational U curves. Bound their derivatives and the shear from
// converting back to the original UV. The shear cancels from the normal.
bool regularBilinearProjection(const BSplineSurface &s, int axisX, int axisY, int axisZ) {
    const auto &ku = s.uKnots(), &kv = s.vKnots();
    const std::array<int, 3> axes{axisX, axisY, axisZ};
    for (int i = 1; i < s.uPoleCount(); ++i) for (int j = 1; j < s.vPoleCount(); ++j) {
        cancellationPoint();
        const double w00 = s.weight(i - 1, j - 1), w10 = s.weight(i, j - 1);
        const double w01 = s.weight(i - 1, j), w11 = s.weight(i, j);
        const I widthU = I(ku[i + 1]) - I(ku[i]), widthV = I(kv[j + 1]) - I(kv[j]);
        const I rate0 = rationalLinearRate(w00, w10, widthU);
        const I rate1 = rationalLinearRate(w01, w11, widthU);
        const double low = std::min({w00, w01, w10, w11}), high = std::max({w00, w01, w10, w11});
        const I rateV = rationalLinearRate(low, high, widthV);
        if (!(rate0.lo > 0.) || !(rate1.lo > 0.) || !(rateV.lo > 0.)) return false;

        const I a0 = I(w00) / I(high), a1 = I(w10) / I(high);
        const I b0 = I(w01) / I(high), b1 = I(w11) / I(high);
        const I a = hull({a0, a1}), b = hull({b0, b1}), weight = hull({a, b});
        const I skew = I(0., .25) * (a0 * b1 - a1 * b0);
        // Difference in the two fractional U parameters, and U rate
        // of the fractional V parameter, respectively.
        const I delta = skew / (a * b);
        const I shear = skew / (weight * weight * widthU);
        const auto p00 = s.pole(i - 1, j - 1), p10 = s.pole(i, j - 1);
        const auto p01 = s.pole(i - 1, j), p11 = s.pole(i, j);
        IP du, transverse;
        for (std::size_t k = 0; k < axes.size(); ++k) {
            const int axis = axes[k];
            const I edge0 = I(p10[axis]) - I(p00[axis]), edge1 = I(p11[axis]) - I(p01[axis]);
            du[k] = hull({edge0 * rate0, edge1 * rate1});
            transverse[k] = hull({I(p01[axis]) - I(p00[axis]), I(p11[axis]) - I(p10[axis])}) + delta * edge1;
        }
        if (!regularAlignedProjectionCell(du, transverse, shear, rateV)) return false;
    }
    // Shared, ordered Y levels align the cells across U. At any fixed
    // physical Y, positive dX/dU on each cell makes X strictly increasing.
    return true;
}

// The restriction at each V knot is a rational curve in U.
// Do the homogeneous arithmetic on those univariate spans and keep
// only two adjacent rows, so the cost is linear in the support grid.
bool regularLinearVProjection(const BSplineSurface &s, int axisX, int axisY, int axisZ) {
    const auto &ku = s.uKnots(), &kv = s.vKnots();
    const int degree = s.uDegree();
    for (int i = degree; i < s.uPoleCount(); ++i) {
        cancellationPoint();
        if (ku[i] == ku[i + 1]) continue;
        const I widthU = I(ku[i + 1]) - I(ku[i]);
        const auto bu = basis(ku, i, P{I(ku[i]), I(ku[i + 1])}, degree);
        const Vec3 origin = s.pole(i - degree, 0);
        const auto row = [&](int j) {
            std::array<P, 3> h{P(degree + 1), P(degree + 1), P(degree + 1)}; // XW, ZW, W
            for (int k = 0; k <= degree; ++k) {
                const I w(s.weight(i - degree + k, j));
                const auto p = s.pole(i - degree + k, j);
                h[0] = sum(std::move(h[0]), scaled(bu[k], w * (I(p[axisX]) - I(origin[axisX]))));
                h[1] = sum(std::move(h[1]), scaled(bu[k], w * (I(p[axisZ]) - I(origin[axisZ]))));
                h[2] = sum(std::move(h[2]), scaled(bu[k], w));
            }
            return h;
        };
        const I factor = I(degree) / widthU;
        const auto derivative = [degree, factor](const P &p) {
            P coefficients(degree);
            for (int k = 0; k < degree; ++k) coefficients[k] = factor * (p[k + 1] - p[k]);
            return coefficients;
        };
        const auto tangent = [&](const auto &h, int axis) {
            const auto &w = h[2];
            const I range = hull(w);
            return hull(sum(product(derivative(h[axis]), w), product(h[axis], derivative(w)), true))
                / (range * range);
        };

        auto lower = row(0);
        for (int j = 1; j < s.vPoleCount(); ++j) {
            cancellationPoint();
            auto upper = row(j);
            const auto &a = lower[2], &b = upper[2];
            const I wa = hull(a), wb = hull(b), weight = hull({wa, wb});
            const I widthV = I(kv[j + 1]) - I(kv[j]);
            const I rateV = rationalLinearRate(weight.lo, weight.hi, widthV);
            if (!(wa.lo > 0.) || !(wb.lo > 0.) || !(rateV.lo > 0.)) return false;
            const I shear = I(0., .25) * hull(sum(product(derivative(b), a), product(derivative(a), b), true))
                / (weight * weight);
            const auto transverseAt = [&](int axis) {
                return hull(sum(product(upper[axis], a), product(lower[axis], b), true)) / (wa * wb);
            };
            const IP du{hull({tangent(lower, 0), tangent(upper, 0)}), I(0.),
                        hull({tangent(lower, 1), tangent(upper, 1)})};
            const IP transverse{transverseAt(0), I(s.pole(0, j)[axisY]) - I(s.pole(0, j - 1)[axisY]), transverseAt(1)};
            if (!regularAlignedProjectionCell(du, transverse, shear, rateV)) return false;
            lower = std::move(upper);
        }
    }
    return true;
}

bool regularProjectedTangentHull(const IP &su, const IP &sv) {
    if (!finite(sv[1]) || !(sv[1].lo > 0.)) return false;
    const IP normal{su[1] * sv[2] - su[2] * sv[1], su[2] * sv[0] - su[0] * sv[2],
                    su[0] * sv[1] - su[1] * sv[0]};
    if (!finite(normal[2]) || !(normal[2].lo > 0.)) return false;
    const I su2 = scalar(su, su), sv2 = scalar(sv, sv), normal2 = scalar(normal, normal);
    if (!finite(su2) || !finite(sv2) || !finite(normal2)) return false;
    const I threshold = I(angularResolution()) * I(std::max(su2.hi, sv2.hi));
    const I facing = I(1e-6) * squareRoot(normal2);
    return finite(threshold) && finite(facing) && normal[2].lo > std::max(threshold.hi, facing.hi);
}

struct RationalProjection {
    Rectangle footprint;
    bool exactX = false;
    bool exactY = false;
    bool orderedYControls = true;
    bool weightVariesV = false;
};

std::optional<RationalProjection> regularRationalProjection(const BSplineSurface &s, int axisX, int axisY, int axisZ) {
    const auto &ku = s.uKnots(), &kv = s.vKnots();
    const int pu = s.uDegree(), pv = s.vDegree(), nu = s.uPoleCount(), nv = s.vPoleCount();
    const auto continuousClamped = [](const std::vector<double> &knots, int degree, int count, Interval domain) {
        if (knots.front() != domain.lo || knots.back() != domain.hi) return false;
        for (int k = degree + 1; k < count; ++k)
            if (knots[k] == knots[k - degree]) return false;
        return true;
    };
    if (!continuousClamped(ku, pu, nu, s.uDomain()) || !continuousClamped(kv, pv, nv, s.vDomain()))
        return {};
    const auto origin = s.pole(0, 0);
    const double lastY = s.pole(0, nv - 1)[axisY];
    RationalProjection result{{{infinity, -infinity}, {infinity, -infinity}}};
    result.exactY = affineRationalCoordinate(s, false, axisY);
    bool constantYLower = true, constantYUpper = true, separableLinear = pu == 1 && pv == 1;
    for (int i = 0; i < nu; ++i) for (int j = 0; j < nv; ++j) {
        cancellationPoint();
        const auto pole = s.pole(i, j);
        const double x = pole[axisX], y = pole[axisY];
        const auto column = s.pole(0, j);
        result.orderedYControls = result.orderedYControls && y == column[axisY]
            && (i != 0 || j == 0 || y >= s.pole(0, j - 1)[axisY]);
        separableLinear = separableLinear && x == s.pole(i, 0)[axisX]
            && pole[axisZ] == column[axisZ] && s.weight(i, j) == s.weight(0, j);
        if (j == 0 && y != origin[axisY]) constantYLower = false;
        if (j == nv - 1 && y != lastY) constantYUpper = false;
        result.weightVariesV = result.weightVariesV || s.weight(i, j) != s.weight(i, 0);
        result.footprint.u.lo = std::min(result.footprint.u.lo, x);
        result.footprint.u.hi = std::max(result.footprint.u.hi, x);
        result.footprint.v.lo = std::min(result.footprint.v.lo, y);
        result.footprint.v.hi = std::max(result.footprint.v.hi, y);
    }
    if (result.orderedYControls &&
        ((separableLinear && regularSeparableLinearProjection(s, axisX, axisY, axisZ)) ||
         (pu == 1 && pv == 1 && regularBilinearProjection(s, axisX, axisY, axisZ)) ||
         ((pu == 2 || pu == 3) && pv == 1 && regularLinearVProjection(s, axisX, axisY, axisZ)))) {
        result.exactX = affineRationalCoordinate(s, true, axisX);
        return result;
    }

    const bool useTangentHulls = pv == 2 || pv == 3;
    const Interval vDomain = s.vDomain();
    // At a fixed Y, invert each column's increasing Y(U,V), clamping V
    // to its ends when the level is outside that column. Along this
    // continuous path X increases at rate det/Yv on the level and at
    // rate Xu on any varying end used by clamping. Constant ends cannot
    // clip a level attained anywhere on the chart. These rates also hold
    // one-sided at knots, so distinct U at the same Y have distinct X.
    // Cubic V increases the local nets and the cost of their products.
    // Keep the existing full-check allowance for either degree.
    const std::size_t hullCost = pv == 3 ? 2 : 1;
    std::size_t hullBudget = maxVisits, fullBudget = maxCells, cells = 0;
    for (int cu = pu; cu < nu; ++cu) for (int cv = pv; cv < nv; ++cv) {
        cancellationPoint();
        if (ku[cu] == ku[cu + 1] || kv[cv] == kv[cv + 1]) continue;
        ++cells;
        if (useTangentHulls) {
            if (hullBudget < hullCost) return {};
            hullBudget -= hullCost;
        } else if (cells > maxCells) return {};

        const bool lowerEdge = !constantYLower && kv[cv] == vDomain.lo;
        const bool upperEdge = !constantYUpper && kv[cv + 1] == vDomain.hi;
        const Vec3 center = useTangentHulls ? s.pole(cu - pu, cv - pv) : origin;
        const auto homogeneous = [&](int i, int j) {
            const auto pole = s.pole(i, j);
            const I w(s.weight(i, j));
            return std::array<I, 4>{w * (I(pole[axisX]) - I(center[axisX])),
                                    w * (I(pole[axisY]) - I(center[axisY])),
                                    w * (I(pole[axisZ]) - I(center[axisZ])), w};
        };
        constexpr auto layout = UVLayout::Direct;
        const P u{I(ku[cu]), I(ku[cu + 1])}, v{I(kv[cv]), I(kv[cv + 1])};
        const auto bu = basis(ku, cu, u, pu), bv = basis(kv, cv, v, pv);
        const auto position = weightedSurface<4>(bu, bv, layout, [&](int i, int j) {
            return homogeneous(cu - pu + i, cv - pv + j);
        });
        const auto du = derivativeTensor<4>(s, cu, cv, u, v, true, layout, homogeneous);
        const auto dv = derivativeTensor<4>(s, cu, cv, u, v, false, layout, homogeneous);
        if (useTangentHulls) {
            // Translating the Cartesian numerator recenters the interval
            // without changing N'W - NW' for either tangent.
            const I weight = hull(position[3]);
            const auto tangentHull = [&](const auto &d) {
                IP result;
                const I dw = hull(d[3]);
                for (int k = 0; k < 3; ++k)
                    result[k] = hull(d[k]) * weight - hull(position[k]) * dw;
                return result;
            };
            const IP suHull = tangentHull(du);
            if ((!(lowerEdge || upperEdge) || (finite(suHull[0]) && suHull[0].lo > 0.)) &&
                regularProjectedTangentHull(suHull, tangentHull(dv))) continue;
            // Each of the two tangents has two polynomial products per coordinate.
            const std::size_t tangentCost = 2 * 2 * 3 * hullCost;
            if (hullBudget < tangentCost) return {};
            hullBudget -= tangentCost;
        }
        const auto tangent = [&](const auto &d) {
            VectorPolynomial numerator;
            for (int k = 0; k < 3; ++k)
                numerator[k] = sum(product(d[k], position[3]), product(position[k], d[3]), true);
            return numerator;
        };
        const auto su = tangent(du), sv = tangent(dv);
        bool boundaryX = constantYLower && constantYUpper;
        if (useTangentHulls) {
            // At a V endpoint only its Bernstein row contributes to Xu.
            const auto positiveTrace = [&](int j) {
                for (int i = 0; i <= su[0].u; ++i) {
                    const I coefficient = su[0].at(i, j);
                    if (!finite(coefficient) || !(coefficient.lo > 0.)) return false;
                }
                return true;
            };
            boundaryX = (!lowerEdge || positiveTrace(0)) &&
                (!upperEdge || positiveTrace(su[0].v));
            const auto tangentHull = [](const VectorPolynomial &p) {
                return IP{hull(p[0]), hull(p[1]), hull(p[2])};
            };
            if (boundaryX && regularProjectedTangentHull(tangentHull(su), tangentHull(sv))) continue;
            if (!fullBudget) return {};
            --fullBudget;
        }
        const auto normal = cross(su, sv);
        const I yy = hull(sv[1]), det = hull(normal[2]);
        if (!finite(yy) || !finite(det) || !(yy.lo > 0.) || !(det.lo > 0.)) return {};
        if (!boundaryX) {
            // A positive symmetric part also proves Xu > 0 on this span.
            // For the original low-degree path it proves global strict
            // monotonicity when either end varies.
            const auto shear = sum(su[1], sv[0]);
            const I symmetricDet = hull(sum(scaled(product(su[0], sv[1]), I(4.)), product(shear, shear), true));
            if (!finite(symmetricDet) || !(symmetricDet.lo > 0.)) return {};
        }
        // The common weight cancels in the physical regularity and facing
        // tests, including the limits at knot lines.
        if (!(regularNormalLower(su, sv, normal) > 0.)) return {};
        const I directionCutoff = I(1e-6) * squareRoot(squaredUpper(normal));
        if (!finite(directionCutoff) || !(det.lo > directionCutoff.hi)) return {};
    }
    return cells ? std::optional<RationalProjection>{result} : std::nullopt;
}

bool graphCoordinates(const BSplineSurface &surface, int axisU, int axisV) {
    for (int i = 0; i < surface.uPoleCount(); ++i) for (int j = 0; j < surface.vPoleCount(); ++j) {
        cancellationPoint();
        const Vec3 pole = surface.pole(i, j);
        if (!grevilleCoordinate(pole[axisU], surface.uKnots(), i, surface.uDegree()) ||
            !grevilleCoordinate(pole[axisV], surface.vKnots(), j, surface.vDegree())) return false;
    }
    return true;
}

struct GraphPatch {
    TargetSurface carrier;
    Mapping map;
    Interval u, v;
    bool fullDomain;
    bool contactIsRegular;
};

UVLayout projectedLayout(const std::array<Affine, 2> &uv) {
    const bool uu = exact(uv[0].du, 0), uvZero = exact(uv[0].dv, 0);
    const bool vu = exact(uv[1].du, 0), vv = exact(uv[1].dv, 0);
    if (uvZero && vu) return UVLayout::Direct;
    if (uu && vv) return UVLayout::Swapped;
    if (uvZero && vv) return UVLayout::DiagonalU;
    if (uu && vu) return UVLayout::DiagonalV;
    return UVLayout::Oblique;
}

bool clipProjectedAxis(const Affine &coordinate, Interval domain, Rectangle &box) {
    if (constant(coordinate)) {
        if (!finite(coordinate.origin)) throw ProofFailed{};
        return coordinate.origin.lo <= domain.hi && domain.lo <= coordinate.origin.hi;
    }
    const bool alongU = exact(coordinate.dv, 0);
    const I slope = alongU ? coordinate.du : coordinate.dv;
    if (!strictSign(slope)) throw Unsupported{};
    const I delta = I(domain.lo, domain.hi) - coordinate.origin;
    const I inverse = signedQuotient(delta, slope);
    if (!finite(inverse)) throw ProofFailed{};
    auto &r = alongU ? box.u : box.v;
    r = {std::max(r.lo, inverse.lo), std::min(r.hi, inverse.hi)};
    return r.lo <= r.hi;
}

bool exactIsoSide(const Curve<2> &c, Interval range, int fixed, double side, Interval varying) {
    if (const auto *line = dynamic_cast<const Line<2> *>(&c)) {
        if (line->origin()[fixed] != side || line->direction()[fixed] != 0.)
            return false;
        const double direction = line->direction()[1 - fixed];
        if (std::abs(direction) != 1.) return false;
        const double a = direction > 0 ? range.lo : range.hi;
        const double b = direction > 0 ? range.hi : range.lo;
        const double origin = line->origin()[1 - fixed];
        return exactZeroSum({origin, direction * a, -varying.lo})
            && exactZeroSum({origin, direction * b, -varying.hi});
    }
    const auto *spline = dynamic_cast<const BSplineCurve<2> *>(&c);
    if (!spline || spline->isPeriodic() || spline->isRational() ||
        spline->domain().lo != range.lo || spline->domain().hi != range.hi) return false;
    const auto &knots = spline->knots();
    const int degree = spline->degree(), count = spline->poleCount();
    if (!knotsValid(knots, degree, count) || knots.front() != range.lo || knots.back() != range.hi)
        return false;
    const auto &poles = spline->poles();
    for (const auto &pole : poles) {
        cancellationPoint();
        if (pole[fixed] != side || !varying.contains(pole[1 - fixed])) return false;
    }
    const double a = poles.front()[1 - fixed], b = poles.back()[1 - fixed];
    return std::min(a, b) == varying.lo && std::max(a, b) == varying.hi;
}

bool fullRectangle(const Body &body, FaceId faceId, Interval u, Interval v) {
    const auto &face = body.face(faceId);
    if (face.loops.size() != 1) return false;
    const auto fins = body.loopFins(face.loops.front());
    if (fins.size() != 4) return false;
    unsigned covered = 0;
    for (auto id : fins) {
        const auto &fin = body.fin(id);
        if (!fin.pcurve) return false;
        auto curve = fin.pcurve.get();
        while (const auto *trim = dynamic_cast<const TrimmedCurve<2> *>(curve))
            curve = trim->basis().get();
        const Interval range = body.edge(fin.edge).range;
        if (!range.isFinite() || !(range.lo < range.hi)) return false;
        const std::array<Interval, 2> window{u, v};
        unsigned match = 0;
        for (int fixed = 0; fixed < 2; ++fixed) for (int end = 0; end < 2; ++end) {
            const double value = end == 0 ? window[fixed].lo : window[fixed].hi;
            if (exactIsoSide(*curve, range, fixed, value, window[1 - fixed]))
                match |= 1u << (2 * fixed + end);
        }
        if (match == 0 || (match & covered)) return false;
        covered |= match;
    }
    return covered == 15;
}

bool regularGraphContact(const BSplineSurface &surface, int heightAxis) {
    // The normal's projected component is 1/sqrt(1+hu²+hv²).
    // Bound both pieces of the gradient with derivative control polygons
    // before allowing failure on this patch to reject the wrap.
    const I origin(surface.pole(0, 0)[heightAxis]);
    double lowerWeight = infinity, heightReach = 0.;
    if (surface.isRational()) {
        for (int i = 0; i < surface.uPoleCount(); ++i) for (int j = 0; j < surface.vPoleCount(); ++j) {
            cancellationPoint();
            lowerWeight = std::min(lowerWeight, surface.weight(i, j));
            heightReach = std::max(heightReach, magnitude(I(surface.pole(i, j)[heightAxis]) - origin));
        }
    }
    for (int axis = 0; axis < 2; ++axis) {
        const auto &knots = axis == 0 ? surface.uKnots() : surface.vKnots();
        const int degree = axis == 0 ? surface.uDegree() : surface.vDegree();
        const int nu = surface.uPoleCount() - (axis == 0 ? 1 : 0);
        const int nv = surface.vPoleCount() - (axis == 1 ? 1 : 0);
        for (int i = 0; i < nu; ++i) for (int j = 0; j < nv; ++j) {
            cancellationPoint();
            const int k = axis == 0 ? i : j;
            const I span = I(knots[k + degree + 1]) - I(knots[k + 1]);
            const I current(surface.pole(i, j)[heightAxis]);
            const I following(surface.pole(i + (axis == 0), j + (axis == 1))[heightAxis]);
            const I rate = I(degree) / span;
            if (!surface.isRational()) {
                const I derivative = rate * (following - current);
                if (!finite(derivative) || magnitude(derivative) >= 1e5) return false;
                continue;
            }
            // Quotient rule: Z' = ((WZ)' - Z W') / W. Center height
            // consistently with the bound on |Z| from the control hull.
            const I wa(surface.weight(i, j)), wb(surface.weight(i + (axis == 0), j + (axis == 1)));
            const I dz = rate * (wb * (following - origin) - wa * (current - origin));
            const I dw = rate * (wb - wa);
            const auto bound = (I(magnitude(dz)) + I(heightReach) * I(magnitude(dw))) / I(lowerWeight);
            if (!finite(bound) || bound.hi >= 1e5) return false;
        }
    }
    return true;
}

bool interiorAtMidpoint(const Mapping &map, Rectangle box, Interval ud, Interval vd) {
    const double u = .5 * box.u.lo + .5 * box.u.hi;
    const double v = .5 * box.v.lo + .5 * box.v.hi;
    const I a = at(map.uv[0], u, v), b = at(map.uv[1], u, v);
    return ud.lo < a.lo && a.hi < ud.hi && vd.lo < b.lo && b.hi < vd.hi;
}

// For a common, strictly monotone Y(V), compare the entire right and
// left boundary functions at the same V. When rational edge weights are
// proportional, both edges use the same normalized B-spline basis.
bool orderedProjectedStrips(const BSplineSurface &left, const BSplineSurface &right, int axisX, int axisY) {
    if (left.vDegree() != right.vDegree() || left.vKnots() != right.vKnots()) return false;
    const int rightmost = left.uPoleCount() - 1;
    for (int j = 0; j < left.vPoleCount(); ++j) {
        cancellationPoint();
        if (left.pole(0, j)[axisY] != right.pole(0, j)[axisY] ||
            left.pole(rightmost, j)[axisX] > right.pole(0, j)[axisX])
            return false;
        if (left.isRational() || right.isRational()) {
            double a, b;
            if (!exactProduct(left.weight(rightmost, j), right.weight(0, 0), a) ||
                !exactProduct(right.weight(0, j), left.weight(rightmost, 0), b) || a != b)
                return false;
        }
    }
    return true;
}

std::optional<double> constantGraphHeight(const BSplineSurface &s, int axis) {
    const double height = s.pole(0, 0)[axis];
    for (int i = 0; i < s.uPoleCount(); ++i) for (int j = 0; j < s.vPoleCount(); ++j) {
        cancellationPoint();
        if (s.pole(i, j)[axis] != height) return {};
    }
    return height;
}

// Use exact binary64 operations or abandon the equality proof. In particular,
// the outward-enclosed residual used for the fit cannot establish an identity
// merely because its enclosure contains zero.
struct OverlapArithmeticFailed {};
double overlapAdd(double a, double b) {
    if (a == 0.) return b;
    if (b == 0.) return a;
    const double sum = a + b;
    if (!exactZeroSum({a, b, -sum})) throw OverlapArithmeticFailed{};
    return sum;
}

double overlapMultiply(double a, double b) {
    if (a == 1.) return b;
    if (b == 1.) return a;
    double value;
    if (!exactProduct(a, b, value)) throw OverlapArithmeticFailed{};
    return value;
}

double overlapDivide(double a, double b) {
    if (a == b) return 1.;
    const double value = a / b;
    if (overlapMultiply(value, b) != a) throw OverlapArithmeticFailed{};
    return value;
}

using OverlapBasis = std::vector<std::vector<double>>;

// Cox-de Boor in power coefficients about the common physical origin.
// On a zero-width overlap use a unit scale to retain the normal derivative.
OverlapBasis overlapBasis(const std::vector<double> &knots, int span, int degree, Interval physical) {
    const double step = physical.lo == physical.hi ? 1. : overlapAdd(physical.hi, -physical.lo);
    OverlapBasis previous(1, {1.});
    for (int d = 1; d <= degree; ++d) {
        OverlapBasis current(d + 1, std::vector<double>(d + 1));
        const auto add = [&](int to, int from, double origin, double slope, double width) {
            origin = overlapDivide(origin, width);
            slope = overlapDivide(slope, width);
            for (int k = 0; k < d; ++k) {
                current[to][k] = overlapAdd(current[to][k], overlapMultiply(previous[from][k], origin));
                current[to][k + 1] = overlapAdd(current[to][k + 1], overlapMultiply(previous[from][k], slope));
            }
        };
        for (int r = 0; r <= d; ++r) {
            const int i = span - d + r;
            if (r > 0 && knots[i] < knots[i + d])
                add(r, r - 1, overlapAdd(physical.lo, -knots[i]), step, overlapAdd(knots[i + d], -knots[i]));
            if (r < d && knots[i + 1] < knots[i + d + 1])
                add(r, r, overlapAdd(knots[i + d + 1], -physical.lo), -step,
                    overlapAdd(knots[i + d + 1], -knots[i + 1]));
        }
        previous = std::move(current);
    }
    return previous;
}

// On a rational source chart, the Cartesian coordinate is affine only
// if the original homogeneous coordinate equals the parameter times W.
// Prove that coefficient identity on each span and each transverse row.
bool rationalGraphCoordinate(const BSplineSurface &surface, bool alongU) {
    const int axis = alongU ? 0 : 1;
    if (affineRationalCoordinate(surface, alongU, axis)) return true;
    const auto &knots = alongU ? surface.uKnots() : surface.vKnots();
    const int degree = alongU ? surface.uDegree() : surface.vDegree();
    const int count = alongU ? surface.uPoleCount() : surface.vPoleCount();
    const int rows = alongU ? surface.vPoleCount() : surface.uPoleCount();
    try {
        for (int span = degree; span < count; ++span) {
            cancellationPoint();
            const Interval box{knots[span], knots[span + 1]};
            if (box.lo == box.hi) continue;
            const auto basis = overlapBasis(knots, span, degree, box);
            const double width = overlapAdd(box.hi, -box.lo);
            for (int row = 0; row < rows; ++row) {
                cancellationPoint();
                std::array<double, maxGrevilleDegree + 1> coordinate{}, weight{};
                for (int i = 0; i <= degree; ++i) {
                    const int index = span - degree + i;
                    const int u = alongU ? index : row, v = alongU ? row : index;
                    const double w = surface.weight(u, v);
                    const double x = overlapMultiply(w, surface.pole(u, v)[axis]);
                    for (int k = 0; k <= degree; ++k) {
                        weight[k] = overlapAdd(weight[k], overlapMultiply(basis[i][k], w));
                        coordinate[k] = overlapAdd(coordinate[k], overlapMultiply(basis[i][k], x));
                    }
                }
                if (weight[degree] != 0.) return false;
                for (int k = 0; k <= degree; ++k) {
                    const double offset = overlapMultiply(box.lo, weight[k]);
                    const double slope = k > 0 ? overlapMultiply(width, weight[k - 1]) : 0.;
                    if (!exactZeroSum({coordinate[k], -offset, -slope})) return false;
                }
            }
        }
    } catch (const OverlapArithmeticFailed &) {
        return false;
    }
    return true;
}

constexpr int maxPhysicalHeightDegree = 6;
constexpr int maxOverlapDegree = 2 * maxPhysicalHeightDegree;

struct OverlapPolynomial {
    int u, v;
    // Bound the degree of each native factor after homogenization.
    std::array<std::array<double, maxOverlapDegree + 1>, maxOverlapDegree + 1> coefficients{};
};

OverlapPolynomial overlapProduct(const OverlapPolynomial &a, const OverlapPolynomial &b) {
    OverlapPolynomial result{a.u + b.u, a.v + b.v};
    if (result.u > maxOverlapDegree || result.v > maxOverlapDegree) throw OverlapArithmeticFailed{};
    for (int i = 0; i <= a.u; ++i) for (int j = 0; j <= a.v; ++j) {
        const double lhs = a.coefficients[i][j];
        if (lhs == 0.) continue;
        for (int k = 0; k <= b.u; ++k) for (int l = 0; l <= b.v; ++l) {
            const double rhs = b.coefficients[k][l];
            if (rhs == 0.) continue;
            auto &c = result.coefficients[i + k][j + l];
            c = overlapAdd(c, overlapMultiply(lhs, rhs));
        }
    }
    return result;
}

struct OverlapAxis {
    const std::vector<double> &knots;
    int degree, count;
};

OverlapAxis overlapAxis(const BSplineSurface &s, bool u) {
    if (u) return {s.uKnots(), s.uDegree(), s.uPoleCount()};
    return {s.vKnots(), s.vDegree(), s.vPoleCount()};
}

struct CommonOverlapSpan {
    int a, b;
    Interval physical;
};

std::vector<CommonOverlapSpan> commonOverlapSpans(OverlapAxis a, OverlapAxis b) {
    std::vector<CommonOverlapSpan> result;
    int firstB = b.degree;
    for (int i = a.degree; i < a.count; ++i) {
        cancellationPoint();
        if (a.knots[i] == a.knots[i + 1]) continue;
        while (firstB < b.count && b.knots[firstB + 1] < a.knots[i]) ++firstB;
        for (int j = firstB; j < b.count && b.knots[j] <= a.knots[i + 1]; ++j) {
            if (b.knots[j] == b.knots[j + 1]) continue;
            if (result.size() == maxCells) throw OverlapArithmeticFailed{};
            result.push_back({i, j, {std::max(a.knots[i], b.knots[j]), std::min(a.knots[i + 1], b.knots[j + 1])}});
        }
    }
    return result;
}

std::array<OverlapPolynomial, 2> overlapHeight(const BSplineSurface &s, bool direct, int sx, int sy,
    Interval x, Interval y, int heightAxis) {
    const auto au = overlapAxis(s, direct), av = overlapAxis(s, !direct);
    const auto bu = overlapBasis(au.knots, sx, au.degree, x), bv = overlapBasis(av.knots, sy, av.degree, y);
    OverlapPolynomial height{au.degree, av.degree}, weight = height;
    for (int i = 0; i <= au.degree; ++i) for (int j = 0; j <= av.degree; ++j) {
        const int px = sx - au.degree + i, py = sy - av.degree + j;
        const int u = direct ? px : py, v = direct ? py : px;
        const double w = s.isRational() ? s.weight(u, v) : 1.;
        const double h = overlapMultiply(w, s.pole(u, v)[heightAxis]);
        for (int k = 0; k <= au.degree; ++k) for (int l = 0; l <= av.degree; ++l) {
            const double b = overlapMultiply(bu[i][k], bv[j][l]);
            auto &hc = height.coefficients[k][l], &wc = weight.coefficients[k][l];
            hc = overlapAdd(hc, overlapMultiply(b, h));
            wc = overlapAdd(wc, overlapMultiply(b, w));
        }
    }
    return {height, weight};
}

bool equalAffineGraphHeight(const BSplineSurface &a, bool aDirect, const BSplineSurface &b, bool bDirect,
    int heightAxis) {
    const auto xs = commonOverlapSpans(overlapAxis(a, aDirect), overlapAxis(b, bDirect));
    const auto ys = commonOverlapSpans(overlapAxis(a, !aDirect), overlapAxis(b, !bDirect));
    if (xs.empty() || ys.empty() || xs.size() > maxCells / ys.size()) return false;
    for (const auto &x : xs) for (const auto &y : ys) {
        cancellationPoint();
        const auto [az, aw] = overlapHeight(a, aDirect, x.a, y.a, x.physical, y.physical, heightAxis);
        const auto [bz, bw] = overlapHeight(b, bDirect, x.b, y.b, x.physical, y.physical, heightAxis);
        const auto left = overlapProduct(az, bw), right = overlapProduct(bz, aw);
        // Closed-cell equality includes one-sided normals at common knot
        // boundaries. On a collapsed axis the constant and linear terms
        // suffice for value and first derivatives at that boundary.
        const int du = x.physical.lo < x.physical.hi ? left.u : std::min(left.u, 1);
        const int dv = y.physical.lo < y.physical.hi ? left.v : std::min(left.v, 1);
        for (int i = 0; i <= du; ++i) for (int j = 0; j <= dv; ++j)
            if (left.coefficients[i][j] != right.coefficients[i][j]) return false;
    }
    return true;
}

std::optional<bool> affineOverlapLayout(const BSplineSurface &s, int x, int y) {
    const auto layout = [&](int u, int v) {
        if (!s.isRational()) return graphCoordinates(s, u, v);
        return affineRationalCoordinate(s, true, u) && affineRationalCoordinate(s, false, v);
    };
    if (layout(x, y)) return true;
    if (layout(y, x)) return false;
    return {};
}

constexpr std::size_t heightTermCount(int degree) { return std::size_t((degree + 1) * (degree + 2) / 2); }
constexpr auto heightPowers = [] {
    std::array<std::array<int, 2>, heightTermCount(maxPhysicalHeightDegree)> powers{};
    std::size_t i = 0;
    for (int order = 0; order <= maxPhysicalHeightDegree; ++order)
        for (int y = 0; y <= order; ++y) powers[i++] = {order - y, y};
    return powers;
}();

// For physical height of degree d, compare Z W^(d-1) with the sum of
// c_ab X^a Y^b W^(d-a-b), where X and Y are centered and scaled.
using HeightEquations = std::array<OverlapPolynomial, heightPowers.size() + 1>;

struct OverlapCoordinates {
    OverlapPolynomial x, y, z, weight;
};

struct HeightReferenceAxis {
    double origin, scale;
};

HeightReferenceAxis heightReferenceAxis(Interval interval) {
    return {interval.lo, overlapAdd(interval.hi, -interval.lo)};
}

OverlapCoordinates overlapCoordinates(const BSplineSurface &s, int i, int j,
    int axisX, int axisY, int axisZ, HeightReferenceAxis x, HeightReferenceAxis y) {
    const auto &ku = s.uKnots(), &kv = s.vKnots();
    const Interval nativeU{ku[i], ku[i + 1]}, nativeV{kv[j], kv[j + 1]};
    auto [px, w] = overlapHeight(s, true, i, j, nativeU, nativeV, axisX);
    auto py = overlapHeight(s, true, i, j, nativeU, nativeV, axisY)[0];
    const auto pz = overlapHeight(s, true, i, j, nativeU, nativeV, axisZ)[0];
    for (int k = 0; k <= w.u; ++k) for (int l = 0; l <= w.v; ++l) {
        px.coefficients[k][l] = overlapDivide(overlapAdd(px.coefficients[k][l],
            -overlapMultiply(w.coefficients[k][l], x.origin)), x.scale);
        py.coefficients[k][l] = overlapDivide(overlapAdd(py.coefficients[k][l],
            -overlapMultiply(w.coefficients[k][l], y.origin)), y.scale);
    }
    return {px, py, pz, w};
}

OverlapCoordinates overlapCoordinates(const BSplineSurface &s, int i, int j,
    int axisX, int axisY, int axisZ, Interval x, Interval y) {
    return overlapCoordinates(s, i, j, axisX, axisY, axisZ, heightReferenceAxis(x), heightReferenceAxis(y));
}

void compactHeightCoordinates(OverlapCoordinates &coordinates) {
    // Only exactly zero coefficients may lower a homogeneous degree.
    auto &[px, py, pz, w] = coordinates;
    for (auto *p : {&px, &py, &pz, &w}) {
        int u = 0, v = 0;
        for (int i = 0; i <= p->u; ++i) for (int j = 0; j <= p->v; ++j) {
            if (p->coefficients[i][j] == 0.) continue;
            u = std::max(u, i);
            v = std::max(v, j);
        }
        p->u = u;
        p->v = v;
    }
}

std::optional<OverlapPolynomial> cancelCubicProjectionWeight(OverlapCoordinates &coordinates) {
    // A cubic Möbius chart carries W = w0 (1 + kt)^3. X, Y and W
    // can share F = w0 (1 + kt)^2 even when Z does not. Reduce only
    // the projection, and multiply the height side by F afterwards.
    const auto &weight = coordinates.weight;
    const bool alongU = weight.u == 3 && weight.v == 0;
    if (!alongU && !(weight.u == 0 && weight.v == 3)) return {};
    const auto get = [alongU](auto &p, int exponent, int transverse) -> auto & {
        return alongU ? p.coefficients[exponent][transverse] : p.coefficients[transverse][exponent];
    };
    const double w0 = get(weight, 0, 0);
    if (!(w0 > 0.)) return {};
    try {
        const double k = overlapDivide(get(weight, 1, 0), overlapMultiply(3., w0));
        if (k == 0. || overlapAdd(1., k) <= 0.) return {};
        OverlapPolynomial linear{alongU ? 1 : 0, alongU ? 0 : 1};
        get(linear, 0, 0) = 1.;
        get(linear, 1, 0) = k;
        auto factor = overlapProduct(linear, linear);
        for (int d = 0; d <= 2; ++d)
            get(factor, d, 0) = overlapMultiply(w0, get(factor, d, 0));
        if (overlapProduct(factor, linear).coefficients != weight.coefficients) return {};

        const auto divide = [&](OverlapPolynomial polynomial) {
            const int along = alongU ? polynomial.u : polynomial.v;
            const int across = alongU ? polynomial.v : polynomial.u;
            const int reduced = std::max(0, along - 2);
            OverlapPolynomial quotient{alongU ? reduced : across, alongU ? across : reduced};
            for (int j = 0; j <= across; ++j) {
                for (int i = along; i >= 2; --i) {
                    const double q = overlapDivide(get(polynomial, i, j), get(factor, 2, 0));
                    get(quotient, i - 2, j) = q;
                    for (int l = 0; l <= 2; ++l) {
                        auto &c = get(polynomial, i - 2 + l, j);
                        c = overlapAdd(c, -overlapMultiply(q, get(factor, l, 0)));
                    }
                }
                for (int i = 0; i < 2; ++i)
                    if (get(polynomial, i, j) != 0.) throw OverlapArithmeticFailed{};
            }
            return quotient;
        };
        const auto x = divide(coordinates.x), y = divide(coordinates.y);
        coordinates.x = x;
        coordinates.y = y;
        coordinates.weight = linear;
        return factor;
    } catch (const OverlapArithmeticFailed &) {
        return {};
    }
}

void boundHeightEquations(HeightEquations &terms, std::size_t count) {
    // Include powers that are present only on the left of the identity.
    auto &rhs = terms[count];
    for (std::size_t k = 0; k < count; ++k) {
        rhs.u = std::max(rhs.u, terms[k].u);
        rhs.v = std::max(rhs.v, terms[k].v);
    }
}

HeightEquations heightEquations(OverlapCoordinates coordinates, int degree, bool reduceProjection = false) {
    if (degree > 4) compactHeightCoordinates(coordinates);
    const auto factor = reduceProjection && degree == 6 ? cancelCubicProjectionWeight(coordinates) : std::nullopt;
    const auto &[px, py, pz, w] = coordinates;
    HeightEquations terms{w, px, py};
    for (int order = 2; order <= degree; ++order) {
        const auto lowerTerms = heightTermCount(order - 1);
        const auto previousPowers = heightTermCount(order - 2);
        // Append the pure degree-order powers in descending X order.
        // The previous highest powers have not yet been multiplied by W.
        for (int yPower = 0; yPower < order; ++yPower)
            terms[lowerTerms + yPower] = overlapProduct(terms[previousPowers + yPower], px);
        terms[lowerTerms + order] = overlapProduct(terms[lowerTerms - 1], py);
        if (order == degree) terms[heightTermCount(degree)] = overlapProduct(pz, terms[0]);
        for (std::size_t k = 0; k < lowerTerms; ++k) terms[k] = overlapProduct(terms[k], w);
    }
    const auto count = heightTermCount(degree);
    if (factor) for (std::size_t k = 0; k < count; ++k)
        terms[k] = overlapProduct(terms[k], *factor);
    boundHeightEquations(terms, count);
    return terms;
}

using HeightCoefficients = std::array<double, heightPowers.size()>;

// Substitution needs only the terms present in the derived model.
HeightEquations sparseHeightEquations(OverlapCoordinates coordinates, int degree, const HeightCoefficients &coefficients) {
    compactHeightCoordinates(coordinates);
    const auto factor = degree == 6 ? cancelCubicProjectionWeight(coordinates) : std::nullopt;
    const auto &[px, py, pz, w] = coordinates;
    OverlapPolynomial one{0, 0};
    one.coefficients[0][0] = 1.;
    std::vector<OverlapPolynomial> xp{one}, yp{one}, wp{one};
    const auto power = [](std::vector<OverlapPolynomial> &powers, const OverlapPolynomial &p, int exponent)
                           -> const OverlapPolynomial & {
        while (int(powers.size()) <= exponent) powers.push_back(overlapProduct(powers.back(), p));
        return powers[std::size_t(exponent)];
    };
    HeightEquations terms{};
    const auto count = heightTermCount(degree);
    for (std::size_t k = 0; k < count; ++k) {
        if (coefficients[k] == 0.) continue;
        const auto [i, j] = heightPowers[k];
        terms[k] = overlapProduct(overlapProduct(power(xp, px, i), power(yp, py, j)), power(wp, w, degree - i - j));
        if (factor) terms[k] = overlapProduct(terms[k], *factor);
    }
    terms[count] = overlapProduct(pz, power(wp, w, degree - 1));
    boundHeightEquations(terms, count);
    return terms;
}

template<class Equations>
bool certifyHeightEquations(const BSplineSurface &s, const HeightCoefficients &coefficients,
    std::size_t count, const Equations &equationsAt) {
    const auto u = overlapAxis(s, true), v = overlapAxis(s, false);
    if (u.degree > 3 || v.degree > 3) return false;
    std::size_t cells = 0;
    for (int i = u.degree; i < u.count; ++i) for (int j = v.degree; j < v.count; ++j) {
        cancellationPoint();
        if (u.knots[i] == u.knots[i + 1] || v.knots[j] == v.knots[j + 1]) continue;
        if (++cells > maxCells) return false;
        const auto equations = equationsAt(i, j);
        const auto &rhs = equations[count];
        for (int k = 0; k <= rhs.u; ++k) for (int l = 0; l <= rhs.v; ++l) {
            double residual = rhs.coefficients[k][l];
            for (std::size_t col = 0; col < count; ++col)
                residual = overlapAdd(residual, -overlapMultiply(coefficients[col], equations[col].coefficients[k][l]));
            if (residual != 0.) return false;
        }
    }
    return cells != 0;
}

bool certifyPhysicalHeight(const BSplineSurface &s, int axisX, int axisY, int axisZ,
    HeightReferenceAxis x, HeightReferenceAxis y, const OverlapPolynomial &height, int degree) {
    if (degree == 1) {
        // An affine height commutes with the rational blend. Equality at
        // every Cartesian pole therefore proves the complete graph,
        // regardless of the number of spans or separability of the weights.
        const auto &c = height.coefficients;
        const double sx = overlapDivide(c[1][0], x.scale), sy = overlapDivide(c[0][1], y.scale);
        const double x0 = overlapMultiply(sx, x.origin), y0 = overlapMultiply(sy, y.origin);
        for (int i = 0; i < s.uPoleCount(); ++i) for (int j = 0; j < s.vPoleCount(); ++j) {
            cancellationPoint();
            const auto p = s.pole(i, j);
            if (!exactZeroSum({p[axisZ], -c[0][0], x0, y0,
                               -overlapMultiply(sx, p[axisX]), -overlapMultiply(sy, p[axisY])}))
                return false;
        }
        return true;
    }
    const std::size_t count = heightTermCount(degree);
    HeightCoefficients coefficients{};
    for (std::size_t col = 0; col < count; ++col) {
        const auto [a, b] = heightPowers[col];
        coefficients[col] = height.coefficients[a][b];
    }
    return certifyHeightEquations(s, coefficients, count, [&](int i, int j) {
        auto coordinates = overlapCoordinates(s, i, j, axisX, axisY, axisZ, x, y);
        return degree > 4 ? sparseHeightEquations(std::move(coordinates), degree, coefficients)
                          : heightEquations(std::move(coordinates), degree);
    });
}

int firstOverlapSpan(OverlapAxis axis) {
    int span = axis.degree;
    while (span < axis.count && axis.knots[span] == axis.knots[span + 1]) ++span;
    return span;
}

bool equalDirectPhysicalHeight(const BSplineSurface &affine, bool direct, const BSplineSurface &other,
    int axisX, int axisY, int axisZ) {
    const auto u = overlapAxis(affine, direct), v = overlapAxis(affine, !direct);
    const int i = firstOverlapSpan(u), j = firstOverlapSpan(v);
    if (i == u.count || j == v.count) return false;
    const Interval x{u.knots[i], u.knots[i + 1]}, y{v.knots[j], v.knots[j + 1]};
    auto [height, weight] = overlapHeight(affine, direct, i, j, x, y, axisZ);
    for (int k = 0; k <= weight.u; ++k) for (int l = 0; l <= weight.v; ++l)
        if ((k || l) && weight.coefficients[k][l] != 0.) return false;
    const double w = weight.coefficients[0][0];
    int degree = 2;
    for (int k = 0; k <= height.u; ++k) for (int l = 0; l <= height.v; ++l) {
        auto &c = height.coefficients[k][l];
        if (c != 0.) degree = std::max(degree, k + l);
        if (degree > maxPhysicalHeightDegree) return false;
        c = overlapDivide(c, w);
    }
    const auto xReference = heightReferenceAxis(x), yReference = heightReferenceAxis(y);
    return certifyPhysicalHeight(affine, axisX, axisY, axisZ, xReference, yReference, height, degree)
        && certifyPhysicalHeight(other, axisX, axisY, axisZ, xReference, yReference, height, degree);
}

// Derive a candidate from the homogeneous coefficient equations on one
// open cell. Fraction-free elimination uses only checked operations; the
// candidate is accepted only after independent substitution on every cell.
std::optional<HeightCoefficients> deriveHeightCoefficients(const HeightEquations &equations, std::size_t count,
    bool preferUnscaled = false) {
    using Equation = std::array<double, heightPowers.size() + 1>;
    std::array<Equation, heightPowers.size()> pivots{};
    const auto &rhs = equations[count];
    std::size_t rank = 0;
    for (int order = 0; order <= rhs.u + rhs.v && rank < count; ++order) {
        for (int u = std::max(0, order - rhs.v); u <= std::min(rhs.u, order); ++u) {
            Equation row{};
            for (std::size_t k = 0; k <= count; ++k)
                row[k] = equations[k].coefficients[u][order - u];
            for (std::size_t k = 0; k < count; ++k) {
                if (row[k] == 0.) continue;
                const auto &pivot = pivots[k];
                if (pivot[k] == 0.) {
                    pivots[k] = row;
                    ++rank;
                    break;
                }
                if (preferUnscaled || count > heightTermCount(4)) {
                    // Exact, unscaled elimination avoids multiplying an
                    // entire row by each successive pivot in a larger system.
                    // Keep the original row for the fraction-free fallback.
                    auto reduced = row;
                    try {
                        const double factor = overlapDivide(row[k], pivot[k]);
                        for (std::size_t l = k + 1; l <= count; ++l)
                            reduced[l] = overlapAdd(row[l], -overlapMultiply(factor, pivot[l]));
                        reduced[k] = 0.;
                        row = reduced;
                        continue;
                    } catch (const OverlapArithmeticFailed &) {
                    }
                }
                for (std::size_t l = k + 1; l <= count; ++l)
                    row[l] = overlapAdd(overlapMultiply(pivot[k], row[l]), -overlapMultiply(row[k], pivot[l]));
                row[k] = 0.;
            }
            if (rank == count) break;
        }
    }
    if (rank != count) return {};
    HeightCoefficients coefficients{};
    for (std::size_t k = count; k-- > 0;) {
        const auto &row = pivots[k];
        double value = row[count];
        for (std::size_t l = k + 1; l < count; ++l)
            value = overlapAdd(value, -overlapMultiply(row[l], coefficients[l]));
        coefficients[k] = overlapDivide(value, row[k]);
    }
    return coefficients;
}

struct PhysicalHeightModel {
    HeightReferenceAxis x, y;
    OverlapPolynomial height;
    int degree;
};

std::optional<PhysicalHeightModel> derivePhysicalHeightModel(const BSplineSurface &s,
    int axisX, int axisY, int axisZ, int degree) {
    const auto u = overlapAxis(s, true), v = overlapAxis(s, false);
    if (degree < 1 || degree > maxPhysicalHeightDegree || u.degree > 3 || v.degree > 3) return {};
    const int i = firstOverlapSpan(u), j = firstOverlapSpan(v);
    if (i == u.count || j == v.count) return {};
    try {
        const auto origin = s.pole(0, 0);
        // Keep a unit scale independently of the origin. The sum
        // origin + 1 need not be representable in binary64.
        const HeightReferenceAxis x{origin[axisX], 1.}, y{origin[axisY], 1.};
        OverlapPolynomial height{degree, degree};
        if (degree == 1) {
            // The three corners propose a plane. Check the coefficient
            // identity separately on every pole, including distant ones.
            const auto normal = cross(s.pole(s.uPoleCount() - 1, 0) - origin,
                                      s.pole(0, s.vPoleCount() - 1) - origin);
            if (!isFinite(normal) || normal[axisZ] == 0.) return {};
            height.coefficients[0][0] = origin[axisZ];
            height.coefficients[1][0] = -normal[axisX] / normal[axisZ];
            height.coefficients[0][1] = -normal[axisY] / normal[axisZ];
        } else {
            const auto equations = heightEquations(overlapCoordinates(s, i, j, axisX, axisY, axisZ, x, y), degree, true);
            const auto count = heightTermCount(degree);
            const auto coefficients = deriveHeightCoefficients(equations, count);
            if (!coefficients) return {};
            for (std::size_t col = 0; col < count; ++col) {
                const auto [a, b] = heightPowers[col];
                height.coefficients[a][b] = (*coefficients)[col];
            }
        }
        if (certifyPhysicalHeight(s, axisX, axisY, axisZ, x, y, height, degree))
            return PhysicalHeightModel{x, y, height, degree};
    } catch (const OverlapArithmeticFailed &) {
        return {};
    }
    return {};
}

std::optional<bool> equalNonaffineHeight(const BSplineSurface &a, const BSplineSurface &b, int axisX, int axisY, int axisZ) {
    // The affine identity uses only Cartesian poles. Higher-degree
    // identities still use the quadratic native chart family.
    const int maxNative = std::max({a.uDegree(), a.vDegree(), b.uDegree(), b.vDegree()});
    const int limit = maxNative <= 2 ? maxPhysicalHeightDegree : 1;
    for (int degree = 1; degree <= limit; ++degree) {
        const auto model = derivePhysicalHeightModel(a, axisX, axisY, axisZ, degree);
        if (!model) continue;
        try {
            return certifyPhysicalHeight(b, axisX, axisY, axisZ, model->x, model->y, model->height, degree);
        } catch (const OverlapArithmeticFailed &) {
            // The next degree has different homogeneous coefficients and pivots.
        }
    }
    return {};
}

struct RationalHeightOrder {
    int numerator, denominator;

    std::size_t numeratorTerms() const { return heightTermCount(numerator); }
    std::size_t terms() const { return numeratorTerms() + heightTermCount(denominator) - 1; }
};

HeightEquations rationalHeightEquations(const OverlapCoordinates &coordinates, RationalHeightOrder order) {
    // N and D are lifted to the shared homogeneous degree. In the
    // normalized physical frame the constant term of D is one.
    const int degree = std::max(order.numerator, order.denominator + 1);
    auto equations = heightEquations(coordinates, degree);
    const auto rhs = equations[heightTermCount(degree)];
    const auto denominator = heightEquations(coordinates, degree - 1);
    const auto n = order.numeratorTerms();
    for (std::size_t k = 1; k < heightTermCount(order.denominator); ++k)
        equations[n + k - 1] = overlapProduct(coordinates.z, denominator[k]);
    equations[order.terms()] = rhs;
    return equations;
}

std::array<Interval, 2> overlapPhysicalBounds(const BSplineSurface &s, int axisX, int axisY) {
    std::array<Interval, 2> bounds{{{infinity, -infinity}, {infinity, -infinity}}};
    for (int i = 0; i < s.uPoleCount(); ++i) for (int j = 0; j < s.vPoleCount(); ++j) {
        cancellationPoint();
        const auto p = s.pole(i, j);
        const std::array<double, 2> xy{p[axisX], p[axisY]};
        for (std::size_t axis = 0; axis < bounds.size(); ++axis) {
            bounds[axis].lo = std::min(bounds[axis].lo, xy[axis]);
            bounds[axis].hi = std::max(bounds[axis].hi, xy[axis]);
        }
    }
    return bounds;
}

bool positiveAffineOverlapDenominator(const BSplineSurface &s, int axisX, int axisY, Interval x, Interval y,
    const HeightCoefficients &coefficients, std::size_t offset) {
    const I dx = I(x.hi) - I(x.lo), dy = I(y.hi) - I(y.lo);
    const I a(coefficients[offset]), b(coefficients[offset + 1]);
    // An affine denominator on a positive-weight chart is a convex
    // combination of its values at the Euclidean control points.
    for (int i = 0; i < s.uPoleCount(); ++i) for (int j = 0; j < s.vPoleCount(); ++j) {
        cancellationPoint();
        const auto p = s.pole(i, j);
        const I xn = (I(p[axisX]) - I(x.lo)) / dx, yn = (I(p[axisY]) - I(y.lo)) / dy;
        const I denominator = I(1.) - a * xn - b * yn;
        if (!finite(denominator) || !(denominator.lo > 0.)) return false;
    }
    return true;
}

bool positivePolynomialOverlapDenominator(const std::array<Interval, 2> &bounds,
    Interval x, Interval y, const HeightCoefficients &coefficients, std::size_t offset, int degree) {
    const auto normalized = [](double coordinate, Interval reference) {
        return (I(coordinate) - I(reference.lo)) / (I(reference.hi) - I(reference.lo));
    };
    Polynomial px(1, 0), py(0, 1);
    px.at(0, 0) = normalized(bounds[0].lo, x);
    px.at(1, 0) = normalized(bounds[0].hi, x);
    py.at(0, 0) = normalized(bounds[1].lo, y);
    py.at(0, 1) = normalized(bounds[1].hi, y);
    std::vector<Polynomial> xp{Polynomial(I(1.))}, yp{Polynomial(I(1.))};
    for (int k = 1; k <= degree; ++k) {
        xp.push_back(product(xp.back(), px));
        yp.push_back(product(yp.back(), py));
    }
    Polynomial denominator(I(1.));
    for (std::size_t k = 1; k < heightTermCount(degree); ++k) {
        const double coefficient = coefficients[offset + k - 1];
        if (coefficient == 0.) continue;
        const auto [a, b] = heightPowers[k];
        denominator = sum(std::move(denominator), scaled(product(xp[a], yp[b]), I(-coefficient)));
    }
    // Each projected chart lies in its Euclidean control hull. The
    // Bernstein enclosure proves positivity on the surrounding rectangle.
    const I enclosure = hull(denominator);
    return finite(enclosure) && enclosure.lo > 0.;
}

// Large rational systems can exceed the mantissa during exact
// elimination. A scaled solve only proposes coefficients; callers
// publish a model solely after exact substitution on every cell.
std::optional<HeightCoefficients> estimateHeightCoefficients(const HeightEquations &equations, std::size_t count) {
    using Equation = std::array<double, heightPowers.size() + 1>;
    const auto &rhs = equations[count];
    Equation largest{};
    std::vector<Equation> rows;
    for (int u = 0; u <= rhs.u; ++u) for (int v = 0; v <= rhs.v; ++v) {
        Equation row{};
        for (std::size_t i = 0; i <= count; ++i) {
            row[i] = equations[i].coefficients[u][v];
            largest[i] = std::max(largest[i], std::abs(row[i]));
        }
        rows.push_back(row);
    }
    if (rows.size() < count) return {};
    std::array<int, heightPowers.size() + 1> exponents{};
    for (std::size_t i = 0; i <= count; ++i) {
        if (!(largest[i] > 0.)) return {};
        exponents[i] = std::ilogb(largest[i]);
        for (auto &row : rows) row[i] = std::scalbn(row[i], -exponents[i]);
    }
    for (std::size_t i = 0; i < count; ++i) {
        cancellationPoint();
        const auto pivot = std::max_element(rows.begin() + i, rows.end(),
            [i](const Equation &a, const Equation &b) { return std::abs(a[i]) < std::abs(b[i]); });
        if (!(std::abs((*pivot)[i]) > 1e-12)) return {};
        std::iter_swap(rows.begin() + i, pivot);
        for (std::size_t j = i + 1; j < rows.size(); ++j) {
            const double factor = rows[j][i] / rows[i][i];
            for (std::size_t k = i + 1; k <= count; ++k)
                rows[j][k] -= factor * rows[i][k];
        }
    }
    HeightCoefficients result{};
    for (std::size_t i = count; i-- > 0;) {
        double value = rows[i][count];
        for (std::size_t j = i + 1; j < count; ++j) value -= rows[i][j] * result[j];
        result[i] = value / rows[i][i];
    }
    for (std::size_t i = 0; i < count; ++i) {
        result[i] = std::scalbn(result[i], exponents[count] - exponents[i]);
        if (!std::isfinite(result[i])) return {};
    }
    return result;
}

HeightCoefficients dyadicHeightCandidate(HeightCoefficients candidate, RationalHeightOrder order, int bits) {
    const auto roundBlock = [&](std::size_t begin, std::size_t end) {
        double largest = 0.;
        for (std::size_t i = begin; i < end; ++i) largest = std::max(largest, std::abs(candidate[i]));
        if (!(largest > 0.)) return;
        const int exponent = bits - std::ilogb(largest);
        for (std::size_t i = begin; i < end; ++i)
            candidate[i] = std::scalbn(std::round(std::scalbn(candidate[i], exponent)), -exponent);
    };
    roundBlock(0, order.numeratorTerms());
    roundBlock(order.numeratorTerms(), order.terms());
    return candidate;
}

bool equalRationalPhysicalHeight(const BSplineSurface &a, const BSplineSurface &b,
    int axisX, int axisY, int axisZ) {
    const auto u = overlapAxis(a, true), v = overlapAxis(a, false);
    if (u.degree > 3 || v.degree > 3 || b.uDegree() > 3 || b.vDegree() > 3) return false;
    const int i = firstOverlapSpan(u), j = firstOverlapSpan(v);
    if (i == u.count || j == v.count) return false;
    const auto bounds = overlapPhysicalBounds(a, axisX, axisY);
    const auto &x = bounds[0], &y = bounds[1];
    if (!(x.lo < x.hi && y.lo < y.hi)) return false;
    constexpr std::array<RationalHeightOrder, 9> orders{{
        {2,1}, {2,2}, {3,1}, {3,2}, {4,1}, {4,2}, {2,3}, {3,3}, {4,3}
    }};
    for (auto order : orders) {
        try {
            const auto count = order.terms();
            const auto equationsAt = [&](const BSplineSurface &s, int tu, int tv) {
                return rationalHeightEquations(overlapCoordinates(s, tu, tv, axisX, axisY, axisZ, x, y),
                    order);
            };
            const auto equations = equationsAt(a, i, j);
            const auto certify = [&](const BSplineSurface &s, const HeightCoefficients &coefficients) {
                const auto offset = order.numeratorTerms();
                const bool positive = order.denominator == 1
                    ? positiveAffineOverlapDenominator(s, axisX, axisY, x, y, coefficients, offset)
                    : positivePolynomialOverlapDenominator(&s == &a ? bounds : overlapPhysicalBounds(s, axisX, axisY),
                                                            x, y, coefficients, offset, order.denominator);
                return positive && certifyHeightEquations(s, coefficients, count,
                    [&](int tu, int tv) { return equationsAt(s, tu, tv); });
            };
            try {
                const auto coefficients = deriveHeightCoefficients(equations, count, order.numerator > 2);
                if (coefficients && certify(a, *coefficients) && certify(b, *coefficients)) return true;
            } catch (const OverlapArithmeticFailed &) {
                // Exact elimination may grow even when a small model exists.
            }
            if (order.numerator < 4 && order.denominator < 3) continue;
            const auto estimate = estimateHeightCoefficients(equations, count);
            if (!estimate) continue;
            for (int bits : {48, 40, 32, 24, 16}) {
                const auto candidate = dyadicHeightCandidate(*estimate, order, bits);
                try {
                    if (certify(a, candidate) && certify(b, candidate)) return true;
                } catch (const OverlapArithmeticFailed &) {
                    // This candidate did not give an exact identity.
                }
            }
        } catch (const OverlapArithmeticFailed &) {
            // Another order may admit exact coefficients.
        }
    }
    return false;
}

// Identical native charts give the same contact and oriented normal.
// Different parametrizations of one horizontal plane also agree exactly
// wherever their projections overlap.
bool compatibleProjectedOverlap(const BSplineSurface &a, const BSplineSurface &b,
    int axisX, int axisY, int heightAxis) {
    if (&a == &b) return true;
    const bool sameBasis = a.uDegree() == b.uDegree() && a.vDegree() == b.vDegree() &&
        a.uKnots() == b.uKnots() && a.vKnots() == b.vKnots() &&
        a.uPoleCount() == b.uPoleCount() && a.vPoleCount() == b.vPoleCount();
    if (sameBasis) {
        const auto sameProjectedPole = [](const Vec3 &p, const Vec3 &q) {
            return p.x() == q.x() && p.y() == q.y() && p.z() == q.z();
        };
        bool identical = true;
        for (int i = 0; i < a.uPoleCount() && identical; ++i) for (int j = 0; j < a.vPoleCount(); ++j) {
            cancellationPoint();
            if (!sameProjectedPole(a.pole(i, j), b.pole(i, j)) || a.weight(i, j) != b.weight(i, j)) {
                identical = false;
                break;
            }
        }
        if (identical) return true;
    }
    const auto height = constantGraphHeight(a, heightAxis);
    if (height && height == constantGraphHeight(b, heightAxis)) return true;
    const auto aDirect = affineOverlapLayout(a, axisX, axisY), bDirect = affineOverlapLayout(b, axisX, axisY);
    try {
        if (aDirect && bDirect) return equalAffineGraphHeight(a, *aDirect, b, *bDirect, heightAxis);
        if (aDirect && equalDirectPhysicalHeight(a, *aDirect, b, axisX, axisY, heightAxis)) return true;
        if (bDirect && equalDirectPhysicalHeight(b, *bDirect, a, axisX, axisY, heightAxis)) return true;
        if (!aDirect && !bDirect) {
            const auto polynomial = equalNonaffineHeight(a, b, axisX, axisY, heightAxis);
            if (polynomial) return *polynomial;
        }
    } catch (const OverlapArithmeticFailed &) {
        if (aDirect && bDirect) return false;
    }
    try {
        return equalRationalPhysicalHeight(a, b, axisX, axisY, heightAxis);
    } catch (const OverlapArithmeticFailed &) {
        return false;
    }
}

bool overlapsInterior(const Rectangle &a, const Rectangle &b) {
    return std::min(a.u.hi, b.u.hi) > std::max(a.u.lo, b.u.lo)
        && std::min(a.v.hi, b.v.hi) > std::max(a.v.lo, b.v.lo);
}

struct ProjectedStrip {
    const BSplineSurface *surface;
    Rectangle footprint;
    bool coupled;
    bool exactX;
    bool exactY;
    bool orderedYControls;
    bool weightVariesV;
    bool flat;
};

// Power coefficients in normalized source coordinates. A low total
// degree keeps the rational inverse and the bicubic image within the
// existing degree budget even when the native tensor has a higher degree.
struct SourceHeightPolynomial {
    int degree = 2;
    std::array<std::array<I, 4>, 4> coefficients{};
};

std::optional<SourceHeightPolynomial> sourceHeightPolynomial(const BSplineSurface &s, const Affine &baseline) {
    SourceHeightPolynomial height;
    const int pu = s.uDegree(), pv = s.vDegree();
    for (int u = 0; u <= pu; ++u) for (int v = 0; v <= pv; ++v) {
        // Forward differences convert the native Bézier controls to
        // power coefficients. Only a proved zero may lower the degree.
        std::array<double, 16> terms{};
        std::size_t count = 0;
        bool productsExact = true;
        I difference;
        for (int i = 0; i <= u; ++i) for (int j = 0; j <= v; ++j) {
            const double factor = ((u - i + v - j) % 2 ? -1. : 1.) *
                surface_bounds::choose(u, i) * surface_bounds::choose(v, j);
            const double z = s.pole(i, j).z();
            difference = difference + I(factor) * I(z);
            productsExact = exactProduct(factor, z, terms[count++]) && productsExact;
        }
        if (productsExact && exactZeroSum(terms.data(), count)) continue;
        if (u + v > 3) return {};
        height.degree = std::max(height.degree, u + v);
        height.coefficients[u][v] =
            I(surface_bounds::choose(pu, u) * surface_bounds::choose(pv, v)) * difference;
    }
    const auto u = s.uDomain(), v = s.vDomain();
    height.coefficients[0][0] = height.coefficients[0][0] - at(baseline, u.lo, v.lo);
    height.coefficients[1][0] = height.coefficients[1][0] - baseline.du * (I(u.hi) - I(u.lo));
    height.coefficients[0][1] = height.coefficients[0][1] - baseline.dv * (I(v.hi) - I(v.lo));
    return height;
}

Polynomial sourceHeightOn(const BSplineSurface &s, const SourceHeightPolynomial &height,
                          const std::array<Polynomial, 2> &uv, const Polynomial &w) {
    const auto normalize = [&](const Polynomial &coordinate, Interval domain) {
        return scaled(sum(coordinate, scaled(w, I(domain.lo)), true), I(1.) / (I(domain.hi) - I(domain.lo)));
    };
    const auto u = normalize(uv[0], s.uDomain()), v = normalize(uv[1], s.vDomain());
    Polynomial result;
    for (int i = 0; i <= height.degree; ++i) for (int j = 0; j <= height.degree - i; ++j) {
        const I coefficient = height.coefficients[i][j];
        if (exact(coefficient, 0.)) continue;
        const auto term = product(polynomialPower(u, i), polynomialPower(v, j));
        result = sum(std::move(result),
            scaled(product(term, polynomialPower(w, height.degree - i - j)), coefficient));
    }
    return result;
}

struct SourceProjectionAdjustment {
    std::array<I, 2> shift;
    std::optional<int> fixedAxis;
    I heightRange;
    I heightError;
    SourceHeightPolynomial relief{};
    int degree = 2;
};

std::optional<SourceProjectionAdjustment> sourceProjectionAdjustment(const SourceGraph &source,
    const std::array<Affine, 2> &world, Rectangle box, const std::optional<Affine> &baseline = {}) {
    const auto &[a, b] = world;
    const I determinant = a.du * b.dv - a.dv * b.du;
    if (!strictSign(determinant)) return {};
    const auto &[x, y] = source.zUV;
    const std::array<I, 2> shift{signedQuotient(b.dv * x - a.dv * y, determinant),
                                 signedQuotient(a.du * y - b.du * x, determinant)};
    if (!finite(shift[0]) || !finite(shift[1])) return {};
    const auto &s = *source.surface;
    if (s.uDegree() > 3 || s.vDegree() > 3) return {};
    for (int fixed = 0; fixed < 2; ++fixed) {
        if (baseline || !exact(shift[fixed], 0.)) continue;
        bool independent = true;
        for (int i = 0; i < s.uPoleCount() && independent; ++i) for (int j = 0; j < s.vPoleCount(); ++j) {
            cancellationPoint();
            const auto reference = fixed == 0 ? s.pole(i, 0) : s.pole(0, j);
            if (s.pole(i, j).z() != reference.z()) {
                independent = false;
                break;
            }
        }
        if (independent)
            return SourceProjectionAdjustment{shift, fixed, {}, {}, {},
                std::max(2, fixed == 0 ? s.uDegree() : s.vDegree())};
    }

    // Every actual inverse satisfies q = q0 - shift*relief(q).
    // Bound the segment from q to q0 using the relative control heights.
    const Affine reference = baseline.value_or(Affine{});
    const auto relief = sourceHeightPolynomial(s, reference);
    if (!relief) return {};
    const auto z = [&](int i, int j) {
        const auto p = s.pole(i, j);
        return std::array<I, 1>{I(p.z()) - at(reference, p.x(), p.y())};
    };
    I height(infinity, -infinity);
    for (int i = 0; i < s.uPoleCount(); ++i) for (int j = 0; j < s.vPoleCount(); ++j) {
        const I value = z(i, j).front();
        height.lo = std::min(height.lo, value.lo);
        height.hi = std::max(height.hi, value.hi);
    }
    const I u(box.u.lo, box.u.hi), v(box.v.lo, box.v.hi);
    const I expandedU = hull({u, u + shift[0] * height});
    const I expandedV = hull({v, v + shift[1] * height});
    const P us{I(expandedU.lo), I(expandedU.hi)}, vs{I(expandedV.lo), I(expandedV.hi)};
    const auto du = derivativeTensor<1>(s, s.uDegree(), s.vDegree(), us, vs, true, UVLayout::Direct, z).front();
    const auto dv = derivativeTensor<1>(s, s.uDegree(), s.vDegree(), us, vs, false, UVLayout::Direct, z).front();
    const double rate = magnitude(hull(sum(scaled(du, shift[0]), scaled(dv, shift[1]))));
    // The same directional derivative bounds the scalar fixed-point
    // map t -> z(q0 - shift*t) on the original box.
    const I error = I(rate) * I(magnitude(height));
    if (!(rate < 1.) || !finite(error)) return {};
    return SourceProjectionAdjustment{shift, {}, height, {-error.hi, error.hi}, *relief, relief->degree};
}

// Absorb a tangent plane of the source graph into the affine projection.
// This changes the inverse equation, leaving the projected point and
// the normal offset identical. Only the remaining relief must contract.
Affine sourceReliefBaseline(const SourceGraph &graph, Rectangle box) {
    const auto &s = *graph.surface;
    const auto middle = [](I range) { return I(.5 * range.lo + .5 * range.hi); };
    const I u = middle(I(box.u.lo, box.u.hi)), v = middle(I(box.v.lo, box.v.hi));
    const P us{u}, vs{v};
    const auto z = [&](int i, int j) { return std::array<I, 1>{I(s.pole(i, j).z())}; };
    const I du = middle(hull(derivativeTensor<1>(s, s.uDegree(), s.vDegree(), us, vs,
        true, UVLayout::Direct, z).front()));
    const I dv = middle(hull(derivativeTensor<1>(s, s.uDegree(), s.vDegree(), us, vs,
        false, UVLayout::Direct, z).front()));
    const I origin = middle(hull(graphZOn(graph, us, vs)) - du * u - dv * v);
    return {origin, du, dv};
}

Affine addReliefBaseline(const Affine &base, I scale, const Affine &baseline) {
    return {base.origin + scale * baseline.origin, base.du + scale * baseline.du, base.dv + scale * baseline.dv};
}

Polynomial shearHeight(const SourceGraph &source, int fixed, const Polynomial &parameter, const Polynomial *weight) {
    const auto &s = *source.surface;
    const auto &knots = fixed == 0 ? s.uKnots() : s.vKnots();
    const int degree = fixed == 0 ? s.uDegree() : s.vDegree();
    const auto values = basis(knots, degree, parameter, degree, weight);
    Polynomial height;
    for (int i = 0; i <= degree; ++i)
        height = sum(std::move(height), scaled(values[std::size_t(i)], I((fixed == 0 ? s.pole(i, 0) : s.pole(0, i)).z())));
    if (weight && degree == 1) height = product(height, *weight);
    return height;
}

struct ProjectedSourceCoordinates {
    std::array<Polynomial, 2> uv;
    std::optional<Polynomial> weight;
    std::optional<Polynomial> relief;
    std::optional<std::array<I, 2>> fixedPointBox;
};

bool strictlyInside(Rectangle box, I u, I v) {
    return box.u.lo < u.lo && u.hi < box.u.hi && box.v.lo < v.lo && v.hi < box.v.hi;
}

I coupledImageError(const BSplineSurface &image, int iu, int iv, I u, I v,
                    const SourceProjectionAdjustment &adjustment, const Affine &height, I heightScale) {
    // On this span the actual source point differs from the approximate
    // inverse by -shift*(z-z0). Enclose the image's directional derivative
    // along the segment, even if the approximation crosses a knot.
    const auto &k = adjustment.shift;
    const auto extend = [](I active, Interval span, I error) {
        return I(std::max(active.lo, span.lo), std::min(active.hi, span.hi)) + error;
    };
    u = extend(u, {image.uKnots()[iu], image.uKnots()[iu + 1]}, k[0] * adjustment.heightError);
    v = extend(v, {image.vKnots()[iv], image.vKnots()[iv + 1]}, k[1] * adjustment.heightError);
    const P us{I(u.lo), I(u.hi)}, vs{I(v.lo), I(v.hi)};
    const auto origin = point(image.pole(iu - 3, iv - 3));
    const auto pole = [&](int i, int j) {
        auto p = point(image.pole(i, j));
        for (int axis = 0; axis < 3; ++axis) p[axis] = p[axis] - origin[axis];
        return p;
    };
    const auto du = derivativeTensor<3>(image, iu, iv, us, vs, true, UVLayout::Direct, pole);
    const auto dv = derivativeTensor<3>(image, iu, iv, us, vs, false, UVLayout::Direct, pole);
    VectorPolynomial slope;
    for (int axis = 0; axis < 3; ++axis)
        slope[axis] = sum(scaled(du[axis], k[0]), scaled(dv[axis], k[1]));
    const I offset = heightScale - height.du * k[0] - height.dv * k[1];
    return I(magnitude(adjustment.heightError)) * (squareRoot(squaredUpper(slope)) + I(magnitude(offset)));
}

// Work in target parameters. When the source projection also curves,
// compose the image with an enclosed inverse of the source projection.
double nonlinearProjectedNode(const ProjectedStrip &strip, const BSplineSurface &image,
    int tu, int tv, Rectangle targetBox, Rectangle sourceBox, const std::array<Affine, 2> &world, const Affine &height,
    const SourceGraph *sourceGraph, const SourceProjectionAdjustment *adjustment,
    int axisX, int axisY, double budget, int depth, Work &work, bool &hasInterior) {
    constexpr auto layout = UVLayout::Direct;
    const auto &target = *strip.surface;
    const int heightAxis = 3 - axisX - axisY;
    const I normalSign((axisX + 1) % 3 == axisY ? 1. : -1.);
    const auto &a = world[0], &b = world[1];
    const I determinant = a.du * b.dv - a.dv * b.du;
    const auto pu = target.uDegree(), pv = target.vDegree();
    // Center both polynomial enclosures on the active control net.
    // A distant first pole widens the interval residual during subtraction.
    const IP origin = point(target.pole(tu - pu, tv - pv));
    const bool rational = target.isRational();
    const bool coupled = adjustment && !adjustment->fixedAxis;
    const auto localParameter = [&](Polynomial x, Polynomial y, const Polynomial &w) {
        x = sum(std::move(x), scaled(w, origin[axisX] - a.origin));
        y = sum(std::move(y), scaled(w, origin[axisY] - b.origin));
        const I inverse = signedQuotient(I(1), determinant);
        ProjectedSourceCoordinates coordinates{{
            scaled(sum(scaled(x, b.dv), scaled(y, a.dv), true), inverse),
            scaled(sum(scaled(y, a.du), scaled(x, b.du), true), inverse)}, {}, {}, {}};
        if (adjustment) {
            const auto *denominator = rational ? &w : nullptr;
            if (coupled) {
                coordinates.relief = sourceHeightOn(*sourceGraph->surface, adjustment->relief, coordinates.uv, w);
                coordinates.fixedPointBox = std::array<I, 2>{
                    rationalHull(coordinates.uv[0], w) - adjustment->shift[0] * adjustment->heightRange,
                    rationalHull(coordinates.uv[1], w) - adjustment->shift[1] * adjustment->heightRange};
            } else {
                const int fixed = *adjustment->fixedAxis;
                coordinates.relief = shearHeight(*sourceGraph, fixed, coordinates.uv[fixed], denominator);
            }
            if (rational) {
                coordinates.weight = polynomialPower(w, adjustment->degree);
                const auto promotion = polynomialPower(w, adjustment->degree - 1);
                for (auto &q : coordinates.uv) q = product(q, promotion);
            }
            for (int axis = 0; axis < 2; ++axis)
                if (!exact(adjustment->shift[axis], 0.))
                    coordinates.uv[axis] = sum(std::move(coordinates.uv[axis]),
                        scaled(*coordinates.relief, adjustment->shift[axis]), true);
        }
        return coordinates;
    };
    const auto &ku = target.uKnots(), &kv = target.vKnots();
    const auto bu = basis(ku, tu, P{I(targetBox.u.lo), I(targetBox.u.hi)}, pu);
    const auto bv = basis(kv, tv, P{I(targetBox.v.lo), I(targetBox.v.hi)}, pv);
    const auto homogeneousPole = [&](int i, int j) {
        const auto p = point(target.pole(i, j));
        const I w(target.weight(i, j));
        return std::array<I, 4>{w * (p[0] - origin[0]), w * (p[1] - origin[1]),
                                w * (p[2] - origin[2]), w};
    };
    const auto targetNumerator = [&](const auto &u, const auto &v) {
        return weightedSurface<3>(u, v, layout, [&](int i, int j) {
            i += tu - pu;
            j += tv - pv;
            if (rational) {
                const auto h = homogeneousPole(i, j);
                return IP{h[0], h[1], h[2]};
            }
            auto pole = point(target.pole(i, j));
            for (int k = 0; k < 3; ++k) pole[k] = pole[k] - origin[k];
            return pole;
        });
    };
    const auto weightOn = [&](const auto &u, const auto &v) {
        if (!rational) return Polynomial(I(1));
        if (strip.weightVariesV)
            return weightedSurface<1>(u, v, layout, [&](int i, int j) {
                return std::array<I, 1>{I(target.weight(tu - pu + i, tv - pv + j))};
            }).front();
        const int degree = int(u.front().size()) - 1;
        Polynomial weight(degree, 0);
        for (int i = 0; i <= pu; ++i) for (int j = 0; j <= degree; ++j)
            weight.at(j, 0) = weight.at(j, 0) + I(target.weight(tu - pu + i, 0)) * u[i][j];
        return weight;
    };
    const auto wanted = targetNumerator(bu, bv);
    const auto weight = weightOn(bu, bv);
    const I wRange = hull(weight);
    if (!finite(wRange) || !(wRange.lo > 0.)) throw ProofFailed{};
    const auto projectedCoordinate = [&](int parameter, int axis, int span, int degree, const auto &functions) {
        Polynomial coordinate(parameter == 0 ? degree : 0, parameter == 1 ? degree : 0);
        for (int i = 0; i <= degree; ++i) {
            const int index = span - degree + i;
            const auto pole = parameter == 0 ? target.pole(index, 0) : target.pole(0, index);
            const I relative = I(pole[axis]) - origin[axis];
            for (int j = 0; j <= degree; ++j) {
                auto &coefficient = parameter == 0 ? coordinate.at(j, 0) : coordinate.at(0, j);
                coefficient = coefficient + relative * functions[i][j];
            }
        }
        return coordinate;
    };
    const auto localUV = localParameter(strip.coupled || rational ? wanted[axisX] : projectedCoordinate(0, axisX, tu, pu, bu),
                                        rational ? wanted[axisY] : projectedCoordinate(1, axisY, tv, pv, bv), weight);
    const auto &uv = localUV.uv;
    const auto &parameterWeight = localUV.weight ? *localUV.weight : weight;
    const I localWeight = hull(parameterWeight);
    if (!(localWeight.lo > 0.) || !finite(localWeight)) throw ProofFailed{};
    const auto parameterError = [&](int axis) {
        return coupled ? adjustment->shift[axis] * adjustment->heightError : I(0.);
    };
    const I u = rationalHull(uv[0], parameterWeight) + parameterError(0);
    const I v = rationalHull(uv[1], parameterWeight) + parameterError(1);
    if (!finite(u) || !finite(v)) throw ProofFailed{};
    if (u.hi < sourceBox.u.lo || u.lo > sourceBox.u.hi ||
        v.hi < sourceBox.v.lo || v.lo > sourceBox.v.hi) return 0.;
    hasInterior = hasInterior || (localUV.fixedPointBox
        ? strictlyInside(sourceBox, (*localUV.fixedPointBox)[0], (*localUV.fixedPointBox)[1])
        : strictlyInside(sourceBox, u, v));
    const bool hasOffset = sourceGraph || !constant(height) || !exact(height.origin, 0.);
    const auto heightOn = [&](const std::array<Polynomial, 2> &parameters, const Polynomial &w) {
        return sum(scaled(w, height.origin),
            sum(scaled(parameters[0], height.du), scaled(parameters[1], height.dv)));
    };
    const auto tangents = [&](const P &u, const P &v, const VectorPolynomial &numerator, const Polynomial &w) {
        const auto tangent = [&](bool alongU) {
            if (!rational) {
                const auto pole = [&](int i, int j) { return point(target.pole(i, j)); };
                return derivativeTensor<3>(target, tu, tv, u, v, alongU, layout, pole);
            }
            const auto d = derivativeTensor<4>(target, tu, tv, u, v, alongU, layout, homogeneousPole);
            VectorPolynomial out;
            for (int k = 0; k < 3; ++k)
                out[k] = sum(product(w, d[k]), product(numerator[k], d[3]), true);
            return out;
        };
        return std::array<VectorPolynomial, 2>{tangent(true), tangent(false)};
    };
    const auto imageCells = [&](bool alongU, I span, Interval window) {
        std::vector<TargetCell> cells;
        appendCells(alongU ? image.uKnots() : image.vKnots(), 3,
            alongU ? image.uPoleCount() : image.vPoleCount(), window,
            I(std::max(span.lo, window.lo), std::min(span.hi, window.hi)), I(0), cells);
        return cells;
    };
    const auto us = imageCells(true, u, sourceBox.u), vs = imageCells(false, v, sourceBox.v);
    if (us.empty() || vs.empty()) throw ProofFailed{};
    double upper = 0.;
    const bool fewCells = us.size() <= 2 && vs.size() <= 2;
    if (fewCells) {
        // Extrapolate each intersected image polynomial on the entire box.
        // Subdivision removes irrelevant extrapolation if the bound is loose.
        Polynomial heightWeight, targetWeight;
        I minimumDenominator(1.);
        if (rational) {
            // Bicubic composition uses the sixth power of its parameter
            // weight. Lift target and height from their respective weights.
            const int degree = adjustment ? adjustment->degree : 1;
            work.visit(64 * degree);
            heightWeight = polynomialPower(parameterWeight, 5);
            targetWeight = degree == 1 ? heightWeight : product(heightWeight, polynomialPower(weight, degree - 1));
            const I w(localWeight.lo), wSquared = w * w;
            minimumDenominator = wSquared * wSquared * wSquared;
            if (!(minimumDenominator.lo > 0.) || !finite(minimumDenominator)) throw ProofFailed{};
        }
        std::optional<HeightPatch> offset;
        VectorPolynomial normal;
        std::array<VectorPolynomial, 2> derivatives;
        double lowerNormal = 0.;
        if (hasOffset) {
            work.visit(16);
            auto h = heightOn(uv, parameterWeight);
            if (adjustment) h = sum(std::move(h), scaled(*localUV.relief, sourceGraph->zHeight));
            if (rational) h = product(h, heightWeight);
            if (sourceGraph && !adjustment) {
                work.visit(16);
                auto z = graphZOn(*sourceGraph, uv[0], uv[1], rational ? &weight : nullptr);
                if (rational) {
                    // The homogeneous source graph uses W to the sum of its
                    // two degrees. Bring it to the common W⁶ denominator.
                    const int degree = sourceGraph->surface->uDegree() + sourceGraph->surface->vDegree();
                    if (degree < 6) z = product(z, polynomialPower(weight, 6 - degree));
                }
                h = sum(std::move(h), scaled(std::move(z), sourceGraph->zHeight));
            }
            offset = HeightPatch{hull(h), std::move(h)};
            if (!strip.flat) {
                derivatives = tangents(P{I(targetBox.u.lo), I(targetBox.u.hi)},
                                       P{I(targetBox.v.lo), I(targetBox.v.hi)}, wanted, weight);
                normal = cross(derivatives[0], derivatives[1]);
                lowerNormal = regularNormalLower(derivatives[0], derivatives[1], normal);
            }
        }
        std::optional<Polynomial> residualWeight;
        for (const auto &cu : us) for (const auto &cv : vs) {
            work.visit(rational ? (offset ? 128 : 64) : (offset ? 32 : 16));
            const auto candidate = surfaceOn(image, cu.span, cv.span, uv[0], uv[1], origin, layout,
                                             rational ? &parameterWeight : nullptr);
            VectorPolynomial residual;
            for (int k = 0; k < 3; ++k)
                residual[k] = sum(candidate[k], rational ? product(wanted[k], targetWeight) : wanted[k], true);
            // A flat chart is already proved regular with positive XY
            // determinant. Its axial normal is exact on every span.
            if (offset && strip.flat)
                residual[heightAxis] = sum(std::move(residual[heightAxis]), scaled(offset->polynomial, normalSign), true);
            I certified(infinity);
            if (!offset || strip.flat) {
                certified = squareRoot(squaredUpper(residual)) / minimumDenominator;
            } else if (lowerNormal > 0.) {
                const auto &d = residual.front(), &c = normal.front(), &h = offset->polynomial;
                const bool withinDegree = std::max(d.u, h.u) + c.u <= maxPolynomialDegree &&
                                          std::max(d.v, h.v) + c.v <= maxPolynomialDegree;
                if (withinDegree) {
                    certified = I(projectedNormalUpper(residual, normal, *offset, lowerNormal)) / minimumDenominator;
                } else {
                    // The normal-cone bound avoids raising the degree. Divide
                    // in the Bernstein basis before enclosing physical error.
                    if (rational && !residualWeight) residualWeight = product(heightWeight, parameterWeight);
                    certified = I(coneUpper(std::move(residual), derivatives[0], derivatives[1], *offset,
                        Polynomial(I(1.)), 1., residualWeight ? &*residualWeight : nullptr));
                }
            }
            if (!finite(certified)) { upper = infinity; break; }
            if (coupled) {
                work.visit(16);
                certified = certified + coupledImageError(image, cu.span, cv.span, u, v,
                    *adjustment, height, sourceGraph->zHeight);
            }
            upper = std::max(upper, certified.hi);
        }
        const auto testInterior = [&](double fractionU, double fractionV, bool checkResidual) {
            const double mu = (1. - fractionU) * targetBox.u.lo + fractionU * targetBox.u.hi;
            const double mv = (1. - fractionV) * targetBox.v.lo + fractionV * targetBox.v.hi;
            if (!(targetBox.u.lo < mu && mu < targetBox.u.hi &&
                  targetBox.v.lo < mv && mv < targetBox.v.hi)) return;
            VectorPolynomial atMidpoint;
            Polynomial pointWeight(I(1.));
            if (rational) {
                const auto puBasis = basis(ku, tu, P{I(mu)}, pu);
                const auto pvBasis = basis(kv, tv, P{I(mv)}, pv);
                atMidpoint = targetNumerator(puBasis, pvBasis);
                pointWeight = weightOn(puBasis, pvBasis);
            } else {
                atMidpoint = surfaceOn(target, tu, tv, Polynomial(I(mu)), Polynomial(I(mv)), origin, layout);
            }
            const auto local = localParameter(atMidpoint[axisX], atMidpoint[axisY], pointWeight);
            const I denominator = hull(pointWeight), sourceDenominator = local.weight ? hull(*local.weight) : denominator;
            if (!(denominator.lo > 0.) || !finite(denominator) ||
                !(sourceDenominator.lo > 0.) || !finite(sourceDenominator)) return;
            if (local.fixedPointBox &&
                !strictlyInside(sourceBox, (*local.fixedPointBox)[0], (*local.fixedPointBox)[1])) return;
            const I x = hull(local.uv[0]) / sourceDenominator + parameterError(0);
            const I y = hull(local.uv[1]) / sourceDenominator + parameterError(1);
            if (!strictlyInside(sourceBox, x, y)) return;
            hasInterior = true;
            if (!checkResidual) return;
            IP pointOffset{};
            if (offset) {
                const auto derivatives = tangents(P{I(mu)}, P{I(mv)}, atMidpoint, pointWeight);
                I pointHeight = height.origin + height.du * x + height.dv * y;
                if (sourceGraph) {
                    I relief = local.relief ? hull(*local.relief) / sourceDenominator :
                        hull(graphZOn(*sourceGraph, P{x}, P{y}));
                    if (coupled) relief = relief + adjustment->heightError;
                    pointHeight = pointHeight + sourceGraph->zHeight * relief;
                }
                const auto value = projectedPointOffset(derivatives[0], derivatives[1], pointHeight);
                if (!value) return;
                pointOffset = *value;
            }
            if (rational)
                for (auto &k : atMidpoint) k = Polynomial(hull(k) / denominator);
            for (const auto &cu : us) for (const auto &cv : vs) {
                const auto &imageU = image.uKnots(), &imageV = image.vKnots();
                if (!(std::max(sourceBox.u.lo, imageU[cu.span]) < x.lo && x.hi < std::min(sourceBox.u.hi, imageU[cu.span + 1])
                    && std::max(sourceBox.v.lo, imageV[cv.span]) < y.lo && y.hi < std::min(sourceBox.v.hi, imageV[cv.span + 1])))
                    continue;
                const auto actual = surfaceOn(image, cu.span, cv.span, Polynomial(x), Polynomial(y), origin, layout);
                checkProjectedPointResidual(actual, atMidpoint, pointOffset, budget);
            }
        };
        if (upper <= budget) {
            if (!hasInterior) testInterior(.5, .5, false);
            return upper;
        }
        testInterior(.5, .5, true);
        if (depth == 0) {
            // The midpoint can lie exactly on the source boundary while
            // another point in the same cell proves a budget violation.
            testInterior(.25, .5, true);
            testInterior(.75, .5, true);
            testInterior(.5, .25, true);
            testInterior(.5, .75, true);
        }
    }
    // An unresolved leaf must block certification, but it must not hide
    // a strict interior witness in the other half or on a later patch.
    if (depth == maxDepth) return infinity;
    work.visit();
    const bool splitU = targetBox.u.length() >= targetBox.v.length();
    const auto side = splitU ? targetBox.u : targetBox.v;
    const double middle = .5 * side.lo + .5 * side.hi;
    if (!(side.lo < middle && middle < side.hi)) return infinity;
    Rectangle first = targetBox, second = targetBox;
    (splitU ? first.u : first.v).hi = middle;
    (splitU ? second.u : second.v).lo = middle;
    const auto descend = [&](Rectangle box) {
        return nonlinearProjectedNode(strip, image, tu, tv, box, sourceBox, world, height, sourceGraph,
            adjustment, axisX, axisY, budget, depth + 1, work, hasInterior);
    };
    const double firstBound = descend(first);
    return std::max(firstBound, descend(second));
}

std::optional<std::array<Rectangle, 2>> bisect(Rectangle r) {
    const bool alongU = r.u.length() >= r.v.length();
    const auto side = alongU ? r.u : r.v;
    const double middle = .5 * side.lo + .5 * side.hi;
    if (!(side.lo < middle && middle < side.hi)) return {};
    auto right = r;
    (alongU ? r.u : r.v).hi = middle;
    (alongU ? right.u : right.v).lo = middle;
    return std::array<Rectangle, 2>{r, right};
}

I sourceProjectionJacobian(const SourceGraph &source, const std::array<Affine, 2> &world, Rectangle r) {
    const auto &[a, b] = world;
    const auto &[x, y] = source.zUV;
    const auto &s = *source.surface;
    const P u{I(r.u.lo), I(r.u.hi)}, v{I(r.v.lo), I(r.v.hi)};
    const auto z = [&](int i, int j) { return std::array<I, 1>{I(s.pole(i, j).z())}; };
    const auto du = derivativeTensor<1>(s, s.uDegree(), s.vDegree(), u, v, true, UVLayout::Direct, z).front();
    const auto dv = derivativeTensor<1>(s, s.uDegree(), s.vDegree(), u, v, false, UVLayout::Direct, z).front();
    const auto variation = sum(scaled(du, x * b.dv - y * a.dv), scaled(dv, y * a.du - x * b.du));
    // The two nonlinear columns are multiples of the same vector, so
    // their product cancels from the determinant before taking bounds.
    return (a.du * b.dv - a.dv * b.du) + hull(variation);
}

bool regularSourceProjection(const SourceGraph &source, const std::array<Affine, 2> &world,
                             Rectangle r, I sign, int depth, Work &work) {
    work.visit();
    const I area = sign * sourceProjectionJacobian(source, world, r);
    if (!finite(area) || area.hi <= 0.) return false;
    if (area.lo > 0.) return true;
    if (depth == maxDepth) return false;
    const auto halves = bisect(r);
    return halves &&
           regularSourceProjection(source, world, halves->front(), sign, depth + 1, work) &&
           regularSourceProjection(source, world, halves->back(), sign, depth + 1, work);
}

Rectangle projectedChartInterior(const BSplineSurface &s, int axisX, int axisY) {
    const int lastU = s.uPoleCount() - 1, lastV = s.vPoleCount() - 1;
    Rectangle inner{{-infinity, infinity}, {-infinity, infinity}};
    // Positive weights keep each boundary in its control hull. The four
    // edges lie in their respective exterior half-planes. A straight
    // homotopy to the rectangle sides proves winding one in its interior.
    for (int j = 0; j <= lastV; ++j) {
        cancellationPoint();
        inner.u.lo = std::max(inner.u.lo, s.pole(0, j)[axisX]);
        inner.u.hi = std::min(inner.u.hi, s.pole(lastU, j)[axisX]);
    }
    for (int i = 0; i <= lastU; ++i) {
        cancellationPoint();
        inner.v.lo = std::max(inner.v.lo, s.pole(i, 0)[axisY]);
        inner.v.hi = std::min(inner.v.hi, s.pole(i, lastV)[axisY]);
    }
    return inner;
}

struct DirectSourceProjection {
    const SourceGraph *source; // null for a planar source
    std::array<Affine, 2> world;
    Affine height;
    std::array<int, 2> axes;
    I normalSign;
    double level;
    std::optional<PhysicalHeightModel> graph;
    std::vector<Rectangle> interiors;
    std::optional<Rectangle> footprint;
};

struct DirectSourceSample {
    VectorPolynomial support;
    std::optional<HeightPatch> height;
    VectorPolynomial normal;
};

DirectSourceSample directSourceOn(const DirectSourceProjection &map, Rectangle box, const IP &origin) {
    const auto *source = map.source;
    const auto relief = source ? graphZOn(*source, P{I(box.u.lo), I(box.u.hi)}, P{I(box.v.lo), I(box.v.hi)}) :
                                 Polynomial(I(0.));
    const auto [x, y] = map.axes;
    const int z = 3 - x - y;
    const auto &graph = map.graph;
    const I x0 = graph ? I(graph->x.origin) : origin[x], y0 = graph ? I(graph->y.origin) : origin[y];
    const auto projectedOn = [&](int axis, I center) {
        auto affine = map.world[axis];
        affine.origin = affine.origin - center;
        auto coordinate = affineOn(affine, box);
        return source ? sum(std::move(coordinate), scaled(relief, source->zUV[axis])) : coordinate;
    };
    auto u = projectedOn(0, x0), v = projectedOn(1, y0);
    auto height = affineOn(map.height, box);
    if (source) height = sum(std::move(height), scaled(relief, source->zHeight));
    DirectSourceSample sample;
    if (!graph) {
        sample.support[x] = std::move(u);
        sample.support[y] = std::move(v);
        sample.support[z] = sum(Polynomial(I(map.level) - origin[z]), scaled(std::move(height), map.normalSign));
        return sample;
    }

    sample.support[x] = sum(u, Polynomial(x0 - origin[x]));
    sample.support[y] = sum(v, Polynomial(y0 - origin[y]));
    const I sx = I(1.) / I(graph->x.scale), sy = I(1.) / I(graph->y.scale);
    u = scaled(std::move(u), sx); v = scaled(std::move(v), sy);
    const auto &c = graph->height.coefficients;
    auto &zOn = sample.support[z];
    zOn = Polynomial(I(c[0][0]) - origin[z]);
    std::array<Polynomial, 2> slope;
    std::vector<Polynomial> up{Polynomial(I(1.))}, vp{Polynomial(I(1.))};
    for (int i = 1; i <= graph->degree; ++i) {
        up.push_back(product(up.back(), u));
        vp.push_back(product(vp.back(), v));
    }
    for (int i = 0; i <= graph->degree; ++i) for (int j = 0; j <= graph->degree - i; ++j) {
        const double coefficient = c[i][j];
        if ((!i && !j) || coefficient == 0.) continue;
        zOn = sum(std::move(zOn), scaled(product(up[i], vp[j]), I(coefficient)));
        if (i) slope[0] = sum(std::move(slope[0]),
            scaled(product(up[i - 1], vp[j]), I(i) * I(coefficient)));
        if (j) slope[1] = sum(std::move(slope[1]),
            scaled(product(up[i], vp[j - 1]), I(j) * I(coefficient)));
    }
    // The graph's normal in physical projected axes is proportional to
    // (-dz/dx, -dz/dy, 1). The z component gives a unit lower bound.
    sample.normal[x] = scaled(std::move(slope[0]), I(-1.) * map.normalSign * sx);
    sample.normal[y] = scaled(std::move(slope[1]), I(-1.) * map.normalSign * sy);
    sample.normal[z] = Polynomial(map.normalSign);
    sample.height = HeightPatch{hull(height), std::move(height)};
    return sample;
}

double directGraphNormalUpper(const VectorPolynomial &residual, const VectorPolynomial &normal,
                              const HeightPatch &height) {
    std::array<int, 2> difference{height.polynomial.u, height.polynomial.v}, normalDegree{};
    for (std::size_t i = 0; i < residual.size(); ++i) {
        difference[0] = std::max(difference[0], residual[i].u);
        difference[1] = std::max(difference[1], residual[i].v);
        normalDegree[0] = std::max(normalDegree[0], normal[i].u);
        normalDegree[1] = std::max(normalDegree[1], normal[i].v);
    }
    if (difference[0] + normalDegree[0] <= maxPolynomialDegree &&
        difference[1] + normalDegree[1] <= maxPolynomialDegree)
        return projectedNormalUpper(residual, normal, height, 1.);

    // A constant reference length avoids increasing the residual degree.
    // Each component's Bernstein hull encloses its contribution to |n|.
    I normSquared;
    for (const auto &component : normal) {
        const I h = hull(component);
        const I absolute(std::max({0., h.lo, -h.hi}), magnitude(h));
        normSquared = normSquared + absolute * absolute;
    }
    const I length = squareRoot(normSquared);
    const I reference(std::max(1., .5 * length.lo + .5 * length.hi));
    VectorPolynomial differenceAtReference;
    for (std::size_t i = 0; i < residual.size(); ++i)
        differenceAtReference[i] = sum(scaled(residual[i], reference), product(normal[i], height.polynomial), true);
    return ((squareRoot(squaredUpper(differenceAtReference)) +
        I(magnitude(height.range)) * I(magnitude(length - reference))) / reference).hi;
}

constexpr std::array<std::array<double, 2>, 5> directWitnessFractions{{
    {.5,.5}, {.25,.5}, {.75,.5}, {.5,.25}, {.5,.75}
}};

double directSourceNode(const DirectSourceProjection &map, const BSplineSurface &image, int iu, int iv,
                      Rectangle r, double budget, int depth, Work &work, bool &hasInterior) {
    work.visit();
    if (map.footprint && !map.source) {
        // Each polynomial applies only inside its own physical rectangle.
        // Clip on the affine projection before evaluating either surface.
        const auto &box = *map.footprint;
        const I px = range(map.world[0], r.u, r.v), py = range(map.world[1], r.u, r.v);
        // Joined coverage and matching normals extend the interior
        // bound to seams. A boundary-only touch needs no separate proof.
        if (finite(px) && finite(py) && !overlapsInterior({{px.lo, px.hi}, {py.lo, py.hi}}, box)) return 0.;
        if (!clipObliqueCell(map.world, {{box.u, box.v}, true}, r)) return 0.;
    }
    const IP origin = point(image.pole(iu - 3, iv - 3));
    const auto wanted = directSourceOn(map, r, origin);
    const auto [x, y] = map.axes;
    if (map.footprint && map.source) {
        const I px = hull(wanted.support[x]) + origin[x], py = hull(wanted.support[y]) + origin[y];
        const auto &box = *map.footprint;
        if (px.hi < box.u.lo || px.lo > box.u.hi || py.hi < box.v.lo || py.lo > box.v.hi) return 0.;
    }
    const auto actual = surfaceOn(image, iu, iv, P{I(r.u.lo), I(r.u.hi)}, P{I(r.v.lo), I(r.v.hi)},
        origin, UVLayout::Direct);
    VectorPolynomial residual;
    for (int axis = 0; axis < 3; ++axis)
        residual[axis] = sum(actual[axis], wanted.support[axis], true);
    const double upper = wanted.height ? directGraphNormalUpper(residual, wanted.normal, *wanted.height) :
                                         squareRoot(squaredUpper(residual)).hi;
    if (!hasInterior || upper > budget) {
        for (const auto &[fu, fv] : directWitnessFractions) {
            const double u = (1. - fu) * r.u.lo + fu * r.u.hi;
            const double v = (1. - fv) * r.v.lo + fv * r.v.hi;
            if (!(r.u.lo < u && u < r.u.hi && r.v.lo < v && v < r.v.hi)) continue;
            work.visit(map.interiors.size());
            const auto sample = directSourceOn(map, {{u,u}, {v,v}}, origin);
            const I px = hull(sample.support[x]) + origin[x], py = hull(sample.support[y]) + origin[y];
            if (std::none_of(map.interiors.begin(), map.interiors.end(),
                            [&](Rectangle box) { return strictlyInside(box, px, py); })) continue;
            hasInterior = true;
            if (upper <= budget) break;
            const auto atPoint = surfaceOn(image, iu, iv, Polynomial(I(u)), Polynomial(I(v)), origin, UVLayout::Direct);
            IP offset{};
            if (sample.height) {
                IP normal;
                for (int axis = 0; axis < 3; ++axis) normal[axis] = hull(sample.normal[axis]);
                const I length = squareRoot(scalar(normal, normal));
                for (int axis = 0; axis < 3; ++axis) offset[axis] = sample.height->range * normal[axis] / length;
            }
            checkProjectedPointResidual(atPoint, sample.support, offset, budget);
        }
    }
    if (upper <= budget) return upper;
    // Tighten the clipped join or the forward relief enclosure locally.
    // The planar pass with a common height still checks each span once.
    const auto halves = (map.source || map.footprint) && depth < maxDepth ? bisect(r) : std::nullopt;
    if (!halves) return infinity;
    const double first = directSourceNode(map, image, iu, iv, halves->front(), budget, depth + 1, work, hasInterior);
    return std::max(first, directSourceNode(map, image, iu, iv, halves->back(), budget, depth + 1, work, hasInterior));
}

std::optional<PhysicalHeightModel> commonDirectHeight(const std::vector<ProjectedStrip> &strips,
    int x, int y, int z, int maxDegree) {
    for (int degree = 1; degree <= maxDegree; ++degree) {
        const auto model = derivePhysicalHeightModel(*strips.front().surface, x, y, z, degree);
        if (!model) continue;
        try {
            if (std::all_of(strips.begin() + 1, strips.end(), [&](const ProjectedStrip &strip) {
                    return certifyPhysicalHeight(*strip.surface, x, y, z, model->x, model->y, model->height, model->degree);
                })) return model;
        } catch (const OverlapArithmeticFailed &) {
            // A different homogeneous degree may admit exact coefficients.
        }
    }
    return {};
}

std::array<std::array<double, maxPhysicalHeightDegree + 1>, 2> polynomialSeam(
    const PhysicalHeightModel &model, double seam, double transverseOrigin, bool alongX) {
    // Height and its crossing derivative determine the full normal.
    // Express both in powers about the same physical transverse origin.
    const double d = overlapAdd(seam, -(alongX ? model.x.origin : model.y.origin));
    const double shift = overlapAdd(transverseOrigin, -(alongX ? model.y.origin : model.x.origin));
    std::array<double, maxPhysicalHeightDegree + 1> powers{1.};
    for (int i = 1; i <= model.degree; ++i) powers[i] = overlapMultiply(powers[i - 1], shift);
    std::array<std::array<double, maxPhysicalHeightDegree + 1>, 2> result{};
    for (int t = 0; t <= model.degree; ++t) {
        double height = 0., derivative = 0.;
        for (int n = model.degree - t; n >= 0; --n) {
            const auto &c = model.height.coefficients;
            derivative = overlapAdd(height, overlapMultiply(d, derivative));
            height = overlapAdd(alongX ? c[n][t] : c[t][n], overlapMultiply(d, height));
        }
        for (int k = 0; k <= t; ++k) {
            const double basis = overlapMultiply(surface_bounds::choose(t, k), powers[t - k]);
            result[0][k] = overlapAdd(result[0][k], overlapMultiply(height, basis));
            result[1][k] = overlapAdd(result[1][k], overlapMultiply(derivative, basis));
        }
    }
    return result;
}

struct DirectHeightPiece {
    Rectangle footprint;
    PhysicalHeightModel graph;
};

bool joinedPolynomialCoverage(const std::vector<DirectHeightPiece> &pieces, Rectangle needed, Work &work) {
    // Check each shared edge at a common transverse origin. T-junctions
    // can have different transverse extents on either side of a seam.
    try {
        for (std::size_t i = 0; i < pieces.size(); ++i) for (std::size_t j = 0; j < i; ++j) {
            work.visit();
            const auto &a = pieces[i], &b = pieces[j];
            const Interval x{std::max(a.footprint.u.lo, b.footprint.u.lo), std::min(a.footprint.u.hi, b.footprint.u.hi)};
            const Interval y{std::max(a.footprint.v.lo, b.footprint.v.lo), std::min(a.footprint.v.hi, b.footprint.v.hi)};
            if (x.lo > x.hi || y.lo > y.hi) continue;
            if (x.lo < x.hi && y.lo < y.hi) return false;
            const bool alongX = x.lo == x.hi;
            const Interval crossing = alongX ? x : y, transverse = alongX ? y : x;
            const auto first = polynomialSeam(a.graph, crossing.lo, transverse.lo, alongX);
            const auto second = polynomialSeam(b.graph, crossing.lo, transverse.lo, alongX);
            if (transverse.lo < transverse.hi) {
                if (first != second) return false;
            } else if (first[0][0] != second[0][0] || first[0][1] != second[0][1] || first[1][0] != second[1][0]) {
                return false;
            }
        }
    } catch (const OverlapArithmeticFailed &) {
        return false;
    }

    // On each open X slab the active closed rectangles are constant.
    // Their Y intervals must cover the source enclosure, with no gaps.
    std::vector<double> cuts{needed.u.lo, needed.u.hi};
    for (const auto &piece : pieces) {
        for (double boundary : {piece.footprint.u.lo, piece.footprint.u.hi})
            if (needed.u.lo < boundary && boundary < needed.u.hi) cuts.push_back(boundary);
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    for (std::size_t i = 1; i < cuts.size(); ++i) {
        std::vector<Interval> cover;
        for (const auto &piece : pieces) {
            work.visit();
            if (piece.footprint.u.lo <= cuts[i - 1] && cuts[i] <= piece.footprint.u.hi)
                cover.push_back(piece.footprint.v);
        }
        std::sort(cover.begin(), cover.end(), [](Interval a, Interval b) { return a.lo < b.lo; });
        double covered = needed.v.lo;
        for (const auto interval : cover) {
            if (interval.lo > covered) break;
            covered = std::max(covered, interval.hi);
        }
        if (covered < needed.v.hi) return false;
    }
    return cuts.size() > 1;
}

std::vector<DirectSourceProjection> joinedDirectProjections(const DirectSourceProjection &projection,
    const std::vector<ProjectedStrip> &strips, Rectangle sourceBox, int maxDegree, Work &work) {
    const auto [x, y] = projection.axes;
    std::vector<DirectHeightPiece> pieces;
    pieces.reserve(strips.size());
    for (const auto &strip : strips) {
        work.visit();
        const auto inner = projectedChartInterior(*strip.surface, x, y);
        const auto &box = strip.footprint;
        std::optional<PhysicalHeightModel> graph;
        for (int degree = 2; degree <= maxDegree && !graph; ++degree) {
            work.visit();
            graph = derivePhysicalHeightModel(*strip.surface, x, y, 3 - x - y, degree);
        }
        // Winding on the interior and the outer control hull prove the
        // entire closed chart rectangle in physical coordinates.
        if (!graph || inner.u.lo != box.u.lo || inner.u.hi != box.u.hi ||
            inner.v.lo != box.v.lo || inner.v.hi != box.v.hi ||
            graph->x.origin != box.u.lo || graph->y.origin != box.v.lo) return {};
        pieces.push_back({box, std::move(*graph)});
    }
    const auto projected = directSourceOn(projection, sourceBox, {});
    const I px = hull(projected.support[x]), py = hull(projected.support[y]);
    if (!finite(px) || !finite(py) || !(px.lo < px.hi && py.lo < py.hi) ||
        !joinedPolynomialCoverage(pieces, {{px.lo, px.hi}, {py.lo, py.hi}}, work)) return {};
    std::vector<DirectSourceProjection> maps;
    maps.reserve(pieces.size());
    for (auto &piece : pieces) {
        maps.push_back(projection);
        auto &map = maps.back();
        map.graph = std::move(piece.graph);
        map.footprint = piece.footprint;
        map.interiors.push_back(piece.footprint);
    }
    return maps;
}

SurfaceMappingBoundResult planarControlNetResidual(const DirectSourceProjection &map, const BSplineSurface &image,
    Rectangle r, double budget, Work &work) {
    if (!image.uDomain().contains(r.u.lo) || !image.uDomain().contains(r.u.hi) ||
        !image.vDomain().contains(r.v.lo) || !image.vDomain().contains(r.v.hi)) return {};
    const int nu = image.uPoleCount(), nv = image.vPoleCount();
    const auto &uk = image.uKnots(), &vk = image.vKnots();
    const auto activePoles = [](const std::vector<double> &knots, int count, Interval range) {
        // The bicubic is position-continuous at its knots. The right span
        // at the lower end and the left span at the upper end therefore
        // cover the closed window without pulling in inactive controls.
        const int first = containing(knots, 3, count, {range.lo, range.lo}) - 3;
        const int end = int(std::lower_bound(knots.begin() + 3, knots.begin() + count + 1, range.hi) - knots.begin());
        return std::pair{first, end};
    };
    const auto [firstU, endU] = activePoles(uk, nu, r.u);
    const auto [firstV, endV] = activePoles(vk, nv, r.v);
    const std::size_t witnessCost = 2 + (1 + directWitnessFractions.size()) * map.interiors.size();
    if (witnessCost >= work.left) return {};
    const auto insideContact = [&](const Vec2 &uv) {
        if (!(r.u.lo < uv.x() && uv.x() < r.u.hi && r.v.lo < uv.y() && uv.y() < r.v.hi)) return false;
        work.visit(map.interiors.size());
        const I x = at(map.world[0], uv.x(), uv.y()), y = at(map.world[1], uv.x(), uv.y());
        return std::any_of(map.interiors.begin(), map.interiors.end(),
            [&](Rectangle box) { return strictlyInside(box, x, y); });
    };
    std::optional<Vec2> interior;
    for (const auto &[fu, fv] : directWitnessFractions) {
        const Vec2 uv((1. - fu) * r.u.lo + fu * r.u.hi, (1. - fv) * r.v.lo + fv * r.v.hi);
        if (insideContact(uv)) {
            interior = uv;
            break;
        }
    }
    if (!interior) return {};
    const auto checkPoint = [&](const Vec2 &uv) {
        work.visit();
        const double u = uv.x(), v = uv.y();
        const int iu = containing(uk, 3, nu, {u, u}), iv = containing(vk, 3, nv, {v, v});
        const IP origin = point(image.pole(iu - 3, iv - 3));
        const auto actual = surfaceOn(image, iu, iv, Polynomial(I(u)), Polynomial(I(v)), origin, UVLayout::Direct);
        const auto wanted = directSourceOn(map, {{u, u}, {v, v}}, origin);
        checkProjectedPointResidual(actual, wanted.support, {}, budget);
    };

    const auto [x, y] = map.axes;
    const int z = 3 - x - y;
    std::array<Affine, 3> expected;
    expected[x] = map.world[0];
    expected[y] = map.world[1];
    expected[z] = {I(map.level) + map.normalSign * map.height.origin,
        map.normalSign * map.height.du, map.normalSign * map.height.dv};
    const auto terms = [&](const std::vector<double> &knots, int first, int end, bool alongU) {
        std::vector<IP> result;
        result.reserve(std::size_t(end - first));
        for (int i = first; i < end; ++i) {
            cancellationPoint();
            const I g = (I(knots[i + 1]) + I(knots[i + 2]) + I(knots[i + 3])) / I(3.);
            IP values;
            for (int axis = 0; axis < 3; ++axis)
                values[axis] = (alongU ? expected[axis].du : expected[axis].dv) * g;
            result.push_back(values);
        }
        return result;
    };
    const auto u = terms(uk, firstU, endU, true), v = terms(vk, firstV, endV, false);

    // The affine map has an exact representation on the same spline basis
    // with Greville abscissae as coefficients. Positivity and partition of
    // unity bound the norm of the residual by the maximum coefficient norm.
    // validate() already bounds the native net to maxPoles. This single
    // linear pass uses that bound. Work is reserved for geometric queries
    // and adaptive cell subdivision, including the point witness below.
    double upperSquared = 0.;
    const double budgetSquared = (I(budget) * I(budget)).hi;
    for (int i = firstU; i < endU; ++i) for (int j = firstV; j < endV; ++j) {
        cancellationPoint();
        const auto &uTerm = u[std::size_t(i - firstU)], &vTerm = v[std::size_t(j - firstV)];
        auto residual = point(image.pole(i, j));
        for (int axis = 0; axis < 3; ++axis)
            residual[axis] = (residual[axis] - expected[axis].origin) - uTerm[axis] - vTerm[axis];
        const I squared = scalar(residual, residual);
        if (!finite(squared)) return {};
        if (squared.hi > budgetSquared) {
            // A coefficient is not a rejection witness. Look on its
            // support first, then use the previously established contact.
            const Vec2 local(.5 * std::max(r.u.lo, uk[i]) + .5 * std::min(r.u.hi, uk[i + 4]),
                             .5 * std::max(r.v.lo, vk[j]) + .5 * std::min(r.v.hi, vk[j + 4]));
            if (insideContact(local)) checkPoint(local);
            if (local.x() != interior->x() || local.y() != interior->y()) checkPoint(*interior);
            return {};
        }
        upperSquared = std::max(upperSquared, squared.hi);
    }
    const double upper = squareRoot(I(upperSquared)).hi;
    return upper <= budget ? SurfaceMappingBoundResult{SurfaceMappingBoundStatus::Certified, upper}
                           : SurfaceMappingBoundResult{};
}

bool directGridFitsWork(std::size_t uSpans, std::size_t vSpans, std::size_t charts, const Work &work,
                        std::size_t projections = 1) {
    // One visit per projection and up to five candidates per chart in each cell.
    return uSpans <= work.left / vSpans / (projections + directWitnessFractions.size() * charts);
}

SurfaceMappingBoundResult affinePlanarControlNet(const std::vector<GraphPatch> &graphs, const BSplineSurface &image,
    Rectangle r, const std::array<Affine, 2> &world, const Affine &height, const std::array<int, 2> &axes,
    I normalSign, double budget, Work &work) {
    const auto us = cuts(image.uKnots(), r.u), vs = cuts(image.vKnots(), r.v);
    if (directGridFitsWork(us.size() - 1, vs.size() - 1, graphs.size(), work)) return {};
    const int z = 3 - axes[0] - axes[1];
    const double level = graphs.front().carrier.base.pole(0, 0)[z];
    DirectSourceProjection projection{nullptr, world, height, axes, normalSign, level, {}, {}, {}};
    for (const auto &patch : graphs) {
        cancellationPoint();
        if (!patch.fullDomain || !patch.contactIsRegular || constantGraphHeight(patch.carrier.base, z) != level) return {};
        // These domains are physical X/Y intervals: the accepted native
        // affine chart is either direct or transposed with proven orientation.
        projection.interiors.push_back({patch.u, patch.v});
    }
    return planarControlNetResidual(projection, image, r, budget, work);
}

SurfaceMappingBoundResult directSourceResidual(const SourceGraph *source, const BSplineSurface &image,
    const std::vector<ProjectedStrip> &strips, Rectangle r, const std::array<Affine, 2> &world,
    const Affine &height, const std::array<int, 2> &axes, double budget, Work &work) {
    if (strips.empty()) return {};
    const auto [x, y] = axes;
    const int z = 3 - x - y;
    const double level = strips.front().surface->pole(0, 0)[z];
    const I sign((x + 1) % 3 == y ? 1. : -1.);
    DirectSourceProjection projection{source, world, height, axes, sign, level, {}, {}, {}};
    const bool flat = std::all_of(strips.begin(), strips.end(), [&](const ProjectedStrip &strip) {
        return strip.flat && strip.surface->pole(0, 0)[z] == level;
    });
    // A support of degree d composes to at most d times the source
    // degree. Its normal derivative times source height fits the same bound.
    const int maxDegree = source ? std::min(maxPhysicalHeightDegree, maxPolynomialDegree /
        std::max({1, source->surface->uDegree(), source->surface->vDegree()})) : maxPhysicalHeightDegree;
    if (!flat) projection.graph = commonDirectHeight(strips, x, y, z, maxDegree);
    std::vector<DirectSourceProjection> maps;
    if (flat || projection.graph) {
        for (const auto &strip : strips)
            projection.interiors.push_back(projectedChartInterior(*strip.surface, x, y));
        maps.push_back(std::move(projection));
    } else {
        maps = joinedDirectProjections(projection, strips, r, maxDegree, work);
        if (maps.empty()) return {};
    }
    // In the rank-one projection, any two parameters mapping to the same
    // point differ along the affine inverse of the relief direction. A
    // fixed, nonzero Jacobian sign implies strict monotonicity on that line.
    // Evaluate the physical residual forward, without composing an inverse.
    if (source) {
        const double u = .5 * r.u.lo + .5 * r.u.hi, v = .5 * r.v.lo + .5 * r.v.hi;
        const I center = sourceProjectionJacobian(*source, world, {{u,u}, {v,v}});
        if (!strictSign(center) ||
            !regularSourceProjection(*source, world, r, I(center.lo > 0. ? 1. : -1.), 0, work)) return {};
    }
    const auto &uk = image.uKnots(), &vk = image.vKnots();
    if (r.u.lo < image.uDomain().lo || r.u.hi > image.uDomain().hi ||
        r.v.lo < image.vDomain().lo || r.v.hi > image.vDomain().hi) return {};
    const auto us = cuts(uk, r.u), vs = cuts(vk, r.v);
    // Check the base cost before visiting the optional planar grid.
    if (!source && !directGridFitsWork(us.size() - 1, vs.size() - 1, strips.size(), work, maps.size()))
        return flat ? planarControlNetResidual(maps.front(), image, r, budget, work) : SurfaceMappingBoundResult{};
    bool hasInterior = false;
    double upper = 0.;
    for (std::size_t i = 1; i < us.size(); ++i) for (std::size_t j = 1; j < vs.size(); ++j) {
        const Rectangle cell{{us[i - 1], us[i]}, {vs[j - 1], vs[j]}};
        const int iu = containing(uk, 3, image.uPoleCount(), cell.u);
        const int iv = containing(vk, 3, image.vPoleCount(), cell.v);
        for (const auto &map : maps)
            upper = std::max(upper, directSourceNode(map, image, iu, iv, cell, budget, 0, work, hasInterior));
    }
    // Coverage is checked by the caller. A rejection witness above came
    // from the certified interior of an actual selected support.
    if (!hasInterior || !std::isfinite(upper)) return {};
    return {SurfaceMappingBoundStatus::Certified, upper};
}

// Exact axial pieces may split any rectangle side into consecutive fins.
std::optional<Rectangle> linearTrimRectangle(const Body &body, LoopId loop, bool counterClockwise, Work &work) {
    const auto fins = body.loopFins(loop);
    if (fins.size() < 4 || fins.size() - 4 > work.left) return {};
    work.visit(fins.size() - 4);
    Rectangle box{{infinity, -infinity}, {infinity, -infinity}};
    Vec2 firstStart, previousEnd;
    int firstDirection = -1, previousDirection = -1, corners = 0;
    const int rotation = counterClockwise ? 1 : 3;
    const auto connects = [&](const Vec2 &start, int direction) {
        if (previousEnd[0] != start[0] || previousEnd[1] != start[1]) return false;
        if (direction == previousDirection) return true;
        return ++corners <= 4 && direction == (previousDirection + rotation) % 4;
    };
    for (FinId id : fins) {
        const auto &fin = body.fin(id);
        const auto range = body.edge(fin.edge).range;
        if (fin.pcurveTolerance != 0. || !range.isFinite() || !(range.lo < range.hi)) return {};
        Vec2 first, last;
        int varying;
        if (const auto *line = dynamic_cast<const Line<2> *>(fin.pcurve.get())) {
            const auto &direction = line->direction();
            varying = direction[0] == 0. ? 1 : 0;
            if (std::abs(direction[varying]) != 1. || direction[1 - varying] != 0.) return {};
            const I a = surface_bounds::pointSum(line->origin()[varying], direction[varying] * range.lo);
            const I b = surface_bounds::pointSum(line->origin()[varying], direction[varying] * range.hi);
            const double fixed = line->origin()[1 - varying];
            if (!finite(a) || !finite(b) || a.lo != a.hi || b.lo != b.hi || a.lo == b.lo ||
                !std::isfinite(fixed)) return {};
            first[varying] = a.lo;
            last[varying] = b.lo;
            first[1 - varying] = last[1 - varying] = fixed;
        } else {
            const auto *spline = dynamic_cast<const BSplineCurve<2> *>(fin.pcurve.get());
            // A degree-one single span traverses its straight control
            // segment monotonically, so pole order also proves fin direction.
            if (!spline || spline->degree() != 1 || spline->poleCount() != 2) return {};
            first = spline->poles().front();
            last = spline->poles().back();
            varying = first[0] == last[0] ? 1 : 0;
            const Interval span{std::min(first[varying], last[varying]), std::max(first[varying], last[varying])};
            if (!isFinite(first) || !isFinite(last) || !(span.lo < span.hi) ||
                !exactIsoSide(*spline, range, 1 - varying, first[1 - varying], span)) return {};
        }
        const Vec2 start = fin.sense ? first : last;
        const Vec2 end = fin.sense ? last : first;
        // +U, +V, -U, -V are in positive cyclic order.
        const int direction = varying + (start[varying] < end[varying] ? 0 : 2);
        if (firstDirection < 0) {
            firstStart = start;
            firstDirection = direction;
        } else if (!connects(start, direction)) return {};
        previousEnd = end;
        previousDirection = direction;
        box.u = {std::min(box.u.lo, start[0]), std::max(box.u.hi, start[0])};
        box.v = {std::min(box.v.lo, start[1]), std::max(box.v.hi, start[1])};
    }
    if (!connects(firstStart, firstDirection) || corners != 4) return {};
    return box;
}

// Preserve representable equalities when a supporting line touches the
// source. The interval operations remain the fallback for inexact products.
I trimPointProduct(double a, double b) {
    double result;
    return exactProduct(a, b, result) ? I(result) : I(a) * I(b);
}


// Bound both halves of a rational Bézier by its endpoints and the first
// de Casteljau row. Later rows are convex combinations of the first row.
// Split at t=w0/(w0+w1): the resulting Euclidean control points are
// invariant under the projective change of weights wi -> c * lambda^i * wi.
I trimSideRange(const std::vector<Vec2> &poles, const double *weights, int axis) {
    const double start = poles.front()[axis], end = poles.back()[axis];
    I range{std::min(start, end), std::max(start, end)};
    if (poles.size() == 2) return range;
    const auto weight = [&](std::size_t i) { return weights ? weights[i] : 1.; };
    for (std::size_t i = 1; i < poles.size(); ++i) {
        const double a = poles[i - 1][axis], b = poles[i][axis];
        const I left = trimPointProduct(weight(i - 1), weight(1));
        const I right = trimPointProduct(weight(i), weight(0));
        double halfA, halfB;
        I blend;
        if (exact(left, right.lo) && exact(right, left.lo) && left.lo > 0. &&
            exactProduct(a, .5, halfA) && exactProduct(b, .5, halfB))
            blend = surface_bounds::pointSum(halfA, halfB);
        else
            blend = I(a) + surface_bounds::pointSum(b, -a) * (right / (left + right));
        range.lo = std::min(range.lo, std::max(std::min(a, b), blend.lo));
        range.hi = std::max(range.hi, std::min(std::max(a, b), blend.hi));
    }
    return range;
}

bool monotoneTrimPiece(const std::vector<Vec2> &poles) {
    // Ordered control coordinates and distinct extrema imply strict
    // monotonicity even with positive rational weights. The derivative
    // numerator is a positive sum of the ordered pairwise differences.
    for (int axis = 0; axis < 2; ++axis) {
        const double a = poles.front()[axis], b = poles.back()[axis];
        const auto less = [=](const Vec2 &x, const Vec2 &y) {
            return a < b ? x[axis] < y[axis] : x[axis] > y[axis];
        };
        if (a != b && std::is_sorted(poles.begin(), poles.end(), less)) return true;
    }
    return false;
}

// At a simple quadratic knot one de Boor blend gives the common end of
// both Bézier spans. Keep the homogeneous weight as well as the UV point.
bool quadraticTrimJunction(const BSplineCurve<2> &spline, int knot, Vec2 &pole, double &weight) {
    const auto &k = spline.knots();
    try {
        const double left = overlapMultiply(overlapAdd(k[knot + 1], -k[knot]), spline.weight(knot - 2));
        const double right = overlapMultiply(overlapAdd(k[knot], -k[knot - 1]), spline.weight(knot - 1));
        const double sum = overlapAdd(left, right);
        weight = overlapDivide(sum, overlapAdd(k[knot + 1], -k[knot - 1]));
        for (int axis = 0; axis < 2; ++axis) {
            const double a = spline.poles()[knot - 2][axis], b = spline.poles()[knot - 1][axis];
            pole[axis] = a == b ? a : overlapDivide(overlapAdd(overlapMultiply(left, a),
                                                               overlapMultiply(right, b)), sum);
        }
        return weight > 0. && std::isfinite(weight) && isFinite(pole);
    } catch (const OverlapArithmeticFailed &) {
        return false;
    }
}

struct TrimSide {
    // Control hull vertices, with the exact endpoints first and last.
    std::vector<Vec2> poles;
    bool multipleSpans = false;
};

// If (N'W-NW')/W is exactly affine, the sign of the coordinate derivative
// is the sign of that affine polynomial: validated native weights give W>0.
// This includes a quadratic coordinate after degree elevation and a Möbius
// change of parameter. Verify every coefficient on the actual native span.
std::optional<Interval> affineTrimDerivativeRange(const BSplineCurve<2> &spline, int span, int axis) {
    constexpr int degree = 3;
    const auto &knots = spline.knots();
    try {
        const auto basis = overlapBasis(knots, span, degree, {knots[span], knots[span + 1]});
        std::array<double, 4> n{}, w{};
        for (int i = 0; i <= degree; ++i) {
            const int pole = span - degree + i;
            const double weight = spline.weight(pole);
            const double coordinate = overlapMultiply(weight, spline.poles()[pole][axis]);
            for (int j = 0; j <= degree; ++j) {
                n[j] = overlapAdd(n[j], overlapMultiply(coordinate, basis[i][j]));
                w[j] = overlapAdd(w[j], overlapMultiply(weight, basis[i][j]));
            }
        }
        // In coefficient k=i+j-1 the antisymmetric factors are (i-j).
        std::array<double, 6> derivative{};
        for (int i = 0; i <= degree; ++i) for (int j = 0; j <= degree; ++j) {
            if (i == j) continue;
            const auto term = overlapMultiply(double(i - j), overlapMultiply(n[i], w[j]));
            derivative[i + j - 1] = overlapAdd(derivative[i + j - 1], term);
        }
        if (!(w[0] > 0.)) return {};
        const double a = overlapDivide(derivative[0], w[0]);
        const double b = overlapDivide(overlapAdd(derivative[1], -overlapMultiply(a, w[1])), w[0]);
        for (int k = 2; k <= 2 * degree - 1; ++k) {
            const auto constant = k <= degree ? overlapMultiply(a, w[k]) : 0.;
            const auto linear = k <= degree + 1 ? overlapMultiply(b, w[k - 1]) : 0.;
            if (derivative[k] != overlapAdd(constant, linear)) return {};
        }
        // Homogenized Horner evaluation leaves the common denominator
        // intact, including when the critical parameter is not binary64.
        const auto at = [&](double top, double bottom) {
            double numerator = n[degree], weight = w[degree], scale = 1.;
            for (int i = degree - 1; i >= 0; --i) {
                scale = overlapMultiply(scale, bottom);
                numerator = overlapAdd(overlapMultiply(numerator, top), overlapMultiply(n[i], scale));
                weight = overlapAdd(overlapMultiply(weight, top), overlapMultiply(w[i], scale));
            }
            if (!(weight > 0.)) throw OverlapArithmeticFailed{};
            return overlapDivide(numerator, weight);
        };
        const double start = overlapDivide(n[0], w[0]), end = at(1., 1.);
        Interval result{std::min(start, end), std::max(start, end)};
        const double top = b < 0. ? a : -a, bottom = std::abs(b);
        if (top > 0. && top < bottom) {
            const double value = at(top, bottom);
            result = {std::min(result.lo, value), std::max(result.hi, value)};
        }
        return result;
    } catch (const OverlapArithmeticFailed &) {
        return {};
    }
}

// Two terms recover the exact product even when the binary64 head
// rounds. As in exactProduct, keep enough exponent margin that the
// FMA residual is representable without underflow.
std::array<double, 2> trimProductExpansion(double a, double b) {
    if (a == 0. || b == 0.) return {0., 0.};
    const double head = a * b;
    if (!std::isfinite(head) || std::abs(head) <= 0x1p-900)
        throw OverlapArithmeticFailed{};
    return {head, std::fma(a, b, -head)};
}

// A cubic can attain its minimum on [0,1] only at an endpoint or at
// the stationary point with positive second derivative. Compare its
// value with zero without rounding the critical parameter or the minimum.
bool nonnegativeCubicTrimPolynomial(const std::array<double, 4> &p) {
    const auto [d, c, b, a] = p;
    if (d < 0. || overlapAdd(overlapAdd(d, c), overlapAdd(b, a)) < 0.) return false;
    if (a == 0.) {
        if (b <= 0. || c >= 0. || -c >= overlapMultiply(2., b)) return true;
        const double fourB = overlapMultiply(4., b);
        const I left = trimPointProduct(fourB, d), right = trimPointProduct(c, c);
        if (!finite(left) || !finite(right)) return false;
        if (left.lo >= right.hi) return true;
        if (left.hi < right.lo) return false;
        const auto [leftHead, leftTail] = trimProductExpansion(fourB, d);
        const auto [rightHead, rightTail] = trimProductExpansion(c, c);
        return exactNonnegativeSum({leftHead, leftTail, -rightHead, -rightTail});
    }
    const double b2 = overlapMultiply(b, b);
    const double ac = overlapMultiply(a, c);
    const double discriminant = overlapAdd(b2, -overlapMultiply(3., ac));
    if (discriminant <= 0.) return true;
    const auto compareRoot = [&](double value) {
        if (value <= 0.) return 1;
        const double square = overlapMultiply(value, value);
        return (discriminant > square) - (discriminant < square);
    };
    // t = (sqrt(discriminant)-b)/(3a), with P''(t)>0.
    const int lower = compareRoot(b), upper = compareRoot(overlapAdd(overlapMultiply(3., a), b));
    if (a > 0. ? lower <= 0 || upper >= 0 : lower >= 0 || upper <= 0) return true;
    // 27 a² P(t) = constant - 2 discriminant^(3/2).
    const double constant = overlapAdd(
        overlapMultiply(b, overlapAdd(overlapMultiply(2., b2), -overlapMultiply(9., ac))),
        overlapMultiply(overlapMultiply(27., overlapMultiply(a, a)), d));
    if (constant < 0.) return false;
    // Keep an exact zero when both products are representable. A
    // strictly positive minimum can also be proved by separated intervals.
    const double fourD = overlapMultiply(4., discriminant);
    const I squaredD = trimPointProduct(discriminant, discriminant);
    const I rhs = exact(squaredD, squaredD.lo) ? trimPointProduct(fourD, squaredD.lo) : I(fourD) * squaredD;
    const I lhs = trimPointProduct(constant, constant);
    if (!finite(lhs) || !finite(rhs)) return false;
    if (lhs.lo >= rhs.hi) return true;
    if (lhs.hi < rhs.lo) return false;
    // At and near double contact, rounding can overlap the intervals.
    // Recover the difference of the original products as an expansion.
    const auto [squareHead, squareTail] = trimProductExpansion(discriminant, discriminant);
    const auto [leftHead, leftTail] = trimProductExpansion(constant, constant);
    const auto [rightHead, rightTail] = trimProductExpansion(fourD, squareHead);
    const auto [tailHead, tailTail] = trimProductExpansion(fourD, squareTail);
    return exactNonnegativeSum({leftHead, leftTail, -rightHead, -rightTail, -tailHead, -tailTail});
}

// A Bernstein hull proves the sign for the whole interval. Subdivide
// only an inconclusive hull, within the caller's fixed local allowance.
bool nonnegativeTrimBernstein(const P &coefficients, unsigned &nodesLeft) {
    if (nodesLeft == 0) return false;
    --nodesLeft;
    const I bounds = hull(coefficients);
    if (!finite(bounds) || coefficients.front().lo < 0. || coefficients.back().lo < 0.)
        return false;
    if (bounds.lo >= 0.) return true;
    return nonnegativeTrimBernstein(bernsteinSide(coefficients, I(.5), false), nodesLeft)
        && nonnegativeTrimBernstein(bernsteinSide(coefficients, I(.5), true), nodesLeft);
}

constexpr int maxExactTrimSideDegree = maxExactSplineLimitDegree;

// Test the footprint limits as candidate UV bounds. The check is valid
// for any candidate: N-bound*W is tested on the entire native span and
// the denominator is positive.
void tightenSplineTrimRange(const BSplineCurve<2> &spline, int span, Interval active, int axis,
                            I footprint, I &range, Work &work) {
    const bool lower = range.lo < footprint.hi && footprint.hi <= range.hi;
    const bool upper = range.lo <= footprint.lo && footprint.lo < range.hi;
    const int degree = spline.degree();
    const std::size_t cost = std::size_t(degree + 1) * (degree + 1) * (degree + 1);
    if ((!lower && !upper) || work.left < 2 * cost) return;
    work.visit(cost);
    const auto &knots = spline.knots();
    std::optional<OverlapBasis> exactBasis;
    if (degree == 3) {
        try {
            exactBasis = overlapBasis(knots, span, degree, active);
        } catch (const OverlapArithmeticFailed &) {
            // A non-dyadic knot ratio can still be enclosed in Bernstein form.
        }
    }

    // One interval basis and at most sixteen hulls across both candidates.
    // The local cap keeps this fallback within the trim test's fixed work.
    std::optional<std::vector<P>> enclosedBasis;
    unsigned nodesLeft = 16;
    const auto proves = [&](double bound, double sign) {
        if (exactBasis) {
            try {
                std::array<double, 4> p{};
                for (int i = 0; i <= degree; ++i) {
                    const int pole = span - degree + i;
                    const double offset = overlapAdd(spline.poles()[pole][axis], -bound);
                    const double coefficient = overlapMultiply(spline.weight(pole), sign * offset);
                    for (int j = 0; j <= degree; ++j)
                        p[j] = overlapAdd(p[j], overlapMultiply(coefficient, (*exactBasis)[i][j]));
                }
                return nonnegativeCubicTrimPolynomial(p);
            } catch (const OverlapArithmeticFailed &) {
                // Outward arithmetic can still prove a separated trim.
            }
        }
        if (!enclosedBasis) {
            enclosedBasis = basis(knots, span, P{I(active.lo), I(active.hi)}, degree);
            for (auto &row : *enclosedBasis) row = elevated(std::move(row), degree);
        }
        P coefficients(degree + 1);
        for (int i = 0; i <= degree; ++i) {
            const int pole = span - degree + i;
            const I offset = surface_bounds::pointSum(spline.poles()[pole][axis], -bound);
            const I coefficient = I(spline.weight(pole)) * (I(sign) * offset);
            for (int j = 0; j <= degree; ++j)
                coefficients[j] = coefficients[j] + coefficient * (*enclosedBasis)[i][j];
        }
        if (nonnegativeTrimBernstein(coefficients, nodesLeft)) return true;

        // When the interval hull straddles zero, keep the exact homogeneous
        // controls. A constant positive scale clears odd knot denominators.
        const std::size_t exactCost = 2 * cost;
        const int first = span - degree;
        std::array<double, maxExactSplineLimitDegree + 1> weights;
        for (int i = 0; i <= degree; ++i) weights[i] = spline.weight(first + i);
        const auto exactSide = [&](Interval candidate) {
            if (work.left < exactCost) return false;
            work.visit(exactCost);
            return exactSplineOnLimitSide(spline.poles().data() + first, weights.data(), std::size_t(degree + 1),
                                         knots.data() + first + 1, candidate, std::size_t(axis), bound, sign > 0.);
        };
        if (exactSide(active)) return true;
        // A restriction can enlarge the exact remainders or remove a
        // useful endpoint zero. A proof on the native cell also covers it.
        const Interval native{knots[span], knots[span + 1]};
        return degree >= 7 && (active.lo != native.lo || active.hi != native.hi)
            && exactSide(native);
    };
    if (lower && proves(footprint.hi, 1.)) range.lo = footprint.hi;
    if (upper && proves(footprint.lo, -1.)) range.hi = footprint.lo;
}

// Continuity at knots and a common strict coordinate direction prove
// simplicity of the whole fin, including at nonrepresentable junctions.
// Keep exact ends for loop connectivity. For a partial fin, enclose the
// interior poles in outward boxes so separation needs no rounded poles.
bool appendNativeTrimSide(const BSplineCurve<2> &spline, Interval range, bool forward,
                          Rectangle &box, std::vector<TrimSide> &pieces, const std::array<I, 2> &footprint,
                          Work &work) {
    const auto domain = spline.domain();
    const auto &knots = spline.knots();
    const auto &poles = spline.poles();
    const int degree = spline.degree(), count = spline.poleCount();
    const bool partial = range.lo != domain.lo || range.hi != domain.hi;
    if (degree > (partial ? maxExactTrimSideDegree : maxPolynomialDegree)) return false;
    const int first = spline.findSpan(range.lo), last = spline.findSpanLeft(range.hi);
    Vec2 start = poles.front(), end = poles.back();
    if (partial) {
        const auto point = [&](int span, double t) {
            work.visit(std::size_t(degree + 1) * (degree + 1));
            const int firstPole = span - degree;
            std::array<double, maxExactTrimSideDegree + 1> weights;
            for (int i = 0; i <= degree; ++i) weights[i] = spline.weight(firstPole + i);
            return exactRationalSplinePoint(poles.data() + firstPole, weights.data(), std::size_t(degree + 1),
                                            knots.data() + firstPole + 1, t);
        };
        const auto a = point(first, range.lo), b = point(last, range.hi);
        if (!a || !b) return false;
        start = *a;
        end = *b;
    }
    const std::array<bool, 2> increasing{start[0] < end[0], start[1] < end[1]};
    std::array<bool, 2> monotone{start[0] != end[0], start[1] != end[1]};
    std::array<bool, 2> orderedNative{true, true};
    for (int i = 1; i < count; ++i) {
        work.visit();
        if (i > degree && knots[i] == knots[i - degree]) return false;
        for (int axis = 0; axis < 2; ++axis) {
            const double a = poles[i - 1][axis], b = poles[i][axis];
            orderedNative[axis] = orderedNative[axis] && (increasing[axis] ? a <= b : b <= a);
        }
    }
    std::array<I, 2> limits{I(infinity, -infinity), I(infinity, -infinity)};
    std::vector<Vec2> enclosure;
    if (partial) enclosure.push_back(start);
    for (int span = first; span <= last; ++span) {
        if (knots[span] == knots[span + 1]) continue;
        const Interval active{std::max(range.lo, knots[span]), std::min(range.hi, knots[span + 1])};
        work.visit(std::size_t(degree + 1) * (degree + 1) * (degree + 1));
        const auto b = basis(knots, span, P{I(active.lo), I(active.hi)}, degree);
        std::array<P, 2> numerators{P(degree + 1), P(degree + 1)};
        P weights(degree + 1);
        for (int i = 0; i <= degree; ++i) {
            const int pole = span - degree + i;
            const double w = spline.weight(pole);
            if (!(w > 0.) || !std::isfinite(w) || !isFinite(poles[pole])) return false;
            const auto weighted = elevated(scaled(b[i], I(w)), degree);
            for (int j = 0; j <= degree; ++j) {
                weights[j] = weights[j] + weighted[j];
                for (int axis = 0; axis < 2; ++axis)
                    numerators[axis][j] = numerators[axis][j] + weighted[j] * I(poles[pole][axis]);
            }
        }
        for (I weight : weights)
            if (!finite(weight) || !(weight.lo > 0.)) return false;
        std::array<std::array<I, 2>, maxExactTrimSideDegree + 1> localPoles;
        for (int axis = 0; axis < 2; ++axis) {
            const auto &n = numerators[axis];
            const auto coordinate = [&](int i) {
                if (partial && span == first && i == 0) return I(start[axis]);
                if (partial && span == last && i == degree) return I(end[axis]);
                return n[i] / weights[i];
            };
            I spanRange{infinity, -infinity};
            const auto include = [&](I p) {
                if (!finite(p)) return false;
                spanRange = {std::min(spanRange.lo, p.lo), std::max(spanRange.hi, p.hi)};
                return true;
            };
            I previous = coordinate(0);
            if (!include(previous)) return false;
            if (partial) localPoles[0][axis] = previous;
            for (int i = 1; i <= degree; ++i) {
                const I current = coordinate(i);
                if (!finite(current)) return false;
                if (partial) localPoles[i][axis] = current;
                monotone[axis] = monotone[axis] &&
                    (increasing[axis] ? previous.hi < current.lo : current.hi < previous.lo);
                previous = current;
                // For the midpoint split, every later de Casteljau row
                // lies within the range of the first row.
                if (!include((n[i - 1] + n[i]) / (weights[i - 1] + weights[i]))) return false;
            }
            if (!include(previous)) return false;
            if (!partial && degree == 3 && !orderedNative[axis] && work.left >= 2 * 64) {
                work.visit(64);
                if (const auto extrema = affineTrimDerivativeRange(spline, span, axis))
                    spanRange = {extrema->lo, extrema->hi};
            }
            if (degree >= 3 && degree <= maxExactSplineLimitDegree && !orderedNative[axis])
                tightenSplineTrimRange(spline, span, active, axis, footprint[axis], spanRange, work);
            auto &out = limits[axis];
            out = {std::min(out.lo, spanRange.lo), std::max(out.hi, spanRange.hi)};
        }
        if (!monotone[0] && !monotone[1]) return false;
        for (int i = 0; partial && i <= degree; ++i) {
            if ((span == first && i == 0) || (span == last && i == degree)) continue;
            const auto &[u, v] = localPoles[i];
            for (double x : {u.lo, u.hi})
                for (double y : {v.lo, v.hi})
                    enclosure.emplace_back(x, y);
        }
    }
    for (int axis = 0; axis < 2; ++axis) {
        if (monotone[axis])
            limits[axis] = {std::min(start[axis], end[axis]), std::max(start[axis], end[axis])};
    }
    box.u = {std::min(box.u.lo, limits[0].lo), std::max(box.u.hi, limits[0].hi)};
    box.v = {std::min(box.v.lo, limits[1].lo), std::max(box.v.hi, limits[1].hi)};
    if (partial) enclosure.push_back(end);
    else enclosure = poles;
    work.visit(enclosure.size());
    pieces.push_back({std::move(enclosure), true});
    if (!forward) std::reverse(pieces.back().poles.begin(), pieces.back().poles.end());
    return true;
}

// Extract the stored homogeneous polynomial on the restricted interval.
// Its exact restriction uses the same Cox–de Boor basis as native extraction
// and never treats rounded knot insertion as an equality.
using TrimHomogeneousCoefficients = std::array<std::array<double, maxExactTrimSideDegree + 1>, 3>;
TrimHomogeneousCoefficients trimHomogeneousCoefficients(const BSplineCurve<2> &spline, int span,
                                                        Interval range) {
    const int degree = spline.degree();
    const auto basis = overlapBasis(spline.knots(), span, degree, range);
    TrimHomogeneousCoefficients coefficients{};
    for (int i = 0; i <= degree; ++i) {
        const int pole = span - degree + i;
        const double w = spline.weight(pole);
        const auto &p = spline.poles()[pole];
        const std::array<double, 3> homogeneous{overlapMultiply(w, p[0]), overlapMultiply(w, p[1]), w};
        for (int axis = 0; axis < 3; ++axis)
            for (int j = 0; j <= degree; ++j)
                coefficients[axis][j] = overlapAdd(coefficients[axis][j],
                                                   overlapMultiply(homogeneous[axis], basis[i][j]));
    }
    return coefficients;
}

std::optional<BSplineCurve<2>> exactRestrictedTrimSpan(const BSplineCurve<2> &spline, int span,
                                                        Interval range, Work &work) {
    const int degree = spline.degree();
    if (degree > maxExactTrimSideDegree) return {};
    work.visit(2 * std::size_t(degree + 1) * (degree + 1) * (degree + 1));
    try {
        const auto native = trimHomogeneousCoefficients(spline, span, range);
        // Power coefficient j contributes C(i,j)/C(degree,j) to pole i.
        // Clear all small binomial denominators before summing so each
        // final homogeneous pole gets at most one exact division.
        constexpr std::array bernsteinScale{1., 1., 2., 3., 12., 10., 60., 105., 280., 252., 2520., 2310., 27720.};
        static_assert(bernsteinScale.size() == maxExactTrimSideDegree + 1);
        const double scale = bernsteinScale[degree];
        std::vector<Vec2> poles;
        std::vector<double> weights;
        for (int i = 0; i <= degree; ++i) {
            std::array<double, 3> homogeneous{};
            for (int j = 0; j <= i; ++j) {
                const double factor = surface_bounds::choose(i, j) * (scale / surface_bounds::choose(degree, j));
                for (int axis = 0; axis < 3; ++axis)
                    homogeneous[axis] = overlapAdd(homogeneous[axis], overlapMultiply(native[axis][j], factor));
            }
            if (!(homogeneous[2] > 0.)) return {};
            poles.emplace_back(overlapDivide(homogeneous[0], homogeneous[2]),
                               overlapDivide(homogeneous[1], homogeneous[2]));
            if (spline.isRational())
                weights.push_back(overlapDivide(homogeneous[2], scale));
        }
        std::vector<double> knots(degree + 1, range.lo);
        knots.insert(knots.end(), degree + 1, range.hi);
        return BSplineCurve<2>(degree, std::move(knots), std::move(poles), std::move(weights));
    } catch (const OverlapArithmeticFailed &) {
        // Keep the original trim when no exact local controls can be proved.
        return {};
    }
}

struct TrimInput {
    const Curve<2> *curve;
    Interval range;
    bool forward;
};

TrimInput exactTrimInput(const Body &body, FinId id) {
    const auto &fin = body.fin(id);
    return {fin.pcurveTolerance == 0. ? fin.pcurve.get() : nullptr, body.edge(fin.edge).range, fin.sense};
}

// A full-multiplicity internal knot exposes the adjacent Bézier control
// polygons in the native coefficients. For simple quadratic knots compute
// the missing end exactly. Preserve fin orientation across the entire chain.
bool appendTrimPieces(const TrimInput &trim, Rectangle &box, std::vector<TrimSide> &pieces,
                      const std::array<I, 2> &footprint, Work &work) {
    const auto range = trim.range;
    if (!trim.curve || !range.isFinite() || !(range.lo < range.hi)) return false;
    const auto *spline = dynamic_cast<const BSplineCurve<2> *>(trim.curve);
    const auto append = [&](std::vector<Vec2> poles, const double *weights,
                            const BSplineCurve<2> *proof = nullptr, int span = -1, Interval active = {}) {
        if (!monotoneTrimPiece(poles)) return false;
        auto u = trimSideRange(poles, weights, 0), v = trimSideRange(poles, weights, 1);
        if (proof && proof->degree() >= 3 && proof->degree() <= maxExactSplineLimitDegree) {
            tightenSplineTrimRange(*proof, span, active, 0, footprint[0], u, work);
            tightenSplineTrimRange(*proof, span, active, 1, footprint[1], v, work);
        }
        box.u = {std::min(box.u.lo, u.lo), std::max(box.u.hi, u.hi)};
        box.v = {std::min(box.v.lo, v.lo), std::max(box.v.hi, v.hi)};
        if (!trim.forward) std::reverse(poles.begin(), poles.end());
        pieces.push_back({std::move(poles)});
        return true;
    };
    if (const auto *line = dynamic_cast<const Line<2> *>(trim.curve)) {
        std::vector<Vec2> poles;
        for (double t : {range.lo, range.hi}) {
            Vec2 end;
            for (int axis = 0; axis < 2; ++axis) {
                double delta;
                if (!exactProduct(line->direction()[axis], t, delta)) return false;
                const I position = surface_bounds::pointSum(line->origin()[axis], delta);
                if (!finite(position) || position.lo != position.hi) return false;
                end[axis] = position.lo;
            }
            poles.push_back(end);
        }
        return append(std::move(poles), nullptr);
    }
    if (!spline || !spline->isClamped() || spline->degree() < 1) return false;
    const auto domain = spline->domain();
    if (range.lo < domain.lo || range.hi > domain.hi) return false;
    const auto &k = spline->knots();
    const int degree = spline->degree(), first = spline->findSpan(range.lo), last = spline->findSpanLeft(range.hi);
    const auto initialSize = pieces.size();
    const auto appendRestricted = [&] {
        for (int span = first; span <= last; ++span) {
            if (k[span] == k[span + 1]) continue;
            const Interval subspan{std::max(k[span], range.lo), std::min(k[span + 1], range.hi)};
            const auto restriction = exactRestrictedTrimSpan(*spline, span, subspan, work);
            if (!restriction) return false;
            const auto &weights = restriction->weights();
            if (!append(restriction->poles(), weights.empty() ? nullptr : weights.data(), spline, span, subspan))
                return false;
        }
        if (!trim.forward) std::reverse(pieces.begin() + initialSize, pieces.end());
        return pieces.size() > initialSize;
    };
    const Rectangle initialBox = box;
    const auto fallback = [&] {
        box = initialBox;
        pieces.resize(initialSize);
        if (range.lo != domain.lo || range.hi != domain.hi) {
            if (appendRestricted()) return true;
            box = initialBox;
            pieces.resize(initialSize);
        }
        return appendNativeTrimSide(*spline, range, trim.forward, box, pieces, footprint, work);
    };
    if (k[first] != range.lo || k[last + 1] != range.hi) return fallback();
    for (int span = first; span <= last; ++span) {
        if (k[span] == k[span + 1]) continue;
        const bool blendStart = k[span - degree + 1] != k[span];
        const bool blendEnd = k[span + degree] != k[span + 1];
        if (degree != 2 && (blendStart || blendEnd)) return fallback();
        work.visit(std::size_t(degree) + 1);
        const int pole = span - degree;
        const auto begin = spline->poles().begin() + pole;
        std::vector<Vec2> controls(begin, begin + degree + 1);
        const double *weights = spline->isRational() ? spline->weights().data() + pole : nullptr;
        std::array<double, 3> quadraticWeights;
        if (blendStart || blendEnd) {
            for (int i = 0; i <= 2; ++i) quadraticWeights[i] = spline->weight(pole + i);
            if ((blendStart && !quadraticTrimJunction(*spline, span, controls.front(), quadraticWeights.front())) ||
                (blendEnd && !quadraticTrimJunction(*spline, span + 1, controls.back(), quadraticWeights.back())))
                return fallback();
            weights = quadraticWeights.data();
        }
        if (!append(std::move(controls), weights, spline, span, {k[span], k[span + 1]})) return false;
    }
    if (!trim.forward) std::reverse(pieces.begin() + initialSize, pieces.end());
    return pieces.size() > initialSize;
}

I trimIntervalSum(I a, I b) {
    if (!finite(a) || !finite(b)) return surface_bounds::whole();
    return {surface_bounds::pointSum(a.lo, b.lo).lo, surface_bounds::pointSum(a.hi, b.hi).hi};
}

I trimScale(I a, double factor) {
    if (!finite(a) || !std::isfinite(factor)) return surface_bounds::whole();
    if (factor < 0.) std::swap(a.lo, a.hi);
    return {trimPointProduct(a.lo, factor).lo, trimPointProduct(a.hi, factor).hi};
}

std::array<I, 2> trimRelativePoint(const Vec2 &point, const Vec2 &origin) {
    return {surface_bounds::pointSum(point[0], -origin[0]),
            surface_bounds::pointSum(point[1], -origin[1])};
}

bool separatedTrimSides(const TrimSide &first, const TrimSide &second, bool adjacent, Work &work) {
    const auto &a = first.poles, &b = second.poles;
    const auto &origin = adjacent ? a.back() : a.front();
    const auto separatedAlong = [&](const Vec2 &axis) {
        if (!isFinite(axis) || (axis[0] == 0. && axis[1] == 0.)) return false;
        const auto project = [&](const Vec2 &pole) {
            const auto offset = trimRelativePoint(pole, origin);
            return trimIntervalSum(trimScale(offset[0], axis[0]), trimScale(offset[1], axis[1]));
        };
        const auto projection = [&](const std::vector<Vec2> &side, bool excludedFront) {
            work.visit(side.size());
            I range{infinity, -infinity}, unshared{infinity, -infinity};
            for (std::size_t i = 0; i < side.size(); ++i) {
                const I p = project(side[i]);
                if (!finite(p)) return std::pair{surface_bounds::whole(), surface_bounds::whole()};
                range = {std::min(range.lo, p.lo), std::max(range.hi, p.hi)};
                if (i != (excludedFront ? 0 : side.size() - 1))
                    unshared = {std::min(unshared.lo, p.lo), std::max(unshared.hi, p.hi)};
            }
            return std::pair{range, unshared};
        };
        const auto [x, unsharedA] = projection(a, false);
        const auto [y, unsharedB] = projection(b, true);
        if (!finite(x) || !finite(y)) return false;
        if (!adjacent) return x.hi < y.lo || y.hi < x.lo;
        // For Bézier pieces, the opposite endpoint has positive basis
        // throughout the open span. For a native spline some unshared
        // pole contributes at each interior parameter, but it need not
        // be the opposite endpoint.
        const I strictA = first.multipleSpans ? unsharedA : project(a.front());
        const I strictB = second.multipleSpans ? unsharedB : project(b.back());
        return (x.hi <= 0. && y.lo >= 0. && (strictA.hi < 0. || strictB.lo > 0.)) ||
               (y.hi <= 0. && x.lo >= 0. && (strictB.hi < 0. || strictA.lo > 0.));
    };
    const auto normal = [](const Vec2 &d) { return Vec2(-d[1], d[0]); };
    // Candidate projections may be rounded. Only outward bounds on
    // the resulting fixed axes decide whether the sides are separated.
    const Vec2 chordA = a.back() - a.front(), chordB = b.back() - b.front();
    return separatedAlong({1., 0.}) || separatedAlong({0., 1.}) ||
           separatedAlong(normal(chordA)) || separatedAlong(normal(chordB)) ||
           (adjacent && separatedAlong(chordA + chordB));
}

struct TrimHoleEnvelope {
    Rectangle box;
    std::vector<TrimSide> sides;
};

// Affine correspondence anchored at the directed join. Preserve the
// ratio of the two widths without rounding the slope.
struct TrimParameterMap {
    double joint, entry, widthA, widthB;

    bool matches(double a, double b) const {
        return overlapMultiply(overlapAdd(a, -joint), widthB)
            == overlapMultiply(overlapAdd(b, -entry), widthA);
    }
    double toFirst(double b) const {
        return overlapAdd(joint, overlapDivide(overlapMultiply(overlapAdd(b, -entry), widthA), widthB));
    }
    double toSecond(double a) const {
        return overlapAdd(entry, overlapDivide(overlapMultiply(overlapAdd(a, -joint), widthB), widthA));
    }
};

TrimParameterMap trimParameterMap(const BSplineCurve<2> &a, const BSplineCurve<2> &b,
                                  bool reversed, double joint, double entry) {
    const auto u = a.domain(), v = b.domain();
    return {joint, entry, overlapAdd(u.hi, -u.lo),
            reversed ? overlapAdd(v.lo, -v.hi) : overlapAdd(v.hi, -v.lo)};
}

// Verify an affine knot map anchored at the directed join. Cross products
// avoid rounding its slope, which can be a rational number such as 1/3.
std::optional<double> affineTrimEnd(const BSplineCurve<2> &a, const BSplineCurve<2> &b,
                                    bool reversed, double joint, double entry, double exit) {
    const auto &ka = a.knots(), &kb = b.knots();
    try {
        const auto map = trimParameterMap(a, b, reversed, joint, entry);
        for (std::size_t i = 0; i < ka.size(); ++i)
            if (!map.matches(ka[i], kb[reversed ? kb.size() - 1 - i : i])) return {};
        return map.toFirst(exit);
    } catch (const OverlapArithmeticFailed &) {
        return {};
    }
}

using TrimCellWeights = std::array<double, maxExactTrimSideDegree + 1>;
RationalSplineCell2 trimCell(const BSplineCurve<2> &s, int span, Interval range, TrimCellWeights &weights) {
    const int degree = s.degree(), first = span - degree;
    for (int i = 0; i <= degree; ++i) weights[i] = s.weight(first + i);
    return {s.poles().data() + first, weights.data(), std::size_t(degree + 1), s.knots().data() + first + 1, range};
}

// For a common cell compare the two Cartesian coordinates by cross
// multiplying their homogeneous polynomials. A decreasing range for B
// produces its coefficients in the direction of increasing A.
bool equalTrimCell(const BSplineCurve<2> &a, const BSplineCurve<2> &b, Interval rangeA, Interval directedB,
                   Work &work, std::size_t cost) {
    const int degreeA = a.degree(), degreeB = b.degree();
    const int spanA = a.findSpan(rangeA.lo), spanB = b.findSpan(std::min(directedB.lo, directedB.hi));
    try {
        const auto p = trimHomogeneousCoefficients(a, spanA, rangeA);
        const auto q = trimHomogeneousCoefficients(b, spanB, directedB);
        for (int axis = 0; axis < 2; ++axis) {
            for (int k = 0; k <= degreeA + degreeB; ++k) {
                std::array<double, 2 * (maxExactTrimSideDegree + 1)> terms;
                std::size_t count = 0;
                for (int i = std::max(0, k - degreeB); i <= std::min(k, degreeA); ++i) {
                    terms[count++] = overlapMultiply(p[axis][i], q[2][k - i]);
                    terms[count++] = -overlapMultiply(p[2][i], q[axis][k - i]);
                }
                if (!exactZeroSum(terms.data(), count)) return false;
            }
        }
        return true;
    } catch (const OverlapArithmeticFailed &) {
        // Clear the native denominators with the exact spline predicate
        // when power coefficients would require rounding.
    }
    if (work.left < 2 * cost) return false;
    work.visit(2 * cost);
    TrimCellWeights weightsA, weightsB;
    return exactRationalSplineCellTrace(trimCell(a, spanA, rangeA, weightsA),
                                       trimCell(b, spanB, directedB, weightsB));
}

// The extension replaces only the active range of B. Prove its equality
// on every cell of the union of the two knot partitions on that range.
std::optional<double> refinedTrimEnd(const BSplineCurve<2> &a, const BSplineCurve<2> &b, bool reversed,
                                     double joint, double entry, double exit, Work &work) {
    const int degreeA = a.degree(), degreeB = b.degree();
    if (degreeA > maxExactTrimSideDegree || degreeB > maxExactTrimSideDegree) return {};
    try {
        const auto map = trimParameterMap(a, b, reversed, joint, entry);
        const auto u = a.domain(), v = b.domain();
        if (!map.matches(u.lo, reversed ? v.hi : v.lo)) return {};
        const double end = map.toFirst(exit);
        const Interval rangeA{std::min(joint, end), std::max(joint, end)};
        const Interval rangeB{std::min(entry, exit), std::max(entry, exit)};
        if (!(rangeA.lo < rangeA.hi && u.contains(rangeA.lo) && u.contains(rangeA.hi)
            && v.contains(rangeB.lo) && v.contains(rangeB.hi))) return {};
        const auto scanCost = a.knots().size() + b.knots().size();
        if (scanCost > work.left) return {};
        work.visit(scanCost);
        auto cuts = a.breakpoints(rangeA);
        for (double t : b.breakpoints(rangeB)) cuts.push_back(map.toFirst(t));
        std::sort(cuts.begin(), cuts.end());
        cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
        const auto spanCost = [](std::size_t n) { return n * n * n; };
        const auto cost = spanCost(degreeA + 1) + spanCost(degreeB + 1)
                        + 4 * std::size_t(degreeA + 1) * (degreeB + 1);
        for (std::size_t i = 1; i < cuts.size(); ++i) {
            if (cost > work.left) return {};
            work.visit(cost);
            const Interval cell{cuts[i - 1], cuts[i]};
            if (!equalTrimCell(a, b, cell, {map.toSecond(cell.lo), map.toSecond(cell.hi)}, work, cost)) return {};
        }
        return end;
    } catch (const OverlapArithmeticFailed &) {
        return {};
    }
}

std::optional<double> sameTrimDefinitionEnd(const BSplineCurve<2> &a, const BSplineCurve<2> &b,
                                             bool reversed, double joint, double entry, double exit, Work &work) {
    if (a.degree() != b.degree() || a.poleCount() != b.poleCount()) return {};
    const auto &knots = a.knots();
    double end = exit;
    const auto count = a.poleCount();
    work.visit(knots.size() + std::size_t(count));
    if (reversed || knots != b.knots()) {
        const auto mapped = affineTrimEnd(a, b, reversed, joint, entry, exit);
        if (!mapped) return {};
        end = *mapped;
    } else if (joint != entry) return {};

    const double baseA = a.weight(0), baseB = b.weight(reversed ? count - 1 : 0);
    for (int i = 0; i < count; ++i) {
        const int j = reversed ? count - 1 - i : i;
        const auto &x = a.poles()[i], &y = b.poles()[j];
        if (x[0] != y[0] || x[1] != y[1]) return {};
        const double weightA = a.weight(i), weightB = b.weight(j);
        if (baseA == baseB && weightA == weightB) continue;
        double left, right;
        if (!exactProduct(weightA, baseB, left) || !exactProduct(weightB, baseA, right) || left != right)
            return {};
    }
    return end;
}

bool geometricTrimWeights(const BSplineCurve<2> &s) {
    return s.weights().empty() || exactGeometricWeights(s.weights().data(), s.weights().size());
}

// Geometric weights turn the native rational Bézier into the polynomial
// Bézier with the same Cartesian poles, evaluated at a Möbius parameter.
bool sameProjectiveTrimPolynomial(const BSplineCurve<2> &a, const BSplineCurve<2> &b, bool reversed) {
    const int degreeA = a.degree(), degreeB = b.degree();
    if (degreeA == degreeB) {
        for (int i = 0; i <= degreeA; ++i) {
            const auto &p = a.poles()[i], &q = b.poles()[reversed ? degreeB - i : i];
            if (p[0] != q[0] || p[1] != q[1]) return false;
        }
        return true;
    }
    // Multiply by the unit Bernstein polynomial of the other degree.
    // The resulting degree-elevated nets have a common binomial divisor.
    for (int axis = 0; axis < 2; ++axis) {
        for (int k = 0; k <= degreeA + degreeB; ++k) {
            std::array<double, 2 * (maxExactTrimSideDegree + 1)> terms;
            std::size_t count = 0;
            for (int i = std::max(0, k - degreeB); i <= std::min(k, degreeA); ++i) {
                const int j = k - i;
                const double factor = surface_bounds::choose(degreeA, i) * surface_bounds::choose(degreeB, j);
                terms[count++] = overlapMultiply(factor, a.poles()[i][axis]);
                terms[count++] = -overlapMultiply(factor, b.poles()[reversed ? degreeB - j : j][axis]);
            }
            if (!exactZeroSum(terms.data(), count)) return false;
        }
    }
    return true;
}

std::optional<double> projectiveTrimEnd(const BSplineCurve<2> &a, const BSplineCurve<2> &b, bool reversed,
                                        double joint, double entry, double exit, Work &work) {
    const int degreeA = a.degree(), degreeB = b.degree();
    if (std::fegetround() != FE_TONEAREST || degreeA > maxExactTrimSideDegree || degreeB > maxExactTrimSideDegree
        || a.poleCount() != degreeA + 1 || b.poleCount() != degreeB + 1 || !a.isClamped() || !b.isClamped())
        return {};
    const auto u = a.domain(), v = b.domain();
    if (!u.contains(joint) || !v.contains(entry) || !v.contains(exit)) return {};
    const auto cost = 4 * std::size_t(degreeA + 1) * (degreeB + 1);
    if (cost > work.left) return {};
    work.visit(cost);
    try {
        if (!geometricTrimWeights(a) || !geometricTrimWeights(b)) return {};
        // Store the canonical odds as a pair, without rounding the
        // Möbius ratio or requiring a Cartesian value at the join.
        const auto oddsB = [&](double t) {
            const double advance = reversed ? overlapAdd(v.hi, -t) : overlapAdd(t, -v.lo);
            const double remaining = reversed ? overlapAdd(t, -v.lo) : overlapAdd(v.hi, -t);
            return std::pair{overlapMultiply(advance, b.weight(reversed ? degreeB - 1 : 1)),
                             overlapMultiply(remaining, b.weight(reversed ? degreeB : 0))};
        };
        const auto [bAdvance, bRemaining] = oddsB(entry);
        const double aAdvance = overlapMultiply(overlapAdd(joint, -u.lo), a.weight(1));
        const double aRemaining = overlapMultiply(overlapAdd(u.hi, -joint), a.weight(0));
        if (overlapMultiply(aAdvance, bRemaining) != overlapMultiply(aRemaining, bAdvance)
            || !sameProjectiveTrimPolynomial(a, b, reversed)) return {};
        const auto [lastAdvance, lastRemaining] = oddsB(exit);
        if (lastAdvance == 0.) return u.lo;
        if (lastRemaining == 0.) return u.hi;
        const double numerator = overlapMultiply(lastAdvance, a.weight(0));
        const double denominator = overlapAdd(numerator, overlapMultiply(lastRemaining, a.weight(1)));
        const double displacement = overlapMultiply(overlapAdd(u.hi, -u.lo), numerator);
        return overlapAdd(u.lo, overlapDivide(displacement, denominator));
    } catch (const OverlapArithmeticFailed &) {
        return {};
    }
}

// Consecutive restrictions of one continuous curve share an exact value
// at the join even when its Cartesian coordinates cannot be stored.
bool extendDirectedTrimRestriction(TrimInput &first, const TrimInput &second,
                                    const BSplineCurve<2> &a, const BSplineCurve<2> &b, Work &work) {
    const double joint = first.forward ? first.range.hi : first.range.lo;
    const double entry = second.forward ? second.range.lo : second.range.hi;
    const double exit = second.forward ? second.range.hi : second.range.lo;
    const bool reversed = first.forward != second.forward;
    const auto &knots = a.knots();
    const auto [lower, upper] = std::equal_range(knots.begin(), knots.end(), joint);
    if (upper - lower > a.degree()) return false;
    double end = exit;
    if (&a == &b) {
        if (reversed || joint != entry) return false;
    } else {
        auto mapped = sameTrimDefinitionEnd(a, b, reversed, joint, entry, exit, work);
        if (!mapped) mapped = refinedTrimEnd(a, b, reversed, joint, entry, exit, work);
        if (!mapped) mapped = projectiveTrimEnd(a, b, reversed, joint, entry, exit, work);
        if (!mapped) return false;
        end = *mapped;
    }
    if (!std::isfinite(end) || (first.forward ? end <= joint : end >= joint)) return false;
    if (first.forward) first.range.hi = end;
    else first.range.lo = end;
    return true;
}

bool extendAdjacentTrimRestriction(TrimInput &first, const TrimInput &second, Work &work) {
    if (!first.range.isFinite() || !second.range.isFinite()
        || !(first.range.lo < first.range.hi && second.range.lo < second.range.hi)) return false;
    const auto *a = dynamic_cast<const BSplineCurve<2> *>(first.curve);
    const auto *b = dynamic_cast<const BSplineCurve<2> *>(second.curve);
    if (!a || !b) return false;
    // Prefer the less refined representation when it proves the same
    // restriction. This keeps usable native endpoint and square factors.
    if (b->degree() == a->degree() && b->poleCount() < a->poleCount()) {
        TrimInput reversedSecond{second.curve, second.range, !second.forward};
        const TrimInput reversedFirst{first.curve, first.range, !first.forward};
        if (extendDirectedTrimRestriction(reversedSecond, reversedFirst, *b, *a, work)) {
            first = {reversedSecond.curve, reversedSecond.range, second.forward};
            return true;
        }
    }
    return extendDirectedTrimRestriction(first, second, *a, *b, work);
}

const BSplineCurve<2> *straightTrimSpline(const TrimInput &trim) {
    const auto *s = dynamic_cast<const BSplineCurve<2> *>(trim.curve);
    if (!s || s->degree() > maxExactTrimSideDegree || !trim.range.isFinite() || !(trim.range.lo < trim.range.hi))
        return nullptr;
    const auto domain = s->domain();
    return domain.contains(trim.range.lo) && domain.contains(trim.range.hi) ? s : nullptr;
}

RationalSplineCell2 straightTrimEndpoint(const TrimInput &trim, const BSplineCurve<2> &s, bool end,
                                        TrimCellWeights &weights, Work &work) {
    const auto count = std::size_t(s.degree() + 1);
    work.visit(count * count * count);
    const bool high = end == trim.forward;
    const double t = high ? trim.range.hi : trim.range.lo;
    return trimCell(s, high ? s.findSpanLeft(t) : s.findSpan(t), {t, t}, weights);
}

std::optional<Vec2> straightTrimPoint(const TrimInput &trim, const BSplineCurve<2> &s, bool end, Work &work) {
    TrimCellWeights weights;
    const auto cell = straightTrimEndpoint(trim, s, end, weights, work);
    return exactRationalSplinePoint(cell.poles, cell.weights, cell.count, cell.knots, cell.directedRange.lo);
}

bool straightTrimFollowsChord(const TrimInput &trim, const Vec2 &start, const Vec2 &end, Work &work) {
    const auto *s = straightTrimSpline(trim);
    if (!s) return false;
    const int first = s->findSpan(trim.range.lo), last = s->findSpanLeft(trim.range.hi);
    const auto &knots = s->knots();
    const auto count = std::size_t(s->degree() + 1);
    for (int i = first; i <= last; ++i) {
        if (knots[i] == knots[i + 1]) continue;
        work.visit(2 * count * count * count);
        const double lo = std::max(trim.range.lo, knots[i]), hi = std::min(trim.range.hi, knots[i + 1]);
        TrimCellWeights weights;
        const auto cell = trimCell(*s, i, trim.forward ? Interval{lo, hi} : Interval{hi, lo}, weights);
        if (!exactRationalSplineStraightCell(cell, start, end)) return false;
    }
    return true;
}

// Replace a run of exactly connected, consistently directed straight
// traces with its chord in the hole proof. The actual fins are untouched.
bool appendStraightTrimChain(const std::vector<TrimInput> &trims, std::size_t &index,
                             Rectangle &box, std::vector<TrimSide> &sides, Work &work) {
    const auto *s = straightTrimSpline(trims[index]);
    if (!s) return false;
    const auto start = straightTrimPoint(trims[index], *s, false, work);
    if (!start) return false;
    const auto first = index;
    auto end = straightTrimPoint(trims[index], *s, true, work);
    while (!end) {
        if (index + 1 == trims.size()) return false;
        const auto *next = straightTrimSpline(trims[index + 1]);
        if (!next) return false;
        TrimCellWeights aWeights, bWeights;
        const auto a = straightTrimEndpoint(trims[index], *s, true, aWeights, work);
        ++index;
        const auto b = straightTrimEndpoint(trims[index], *next, false, bWeights, work);
        if (!exactRationalSplineEndpointsMatch(a, b)) return false;
        s = next;
        end = straightTrimPoint(trims[index], *s, true, work);
    }
    for (std::size_t i = first; i <= index; ++i)
        if (!straightTrimFollowsChord(trims[i], *start, *end, work)) return false;
    for (const Vec2 &point : {*start, *end}) {
        box.u = {std::min(box.u.lo, point[0]), std::max(box.u.hi, point[0])};
        box.v = {std::min(box.v.lo, point[1]), std::max(box.v.hi, point[1])};
    }
    sides.push_back({{*start, *end}});
    return true;
}

bool appendJoinedTrimPieces(const Body &body, const std::vector<FinId> &fins, Rectangle &box,
                            std::vector<TrimSide> &sides, const std::array<I, 2> &footprint, Work &work) {
    if (fins.size() > work.left) return false;
    std::vector<TrimInput> joined;
    joined.reserve(fins.size());
    for (FinId id : fins) {
        work.visit();
        const auto trim = exactTrimInput(body, id);
        if (joined.empty() || !extendAdjacentTrimRestriction(joined.back(), trim, work))
            joined.push_back(trim);
    }
    if (joined.size() > 1 && extendAdjacentTrimRestriction(joined.back(), joined.front(), work))
        joined.erase(joined.begin());
    const Rectangle initialBox = box;
    const auto initialSize = sides.size();
    if (joined.size() < fins.size()) {
        const bool appended = std::all_of(joined.begin(), joined.end(), [&](const TrimInput &trim) {
            work.visit();
            return appendTrimPieces(trim, box, sides, footprint, work);
        });
        if (appended) return true;
        box = initialBox;
        sides.resize(initialSize);
    }
    // A chain can cross the stored start of the loop. Start the scan at
    // an exact outer endpoint when the first spline starts inside a chain.
    const auto pivot = std::find_if(joined.begin(), joined.end(), [&](const TrimInput &trim) {
        const auto *s = straightTrimSpline(trim);
        return !s || bool(straightTrimPoint(trim, *s, false, work));
    });
    if (pivot == joined.end()) return false;
    std::rotate(joined.begin(), pivot, joined.end());
    for (std::size_t i = 0; i < joined.size(); ++i) {
        work.visit();
        const auto before = box;
        const auto size = sides.size();
        if (appendTrimPieces(joined[i], box, sides, footprint, work)) continue;
        box = before;
        sides.resize(size);
        if (!appendStraightTrimChain(joined, i, box, sides, work)) return false;
    }
    return true;
}

std::optional<TrimHoleEnvelope> trimHoleEnvelope(const Body &body, LoopId loop, bool counterClockwise,
                                                const std::array<I, 2> &footprint, Work &work) {
    if (const auto rectangle = linearTrimRectangle(body, loop, counterClockwise, work))
        return TrimHoleEnvelope{*rectangle, {}};
    const auto fins = body.loopFins(loop);
    if (fins.empty() || fins.size() > work.left) return {};
    std::vector<TrimSide> sides;
    sides.reserve(fins.size());
    const Rectangle emptyBox{{infinity, -infinity}, {infinity, -infinity}};
    Rectangle box = emptyBox;
    for (FinId fin : fins) {
        work.visit();
        if (appendTrimPieces(exactTrimInput(body, fin), box, sides, footprint, work)) continue;
        box = emptyBox;
        sides.clear();
        // Keep the existing piecewise proof whenever it succeeds.
        if (!appendJoinedTrimPieces(body, fins, box, sides, footprint, work)) return {};
        break;
    }
    if (sides.size() < 3) return {};
    I area;
    const auto &origin = sides.front().poles.front();
    for (std::size_t i = 0; i < sides.size(); ++i) {
        const auto &side = sides[i];
        const auto &next = sides[(i + 1) % sides.size()];
        const auto &end = side.poles.back(), &start = next.poles.front();
        if (end[0] != start[0] || end[1] != start[1] ||
            !separatedTrimSides(side, next, true, work))
            return {};
        const auto a = trimRelativePoint(side.poles.front(), origin), b = trimRelativePoint(end, origin);
        area = area + (a[0] * b[1] - a[1] * b[0]);
        for (std::size_t j = i + 2; j < sides.size(); ++j) {
            if (i == 0 && j == sides.size() - 1) continue;
            if (!separatedTrimSides(side, sides[j], false, work)) return {};
        }
    }
    // Each side can deform to its chord within its own control hull,
    // preserving its monotone coordinate and the proven separations.
    // Thus the simple curve has the same winding as the chord polygon.
    if (!finite(area) || (counterClockwise ? area.lo <= 0. : area.hi >= 0.)) return {};
    // The boundary lies in this closed convex box. By Jordan separation
    // its bounded interior lies in the open box.
    return TrimHoleEnvelope{box, std::move(sides)};
}

// A coefficient with a positive lower bound is strictly positive on every
// relative interior where its Bernstein basis is positive. On a knot-cell
// side, only the coefficient row at that side survives. Test those strata
// separately because an internal knot still belongs to the open trim box.
bool positiveInsideTrimBox(const Polynomial &p, Rectangle cell, Rectangle trim) {
    const I coefficients = hull(p);
    if (!finite(coefficients) || coefficients.lo < 0. || coefficients.hi <= 0.) return false;
    if (coefficients.lo > 0.) return true;
    const auto check = [&](int firstU, int lastU, int firstV, int lastV) {
        for (int i = firstU; i <= lastU; ++i)
            for (int j = firstV; j <= lastV; ++j)
                if (p.at(i, j).lo > 0.) return true;
        return false;
    };
    const auto strata = [](Interval cell, Interval trim, int degree) {
        return std::array{std::pair{cell.lo > trim.lo ? 0 : -1, 0},
                          std::pair{0, degree},
                          std::pair{cell.hi < trim.hi ? degree : -1, degree}};
    };
    for (const auto &[firstU, lastU] : strata(cell.u, trim.u, p.u))
        for (const auto &[firstV, lastV] : strata(cell.v, trim.v, p.v))
            if (firstU >= 0 && firstV >= 0 && !check(firstU, lastU, firstV, lastV)) return false;
    return true;
}

// A supporting strip contains the rational trim sides by their positive
// control hulls. Its convexity then includes the bounded Jordan interior.
struct TrimSupportStrip {
    Vec2 origin, normal;
    I range;
};

std::vector<TrimSupportStrip> trimSupportStrips(const TrimHoleEnvelope &hole, Work &work) {
    std::vector<TrimSupportStrip> strips;
    for (const auto &side : hole.sides) {
        const Vec2 chord = side.poles.back() - side.poles.front();
        const Vec2 normal(-chord[1], chord[0]);
        if (!isFinite(normal) || (normal[0] == 0. && normal[1] == 0.)) continue;
        I range{infinity, -infinity};
        for (const auto &other : hole.sides) {
            work.visit(other.poles.size());
            for (const auto &pole : other.poles) {
                const auto offset = trimRelativePoint(pole, side.poles.front());
                const I value = trimIntervalSum(trimScale(offset[0], normal[0]), trimScale(offset[1], normal[1]));
                range = {std::min(range.lo, value.lo), std::max(range.hi, value.hi)};
            }
        }
        if (finite(range)) strips.push_back({side.poles.front(), normal, range});
    }
    return strips;
}

bool outsideTrimStrips(Rectangle cell, const std::vector<TrimSupportStrip> &strips) {
    for (const auto &strip : strips) {
        const I u = I(cell.u.lo, cell.u.hi) - I(strip.origin[0]);
        const I v = I(cell.v.lo, cell.v.hi) - I(strip.origin[1]);
        const I projection = I(strip.normal[0]) * u + I(strip.normal[1]) * v;
        if (projection.lo > strip.range.hi || projection.hi < strip.range.lo) return true;
    }
    return false;
}

// Native span index range meeting the open trim interval, with an exclusive upper index.
std::array<int, 2> trimSpanRange(const std::vector<double> &knots, int degree, int count, Interval trim) {
    const auto begin = knots.begin() + degree, end = knots.begin() + count + 1;
    const auto first = std::upper_bound(begin, end, trim.lo);
    const auto last = std::lower_bound(first, end, trim.hi);
    return {int(first - knots.begin()) - 1, int(last - knots.begin())};
}

bool clampedTrimBezier(const std::vector<double> &knots, Interval domain, int degree) {
    const auto firstEnd = knots.begin() + degree + 1;
    return std::all_of(knots.begin(), firstEnd, [&](double value) { return value == domain.lo; }) &&
        std::all_of(firstEnd, knots.end(), [&](double value) { return value == domain.hi; });
}

I trimBlendRatio(double value, Interval domain) {
    if (value == domain.lo) return I(0.);
    if (value == domain.hi) return I(1.);
    const auto parameter = surface_bounds::pointSum(value, -domain.lo);
    const auto span = surface_bounds::pointSum(domain.hi, -domain.lo);
    const double t = parameter.lo / span.lo;
    double numerator;
    return parameter.lo == parameter.hi && span.lo == span.hi &&
        exactProduct(t, span.lo, numerator) && numerator == parameter.lo ? I(t) : parameter / span;
}

I trimMultiply(I a, I b) {
    if (a.lo == a.hi) return trimScale(b, a.lo);
    if (b.lo == b.hi) return trimScale(a, b.lo);
    return a * b;
}

I trimBlend(I a, I b, I ratio) {
    if (exact(ratio, 0.)) return a;
    if (exact(ratio, 1.) || (ratio.lo >= 0. && ratio.hi <= 1. && a.lo == b.lo && a.hi == b.hi)) return b;
    const I complement = trimIntervalSum(I(1.), {-ratio.hi, -ratio.lo});
    return trimIntervalSum(trimMultiply(a, complement), trimMultiply(b, ratio));
}

I evaluateTrimBezier(P coefficients, double value, Interval domain) {
    const I ratio = trimBlendRatio(value, domain);
    for (std::size_t width = coefficients.size(); width > 1; --width)
        for (std::size_t i = 1; i < width; ++i)
            coefficients[i - 1] = trimBlend(coefficients[i - 1], coefficients[i], ratio);
    return coefficients.front();
}

// Keep a positive denominator when a native knot ratio is not dyadic.
// At a tangency its final cancellation can be exact even if an
// intermediate Cartesian coefficient is not representable.
struct TrimFraction { I numerator, denominator{1.}; };

TrimFraction evaluateTrimSpline(std::vector<TrimFraction> coefficients, const std::vector<double> &knots,
                                int span, double value) {
    const int degree = int(coefficients.size()) - 1;
    for (int level = 1; level <= degree; ++level) {
        for (int j = degree; j >= level; --j) {
            const int i = span - degree + j;
            const Interval domain{knots[i], knots[i + degree + 1 - level]};
            const auto &a = coefficients[j - 1];
            auto &b = coefficients[j];
            if (value == domain.lo) { b = a; continue; }
            if (value == domain.hi) continue;
            const I ratio = trimBlendRatio(value, domain);
            const bool common = a.denominator.lo == a.denominator.hi &&
                exact(b.denominator, a.denominator.lo);
            if (common && ratio.lo == ratio.hi) {
                b.numerator = trimBlend(a.numerator, b.numerator, ratio);
                continue;
            }
            const I left = surface_bounds::pointSum(domain.hi, -value);
            const I right = surface_bounds::pointSum(value, -domain.lo);
            const I width = surface_bounds::pointSum(domain.hi, -domain.lo);
            const I l = trimMultiply(left, a.numerator), r = trimMultiply(right, b.numerator);
            TrimFraction next;
            if (common) {
                next = {trimIntervalSum(l, r), trimMultiply(width, b.denominator)};
            } else {
                next = {trimIntervalSum(trimMultiply(l, b.denominator), trimMultiply(r, a.denominator)),
                        trimMultiply(width, trimMultiply(a.denominator, b.denominator))};
            }
            // Large knot coordinates can overflow the common scale even
            // when the interpolated scalar itself stays finite.
            if (!finite(next.numerator) || !finite(next.denominator) || next.denominator.lo <= 0.) {
                const auto divided = [](const TrimFraction &f) {
                    return exact(f.denominator, 1.) ? f.numerator : f.numerator / f.denominator;
                };
                next = {trimBlend(divided(a), divided(b), ratio)};
            }
            b = next;
        }
    }
    return coefficients.back();
}

// F = W d.(S-c) is polynomial on each rational span. Along rays from
// the anchor, certify positive values or strict increase on every part
// inside the trim hull, including the segments crossing the open hole.
bool increasingTrimProjection(const BSplineSurface &s, const std::vector<Vec2> &poles,
                              int axisX, int axisY, const Vec2 &direction, const Vec2 &corner, const TrimHoleEnvelope &hole,
                              std::optional<std::vector<TrimSupportStrip>> &strips, std::size_t &nodesLeft, Work &work) {
    const int pu = s.uDegree(), pv = s.vDegree();
    const auto ud = s.uDomain(), vd = s.vDomain();
    const auto &ku = s.uKnots(), &kv = s.vKnots();
    if (!s.isRational() || poles.empty()) return false;
    Rectangle box{{infinity, -infinity}, {infinity, -infinity}};
    for (const auto &p : poles) {
        work.visit();
        box.u.lo = std::min(box.u.lo, p[0]); box.u.hi = std::max(box.u.hi, p[0]);
        box.v.lo = std::min(box.v.lo, p[1]); box.v.hi = std::max(box.v.hi, p[1]);
    }
    if (!(ud.lo <= box.u.lo && box.u.lo < box.u.hi && box.u.hi <= ud.hi &&
          vd.lo <= box.v.lo && box.v.lo < box.v.hi && box.v.hi <= vd.hi)) return false;
    const auto coefficient = [&](int i, int j) {
        const Vec3 p = s.pole(i, j);
        const auto delta = trimRelativePoint({p[axisX], p[axisY]}, corner);
        return trimScale(trimIntervalSum(trimScale(delta[0], direction[0]),
                                         trimScale(delta[1], direction[1])), s.weight(i, j));
    };
    const auto uSpans = trimSpanRange(ku, pu, s.uPoleCount(), box.u);
    const auto vSpans = trimSpanRange(kv, pv, s.vPoleCount(), box.v);
    const int firstU = uSpans[0], endU = uSpans[1];
    const int firstV = vSpans[0], endV = vSpans[1];
    const auto netSize = std::size_t(pu + 1) * std::size_t(pv + 1);
    if (std::size_t(endU - firstU) > work.left / netSize / std::size_t(endV - firstV)) return false;
    const auto cellBounds = [&](int iu, int iv, Rectangle cell) {
        const auto bu = basis(ku, iu, P{I(cell.u.lo), I(cell.u.hi)}, pu);
        const auto bv = basis(kv, iv, P{I(cell.v.lo), I(cell.v.hi)}, pv);
        const auto clipped = weightedSurface<1>(bu, bv, UVLayout::Direct,
            [&](int i, int j) { return std::array{coefficient(iu - pu + i, iv - pv + j)}; }).front();
        I du{infinity, -infinity}, dv{infinity, -infinity};
        const auto extend = [](I &gradient, I delta) {
            gradient = {std::min(gradient.lo, delta.lo), std::max(gradient.hi, delta.hi)};
        };
        for (int i = 0; i <= pu; ++i) for (int j = 0; j <= pv; ++j) {
            if (i) extend(du, clipped.at(i, j) - clipped.at(i - 1, j));
            if (j) extend(dv, clipped.at(i, j) - clipped.at(i, j - 1));
        }
        return std::array{hull(clipped), du * I(pu) / surface_bounds::pointSum(cell.u.hi, -cell.u.lo),
                          dv * I(pv) / surface_bounds::pointSum(cell.v.hi, -cell.v.lo)};
    };
    const auto nativeCells = [&](const auto &visit) {
        for (int iu = firstU; iu < endU; ++iu) {
            if (ku[iu] == ku[iu + 1]) continue;
            const Interval u{std::max(box.u.lo, ku[iu]), std::min(box.u.hi, ku[iu + 1])};
            for (int iv = firstV; iv < endV; ++iv) {
                if (kv[iv] == kv[iv + 1]) continue;
                const Interval v{std::max(box.v.lo, kv[iv]), std::min(box.v.hi, kv[iv + 1])};
                if (!visit(iu, iv, Rectangle{u, v})) return false;
            }
        }
        return true;
    };
    // knotsValid already guarantees continuity across every interior break.
    std::vector<std::array<I, 3>> nativeBounds;
    I gu{infinity, -infinity}, gv{infinity, -infinity};
    if (!nativeCells([&](int iu, int iv, Rectangle cell) {
        work.visit(netSize);
        const auto bounds = cellBounds(iu, iv, cell);
        if (nativeBounds.size() <= nodesLeft) nativeBounds.push_back(bounds);
        const I u = bounds[1], v = bounds[2];
        if (!finite(u) || !finite(v)) return false;
        gu.lo = std::min(gu.lo, u.lo); gu.hi = std::max(gu.hi, u.hi);
        gv.lo = std::min(gv.lo, v.lo); gv.hi = std::max(gv.hi, v.hi);
        return true;
    })) return false;
    if (!finite(gu) || !finite(gv)) return false;
    // The approximate gradient only proposes an anchor. The two sign
    // checks below verify that choice using outward bounds.
    const Vec2 midGradient(.5 * gu.lo + .5 * gu.hi, .5 * gv.lo + .5 * gv.hi);
    const auto score = [&](const Vec2 &p) { return dot(midGradient, p - poles.front()); };
    Vec2 anchor = poles.front();
    for (const auto &p : poles) {
        work.visit();
        if (score(p) < score(anchor)) anchor = p;
    }
    const auto anchorCell = [](const auto &knots, int first, int end, double value) {
        return int(std::upper_bound(knots.begin() + first, knots.begin() + end, value) - knots.begin()) - 1;
    };
    const int uSpan = anchorCell(ku, firstU, endU, anchor[0]);
    const int anchorSpan = anchorCell(kv, firstV, endV, anchor[1]);
    std::vector<TrimFraction> alongU(pu + 1);
    for (int local = 0; local <= pu; ++local) {
        const int i = uSpan - pu + local;
        work.visit();
        if (pv == 1) {
            const auto a = s.pole(i, anchorSpan - 1), b = s.pole(i, anchorSpan);
            const double w = s.weight(i, anchorSpan);
            if (a[axisX] == b[axisX] && a[axisY] == kv[anchorSpan] &&
                b[axisY] == kv[anchorSpan + 1] && w == s.weight(i, anchorSpan - 1)) {
                // This linear row reproduces V exactly, including at
                // parameters with a nonrepresentable local span ratio.
                const auto delta = trimRelativePoint({a[axisX], anchor[1]}, corner);
                alongU[local].numerator = trimScale(trimIntervalSum(trimScale(delta[0], direction[0]),
                                                      trimScale(delta[1], direction[1])), w);
                continue;
            }
        }
        std::vector<TrimFraction> row(pv + 1);
        for (int j = 0; j <= pv; ++j) row[j].numerator = coefficient(i, anchorSpan - pv + j);
        alongU[local] = evaluateTrimSpline(std::move(row), kv, anchorSpan, anchor[1]);
    }
    const auto atAnchor = evaluateTrimSpline(std::move(alongU), ku, uSpan, anchor[0]);
    if (!finite(atAnchor.numerator) || atAnchor.numerator.lo < 0. ||
        !finite(atAnchor.denominator) || atAnchor.denominator.lo <= 0.) return false;
    const auto increasing = [&](I u, I v) {
        for (const auto &p : poles) {
            work.visit();
            if (p[0] == anchor[0] && p[1] == anchor[1]) continue;
            const auto delta = trimRelativePoint(p, anchor);
            const I rise = u * delta[0] + v * delta[1];
            if (!finite(rise) || rise.lo <= 0.) return false;
        }
        return true;
    };
    if (increasing(gu, gv)) return true;
    // On a ray from the anchor each closed cell either lies strictly
    // above zero, or has a positive derivative along that ray. Continuity
    // then propagates strict positivity from one cell to the next.
    if (nativeBounds.size() > nodesLeft) return false;
    if (!strips) {
        if (hole.sides.size() > work.left / 2 / poles.size()) return false;
        strips = trimSupportStrips(hole, work);
    }
    // Keep half the remaining work for the other directions and existing
    // trim tests if this optional refinement cannot settle a leaf.
    const auto reserve = work.left / 2;
    std::size_t nextNative = 0;
    const auto certify = [&](auto &&self, int iu, int iv, Rectangle cell, int depth) -> bool {
        if (!nodesLeft || work.left < reserve + strips->size() + netSize + poles.size()) return false;
        --nodesLeft;
        work.visit(strips->size() + (depth ? netSize : 1));
        if (outsideTrimStrips(cell, *strips)) return true;
        const auto bounds = depth ? cellBounds(iu, iv, cell) : nativeBounds[nextNative];
        if ((finite(bounds[0]) && bounds[0].lo > 0.) || increasing(bounds[1], bounds[2])) return true;
        const auto halves = depth < maxDepth ? bisect(cell) : std::nullopt;
        return halves && self(self, iu, iv, halves->front(), depth + 1) &&
                         self(self, iu, iv, halves->back(), depth + 1);
    };
    return nativeCells([&](int iu, int iv, Rectangle cell) {
        const bool ok = certify(certify, iu, iv, cell, 0);
        ++nextNative;
        return ok;
    });
}

// A separably concave scalar projection reaches its minimum on the convex
// hull of the trim poles at a pole. A positive pole can participate with
// nonzero weight in a convex representation of any interior point, so
// the open hole is excluded even if its boundary touches the source.
bool concaveTrimProjection(const BSplineSurface &s, const std::vector<Vec2> &poles,
                           int axisX, int axisY, const Vec2 &direction, double sourceUpper, Work &work) {
    const int pu = s.uDegree(), pv = s.vDegree();
    const auto ud = s.uDomain(), vd = s.vDomain();
    if (poles.empty() || !std::isfinite(sourceUpper) || s.isRational() ||
        s.uPoleCount() != pu + 1 || s.vPoleCount() != pv + 1 ||
        !clampedTrimBezier(s.uKnots(), ud, pu) || !clampedTrimBezier(s.vKnots(), vd, pv)) return false;
    work.visit(std::size_t((pu + 1) * (pv + 1)));
    Polynomial projected(pu, pv);
    for (int i = 0; i <= pu; ++i) for (int j = 0; j <= pv; ++j) {
        const auto p = s.pole(i, j);
        projected.at(i, j) = trimIntervalSum(trimPointProduct(p[axisX], direction[0]),
                                            trimPointProduct(p[axisY], direction[1]));
    }
    const auto difference = [](I a, I b) {
        return trimIntervalSum(a, {-b.hi, -b.lo});
    };
    const auto du = [&](int i, int j) { return difference(projected.at(i, j), projected.at(i - 1, j)); };
    const auto dv = [&](int i, int j) { return difference(projected.at(i, j), projected.at(i, j - 1)); };
    for (int i = 0; i <= pu; ++i) for (int j = 0; j <= pv; ++j) {
        if ((i > 1 && difference(du(i, j), du(i - 1, j)).hi > 0.) ||
            (j > 1 && difference(dv(i, j), dv(i, j - 1)).hi > 0.) ||
            (i > 0 && j > 0 && !exact(difference(du(i, j), du(i, j - 1)), 0.))) return false;
    }
    // Mixed derivative is identically zero. Evaluate as a sum of two
    // univariate Bernstein polynomials so common terms cancel exactly.
    P u(pu + 1), v(pv + 1);
    for (int i = 0; i <= pu; ++i) u[i] = difference(projected.at(i, 0), I(sourceUpper));
    for (int j = 0; j <= pv; ++j) v[j] = difference(projected.at(0, j), projected.at(0, 0));
    bool positive = false;
    for (const auto &pole : poles) {
        work.visit();
        // The second derivative of a quadratic is constant. For higher
        // degrees the Bernstein concavity bound holds only on its interval.
        if ((pu > 2 && !ud.contains(pole[0])) || (pv > 2 && !vd.contains(pole[1]))) return false;
        const I gap = trimIntervalSum(evaluateTrimBezier(u, pole[0], ud), evaluateTrimBezier(v, pole[1], vd));
        if (!finite(gap) || gap.lo < 0.) return false;
        positive = positive || gap.lo > 0.;
    }
    return positive;
}

constexpr std::array<std::array<int, 2>, 4> trimPhysicalDiagonals{{{0, 2}, {0, 3}, {1, 2}, {1, 3}}};

bool trimCellHasSeparatingSide(const PolynomialTuple<4> &sides, Rectangle cell, Rectangle trim, bool diagonal) {
    const auto positive = [&](const Polynomial &side) { return positiveInsideTrimBox(side, cell, trim); };
    if (std::any_of(sides.begin(), sides.end(), positive)) return true;
    return diagonal && std::any_of(trimPhysicalDiagonals.begin(), trimPhysicalDiagonals.end(),
        [&](const auto &pair) { return positive(sum(sides[pair[0]], sides[pair[1]])); });
}

template<class MakeSides>
bool excludeTrimCell(Rectangle cell, Rectangle trim, const std::vector<TrimSupportStrip> &strips,
                     const MakeSides &makeSides, int depth, std::size_t &nodesLeft, Work &work) {
    if (!nodesLeft) return false;
    --nodesLeft;
    work.visit(strips.size() + 1);
    if (outsideTrimStrips(cell, strips)) return true;
    const auto sides = makeSides(cell);
    if (trimCellHasSeparatingSide(sides, cell, trim, true)) return true;
    for (const auto &strip : strips) {
        const auto &n = strip.normal;
        if (n[0] == 0. || n[1] == 0.) continue;
        for (double sign : {-1., 1.}) {
            const auto &x = sides[sign * n[0] > 0. ? 1 : 0];
            const auto &y = sides[sign * n[1] > 0. ? 3 : 2];
            const auto gap = sum(scaled(x, I(std::abs(n[0]))), scaled(y, I(std::abs(n[1]))));
            if (positiveInsideTrimBox(gap, cell, trim)) return true;
        }
    }
    const auto halves = depth < maxDepth ? bisect(cell) : std::nullopt;
    return halves && excludeTrimCell(halves->front(), trim, strips, makeSides, depth + 1, nodesLeft, work) &&
                     excludeTrimCell(halves->back(), trim, strips, makeSides, depth + 1, nodesLeft, work);
}

bool trimInteriorMissesFootprint(const BSplineSurface &s, const TrimHoleEnvelope &hole, const std::array<I, 2> &source,
                                 int axisX, int axisY, bool exactX, bool exactY, Work &work) {
    if (!finite(source[0]) || !finite(source[1])) return false;
    const Rectangle trim = hole.box;
    // The strictly open interior of the hole lies in the open trim box.
    // Reuse a global coordinate identity before visiting any carrier cell.
    const auto outside = [](Interval param, I footprint) {
        return param.hi <= footprint.lo || footprint.hi <= param.lo;
    };
    if ((exactX && outside(trim.u, source[0])) || (exactY && outside(trim.v, source[1]))) return true;

    const auto &ku = s.uKnots(), &kv = s.vKnots();
    const int pu = s.uDegree(), pv = s.vDegree();
    std::optional<std::vector<TrimSupportStrip>> strips;
    std::size_t nodesLeft = maxCells;
    bool triedHull = false;
    const auto [firstU, endU] = trimSpanRange(ku, pu, s.uPoleCount(), trim.u);
    const auto [firstV, endV] = trimSpanRange(kv, pv, s.vPoleCount(), trim.v);
    const auto excludes = [](Interval projected, Interval trim, I footprint) {
        return projected.hi < footprint.lo || footprint.hi < projected.lo ||
            (projected.hi == footprint.lo && projected.hi == trim.hi) ||
            (footprint.hi == projected.lo && projected.lo == trim.lo);
    };
    for (int i = firstU; i < endU; ++i) {
        work.visit();
        if (ku[i] == ku[i + 1]) continue;
        const Interval u{std::max(ku[i], trim.u.lo), std::min(ku[i + 1], trim.u.hi)};
        const auto bu = basis(ku, i, P{I(u.lo), I(u.hi)}, pu);
        for (int j = firstV; j < endV; ++j) {
            work.visit();
            if (kv[j] == kv[j + 1]) continue;
            const Interval v{std::max(kv[j], trim.v.lo), std::min(kv[j + 1], trim.v.hi)};
            const auto identity = [&](bool alongU, int axis) {
                const auto &knots = alongU ? ku : kv;
                const int along = alongU ? i : j, across = alongU ? j : i;
                const int degree = alongU ? pu : pv, transverse = alongU ? pv : pu;
                for (int row = across - transverse; row <= across; ++row) {
                    const auto weight = [&](int k) { return alongU ? s.weight(k, row) : s.weight(row, k); };
                    for (int k = along - degree; k <= along; ++k) {
                        const auto pole = alongU ? s.pole(k, row) : s.pole(row, k);
                        if (weight(k) != weight(along) || !grevilleCoordinate(pole[axis], knots, k, degree))
                            return false;
                    }
                }
                return true;
            };
            // Greville identity with weights constant along the tested axis
            // also proves exact contact at a trim endpoint inside a span.
            if ((excludes(u, trim.u, source[0]) && identity(true, axisX)) ||
                (excludes(v, trim.v, source[1]) && identity(false, axisY))) continue;

            // The native weights are finite and strictly positive by
            // validation. Subtract each separating coordinate before
            // forming the homogeneous polynomial to retain exact zeros.
            const auto axisSides = [&](const auto &localU, const auto &localV) {
                return weightedSurface<4>(localU, localV, UVLayout::Direct, [&](int a, int b) {
                    const auto p = s.pole(i - pu + a, j - pv + b);
                    const I w(s.weight(i - pu + a, j - pv + b));
                    return std::array{w * surface_bounds::pointSum(source[0].lo, -p[axisX]),
                                      w * surface_bounds::pointSum(p[axisX], -source[0].hi),
                                      w * surface_bounds::pointSum(source[1].lo, -p[axisY]),
                                      w * surface_bounds::pointSum(p[axisY], -source[1].hi)};
                });
            };
            const auto bv = basis(kv, j, P{I(v.lo), I(v.hi)}, pv);
            const Rectangle cell{u, v};
            const auto sides = axisSides(bu, bv);
            if (trimCellHasSeparatingSide(sides, cell, trim, !hole.sides.empty())) continue;
            if (hole.sides.empty()) return false;
            if (!triedHull) {
                triedHull = true;
                std::vector<Vec2> poles;
                for (const auto &side : hole.sides) {
                    work.visit(side.poles.size());
                    poles.insert(poles.end(), side.poles.begin(), side.poles.end());
                }
                // The optional refinement shares this hole's subdivision budget.
                const auto projectionBudget = nodesLeft / 2;
                auto projectionNodesLeft = projectionBudget;
                for (double x : {-1., 1.}) for (double y : {-1., 1.}) {
                    const Vec2 corner(x > 0. ? source[0].hi : source[0].lo, y > 0. ? source[1].hi : source[1].lo);
                    if (s.isRational()) {
                        if (increasingTrimProjection(s, poles, axisX, axisY, {x, y}, corner, hole, strips, projectionNodesLeft, work))
                            return true;
                    } else if (concaveTrimProjection(s, poles, axisX, axisY, {x, y},
                               surface_bounds::pointSum(x * corner[0], y * corner[1]).hi, work)) return true;
                }
                nodesLeft -= projectionBudget - projectionNodesLeft;
            }

            // A chart can have extrema of an oblique projection in the
            // interior. Bound the surface on every retained closed cell.
            if (!strips) strips = trimSupportStrips(hole, work);
            const auto localSides = [&](Rectangle box) {
                return axisSides(basis(ku, i, P{I(box.u.lo), I(box.u.hi)}, pu),
                                 basis(kv, j, P{I(box.v.lo), I(box.v.hi)}, pv));
            };
            if (!excludeTrimCell(cell, trim, *strips, localSides, 0, nodesLeft, work)) return false;
        }
    }
    return true;
}

bool trimmedContactMatchesCarrier(const Body &body, FaceId id, const BSplineSurface &s,
    const std::array<I, 2> &source, int axisX, int axisY, bool exactX, bool exactY, Work &work) {
    const auto &face = body.face(id);
    if (face.loops.empty()) return false;
    const auto ud = s.uDomain(), vd = s.vDomain();
    const auto outer = linearTrimRectangle(body, face.loops.front(), face.sense, work);
    if (!outer || outer->u.lo != ud.lo || outer->u.hi != ud.hi ||
        outer->v.lo != vd.lo || outer->v.hi != vd.hi) return false;
    for (std::size_t i = 1; i < face.loops.size(); ++i) {
        work.visit();
        const auto hole = trimHoleEnvelope(body, face.loops[i], !face.sense, source, work);
        if (!hole || !(ud.lo < hole->box.u.lo && hole->box.u.hi < ud.hi &&
                       vd.lo < hole->box.v.lo && hole->box.v.hi < vd.hi) ||
            !trimInteriorMissesFootprint(s, *hole, source, axisX, axisY, exactX, exactY, work)) return false;
    }
    return true;
}

SurfaceMappingBoundResult nonlinearProjectedResidual(const Body &source, FaceId face,
    const std::vector<SurfaceTargetFace> &targets, const BSplineSurface &image, Rectangle sourceBox,
    const std::array<Affine, 2> &world, const Affine &height, const SourceGraph *sourceGraph,
    int axisX, int axisY, int axisZ, double direction, double budget) {
    // Rectangular trims project to strips. An overlap must either have
    // an exact common contact or be excluded by ordering the boundary.
    const auto &[a, b] = world;
    const I determinant = a.du * b.dv - a.dv * b.du;
    if (!strictSign(determinant) || !fullRectangle(source, face, sourceBox.u, sourceBox.v)) return {};
    // The selected face sense may reverse the signed height used with
    // the natural target normals.
    const I sign(direction);
    const Affine originalHeight{sign * height.origin, sign * height.du, sign * height.dv};
    std::vector<ProjectedStrip> strips;
    Work work;
    std::optional<std::array<I, 2>> sourceProjection;
    const auto projectedSourceBounds = [&]() -> const std::array<I, 2> & {
        if (!sourceProjection) {
            const auto envelope = [&](const Affine &coordinate) {
                const auto corners = [&](double u, double v) {
                    return trimIntervalSum(coordinate.origin,
                        trimIntervalSum(trimScale(coordinate.du, u), trimScale(coordinate.dv, v)));
                };
                return hull({corners(sourceBox.u.lo, sourceBox.v.lo), corners(sourceBox.u.lo, sourceBox.v.hi),
                             corners(sourceBox.u.hi, sourceBox.v.lo), corners(sourceBox.u.hi, sourceBox.v.hi)});
            };
            sourceProjection = std::array{envelope(world[0]), envelope(world[1])};
            if (sourceGraph && (!exact(sourceGraph->zUV[0], 0.) || !exact(sourceGraph->zUV[1], 0.))) {
                const I relief = hull(graphZOn(*sourceGraph,
                    P{I(sourceBox.u.lo), I(sourceBox.u.hi)}, P{I(sourceBox.v.lo), I(sourceBox.v.hi)}));
                for (std::size_t axis = 0; axis < world.size(); ++axis)
                    if (!exact(sourceGraph->zUV[axis], 0.))
                        (*sourceProjection)[axis] = (*sourceProjection)[axis] + sourceGraph->zUV[axis] * relief;
            }
        }
        return *sourceProjection;
    };
    bool nonlinear = false;
    for (const auto &target : targets) {
        const auto &patch = target.body->face(target.face);
        const auto *s = dynamic_cast<const BSplineSurface *>(patch.surface.get());
        if (!s || s->basis() || s->isUPeriodic() || s->isVPeriodic() ||
            (patch.sense ? 1. : -1.) != direction) return {};
        const int maxNativeDegree = s->isRational() ? 3 : 2;
        if (s->uDegree() < 1 || s->uDegree() > maxNativeDegree ||
            s->vDegree() < 1 || s->vDegree() > maxNativeDegree) return {};
        validate(*s, SplineRole::Support);
        const auto ud = s->uDomain(), vd = s->vDomain();
        bool coupled = false, exactX = false, exactY = true, orderedYControls = true, weightVariesV = false;
        double minX = infinity, maxX = -infinity;
        const auto expandX = [&](double x) { minX = std::min(minX, x); maxX = std::max(maxX, x); };
        const auto checkCoordinate = [&](bool alongU, int axis) {
            const auto &knots = alongU ? s->uKnots() : s->vKnots();
            const auto domain = alongU ? ud : vd;
            const int degree = alongU ? s->uDegree() : s->vDegree();
            const int count = alongU ? s->uPoleCount() : s->vPoleCount();
            const int transverseCount = alongU ? s->vPoleCount() : s->uPoleCount();
            if (!std::all_of(knots.begin(), knots.begin() + degree + 1, [&](double k) { return k == domain.lo; }) ||
                !std::all_of(knots.end() - degree - 1, knots.end(), [&](double k) { return k == domain.hi; }))
                return false;
            const auto coordinate = [&](int i, int j) { return (alongU ? s->pole(i, j) : s->pole(j, i))[axis]; };
            for (int i = 0; i < count; ++i) {
                const double value = coordinate(i, 0);
                if (alongU) expandX(value);
                const bool affine = grevilleCoordinate(value, knots, i, degree);
                nonlinear = nonlinear || !affine;
                if (!alongU) exactY = exactY && affine;
                if (i > 0) {
                    const I slope = I(degree) * (I(value) - I(coordinate(i - 1, 0)))
                        / (I(knots[i + degree]) - I(knots[i]));
                    if (!finite(slope) || slope.lo < .5 || slope.hi > 2.) return false;
                }
                for (int j = 1; j < transverseCount; ++j) {
                    cancellationPoint();
                    const double crossPole = coordinate(i, j);
                    if (!alongU) {
                        if (crossPole != value) return false;
                    } else {
                        expandX(crossPole);
                        const double transverse = coordinate(0, j), origin = coordinate(0, 0);
                        if (!exactZeroSum({crossPole, -value, -transverse, origin})) return false;
                        coupled = coupled || transverse != origin;
                    }
                }
            }
            return true;
        };
        Rectangle footprint;
        if (s->isRational()) {
            const auto projection = regularRationalProjection(*s, axisX, axisY, axisZ);
            if (!projection) return {};
            exactX = projection->exactX;
            exactY = projection->exactY;
            orderedYControls = projection->orderedYControls;
            weightVariesV = projection->weightVariesV;
            nonlinear = true;
            footprint = projection->footprint;
        } else {
            if (!checkCoordinate(true, axisX) || !checkCoordinate(false, axisY)) return {};
            // With Xu,Yv >= 1/2 and |Xv| <= 1 the gradient bounds imply
            // |dz/dx| < 2e5 and |dz/dy| < 6e5.
            for (int j = 1; j < s->vPoleCount(); ++j) {
                const auto &knots = s->vKnots();
                const I rate = I(s->vDegree()) * (I(s->pole(0, j)[axisX]) - I(s->pole(0, j - 1)[axisX]))
                    / (I(knots[j + s->vDegree()]) - I(knots[j]));
                if (!finite(rate) || magnitude(rate) > 1.) return {};
            }
            if (!regularGraphContact(*s, axisZ)) return {};
            const auto lo = s->pole(0, 0);
            const auto hi = s->pole(s->uPoleCount() - 1, s->vPoleCount() - 1);
            footprint = {{minX, maxX}, {lo[axisY], hi[axisY]}};
        }
        if (!fullRectangle(*target.body, target.face, ud, vd)) {
            // On the entire projected source the trimmed face and full
            // chart then have the same contacts, including at strip joins.
            if (!trimmedContactMatchesCarrier(*target.body, target.face, *s, projectedSourceBounds(),
                                              axisX, axisY, exactX, exactY, work)) return {};
        }
        for (const auto &other : strips) {
            if (!overlapsInterior(footprint, other.footprint) ||
                compatibleProjectedOverlap(*s, *other.surface, axisX, axisY, axisZ))
                continue;
            const bool comparable = (!s->isRational() && !other.surface->isRational()) || (exactY && other.exactY);
            if (!comparable || (!orderedProjectedStrips(*s, *other.surface, axisX, axisY) &&
                                !orderedProjectedStrips(*other.surface, *s, axisX, axisY)))
                return {};
        }
        strips.push_back({s, footprint, coupled, exactX, exactY, orderedYControls, weightVariesV,
                          constantGraphHeight(*s, axisZ).has_value()});
        nonlinear = nonlinear || coupled;
    }
    if (!nonlinear) return {};
    validate(image, SplineRole::BicubicImage);
    auto orientedHeight = originalHeight;
    auto projectedWorld = world;
    std::optional<SourceProjectionAdjustment> adjustment;
    if (sourceGraph) {
        const auto directResidual = [&] {
            return directSourceResidual(sourceGraph, image, strips, sourceBox, world, originalHeight,
                                       {axisX, axisY}, budget, work);
        };
        if (sourceGraph->surface->uDegree() > 3 || sourceGraph->surface->vDegree() > 3) return directResidual();
        if (!exact(sourceGraph->zUV[0], 0.) || !exact(sourceGraph->zUV[1], 0.)) {
            adjustment = sourceProjectionAdjustment(*sourceGraph, projectedWorld, sourceBox);
            if (!adjustment) {
                const auto baseline = sourceReliefBaseline(*sourceGraph, sourceBox);
                for (std::size_t i = 0; i < world.size(); ++i)
                    projectedWorld[i] = addReliefBaseline(world[i], sourceGraph->zUV[i], baseline);
                orientedHeight = addReliefBaseline(orientedHeight, sourceGraph->zHeight, baseline);
                adjustment = sourceProjectionAdjustment(*sourceGraph, projectedWorld, sourceBox, baseline);
                if (!adjustment) return directResidual();
            }
        }
    } else {
        // A common height or a covered join of physical graphs can be
        // assessed on the image grid, even with rational charts. An
        // inconclusive optional pass keeps the existing strip traversal.
        Work directWork;
        try {
            const auto proof = directSourceResidual(nullptr, image, strips, sourceBox, world, originalHeight,
                                                   {axisX, axisY}, budget, directWork);
            if (proof.status == SurfaceMappingBoundStatus::Certified) return proof;
        } catch (const ProofFailed &) {
            // An exhausted optional join must still allow the strip proof.
        }
    }
    double upper = 0.;
    bool hasInterior = false;
    const auto &[sourceX, sourceY] = projectedSourceBounds();
    for (const auto &strip : strips) {
        const auto *s = strip.surface;
        const auto &ku = s->uKnots(), &kv = s->vKnots();
        int firstV = s->vDegree(), endV = s->vPoleCount();
        if (strip.exactY) {
            const auto domain = s->vDomain();
            if (sourceY.hi < domain.lo || sourceY.lo > domain.hi) continue;
            // Y=V: skip spans disjoint from the outward source range, keeping
            // both one-sided polynomials when a limit is exactly on a knot.
            const auto first = kv.begin() + firstV;
            const auto last = kv.begin() + endV + 1;
            firstV = std::max(firstV, int(std::lower_bound(first, last, sourceY.lo) - kv.begin()) - 1);
            endV = std::min(endV, int(std::upper_bound(first, last, sourceY.hi) - kv.begin()));
        } else if (strip.orderedYControls && finite(sourceY)) {
            // Positive weights preserve the hull of the active controls.
            // Shared, ordered Y controls bound the closed span j by
            // columns j - degree through j, regardless of the weights.
            const auto firstColumn = [&](double limit, bool skipEqual) {
                int lo = 0, hi = s->vPoleCount();
                while (lo < hi) {
                    cancellationPoint();
                    const int mid = lo + (hi - lo) / 2;
                    const double y = s->pole(0, mid)[axisY];
                    if (y < limit || (skipEqual && y == limit)) lo = mid + 1;
                    else hi = mid;
                }
                return lo;
            };
            firstV = std::max(firstV, firstColumn(sourceY.lo, false));
            endV = std::min(endV, firstColumn(sourceY.hi, true) + s->vDegree());
        }
        if (firstV >= endV) continue;
        for (int i = s->uDegree(); i < s->uPoleCount(); ++i) {
            cancellationPoint();
            if (ku[i] == ku[i + 1]) continue;
            Interval targetU{ku[i], ku[i + 1]};
            if (strip.exactX) {
                // On an exact X=U chart, sample the clipped contact.
                targetU = {std::max(targetU.lo, sourceX.lo), std::min(targetU.hi, sourceX.hi)};
                if (targetU.lo > targetU.hi) continue;
            }
            for (int j = firstV; j < endV; ++j) {
                if (kv[j] == kv[j + 1]) continue;
                work.visit();
                Interval targetV{kv[j], kv[j + 1]};
                if (strip.exactY) {
                    // Y=V is exact on this strip. Clip before subdivision
                    // to avoid spending the budget on extrapolated image cells.
                    targetV = {std::max(targetV.lo, sourceY.lo), std::min(targetV.hi, sourceY.hi)};
                    if (targetV.lo > targetV.hi) continue;
                }
                upper = std::max(upper, nonlinearProjectedNode(strip, image, i, j,
                    {targetU, targetV}, sourceBox, projectedWorld, orientedHeight, sourceGraph,
                    adjustment ? &*adjustment : nullptr, axisX, axisY, budget, 0, work, hasInterior));
            }
        }
    }
    // Only enclose residuals where a contact exists. Coverage of the entire
    // source material is checked separately by the mapping caller.
    if (!hasInterior || !std::isfinite(upper)) return {};
    return {SurfaceMappingBoundStatus::Certified, upper};
}
}

SurfaceMappingBoundResult projectedMappingResidualBound(
    const Body &sourceBody, FaceId sourceFace, const std::vector<SurfaceTargetFace> &targets,
    const SurfaceWrapOptions &options, const Frame3 &targetChart,
    const Surface &image, Interval u, Interval v, double budget) {
    if (!u.isFinite() || !v.isFinite() || !(u.lo < u.hi) || !(v.lo < v.hi) ||
        !(budget > 0.) || !std::isfinite(budget))
        return {SurfaceMappingBoundStatus::Failed, infinity};
    bool establishedDomain = false;
    try {
        const auto &source = *sourceBody.face(sourceFace).surface;
        const auto *plane = dynamic_cast<const Plane *>(&source);
        const auto *fitted = dynamic_cast<const BSplineSurface *>(&image);
        if (!fitted || options.rigid || targets.size() < 2) return {};
        const bool fullSource = fullRectangle(sourceBody, sourceFace, u, v);
        const BSplineSurface *sourceGraph = nullptr;
        if (!plane) {
            // World X/Y are the exact source parameters; the source height
            // contributes to both UV and offset under inclined projection.
            if (!fullSource) return {};
            sourceGraph = mappingSourceSpline(source, u, v, 5, SourceGraphFamily::PolynomialBezier);
            if (!sourceGraph) return {};
        }
        const int axisX = cartesianAxis(targetChart.xDir()), axisY = cartesianAxis(targetChart.yDir());
        const int axisZ = cartesianAxis(targetChart.zDir());
        if (axisX < 0 || axisY < 0 || axisZ < 0 || axisX == axisY || axisX == axisZ || axisY == axisZ ||
            norm(cross(targetChart.xDir(), targetChart.yDir()) - targetChart.zDir()) != 0.) return {};
        auto chartOptions = options;
        chartOptions.anchor = {};
        const Plane projectedSource(Frame3{});
        const auto chartMapping = mapping(plane ? *plane : projectedSource, chartOptions, 1., 1.);
        std::array<Affine, 2> world = chartMapping.uv;
        for (std::size_t i = 0; i < world.size(); ++i) {
            const int axis = i == 0 ? axisX : axisY;
            const I sign(i == 0 ? targetChart.xDir()[axis] : targetChart.yDir()[axis]);
            auto &coordinate = world[i];
            coordinate = {I(targetChart.origin()[axis]) + sign * coordinate.origin,
                sign * coordinate.du, sign * coordinate.dv};
        }
        const auto &sourceFrame = options.sourcePlane;
        const I c(std::cos(options.angle)), s(std::sin(options.angle));
        const I gx(sourceFrame.xDir().z()), gy(sourceFrame.yDir().z());
        const std::array<I, 2> sourceHeightProjection{
            I(targetChart.xDir()[axisX]) * (c * gx - s * gy),
            I(targetChart.yDir()[axisY]) * (s * gx + c * gy)};
        std::vector<GraphPatch> graphs;
        for (const auto &target : targets) {
            cancellationPoint();
            const auto &face = target.body->face(target.face);
            const auto *spline = dynamic_cast<const BSplineSurface *>(face.surface.get());
            if (!spline || spline->basis() || spline->isUPeriodic() ||
                spline->isVPeriodic() || spline->uDegree() > 3 || spline->vDegree() > 3) return {};
            auto carrier = targetSurface(*spline);
            const auto affineGraph = [&](int x, int y) {
                if (!spline->isRational()) return graphCoordinates(*spline, x, y);
                return affineRationalCoordinate(*spline, true, x) && affineRationalCoordinate(*spline, false, y);
            };
            const bool direct = affineGraph(axisX, axisY);
            if (!direct && !affineGraph(axisY, axisX)) {
                const double direction = targetChart.xDir()[axisX] * targetChart.yDir()[axisY];
                std::optional<SourceGraph> graph;
                if (sourceGraph)
                    graph = SourceGraph{sourceGraph, I(direction) * I(sourceFrame.zDir().z()), sourceHeightProjection};
                try {
                    return nonlinearProjectedResidual(sourceBody, sourceFace, targets, *fitted, {u, v}, world,
                        chartMapping.height, graph ? &*graph : nullptr, axisX, axisY, axisZ, direction, budget);
                } catch (const ProofFailed &) {
                    return {};
                }
            }
            const Interval ud = spline->uDomain(), vd = spline->vDomain();
            const double sign = face.sense ? 1. : -1.;
            const auto &h = chartMapping.height;
            // Graphs with the opposite oriented normal never become contacts.
            if (sign != targetChart.xDir()[axisX] * targetChart.yDir()[axisY] * (direct ? 1. : -1.))
                continue;
            const std::array<Affine, 2> uv = direct ? world : std::array<Affine, 2>{world[1], world[0]};
            Mapping projected{uv, {I(sign) * h.origin, I(sign) * h.du, I(sign) * h.dv}, projectedLayout(uv)};
            if (sourceGraph) {
                auto zUV = sourceHeightProjection;
                if (!direct) std::swap(zUV[0], zUV[1]);
                projected.sourceGraph = SourceGraph{sourceGraph, I(sign) * I(sourceFrame.zDir().z()), zUV};
                if (hasNonlinearProjection(projected)) projected.layout = UVLayout::Oblique;
            }
            const GraphPatch patch{std::move(carrier), projected, direct ? ud : vd, direct ? vd : ud,
                fullRectangle(*target.body, target.face, ud, vd),
                regularGraphContact(*spline, axisZ)};
            for (const auto &other : graphs)
                if (overlapsInterior({patch.u, patch.v}, {other.u, other.v}) &&
                    !compatibleProjectedOverlap(*spline, other.carrier.base, axisX, axisY, axisZ)) return {};
            graphs.push_back(patch);
        }
        if (graphs.empty()) return {};
        // Every clipped target cell is tested against this same emitted surface.
        validate(*fitted, SplineRole::BicubicImage);
        double upper = 0.;
        bool hadProof = false;
        bool complete = true;
        Work work;
        if (plane && fullSource) {
            const auto proof = affinePlanarControlNet(graphs, *fitted, {u, v}, world, chartMapping.height,
                {axisX, axisY}, I(targetChart.zDir()[axisZ]), budget, work);
            if (proof.status == SurfaceMappingBoundStatus::Certified) return proof;
        }
        for (const auto &patch : graphs) {
            cancellationPoint();
            Rectangle clipped{u, v};
            establishedDomain = false;
            const bool oblique = patch.map.layout == UVLayout::Oblique;
            const bool activeDomain = fullSource && patch.fullDomain && patch.contactIsRegular;
            const auto ud = patch.carrier.base.uDomain(), vd = patch.carrier.base.vDomain();
            const bool nonlinearProjection = hasNonlinearProjection(patch.map);
            if (nonlinearProjection) {
                if (!clipGraphCell(patch.map, {{ud, vd}, activeDomain}, clipped)) continue;
            } else if (oblique) {
                if (!clipObliqueCell(patch.map.uv, {{ud, vd}, activeDomain}, clipped)) continue;
            } else if (!clipProjectedAxis(patch.map.uv[0], ud, clipped) ||
                       !clipProjectedAxis(patch.map.uv[1], vd, clipped)) continue;
            const auto &us = patch.carrier.base.uKnots(), &vs = patch.carrier.base.vKnots();
            std::vector<TargetCell> uc, vc;
            const auto projectedRange = [&](int axis) {
                return nonlinearProjection ? hull(graphUVOn(patch.map, axis, clipped)) :
                    range(patch.map.uv[axis], clipped.u, clipped.v);
            };
            appendCells(us, patch.carrier.base.uDegree(), patch.carrier.base.uPoleCount(),
                patch.carrier.base.uDomain(), projectedRange(0), I(0), uc);
            appendCells(vs, patch.carrier.base.vDegree(), patch.carrier.base.vPoleCount(),
                patch.carrier.base.vDomain(), projectedRange(1), I(0), vc);
            if (uc.empty() || vc.empty() || uc.size() > maxCells / vc.size()) return {};
            auto carrier = patch.carrier;
            for (const auto &cu : uc) for (const auto &cv : vc) {
                establishedDomain = false;
                work.visit();
                const Interval uspan{us[cu.span], us[cu.span + 1]}, vspan{vs[cv.span], vs[cv.span + 1]};
                Rectangle cell = clipped;
                const ProjectedCell obliqueCell{{uspan, vspan}, activeDomain};
                if (nonlinearProjection) {
                    if (!clipGraphCell(patch.map, obliqueCell, cell)) continue;
                } else if (oblique) {
                    if (!clipObliqueCell(patch.map.uv, obliqueCell, cell)) continue;
                } else {
                    if (!clipProjectedAxis(patch.map.uv[0], uspan, cell) ||
                        !clipProjectedAxis(patch.map.uv[1], vspan, cell)) continue;
                    // A knot can expose an unused one-sided normal. An
                    // enclosure spanning only that side cannot reject.
                    establishedDomain = activeDomain && interiorAtMidpoint(patch.map, cell, uspan, vspan);
                }
                encloseDegenerateInterval(cell.u, u);
                encloseDegenerateInterval(cell.v, v);
                if (!(cell.u.lo < cell.u.hi) || !(cell.v.lo < cell.v.hi)) return {};
                carrier.graphSpans = std::array<int, 2>{cu.span, cv.span};
                const auto &h = patch.map.height;
                const bool scaled = !constant(h) && !strictSign(range(h, cell.u, cell.v));
                const bool requireWitness = oblique || patch.carrier.rational || sourceGraph;
                try {
                    const auto proof = proveImageRectangle(carrier, *fitted, patch.map,
                        cell.u, cell.v, budget, scaled, work, requireWitness ? &obliqueCell : nullptr);
                    upper = std::max(upper, proof.upperBound);
                    hadProof = true;
                } catch (const ProofFailed &) {
                    if (!requireWitness) throw;
                    // A loose enclosure of one oblique cell cannot hide a
                    // strict interior counterexample on a subsequent patch.
                    if (!work.left) return {};
                    complete = false;
                }
            }
        }
        if (complete && hadProof) return {SurfaceMappingBoundStatus::Certified, upper};
        return {};
    } catch (const Unsupported &) { return {}; }
      catch (const ProjectedResidualExceeded &) { return {SurfaceMappingBoundStatus::Failed, infinity}; }
      catch (const ProofFailed &) {
        return establishedDomain ? SurfaceMappingBoundResult{SurfaceMappingBoundStatus::Failed, infinity}
                                 : SurfaceMappingBoundResult{};
    }
}
}

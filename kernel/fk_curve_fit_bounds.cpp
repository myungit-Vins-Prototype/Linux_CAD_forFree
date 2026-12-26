#include "fk_curve_fit_bounds.h"
#include "fk_precision.h"
#include "fk_affine_surface_fit.h"
#include "fk_cancel.h"
#include "fk_bspline_surface.h"
#include "fk_bspline_basis.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
namespace ForgeCad::Kernel::detail {
namespace {
constexpr double inf = std::numeric_limits<double>::infinity();
struct I {
    double lo = 0, hi = 0;
    I() = default;
    I(double v) : lo(v), hi(v) {}
    I(double a, double b) : lo(a), hi(b) {}
};
bool finite(I x) {
    return std::isfinite(x.lo) && std::isfinite(x.hi) && x.lo <= x.hi;
}
I check(double a, double b) {
    return std::isfinite(a) && std::isfinite(b) && a <= b ? I(a, b) : I(-inf, inf);
}
double dn(double x) {
    return std::nextafter(x, -inf);
}
double up(double x) {
    return std::nextafter(x, inf);
}
I operator+(I a, I b) {
    return finite(a) && finite(b) ? check(dn(a.lo + b.lo), up(a.hi + b.hi)) : I(-inf, inf);
}
I operator-(I a, I b) {
    return finite(a) && finite(b) ? check(dn(a.lo - b.hi), up(a.hi - b.lo)) : I(-inf, inf);
}
I operator*(I a, I b) {
    if (!finite(a) || !finite(b))
        return {-inf, inf};
    double v[] = {a.lo * b.lo, a.lo * b.hi, a.hi * b.lo, a.hi * b.hi};
    for (double x : v)
        if (!std::isfinite(x))
            return {-inf, inf};
    return check(dn(*std::min_element(v, v + 4)), up(*std::max_element(v, v + 4)));
}
I operator/(I a, I b) {
    if (!finite(b) || !(b.lo > 0))
        return {-inf, inf};
    return a * check(dn(1 / b.hi), up(1 / b.lo));
}
using V = std::array<I, 3>;
V vec(const Vec3 &p) {
    return {I(p.x()), I(p.y()), I(p.z())};
}
V add(V a, V b) {
    return {a[0] + b[0], a[1] + b[1], a[2] + b[2]};
}
V mul(V a, I b) {
    return {a[0] * b, a[1] * b, a[2] * b};
}
using P = std::vector<I>;
using VP = std::array<P, 3>;
I choose(int n, int k) {
    I r(1);
    for (int i = 1; i <= std::min(k, n - k); ++i)
        r = r * I(n - i + 1) / I(i);
    return r;
}
P product(const P &a, const P &b) {
    cancellationPoint();
    if (a.size() * b.size() > 1000000)
        throw std::domain_error("fit certificato: budget prodotti Bernstein esaurito");
    const int m = int(a.size()) - 1, n = int(b.size()) - 1;
    P c(a.size() + b.size() - 1);
    std::vector<I> ca(a.size()), cb(b.size()), cc(c.size());
    for (int i = 0; i <= m; ++i)
        ca[i] = choose(m, i);
    for (int i = 0; i <= n; ++i)
        cb[i] = choose(n, i);
    for (int i = 0; i <= m + n; ++i)
        cc[i] = choose(m + n, i);
    for (int i = 0; i <= m; ++i) {
        cancellationPoint();
        for (int j = 0; j <= n; ++j)
            c[i + j] = c[i + j] + a[i] * b[j] * (ca[i] * cb[j] / cc[i + j]);
    }
    return c;
}
P elevated(P a, int degree) {
    while (int(a.size()) <= degree) {
        cancellationPoint();
        int n = int(a.size());
        P b(n + 1);
        b.front() = a.front();
        b.back() = a.back();
        for (int i = 1; i < n; ++i) {
            I t = I(i) / I(n);
            b[i] = a[i - 1] * t + a[i] * (I(1) - t);
        }
        a = std::move(b);
    }
    return a;
}
P sum(P a, P b, bool minus = false) {
    int degree = std::max(a.size(), b.size()) - 1;
    a = elevated(std::move(a), degree);
    b = elevated(std::move(b), degree);
    for (std::size_t i = 0; i < a.size(); ++i)
        a[i] = minus ? a[i] - b[i] : a[i] + b[i];
    return a;
}
P scaled(P a, I s) {
    for (I &v : a)
        v = v * s;
    return a;
}
P derivative(const P &a) {
    P b(a.size() - 1);
    for (std::size_t i = 0; i < b.size(); ++i)
        b[i] = (a[i + 1] - a[i]) * I(double(b.size()));
    return b;
}
VP cross(const VP &a, const VP &b) {
    return {sum(product(a[1], b[2]), product(a[2], b[1]), true), sum(product(a[2], b[0]), product(a[0], b[2]), true),
            sum(product(a[0], b[1]), product(a[1], b[0]), true)};
}
P dot(const VP &a, const VP &b) {
    return sum(sum(product(a[0], b[0]), product(a[1], b[1])), product(a[2], b[2]));
}
std::pair<P, P> split(P a, I t) {
    P left(a.size()), right(a.size());
    left[0] = a.front();
    right.back() = a.back();
    for (std::size_t r = 1; r < a.size(); ++r) {
        for (std::size_t j = 0; j < a.size() - r; ++j)
            a[j] = a[j] * (I(1) - t) + a[j + 1] * t;
        left[r] = a[0];
        right[a.size() - 1 - r] = a[a.size() - 1 - r];
    }
    return {left, right};
}
P restrictP(P a, I lo, I hi) {
    if (lo.lo == 0 && lo.hi == 0 && hi.lo == 1 && hi.hi == 1)
        return a;
    if (hi.lo != 1 || hi.hi != 1)
        a = split(std::move(a), hi).first;
    if (lo.lo != 0 || lo.hi != 0)
        a = split(std::move(a), lo / hi).second;
    return a;
}
I range(const P &a) {
    double lo = inf, hi = -inf;
    for (I x : a) {
        if (!finite(x))
            return {-inf, inf};
        lo = std::min(lo, x.lo);
        hi = std::max(hi, x.hi);
    }
    return {lo, hi};
}
double normUpper(const V &a) {
    I r(0);
    for (I x : a) {
        if (!finite(x))
            return inf;
        double q = std::max(std::fabs(x.lo), std::fabs(x.hi));
        r = r + I(q) * I(q);
    }
    return up(std::sqrt(r.hi));
}
double normUpper(const VP &a) {
    return normUpper(V{range(a[0]), range(a[1]), range(a[2])});
}
double normLower(const VP &a) {
    I r(0);
    for (const P &p : a) {
        I x = range(p);
        if (!finite(x))
            return 0;
        double q = x.lo > 0 ? x.lo : x.hi < 0 ? -x.hi : 0;
        r = r + I(q) * I(q);
    }
    return std::max(0., dn(std::sqrt(std::max(0., r.lo))));
}
struct Span {
    Interval domain;
    VP h, a;
    P w;
    bool constantWeight = false;
};
struct Source {
    std::vector<Span> spans;
    double d;
    Interval range;
};

// Polar-form de Boor extraction, using the original knots and homogeneous
// IEEE poles. Unlike cached Bezier conversion, all arithmetic is enclosed.
Span extract(const BSplineCurve<3> &c, int k, const std::vector<Transform3> &transforms, bool equal, double maxWeight) {
    const int p = c.degree();
    Span out;
    out.domain = {c.knots()[k], c.knots()[k + 1]};
    out.constantWeight = equal;
    std::vector<V> original;
    std::vector<I> weights;
    for (int j = 0; j <= p; ++j) {
        int index = k - p + j;
        I w = equal ? I(1) : I(c.weight(index)) / I(maxWeight);
        V h = mul(vec(c.poles()[index]), w);
        for (auto t = transforms.rbegin(); t != transforms.rend(); ++t) {
            V result = mul(vec(t->translationPart()), w);
            for (int row = 0; row < 3; ++row)
                for (int col = 0; col < 3; ++col)
                    result[row] = result[row] + h[col] * I(t->matrix(row, col));
            h = result;
        }
        original.push_back(h);
        weights.push_back(w);
    }
    for (int pole = 0; pole <= p; ++pole) {
        cancellationPoint();
        auto h = original;
        auto w = weights;
        for (int r = 1; r <= p; ++r) {
            double t = r <= p - pole ? out.domain.lo : out.domain.hi;
            for (int j = p; j >= r; --j) {
                I alpha = (I(t) - I(c.knots()[k - p + j])) / (I(c.knots()[k + j - r + 1]) - I(c.knots()[k - p + j]));
                h[j] = add(mul(h[j - 1], I(1) - alpha), mul(h[j], alpha));
                if (!equal)
                    w[j] = w[j - 1] * (I(1) - alpha) + w[j] * alpha;
            }
        }
        for (int axis = 0; axis < 3; ++axis)
            out.h[axis].push_back(h[p][axis]);
        out.w.push_back(equal ? I(1) : w[p]);
    }
    return out;
}
std::shared_ptr<Source> prepareSource(const CurvePtr<3> &source, const Interval &requested, bool allowLine) {
    cancellationPoint();
    const Curve<3> *basis = source.get();
    std::vector<Transform3> transforms;
    while (basis && (basis->type() == CurveType::Trimmed || basis->type() == CurveType::Transformed)) {
        cancellationPoint();
        if (basis->type() == CurveType::Trimmed)
            basis = static_cast<const TrimmedCurve<3> *>(basis)->basis().get();
        else {
            const auto &t = static_cast<const TransformedCurve &>(*basis);
            transforms.push_back(t.transform());
            basis = t.basis().get();
        }
    }
    if (!basis)
        return {};
    if (allowLine && basis->type() == CurveType::Line) {
        if (!requested.isFinite() || !(requested.lo < requested.hi) || !std::isfinite(requested.length()))
            throw std::domain_error("fit certificato: dominio posizione non valido");
        const auto &line = static_cast<const Line<3> &>(*basis);
        auto data = std::make_shared<Source>();
        data->range = requested;
        Span span;
        span.domain = requested;
        span.constantWeight = true;
        span.w = {I(1)};
        for (double t : {requested.lo, requested.hi}) {
            V h = add(vec(line.origin()), mul(vec(line.direction()), I(t)));
            for (auto transform = transforms.rbegin(); transform != transforms.rend(); ++transform) {
                V result = vec(transform->translationPart());
                for (int row = 0; row < 3; ++row)
                    for (int col = 0; col < 3; ++col)
                        result[row] = result[row] + h[col] * I(transform->matrix(row, col));
                h = result;
            }
            for (int k = 0; k < 3; ++k)
                span.h[k].push_back(h[k]);
        }
        data->spans.push_back(std::move(span));
        return data;
    }
    if (basis->type() != CurveType::BSpline)
        return {};
    const auto &c = static_cast<const BSplineCurve<3> &>(*basis);
    if (c.degree() < 1 || c.degree() > 128 || c.poleCount() > 100000)
        throw std::domain_error("fit certificato: budget coefficienti sorgente esaurito");
    if (!requested.isFinite() || !std::isfinite(requested.length()) || requested.lo < c.domain().lo ||
        requested.hi > c.domain().hi || !(requested.lo < requested.hi))
        throw std::domain_error("fit certificato: dominio o distanza non validi");
    bool equal = true;
    double maxWeight = 0;
    for (int j = 0; j < c.poleCount(); ++j) {
        cancellationPoint();
        if (!(c.weight(j) > 0) || !std::isfinite(c.weight(j)))
            throw std::domain_error("fit certificato: pesi non positivi o non finiti");
        equal = equal && (c.weight(j) == c.weight(0));
        maxWeight = std::max(maxWeight, c.weight(j));
        for (int k = 0; k < 3; ++k)
            if (!std::isfinite(c.poles()[j][k]))
                throw std::domain_error("fit certificato: poli non finiti");
    }
    std::size_t spanCount = 0;
    for (int k = c.degree(); k < c.poleCount(); ++k)
        if (c.knots()[k] < c.knots()[k + 1] && c.knots()[k + 1] > requested.lo && c.knots()[k] < requested.hi)
            ++spanCount;
    // Bound storage before extraction: H, W and the normal numerator have
    // at most 16*(degree+1) scalar intervals per source span.
    if (spanCount > 2000000 / (16 * std::size_t(c.degree() + 1)))
        throw std::domain_error("fit certificato: budget totale coefficienti esaurito");
    auto data = std::make_shared<Source>();
    data->range = requested;
    for (int k = c.degree(); k < c.poleCount(); ++k) {
        cancellationPoint();
        if (c.knots()[k] >= c.knots()[k + 1] || c.knots()[k + 1] <= requested.lo || c.knots()[k] >= requested.hi)
            continue;
        data->spans.push_back(extract(c, k, transforms, equal, maxWeight));
    }
    return data;
}
CurveFitErrorBound make(const CurvePtr<3> &source, const Interval &requested, double d, Vec3 origin, Vec3 direction,
                        bool revolution) {
    cancellationPoint();
    for (int j = 0; j < 3; ++j)
        if (!std::isfinite(origin[j]) || !std::isfinite(direction[j]))
            throw std::domain_error("fit certificato: assi non finiti");
    if (!std::isfinite(d) || d == 0)
        throw std::domain_error("fit certificato: distanza non valida");
    auto data = prepareSource(source, requested, false);
    if (!data)
        return {};
    data->d = d;
    for (Span &span : data->spans) {
        VP tangent;
        for (int axis = 0; axis < 3; ++axis)
            tangent[axis] = span.constantWeight ? derivative(span.h[axis])
                                                : sum(product(derivative(span.h[axis]), span.w),
                                                      product(span.h[axis], derivative(span.w)), true);
        VP axis{{P{I(direction.x())}, P{I(direction.y())}, P{I(direction.z())}}};
        if (revolution) {
            VP radial;
            for (int j = 0; j < 3; ++j)
                radial[j] = sum(span.h[j], scaled(span.w, I(origin[j])), true);
            span.a = cross(cross(axis, radial), tangent);
        } else
            span.a = cross(tangent, axis);
    }
    return [data](const Interval &query, const std::array<Vec3, 4> &q) {
        cancellationPoint();
        if (!query.isFinite() || !(query.lo < query.hi) || query.lo < data->range.lo || query.hi > data->range.hi)
            return inf;
        for (const Vec3 &p : q)
            for (int j = 0; j < 3; ++j)
                if (!std::isfinite(p[j]))
                    return inf;
        double worst = 0;
        bool covered = false;
        auto first = std::lower_bound(data->spans.begin(), data->spans.end(), query.lo,
                                      [](const Span &s, double t) { return s.domain.hi <= t; });
        for (auto it = first; it != data->spans.end() && it->domain.lo < query.hi; ++it) {
            const Span &s = *it;
            covered = true;
            double lo = std::max(query.lo, s.domain.lo), hi = std::min(query.hi, s.domain.hi);
            I a = (I(lo) - I(s.domain.lo)) / (I(s.domain.hi) - I(s.domain.lo)),
              b = (I(hi) - I(s.domain.lo)) / (I(s.domain.hi) - I(s.domain.lo));
            VP h, normal, candidate, j;
            P w = s.constantWeight ? P{I(1)} : restrictP(s.w, a, b);
            for (int k = 0; k < 3; ++k) {
                h[k] = restrictP(s.h[k], a, b);
                normal[k] = restrictP(s.a[k], a, b);
                P cubic;
                for (const Vec3 &p : q)
                    cubic.push_back(I(p[k]));
                candidate[k] = restrictP(cubic, (I(lo) - I(query.lo)) / (I(query.hi) - I(query.lo)),
                                         (I(hi) - I(query.lo)) / (I(query.hi) - I(query.lo)));
                j[k] = sum(h[k], product(candidate[k], w), true);
            }
            double wmin = range(w).lo, nmin = normLower(normal);
            if (!(wmin > 0) || !(nmin > 0))
                return inf;
            // W>0 and a strictly opposite parallel component are required
            // before rationalizing the parallel error (never square blindly).
            P sign = scaled(dot(j, normal), I(data->d));
            if (!(range(sign).hi < 0))
                return inf;
            P radial = sum(dot(j, j), scaled(product(w, w), I(data->d) * I(data->d)), true);
            I rr = range(radial);
            I perp = I(normUpper(cross(j, normal))) / (I(wmin) * I(nmin));
            I p = I(std::max(std::fabs(rr.lo), std::fabs(rr.hi))) / (I(wmin) * I(wmin));
            I bound = perp + (p + perp * perp) / I(std::fabs(data->d));
            if (!finite(bound))
                return inf;
            worst = std::max(worst, bound.hi);
        }
        return covered ? worst : inf;
    };
}
// Affine composition in polar form. Unlike splitting by lo/hi, this also
// permits reversed and slightly extrapolated interval endpoints.
P affineBezier(const P &coefficients, I first, I last) {
    P result(coefficients.size());
    const int degree = int(coefficients.size()) - 1;
    for (int pole = 0; pole <= degree; ++pole) {
        P work = coefficients;
        for (int r = 1; r <= degree; ++r) {
            const I t = r <= degree - pole ? first : last;
            for (int j = 0; j <= degree - r; ++j)
                // Difference form preserves the common translation when t
                // is an interval from an ill-conditioned inverse parameter.
                work[j] = work[j] + (work[j + 1] - work[j]) * t;
        }
        result[pole] = work.front();
    }
    return result;
}

double positionOnOriginal(const Source &data, const Interval &query, const VP &candidate) {
    double worst = 0;
    bool covered = false;
    auto first = std::lower_bound(data.spans.begin(), data.spans.end(), query.lo,
                                  [](const Span &s, double t) { return s.domain.hi <= t; });
    for (auto it = first; it != data.spans.end() && it->domain.lo < query.hi; ++it) {
        cancellationPoint();
        const Span &s = *it;
        covered = true;
        const double lo = std::max(query.lo, s.domain.lo), hi = std::min(query.hi, s.domain.hi);
        const I a = (I(lo) - I(s.domain.lo)) / (I(s.domain.hi) - I(s.domain.lo));
        const I b = (I(hi) - I(s.domain.lo)) / (I(s.domain.hi) - I(s.domain.lo));
        const P weight = s.constantWeight ? P{I(1)} : restrictP(s.w, a, b);
        const double lowerWeight = range(weight).lo;
        if (!(lowerWeight > 0))
            return inf;
        VP residual;
        for (int k = 0; k < 3; ++k) {
            P q = lo == query.lo && hi == query.hi ? candidate[k] :
                  affineBezier(candidate[k], (I(lo) - I(query.lo)) / (I(query.hi) - I(query.lo)),
                               (I(hi) - I(query.lo)) / (I(query.hi) - I(query.lo)));
            residual[k] = sum(restrictP(s.h[k], a, b), product(q, weight), true);
        }
        const I bound = I(normUpper(residual)) / I(lowerWeight);
        if (!finite(bound))
            return inf;
        worst = std::max(worst, bound.hi);
    }
    return covered ? worst : inf;
}
CurveFitErrorBound planeProjectionFactory(const Curve<3> &curve, const Interval &requested,
                                             const Plane &plane, const Vec3 &direction) {
    // prepareSource consumes this alias synchronously and owns the enclosed
    // original coefficients. The returned oracle never captures the alias.
    auto data=prepareSource(CurvePtr<3>(&curve,[](const Curve<3> *){}),requested,true);
    if(!data) return {};
    const Curve<3> *wrapper=&curve;
    while(wrapper->type()==CurveType::Trimmed || wrapper->type()==CurveType::Transformed) {
        cancellationPoint();
        const auto natural=wrapper->domain();
        if((std::isfinite(natural.lo) && requested.lo<natural.lo)
            || (std::isfinite(natural.hi) && requested.hi>natural.hi))
            throw std::domain_error("fit proiezione: intervallo esterno alla sorgente");
        wrapper=wrapper->type()==CurveType::Trimmed ? static_cast<const TrimmedCurve<3> *>(wrapper)->basis().get()
                                                  : static_cast<const TransformedCurve *>(wrapper)->basis().get();
    }
    const auto &frame=plane.frame();
    for(int k=0;k<3;++k)
        if(!std::isfinite(frame.origin()[k]) || !std::isfinite(frame.xDir()[k])
            || !std::isfinite(frame.yDir()[k]) || !std::isfinite(direction[k]))
            throw std::domain_error("fit proiezione: dati del piano o direzione non finiti");
    const V x=vec(frame.xDir()),y=vec(frame.yDir()),origin=vec(frame.origin()),d=vec(direction);
    const V normal{x[1]*y[2]-x[2]*y[1],x[2]*y[0]-x[0]*y[2],x[0]*y[1]-x[1]*y[0]};
    I denominator;
    for(int k=0;k<3;++k) denominator=denominator+normal[k]*d[k];
    if(!finite(denominator) || !(denominator.lo>0 || denominator.hi<0))
        throw std::domain_error("fit proiezione: direzione parallela al piano o denominatore non risolto");
    const I absoluteDenominator=denominator.lo>0 ? denominator : I(0)-denominator;
    for(const auto &span:data->spans) {
        cancellationPoint();
        for(const auto &coordinate:span.h) for(I coefficient:coordinate)
            if(!finite(coefficient)) throw std::domain_error("fit proiezione: coefficienti sorgente non finiti");
    }
    return [data,origin,d,normal,denominator,absoluteDenominator](const Interval &query,const std::array<Vec3,4> &poles) {
        cancellationPoint();
        if(!query.isFinite() || !(query.lo<query.hi) || query.lo<data->range.lo || query.hi>data->range.hi)
            return inf;
        VP candidate;
        for(const Vec3 &p:poles) for(int k=0;k<3;++k) {
            if(!std::isfinite(p[k])) return inf;
            candidate[k].push_back(I(p[k]));
        }
        double worst=0;
        bool covered=false;
        auto first=std::lower_bound(data->spans.begin(),data->spans.end(),query.lo,
                                    [](const Span &s,double t){return s.domain.hi<=t;});
        for(auto it=first;it!=data->spans.end() && it->domain.lo<query.hi;++it) {
            cancellationPoint();
            covered=true;
            const auto &s=*it;
            const double lo=std::max(query.lo,s.domain.lo),hi=std::min(query.hi,s.domain.hi);
            const I a=(I(lo)-I(s.domain.lo))/(I(s.domain.hi)-I(s.domain.lo));
            const I b=(I(hi)-I(s.domain.lo))/(I(s.domain.hi)-I(s.domain.lo));
            const P weight=s.constantWeight ? P{I(1)} : restrictP(s.w,a,b);
            const double lowerWeight=range(weight).lo;
            if(!(lowerWeight>0)) return inf;
            VP h,q;
            P height{I(0)};
            for(int k=0;k<3;++k) {
                h[k]=restrictP(s.h[k],a,b);
                q[k]=affineBezier(candidate[k],(I(lo)-I(query.lo))/(I(query.hi)-I(query.lo)),
                                  (I(hi)-I(query.lo))/(I(query.hi)-I(query.lo)));
                height=sum(height,scaled(sum(h[k],scaled(weight,origin[k]),true),normal[k]));
            }
            VP residual;
            for(int k=0;k<3;++k)
                residual[k]=sum(scaled(sum(h[k],product(q[k],weight),true),denominator),scaled(height,d[k]),true);
            const I error=I(normUpper(residual))/(I(lowerWeight)*I(absoluteDenominator.lo));
            if(!finite(error)) return inf;
            worst=std::max(worst,error.hi);
        }
        return covered ? worst : inf;
    };
}

// A closed query at a compound junction must enclose both neighboring
// source values, even when their geometric endpoints differ within join.
I evaluatePolynomial(P coefficients, I parameter) {
    for (std::size_t remaining = coefficients.size(); remaining > 1; --remaining)
        for (std::size_t i = 0; i + 1 < remaining; ++i)
            coefficients[i] = coefficients[i] * (I(1) - parameter) + coefficients[i + 1] * parameter;
    return coefficients.front();
}
double positionPointBound(const Source &source, double parameter, const Vec3 &candidate) {
    double worst = 0;
    bool covered = false;
    for (const Span &span : source.spans) {
        if (parameter < span.domain.lo || parameter > span.domain.hi)
            continue;
        cancellationPoint();
        covered = true;
        const I local = (I(parameter) - I(span.domain.lo)) / (I(span.domain.hi) - I(span.domain.lo));
        const I weight = span.constantWeight ? I(1) : evaluatePolynomial(span.w, local);
        if (!(weight.lo > 0))
            return inf;
        VP residual;
        for (int k = 0; k < 3; ++k)
            residual[k] = {evaluatePolynomial(span.h[k], local) / weight - I(candidate[k])};
        const double error = normUpper(residual);
        if (!std::isfinite(error))
            return inf;
        worst = std::max(worst, error);
    }
    return covered ? worst : inf;
}
struct MappedPosition {
    CurveFitSourceSpan map;
    std::shared_ptr<Source> source;
};
template <typename Poles>
std::function<double(const Interval &, const Poles &)> positionFactory(const std::vector<CurveFitSourceSpan> &input) {
    cancellationPoint();
    if (input.empty())
        throw std::domain_error("fit posizione: nessun tratto sorgente");
    if (input.size() > 100000)
        throw std::domain_error("fit posizione: budget tratti esaurito");
    auto spans = std::make_shared<std::vector<MappedPosition>>();
    std::size_t coefficients = 0;
    std::vector<CurveFitSourceSpan> sorted = input;
    for (const auto &map : sorted) {
        if (!map.source)
            throw std::domain_error("fit posizione: sorgente nulla");
        for (const Interval range : {map.fitRange, map.sourceRange})
            if (!range.isFinite() || !(range.lo < range.hi) || !std::isfinite(range.length()))
                throw std::domain_error("fit posizione: dominio non valido");
    }
    std::sort(sorted.begin(), sorted.end(), [](const auto &a, const auto &b) { return a.fitRange.lo < b.fitRange.lo; });
    for (const auto &map : sorted) {
        cancellationPoint();
        if (!map.fitRange.isFinite() || !(map.fitRange.lo < map.fitRange.hi) || !std::isfinite(map.fitRange.length()))
            throw std::domain_error("fit posizione: dominio mappa non valido");
        if (!spans->empty() && spans->back().map.fitRange.hi != map.fitRange.lo)
            throw std::domain_error("fit posizione: copertura mappa non contigua");
        auto data = prepareSource(map.source, map.sourceRange, true);
        if (!data)
            return {};
        for (const Span &s : data->spans)
            coefficients += 3 * s.h[0].size() + s.w.size();
        if (coefficients > 2000000)
            throw std::domain_error("fit posizione: budget totale coefficienti esaurito");
        spans->push_back({map, std::move(data)});
    }
    return [spans](const Interval &query, const Poles &poles) {
        cancellationPoint();
        if (!query.isFinite() || !(query.lo < query.hi) || query.lo < spans->front().map.fitRange.lo ||
            query.hi > spans->back().map.fitRange.hi)
            return inf;
        VP candidate;
        for (const Vec3 &p : poles)
            for (int k = 0; k < 3; ++k) {
                if (!std::isfinite(p[k]))
                    return inf;
                candidate[k].push_back(I(p[k]));
            }
        double worst = 0;
        bool covered = false;
        auto first = std::lower_bound(spans->begin(), spans->end(), query.lo,
                                      [](const MappedPosition &s, double t) { return s.map.fitRange.hi <= t; });
        for (auto it = first; it != spans->end() && it->map.fitRange.lo < query.hi; ++it) {
            cancellationPoint();
            covered = true;
            const auto &m = it->map;
            const double a = std::max(query.lo, m.fitRange.lo), b = std::min(query.hi, m.fitRange.hi);
            const I sourceWidth = I(m.sourceRange.hi) - I(m.sourceRange.lo),
                    targetWidth = I(m.fitRange.hi) - I(m.fitRange.lo);
            const auto toSource = [&](double sigma) {
                if (sigma == m.fitRange.lo)
                    return I(m.reversed ? m.sourceRange.hi : m.sourceRange.lo);
                if (sigma == m.fitRange.hi)
                    return I(m.reversed ? m.sourceRange.lo : m.sourceRange.hi);
                I fraction = (I(sigma) - I(m.fitRange.lo)) / targetWidth;
                return m.reversed ? I(m.sourceRange.hi) - fraction * sourceWidth
                                  : I(m.sourceRange.lo) + fraction * sourceWidth;
            };
            const I ta = toSource(a), tb = toSource(b);
            if (!finite(ta) || !finite(tb))
                return inf;
            // Cover every sliver caused by affine rounding before restricting
            // the original source's spans, including source-knot crossings.
            const Interval sourceQuery{std::max(m.sourceRange.lo, std::min(ta.lo, tb.lo)),
                                       std::min(m.sourceRange.hi, std::max(ta.hi, tb.hi))};
            if (!(sourceQuery.lo < sourceQuery.hi))
                return inf;
            const auto toCandidate = [&](double t) {
                I fraction = m.reversed ? (I(m.sourceRange.hi) - I(t)) / sourceWidth
                                        : (I(t) - I(m.sourceRange.lo)) / sourceWidth;
                return (I(m.fitRange.lo) + fraction * targetWidth - I(query.lo)) / (I(query.hi) - I(query.lo));
            };
            VP pulledBack;
            if (query.lo == m.fitRange.lo && query.hi == m.fitRange.hi) {
                // Il dominio completo coincide esattamente. Evita la
                // propagazione intervallare di due identità consecutive.
                pulledBack = candidate;
                if (m.reversed)
                    for (auto &row : pulledBack) std::reverse(row.begin(), row.end());
            } else {
                for (int k = 0; k < 3; ++k)
                    pulledBack[k] = affineBezier(candidate[k], toCandidate(sourceQuery.lo), toCandidate(sourceQuery.hi));
            }
            const double error = positionOnOriginal(*it->source, sourceQuery, pulledBack);
            if (!std::isfinite(error))
                return inf;
            worst = std::max(worst, error);
        }
        for (const auto endpoint : {std::make_pair(query.lo, poles.front()), std::make_pair(query.hi, poles.back())}) {
            auto neighbor =
                std::lower_bound(spans->begin(), spans->end(), endpoint.first,
                                 [](const MappedPosition &s, double sigma) { return s.map.fitRange.hi < sigma; });
            for (; neighbor != spans->end() && neighbor->map.fitRange.lo <= endpoint.first; ++neighbor) {
                const auto &map = neighbor->map;
                if (endpoint.first != map.fitRange.lo && endpoint.first != map.fitRange.hi)
                    continue;
                const bool atStart = endpoint.first == map.fitRange.lo;
                const double parameter = (atStart != map.reversed) ? map.sourceRange.lo : map.sourceRange.hi;
                const double error = positionPointBound(*neighbor->source, parameter, endpoint.second);
                if (!std::isfinite(error))
                    return inf;
                worst = std::max(worst, error);
            }
        }
        return covered ? worst : inf;
    };
}

// An isocurve is formed from original homogeneous tensor poles. No rounded
// ordinary curve is introduced between the surface and the residual proof.
std::shared_ptr<Source> prepareIso(const BSplineSurface &surface, bool fixedU, double fixed) {
    cancellationPoint();
    const BSplineSurface *base = &surface;
    std::vector<Transform3> transforms;
    while (base->basis()) {
        cancellationPoint();
        transforms.push_back(base->placement());
        base = base->basis().get();
    }
    const auto &fixedKnots = fixedU ? base->uKnots() : base->vKnots();
    const auto &knots = fixedU ? base->vKnots() : base->uKnots();
    const int fixedDegree = fixedU ? base->uDegree() : base->vDegree();
    const int degree = fixedU ? base->vDegree() : base->uDegree();
    const int fixedCount = fixedU ? base->uPoleCount() : base->vPoleCount();
    const int count = fixedU ? base->vPoleCount() : base->uPoleCount();
    const Interval fixedDomain = fixedU ? base->uDomain() : base->vDomain();
    if (degree > 128 || fixedDegree > 128 || count > 100000 || fixedCount > 100000 ||
        std::size_t(count) > 2000000 / (4 * std::size_t(degree + 1)))
        throw std::domain_error("fit composizione: budget coefficienti esaurito");
    if (!std::isfinite(fixed) || fixed < fixedDomain.lo || fixed > fixedDomain.hi)
        throw std::domain_error("fit composizione: isoparametro fuori dominio naturale");
    const int fs = findSpan(fixedKnots, fixedDegree, fixedCount, fixed);
    double maximumWeight = 0;
    bool equalWeight = true;
    const auto weight = [&](int i, int j) { return fixedU ? base->weight(i, j) : base->weight(j, i); };
    for (int i = fs - fixedDegree; i <= fs; ++i) {
        cancellationPoint();
        for (int j = 0; j < count; ++j) {
            const double w = weight(i, j);
            maximumWeight = std::max(maximumWeight, w);
            equalWeight = equalWeight && w == weight(fs - fixedDegree, 0);
        }
    }
    std::vector<V> original(count);
    std::vector<I> originalWeights(count);
    for (int j = 0; j < count; ++j) {
        cancellationPoint();
        std::vector<V> values(fixedDegree + 1);
        std::vector<I> weights(fixedDegree + 1);
        for (int i = 0; i <= fixedDegree; ++i) {
            const int row = fs - fixedDegree + i;
            const I w = equalWeight ? I(1) : I(weight(row, j)) / I(maximumWeight);
            V point = mul(vec(fixedU ? base->pole(row, j) : base->pole(j, row)), w);
            for (auto t = transforms.rbegin(); t != transforms.rend(); ++t) {
                V transformed = mul(vec(t->translationPart()), w);
                for (int r = 0; r < 3; ++r)
                    for (int c = 0; c < 3; ++c)
                        transformed[r] = transformed[r] + point[c] * I(t->matrix(r, c));
                point = transformed;
            }
            values[i] = point;
            weights[i] = w;
        }
        for (int r = 1; r <= fixedDegree; ++r)
            for (int i = fixedDegree; i >= r; --i) {
                const I alpha = (I(fixed) - I(fixedKnots[fs - fixedDegree + i])) /
                                (I(fixedKnots[fs + i - r + 1]) - I(fixedKnots[fs - fixedDegree + i]));
                values[i] = add(mul(values[i - 1], I(1) - alpha), mul(values[i], alpha));
                if (!equalWeight)
                    weights[i] = weights[i - 1] * (I(1) - alpha) + weights[i] * alpha;
            }
        original[j] = values.back();
        originalWeights[j] = equalWeight ? I(1) : weights.back();
    }
    auto data = std::make_shared<Source>();
    data->range = fixedU ? base->vDomain() : base->uDomain();
    for (int k = degree; k < count; ++k) {
        cancellationPoint();
        if (!(knots[k] < knots[k + 1]))
            continue;
        Span span;
        span.domain = {knots[k], knots[k + 1]};
        span.constantWeight = equalWeight;
        for (int pole = 0; pole <= degree; ++pole) {
            std::vector<V> values(original.begin() + k - degree, original.begin() + k + 1);
            P weights(originalWeights.begin() + k - degree, originalWeights.begin() + k + 1);
            for (int r = 1; r <= degree; ++r) {
                const double argument = r <= degree - pole ? span.domain.lo : span.domain.hi;
                for (int i = degree; i >= r; --i) {
                    const I alpha = (I(argument) - I(knots[k - degree + i])) /
                                    (I(knots[k + i - r + 1]) - I(knots[k - degree + i]));
                    values[i] = add(mul(values[i - 1], I(1) - alpha), mul(values[i], alpha));
                    if (!equalWeight)
                        weights[i] = weights[i - 1] * (I(1) - alpha) + weights[i] * alpha;
                }
            }
            for (int axis = 0; axis < 3; ++axis)
                span.h[axis].push_back(values.back()[axis]);
            span.w.push_back(equalWeight ? I(1) : weights.back());
        }
        data->spans.push_back(std::move(span));
    }
    return data;
}

bool positionSourceSupported(const CurvePtr<3> &curve) {
    const Curve<3> *basis = curve.get();
    while (basis && (basis->type() == CurveType::Trimmed || basis->type() == CurveType::Transformed)) {
        cancellationPoint();
        basis = basis->type() == CurveType::Trimmed ? static_cast<const TrimmedCurve<3> *>(basis)->basis().get()
            : static_cast<const TransformedCurve *>(basis)->basis().get();
    }
    return basis && (basis->type() == CurveType::Line || basis->type() == CurveType::BSpline);
}
std::shared_ptr<Source> prepareExtrusionIso(const ExtrusionSurface &surface, bool fixedU, double fixed,
                                           const Interval &variableRange) {
    cancellationPoint();
    if (!positionSourceSupported(surface.curve()))
        return {};
    const V direction = vec(surface.direction());
    if (!fixedU) {
        auto data = prepareSource(surface.curve(), variableRange, true);
        for (Span &span : data->spans)
            for (int axis = 0; axis < 3; ++axis)
                span.h[axis] = sum(span.h[axis], scaled(span.w, I(fixed) * direction[axis]));
        return data;
    }
    const Interval curveDomain = surface.curve()->domain();
    const Interval evaluationRange = curveDomain.isFinite() ? curveDomain : Interval{fixed - 1, fixed + 1};
    if (!evaluationRange.isFinite() || !(evaluationRange.lo < evaluationRange.hi))
        throw std::domain_error("fit composizione: dominio estrusione non risolto");
    auto generator = prepareSource(surface.curve(), evaluationRange, true);
    V point;
    bool found = false;
    for (const Span &span : generator->spans) {
        if (fixed < span.domain.lo || fixed > span.domain.hi)
            continue;
        const I parameter = (I(fixed) - I(span.domain.lo)) / (I(span.domain.hi) - I(span.domain.lo));
        const I weight = span.constantWeight ? I(1) : evaluatePolynomial(span.w, parameter);
        if (!(weight.lo > 0))
            throw std::domain_error("fit composizione: peso estrusione non risolto");
        for (int axis = 0; axis < 3; ++axis)
            point[axis] = evaluatePolynomial(span.h[axis], parameter) / weight;
        found = true;
        break;
    }
    if (!found)
        throw std::domain_error("fit composizione: isoparametro estrusione fuori dominio");
    auto data = std::make_shared<Source>();
    data->range = variableRange;
    Span span;
    span.domain = variableRange;
    span.constantWeight = true;
    span.w = {I(1)};
    for (double coordinate : {variableRange.lo, variableRange.hi})
        for (int axis = 0; axis < 3; ++axis)
            span.h[axis].push_back(point[axis] + I(coordinate) * direction[axis]);
    data->spans.push_back(std::move(span));
    return data;
}

I normInterval(V vector) {
    I squared(0);
    for (I component : vector) {
        if (!finite(component))
            return {-inf, inf};
        const double maximum = std::max(std::abs(component.lo), std::abs(component.hi));
        squared = squared + I(maximum) * I(maximum);
    }
    return finite(squared) ? I(0, up(std::sqrt(squared.hi))) : I(-inf, inf);
}
double curveParameterBound(const CurvePtr<3> &curve) {
    auto source = prepareSource(curve, curve->domain().isFinite() ? curve->domain() : Interval{-1, 1}, true);
    if (!source)
        return inf;
    double worst = 0;
    for (const Span &span : source->spans) {
        cancellationPoint();
        const I weight = span.constantWeight ? I(1) : range(span.w);
        if (!(weight.lo > 0) || !finite(weight))
            return inf;
        VP tangent;
        for (int axis = 0; axis < 3; ++axis) {
            // Subtract any constant origin before forming the quotient jet.
            // This changes no derivative and reduces translation conditioning.
            const I value = span.h[axis].front() / span.w.front();
            if (!finite(value))
                return inf;
            const double origin = value.lo * .5 + value.hi * .5;
            const P centered = sum(span.h[axis], scaled(span.w, I(origin)), true);
            tangent[axis] = span.constantWeight ? derivative(centered)
                : sum(product(derivative(centered), span.w), product(centered, derivative(span.w)), true);
        }
        const I denominator = (I(span.domain.hi) - I(span.domain.lo)) * I(weight.lo) * I(weight.lo);
        const I bound = I(normUpper(tangent)) / denominator;
        if (!finite(bound))
            return inf;
        worst = std::max(worst, bound.hi);
    }
    return worst;
}
std::optional<SurfaceParameterBounds> parameterBounds(const SurfacePtr &surface) {
    cancellationPoint();
    if (!surface)
        throw std::domain_error("metrica superficie: sorgente assente");
    if (surface->type() == SurfaceType::Extrusion) {
        const auto &extrusion = static_cast<const ExtrusionSurface &>(*surface);
        if (!positionSourceSupported(extrusion.curve()))
            return {};
        const double u = curveParameterBound(extrusion.curve());
        if (!std::isfinite(u))
            throw std::domain_error("metrica superficie: derivata estrusione non risolta");
        const I v = normInterval(vec(extrusion.direction()));
        if (!finite(v))
            throw std::domain_error("metrica superficie: direzione non risolta");
        return SurfaceParameterBounds{u, v.hi};
    }
    const auto *base = dynamic_cast<const BSplineSurface *>(surface.get());
    if (!base)
        return {};
    std::vector<Transform3> placements;
    while (base->basis()) {
        cancellationPoint();
        placements.push_back(base->placement());
        base = base->basis().get();
    }
    const int nu = base->uPoleCount(), nv = base->vPoleCount();
    if (nu > 100000 || nv > 100000 || std::size_t(nu) > 1000000 / std::size_t(nv))
        throw std::domain_error("metrica superficie: budget poli esaurito");
    double maximumWeight = 0;
    for (int i = 0; i < nu; ++i) {
        cancellationPoint();
        for (int j = 0; j < nv; ++j)
            maximumWeight = std::max(maximumWeight, base->weight(i, j));
    }
    std::vector<V> homogeneous(std::size_t(nu) * nv);
    std::vector<I> weights(homogeneous.size());
    const Vec3 origin = base->pole(0, 0);
    I weightRange(inf, -inf);
    double maximumHomogeneous = 0;
    for (int i = 0; i < nu; ++i) {
        cancellationPoint();
        for (int j = 0; j < nv; ++j) {
            const std::size_t index = std::size_t(i) * nv + j;
            const I weight = I(base->weight(i, j)) / I(maximumWeight);
            V point;
            for (int axis = 0; axis < 3; ++axis)
                point[axis] = I(base->pole(i, j)[axis]) - I(origin[axis]);
            // Translation cancels identically in derivatives; use only each
            // original placement's linear part on the recentered controls.
            for (auto t = placements.rbegin(); t != placements.rend(); ++t) {
                V transformed{I(0), I(0), I(0)};
                for (int row = 0; row < 3; ++row)
                    for (int col = 0; col < 3; ++col)
                        transformed[row] = transformed[row] + point[col] * I(t->matrix(row, col));
                point = transformed;
            }
            homogeneous[index] = mul(point, weight);
            weights[index] = weight;
            weightRange.lo = std::min(weightRange.lo, weight.lo);
            weightRange.hi = std::max(weightRange.hi, weight.hi);
            maximumHomogeneous = std::max(maximumHomogeneous, normInterval(homogeneous[index]).hi);
        }
    }
    if (!finite(weightRange) || !(weightRange.lo > 0))
        throw std::domain_error("metrica superficie: pesi non risolti");
    const auto derivativeBound = [&](bool alongU) {
        double derivativeH = 0, derivativeW = 0;
        const auto &knots = alongU ? base->uKnots() : base->vKnots();
        const int degree = alongU ? base->uDegree() : base->vDegree();
        for (int i = 0; i < nu - (alongU ? 1 : 0); ++i) {
            cancellationPoint();
            for (int j = 0; j < nv - (alongU ? 0 : 1); ++j) {
                const int pole = alongU ? i : j;
                const I factor = I(degree) / (I(knots[pole + degree + 1]) - I(knots[pole + 1]));
                const std::size_t a = std::size_t(i) * nv + j, b = a + (alongU ? nv : 1);
                V difference;
                for (int axis = 0; axis < 3; ++axis)
                    difference[axis] = (homogeneous[b][axis] - homogeneous[a][axis]) * factor;
                derivativeH = std::max(derivativeH, normInterval(difference).hi);
                const I dw = (weights[b] - weights[a]) * factor;
                if (!finite(dw))
                    return inf;
                derivativeW = std::max(derivativeW, std::max(std::abs(dw.lo), std::abs(dw.hi)));
            }
        }
        // H/W quotient derivative, over the FULL natural knot rectangle.
        const I bound = (I(derivativeH) * I(weightRange.hi) + I(maximumHomogeneous) * I(derivativeW)) /
                        (I(weightRange.lo) * I(weightRange.lo));
        return finite(bound) ? bound.hi : inf;
    };
    const SurfaceParameterBounds bounds{derivativeBound(true), derivativeBound(false)};
    if (!std::isfinite(bounds.u) || !std::isfinite(bounds.v))
        throw std::domain_error("metrica superficie: derivata non risolta");
    return bounds;
}

struct IsoMap {
    Interval parameter;
    bool line = false, fixedU = false;
    double fixed = 0, first = 0, last = 0, origin = 0, direction = 0;
    Interval anchor;
    std::shared_ptr<Source> source;
};
I exactSum(double a, double b) {
    const double sum = a + b;
    if (!std::isfinite(sum))
        return {-inf, inf};
    const double tail = sum - a;
    const double error = (a - (sum - tail)) + (b - tail);
    return error == 0 ? I(sum) : I(dn(sum), up(sum));
}
I image(const IsoMap &map, double parameter) {
    if (map.line) {
        // An isoparametric unit Line2 has its varying direction exactly +/-1.
        return exactSum(map.origin, map.direction * parameter);
    }
    if (parameter == map.anchor.lo)
        return I(map.first);
    if (parameter == map.anchor.hi)
        return I(map.last);
    return I(map.first) + (I(map.last) - I(map.first)) *
           ((I(parameter) - I(map.anchor.lo)) / (I(map.anchor.hi) - I(map.anchor.lo)));
}
I preimage(const IsoMap &map, I coordinate) {
    if (map.line)
        return map.direction > 0 ? coordinate - I(map.origin) : I(map.origin) - coordinate;
    const bool reversed = map.last < map.first;
    const I fraction = reversed ? (I(map.first) - coordinate) / (I(map.first) - I(map.last))
                                : (coordinate - I(map.first)) / (I(map.last) - I(map.first));
    return I(map.anchor.lo) + fraction * (I(map.anchor.hi) - I(map.anchor.lo));
}
SurfaceCurveFitData compositionFactory(const SurfacePtr &surface, const CurvePtr<2> &pcurve,
                                      const Interval &requested) {
    cancellationPoint();
    if (!surface || !pcurve || !requested.isFinite() || !(requested.lo < requested.hi) ||
        !std::isfinite(requested.length()))
        throw std::domain_error("fit composizione: sorgente o dominio non valido");
    const auto *support = dynamic_cast<const BSplineSurface *>(surface.get());
    const auto *extrusion = dynamic_cast<const ExtrusionSurface *>(surface.get());
    if (!support && !extrusion)
        return {};
    if (extrusion && !positionSourceSupported(extrusion->curve()))
        return {};
    const Curve<2> *basis = pcurve.get();
    while (basis->type() == CurveType::Trimmed) {
        cancellationPoint();
        basis = static_cast<const TrimmedCurve<2> *>(basis)->basis().get();
    }
    auto maps = std::make_shared<std::vector<IsoMap>>();
    if (basis->type() == CurveType::Line) {
        const auto &line = static_cast<const Line<2> &>(*basis);
        const auto d = line.direction(), o = line.origin();
        if ((d.x() == 0) == (d.y() == 0))
            return {};
        IsoMap map;
        map.line = true;
        map.fixedU = d.x() == 0;
        map.fixed = o[map.fixedU ? 0 : 1];
        map.origin = o[map.fixedU ? 1 : 0];
        map.direction = d[map.fixedU ? 1 : 0];
        if (std::abs(map.direction) != 1)
            return {};
        map.parameter = requested;
        maps->push_back(map);
    } else if (basis->type() == CurveType::BSpline) {
        const auto &curve = static_cast<const BSplineCurve<2> &>(*basis);
        if (curve.degree() != 1)
            return {};
        if (curve.poleCount() > 100000 || requested.lo < curve.domain().lo || requested.hi > curve.domain().hi)
            throw std::domain_error("fit composizione: dominio UV o budget non valido");
        for (int i = 1; i < curve.poleCount(); ++i) {
            cancellationPoint();
            const Interval anchor{curve.knots()[i], curve.knots()[i + 1]};
            if (!(anchor.lo < anchor.hi) || anchor.hi <= requested.lo || anchor.lo >= requested.hi)
                continue;
            const Vec2 a = curve.poles()[i - 1], b = curve.poles()[i];
            // Equal weights make the original degree-one map affine in t.
            if (curve.weight(i - 1) != curve.weight(i) || (a.x() == b.x()) == (a.y() == b.y()))
                return {};
            IsoMap map;
            map.fixedU = a.x() == b.x();
            map.fixed = a[map.fixedU ? 0 : 1];
            map.first = a[map.fixedU ? 1 : 0];
            map.last = b[map.fixedU ? 1 : 0];
            map.anchor = anchor;
            map.parameter = {std::max(requested.lo, anchor.lo), std::min(requested.hi, anchor.hi)};
            maps->push_back(map);
        }
    } else {
        return {};
    }
    SurfaceCurveFitData result;
    result.breaks = {requested.lo, requested.hi};
    std::size_t coefficientCount = 0;
    for (IsoMap &map : *maps) {
        cancellationPoint();
        const I firstImage = image(map, map.parameter.lo), lastImage = image(map, map.parameter.hi);
        if (!finite(firstImage) || !finite(lastImage))
            throw std::domain_error("fit composizione: immagine UV non risolta");
        const Interval variableRange{std::min(firstImage.lo, lastImage.lo), std::max(firstImage.hi, lastImage.hi)};
        const Interval naturalVariable = map.fixedU ? surface->vDomain() : surface->uDomain();
        const Interval naturalFixed = map.fixedU ? surface->uDomain() : surface->vDomain();
        if (map.fixed < naturalFixed.lo || map.fixed > naturalFixed.hi ||
            variableRange.lo < naturalVariable.lo || variableRange.hi > naturalVariable.hi)
            throw std::domain_error("fit composizione: UV fuori dominio naturale");
        map.source = support ? prepareIso(*support, map.fixedU, map.fixed)
            : prepareExtrusionIso(*extrusion, map.fixedU, map.fixed, variableRange);
        for (const Span &span : map.source->spans)
            coefficientCount += 3 * span.h[0].size() + span.w.size();
        if (coefficientCount > 2000000)
            throw std::domain_error("fit composizione: budget totale coefficienti esaurito");
        const I a = image(map, map.parameter.lo), b = image(map, map.parameter.hi);
        if (!finite(a) || !finite(b) || std::min(a.lo, b.lo) < map.source->range.lo ||
            std::max(a.hi, b.hi) > map.source->range.hi)
            throw std::domain_error("fit composizione: UV fuori dominio naturale o non risolto");
        result.breaks.push_back(map.parameter.lo);
        result.breaks.push_back(map.parameter.hi);
        for (const Span &span : map.source->spans) {
            const I t = preimage(map, I(span.domain.lo));
            if (finite(t)) {
                // A nominal cut only aids refinement. The interval query
                // independently covers the full true preimage and its slivers.
                const double cut = t.lo + (t.hi - t.lo) * .5;
                if (cut > map.parameter.lo && cut < map.parameter.hi)
                    result.breaks.push_back(cut);
            }
        }
    }
    if (maps->empty())
        throw std::domain_error("fit composizione: copertura UV vuota");
    std::sort(result.breaks.begin(), result.breaks.end());
    result.breaks.erase(std::unique(result.breaks.begin(), result.breaks.end()), result.breaks.end());
    result.bound = [maps, requested](const Interval &query, const std::array<Vec3, 4> &poles) {
        cancellationPoint();
        if (!query.isFinite() || !(query.lo < query.hi) || query.lo < requested.lo || query.hi > requested.hi)
            return inf;
        VP candidate;
        for (const Vec3 &point : poles)
            for (int axis = 0; axis < 3; ++axis) {
                if (!std::isfinite(point[axis]))
                    return inf;
                candidate[axis].push_back(I(point[axis]));
            }
        double worst = 0;
        bool covered = false;
        auto first = std::lower_bound(maps->begin(), maps->end(), query.lo,
                                      [](const IsoMap &map, double t) { return map.parameter.hi < t; });
        for (auto it = first; it != maps->end() && it->parameter.lo <= query.hi; ++it) {
            const IsoMap &map = *it;
            const double lo = std::max(query.lo, map.parameter.lo), hi = std::min(query.hi, map.parameter.hi);
            if (lo > hi)
                continue;
            cancellationPoint();
            // Include BOTH closed endpoint values at piece junctions.
            if (lo == hi) {
                const I coordinate = image(map, lo);
                const I fraction = (I(lo) - I(query.lo)) / (I(query.hi) - I(query.lo));
                VP residual;
                bool endpointCovered = false;
                for (const Span &span : map.source->spans) {
                    if (span.domain.hi < coordinate.lo || span.domain.lo > coordinate.hi)
                        continue;
                    endpointCovered = true;
                    const I t = (coordinate - I(span.domain.lo)) / (I(span.domain.hi) - I(span.domain.lo));
                    const I w = span.constantWeight ? I(1) : evaluatePolynomial(span.w, t);
                    if (!(w.lo > 0))
                        return inf;
                    for (int axis = 0; axis < 3; ++axis)
                        residual[axis] = {evaluatePolynomial(span.h[axis], t) / w -
                                          evaluatePolynomial(candidate[axis], fraction)};
                    worst = std::max(worst, normUpper(residual));
                }
                if (!endpointCovered)
                    return inf;
                covered = true;
                continue;
            }
            const I a = image(map, lo), b = image(map, hi);
            const Interval sourceQuery{std::max(map.source->range.lo, std::min(a.lo, b.lo)),
                                       std::min(map.source->range.hi, std::max(a.hi, b.hi))};
            if (!(sourceQuery.lo < sourceQuery.hi))
                return inf;
            VP pulledBack;
            for (int axis = 0; axis < 3; ++axis)
                pulledBack[axis] = affineBezier(candidate[axis],
                    (preimage(map, I(sourceQuery.lo)) - I(query.lo)) / (I(query.hi) - I(query.lo)),
                    (preimage(map, I(sourceQuery.hi)) - I(query.lo)) / (I(query.hi) - I(query.lo)));
            const double error = positionOnOriginal(*map.source, sourceQuery, pulledBack);
            if (!std::isfinite(error))
                return inf;
            worst = std::max(worst, error);
            covered = true;
        }
        return covered ? worst : inf;
    };
    return result;
}

I affineCoordinate(const AffineUVSpan &map, int axis, double parameter) {
    if (map.line) {
        const double direction = map.last[axis];
        if (direction == 0)
            return I(map.first[axis]);
        if (direction == 1 || direction == -1)
            return exactSum(map.first[axis], direction * parameter);
        if (parameter == 0)
            return I(map.first[axis]);
        return I(map.first[axis]) + I(direction) * I(parameter);
    }
    if (parameter == map.anchor.lo)
        return I(map.first[axis]);
    if (parameter == map.anchor.hi)
        return I(map.last[axis]);
    if (map.first[axis] == map.last[axis])
        return I(map.first[axis]);
    return I(map.first[axis]) + (I(map.last[axis]) - I(map.first[axis])) *
           ((I(parameter) - I(map.anchor.lo)) / (I(map.anchor.hi) - I(map.anchor.lo)));
}
I affineInverseU(const AffineUVSpan &map, I coordinate) {
    if (map.line)
        return map.last.x() > 0 ? (coordinate - I(map.first.x())) / I(map.last.x())
                               : (I(map.first.x()) - coordinate) / I(-map.last.x());
    const I fraction = map.last.x() > map.first.x()
        ? (coordinate - I(map.first.x())) / (I(map.last.x()) - I(map.first.x()))
        : (I(map.first.x()) - coordinate) / (I(map.first.x()) - I(map.last.x()));
    return I(map.anchor.lo) + fraction * (I(map.anchor.hi) - I(map.anchor.lo));
}
bool constantU(const AffineUVSpan &map) {
    return map.line ? map.last.x() == 0 : map.first.x() == map.last.x();
}
V sourcePointEnclosure(const Source &source, I parameter) {
    V result{I(inf, -inf), I(inf, -inf), I(inf, -inf)};
    if (!finite(parameter))
        return {I(-inf, inf), I(-inf, inf), I(-inf, inf)};
    parameter.lo = std::max(parameter.lo, source.range.lo);
    parameter.hi = std::min(parameter.hi, source.range.hi);
    bool covered = false;
    auto first = std::lower_bound(source.spans.begin(), source.spans.end(), parameter.lo,
                                  [](const Span &span, double value) { return span.domain.hi < value; });
    for (auto it = first; it != source.spans.end() && it->domain.lo <= parameter.hi; ++it) {
        cancellationPoint();
        const I local(std::max(parameter.lo, it->domain.lo), std::min(parameter.hi, it->domain.hi));
        if (!finite(local))
            continue;
        const I t = (local - I(it->domain.lo)) / (I(it->domain.hi) - I(it->domain.lo));
        const I weight = it->constantWeight ? I(1) : evaluatePolynomial(it->w, t);
        if (!(weight.lo > 0) || !finite(weight))
            return {I(-inf, inf), I(-inf, inf), I(-inf, inf)};
        for (int axis = 0; axis < 3; ++axis) {
            const I point = evaluatePolynomial(it->h[axis], t) / weight;
            if (!finite(point))
                return {I(-inf, inf), I(-inf, inf), I(-inf, inf)};
            result[axis].lo = std::min(result[axis].lo, point.lo);
            result[axis].hi = std::max(result[axis].hi, point.hi);
        }
        covered = true;
    }
    return covered ? result : V{I(-inf, inf), I(-inf, inf), I(-inf, inf)};
}
SurfaceCurveFitData extrusionAffineFactory(const SurfacePtr &surface, const std::vector<AffineUVSpan> &input,
                                           const Interval &requested) {
    cancellationPoint();
    if (!surface || !requested.isFinite() || !(requested.lo < requested.hi) ||
        !std::isfinite(requested.length()))
        throw std::domain_error("fit UV affine: intervallo o superficie non valido");
    if (surface->type() != SurfaceType::Extrusion)
        return {};
    const auto &extrusion = static_cast<const ExtrusionSurface &>(*surface);
    if (!positionSourceSupported(extrusion.curve()))
        return {};
    if (input.empty() || input.size() > 100000)
        throw std::domain_error("fit UV affine: numero campate non valido");
    auto maps = std::make_shared<std::vector<AffineUVSpan>>(input);
    Interval uRange{inf, -inf};
    double next = requested.lo;
    for (const AffineUVSpan &map : *maps) {
        cancellationPoint();
        if (!map.parameter.isFinite() || !(map.parameter.lo < map.parameter.hi) ||
            !std::isfinite(map.parameter.length()) || map.parameter.lo != next ||
            map.parameter.lo < requested.lo || map.parameter.hi > requested.hi ||
            !isFinite(map.first) || !isFinite(map.last) ||
            (!map.line && (!map.anchor.isFinite() || !(map.anchor.lo < map.anchor.hi) ||
                !std::isfinite(map.anchor.length()) || map.parameter.lo < map.anchor.lo ||
                map.parameter.hi > map.anchor.hi)))
            throw std::domain_error("fit UV affine: ancore o copertura non valide");
        next = map.parameter.hi;
        for (double parameter : {map.parameter.lo, map.parameter.hi}) {
            const I u = affineCoordinate(map, 0, parameter), v = affineCoordinate(map, 1, parameter);
            if (!finite(u) || !finite(v) || u.lo < surface->uDomain().lo || u.hi > surface->uDomain().hi ||
                v.lo < surface->vDomain().lo || v.hi > surface->vDomain().hi)
                throw std::domain_error("fit UV affine: immagine fuori dominio naturale o non risolta");
            uRange.lo = std::min(uRange.lo, u.lo);
            uRange.hi = std::max(uRange.hi, u.hi);
        }
    }
    if (next != requested.hi)
        throw std::domain_error("fit UV affine: copertura incompleta");
    Interval extractionRange = uRange;
    if (!(extractionRange.lo < extractionRange.hi)) {
        const Interval natural = extrusion.curve()->domain();
        extractionRange = natural.isFinite() ? natural : Interval{uRange.lo - 1, uRange.hi + 1};
    }
    auto source = prepareSource(extrusion.curve(), extractionRange, true);
    const V direction = vec(extrusion.direction());
    SurfaceCurveFitData result;
    result.breaks = {requested.lo, requested.hi};
    std::size_t preparationVisits = 0;
    for (const AffineUVSpan &map : *maps) {
        cancellationPoint();
        result.breaks.push_back(map.parameter.lo);
        result.breaks.push_back(map.parameter.hi);
        if (result.breaks.size() > 200000)
            throw std::domain_error("fit UV affine: budget nodi esaurito");
        if (constantU(map))
            continue;
        const I firstU = affineCoordinate(map, 0, map.parameter.lo), lastU = affineCoordinate(map, 0, map.parameter.hi);
        const double lo = std::min(firstU.lo, lastU.lo), hi = std::max(firstU.hi, lastU.hi);
        auto first = std::lower_bound(source->spans.begin(), source->spans.end(), lo,
                                      [](const Span &span, double value) { return span.domain.lo < value; });
        for (auto it = first; it != source->spans.end() && it->domain.lo <= hi; ++it) {
            cancellationPoint();
            if (++preparationVisits > 200000 || result.breaks.size() >= 200000)
                throw std::domain_error("fit UV affine: budget eventi esaurito");
            const I parameter = affineInverseU(map, I(it->domain.lo));
            if (!finite(parameter))
                throw std::domain_error("fit UV affine: preimmagine non risolta");
            const double cut = parameter.lo * .5 + parameter.hi * .5;
            if (cut > map.parameter.lo && cut < map.parameter.hi)
                result.breaks.push_back(cut);
        }
    }
    std::sort(result.breaks.begin(), result.breaks.end());
    result.breaks.erase(std::unique(result.breaks.begin(), result.breaks.end()), result.breaks.end());
    result.bound = [source, maps, direction, requested](const Interval &query, const std::array<Vec3, 4> &poles) {
        cancellationPoint();
        if (!query.isFinite() || !(query.lo < query.hi) || !std::isfinite(query.length()) ||
            query.lo < requested.lo || query.hi > requested.hi)
            return inf;
        for (const Vec3 &pole : poles)
            if (!isFinite(pole))
                return inf;
        double worst = 0;
        bool covered = false;
        std::size_t queryVisits = 0;
        auto first = std::lower_bound(maps->begin(), maps->end(), query.lo,
                                      [](const AffineUVSpan &map, double value) { return map.parameter.hi < value; });
        for (auto it = first; it != maps->end() && it->parameter.lo <= query.hi; ++it) {
            cancellationPoint();
            const AffineUVSpan &map = *it;
            const double lo = std::max(query.lo, map.parameter.lo), hi = std::min(query.hi, map.parameter.hi);
            if (lo > hi)
                continue;
            if (++queryVisits > 200000)
                return inf;
            // The subtraction is performed in the ORIGINAL query parameter.
            // No v(u) slope is formed, including for almost vertical UV paths.
            const I va = affineCoordinate(map, 1, query.lo), vb = affineCoordinate(map, 1, query.hi);
            VP adjusted;
            for (int pole = 0; pole < 4; ++pole) {
                const I v = va + (vb - va) * (I(pole) / I(3));
                for (int axis = 0; axis < 3; ++axis)
                    adjusted[axis].push_back(I(poles[pole][axis]) - v * direction[axis]);
            }
            if (lo == hi || constantU(map)) {
                const I argument = affineCoordinate(map, 0, lo);
                const auto pointFirst = std::lower_bound(source->spans.begin(), source->spans.end(), argument.lo,
                    [](const Span &span, double value) { return span.domain.hi < value; });
                const auto pointLast = std::upper_bound(pointFirst, source->spans.end(), argument.hi,
                    [](double value, const Span &span) { return value < span.domain.lo; });
                queryVisits += std::size_t(pointLast - pointFirst);
                if (queryVisits > 200000)
                    return inf;
                const V point = sourcePointEnclosure(*source, argument);
                const I a = (I(lo) - I(query.lo)) / (I(query.hi) - I(query.lo));
                const I b = (I(hi) - I(query.lo)) / (I(query.hi) - I(query.lo));
                VP residual;
                for (int axis = 0; axis < 3; ++axis)
                    residual[axis] = sum(P{point[axis]}, affineBezier(adjusted[axis], a, b), true);
                const double error = normUpper(residual);
                if (!std::isfinite(error))
                    return inf;
                worst = std::max(worst, error);
            } else {
                const I ua = affineCoordinate(map, 0, lo), ub = affineCoordinate(map, 0, hi);
                const Interval sourceQuery{std::max(source->range.lo, std::min(ua.lo, ub.lo)),
                                           std::min(source->range.hi, std::max(ua.hi, ub.hi))};
                if (!(sourceQuery.lo < sourceQuery.hi))
                    return inf;
                const auto sourceFirst = std::lower_bound(source->spans.begin(), source->spans.end(), sourceQuery.lo,
                    [](const Span &span, double value) { return span.domain.hi <= value; });
                const auto sourceLast = std::lower_bound(sourceFirst, source->spans.end(), sourceQuery.hi,
                    [](const Span &span, double value) { return span.domain.lo < value; });
                queryVisits += std::size_t(sourceLast - sourceFirst);
                if (queryVisits > 200000)
                    return inf;
                VP pulledBack;
                for (int axis = 0; axis < 3; ++axis)
                    pulledBack[axis] = affineBezier(adjusted[axis],
                        (affineInverseU(map, I(sourceQuery.lo)) - I(query.lo)) / (I(query.hi) - I(query.lo)),
                        (affineInverseU(map, I(sourceQuery.hi)) - I(query.lo)) / (I(query.hi) - I(query.lo)));
                const double error = positionOnOriginal(*source, sourceQuery, pulledBack);
                if (!std::isfinite(error))
                    return inf;
                worst = std::max(worst, error);
            }
            covered = true;
        }
        return covered ? worst : inf;
    };
    return result;
}

// Pullback onto an affine parameter image. Use convex de Casteljau for
// restrictions; a tiny outward overshoot uses the nearest endpoint form,
// never a clamp. The difference form at t near 1 otherwise amplifies the
// independent interval widths exponentially with the polynomial degree.
P offsetBezierImage(const P &coefficients, I first, I last) {
    if (first.lo >= 0 && last.hi <= 1 && first.hi < last.lo)
        return restrictP(coefficients, first, last);
    if (last.lo >= 0 && first.hi <= 1 && last.hi < first.lo) {
        P result = restrictP(coefficients, last, first);
        std::reverse(result.begin(), result.end());
        return result;
    }
    P result(coefficients.size());
    const int degree = int(coefficients.size()) - 1;
    for (int pole = 0; pole <= degree; ++pole) {
        P work = coefficients;
        for (int r = 1; r <= degree; ++r) {
            const I t = r <= degree - pole ? first : last;
            for (int j = 0; j <= degree - r; ++j) {
                if (t.lo >= 0 && t.hi <= 1)
                    work[j] = work[j] * (I(1) - t) + work[j + 1] * t;
                else if (t.lo > .5)
                    work[j] = work[j + 1] + (work[j] - work[j + 1]) * (I(1) - t);
                else
                    work[j] = work[j] + (work[j + 1] - work[j]) * t;
            }
        }
        result[pole] = work.front();
    }
    return result;
}

// The positional edge and the generator of the normal are independent:
// a tolerant fin is not an authorization to replace one with the other.
void requireOriginalDomain(const CurvePtr<3> &curve, const Interval &requested) {
    const Curve<3> *basis = curve.get();
    while (basis) {
        cancellationPoint();
        const Interval natural = basis->domain();
        if ((std::isfinite(natural.lo) && requested.lo < natural.lo)
            || (std::isfinite(natural.hi) && requested.hi > natural.hi))
            throw std::domain_error("fit bordo estruso: intervallo esterno alla sorgente originale");
        if (basis->type() == CurveType::Trimmed)
            basis = static_cast<const TrimmedCurve<3> *>(basis)->basis().get();
        else if (basis->type() == CurveType::Transformed)
            basis = static_cast<const TransformedCurve *>(basis)->basis().get();
        else break;
    }
}
std::vector<AffineUVSpan> edgeOffsetUV(const CurvePtr<2> &curve, const Interval &requested) {
    const Curve<2> *basis = curve.get();
    while (basis && basis->type() == CurveType::Trimmed) {
        const auto natural = basis->domain();
        if (requested.lo < natural.lo || requested.hi > natural.hi)
            throw std::domain_error("fit bordo estruso: intervallo esterno al trim UV");
        basis = static_cast<const TrimmedCurve<2> *>(basis)->basis().get();
    }
    if (!basis) throw std::domain_error("fit bordo estruso: curva UV assente");
    if (basis->type() == CurveType::Line) {
        const auto &line = static_cast<const Line<2> &>(*basis);
        if (!isFinite(line.origin()) || !isFinite(line.direction()))
            throw std::domain_error("fit bordo estruso: retta UV non finita");
        return {{requested, {}, line.origin(), line.direction(), true}};
    }
    if (basis->type() != CurveType::BSpline) return {};
    const auto &spline = static_cast<const BSplineCurve<2> &>(*basis);
    if (spline.degree() != 1) return {};
    if (spline.poleCount() > 100000)
        throw std::domain_error("fit bordo estruso: budget poli UV esaurito");
    if (requested.lo < spline.domain().lo || requested.hi > spline.domain().hi)
        throw std::domain_error("fit bordo estruso: dominio UV non valido");
    for (int k = 0; k < spline.poleCount(); ++k) {
        cancellationPoint();
        if (!isFinite(spline.poles()[k]) || !std::isfinite(spline.weight(k)) || !(spline.weight(k) > 0))
            throw std::domain_error("fit bordo estruso: poli o pesi UV non validi");
    }
    std::vector<AffineUVSpan> spans;
    double next = requested.lo;
    for (int k = 1; k < spline.poleCount(); ++k) {
        const Interval anchor{spline.knots()[k], spline.knots()[k + 1]};
        if (!(anchor.lo < anchor.hi) || anchor.hi <= requested.lo || anchor.lo >= requested.hi) continue;
        if (spline.weight(k - 1) != spline.weight(k)) return {};
        const Interval active{std::max(requested.lo, anchor.lo), std::min(requested.hi, anchor.hi)};
        if (active.lo != next) throw std::domain_error("fit bordo estruso: copertura UV incompleta");
        next = active.hi;
        spans.push_back({active, anchor, spline.poles()[k - 1], spline.poles()[k], false});
    }
    if (next != requested.hi) throw std::domain_error("fit bordo estruso: copertura UV incompleta");
    return spans;
}
SurfaceCurveFitData edgeOffsetFactory(const CurvePtr<3> &edge, const SurfacePtr &surface,
                                      const CurvePtr<2> &pcurve, const Interval &requested, double distance) {
    cancellationPoint();
    if (!edge || !surface || !pcurve || !requested.isFinite() || !(requested.lo < requested.hi)
        || !std::isfinite(requested.length()) || !std::isfinite(distance) || distance == 0)
        throw std::domain_error("fit bordo estruso: sorgenti, intervallo o distanza non validi");
    if (surface->type() != SurfaceType::Extrusion) return {};
    const auto &extrusion = static_cast<const ExtrusionSurface &>(*surface);
    if (!positionSourceSupported(edge) || !positionSourceSupported(extrusion.curve())) return {};
    auto maps = std::make_shared<std::vector<AffineUVSpan>>(edgeOffsetUV(pcurve, requested));
    if (maps->empty()) return {};
    if (!isFinite(extrusion.direction())) throw std::domain_error("fit bordo estruso: direzione non finita");
    Interval image{inf, -inf};
    for (const auto &map : *maps) for (double t : {map.parameter.lo, map.parameter.hi}) {
        const I u = affineCoordinate(map, 0, t), v = affineCoordinate(map, 1, t);
        if (!finite(u) || !finite(v) || u.lo < surface->uDomain().lo || u.hi > surface->uDomain().hi
            || v.lo < surface->vDomain().lo || v.hi > surface->vDomain().hi)
            throw std::domain_error("fit bordo estruso: UV fuori dominio naturale o non risolte");
        image.lo = std::min(image.lo, u.lo);
        image.hi = std::max(image.hi, u.hi);
    }
    requireOriginalDomain(edge, requested);
    requireOriginalDomain(extrusion.curve(), image);
    auto positions = prepareSource(edge, requested, true);
    Interval generatorRange = extrusion.curve()->domain();
    if (!generatorRange.isFinite()) {
        generatorRange = image;
        if (!(generatorRange.lo < generatorRange.hi)) {
            const double padding = std::max(1., std::abs(image.lo) * 8 * kMachineEpsilon);
            generatorRange = {image.lo - padding, image.hi + padding};
        }
    }
    auto generator = prepareSource(extrusion.curve(), generatorRange, true);
    // One operation owns both original sources, normal/tangent numerators
    // and UV anchors. Charge their combined storage before allocating the
    // extra polynomial arrays, rather than granting each source a full cap.
    std::size_t coefficients = maps->size() * 8;
    const auto account = [&](const Source &source, bool normals) {
        for (const auto &span : source.spans) {
            cancellationPoint();
            std::size_t count = span.w.size();
            for (const auto &axis : span.h) {
                count += axis.size();
                for (I value : axis) if (!finite(value))
                    throw std::domain_error("fit bordo estruso: coefficienti originali non finiti");
            }
            for (I value : span.w) if (!finite(value))
                throw std::domain_error("fit bordo estruso: pesi originali non finiti");
            // Six vector coordinate polynomials: three tangent and three
            // normal; each has at most twice the original pole count.
            if (normals) count += 12 * span.w.size();
            if (count > 2000000 || coefficients > 2000000 - count)
                throw std::domain_error("fit bordo estruso: budget complessivo coefficienti esaurito");
            coefficients += count;
        }
    };
    account(*positions, false);
    account(*generator, true);
    const VP axis{{P{I(extrusion.direction().x())}, P{I(extrusion.direction().y())}, P{I(extrusion.direction().z())}}};
    auto tangents = std::make_shared<std::vector<VP>>();
    for (auto &span : generator->spans) {
        cancellationPoint();
        VP tangent;
        for (int k = 0; k < 3; ++k)
            tangent[k] = span.constantWeight ? derivative(span.h[k])
                : sum(product(derivative(span.h[k]), span.w), product(span.h[k], derivative(span.w)), true);
        span.a = cross(tangent, axis);
        tangents->push_back(std::move(tangent));
    }
    SurfaceCurveFitData result;
    result.breaks = edge->breakpoints(requested);
    for (double value : result.breaks) if (!std::isfinite(value))
        throw std::domain_error("fit bordo estruso: nodi sorgente non finiti");
    std::size_t visits = 0;
    for (const auto &map : *maps) {
        cancellationPoint();
        if (++visits > 200000 || result.breaks.size() > 200000 - 2)
            throw std::domain_error("fit bordo estruso: budget eventi esaurito");
        result.breaks.push_back(map.parameter.lo);
        result.breaks.push_back(map.parameter.hi);
        if (constantU(map)) continue;
        const I first = affineCoordinate(map, 0, map.parameter.lo), last = affineCoordinate(map, 0, map.parameter.hi);
        const double minU = std::min(first.lo, last.lo), maxU = std::max(first.hi, last.hi);
        auto begin = std::lower_bound(generator->spans.begin(), generator->spans.end(), minU,
            [](const Span &span, double value) { return span.domain.lo < value; });
        for (auto it = begin; it != generator->spans.end() && it->domain.lo <= maxU; ++it) {
            cancellationPoint();
            if (++visits > 200000 || result.breaks.size() >= 200000)
                throw std::domain_error("fit bordo estruso: budget eventi esaurito");
            const I t = affineInverseU(map, I(it->domain.lo));
            if (!finite(t)) throw std::domain_error("fit bordo estruso: preimmagine non risolta");
            const double hint = .5 * t.lo + .5 * t.hi;
            if (hint > map.parameter.lo && hint < map.parameter.hi) result.breaks.push_back(hint);
        }
    }
    std::sort(result.breaks.begin(), result.breaks.end());
    result.breaks.erase(std::unique(result.breaks.begin(), result.breaks.end()), result.breaks.end());
    const double angular = angularResolution();
    const double directionNorm = norm(extrusion.direction());
    result.bound = [positions, generator, tangents, maps, requested, distance, angular, directionNorm]
        (const Interval &query, const std::array<Vec3, 4> &poles) {
        cancellationPoint();
        if (!query.isFinite() || !(query.lo < query.hi) || !std::isfinite(query.length())
            || query.lo < requested.lo || query.hi > requested.hi) return inf;
        for (const auto &pole : poles) if (!isFinite(pole)) return inf;
        double worst = 0;
        bool covered = false;
        std::size_t visits = 0;
        auto mapFirst = std::lower_bound(maps->begin(), maps->end(), query.lo,
            [](const AffineUVSpan &map, double value) { return map.parameter.hi < value; });
        for (auto mapIt = mapFirst; mapIt != maps->end() && mapIt->parameter.lo <= query.hi; ++mapIt) {
            cancellationPoint();
            if (++visits > 200000) return inf;
            const auto &map = *mapIt;
            const double mapLo = std::max(query.lo, map.parameter.lo), mapHi = std::min(query.hi, map.parameter.hi);
            auto positionFirst = std::lower_bound(positions->spans.begin(), positions->spans.end(), mapLo,
                [](const Span &span, double value) { return span.domain.hi < value; });
            for (auto positionIt = positionFirst; positionIt != positions->spans.end() && positionIt->domain.lo <= mapHi; ++positionIt) {
                cancellationPoint();
                if (++visits > 200000) return inf;
                const auto &position = *positionIt;
                const double edgeLo = std::max(mapLo, position.domain.lo), edgeHi = std::min(mapHi, position.domain.hi);
                const I firstU = affineCoordinate(map, 0, edgeLo), lastU = affineCoordinate(map, 0, edgeHi);
                if (!finite(firstU) || !finite(lastU)) return inf;
                const double minU = std::min(firstU.lo, lastU.lo), maxU = std::max(firstU.hi, lastU.hi);
                bool generatorCovered = false;
                auto normalFirst = std::lower_bound(generator->spans.begin(), generator->spans.end(), minU,
                    [](const Span &span, double value) { return span.domain.hi < value; });
                for (auto normalIt = normalFirst; normalIt != generator->spans.end() && normalIt->domain.lo <= maxU; ++normalIt) {
                    cancellationPoint();
                    if (++visits > 200000) return inf;
                    const std::size_t n = std::size_t(normalIt - generator->spans.begin());
                    const auto &normalSource = *normalIt;
                    double lo = edgeLo, hi = edgeHi;
                    if (!constantU(map)) {
                        const I a = affineInverseU(map, I(normalSource.domain.lo));
                        const I b = affineInverseU(map, I(normalSource.domain.hi));
                        if (!finite(a) || !finite(b)) return inf;
                        lo = std::max(lo, std::min(a.lo, b.lo));
                        hi = std::min(hi, std::max(a.hi, b.hi));
                    }
                    if (lo > hi) continue;
                    const I u0 = affineCoordinate(map, 0, lo), u1 = affineCoordinate(map, 0, hi);
                    const I g0 = (u0 - I(normalSource.domain.lo)) / (I(normalSource.domain.hi) - I(normalSource.domain.lo));
                    const I g1 = (u1 - I(normalSource.domain.lo)) / (I(normalSource.domain.hi) - I(normalSource.domain.lo));
                    const I e0 = (I(lo) - I(position.domain.lo)) / (I(position.domain.hi) - I(position.domain.lo));
                    const I e1 = (I(hi) - I(position.domain.lo)) / (I(position.domain.hi) - I(position.domain.lo));
                    const I q0 = (I(lo) - I(query.lo)) / (I(query.hi) - I(query.lo));
                    const I q1 = (I(hi) - I(query.lo)) / (I(query.hi) - I(query.lo));
                    const P w = position.constantWeight ? P{I(1)} : offsetBezierImage(position.w, e0, e1);
                    const P gw = normalSource.constantWeight ? P{I(1)} : offsetBezierImage(normalSource.w, g0, g1);
                    const I weight = range(w), generatorWeight = range(gw);
                    if (!(weight.lo > 0) || !(generatorWeight.lo > 0)) return inf;
                    VP normal, tangent, j;
                    for (int k = 0; k < 3; ++k) {
                        normal[k] = offsetBezierImage(normalSource.a[k], g0, g1);
                        tangent[k] = offsetBezierImage((*tangents)[n][k], g0, g1);
                        P candidate;
                        for (const auto &pole : poles) candidate.push_back(I(pole[k]));
                        j[k] = sum(offsetBezierImage(position.h[k], e0, e1), product(offsetBezierImage(candidate, q0, q1), w), true);
                    }
                    const double normalLower = normLower(normal);
                    if (!(normalLower > 0)) return inf;
                    // Surface::normal must stay on its regular branch. Its
                    // singular normalAt fallback is deliberately not certified.
                    const I spanLength = I(normalSource.domain.hi) - I(normalSource.domain.lo);
                    const I minimum = I(normalLower) / (I(generatorWeight.hi) * I(generatorWeight.hi) * spanLength);
                    const I speed = I(normUpper(tangent)) / (I(generatorWeight.lo) * I(generatorWeight.lo) * spanLength);
                    const I scale(std::max(directionNorm, speed.hi));
                    const I threshold = I(angular) * scale * scale;
                    if (!finite(minimum) || !finite(threshold) || !(minimum.lo > threshold.hi)) return inf;
                    const P sign = scaled(dot(j, normal), I(distance));
                    if (!(range(sign).hi < 0)) return inf;
                    const P radial = sum(dot(j, j), scaled(product(w, w), I(distance) * I(distance)), true);
                    const I r = range(radial);
                    const I perpendicular = I(normUpper(cross(j, normal))) / (I(weight.lo) * I(normalLower));
                    const I parallel = I(std::max(std::abs(r.lo), std::abs(r.hi))) / (I(weight.lo) * I(weight.lo));
                    const I error = perpendicular + (parallel + perpendicular * perpendicular) / I(std::abs(distance));
                    if (!finite(error)) return inf;
                    worst = std::max(worst, error.hi);
                    generatorCovered = true;
                }
                if (!generatorCovered) return inf;
                covered = true;
            }
        }
        return covered ? worst : inf;
    };
    return result;
}

} // namespace
std::optional<SurfaceParameterBounds> surfaceParameterBounds(const SurfacePtr &surface) {
    return parameterBounds(surface);
}
SurfaceCurveFitData extrusionAffineCompositionErrorBound(const SurfacePtr &surface,
                                                         const std::vector<AffineUVSpan> &spans,
                                                         const Interval &range) {
    return extrusionAffineFactory(surface, spans, range);
}
SurfaceCurveFitData surfaceCompositionErrorBound(const SurfacePtr &surface, const CurvePtr<2> &pcurve,
                                                 const Interval &range) {
    auto result = compositionFactory(surface, pcurve, range);
    return result.bound ? result : affineSurfaceCompositionErrorBound(surface, pcurve, range);
}
CurveFitErrorBound curvePositionErrorBound(const std::vector<CurveFitSourceSpan> &spans) {
    return positionFactory<std::array<Vec3, 4>>(spans);
}
double bezierPositionErrorBound(const CurveFitSourceSpan &source, const std::vector<Vec3> &poles) {
    if (poles.size() < 2 || poles.size() > 10)
        return inf;
    const auto bound = positionFactory<std::vector<Vec3>>({source});
    return bound ? bound(source.fitRange, poles) : inf;
}
CurveFitErrorBound planeProjectionErrorBound(const Curve<3> &source,const Interval &range,const Plane &plane,
                                              const Vec3 &direction) {
    return planeProjectionFactory(source,range,plane,direction);
}
SurfaceCurveFitData extrusionEdgeOffsetErrorBound(const CurvePtr<3> &edge, const SurfacePtr &surface,
                                                  const CurvePtr<2> &pcurve, const Interval &range,
                                                  double signedDistance) {
    return edgeOffsetFactory(edge, surface, pcurve, range, signedDistance);
}
PlaneSharedRationalBasis planeSharedRationalBasis(const CurvePtr<3> &edge, const Interval &range) {
    if (!range.isFinite() || !(range.lo < range.hi) || !std::isfinite(range.length()))
        return {};
    PlaneSharedRationalBasis result;
    const Curve<3> *curve = edge.get();
    constexpr std::size_t maxWrappers = 32;
    for (std::size_t depth = 0; curve && depth <= maxWrappers; ++depth) {
        cancellationPoint();
        if (const auto *trim = dynamic_cast<const TrimmedCurve<3> *>(curve)) {
            const auto domain = trim->domain();
            if (!(domain.lo <= range.lo && range.hi <= domain.hi)) return {};
            curve = trim->basis().get();
        } else if (const auto *instance = dynamic_cast<const TransformedCurve *>(curve)) {
            result.transforms.push_back(instance->transform());
            curve = instance->basis().get();
        } else {
            result.spline = dynamic_cast<const BSplineCurve<3> *>(curve);
            if (!result.spline || !result.spline->isRational()) return {};
            const auto domain = result.spline->domain();
            return domain.lo <= range.lo && range.hi <= domain.hi ? result : PlaneSharedRationalBasis{};
        }
    }
    return {};
}
PlaneSharedBasisBounds planeSharedBasisBounds(const CurvePtr<3> &edge, const SurfacePtr &surface,
                                              const CurvePtr<2> &pcurve, const Interval &range) {
    cancellationPoint();
    const PlaneSharedBasisBounds unresolved{inf, inf};
    const auto basis = planeSharedRationalBasis(edge, range);
    const auto *e = basis.spline;
    const auto *q = dynamic_cast<const BSplineCurve<2> *>(pcurve.get());
    const auto *plane = dynamic_cast<const Plane *>(surface.get());
    if (!e || !q || !plane || e->degree() != q->degree()
        || e->knots() != q->knots() || e->weights() != q->weights())
        return unresolved;
    const auto &frame = plane->frame();
    const V o = vec(frame.origin()), x = vec(frame.xDir()), y = vec(frame.yDir());
    const V n{x[1]*y[2]-x[2]*y[1], x[2]*y[0]-x[0]*y[2], x[0]*y[1]-x[1]*y[0]};
    I n2;
    for (int axis = 0; axis < 3; ++axis) n2 = n2 + n[axis]*n[axis];
    if (!finite(n2) || !(n2.lo > 0)) return unresolved;
    PlaneSharedBasisBounds bounds{0, 0};
    for (int k = 0; k < e->poleCount(); ++k) {
        cancellationPoint();
        // Il supporto della k-esima base e' [U_k,U_{k+p+1}].
        // Si conservano anche i contatti con gli estremi del ritaglio.
        if (e->knots()[k + e->degree() + 1] < range.lo || e->knots()[k] > range.hi) continue;
        V pole = vec(e->poles()[k]);
        for (auto transform = basis.transforms.rbegin(); transform != basis.transforms.rend(); ++transform) {
            cancellationPoint();
            V posed = vec(transform->translationPart());
            for (int row = 0; row < 3; ++row)
                for (int col = 0; col < 3; ++col)
                    posed[row] = posed[row] + pole[col] * I(transform->matrix(row, col));
            pole = posed;
        }
        const Vec2 uv = q->poles()[k];
        I height;
        V residual;
        for (int axis = 0; axis < 3; ++axis) {
            const I delta = pole[axis] - o[axis];
            height = height + n[axis]*delta;
            residual[axis] = x[axis]*I(uv.x()) + y[axis]*I(uv.y()) - delta;
        }
        const V projected = add(residual, mul(n, height/n2));
        // Both errors are convex combinations of their control residuals.
        // The same positive rational basis is used on both sides.
        bounds.projection = std::max(bounds.projection, normUpper(projected));
        bounds.residual = std::max(bounds.residual, normUpper(residual));
    }
    return bounds;
}

PlanePCurveFitData planePCurveErrorBound(const CurvePtr<3> &edge, const SurfacePtr &surface,
                                        const Interval &requested) {
    cancellationPoint();
    if (!edge || !surface || !requested.isFinite() || !(requested.lo < requested.hi)
        || !std::isfinite(requested.length()))
        throw std::domain_error("fit UV piano: sorgente o dominio non valido");
    if (surface->type() != SurfaceType::Plane) return {};
    auto data = prepareSource(edge, requested, true);
    if (!data) return {};
    const Curve<3> *wrapper = edge.get();
    while (wrapper->type() == CurveType::Trimmed || wrapper->type() == CurveType::Transformed) {
        cancellationPoint();
        const auto domain = wrapper->domain();
        if ((std::isfinite(domain.lo) && requested.lo < domain.lo)
            || (std::isfinite(domain.hi) && requested.hi > domain.hi))
            throw std::domain_error("fit UV piano: intervallo esterno alla sorgente");
        wrapper = wrapper->type() == CurveType::Trimmed ? static_cast<const TrimmedCurve<3> *>(wrapper)->basis().get()
                                                       : static_cast<const TransformedCurve *>(wrapper)->basis().get();
    }
    const auto &f = static_cast<const Plane &>(*surface).frame();
    for (int k = 0; k < 3; ++k)
        if (!std::isfinite(f.origin()[k]) || !std::isfinite(f.xDir()[k]) || !std::isfinite(f.yDir()[k]))
            throw std::domain_error("fit UV piano: assi non finiti");
    const V origin = vec(f.origin()), x = vec(f.xDir()), y = vec(f.yDir());
    const V normal{x[1]*y[2]-x[2]*y[1], x[2]*y[0]-x[0]*y[2], x[0]*y[1]-x[1]*y[0]};
    I n2;
    for (int k=0;k<3;++k) n2=n2+normal[k]*normal[k];
    if (!finite(n2) || !(n2.lo>0)) throw std::domain_error("fit UV piano: supporto singolare o non risolto");
    // Original and projected snapshots together retain at most the existing
    // two-million scalar interval budget; temporary work is per span.
    std::size_t retained=0;
    for (const auto &span:data->spans) {
        cancellationPoint();
        const std::size_t count=span.w.size()+span.h[0].size()+span.h[1].size()+span.h[2].size();
        if(count>1000000 || retained>2000000-2*count)
            throw std::domain_error("fit UV piano: budget coefficienti esaurito");
        retained+=2*count;
    }
    auto projected=std::make_shared<Source>(*data);
    PlanePCurveFitData result;
    for (std::size_t i=0;i<data->spans.size();++i) {
        cancellationPoint();
        const auto &span=data->spans[i];
        P distance{I(0)};
        for (int k=0;k<3;++k) {
            for (I c:span.h[k]) if (!finite(c)) throw std::domain_error("fit UV piano: coefficienti non finiti");
            distance=sum(distance,scaled(sum(span.h[k],scaled(span.w,origin[k]),true),normal[k]));
        }
        for (int k=0;k<3;++k)
            projected->spans[i].h[k]=sum(span.h[k],scaled(distance,normal[k]/n2),true);
        if (span.domain.lo>requested.lo) result.breaks.push_back(span.domain.lo);
        if (span.domain.hi<requested.hi) result.breaks.push_back(span.domain.hi);
    }
    auto oracle=[origin,x,y,requested](std::shared_ptr<Source> source) -> CurveFitErrorBound {
        return [origin,x,y,requested,source](const Interval &query,const std::array<Vec3,4> &poles) {
            cancellationPoint();
            if (!query.isFinite() || !(query.lo<query.hi) || query.lo<requested.lo || query.hi>requested.hi) return inf;
            VP lifted;
            for (const Vec3 &p:poles) {
                if (!std::isfinite(p.x()) || !std::isfinite(p.y()) || !std::isfinite(p.z())) return inf;
                for(int k=0;k<3;++k) lifted[k].push_back(origin[k]+x[k]*I(p.x())+y[k]*I(p.y()));
            }
            return positionOnOriginal(*source,query,lifted);
        };
    };
    result.projection=oracle(projected);
    result.residual=oracle(data);
    return result;
}
CurveFitErrorBound extrusionOffsetErrorBound(const CurvePtr<3> &c, const Interval &r, double d, const Vec3 &direction) {
    return make(c, r, d, {}, direction, false);
}
CurveFitErrorBound revolutionOffsetErrorBound(const CurvePtr<3> &c, const Interval &r, double d, const Vec3 &o,
                                              const Vec3 &a) {
    return make(c, r, d, o, a, true);
}
} // namespace ForgeCad::Kernel::detail

#include "fk_cap_sector.h"
#include "fk_cap_offset.h"
#include "fk_precision.h"
#include "fk_intersect.h"
#include "fk_cancel.h"
#include "fk_surface_bound_math.h"
#include <cmath>
#include <stdexcept>

namespace ForgeCad::Kernel {

namespace {
// Pezza omogenea locale. Gli intervalli includono l'arrotondamento
// di differenze, divisioni e suddivisioni a partire dai poli Bezier.
using namespace detail::surface_bounds;
using H = std::array<I, 4>;
using V = std::array<I, 3>;

I square(I x) {
    I q = x * x;
    if (x.lo <= 0. && x.hi >= 0.) q.lo = 0.;
    return q;
}
I scalar(const V &a, const V &b) {
    I sum;
    for (int k = 0; k < 3; ++k)
        sum = sum + (&a == &b ? square(a[k]) : a[k] * b[k]);
    return sum;
}

// Il certificato usa lo stesso riferimento per tutte le pezze.
// Gli assi sono costruiti per intervalli: anche una rotazione con
// arrotondamento non deve far sottostimare la curvatura.
struct Axes {
    V a, b, c;
    bool valid = false;
    static V unit(V x) {
        const auto n = scalar(x, x);
        if (!finite(n) || n.lo <= 0.) return {};
        const auto len = outward(std::sqrt(n.lo), std::sqrt(n.hi));
        for (auto &component : x)
            component = component / len;
        return x;
    }
    static V wedge(const V &x, const V &y) {
        V z;
        for (int k = 0; k < 3; ++k) {
            const int i = (k + 1) % 3, j = (k + 2) % 3;
            z[k] = x[i] * y[j] - x[j] * y[i];
        }
        return z;
    }
    explicit Axes(const BSplineSurface &s) {
        const auto x = s.pole(s.uPoleCount() - 1, 0) - s.pole(0, 0);
        const auto y = s.pole(0, s.vPoleCount() - 1) - s.pole(0, 0);
        a = unit({I(x.x()), I(x.y()), I(x.z())});
        c = unit(wedge(a, {I(y.x()), I(y.y()), I(y.z())}));
        b = wedge(c, a);
        valid = scalar(b, b).lo > 0.;
    }
};

struct Net {
    int m, n;
    std::vector<H> poles;
    Net(int rows, int cols) : m(rows), n(cols), poles(std::size_t(m) * n) {}
    H &at(int i, int j) { return poles[i * n + j]; }
    explicit Net(const BSplineSurface &s, const Axes *frame = nullptr) : Net(s.uPoleCount(), s.vPoleCount()) {
        const auto origin = s.pole(0, 0);
        for (int i = 0; i < m; ++i)
            for (int j = 0; j < n; ++j) {
                auto &a = at(i, j);
                a[3] = I(s.weight(i, j));
                auto p = s.pole(i, j);
                V local;
                for (int k = 0; k < 3; ++k)
                    local[k] = (I(p[k]) - I(origin[k])) * a[3];
                if (frame && frame->valid) local = {scalar(local, frame->a), scalar(local, frame->b), scalar(local, frame->c)};
                for (int k = 0; k < 3; ++k)
                    a[k] = local[k];
            }
    }
    H hull() const {
        H box = poles.front();
        for (const auto &a : poles)
            for (int k = 0; k < 4; ++k) {
                box[k].lo = std::min(box[k].lo, a[k].lo);
                box[k].hi = std::max(box[k].hi, a[k].hi);
            }
        return box;
    }
    Net derivative(bool u) const {
        if ((u ? m : n) == 1) return Net(1, 1);
        Net d(m - u, n - !u);
        for (int i = 0; i < d.m; ++i)
            for (int j = 0; j < d.n; ++j)
                for (int k = 0; k < 4; ++k)
                    d.at(i, j)[k] = (poles[(i + u) * n + j + !u][k] - poles[i * n + j][k]) * I((u ? m : n) - 1);
        return d;
    }
    void split(bool u, Net &left, Net &right) const {
        const int dim = u ? m : n;
        std::vector<H> row(dim);
        for (int j = 0; j < (u ? n : m); ++j) {
            auto index = [&](int i) { return u ? i * n + j : j * n + i; };
            for (int i = 0; i < dim; ++i)
                row[i] = poles[index(i)];
            for (int r = 0; r < dim; ++r) {
                left.poles[index(r)] = row.front();
                right.poles[index(dim - 1 - r)] = row[dim - 1 - r];
                for (int i = 1; i < dim - r; ++i)
                    for (int k = 0; k < 4; ++k)
                        row[i - 1][k] = (row[i - 1][k] + row[i][k]) * I(.5);
            }
        }
    }
};

// Derivate rispetto ai parametri normalizzati della sottocella.
// Il segno dei minori non dipende dalla scala dei due parametri.
struct Bounds {
    V normal;
    I minor, det;
    bool regular = false;
    Bounds(const Net &piece, double d) {
        const auto a = piece.hull();
        if (!(a[3].lo > 0.)) return;
        const auto du = piece.derivative(true), dv = piece.derivative(false);
        const auto b = du.hull(), c = dv.hull();
        V p, u, v, w;
        for (int k = 0; k < 3; ++k) {
            p[k] = a[k] / a[3];
            u[k] = (b[k] - p[k] * b[3]) / a[3];
            v[k] = (c[k] - p[k] * c[3]) / a[3];
        }
        for (int k = 0; k < 3; ++k) {
            const int i = (k + 1) % 3, j = (k + 2) % 3;
            w[k] = u[i] * v[j] - u[j] * v[i];
        }
        const I area = scalar(w, w);
        if (!finite(area) || !(area.lo > 0.)) return;
        const I length = outward(std::sqrt(area.lo), std::sqrt(area.hi));
        for (int k = 0; k < 3; ++k)
            normal[k] = w[k] / length;
        regular = true;
        // I - d II definita positiva equivale a 1-d*k_i > 0
        // su entrambe le direzioni principali, anche a metrica obliqua.
        auto form = [&](const V &x, const V &y, const H &h) {
            V second;
            // I termini della regola del quoziente lungo Su e Sv
            // hanno prodotto scalare nullo con la normale.
            for (int k = 0; k < 3; ++k)
                second[k] = (h[k] - p[k] * h[3]) / a[3];
            return scalar(x, y) - I(d) * scalar(second, normal);
        };
        minor = form(u, u, du.derivative(true).hull());
        const I mixed = form(u, v, du.derivative(false).hull());
        det = minor * form(v, v, dv.derivative(false).hull()) - square(mixed);
    }
};

bool certify(const Net &net, double d, int depth, int &remaining) {
    cancellationPoint();
    if (--remaining < 0) return false;
    const Bounds b(net, d);
    if (b.regular && finite(b.minor) && finite(b.det)) {
        if (b.minor.lo > 0. && b.det.lo > 0.) return true;
        if (b.minor.hi <= 0. || b.det.hi <= 0.) return false;
    }
    if (!depth) return false;
    Net left(net.m, net.n), right(net.m, net.n);
    net.split(depth % 2 == 0, left, right);
    return certify(left, d, depth - 1, remaining) && certify(right, d, depth - 1, remaining);
}
Box freeBounds(const BSplineSurface &patch, double d) {
    Box result;
    for (int i = 0; i < patch.uPoleCount(); ++i)
        for (int j = 0; j < patch.vPoleCount(); ++j)
            result.add(patch.pole(i, j));
    if (patch.uPoleCount() != patch.uDegree() + 1 || patch.vPoleCount() != patch.vDegree() + 1) return result.padded(std::abs(d));
    const Bounds b(Net(patch), d);
    if (!b.regular) return result.padded(std::abs(d));
    for (int k = 0; k < 3; ++k) {
        const I extent = I(result.lo[k], result.hi[k]) + I(d) * b.normal[k];
        result.lo[k] = extent.lo;
        result.hi[k] = extent.hi;
    }
    return result;
}
} // namespace

SurfacePtr CapOffsetSurface::fromSpline(BSplineSurfacePtr basis, double d) {
    try {
        return std::make_shared<CapOffsetSurface>(basis, d);
    } catch (const std::domain_error &) {
        return std::make_shared<CapOffsetSurface>(std::move(basis), d, Kind::Freeform);
    }
}

CapOffsetSurface::CapOffsetSurface(BSplineSurfacePtr basis, double d, Kind kind) : basis_(std::move(basis)), offset_(d), kind_(kind) {
    if (kind_ == Kind::Freeform) {
        if (!basis_ || !std::isfinite(d) || basis_->isUPeriodic() || basis_->isVPeriodic())
            throw std::domain_error("parallela: serve una base NURBS non periodica e una distanza finita");
        // Il limite di lavoro va applicato prima di allocare la cache
        // delle pezze, anche quando si rilegge una base esterna.
        const auto nu = basis_->uBreakpoints(basis_->uDomain()).size() - 1;
        const auto nv = basis_->vBreakpoints(basis_->vDomain()).size() - 1;
        if (!nu || !nv || nu > 32768 / nv ||
            std::size_t(basis_->uDegree() + 1) > 4000000 / nu / nv / std::size_t(basis_->vDegree() + 1))
            throw std::domain_error("parallela: troppe campate per certificare la curvatura");
        const auto lines = basis_->cachedSharpKnotLines();
        if (!lines->u.empty() || !lines->v.empty())
            throw std::domain_error("parallela: dividere la superficie lungo le discontinuità di tangente");
        const Axes frame(*basis_);
        int budget = 32768;
        const auto patches = basis_->cachedBezierPatches();
        for (const auto &patch : *patches)
            if (!certify(Net(patch, &frame), d, 24, budget))
                throw std::domain_error("parallela: impossibile garantire una parete regolare su tutta la superficie");
        return;
    }

    auto require = [](bool ok) {
        if (!ok) throw std::domain_error("calotta: base incompatibile con la superficie parallela");
    };
    require(basis_ && std::isfinite(d));
    const auto &b = *basis_;
    // Il rifilo può aver prolungato la campata di pochi ulp oltre il
    // quadrato delle tre SP-curve. Il dominio utile resta [0,1]^2.
    for (auto range : {b.uDomain(), b.vDomain()})
        require(std::abs(range.lo) <= angularResolution() && std::abs(range.hi - 1.) <= angularResolution());
    require(b.uDegree() == 2 && b.vDegree() == 2 && !b.isUPeriodic() && !b.isVPeriodic() &&
            b.uPoleCount() == 3 && b.vPoleCount() == 3);
    // Una sola campata non basta. Senza nodi tripli agli estremi i
    // nove poli non sono i coefficienti di Bernstein della calotta.
    for (const auto *knots : {&b.uKnots(), &b.vKnots()})
        require((*knots)[0] == (*knots)[2] && (*knots)[3] == (*knots)[5]);
    const double eps = linearResolution(), w = b.weight(0, 1);
    require(w > 0. && w < 1.);
    const double s = 2. * w * w - 1., c = 2. * w * std::sqrt(1. - w * w);
    const Vec3 origin = detail::CapSector::center(b);
    const double rho = distance(origin, b.pole(0, 0));
    require(rho > eps);
    const Vec3 x = normalized(b.pole(0, 0) - origin), y = normalized(b.pole(2, 0) - origin);
    const detail::CapSector sector(x,y);
    const auto normal = normalized(cross(x, y));
    const double height = dot(normal, b.pole(0, 2) - origin);
    const double sign = height > 0. ? 1. : -1.;
    const Vec3 z = sign * normal;
    const double r = std::abs(height) / (1. - s), delta = rho - r * c, mid = delta + r * (1. - s) / c;
    require(r > eps && mid > std::max(0., sector.length * delta) + eps);
    for (int i = 0; i < 3; ++i) {
        const auto radial = i == 0 ? x : i == 1 ? sector.b : y;
        const double weight = i == 1 ? sector.weight : 1.;
        require(distance(b.pole(i, 0), origin + rho * radial) <= eps &&
                distance(b.pole(i, 1), origin + mid * radial + height * normal) <= eps &&
                distance(b.pole(i, 2), origin + delta * sector.b + height * normal) <= eps);
        for (int j = 0; j < 3; ++j) require(std::abs(b.weight(i, j) - weight * (j == 1 ? w : 1.)) <= angularResolution());
    }

    // Con n=(cos(phi),sin(phi)), e=sector.b, la sezione a latitudine q
    // ha centro delta*W*e e raggio B=r*cos(q)+delta*(1-W), con
    // W=(1-cos(q-a))/(1-s), s=sin(a). La normale uscente è parallela a
    // (r*cos(q)*n, r*sin(q)-delta*W'*(e.n-1)). Il fattore B si cancella:
    // al polo non serve mai dividere per una derivata nulla.
    const double drift = std::abs(delta) / (1. - s);
    const double k = (sector.length - 1.) * drift;
    const double length = r - k;
    // (1-W)/cos(q)=(c-s*cos(q)/(1+sin(q)))/(1-s).
    const double radialMin = r + std::min(0., delta) * (s < 0. ? 1. / c : c / (1. - s));
    const double t = -sign * d;
    // Nella base ortonormale parallelo-meridiano la forma di curvatura
    // è A*(1,-h) (1,-h)^T + diag(0,C). Maggiorare A, |h|, C su
    // tutto il dominio e verificare i minori principali di I-tK.
    require(length > eps && radialMin > eps);
    const double A = r / (radialMin * length), H = std::sqrt(sector.tangent2) * drift / length, C = r * (r + k * c) / (length * length * length);
    const auto positive = [t](double a, double h, double b) {
        return 1.-t*a>angularResolution() &&
               (1.-t*a)*(1.-t*b)-t*a*h*h>angularResolution();
    };
    // Se i massimi globali sono troppo pessimisti, si limita la
    // curvatura per intervalli di q e g = e.n-1.
    // L² = r² - 2*r*sin(q)*D*g + (D*g)², D=delta*sin(q-a)/(1-s).
    // Il termine misto contiene sqrt(|e|²-(1+g)²): non si può combinare
    // il suo massimo con la minima lunghezza alla bisettrice.
    const double latitude = std::asin(s), move = delta/(1.-s);
    int available = 8192;
    const auto regular = [&](const auto &self, double lo, double hi, double g0, double g1, int depth) -> bool {
        if (--available<0) return false;
        const double left=std::sin(lo-latitude), right=std::sin(hi-latitude);
        const double minD=drift*std::min(left,right);
        const double maxD=drift*(lo-latitude<=kHalfPi && hi-latitude>=kHalfPi ? 1. : std::max(left,right));
        const double z=delta<0. ? -std::sin(lo) : std::sin(hi);
        const double low=minD*g0, high=maxD*g1, nearest=std::clamp(r*z,low,high);
        const double L=std::max(length,std::sqrt(std::max(0.,r*r+nearest*(nearest-2.*r*z))));
        const auto radius = [&](double q) {
            return r+move*(c-s*std::cos(q)/(1.+std::sin(q)));
        };
        const double rho=std::max(radialMin,std::min(radius(lo),radius(hi)));
        const double mixed=maxD*std::sqrt(std::max(0.,sector.tangent2-2.*g0-g0*g0))/L;
        const double meridian=r*(r-move*c*(delta<0. ? g1 : g0))/(L*L*L);
        if (positive(r/(rho*L),mixed,meridian)) return true;
        if (depth>=32) return false;
        if (depth%2==0) {
            const double mid=.5*(lo+hi);
            return self(self,lo,mid,g0,g1,depth+1) && self(self,mid,hi,g0,g1,depth+1);
        }
        const double mid=.5*(g0+g1);
        return self(self,lo,hi,g0,mid,depth+1) && self(self,lo,hi,mid,g1,depth+1);
    };
    if (!(t>=0. && r-t>eps && (positive(A,H,C) || regular(regular,latitude,kHalfPi,0.,sector.length-1.,0))))
        throw std::domain_error("calotta: regolarità della superficie interna non garantita a questo spessore");

    // Numeratore biquadratico della normale, nei parametri razionali
    // originali. I denominatori sono positivi e spariscono nel versore.
    const double cx[] = {c, w * (1. - s) / c, 0.}, sy[] = {s, w, 1.};
    for (int i = 0; i < 3; ++i) {
        const double weight = i == 1 ? sector.weight : 1.;
        const auto radial = i == 0 ? x : i == 1 ? sector.b : y;
        for (int j = 0; j < 3; ++j) {
            const double move = i == 1 ? sector.tangent2 * delta * (sy[j] * c - cx[j] * s) / (1. - s) : 0.;
            normalNet_[3 * i + j] = sign * weight * (r * cx[j] * radial + (r * sy[j] - move) * z);
        }
    }
}

Box CapOffsetSurface::patchBounds(const BSplineSurface &patch) const {
    if (kind_ == Kind::Freeform) return freeBounds(patch, offset_);
    // Restrizione del numeratore P della normale per polarizzazione
    // quadratica. La norma massima è limitata dai nove coefficienti,
    // la minima dalla proiezione su qualunque versore fisso.
    const auto weights = [](Interval d, int i) {
        const double a = i == 2 ? d.hi : d.lo, b = i == 0 ? d.lo : d.hi;
        return std::array<double,3>{(1.-a)*(1.-b), a*(1.-b)+b*(1.-a), a*b};
    };
    Box base, normals;
    double upper = 0., lower = 0.;
    Vec3 axis;
    for (int i=0; i<3; ++i) for (int j=0; j<3; ++j) {
        base.add(patch.pole(i,j));
        const auto u = weights(patch.uDomain(),i), v = weights(patch.vDomain(),j);
        Vec3 n;
        for (int k=0; k<3; ++k)
            for (int l=0; l<3; ++l) n += u[k]*v[l]*normalNet_[3*k+l];
        if (!i && !j) {
            lower = norm(n);
            axis = normalized(n);
        }
        normals.add(n);
        lower = std::min(lower,dot(axis,n));
        upper = std::max(upper,norm(n));
    }
    const double d = std::abs(offset_);
    if (!(lower > 0.)) return base.padded(d);
    Box shift;
    for (double length : {lower,upper}) {
        shift.add((offset_/length)*normals.lo);
        shift.add((offset_/length)*normals.hi);
    }
    for (int k=0; k<3; ++k) {
        base.lo[k] += std::max(-d,shift.lo[k]);
        base.hi[k] += std::min(d,shift.hi[k]);
    }
    return base;
}

namespace {
struct Term {
    Vec3 n;
    double length = 0.;
};
// Coefficienti di Taylor dei tre polinomi di Bernstein quadratici.
void bernstein(double u, double p[3][3]) {
    const double v = 1. - u;
    p[0][0] = v * v;
    p[0][1] = 2. * u * v;
    p[0][2] = u * u;
    p[1][0] = -2. * v;
    p[1][1] = 2. * (v - u);
    p[1][2] = 2. * u;
    p[2][0] = 1.;
    p[2][1] = -2.;
    p[2][2] = 1.;
}
} // namespace

void CapOffsetSurface::evaluate(double u, double v, int order, Vec3 *out) const {
    if (order < 0 || order > 32) throw std::invalid_argument("calotta: ordine di derivazione non supportato");
    // Per posizione e prime derivate basta differenziare direttamente
    // n = p/|p|. Le derivate superiori usano la ricorrenza completa.
    if (kind_ == Kind::Freeform && order <= 1) {
        Vec3 jet[9];
        basis_->evaluate(u, v, order + 1, jet);
        const auto &su = jet[order + 2], &sv = jet[1];
        out[0] = jet[0];
        const Vec3 p = cross(su, sv), n = normalized(p);
        out[0] += offset_ * n;
        if (order) {
            const double length = norm(p);
            const auto dn = [&](const Vec3 &dp) { return (dp - dot(dp, n) * n) / length; };
            out[1] = sv + offset_ * dn(cross(su, jet[2]) + cross(jet[4], sv));
            out[2] = su + offset_ * dn(cross(su, jet[4]) + cross(jet[6], sv));
        }
        return;
    }
    std::array<Vec3, 16> buffer;
    std::vector<Vec3> storage;
    const bool freeform = kind_ == Kind::Freeform;
    if (freeform && order > 2) storage.resize((order + 2) * (order + 2));
    Vec3 *jet = storage.empty() ? buffer.data() : storage.data();
    double factorial[34] = {1.};
    if (freeform) {
        basis_->evaluate(u, v, order + 1, jet);
        for (int i = 1; i <= order + 1; ++i)
            factorial[i] = i * factorial[i - 1];
    } else
        basis_->evaluate(u, v, order, out);
    double pu[3][3], pv[3][3];
    bernstein(u, pu);
    bernstein(v, pv);
    std::array<Term, 9> local;
    std::vector<Term> large;
    if (order > 2) large.resize((order + 1) * (order + 1));
    Term *terms = order > 2 ? large.data() : local.data();
    const auto at = [&](int i, int j) -> Term & { return terms[derivativeIndex(i, j, order)]; };
    // Dividere le serie usando P=L*N e N.N=1. Alla derivata corrente
    // sono già noti tutti i prodotti tranne i due termini estremi.
    double fi = 1.;
    for (int i = 0; i <= order; ++i) {
        if (i > 0) fi *= i;
        double fj = 1.;
        for (int j = 0; j <= order - i; ++j) {
            if (j > 0) fj *= j;
            auto &term = at(i, j);
            Vec3 p;
            if (freeform) {
                // Serie di Taylor di Su x Sv, poi normalizzazione con
                // la stessa ricorrenza della calotta. Nessuna differenza finita.
                const auto jetAt = [&](int a, int b) { return jet[derivativeIndex(a, b, order + 1)]; };
                out[derivativeIndex(i, j, order)] = jetAt(i, j);
                for (int l = 0; l <= i; ++l)
                    for (int m = 0; m <= j; ++m)
                        p += cross(jetAt(l + 1, m), jetAt(i - l, j - m + 1)) /
                             (factorial[l] * factorial[m] * factorial[i - l] * factorial[j - m]);
            } else if (i <= 2 && j <= 2)
                for (int l = 0; l < 3; ++l)
                    for (int m = 0; m < 3; ++m)
                        p += pu[i][l] * pv[j][m] * normalNet_[l * 3 + m];
            if (!i && !j) {
                term.length = norm(p);
                term.n = normalized(p);
            } else {
                double radial = 0.;
                for (int l = 0; l <= i; ++l)
                    for (int m = 0; m <= j; ++m) {
                        if ((!l && !m) || (l == i && m == j)) continue;
                        const auto &a = at(l, m), &b = at(i - l, j - m);
                        p -= a.length * b.n;
                        radial -= .5 * dot(a.n, b.n);
                    }
                term.length = dot(p, terms->n) - radial * terms->length;
                term.n = (p - term.length * terms->n) / terms->length;
            }
            out[derivativeIndex(i, j, order)] += offset_ * fi * fj * term.n;
        }
    }
}

} // namespace ForgeCad::Kernel

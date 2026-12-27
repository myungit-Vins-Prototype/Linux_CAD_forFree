#include "fk_cap_offset.h"
#include "fk_precision.h"
#include "fk_intersect.h"
#include <cmath>
#include <stdexcept>

namespace ForgeCad::Kernel {

CapOffsetSurface::CapOffsetSurface(BSplineSurfacePtr basis, double d) : basis_(std::move(basis)), offset_(d) {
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
    const Vec3 origin = b.pole(0, 0) + b.pole(2, 0) - b.pole(1, 0);
    const double rho = distance(origin, b.pole(0, 0));
    require(rho > eps);
    const Vec3 x = normalized(b.pole(0, 0) - origin), y = normalized(b.pole(2, 0) - origin);
    require(std::abs(dot(x, y)) * rho <= eps);
    const auto normal = normalized(cross(x, y));
    const double height = dot(normal, b.pole(0, 2) - origin);
    const double sign = height > 0. ? 1. : -1.;
    const Vec3 z = sign * normal;
    const double r = std::abs(height) / (1. - s), delta = rho - r * c, mid = delta + r * (1. - s) / c;
    require(r > eps && mid > std::max(0., std::sqrt(2.) * delta) + eps);
    for (int i = 0; i < 3; ++i) {
        const auto radial = i == 0 ? x : i == 1 ? x + y : y;
        const double weight = i == 1 ? std::sqrt(.5) : 1.;
        require(distance(b.pole(i, 0), origin + rho * radial) <= eps &&
                distance(b.pole(i, 1), origin + mid * radial + height * normal) <= eps &&
                distance(b.pole(i, 2), origin + delta * (x + y) + height * normal) <= eps);
        for (int j = 0; j < 3; ++j) require(std::abs(b.weight(i, j) - weight * (j == 1 ? w : 1.)) <= angularResolution());
    }

    // Con n=(cos(phi),sin(phi)), e=(1,1), la sezione a latitudine q
    // ha centro delta*W*e e raggio B=r*cos(q)+delta*(1-W), con
    // W=(1-cos(q-a))/(1-s), s=sin(a). La normale uscente è parallela a
    // (r*cos(q)*n, r*sin(q)-delta*W'*(e.n-1)). Il fattore B si cancella:
    // al polo non serve mai dividere per una derivata nulla.
    const double drift = std::abs(delta) / (1. - s);
    const double k = (std::sqrt(2.) - 1.) * drift;
    const double length = r - k;
    // (1-W)/cos(q)=(c-s*cos(q)/(1+sin(q)))/(1-s).
    const double radialMin = r + std::min(0., delta) * (s < 0. ? 1. / c : c / (1. - s));
    const double t = -sign * d;
    // Nella base ortonormale parallelo-meridiano la forma di curvatura
    // è A*(1,-h) (1,-h)^T + diag(0,C). Maggiorare A, |h|, C su
    // tutto il dominio e verificare i minori principali di I-tK.
    require(length > eps && radialMin > eps);
    const double A = r / (radialMin * length), H = drift / length, C = r * (r + k * c) / (length * length * length);
    const auto positive = [t](double a, double h, double b) {
        return 1.-t*a>angularResolution() &&
               (1.-t*a)*(1.-t*b)-t*a*h*h>angularResolution();
    };
    // Se i massimi globali sono troppo pessimisti, si limita la
    // curvatura per intervalli di q e g = cos(phi)+sin(phi)-1.
    // L² = r² - 2*r*sin(q)*D*g + (D*g)², D=delta*sin(q-a)/(1-s).
    // Il termine misto contiene sqrt(1-2g-g²): non si può combinare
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
        const double mixed=maxD*std::sqrt(std::max(0.,1.-2.*g0-g0*g0))/L;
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
    if (!(t>=0. && r-t>eps && (positive(A,H,C) || regular(regular,latitude,kHalfPi,0.,std::sqrt(2.)-1.,0))))
        throw std::domain_error("calotta: regolarità della superficie interna non garantita a questo spessore");

    // Numeratore biquadratico della normale, nei parametri razionali
    // originali. I denominatori sono positivi e spariscono nel versore.
    const double cx[] = {c, w * (1. - s) / c, 0.}, sy[] = {s, w, 1.};
    for (int i = 0; i < 3; ++i) {
        const double weight = i == 1 ? std::sqrt(.5) : 1.;
        const auto radial = i == 0 ? x : i == 1 ? x + y : y;
        for (int j = 0; j < 3; ++j) {
            const double move = i == 1 ? delta * (sy[j] * c - cx[j] * s) / (1. - s) : 0.;
            normalNet_[3 * i + j] = sign * weight * (r * cx[j] * radial + (r * sy[j] - move) * z);
        }
    }
}

Box CapOffsetSurface::patchBounds(const BSplineSurface &patch) const {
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
            if (i <= 2 && j <= 2)
                for (int l = 0; l < 3; ++l)
                    for (int m = 0; m < 3; ++m) p += pu[i][l] * pv[j][m] * normalNet_[l * 3 + m];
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

#include "fk_blend_surface.h"
#include "fk_blend_band.h"
#include "fk_vertex_edges.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>

#include "fk_blend_contact_breaks.h"
#include "fk_blend_contour.h"
#include "fk_blend_mitre.h"
#include "fk_blend_model.h"
#include "fk_blend_section_curve.h"
#include "fk_body_check.h"
#include "fk_bspline.h"
#include "fk_bspline_surface.h"
#include "fk_classify.h"
#include "fk_curve_algo.h"
#include "fk_intersect.h"
#include "fk_marching.h"
#include "fk_nurbs.h"
#include "fk_offset.h"
#include "fk_parallel.h"
#include "fk_pcurve.h"
#include "fk_pcurve_checks.h"
#include "fk_precision.h"
#include "fk_sheet.h"
#include "fk_surface_algo.h"
#include "fk_surface_curve_bounds.h"
#include "fk_surface_bound_math.h"

namespace ForgeCad::Kernel {

// Conica razionale simmetrica, invertita rispetto all'ascissa x = 2u-1.
// Prolungamento tangente oltre le estremità per i tagli a mitra.
std::pair<double,double> chamferConicDistance(double u, double end, double middle, double weight) {
    const double t = std::clamp(u, 0., 1.), x = 2.*t - 1.;
    const double q = std::hypot(std::sqrt(1. - x*x), weight*x);
    const double scale = (end - middle)*(1. + weight);
    const double slope = 2.*scale*x/q;
    return {middle + scale*x*x/(1. + q) + (u - t)*slope, slope};
}

namespace {

using Model = detail::BlendModel;

double kFitTolerance() { return scaledAccuracy(1e-9); }  // scarto della superficie dagli archi (o dai segmenti) veri
constexpr double kSmooth = 1e-9;        // vertici lisci: 1 - coseno dell'angolo tra le tangenti
constexpr double kCrossSmooth = 5e-5;   // continuazioni separate da un trim/booleano: le curve sono approssimate
constexpr double kSplitPassageTolerance = 1e-6;   // mm: palle dei due lati di un passaggio Split considerate la stessa
constexpr double kFilletSolveTolerance = 1e-2;  // residuo relativo ammesso sulle patch B-spline approssimate

// Punto di una faccia con le derivate prime, la normale uscente e le sue derivate.
struct FacePoint {
    Vec3 p, su, sv, n, nu, nv;
};

FacePoint facePoint(const Surface &surface, bool sense, double u, double v) {
    Vec3 d[9];
    surface.evaluate(u, v, 2, d);
    const auto at = [&](int k, int l) { return d[Surface::derivativeIndex(k, l, 2)]; };
    FacePoint r;
    r.p = at(0, 0);
    r.su = at(1, 0);
    r.sv = at(0, 1);
    const Vec3 m = cross(r.su, r.sv);
    const double l = norm(m);
    if (!(l > 0.0)) throw std::domain_error("blendEdges: punto singolare della superficie");
    const Vec3 n = m / l;
    const Vec3 mu = cross(at(2, 0), r.sv) + cross(r.su, at(1, 1)), mv = cross(at(1, 1), r.sv) + cross(r.su, at(0, 2));
    r.n = n;
    r.nu = (mu - dot(n, mu) * n) / l;
    r.nv = (mv - dot(n, mv) * n) / l;
    if (!sense) {
        r.n = -r.n;
        r.nu = -r.nu;
        r.nv = -r.nv;
    }
    return r;
}

// Su un raccordo precedente le sezioni sono archi razionali. I nodi
// ravvicinati del fit longitudinale possono introdurre salti numerici
// nelle derivate. Ricava centro e derivata da mezza corda d e freccia q.
// Usa la normale radiale solo se concorda con quella del supporto effettivo.
void circularNormal(const Surface &side, double u, FacePoint &p) {
    Vec3 a[4], m[4], b[4];
    side.evaluate(u, 0., 1, a);
    side.evaluate(u, .5, 1, m);
    side.evaluate(u, 1., 1, b);
    const Vec3 h = .5 * (a[0] + b[0]), dh = .5 * (a[2] + b[2]);
    const Vec3 q = m[0] - h, dq = m[2] - dh, d = a[0] - h, dd = a[2] - dh;
    const double s2 = squaredNorm(q);
    if (!(s2 > linearResolution() * linearResolution())) throw std::domain_error("blendEdges: sezione circolare degenere");
    const double ratio = squaredNorm(d) / s2;
    const double k = .5 * (1. - ratio), dk = (ratio * dot(q, dq) - dot(d, dd)) / s2;
    const Vec3 center = h + k * q, dc = dh + k * dq + dk * q;
    const Vec3 v = p.p - center;
    const double r = norm(v);
    if (!(r > linearResolution())) throw std::domain_error("blendEdges: raggio di appoggio nullo");
    const double sign = dot(v, p.n) > 0. ? 1. : -1.;
    const Vec3 n = (sign / r) * v;
    if (!(dot(n, p.n) > 1. - 1.e-9) || std::abs(r - distance(center, a[0])) > linearResolution() ||
        std::abs(r - distance(center, b[0])) > linearResolution())
        throw std::domain_error("blendEdges: sezione del fianco non circolare");
    p.n = n;
    p.nu = (sign / r) * (p.su - dc - dot(p.su - dc, n) * n);
    p.nv = (sign / r) * (p.sv - dot(p.sv, n) * n);
}

// Parametri vicino al dominio (le direzioni periodiche restano libere): un
// po' oltre i bordi si prolunga la superficie (i raccordi negli angoli vivi e
// contro le facce d'estremita' continuano oltre il vertice).
void clampToDomain(const Surface &surface, double &u, double &v) {
    const auto clamp = [](double x, const Interval &d) {
        if (!d.isFinite()) return x;
        const double margin = 0.5 * d.length();
        return std::clamp(x, d.lo - margin, d.hi + margin);
    };
    if (!surface.isUPeriodic()) u = clamp(u, surface.uDomain());
    if (!surface.isVPeriodic()) v = clamp(v, surface.vDomain());
}

// Sistema lineare N x N con pivot parziale (falso se singolare).
// Il pivot dipende solo dalla matrice. Nella verifica finale del
// raccordo la stessa eliminazione serve per le quattro perturbazioni
// unitarie e per la derivata della sezione.
template <int N, int M>
bool solveSystems(double (&a)[N][N], double (&b)[M][N]) {
    for (int col = 0; col < N; ++col) {
        int pivot = col;
        for (int row = col + 1; row < N; ++row)
            if (std::fabs(a[row][col]) > std::fabs(a[pivot][col])) pivot = row;
        if (!(std::fabs(a[pivot][col]) > 0.0)) return false;
        if (pivot != col) {
            for (int k = 0; k < N; ++k) std::swap(a[col][k], a[pivot][k]);
            for (auto &rhs : b) std::swap(rhs[col], rhs[pivot]);
        }
        for (int row = col + 1; row < N; ++row) {
            const double f = a[row][col] / a[col][col];
            for (int k = col; k < N; ++k) a[row][k] -= f * a[col][k];
            for (auto &rhs : b) rhs[row] -= f * rhs[col];
        }
    }
    for (auto &rhs : b)
        for (int row = N - 1; row >= 0; --row) {
            double s = rhs[row];
            for (int k = row + 1; k < N; ++k) s -= a[row][k] * rhs[k];
            rhs[row] = s / a[row][row];
        }
    return true;
}

template <int N>
bool solveLinear(double (&a)[N][N], double (&b)[N]) {
    double rhs[1][N];
    std::copy_n(b, N, rhs[0]);
    if (!solveSystems(a, rhs)) return false;
    std::copy_n(rhs[0], N, b);
    return true;
}

// Riga della superficie in coordinate omogenee: (w P, w).
struct HPoint {
    Vec3 p;
    double w = 1.0;
};
HPoint operator+(const HPoint &a, const HPoint &b) { return {a.p + b.p, a.w + b.w}; }
HPoint operator-(const HPoint &a, const HPoint &b) { return {a.p - b.p, a.w - b.w}; }
HPoint operator*(double s, const HPoint &a) { return {s * a.p, s * a.w}; }

// Sezione del raccordo (o dello smusso) nel parametro t dello spigolo.
struct Section {
    int crease = -1;
    double t = 0.0;
    double residual = 0.0;               // scarto numerico delle superfici offset
    double noise = 0.0;                  // incertezza dei contatti dovuta al residuo (condizionamento)
    double endpointUncertainty = 0.0;    // scarto del limite laterale entro la risoluzione sorgente
    double x[4] = {0.0, 0.0, 0.0, 0.0};   // (uA, vA, uB, vB)
    double dx[4] = {0.0, 0.0, 0.0, 0.0};  // derivate rispetto a t
    Vec3 center, dcenter;                 // centro della palla (raccordo)
    HPoint row[3], drow[3];               // righe: contatto su A, punto di mezzo pesato (raccordo), contatto su B
};

// Punto razionale della sezione nel parametro v in [0, 1] (quadrica o segmento).
Vec3 sectionPoint(const HPoint *rows, bool chamfer, double v) {
    if (chamfer) return (1.0 - v) * rows[0].p + v * rows[2].p;
    const double b0 = (1.0 - v) * (1.0 - v), b1 = 2.0 * v * (1.0 - v), b2 = v * v;
    const HPoint h = b0 * rows[0] + b1 * rows[1] + b2 * rows[2];
    return h.p / h.w;
}

// Legge dei raggi su stazioni equidistanti in lunghezza d'arco, non nel
// parametro della curva. Hermite monotona: raggi non negativi senza overshoot; zero solo agli estremi aperti.
class RadiusLaw {
public:
    RadiusLaw(CurvePtr<3> curve, Interval range, const BlendProfileSpec &spec,
              double offset=0.0, double total=0.0, bool reversed=false, bool closed=false)
        : curve_(std::move(curve)), range_(range), spec_(spec), offset_(offset), reversed_(reversed) {
        if (spec.radii.empty()) return;
        if (spec.radii.size() < 2 || spec.radii.size() > 64)
            throw std::domain_error("raccordo variabile: occorrono da 2 a 64 punti");
        for (std::size_t i=0;i<spec.radii.size();++i) {
            const double r=spec.radii[i];
            const bool zeroEnd = r == 0.0 && !closed && (i == 0 || i + 1 == spec.radii.size());
            if (!std::isfinite(r) || (r <= linearResolution() && !zeroEnd))
                throw std::domain_error("raccordo variabile: zero solo agli estremi aperti");
        }
        length_ = arcLength(*curve_, range_);
        if (!(length_ > linearResolution())) throw std::domain_error("raccordo variabile: bordo troppo corto");
        edgeLength_ = length_;
        if (total > 0.0) length_ = total;
        values_ = spec.radii;
        if (spec.reverse) std::reverse(values_.begin(), values_.end());
        if (spec.chamfer && spec.rho > 0.) {
            if (values_.size() != 3 || values_.front() != values_.back() || values_.front() <= linearResolution())
                throw std::domain_error("smusso conico: servono due distanze positive, agli estremi e al centro");
            conicWeight_ = spec.rho / (1. - spec.rho);
            if (spec.conicRadius > 0.) {
                const double height = std::abs(values_[0] - values_[1]);
                if (height <= linearResolution())
                    throw std::domain_error("smusso conico: per controllare la curvatura servono due distanze diverse");
                conicWeight_ = .25 * length_ * length_ / (height * spec.conicRadius) - 1.;
                const int family = conicWeight_ < 1. - 1e-7 ? 0 : conicWeight_ > 1. + 1e-7 ? 2 : 1;
                if (!std::isfinite(conicWeight_) || conicWeight_ <= 0. || (spec.conicFamily >= 0 && family != spec.conicFamily))
                    throw std::domain_error("smusso conico: raggio incompatibile con la lunghezza, le distanze e la conica scelte");
                if (family == 1) conicWeight_ = 1.;
            }
        }
        const std::size_t n = values_.size();
        std::vector<double> delta(n - 1);
        for (std::size_t i = 0; i + 1 < n; ++i) delta[i] = (values_[i + 1] - values_[i]) * double(n - 1);
        slopes_.assign(n, 0.0); slopes_.front() = delta.front(); slopes_.back() = delta.back();
        for (std::size_t i = 1; i + 1 < n; ++i)
            if (delta[i - 1] * delta[i] > 0.0) slopes_[i] = 2.0 * delta[i - 1] * delta[i] / (delta[i - 1] + delta[i]);
        if (closed) slopes_.front() = slopes_.back() = delta.front()*delta.back()>0.0
            ? 2.0*delta.front()*delta.back()/(delta.front()+delta.back()) : 0.0;
        for (std::size_t i = 1; i + 1 < n; ++i) {
            double target = length_ * double(i) / double(n - 1) - offset_;
            if (reversed_) target = edgeLength_ - target;
            if (target <= 1e-12 || target >= edgeLength_-1e-12) continue;
            double lo = range_.lo, hi = range_.hi;
            for (int k = 0; k < 45; ++k) {
                const double mid = 0.5 * (lo + hi);
                if (arcLength(*curve_, {range_.lo, mid}) < target) lo = mid; else hi = mid;
            }
            knots_.push_back(0.5 * (lo + hi));
        }
    }
    // Il raccordo converge alla sfera con derivata del raggio nulla.
    // Ripristina la legge originale entro la prossima stazione superstite.
    void join(double cut, double other, double radius, double hold = 0.) {
        if (values_.empty() || std::all_of(values_.begin(), values_.end(), [radius](double r) { return r == radius; })) return;
        const auto length = [&](double t) { return arcLength(*curve_, {std::min(cut,t), std::max(cut,t)}); };
        // Il primo rifilo del triedro misto deve restare sul tratto
        // costante. Riservare spazio alla transizione prima della prima
        // stazione e non sovrapporre i due estremi sullo stesso ramo.
        double budget = .4*length(other);
        if (hold > 0.) {
            double limit = other;
            for (double t : knots_) if ((t - cut)*(t - limit) < 0.) limit = t;
            const double maxWidth = .48*length(other);
            const double extent = std::min(hold, std::min(.82*length(limit), .4*length(other)));
            double lo = cut, hi = limit;
            for (int i = 0; i < 48; ++i) {
                const double t = .5*(lo+hi);
                if (length(t) < extent) lo = t; else hi = t;
            }
            budget = maxWidth - extent;
            cut = hi;
            knots_.push_back(cut);
        }
        const double nominal = original(cut, cut > other, radius).first;
        // Alle selle acute un tratto di due raggi puo' incrociare il
        // fianco opposto. Usare tutta la lunghezza disponibile.
        const double span = radius == 0. ? budget : std::min(2. * std::max(nominal, radius), budget);
        double lo = cut, hi = other;
        for (int i = 0; i < 48; ++i) {
            const double mid = 0.5 * (lo + hi);
            if (length(mid) < span) lo = mid; else hi = mid;
        }
        for (double t : knots_)
            if ((t - cut) * (t - hi) < 0.) hi = t;
        const double width = length(hi);
        if (!(width > linearResolution())) throw std::domain_error("blendEdges: spazio insufficiente per la transizione dei raggi");
        joins_.push_back({cut, hi, radius, width});
        knots_.push_back(hi);
    }
    std::pair<double,double> at(double t, bool left, double fallback) const {
        auto [r, dr] = original(t, left, fallback);
        for (const auto &j : joins_) {
            if ((t - j.end) * (j.end - j.cut) >= 0.) continue;
            if ((t - j.cut) * (j.end - j.cut) <= 0.) return {j.radius, 0.};
            const double u = arcLength(*curve_, {std::min(j.cut,t), std::max(j.cut,t)}) / j.width;
            const double h = u * u * (3. - 2. * u);
            const double du = std::copysign(detail::arcLengthSpeed(*curve_, t, left) / j.width, j.end - j.cut);
            return {j.radius + h * (r - j.radius), h * dr + 6. * u * (1. - u) * du * (r - j.radius)};
        }
        return {r, dr};
    }
private:
    std::pair<double,double> original(double t, bool left, double fallback) const {
        if (values_.empty()) return {fallback, 0.0};
        double along;
        if (t < range_.lo) along = -arcLength(*curve_, {t, range_.lo});
        else if (t > range_.hi) along = edgeLength_ + arcLength(*curve_, {range_.hi, t});
        else along = arcLength(*curve_, {range_.lo, t});
        const double u = (offset_ + (reversed_ ? edgeLength_-along : along)) / length_;
        Vec3 derivatives[2];
        if (left) curve_->evaluateLeft(t, 1, derivatives); else curve_->evaluate(t, 1, derivatives);
        const double speed = (reversed_ ? -1.0 : 1.0) * norm(derivatives[1]) / length_;
        if (conicWeight_ > 0.) {
            const auto [distance, slope] = chamferConicDistance(u, values_[0], values_[1], conicWeight_);
            return {distance, speed*slope};
        }
        left = left != reversed_;
        if (u < 0.0) return {values_.front() + u * slopes_.front(), speed * slopes_.front()};
        if (u > 1.0) return {values_.back() + (u - 1.0) * slopes_.back(), speed * slopes_.back()};
        const int count = int(values_.size()) - 1;
        double station = u * count;
        const double nearest = std::round(station);
        // Non allargare lo zero a una fascia interna al percorso.
        const bool nearZeroEnd = (nearest == 0 && values_.front() == 0.0)
            || (nearest == count && values_.back() == 0.0);
        if (std::fabs(station - nearest) < 1e-8 && (!nearZeroEnd || zeroEndpoint(t))) station = nearest;
        const int i = std::clamp(int(std::floor(station)) - (left && station == std::floor(station) ? 1 : 0), 0, count - 1);
        const double a = station - i, h = 1.0 / count;
        if (!spec_.smooth) return {values_[i] + a * (values_[i + 1] - values_[i]), speed * count * (values_[i + 1] - values_[i])};
        const double a2 = a*a, a3 = a2*a;
        const double value = (2*a3-3*a2+1)*values_[i] + (a3-2*a2+a)*h*slopes_[i]
            + (-2*a3+3*a2)*values_[i+1] + (a3-a2)*h*slopes_[i+1];
        const double du = ((6*a2-6*a)*values_[i] + (3*a2-4*a+1)*h*slopes_[i]
            + (-6*a2+6*a)*values_[i+1] + (3*a2-2*a)*h*slopes_[i+1]) / h;
        return {value, speed * du};
    }
public:
    bool zeroEndpoint(double t) const {
        for (const auto &j : joins_) if (j.cut == t && j.radius == 0.) return true;
        if (values_.empty() || (t != range_.lo && t != range_.hi)) return false;
        const bool head = reversed_ ? t == range_.hi : t == range_.lo;
        return head ? offset_ == 0.0 && values_.front() == 0.0
                    : offset_ + edgeLength_ == length_ && values_.back() == 0.0;
    }
    const Interval &range() const { return range_; }
    const std::vector<double> &knots() const { return knots_; }
private:
    CurvePtr<3> curve_; Interval range_; BlendProfileSpec spec_;
    double conicWeight_ = 0.;
    double length_ = 0.0, edgeLength_ = 0.0, offset_ = 0.0;
    bool reversed_ = false;
    struct Join { double cut, end, radius, width; };
    std::vector<Join> joins_;
    std::vector<double> values_, slopes_, knots_;
};

// Misura nominale al giunto, zero alla punta, stazionaria a entrambi gli estremi.
struct BlendRunout {
    Interval range;
    bool zeroAtStart;
    Vec3 center, capNormal;
    double circleRadius = 0.0; // sezione analitica dello smusso piano/cilindro

    std::pair<double, double> factor(double t) const {
        const double span = range.length();
        const double q = std::clamp((zeroAtStart ? t - range.lo : range.hi - t) / span, 0.0, 1.0);
        return {q * q * (3.0 - 2.0 * q), (zeroAtStart ? 1.0 : -1.0) * 6.0 * q * (1.0 - q) / span};
    }
};

// Le sezioni lungo uno spigolo tra le facce A e B.
class SectionSolver {
public:
    // Smusso: `size` sulla faccia A, `sizeB` sulla B (< 0: `size`).
  SectionSolver(CurvePtr<3> edge, SurfacePtr a, bool senseA, SurfacePtr b, bool senseB, double size, bool chamfer, bool convex, double scale,
                double sizeB = -1.0, CurvePtr<2> guide = {}, double middle = 0.5, Interval guideRange = {0.0, 1.0}, bool accurate = false, bool crease = false)
      : edge_(std::move(edge)), a_(std::move(a)), b_(std::move(b)), senseA_(senseA), senseB_(senseB), size_(size), sizeB_(sizeB < 0.0 ? size : sizeB),
        chamfer_(chamfer), convex_(convex), scale_(scale), crease_(crease), guide_(std::move(guide)), accurate_(accurate) {
      if (crease_ && !chamfer_ && !guide_ && (a_->type()==SurfaceType::BSpline || b_->type()==SurfaceType::BSpline)) {
          for (double t:edge_->breakpoints(guideRange)) {
              if (t<=guideRange.lo || t>=guideRange.hi) continue;
              Vec3 q[2];edge_->evaluateLeft(t,1,q);
              const auto jump=normalized(edge_->derivative(t))-normalized(q[1]);
              if (norm(jump)>angularResolution())
                  jumps_.push_back({t,std::min(t-guideRange.lo,guideRange.hi-t),jump});
          }
      }
      if (guide_) {
          const Vec2 d = guide_->derivative(middle);
          const double du = b_->uDomain().length(), dv = b_->vDomain().length();
          guideAxis_ = std::fabs(d.x()) / du >= std::fabs(d.y()) / dv ? 0 : 1;
          const Vec2 uv = guide_->point(middle);
          const FacePoint at = facePoint(*b_, senseB_, uv.x(), uv.y());
          guideMetric_ = norm(guideAxis_ == 0 ? at.su : at.sv);
          if (!(guideMetric_ > 0.0) || !std::isfinite(guideMetric_)) throw std::domain_error("blendEdges: coordinata del fianco singolare");
          // Il vincolo deve identificare una sola sezione lungo il bordo.
          // Non usare una coordinata che torna indietro o diventa stazionaria.
          const double direction = guide_->derivative(middle)[guideAxis_];
          for (int i = 0; i <= 32; ++i) {
              const double t = guideRange.lo + guideRange.length() * i / 32.0;
              if (!(guide_->derivative(t)[guideAxis_] * direction > 1e-12 * direction * direction))
                  throw std::domain_error("blendEdges: il bordo non ha una coordinata monotona sul fianco");
          }
      }
  }

    void setProfile(const BlendProfileSpec &profile, CurvePtr<3> curve, Interval range,
                    double offset=0.0,double total=0.0,bool reversed=false,bool closed=false) {
        profile_ = profile;
        law_ = std::make_unique<RadiusLaw>(std::move(curve), range, profile,offset,total,reversed,closed);
    }
    void join(double cut, double other, double radius) {
        accurate_ = true;
        ballCuts_.push_back(cut);
        if (law_) law_->join(cut, other, radius);
    }
    void fadeEnd(double cut, double other) {
        if (!law_) throw std::domain_error("blendEdges: manca la legge del ramo al vertice");
        fade_ = true;
        if (!law_->zeroEndpoint(cut)) law_->join(cut, other, 0.);
    }
    void flattenEnd(double cut, double other) {
        if (law_) {
            accurate_ = true;
            ballCuts_.push_back(cut);
            law_->join(cut, other, law_->at(cut, cut > other, size_).first, 1.25*size_);
        }
    }
    // Su un innesto stazionario la derivazione amplifica lo scarto
    // sulle sezioni corte. Riserva un ulteriore livello di raffinamento.
    double fitTolerance() const { return ballCuts_.empty() ? kFitTolerance() : .05*kFitTolerance(); }
    bool atBall(double t) const {
        return std::find(ballCuts_.begin(), ballCuts_.end(), t) != ballCuts_.end();
    }
    std::vector<double> profileBreaks() const { return law_ ? law_->knots() : std::vector<double>(); }
    double radiusAt(double t, bool left) const { return law_ ? law_->at(t, left, size_).first : size_; }
    bool chamfer() const { return chamfer_; }
    bool zeroEndpoint(double t) const {
        if (runout_) return t == (runout_->zeroAtStart ? runout_->range.lo : runout_->range.hi);
        return law_ && law_->zeroEndpoint(t);
    }
    bool analyticRunout() const { return runout_ && runout_->circleRadius > 0.0; }
    bool tangentRunoutTip(double t) const { return runout_ && zeroEndpoint(t); }
    void setFinSense(bool forward) { finDirection_ = forward ? 1.0 : -1.0; }
    void setBlendRunout(const BlendRunout &runout) { runout_ = runout; }
    double size() const { return size_; }
    void followCircularSections() { circularSide_ = true; }
    bool intrinsicGuide() const { return bool(guide_); }
    std::vector<double> contactBreaks(const Interval &range, const std::vector<double> &breaks,
        const std::function<detail::BlendContactSample(double)> &sample) const {
        return detail::blendContactBreaks(*a_, *b_, range, breaks, sample);
    }

    // Sezione in t a partire dalla stima in s.x (le altre voci si ricalcolano). `left`:
    // derivate dello spigolo da sinistra (nei suoi nodi). Falso se Newton non converge.
    bool solve(double t, bool left, Section &s, double radius = -1.0) const {
        if (analyticRunout()) {
            s = runoutSection(t);
            return true;
        }
        const double factor = radius < 0.0 ? 1.0 : radius / size_;
        auto value = law_ ? law_->at(t, left, size_) : std::make_pair(size_, 0.0);
        if (runout_) {
            const auto [width, slope] = runout_->factor(t);
            value = {size_ * width, size_ * slope};
        }
        radius = value.first * factor;
        if (!(radius > 0.0)) return false;
        s.t = t;
        Vec3 e[3];
        if (left) edge_->evaluateLeft(t, 2, e);
        else edge_->evaluate(t, 2, e);
        const double speed = norm(e[1]);
        if (!(speed > 0.0)) return false;
        Vec3 T = e[1] / speed, dT = (e[2] - dot(T, e[2]) * T) / speed;
        // Un salto della tangente ruoterebbe di colpo il piano di sezione.
        // Raccorda la sola direzione dei piani, simmetricamente sul nodo.
        // Non si modifica né la guida né l'intersezione degli offset.
        for (const auto &jump:jumps_) {
            const double h=(t-jump.at)/jump.span;
            if (std::abs(h)>=1.) continue;
            const double sign=(h<0. || (t==jump.at && left)) ? -1. : 1.;
            T-=.5*sign*(1.-std::abs(h))*(1.-std::abs(h))*jump.delta;
            dT+=((1.-std::abs(h))/jump.span)*jump.delta;
        }
        if(!jumps_.empty()) {
            const double length=norm(T);
            if (!(length>angularResolution() && dot(T,e[1])>0.)) return false;
            T=T/length;
            dT=(dT-dot(T,dT)*T)/length;
        }
        const double tolerance = 1e-14 * scale_;
        return chamfer_ ? solveChamfer(e, T, dT, radius, tolerance, s, value.second * factor) : solveFillet(e, T, dT, radius, tolerance, s, value.second * factor);
    }

    // Sezione in t continuando da quella vicina (predittore lungo le derivate);
    // se Newton non converge, o salta su un altro ramo, a passi piu' corti.
    Section follow(double t, bool left, const Section &from) const {
        if (analyticRunout()) return runoutSection(t);
        if (zeroEndpoint(t)) {
            // Il sistema delle superfici offset e' singolare a R=0. Le
            // coordinate di contatto e i jet hanno un limite unilaterale:
            // lo estrapoliamo quadraticamente da tre sezioni interne. Il
            // bordo terminale viene invece imposto esattamente al vertice
            // originale, senza raggio minimo o aumento di tolleranza.
            const Interval range = runout_ ? runout_->range : law_->range();
            const double direction = t == range.lo ? 1.0 : -1.0;
            const double delta = 0.001 * range.length();
            if (t + direction * delta / 4 == t)
                throw std::domain_error("blendEdges: limite del raccordo a raggio zero non risolvibile");
            const auto one = follow(t + direction * delta, false, from);
            const auto two = follow(t + direction * delta / 2, false, one);
            const auto three = follow(t + direction * delta / 4, false, two);
            Section result = three;
            result.t = t; result.center = edge_->point(t);
            result.residual = 0.0; result.noise = 0.0;
            for (int i = 0; i < 4; ++i) {
                result.x[i] = (one.x[i] - 6 * two.x[i] + 8 * three.x[i]) / 3;
                result.dx[i] = (one.dx[i] - 6 * two.dx[i] + 8 * three.dx[i]) / 3;
                if (!std::isfinite(result.x[i]) || !std::isfinite(result.dx[i]))
                    throw std::domain_error("blendEdges: contatto a raggio zero non finito");
            }
            for (int row = 0; row < 3; ++row) {
                const double weight = (one.row[row].w - 6 * two.row[row].w + 8 * three.row[row].w) / 3;
                if (!(weight > 0.0) || !std::isfinite(weight))
                    throw std::domain_error("blendEdges: peso del limite a raggio zero non valido");
                result.row[row] = {weight * result.center, weight};
                result.drow[row] = (1.0 / 3) * (one.drow[row] - 6.0 * two.drow[row] + 8.0 * three.drow[row]);
                if (runout_)
                    result.drow[row].p = weight * edge_->derivative(t) + result.drow[row].w * result.center;
            }
            return result;
        }
        Section current = from;
        double step = t - from.t;
        const double smallest = 1e-12 * (1.0 + std::fabs(t) + std::fabs(from.t));
        while (true) {
            const bool last = std::fabs(t - current.t) <= std::fabs(step);
            const double next = last ? t : current.t + step;
            Section s = current;
            for (int k = 0; k < 4; ++k) s.x[k] = current.x[k] + current.dx[k] * (next - current.t);
            if (solve(next, last && left, s) && coherent(current, s)) {
                if (last) return s;
                current = s;
                step *= 2.0;
                continue;
            }
            step *= 0.5;
            if (std::fabs(step) < smallest)
                throw std::domain_error("blendEdges: sezione del raccordo non trovata (raggio troppo grande o facce che si ripiegano)");
        }
    }

private:
    BlendProfileSpec profile_;
    std::unique_ptr<RadiusLaw> law_;
    std::optional<BlendRunout> runout_;
    double finDirection_ = 1.0;

    Section runoutSection(double t) const {
        const auto &end = *runout_;
        const auto [width, slope] = end.factor(t);
        Vec3 rim[2];
        edge_->evaluate(t, 1, rim);
        const Vec3 radial = (rim[0] - end.center) / end.circleRadius;
        Section s;
        s.t = t;
        for (int side = 0; side <= 1; ++side) {
            const bool planar = (side == 0 ? a_ : b_)->type() == SurfaceType::Plane;
            const double reach = side == 0 ? size_ : sizeB_;
            const Vec3 dir = planar ? radial : end.capNormal;
            const Vec3 derivative = planar ? rim[1] / end.circleRadius : Vec3();
            s.row[2 * side] = {rim[0] - reach * width * dir, 1.0};
            s.drow[2 * side] = {rim[1] - reach * (slope * dir + width * derivative), 0.0};
        }
        s.row[1] = 0.5 * (s.row[0] + s.row[2]);
        s.drow[1] = 0.5 * (s.drow[0] + s.drow[2]);
        s.center = s.row[1].p;
        s.dcenter = s.drow[1].p;
        return s;
    }
    // La soluzione non salta su un altro ramo: i contatti restano vicini a quelli
    // previsti dalle derivate (l'errore del predittore e' del secondo ordine).
    bool coherent(const Section &from, const Section &to) const {
        const double h = to.t - from.t;
        const double jump = std::max(distance(from.row[0].p + h * from.drow[0].p, to.row[0].p), distance(from.row[2].p + h * from.drow[2].p, to.row[2].p));
        return jump <= 0.1 * size_;
    }

    struct Crease {
        int axis;
        double knot;
    };

    // Il centro di una palla a contatto con una piega percorre il settore
    // delle normali tra le due falde. La coordinata trasversale diventa
    // la frazione nel settore. Il contatto fisico resta sull'isoparametrica.
    static FacePoint sector(const Surface &surface, bool sense, const double *x, const Crease &line, double k) {
        const int axis=line.axis%2;
        const double u=axis ? x[0] : line.knot, v=axis ? line.knot : x[1];
        const auto sides=detail::blendKnotSides(static_cast<const BSplineSurface &>(surface),
                                                axis==0,line.knot,x[1-axis]);
        if (!sides.first || !sides.second) throw std::domain_error("blendEdges: nodo senza due falde");
        const auto a=facePoint(*sides.first,sense,u,v);
        auto b=facePoint(*sides.second,sense,u,v);
        const Vec3 delta=b.n-a.n;
        if (!(k*dot(delta,axis ? a.sv : a.su)>0. && k*dot(delta,axis ? b.sv : b.su)>0.) ||
            distance(a.p,b.p)>linearResolution() || norm(delta)<=angularResolution())
            throw std::domain_error("blendEdges: settore di normali non regolare");
        const double f=x[axis];
        const Vec3 m=a.n+f*delta;
        const double length=norm(m);
        if (!(length>angularResolution())) throw std::domain_error("blendEdges: piega singolare");
        b.n=m/length;
        auto derive=[&](const Vec3 &d){return (d-dot(d,b.n)*b.n)/length;};
        if (axis) {
            b.sv={}; b.nv=derive(delta); b.nu=derive(a.nu+f*(b.nu-a.nu));
        } else {
            b.su={}; b.nu=derive(delta); b.nv=derive(a.nv+f*(b.nv-a.nv));
        }
        return b;
    }

    bool solveFillet(const Vec3 *e, const Vec3 &T, const Vec3 &dT, double radius, double tolerance, Section &s, double dr) const {
        double lower[4], upper[4];
        std::copy_n(s.x,4,lower);
        std::copy_n(s.x,4,upper);
        if (solveBranch(e,T,dT,radius,tolerance,s,dr,nullptr,lower,upper)) return true;
        if (!crease_ || law_ || runout_ || guide_ || circularSide_) return false;
        for (int side:{0,1}) {
            const auto *patch=dynamic_cast<const BSplineSurface *>((side ? b_ : a_).get());
            if (!patch) continue;
            const auto lines=patch->cachedSharpKnotLines();
            for (int i:{0,1}) for (double value:(i ? lines->v : lines->u)) {
                const Crease line{side*2+i,value};
                if (value < lower[line.axis] || value > upper[line.axis]) continue;
                if (solveBranch(e,T,dT,radius,tolerance,s,dr,&line,nullptr,nullptr)) return true;
            }
        }
        return false;
    }

    bool solveBranch(const Vec3 *e, const Vec3 &T, const Vec3 &dT, double radius, double tolerance, Section &s, double dr, const Crease *line, double *lower, double *upper) const {
        const double k = convex_ ? -radius : radius;
        double x[4] = {s.x[0], s.x[1], s.x[2], s.x[3]};
        if (line) x[line->axis]=.5;
        auto residual = [&](const double *y, FacePoint &pa, FacePoint &pb, double *f) {
            pa = line && line->axis<2 ? sector(*a_,senseA_,y,*line,k) : facePoint(*a_, senseA_, y[0], y[1]);
            pb = line && line->axis>=2 ? sector(*b_,senseB_,y+2,*line,k) : facePoint(*b_, senseB_, y[2], y[3]);
            if (circularSide_) circularNormal(*b_, y[2], pb);
            const Vec3 ca = pa.p + k * pa.n, cb = pb.p + k * pb.n;
            const Vec3 d = ca - cb;
            f[0] = d.x();
            f[1] = d.y();
            f[2] = d.z();
            f[3] = guide_ ? guideMetric_ * (y[2 + guideAxis_] - guide_->point(s.t)[guideAxis_]) : dot(ca - e[0], T);
            return std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2] + f[3] * f[3]);
        };
        FacePoint pa, pb;
        double f[4];
        double error;
        try {
            error = residual(x, pa, pb, f);
        } catch (const std::domain_error &) {
            return false;
        }
        double J[4][4];
        auto jacobian = [&]() {
            const Vec3 c0 = pa.su + k * pa.nu, c1 = pa.sv + k * pa.nv, c2 = -(pb.su + k * pb.nu), c3 = -(pb.sv + k * pb.nv);
            const Vec3 cols[4] = {c0, c1, c2, c3};
            for (int j = 0; j < 4; ++j) {
                J[0][j] = cols[j].x();
                J[1][j] = cols[j].y();
                J[2][j] = cols[j].z();
                J[3][j] = guide_ ? (j == 2 + guideAxis_ ? guideMetric_ : 0.0) : (j < 2 ? dot(cols[j], T) : 0.0);
            }
        };
        bool converged = error <= tolerance;
        for (int iteration = 0; iteration < 60 && !converged; ++iteration) {
            jacobian();
            double step[4] = {-f[0], -f[1], -f[2], -f[3]};
            if (!solveLinear<4>(J, step)) return false;
            double lambda = 1.0;
            bool improved = false;
            for (int attempt = 0; attempt < 12; ++attempt, lambda *= 0.5) {
                double y[4];
                for (int j = 0; j < 4; ++j) y[j] = x[j] + lambda * step[j];
                const double phase=line ? y[line->axis] : 0.;
                clampToDomain(*a_, y[0], y[1]);
                clampToDomain(*b_, y[2], y[3]);
                if (line) y[line->axis]=phase;
                else if (crease_) for (int j=0;j<4;++j) {
                    lower[j]=std::min(lower[j],y[j]);
                    upper[j]=std::max(upper[j],y[j]);
                }
                FacePoint qa, qb;
                double g[4];
                double next;
                try {
                    next = residual(y, qa, qb, g);
                } catch (const std::domain_error &) {
                    continue;
                }
                if (next < error || next <= tolerance) {
                    std::copy(y, y + 4, x);
                    std::copy(g, g + 4, f);
                    pa = qa;
                    pb = qb;
                    const double previous = error;
                    error = next;
                    improved = true;
                    // Fermo anche quando l'arrotondamento non permette di scendere oltre.
                    converged = error <= tolerance || (lambda == 1.0 && error > 0.5 * previous && error < 1e-12 * scale_);
                    break;
                }
            }
            if (!improved) {
                // Sulle B-spline dei loft l'intersezione delle due superfici
                // offset puo' fermarsi al limite numerico della pezza: il
                // residuo scende di molti ordini ma non fino alla soglia da
                // aritmetica esatta. Accettalo solo dopo la stagnazione e se
                // resta trascurabile rispetto al raggio; i controlli
                // topologici finali verificano comunque i contatti ottenuti.
                converged = error <= std::max(1e-12 * scale_, kFilletSolveTolerance * radius);
                break;
            }
        }
        // Le nuove continuazioni non possono sfruttare il residuo relativo
        // dei vecchi loft per accettare una palla con raggio diverso.
        if (!converged || (accurate_ && error > 1e-12 * scale_)) return false;
        if (line && !(x[line->axis]>=0. && x[line->axis]<=1.)) return false;
        if (guide_) {
            // Le coordinate intrinseche evitano il ripiegamento dei piani
            // normali al vecchio bordo, ma non consentono di oltrepassare una
            // singolarita' geometrica dell'offset o una soluzione imprecisa.
            if (error > 1e-12 * scale_) return false;
            const auto regular = [k](const FacePoint &p) {
                const double E = dot(p.su, p.su), F = dot(p.su, p.sv), G = dot(p.sv, p.sv);
                const Vec3 u = p.su + k * p.nu, v = p.sv + k * p.nv;
                const double a = dot(p.su, u), b = dot(p.su, v), c = dot(p.sv, u), d = dot(p.sv, v);
                const double det = E * G - F * F;
                return a * d - b * c > 1e-12 * det && G * a + E * d - F * (b + c) > 0.0;
            };
            if (!regular(pa) || !regular(pb)) return false;
        }
        // Derivate rispetto a t: J dx = -dF/dt. Il raggio variabile muove anche le superfici offset.
        jacobian();
        // Quanto il residuo sposta i contatti: con le facce quasi tangenti (il
        // raccordo che svanisce dove l'angolo tra le facce va a zero) le due
        // superfici offset si tagliano di striscio e un residuo di 1e-13 sposta
        // la sezione di residuo / sin(angolo / 2). Il fit non puo' scendere sotto.
        const Vec3 ca = pa.p + k * pa.n, cb = pb.p + k * pb.n, center = 0.5 * (ca + cb);
        const double dk = convex_ ? -dr : dr;
        const Vec3 moving = -dk * (pa.n - pb.n);
        double systems[5][4] = {
            {1., 0., 0., 0.}, {0., 1., 0., 0.}, {0., 0., 1., 0.}, {0., 0., 0., 1.},
            {moving.x(), moving.y(), moving.z(), guide_ ? guideMetric_ * guide_->derivative(s.t)[guideAxis_]
                : dot(e[1], T) - dot(center - e[0], dT) - dk * dot(pa.n, T)}
        };
        if (!solveSystems(J, systems)) return false;
        double amplification = 1.0;
        for (int i = 0; i < 4; ++i) {
            const auto &unit = systems[i];
            amplification = std::max({amplification, norm(pa.su * unit[0] + pa.sv * unit[1]), norm(pb.su * unit[2] + pb.sv * unit[3])});
        }
        const auto &rhs = systems[4];
        std::copy(x, x + 4, s.x);
        std::copy(rhs, rhs + 4, s.dx);
        s.crease=line ? line->axis : -1;
        if (line) {
            s.x[line->axis]=line->knot;
            s.dx[line->axis]=0.;
        }
        s.residual = error;
        s.noise = error * amplification;
        const Vec3 dpA = pa.su * rhs[0] + pa.sv * rhs[1], dpB = pb.su * rhs[2] + pb.sv * rhs[3];
        const Vec3 dc = (pa.su + k * pa.nu) * rhs[0] + (pa.sv + k * pa.nv) * rhs[1] + dk * pa.n;
        s.center = center;
        s.dcenter = dc;
        // Arco dal contatto su A a quello su B: punto di mezzo e peso.
        const Vec3 dnA = pa.nu * rhs[0] + pa.nv * rhs[1], dnB = pb.nu * rhs[2] + pb.nv * rhs[3];
        // A raggio evanescente la sottrazione punto-centro perde cifre.
        const bool fromNormals = runout_ || fade_;
        const Vec3 av = fromNormals ? -k * pa.n : pa.p - center, bv = fromNormals ? -k * pb.n : pb.p - center;
        const Vec3 dav = fromNormals ? -dk * pa.n - k * dnA : dpA - dc;
        const Vec3 dbv = fromNormals ? -dk * pb.n - k * dnB : dpB - dc;
        const double r2 = radius * radius;
        const double cosine = fromNormals ? dot(pa.n, pb.n) : dot(av, bv) / r2;
        const double dcosine = fromNormals ? dot(dnA, pb.n) + dot(pa.n, dnB)
            : (dot(dav, bv) + dot(av, dbv)) / r2 - 2.0 * dot(av, bv) * dr / (r2 * radius);
        if (!(1.0 + cosine > 1e-3)) throw std::domain_error("blendEdges: le facce si ripiegano (arco del raccordo vicino a 180 gradi)");
        const Vec3 mid = center + (av + bv) / (1.0 + cosine);
        const Vec3 dmid = dc + (dav + dbv) / (1.0 + cosine) - (av + bv) * (dcosine / ((1.0 + cosine) * (1.0 + cosine)));
        double w = std::sqrt(0.5 * (1.0 + cosine)), dw = dcosine / (4.0 * w);
        if (profile_.rho > 0.0) { w = profile_.rho / (1.0 - profile_.rho); dw = 0.0; }
        if (profile_.conicRadius > 0.0) {
            const Vec3 chord = pb.p - pa.p, dchord = dpB - dpA;
            const Vec3 height = mid - 0.5 * (pa.p + pb.p), dheight = dmid - 0.5 * (dpA + dpB);
            const double h = norm(height), l2 = 0.25 * dot(chord, chord);
            if (!(h > linearResolution())) throw std::domain_error("raccordo conico: sezione degenere");
            w = l2 / (h * profile_.conicRadius);
            dw = (0.5 * dot(chord, dchord) / h - l2 * dot(height, dheight) / (h*h*h)) / profile_.conicRadius;
            const int family = w < 1.0 - 1e-7 ? 0 : w > 1.0 + 1e-7 ? 2 : 1;
            if (std::fabs(radius - size_) < 1e-7 * size_ && profile_.conicFamily >= 0 && family != profile_.conicFamily)
                throw std::domain_error("raccordo conico: il raggio al centro non corrisponde al tipo di conica scelto; modifica raggio o controllo rho");
            if (profile_.conicFamily == 1 && std::fabs(w - 1.0) <= 1e-7) { w = 1.0; dw = 0.0; }
        }
        s.row[0] = {pa.p, 1.0};
        s.drow[0] = {dpA, 0.0};
        s.row[1] = {w * mid, w};
        s.drow[1] = {dw * mid + w * dmid, dw};
        s.row[2] = {pb.p, 1.0};
        s.drow[2] = {dpB, 0.0};
        return true;
    }

    // Smusso: su ciascuna faccia il punto a distanza d dallo spigolo nel piano normale.
    bool solveChamfer(const Vec3 *e, const Vec3 &T, const Vec3 &dT, double d, double tolerance, Section &s, double dd) const {
        s.residual = 0.0;
        for (int side = 0; side < 2; ++side) {
            const Surface &surface = side == 0 ? *a_ : *b_;
            const bool sense = side == 0 ? senseA_ : senseB_;
            // `d` e' la distanza su A; quella su B nella stessa proporzione (continuazione nella misura).
            const double reach = side == 0 ? d : d * sizeB_ / size_;
            double x[2] = {s.x[2 * side], s.x[2 * side + 1]};
            FacePoint p;
            // Nel piano di sezione la distanza ha due soluzioni. Durante
            // una rastremazione la previsione può superare lo spigolo: risolvi
            // soltanto la distanza orientata verso l'interno della faccia.
            const bool oriented = runout_ || (law_ && !profile_.radii.empty());
            const auto inward = [&](const FacePoint &q) {
                return cross(q.n, (side == 0 ? finDirection_ : -finDirection_) * T);
            };
            const auto sign = [&](const FacePoint &q, const Vec3 &r) {
                return oriented && dot(r, inward(q)) < 0.0 ? -1.0 : 1.0;
            };
            auto residual = [&](const double *y, FacePoint &q, double *f) {
                q = facePoint(surface, sense, y[0], y[1]);
                const Vec3 r = q.p - e[0];
                f[0] = sign(q, r) * norm(r) - reach;
                f[1] = dot(r, T);
                return std::hypot(f[0], f[1]);
            };
            double f[2], error;
            try {
                error = residual(x, p, f);
            } catch (const std::domain_error &) {
                return false;
            }
            double J[2][2];
            Vec3 radial;
            auto jacobian = [&]() {
                const Vec3 r = p.p - e[0];
                const double l = norm(r);
                if (!(l > 0.0) && !oriented) return false;
                radial = l > 0.0 ? sign(p, r) * r / l : normalized(inward(p));
                J[0][0] = dot(radial, p.su);
                J[0][1] = dot(radial, p.sv);
                J[1][0] = dot(p.su, T);
                J[1][1] = dot(p.sv, T);
                return true;
            };
            bool converged = error <= tolerance;
            for (int iteration = 0; iteration < 60 && !converged; ++iteration) {
                if (!jacobian()) return false;
                double step[2] = {-f[0], -f[1]};
                if (!solveLinear<2>(J, step)) return false;
                double lambda = 1.0;
                bool improved = false;
                for (int attempt = 0; attempt < 12; ++attempt, lambda *= 0.5) {
                    double y[2] = {x[0] + lambda * step[0], x[1] + lambda * step[1]};
                    clampToDomain(surface, y[0], y[1]);
                    FacePoint q;
                    double g[2], next;
                    try {
                        next = residual(y, q, g);
                    } catch (const std::domain_error &) {
                        continue;
                    }
                    if (next < error || next <= tolerance) {
                        x[0] = y[0];
                        x[1] = y[1];
                        f[0] = g[0];
                        f[1] = g[1];
                        p = q;
                        const double previous = error;
                        error = next;
                        improved = true;
                        converged = error <= tolerance || (lambda == 1.0 && error > 0.5 * previous && error < 1e-12 * scale_);
                        break;
                    }
                }
                if (!improved) {
                    converged = error < 1e-12 * scale_;
                    break;
                }
            }
            if (!converged || !jacobian()) return false;
            s.residual = std::max(s.residual, error);
            const Vec3 r = p.p - e[0];
            const double reachDerivative = side == 0 ? dd : dd * sizeB_ / size_;
            double rhs[2] = {dot(radial, e[1]) + reachDerivative, dot(e[1], T) - dot(r, dT)};
            if (!solveLinear<2>(J, rhs)) return false;
            s.x[2 * side] = x[0];
            s.x[2 * side + 1] = x[1];
            s.dx[2 * side] = rhs[0];
            s.dx[2 * side + 1] = rhs[1];
            const int row = side == 0 ? 0 : 2;
            s.row[row] = {p.p, 1.0};
            s.drow[row] = {p.su * rhs[0] + p.sv * rhs[1], 0.0};
        }
        s.row[1] = 0.5 * (s.row[0] + s.row[2]);
        s.drow[1] = 0.5 * (s.drow[0] + s.drow[2]);
        s.center = s.row[1].p;
        s.dcenter = s.drow[1].p;
        return true;
    }

    CurvePtr<3> edge_;
    SurfacePtr a_, b_;
    bool senseA_, senseB_;
    double size_, sizeB_;
    bool chamfer_, convex_;
    double scale_;
    bool crease_ = false;
    struct Jump {double at,span; Vec3 delta;};
    std::vector<Jump> jumps_;
    CurvePtr<2> guide_;
    int guideAxis_ = 0;
    double guideMetric_ = 1.0;
    bool accurate_ = false, fade_ = false, circularSide_ = false;
    std::vector<double> ballCuts_;
};

// Righe della superficie lungo lo spigolo: cubiche di Hermite a tratti (omogenee).
struct RowFit {
    std::vector<double> breaks;
    std::vector<std::vector<HPoint>> poles;  // per riga: 3 N + 1 poli omogenei
    double error = 0.0;
};

// Raccordo di uno spigolo: le sezioni (in cache) e la superficie.
class EdgeBlend {
public:
    EdgeBlend(const SectionSolver &solver, CurvePtr<3> curve, const Interval &range, bool trackContacts)
        : solver_(solver), curve_(std::move(curve)), range_(range), trackContacts_(trackContacts) {}

    void seed(const Section &s) { cache_[s.t] = s; }
    const Section &section(double t, bool left = false) {
        const auto found = cache_.find(t);
        if (found != cache_.end() && !left) return found->second;
        // Dalla sezione in cache piu' vicina.
        auto above = cache_.lower_bound(t);
        const Section *nearest = nullptr;
        if (above != cache_.end()) nearest = &above->second;
        if (above != cache_.begin()) {
            const Section &below = std::prev(above)->second;
            if (!nearest || std::fabs(below.t - t) < std::fabs(nearest->t - t)) nearest = &below;
        }
        if (!nearest) throw std::logic_error("blendEdges: sezioni senza seme");
        const Section s = solver_.follow(t, left, *nearest);
        if (left) {
            leftCache_[t] = s;
            return leftCache_[t];
        }
        return cache_[t] = s;
    }

    RowFit fit() { return fit(range_); }
    RowFit fit(const Interval &range) {
        if (!trackContacts_) return fitImpl(range, false);
        const auto savedCache = cache_, savedLeft = leftCache_;
        try {
            auto result = fitImpl(range, true);
            cache_ = savedCache; leftCache_ = savedLeft;
            return result;
        } catch (const std::domain_error &) {
            // I campioni di continuazione influenzano Newton. Ripartire dallo
            // stesso stato anche per il percorso precedente del fit.
            cache_ = savedCache; leftCache_ = savedLeft;
            return fitImpl(range, false);
        }
    }
    RowFit fitImpl(const Interval &range, bool trackContacts) {
        const Interval range_ = range;
        const bool chamfer = solver_.chamfer();
        const std::vector<int> rows = chamfer ? std::vector<int>{0, 2} : std::vector<int>{0, 1, 2};
        std::vector<double> breaks = curve_->breakpoints(range_);
        for (double t : solver_.profileBreaks()) if (t > range_.lo && t < range_.hi) breaks.push_back(t);
        std::sort(breaks.begin(), breaks.end());
        breaks.erase(std::unique(breaks.begin(), breaks.end()), breaks.end());
        // Un nodo a meno della risoluzione da un altro (lo spigolo di una
        // booleana rifilato appena prima di un nodo della curva tracciata)
        // darebbe un tratto di lunghezza nulla, con le sezioni dei due
        // estremi uguali e derivate senza significato: non e' un punto della
        // geometria e si toglie (gli estremi del tratto restano).
        for (std::size_t k = 1; k < breaks.size();) {
            if (distance(curve_->point(breaks[k - 1]), curve_->point(breaks[k])) > linearResolution()) {
                ++k;
                continue;
            }
            breaks.erase(breaks.begin() + std::ptrdiff_t(k + 1 == breaks.size() && k > 1 ? k - 1 : k));
        }
        // Una sola sezione non definisce alcuna campata. Segnala il
        // fallimento geometrico prima di costruire i poli della superficie.
        if (breaks.size() < 2)
            throw std::domain_error("blendEdges: tratto di raccordo senza campate risolvibili");
        if (trackContacts) {
            const auto roots = solver_.contactBreaks(range_, breaks, [&](double t) {
                const auto &at = section(t);
                return detail::BlendContactSample{{at.x[0], at.x[1], at.x[2], at.x[3]},
                    {at.dx[0], at.dx[1], at.dx[2], at.dx[3]}, at.crease};
            });
            breaks.insert(breaks.end(), roots.begin(), roots.end());
            std::sort(breaks.begin(), breaks.end());
            breaks.erase(std::unique(breaks.begin(), breaks.end()), breaks.end());
        }
        const std::set<double> knots(breaks.begin(), breaks.end());
        std::vector<double> start;
        for (std::size_t k = 0; k + 1 < breaks.size(); ++k) {
            const double a = breaks[k], b = breaks[k + 1];
            const int pieces = std::max(1, int(std::ceil(8.0 * (b - a) / range_.length())));
            for (int j = 0; j < pieces; ++j) start.push_back(a + (b - a) * j / pieces);
        }
        start.push_back(range_.hi);
        RowFit result;
        result.breaks.push_back(start.front());
        result.poles.assign(rows.size(), {});
        {
            const Section &first = section(start.front());
            for (std::size_t r = 0; r < rows.size(); ++r) result.poles[r].push_back(first.row[rows[r]]);
        }
        // Intervalli da interpolare con l'errore dell'intervallo padre (0: nessuno).
        struct Span {
            double a, b, parentError;
        };
        std::vector<Span> pending;
        for (std::size_t k = start.size() - 1; k > 0; --k) pending.push_back({start[k - 1], start[k], 0.0});
        int guard = 0;
        while (!pending.empty()) {
            if (++guard > 40000) throw std::domain_error("blendEdges: spigolo troppo complesso da raccordare");
            const auto [a, b, parentError] = pending.back();
            pending.pop_back();
            const double h = b - a;
            // L'evento della sponda può cadere sul nodo della guida.
            // Se il nuovo intervallo è sotto la risoluzione di entrambi
            // i controlli del fit, le differenze unilaterali amplificano
            // il rumore fino a invertire le normali. Scartare il tentativo
            // con eventi e rifare il fit verificato sulla guida originale.
            if (trackContacts && h <= 1e-9 * range_.length() &&
                distance(curve_->point(a),curve_->point(b)) <= linearResolution())
                throw std::domain_error("blendEdges: campata di contatto non risolvibile");
            const auto endpoint = [&](double t, int side) {
                // La derivata implicita ha dr/dt nullo sul taglio della sfera.
                // Una differenza finita qui introdurrebbe un angolo artificiale.
                if (solver_.atBall(t)) return section(t, side < 0);
                Section value = section(t);
                if (knots.count(t) && !solver_.analyticRunout() && !solver_.tangentRunoutTip(t)) {
                    // Punto condiviso e jet dal lato interno. Derivare le
                    // posizioni delle sezioni evita il Jacobiano sul nodo
                    // e la cancellazione delle derivate degli appoggi.
                    // La differenza quadratica usa tre punti interni: il
                    // successivo controllo del fit raffina il suo errore.
                    const double delta = .01*h;
                    const auto first = section(t+side*delta), second = section(t+side*2*delta), third = section(t+side*3*delta);
                    const auto half = section(t+side*.5*delta), threeHalves = section(t+side*1.5*delta);
                    HPoint limit[3], refinedLimit[3];
                    for (int row = 0; row < 3; ++row) {
                        value.drow[row] = (side/(2*delta))*(-5.0*first.row[row]+8.0*second.row[row]-3.0*third.row[row]);
                        limit[row] = 3.0*first.row[row]-3.0*second.row[row]+third.row[row];
                        refinedLimit[row] = 3.0*half.row[row]-3.0*first.row[row]+threeHalves.row[row];
                    }
                    double uncertainty = 0, change = 0;
                    for (double v : {0.,.25,.5,.75,1.}) {
                        const auto refined = sectionPoint(refinedLimit,chamfer,v);
                        uncertainty = std::max(uncertainty,distance(refined,sectionPoint(value.row,chamfer,v)));
                        change = std::max(change,distance(refined,sectionPoint(limit,chamfer,v)));
                    }
                    // Solo uno scarto stabile dimezzando il passo e sotto
                    // la risoluzione sorgente e' un limite numerico. Il
                    // troncamento della differenza finita deve invece
                    // continuare a raffinarsi fino al budget nominale.
                    if (change <= .5*uncertainty && uncertainty <= linearResolution())
                        value.endpointUncertainty = uncertainty;
                }
                return value;
            };
            const Section sa = endpoint(a, 1), sb = endpoint(b, -1);
            double error = 0.0;
            // Alla punta di un raccordo che svanisce il Jacobiano puo' essere
            // singolare solo nell'estremo: la sua stima di rumore non limita
            // l'accuratezza dell'intero tratto. Misura il condizionamento nei
            // punti interni confrontati sotto, cosi' il fit raffina fino alla
            // piccola zona effettivamente mal condizionata.
            const double endpointUncertainty = std::max(sa.endpointUncertainty,sb.endpointUncertainty);
            double numericalFloor = std::max(sa.residual,sb.residual);
            for (double f : {0.2, 0.5, 0.8}) {
                const Section &exact = section(a + f * h);
                numericalFloor = std::max({numericalFloor, exact.residual, exact.noise});
                const double h00 = (1 + 2 * f) * (1 - f) * (1 - f), h10 = f * (1 - f) * (1 - f), h01 = f * f * (3 - 2 * f), h11 = f * f * (f - 1);
                HPoint fitted[3];
                for (int r = 0; r < 3; ++r)
                    fitted[r] = h00 * sa.row[r] + (h10 * h) * sa.drow[r] + h01 * sb.row[r] + (h11 * h) * sb.drow[r];
                if (!chamfer && !(fitted[1].w > 0.0)) throw std::domain_error("blendEdges: peso del raccordo non valido");
                for (double v : {0.0, 0.25, 0.5, 0.75, 1.0})
                    error = std::max(error, distance(sectionPoint(fitted, chamfer, v), sectionPoint(exact.row, chamfer, v)));
                // Il percorso classico non deve tornare indietro nei piani
                // normali al vecchio bordo. Il percorso intrinseco controlla
                // invece monotonia del parametro e regolarita' degli offset.
                // Il confronto con la vecchia tangente non vale per quella
                // parametrizzazione della nuova curva dei centri.
                const Vec3 tangent = curve_->derivative(a + f * h);
                if (!solver_.intrinsicGuide() && (!(dot(exact.drow[0].p, tangent) > 0.0) || !(dot(exact.drow[2].p, tangent) > 0.0)))
                    throw std::domain_error("blendEdges: raggio maggiore del raggio di curvatura delle facce lungo lo spigolo");
            }
            // Dimezzando l'intervallo l'errore della cubica cala di circa 16
            // volte; se resta almeno la meta' di quello del padre ed e' vicino
            // alla soglia numerica, lo scarto e' il rumore delle sezioni (la
            // stima di Section::noise puo' essere ottimista di qualche volta).
            const bool noise = parentError > 0.0 && error >= 0.5 * parentError && error <= 16.0 * numericalFloor;
            if (error > std::max({solver_.fitTolerance(),numericalFloor,endpointUncertainty}) && !noise && h > 1e-9 * range_.length()) {
                const double m = 0.5 * (a + b);
                pending.push_back({m, b, error});
                pending.push_back({a, m, error});
                continue;
            }
            // Un salto dei contatti non diventa rumore solo perche' il
            // tratto e' ormai minuscolo: attraversa una piega interna della
            // superficie. Accettarlo crea pezze con contorni non proiettabili.
            if (h <= 1e-9 * range_.length() && error > std::max(1e-6 * solver_.size(), 16.0 * numericalFloor))
                throw std::domain_error("blendEdges: discontinuita' interna della superficie lungo il raccordo; "
                                        "regolarizza la tangenza della superficie o suddividila prima di raccordare");
            result.error = std::max(result.error, error);
            for (std::size_t r = 0; r < rows.size(); ++r) {
                std::vector<HPoint> &p = result.poles[r];
                const int row = rows[r];
                p.push_back(sa.row[row] + (h / 3.0) * sa.drow[row]);
                p.push_back(sb.row[row] - (h / 3.0) * sb.drow[row]);
                p.push_back(sb.row[row]);
            }
            result.breaks.push_back(b);
        }
        return result;
    }

    static std::shared_ptr<BSplineSurface> surface(const RowFit &fit, bool chamfer) {
        std::vector<double> uKnots;
        for (std::size_t k = 0; k < fit.breaks.size(); ++k) {
            const int multiplicity = (k == 0 || k + 1 == fit.breaks.size()) ? 4 : 3;
            for (int j = 0; j < multiplicity; ++j) uKnots.push_back(fit.breaks[k]);
        }
        const int uCount = int(fit.poles[0].size()), vCount = int(fit.poles.size());
        std::vector<Vec3> poles(std::size_t(uCount * vCount));
        std::vector<double> weights;
        if (!chamfer) weights.resize(poles.size());
        for (int i = 0; i < uCount; ++i)
            for (int j = 0; j < vCount; ++j) {
                const HPoint &h = fit.poles[std::size_t(j)][std::size_t(i)];
                if (!(h.w > 0.0)) throw std::domain_error("blendEdges: peso del raccordo non valido");
                poles[std::size_t(i * vCount + j)] = h.p / h.w;
                if (!chamfer) weights[std::size_t(i * vCount + j)] = h.w;
            }
        const std::vector<double> vKnots = chamfer ? std::vector<double>{0, 0, 1, 1} : std::vector<double>{0, 0, 0, 1, 1, 1};
        return std::make_shared<BSplineSurface>(3, chamfer ? 1 : 2, uKnots, vKnots, uCount, vCount, poles, weights);
    }

private:
    const SectionSolver &solver_;
    CurvePtr<3> curve_;
    Interval range_;
    bool trackContacts_;
    std::map<double, Section> cache_, leftCache_;
};

// Tangente della fin (nel suo verso) all'inizio o alla fine.
Vec3 finTangent(const Body &body, FinId f, bool atEnd) {
    const Fin &fin = body.fin(f);
    const Edge &edge = body.edge(fin.edge);
    const bool hi = fin.sense == atEnd;
    Vec3 d[2];
    if (hi) edge.curve->evaluateLeft(edge.range.hi, 1, d);
    else edge.curve->evaluate(edge.range.lo, 1, d);
    const Vec3 t = normalized(d[1]);
    return fin.sense ? t : -t;
}

// Normale uscente della faccia nel punto (vicino alla faccia).
Vec3 faceNormal(const Body &body, FaceId f, const Vec3 &p) {
    const Face &face = body.face(f);
    const SurfaceProjection q = projectPoint(*face.surface, p);
    const Vec3 n = normalAt(*face.surface, q.u, q.v);
    return face.sense ? n : -n;
}

// Lo spigolo c tra due facce B e i suoi prolungamenti tangenti tra le stesse
// due facce attraverso vertici con due soli spigoli: una cucitura divisa da
// un'estensione (fk_sheet) e' un solo bordo per il contatto che la attraversa.
std::vector<EdgeId> seamChain(detail::VertexEdges &adjacency, EdgeId c) {
    const Body &body = adjacency.body();
    std::vector<EdgeId> chain{c};
    const Edge &first = body.edge(c);
    if (!first.forward.valid() || !first.backward.valid()) return chain;
    const FaceId f0 = body.finFace(first.forward), f1 = body.finFace(first.backward);
    const auto tangentAt = [&](EdgeId e, VertexId v) {
        const Edge &edge = body.edge(e);
        Vec3 values[2];
        if (body.edgeEnd(e) == v) {
            edge.curve->evaluateLeft(edge.range.hi, 1, values);
            return normalized(values[1]);  // in arrivo
        }
        edge.curve->evaluate(edge.range.lo, 1, values);
        return normalized(-values[1]);     // in arrivo percorrendo l'edge al contrario
    };
    for (bool atEnd : {true, false}) {
        EdgeId current = c;
        VertexId v = atEnd ? body.edgeEnd(c) : body.edgeStart(c);
        // Ogni passo aggiunge uno spigolo nuovo. La prima ripetizione chiude la visita.
        for (;;) {
            const auto at = adjacency.at(v);
            if (at.size() != 2) break;
            const EdgeId next = at[0] == current ? at[1] : at[0];
            if (next == current || std::find(chain.begin(), chain.end(), next) != chain.end()) break;
            const Edge &n = body.edge(next);
            if (!n.forward.valid() || !n.backward.valid()) break;
            const FaceId g0 = body.finFace(n.forward), g1 = body.finFace(n.backward);
            if (!((g0 == f0 && g1 == f1) || (g0 == f1 && g1 == f0))) break;
            // Continuazione tangente: la tangente in arrivo su current e quella in partenza su next.
            if (dot(tangentAt(current, v), -tangentAt(next, v)) < 1.0 - 1e-6) break;
            chain.push_back(next);
            v = body.edgeStart(next) == v ? body.edgeEnd(next) : body.edgeStart(next);
            current = next;
        }
    }
    return chain;
}

// Giunti tra fin consecutive della catena (nel loop della faccia A):
//  - Smooth: tangenti, solo i due spigoli nel vertice, stessa faccia B;
//  - Split: tangenti, un terzo spigolo c tra due facce B tangenti tra loro
//    (una circonferenza divisa dalle pezze di un loft o di uno sweep): il
//    raccordo passa da una faccia all'altra dove il contatto attraversa c;
//  - SplitA: come Split, ma B continua e cambia il supporto A;
//  - Mitre: angolo vivo convesso di A con il terzo spigolo c tra le facce B:
//    i due raccordi si tagliano lungo la loro intersezione;
//  - Cross: lo spigolo prosegue tangente su un'altra coppia di facce (A', B')
//    tangenti ad A e B lungo gli spigoli del vertice (i fianchi di uno sweep
//    dove il percorso passa da un segmento a un arco): la stessa sezione.
enum class Joint { Smooth, Split, SplitA, Mitre, MitreA, Cross };

struct ChainFin {
    FinId fin;  // fin della faccia A
    EdgeId edge;
    FaceId a, b;
    bool sense = true;
    double start = 0.0, end = 0.0;  // parametri dell'edge all'inizio e alla fine della fin
};

struct LoopChain {
    FaceId a;
    std::vector<ChainFin> fins;
    bool closed = false;
    std::vector<Joint> joints;     // joints[i]: tra fins[i] e fins[i + 1] (chiusa: anche tra l'ultima e la prima)
    std::vector<EdgeId> third;     // lo spigolo c del giunto (Split, Mitre); Cross: lo spigolo tra A e A'
    std::vector<EdgeId> fourth;    // Cross: lo spigolo tra B e B'
};

ChainFin chainFin(const Body &body, FinId f) {
    ChainFin c;
    c.fin = f;
    c.edge = body.fin(f).edge;
    c.a = body.finFace(f);
    c.b = body.finFace(body.otherFin(f));
    c.sense = body.fin(f).sense;
    const Interval &r = body.edge(c.edge).range;
    c.start = c.sense ? r.lo : r.hi;
    c.end = c.sense ? r.hi : r.lo;
    return c;
}

// Il giunto nel vertice tra la fin `in` e la fin `out` di A (eccezione se non gestito).
Joint classifyJoint(detail::VertexEdges &adjacency, FinId in, FinId out, EdgeId &third, bool allowConcave = false) {
    const Body &body = adjacency.body();
    third = EdgeId();
    const VertexId v = body.finEnd(in);
    const auto at = adjacency.at(v);
    const FaceId bIn = body.finFace(body.otherFin(in)), bOut = body.finFace(body.otherFin(out));
    const Vec3 tIn = finTangent(body, in, true), tOut = finTangent(body, out, false);
    const bool tangent = dot(tIn, tOut) >= 1.0 - kSmooth;
    const std::size_t own = body.fin(in).edge == body.fin(out).edge ? 1 : 2;
    if (at.size() == own) {
        if (!tangent) throw std::domain_error("blendEdges: angolo vivo tra i raccordi senza spigolo tra i fianchi (non gestito)");
        if (bIn != bOut) throw std::domain_error("blendEdges: vertice della catena non gestito");
        return Joint::Smooth;
    }
    if (at.size() != own + 1) throw std::domain_error("blendEdges: vertice della catena con piu' di tre spigoli (non gestito)");
    for (EdgeId e : at)
        if (e != body.fin(in).edge && e != body.fin(out).edge) third = e;
    const Edge &c = body.edge(third);
    if (!c.curve || body.isLaminar(third)) throw std::domain_error("blendEdges: vertice della catena non gestito");
    const FaceId f0 = body.finFace(c.forward), f1 = body.finFace(c.backward);
    if (!((f0 == bIn && f1 == bOut) || (f0 == bOut && f1 == bIn)))
        throw std::domain_error("blendEdges: lo spigolo nel vertice della catena non separa i fianchi dei raccordi");
    const Vec3 p = body.vertex(v).point;
    if (tangent) {
        if (dot(faceNormal(body, bIn, p), faceNormal(body, bOut, p)) < 1.0 - 1e-6)
            throw std::domain_error("blendEdges: angolo vivo tra i fianchi in un vertice liscio della catena (non gestito)");
        return Joint::Split;
    }
    const Vec3 nA = faceNormal(body, body.finFace(in), p);
    // La faccia A sta a sinistra delle fin: una svolta a sinistra e' un angolo convesso di A.
    if (!allowConcave && dot(cross(tIn, tOut), nA) <= 0.0)
        throw std::domain_error("blendEdges: angoli vivi concavi della catena non selezionati");
    return Joint::Mitre;
}

// Continuazione tangente su un'altra coppia di facce nel vertice con quattro
// spigoli alla fine (forward) o all'inizio della fin f: la fin di A' che
// continua f e gli spigoli tra A e A' e tra B e B' (tangenti). Non valida se non c'e'.
FinId crossContinuation(detail::VertexEdges &adjacency, FinId f, bool forward, EdgeId &jA, EdgeId &jB, const std::set<int> &selected) {
    const Body &body = adjacency.body();
    const VertexId v = forward ? body.finEnd(f) : body.finStart(f);
    const auto at = adjacency.at(v);
    if (at.size() != 4) return FinId();
    const FinId junction = forward ? body.fin(f).next : body.fin(f).previous;
    const FinId twin = body.otherFin(junction);
    if (!twin.valid()) return FinId();
    const FinId g = forward ? body.fin(twin).next : body.fin(twin).previous;
    if (g == f || body.fin(g).edge == body.fin(f).edge || !body.otherFin(g).valid()) return FinId();
    const Vec3 tf = finTangent(body, f, forward), tg = finTangent(body, g, !forward);
    const bool explicitlySelected = selected.count(body.fin(g).edge.index);
    if (dot(tf, tg) < 1.0 - (explicitlySelected ? kCrossSmooth : kSmooth)) return FinId();
    const Vec3 p = body.vertex(v).point;
    const FaceId a = body.finFace(f), a2 = body.finFace(g), b = body.finFace(body.otherFin(f)), b2 = body.finFace(body.otherFin(g));
    if (a == a2 || b == b2) return FinId();
    jA = body.fin(junction).edge;
    jB = EdgeId();
    for (EdgeId e : at)
        if (e != jA && e != body.fin(f).edge && e != body.fin(g).edge) jB = e;
    if (!jB.valid()) return FinId();
    const Edge &eb = body.edge(jB);
    const FaceId f0 = body.finFace(eb.forward), f1 = body.finFace(eb.backward);
    if (!((f0 == b && f1 == b2) || (f0 == b2 && f1 == b))) return FinId();
    const double smoothA = dot(faceNormal(body, a, p), faceNormal(body, a2, p));
    const double smoothB = dot(faceNormal(body, b, p), faceNormal(body, b2, p));
    const double normalTolerance = explicitlySelected ? kCrossSmooth : 1e-9;
    if (smoothA < 1.0 - normalTolerance || smoothB < 1.0 - normalTolerance) return FinId();
    return g;
}

// Divide soltanto il bordo tangente che esce da un estremo selezionato.
// Gli archi degli smussi piano/cilindro conservano la regola della freccia;
// sugli altri tratti la lunghezza e' limitata per lasciare parte del bordo.
std::map<int, BlendRunout> splitBlendRunouts(Body &body, std::vector<EdgeId> &edges,
        double size, bool chamfer, const std::map<int, ChamferSides> &sides,
        std::map<int, int> &edgeSources, std::set<int> &zeroEnds) {
    std::map<int, std::vector<BlendRunout>> additions;
    std::set<int> selected;
    for (EdgeId e : edges) selected.insert(e.index);
    for (EdgeId e : edges) {
        const Edge &edge = body.edge(e);
        detail::VertexEdges adjacency(body);
        for (bool forward : {false, true}) {
            cancellationPoint();
            EdgeId firstSeam, secondSeam;
            FinId source = edge.forward;
            FinId next = crossContinuation(adjacency, source, forward, firstSeam, secondSeam, selected);
            // Un supporto comune puo' continuare, mentre il fianco cambia.
            if (!next.valid()) for (FinId fin : {edge.forward, edge.backward}) {
                const bool along = fin == edge.forward ? forward : !forward;
                const FinId candidate = along ? body.fin(fin).next : body.fin(fin).previous;
                const FinId mate = body.otherFin(candidate);
                if (!mate.valid() || body.fin(candidate).edge == e
                    || dot(finTangent(body, fin, along), finTangent(body, candidate, !along)) < 1.0 - kSmooth)
                    continue;
                const Vec3 joint = body.vertex(along ? body.finEnd(fin) : body.finStart(fin)).point;
                if (dot(faceNormal(body, body.finFace(body.otherFin(fin)), joint),
                        faceNormal(body, body.finFace(mate), joint)) < 1.0 - kSmooth)
                    continue;
                source = fin;
                next = candidate;
                break;
            }
            if (!next.valid()) continue;
            const EdgeId candidate = body.fin(next).edge;
            if (selected.count(candidate.index)) continue;
            const Edge &rim = body.edge(candidate);
            if (!rim.curve) continue;
            const auto *circle = dynamic_cast<const Circle<3> *>(rim.curve.get());
            const CurveType type = rim.curve->type();
            if (!circle && type != CurveType::BSpline && type != CurveType::Line) continue;
            const VertexId joint = forward ? body.finEnd(edge.forward) : body.finStart(edge.forward);
            const bool zeroAtStart = body.edgeEnd(candidate) == joint;
            if (body.edgeStart(candidate) == body.edgeEnd(candidate)) continue;
            const auto generic = [&] {
                const double tolerance = linearResolution();
                const double total = arcLength(*rim.curve, rim.range);
                const auto side = sides.find(e.index);
                const double nominal = side == sides.end() ? size : std::max(side->second.onReference, side->second.onOther);
                const double length = std::min(4.0 * nominal, 0.45 * total);
                if (!(length > tolerance)) throw std::domain_error("bordo troppo corto per la chiusura tangente");
                double lo = rim.range.lo, hi = rim.range.hi;
                for (int k = 0; k < 48; ++k) {
                    const double mid = 0.5 * (lo + hi);
                    const Interval part = zeroAtStart ? Interval{mid, rim.range.hi} : Interval{rim.range.lo, mid};
                    if ((arcLength(*rim.curve, part) < length) != zeroAtStart) lo = mid;
                    else hi = mid;
                }
                const double cut = 0.5 * (lo + hi);
                const Interval part = zeroAtStart ? Interval{cut, rim.range.hi} : Interval{rim.range.lo, cut};
                Vec3 before[2], after[2];
                rim.curve->evaluateLeft(cut, 1, before);
                rim.curve->evaluate(cut, 1, after);
                if (!(part.length() > 0.0) || !(norm(before[1]) > 0.0 && norm(after[1]) > 0.0)
                    || dot(normalized(before[1]), normalized(after[1])) < 1.0 - kSmooth)
                    throw std::domain_error("la chiusura cade su un punto singolare o con tangenti distinte");
                additions[candidate.index].push_back({part, zeroAtStart, {}, {}, 0.0});
            };
            if (!chamfer || !circle) {
                generic();
                continue;
            }

            const Face &a = body.face(body.finFace(next));
            const Face &b = body.face(body.finFace(body.otherFin(next)));
            const bool planeFirst = a.surface->type() == SurfaceType::Plane;
            const Face &cap = planeFirst ? a : b, &wall = planeFirst ? b : a;
            const auto *plane = dynamic_cast<const Plane *>(cap.surface.get());
            const auto *cylinder = dynamic_cast<const CylindricalSurface *>(wall.surface.get());
            if (!plane || !cylinder || !wall.sense) {
                generic();
                continue;
            }
            const Vec3 normal = (cap.sense ? 1.0 : -1.0) * plane->frame().zDir();
            const Vec3 axis = cylinder->frame().zDir();
            const double tol = linearResolution();
            const Vec3 fromAxis = circle->center() - cylinder->frame().origin();
            const double radius = circle->radius();
            if (norm(cross(normal, axis)) * radius > tol
                || norm(cross(normal, cross(circle->xAxis(), circle->yAxis()))) * radius > tol
                || std::fabs(dot(normal, circle->center() - plane->frame().origin())) > tol
                || norm(cross(axis, fromAxis)) > tol || std::fabs(circle->radius() - cylinder->radius()) > tol)
                continue;
            const FinId capFin = planeFirst ? next : body.otherFin(next);
            const double mid = 0.5 * (rim.range.lo + rim.range.hi);
            const Vec3 tangent = (body.fin(capFin).sense ? 1.0 : -1.0) * circle->derivative(mid);
            if (dot(cross(normal, tangent), circle->point(mid) - circle->center()) >= 0.0) continue;

            double width = size;
            if (const auto option = sides.find(e.index); option != sides.end()) {
                const auto [a, b] = detail::chamferDistances(body, e, option->second);
                width = (planeFirst == (source == edge.forward)) ? a : b;
            }
            if (!(width < circle->radius() - tol))
                throw std::domain_error("Smusso: distanza troppo grande per la chiusura tangente sull'arco");
            const double sweep = 2.0 * std::asin(std::sqrt(width / (2.0 * radius)));
            const double cut = zeroAtStart ? rim.range.hi - sweep : rim.range.lo + sweep;
            const double margin = tol / radius;
            if (!(cut > rim.range.lo + margin && cut < rim.range.hi - margin))
                throw std::domain_error("Smusso: arco troppo corto per la chiusura tangente");
            const Interval range = zeroAtStart ? Interval{cut, rim.range.hi} : Interval{rim.range.lo, cut};
            additions[candidate.index].push_back({range, zeroAtStart, circle->center(), normal, radius});
        }
    }
    if (additions.empty())
        throw std::domain_error("nessun bordo tangente compatibile con la selezione");
    std::map<int, BlendRunout> result;
    for (auto &[index, parts] : additions) {
        const EdgeId rim(index);
        const auto curve = body.edge(rim).curve;
        const auto cutAt = [](const BlendRunout &part) { return part.zeroAtStart ? part.range.lo : part.range.hi; };
        std::sort(parts.begin(), parts.end(), [&](const auto &a, const auto &b) { return cutAt(a) > cutAt(b); });
        if (parts.size() > 2 || (parts.size() == 2
            && (!parts[0].zeroAtStart || parts[1].zeroAtStart
                || !(cutAt(parts[0]) > cutAt(parts[1]))
                || arcLength(*curve, {cutAt(parts[1]), cutAt(parts[0])}) <= linearResolution())))
            throw std::domain_error("le due chiusure tangenti si sovrappongono sul bordo");
        for (const BlendRunout &part : parts) {
            const double t = cutAt(part);
            const auto split = body.semv(rim, curve->point(t), t);
            const EdgeId run = part.zeroAtStart ? split.edge : rim;
            edgeSources[split.edge.index] = index;
            zeroEnds.insert(split.vertex.index);
            edges.push_back(run);
            result.emplace(run.index, part);
        }
    }
    return result;
}

// Passaggio tangente con B comune e A divisa: percorri il loop opposto
// al contrario, mantenendo A a sinistra e B a destra della catena.
FinId splitAContinuation(detail::VertexEdges &adjacency, FinId f, bool forward, EdgeId &third, const std::set<int> &selected, Joint &kind) {
    const Body &body = adjacency.body();
    const VertexId v = forward ? body.finEnd(f) : body.finStart(f);
    if (adjacency.at(v).size() != 3) return FinId();
    const FinId twin = body.otherFin(f);
    if (!twin.valid()) return FinId();
    const FinId alongB = forward ? body.fin(twin).previous : body.fin(twin).next;
    const FinId g = body.otherFin(alongB);
    if (!g.valid() || g == f || body.finFace(g) == body.finFace(f)) return FinId();
    const Vec3 tf = finTangent(body, f, forward), tg = finTangent(body, g, !forward);
    if (dot(tf, tg) < 1.0 - kSmooth && !selected.count(body.fin(g).edge.index))
        return FinId();
    // I giunti vivi sul supporto opposto richiedono la selezione esplicita.
    try {
        const Joint j = forward ? classifyJoint(adjacency, alongB, twin, third, selected.count(body.fin(g).edge.index))
                                : classifyJoint(adjacency, twin, alongB, third, selected.count(body.fin(g).edge.index));
        if (j == Joint::Split)
            return g;
        if (j == Joint::Mitre && selected.count(body.fin(g).edge.index)) {
            kind = Joint::MitreA;
            return g;
        }
        return FinId();
    } catch (const std::domain_error &) { return FinId(); }
}

// La catena lungo il loop della faccia della fin `seed` (A), con le fin i cui edge sono scelti.
LoopChain chainAlong(detail::VertexEdges &adjacency, FinId seed, const std::set<int> &selected, bool propagate, const std::set<int> *zeroEnds = nullptr) {
    const Body &body = adjacency.body();
    LoopChain chain;
    chain.a = body.finFace(seed);
    if (body.finFace(body.otherFin(seed)) == chain.a) throw std::domain_error("blendEdges: spigolo interno a una faccia");
    std::vector<FinId> fins{seed};
    std::vector<Joint> joints;
    std::vector<EdgeId> thirds, fourths;
    const auto continues = [&](FinId from, FinId to, bool forward) {
        // Scelto, o tangente (propagazione: un raccordo non puo' finire in un vertice liscio).
        if (!body.otherFin(to).valid()) return false;
        if (selected.count(body.fin(to).edge.index)) return true;
        if (!propagate) return false;
        const Vec3 a = forward ? finTangent(body, from, true) : finTangent(body, to, true);
        const Vec3 b = forward ? finTangent(body, to, false) : finTangent(body, from, false);
        return dot(a, b) >= 1.0 - kSmooth && body.finFace(body.otherFin(to)) != body.finFace(to);
    };
    FinId f = seed;
    while (true) {
        if (zeroEnds && zeroEnds->count(body.finEnd(f).index)) break;
        const FinId next = body.fin(f).next;
        EdgeId third, fourth;
        FinId g;
        Joint j = Joint::Smooth;
        if (continues(f, next, true)) {
            g = next;
            j = classifyJoint(adjacency, f, next, third, selected.count(body.fin(next).edge.index));
        } else {
            j = Joint::SplitA;
            g = splitAContinuation(adjacency, f, true, third, selected, j);
            if (!g.valid()) {
                g = crossContinuation(adjacency, f, true, third, fourth, selected);
                if (!g.valid()) break;
                j = Joint::Cross;
            }
        }
        if (!propagate && !selected.count(body.fin(g).edge.index)) break;
        joints.push_back(j);
        thirds.push_back(third);
        fourths.push_back(fourth);
        if (g == seed) {
            chain.closed = true;
            break;
        }
        if (std::find(fins.begin(), fins.end(), g) != fins.end()) throw std::domain_error("blendEdges: catena dei raccordi che si richiude male");
        fins.push_back(g);
        f = g;
    }
    if (!chain.closed) {
        f = seed;
        while (true) {
            if (zeroEnds && zeroEnds->count(body.finStart(f).index)) break;
            const FinId previous = body.fin(f).previous;
            EdgeId third, fourth;
            FinId g;
            Joint j = Joint::Smooth;
            if (previous != fins.back() && continues(f, previous, false)) {
                g = previous;
                j = classifyJoint(adjacency, previous, f, third, selected.count(body.fin(previous).edge.index));
            } else {
                j = Joint::SplitA;
                g = splitAContinuation(adjacency, f, false, third, selected, j);
                if (!g.valid()) {
                    g = crossContinuation(adjacency, f, false, third, fourth, selected);
                    j = Joint::Cross;
                }
                if (!g.valid() || g == fins.back()) break;
            }
            if (std::find(fins.begin(), fins.end(), g) != fins.end()) break;
            if (!propagate && !selected.count(body.fin(g).edge.index)) break;
            fins.insert(fins.begin(), g);
            joints.insert(joints.begin(), j);
            thirds.insert(thirds.begin(), third);
            fourths.insert(fourths.begin(), fourth);
            f = g;
        }
    }
    for (FinId g : fins) chain.fins.push_back(chainFin(body, g));
    chain.joints = joints;
    chain.third = thirds;
    chain.fourth = fourths;
    return chain;
}

// Catena dello spigolo `seed`: dalla parte di una delle sue facce (la piu' lunga; a parita' la faccia piana).
LoopChain chainOf(detail::VertexEdges &adjacency, EdgeId seed, const std::set<int> &selected, bool propagate = true, const std::set<int> *zeroEnds = nullptr) {
    const Body &body = adjacency.body();
    const Edge &edge = body.edge(seed);
    if (!edge.curve || body.isLaminar(seed)) throw std::domain_error("blendEdges: spigolo non valido");
    std::string failure;
    LoopChain best;
    bool found = false;
    int bestSelected = -1;
    for (FinId f : {edge.forward, edge.backward}) {
        try {
            LoopChain chain = chainAlong(adjacency, f, selected, propagate, zeroEnds);
            int selectedCount = 0;
            for (const ChainFin &fin : chain.fins)
                if (selected.count(fin.edge.index)) ++selectedCount;
            const bool planar = body.face(chain.a).surface->type() == SurfaceType::Plane;
            const bool bestPlanar = found && body.face(best.a).surface->type() == SurfaceType::Plane;
            if (!found || selectedCount > bestSelected
                || (selectedCount == bestSelected && chain.fins.size() > best.fins.size())
                || (selectedCount == bestSelected && chain.fins.size() == best.fins.size() && planar && !bestPlanar)) {
                best = std::move(chain);
                found = true;
                bestSelected = selectedCount;
            }
        } catch (const std::domain_error &e) {
            failure = e.what();
        }
    }
    if (!found) throw std::domain_error(failure);
    return best;
}

// Parametri (u, v) del punto sulla superficie (vicino alla stima, se c'e').
Vec2 surfaceUV(const Surface &surface, const Vec3 &p, double scale) {
    const SurfaceProjection projection = projectPoint(surface, p);
    Vec2 uv(projection.u, projection.v);
    invertPoint(surface, p, uv, 1e-6 * scale, scale);
    return uv;
}

// Raccordo lungo un tratto di edge con i due supporti dati (pezzo della catena).
struct Piece {
    int chainFin = -1;
    FaceId a, b;
    double from = 0.0, to = 0.0;  // parametri dell'edge nel verso della catena
    std::unique_ptr<SectionSolver> solver;
    std::unique_ptr<EdgeBlend> blend;
    RowFit fit;
    std::shared_ptr<BSplineSurface> surface;
    double fitLo = 0.0, fitHi = 0.0;  // tratto della superficie (puo' andare oltre l'edge)
    bool tangentTip = false;
    bool startOnA = false;            // SplitA: attraversamento sul primo supporto
    EdgeId startOnC;                  // il pezzo comincia dove il contatto attraversa c
    VertexId startVertex;             // il vertice del giunto (c vi si accorcia)
    int contactA = -1, contactB = -1, face = -1;
    Interval rangeOf() const { return {std::min(from, to), std::max(from, to)}; }
};

// Estremo (o giunto) della catena: i punti e i bordi che vi chiudono i pezzi.
struct Junction {
    int pointA = -1, pointB = -1;  // contatti su A e su B nella sezione del giunto (Mitre: pointA = punto comune in A, pointB = X)
    int connector = -1;            // arco della sezione (Smooth, Split, estremo normale) o curva di taglio (estremo)
    int gamma = -1, delta = -1;    // Mitre: intersezione dei raccordi, taglio del raccordo profondo con l'altro fianco
    int deepPoint = -1;            // Mitre: punto su c dove finisce il contatto del raccordo profondo
    bool commonB = false;
    int deep = -1;                 // Mitre: 0 il pezzo prima, 1 quello dopo, -1 simmetrico
    double toleranceA = 0.0, toleranceB = 0.0;  // giunto Cross attraverso curve di trim approssimate
};

}  // namespace

std::vector<EdgeId> surfaceChainRuns(const Body &body, const std::vector<EdgeId> &selected, const std::vector<EdgeId> &seeds) {
    detail::VertexEdges adjacency(body);
    std::set<int> chosen, result;
    for (EdgeId e : selected) chosen.insert(e.index);
    for (EdgeId seed : seeds) {
        const LoopChain chain = chainOf(adjacency, seed, chosen);
        for (const ChainFin &f : chain.fins) result.insert(f.edge.index);
    }
    std::vector<EdgeId> edges;
    for (int index : result) edges.push_back(EdgeId(index));
    return edges;
}

std::vector<std::vector<EdgeId>> surfaceChainGroups(const Body &body, const std::vector<EdgeId> &selected, bool &touching) {
    detail::VertexEdges adjacency(body);
    std::set<int> chosen, pending, usedVertices;
    for (EdgeId e : selected) chosen.insert(e.index), pending.insert(e.index);
    std::vector<std::vector<EdgeId>> groups;
    touching = false;
    while (!pending.empty()) {
        const LoopChain chain = chainOf(adjacency, EdgeId(*pending.begin()), chosen);
        std::set<int> run;
        for (const ChainFin &fin : chain.fins) run.insert(fin.edge.index);
        std::vector<EdgeId> group;
        for (EdgeId e : selected)
            if (pending.count(e.index) && run.count(e.index)) {
                group.push_back(e);
                pending.erase(e.index);
            }
        if (group.empty()) throw std::logic_error("blendEdges: catena senza spigoli scelti");
        std::set<int> vertices;
        for (const ChainFin &fin : chain.fins) {
            vertices.insert(body.finStart(fin.fin).index);
            vertices.insert(body.finEnd(fin.fin).index);
        }
        for (int vertex : vertices)
            if (!usedVertices.insert(vertex).second) touching = true;
        groups.push_back(std::move(group));
    }
    return groups;
}

namespace {

using Cut = detail::BlendCut;
using detail::traceBlendMitre;

// Curva comune alle superfici S e T tra i punti comuni `from` e `to`, con
// parametro s lungo la corda: sui punti (P - from) . D = s |D|^2, D = to - from.
// Newton 4 x 4 sui parametri delle due superfici con la continuazione in s,
// cubiche di Hermite a tratti raffinate a kFitTolerance(). Funziona anche con le
// superfici che si incontrano sotto un angolo piccolo (dove il tracciamento
// generale si ferma), purche' la curva avanzi lungo la corda.
// Con `vRange` il parametro e' invece la v di S (v = lo + s (hi - lo)): la
// curva di chiusura di un raccordo va dal contatto su A (v = 0) a quello su B
// (v = 1) e attraversa una volta ogni arco della sezione, anche quando non
// avanza lungo la corda (facce d'estremita' quasi tangenti a una delle due
// facce: la curva e' una parabola che prima si allontana da `to`).
Cut traceBetween(const Surface &S, const Surface &T, const Vec3 &from, const Vec3 &to, double scale, double surfaceError,
                 const Interval *vRange = nullptr, bool stableTangencies = false, bool damped = false, int fixedAxis = 1) {
    const Vec3 D = to - from;
    const double L2 = dot(D, D);
    if (!isFinite(from) || !isFinite(to) || !std::isfinite(L2) || !(scale > 0.0) || !std::isfinite(scale) || !(surfaceError >= 0.0) ||
        !std::isfinite(surfaceError) || (fixedAxis != 0 && fixedAxis != 1))
        throw std::domain_error("blendEdges: dati della curva di taglio non validi");
    if (!(L2 > 0.0)) throw std::domain_error("blendEdges: curva di taglio degenere");
    // Historical names vRange/alongV: fixedAxis selects S.v (default) or
    // S.u. The range may decrease; s always increases from from to to.
    const bool alongV = vRange != nullptr;
    const double v0 = alongV ? vRange->lo : 0.0, dv = alongV ? vRange->hi - vRange->lo : 0.0;
    if (alongV && (!vRange->isFinite() || !std::isfinite(dv) || !(std::fabs(dv) > 0.0)))
        throw std::domain_error("blendEdges: curva di taglio degenere");
    // Le superfici B-spline importate o ottenute da una loft portano un
    // errore di approssimazione proporzionale alle dimensioni del modello.
    // Pretendere sempre un nanometro assoluto rende il fit instabile nei
    // giunti tra pezze, dove Newton oscilla tra soluzioni equivalenti.
    const double fitTolerance = std::max(kFitTolerance(), surfaceError);
    struct Node {
        double s = 0.0, y[4] = {0, 0, 0, 0}, dy[4] = {0, 0, 0, 0};
        Vec3 p, dp;
    };
    const auto solve = [&](double target, Node &n) {
        if (alongV)
            n.y[fixedAxis] = v0 + target * dv;
        for (int iteration = 0; iteration < 50; ++iteration) {
            cancellationPoint();
            Vec3 a[4], b[4];
            S.evaluate(n.y[0], n.y[1], 1, a);
            T.evaluate(n.y[2], n.y[3], 1, b);
            const Vec3 f = a[0] - b[0];
            const double f4 = alongV ? n.y[fixedAxis] - (v0 + target * dv) : dot(a[0] - from, D) - target * L2;
            const Vec3 c0 = a[Surface::derivativeIndex(1, 0, 1)], c1 = a[Surface::derivativeIndex(0, 1, 1)];
            const Vec3 c2 = -b[Surface::derivativeIndex(1, 0, 1)], c3 = -b[Surface::derivativeIndex(0, 1, 1)];
            double J[4][4] = {
                {c0.x(), c1.x(), c2.x(), c3.x()},
                {c0.y(), c1.y(), c2.y(), c3.y()},
                {c0.z(), c1.z(), c2.z(), c3.z()},
                {alongV ? (fixedAxis == 0 ? 1.0 : 0.0) : dot(c0, D), alongV ? (fixedAxis == 1 ? 1.0 : 0.0) : dot(c1, D), 0, 0}};
            double r[4] = {-f.x(), -f.y(), -f.z(), -f4};
            const bool done = norm(f) < 1e-13 * scale
                && std::fabs(f4) < (alongV ? 1e-13 * std::fabs(dv) : 1e-13 * scale * std::sqrt(L2));
            if (stableTangencies && done)
                break;
            if (!solveLinear<4>(J, r) || !std::all_of(r, r + 4, [](double value) { return std::isfinite(value); }))
                return false;
            // Presso una tangenza il fit puo' separare gli appoggi di pochi
            // decimi di nanometro: il passo Newton pieno peggiora il residuo.
            // Nel tentativo stabile accetta solo passi che lo riducono; il
            // controllo geometrico finale conserva la soglia precedente.
            if (damped) {
                const double constraintScale = alongV ? std::sqrt(L2) / std::fabs(dv) : 1. / std::sqrt(L2);
                const double residual = std::hypot(norm(f), f4 * constraintScale);
                bool improved = false;
                for (double step = 1.; step >= 1. / 16777216; step *= .5) {
                    double y[4];
                    for (int k = 0; k < 4; ++k)
                        y[k] = n.y[k] + step * r[k];
                    if (alongV)
                        y[fixedAxis] = v0 + target * dv;
                    const Vec3 point = S.point(y[0], y[1]);
                    const double fourth = alongV ? y[fixedAxis] - (v0 + target * dv) : dot(point - from, D) - target * L2;
                    const double trial = std::hypot(distance(point, T.point(y[2], y[3])), fourth * constraintScale);
                    if (std::isfinite(trial) && trial < residual) {
                        std::copy(y, y + 4, n.y);
                        improved = true;
                        break;
                    }
                }
                if (!improved)
                    break;
            } else {
                for (int k = 0; k < 4; ++k)
                    n.y[k] += r[k];
                if (alongV)
                    n.y[fixedAxis] = v0 + target * dv;
            }
            if (done)
                break;
        }
        Vec3 a[4], b[4];
        S.evaluate(n.y[0], n.y[1], 1, a);
        T.evaluate(n.y[2], n.y[3], 1, b);
        const double constraint = alongV ? n.y[fixedAxis] - (v0 + target * dv) : dot(a[0] - from, D) - target * L2;
        const double constraintTolerance = alongV ? 1e-13 * std::fabs(dv) : 1e-13 * scale * std::sqrt(L2);
        const double separation = distance(a[0], b[0]);
        if (!std::isfinite(separation) || !std::isfinite(constraint) || separation > 1e-10 * scale ||
            std::fabs(constraint) > constraintTolerance)
            return false;
        const Vec3 c0 = a[Surface::derivativeIndex(1, 0, 1)], c1 = a[Surface::derivativeIndex(0, 1, 1)];
        const Vec3 c2 = -b[Surface::derivativeIndex(1, 0, 1)], c3 = -b[Surface::derivativeIndex(0, 1, 1)];
        double J[4][4] = {{c0.x(), c1.x(), c2.x(), c3.x()},
                          {c0.y(), c1.y(), c2.y(), c3.y()},
                          {c0.z(), c1.z(), c2.z(), c3.z()},
                          {alongV ? (fixedAxis == 0 ? 1.0 : 0.0) : dot(c0, D), alongV ? (fixedAxis == 1 ? 1.0 : 0.0) : dot(c1, D), 0, 0}};
        double r[4] = {0, 0, 0, alongV ? dv : L2};
        if (!solveLinear<4>(J, r) || !std::all_of(r, r + 4, [](double value) { return std::isfinite(value); }))
            return false;
        n.s = target;
        std::copy(r, r + 4, n.dy);
        n.p = 0.5 * (a[0] + b[0]);
        n.dp = c0 * r[0] + c1 * r[1];
        return isFinite(n.p) && isFinite(n.dp) && std::all_of(n.y, n.y + 4, [](double value) { return std::isfinite(value); });
    };
    // Resource limit for the whole trace, including successful tiny steps
    // inside nodeAt; subdivision count alone does not bound this work.
    constexpr std::size_t kMaximumContinuationWork = 200000;
    std::size_t continuationWork = 0;
    const auto nodeAt = [&](double target, const Node &near, Node &out) {
        cancellationPoint();
        if (target == near.s) {
            out = near;
            return true;
        }
        Node current = near;
        double step = target - near.s;
        while (true) {
            cancellationPoint();
            if (++continuationWork > kMaximumContinuationWork)
                throw std::domain_error("blendEdges: limite di lavoro della continuazione della curva di taglio");
            const bool last = std::fabs(target - current.s) <= std::fabs(step) * (1.0 + 1e-12);
            const double goal = last ? target : current.s + step;
            if ((target > current.s && !(goal > current.s && goal <= target)) ||
                (target < current.s && !(goal < current.s && goal >= target)))
                return false;
            Node trial = current;
            for (int k = 0; k < 4; ++k)
                trial.y[k] = current.y[k] + current.dy[k] * (goal - current.s);
            if (solve(goal, trial)) {
                current = trial;
                if (last) {
                    out = current;
                    return true;
                }
                continue;
            }
            step *= 0.5;
            if (std::fabs(step) < 1e-12)
                return false;
        }
    };
    const auto seedNode = [&](const Vec3 &p, double target, Node &n) {
        const SurfaceProjection a = projectPoint(S, p), b = projectPoint(T, p);
        n.y[0] = a.u, n.y[1] = a.v, n.y[2] = b.u, n.y[3] = b.v;
        if (alongV)
            n.y[fixedAxis] = v0 + target * dv;
        if (stableTangencies && (target == 0. || target == 1.)) {
            n.s = target;
            n.p = p;
            return distance(S.point(n.y[0], n.y[1]), p) <= fitTolerance && distance(T.point(n.y[2], n.y[3]), p) <= fitTolerance;
        }
        return solve(target, n);
    };
    Node first, last;
    if (!seedNode(from, 0.0, first) || !seedNode(to, 1.0, last)) throw std::domain_error("blendEdges: estremi della curva di taglio non sulle due superfici");
    // Agli estremi tangenti il punto e' gia' noto dai bordi terminali:
    // non spostarlo con un ultimo passo Newton mal condizionato. Derivate
    // unilaterali dall'interno, poi verifica geometrica dei tratti degeneri.
    if (stableTangencies) {
        for (bool start : {true, false}) {
            Node near;
            const double target = start ? 1e-3 : 1. - 1e-3;
            for (int k = 0; k < 4; ++k) near.y[k] = first.y[k] + target * (last.y[k] - first.y[k]);
            if (!solve(target, near)) throw std::domain_error("blendEdges: continuazione unilaterale della chiusura tangente non trovata");
            Node &end = start ? first : last;
            std::copy(near.dy, near.dy + 4, end.dy);
            end.dp = near.dp;
        }
    }
    const auto nodeBetween = [&](double target, const Node &a, const Node &b, Node &out) {
        if (fixedAxis != 0 && (nodeAt(target, a, out) || nodeAt(target, b, out)))
            return true;
        if (stableTangencies) {
            const double f = (target - a.s) / (b.s - a.s);
            Node trial;
            for (int k = 0; k < 4; ++k)
                trial.y[k] = a.y[k] + f * (b.y[k] - a.y[k]);
            if (solve(target, trial)) {
                out = trial;
                return true;
            }
        }
        return fixedAxis == 0 && (nodeAt(target, a, out) || nodeAt(target, b, out));
    };
    std::map<double, Node> nodes{{0.0, first}, {1.0, last}};
    const auto hermite = [](const Node &a, const Node &b, double f) {
        const double h = b.s - a.s;
        const double h00 = (1 + 2 * f) * (1 - f) * (1 - f), h10 = f * (1 - f) * (1 - f), h01 = f * f * (3 - 2 * f), h11 = f * f * (f - 1);
        return h00 * a.p + (h10 * h) * a.dp + h01 * b.p + (h11 * h) * b.dp;
    };
    std::vector<std::pair<double, double>> pending{{0.0, 0.5}, {0.5, 1.0}};
    {
        Node mid;
        if (!nodeBetween(0.5, first, last, mid)) throw std::domain_error("blendEdges: curva di taglio non tracciata");
        nodes[0.5] = mid;
    }
    int guard = 0;
    double validatedGap = stableTangencies ? std::max({distance(first.p, S.point(first.y[0], first.y[1])), distance(first.p, T.point(first.y[2], first.y[3])),
                                                       distance(last.p, S.point(last.y[0], last.y[1])), distance(last.p, T.point(last.y[2], last.y[3]))})
                                           : 0.0;
    while (!pending.empty()) {
        cancellationPoint();
        if (++guard > 20000) throw std::domain_error("blendEdges: curva di taglio troppo complessa");
        const auto [sa, sb] = pending.back();
        pending.pop_back();
        const Node &a = nodes.at(sa), &b = nodes.at(sb);
        double error = 0.0;
        bool ok = true;
        for (double f : {0.25, 0.5, 0.75}) {
            Node exact;
            if (!nodeBetween(sa + f * (sb - sa), a, b, exact)) {
                ok = false;
                break;
            }
            const Vec3 candidate = hermite(a, b, f);
            const double deviation = distance(candidate, exact.p);
            if (!isFinite(candidate) || !std::isfinite(deviation)) {
                ok = false;
                break;
            }
            error = std::max(error, deviation);
        }
        // Vicino alla tangenza la posizione dei parametri puo' essere
        // rumorosa anche con un punto preciso. Accetta una piccola campata
        // solo se sta su entrambi gli appoggi a kFitTolerance() e attraversa
        // le sezioni richieste: nessuna tolleranza geometrica viene allargata.
        if (stableTangencies && alongV && (!ok || error > fitTolerance) && sb - sa <= 1e-3) {
            double measured = 0.;
            for (double f : {0.125, 0.25, 0.5, 0.75, 0.875}) {
                const Vec3 p = hermite(a, b, f);
                if (!isFinite(p)) {
                    measured = std::numeric_limits<double>::infinity();
                    break;
                }
                const auto onS = projectPoint(S, p), onT = projectPoint(T, p);
                Vec2 sectionUV(onS.u, onS.v);
                sectionUV[fixedAxis] = v0 + (sa + f * (sb - sa)) * dv;
                if (!isFinite(sectionUV)) {
                    measured = std::numeric_limits<double>::infinity();
                    break;
                }
                const Vec3 sectionPoint = S.point(sectionUV.x(), sectionUV.y());
                const double sectionGap = distance(sectionPoint, p);
                if (!isFinite(sectionUV) || !isFinite(sectionPoint) || !std::isfinite(sectionGap) || !std::isfinite(onS.u) ||
                    !std::isfinite(onS.v) || !std::isfinite(onS.distance) || !(onS.distance >= 0.0) || !std::isfinite(onT.u) ||
                    !std::isfinite(onT.v) || !std::isfinite(onT.distance) || !(onT.distance >= 0.0)) {
                    measured = std::numeric_limits<double>::infinity();
                    break;
                }
                measured = std::max({measured, sectionGap, onT.distance});
            }
            if (measured <= fitTolerance) {
                validatedGap = std::max(validatedGap, measured);
                continue;
            }
        }
        if ((!ok || error > fitTolerance) && sb - sa <= 1e-9)
            throw std::domain_error("blendEdges: curva di taglio non risolta entro la tolleranza nel tratto minimo");
        if (!ok || error > fitTolerance) {
            const double sm = 0.5 * sa + 0.5 * sb;
            if (!(sa < sm && sm < sb))
                throw std::domain_error("blendEdges: intervallo della curva di taglio non ulteriormente risolvibile");
            Node mid;
            if (!nodeBetween(sm, a, b, mid)) throw std::domain_error("blendEdges: curva di taglio non tracciata");
            nodes[sm] = mid;
            pending.push_back({sm, sb});
            pending.push_back({sa, sm});
        }
    }
    std::vector<double> knots;
    std::vector<Vec3> poles;
    std::vector<double> ss;
    for (const auto &[key, node] : nodes) ss.push_back(key);
    for (int k = 0; k < 4; ++k) knots.push_back(0.0);
    poles.push_back(nodes.at(0.0).p);
    for (std::size_t k = 0; k + 1 < ss.size(); ++k) {
        const Node &a = nodes.at(ss[k]), &b = nodes.at(ss[k + 1]);
        const double h = b.s - a.s;
        poles.push_back(a.p + (h / 3.0) * a.dp);
        poles.push_back(b.p - (h / 3.0) * b.dp);
        poles.push_back(b.p);
        for (int j = 0; j < (k + 2 == ss.size() ? 4 : 3); ++j) knots.push_back(b.s);
    }
    Cut cut;
    cut.curve = std::make_shared<BSplineCurve<3>>(3, knots, poles);
    cut.range = {0.0, 1.0};
    cut.forward = true;
    cut.gap = std::max({validatedGap, distance(first.p, from), distance(last.p, to)});
    cut.sV = {std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()};
    for (const auto &entry : nodes) {
        cut.sV.lo = std::min(cut.sV.lo, entry.second.y[1]);
        cut.sV.hi = std::max(cut.sV.hi, entry.second.y[1]);
    }
    return cut;
}

// A terminal intersection can turn in v or in chord projection while u
// remains regular. This changes only the continuation coordinate, not its
// supports, endpoints, physical fit budget or topological provenance.
Cut traceAlongSurfaceU(const Surface &S, const Surface &T, const Vec3 &from, const Vec3 &to, double scale, double surfaceError) {
    const auto first = projectPoint(S, from), last = projectPoint(S, to);
    const Interval along{first.u, last.u};
    return traceBetween(S, T, from, to, scale, surfaceError, &along, true, true, 0);
}

// Intersezione locale sul dominio delle pezze gia' certificate dal fit.
// Newton smorzato: una radice sul prolungamento polinomiale della NURBS
// non e' un punto triplo utilizzabile per rifilare il raccordo.
bool surfaceMeet(const Surface &S, double v, const Surface &T, double &t, double &s, double &w, double scale) {
    const Interval ra = S.uDomain(), rb = T.uDomain();
    t = std::clamp(t, ra.lo, ra.hi);
    s = std::clamp(s, rb.lo, rb.hi);
    w = std::clamp(w, 0.0, 1.0);
    for (int iteration = 0; iteration < 120; ++iteration) {
        Vec3 a[4], b[4];
        S.evaluate(t, v, 1, a);
        T.evaluate(s, w, 1, b);
        const Vec3 f = a[0] - b[0];
        const double residual = norm(f);
        if (residual < 1e-13 * scale) return true;
        const Vec3 c0 = a[Surface::derivativeIndex(1, 0, 1)], c1 = -b[Surface::derivativeIndex(1, 0, 1)], c2 = -b[Surface::derivativeIndex(0, 1, 1)];
        const double det = dot(c0, cross(c1, c2));
        if (!(std::fabs(det) > 0.0)) return false;
        const double dt = -dot(f, cross(c1, c2)) / det, ds = -dot(c0, cross(f, c2)) / det, dw = -dot(c0, cross(c1, f)) / det;
        bool improved = false;
        for (double fraction = 1.0; fraction >= 1.0 / 65536.0; fraction *= 0.5) {
            const double nt = t + fraction * dt, ns = s + fraction * ds, nw = w + fraction * dw;
            if (!std::isfinite(nt) || !std::isfinite(ns) || !std::isfinite(nw)) continue;
            if (nt < ra.lo || nt > ra.hi || ns < rb.lo || ns > rb.hi || nw < 0.0 || nw > 1.0) continue;
            if (distance(S.point(nt, v), T.point(ns, nw)) >= residual) continue;
            t = nt; s = ns; w = nw;
            improved = true;
            break;
        }
        if (!improved) break;
    }
    return distance(S.point(t, v), T.point(s, w)) < 1e-11 * scale;
}

// Se il seme sul vecchio bordo non raggiunge il punto triplo, riparte
// dall'incontro noto dei contatti e continua la stessa intersezione nella
// sezione circolare. I tentativi restano dentro i domini del fit.
bool surfaceBoundaryMeet(const Surface &a, const Surface &b, double commonA, double commonB, double qA, double qB,
                         double &t, double &s, double &w, double scale) {
    if (surfaceMeet(a, 1.0, b, t, s, w, scale)) return true;
    for (double fraction : {0.5, 0.1, 0.9}) {
        double x = commonA + fraction * (qA - commonA), y = commonB + fraction * (qB - commonB), z = fraction;
        if (surfaceMeet(a, 1.0, b, x, y, z, scale)) { t = x; s = y; w = z; return true; }
    }
    double x = commonA, y = commonB, z = 0.0;
    for (int k = 1; k <= 20; ++k) {
        z += 0.05;
        if (!surfaceMeet(a, double(k) / 20.0, b, x, y, z, scale)) return false;
    }
    t = x; s = y; w = z;
    return true;
}

// Punto comune tra l'isoparametrica S(t, v) e una curva 3D. Risolve in
// minimi quadrati le tre coordinate rispetto ai due parametri; serve nei
// vertici dei loft, dove la continuazione della sezione a palla rotolante puo'
// fermarsi prima di attraversare numericamente il bordo della pezza.
bool surfaceCurveMeet(const Surface &surface, double v, const Curve<3> &curve, const Interval &range,
                      double &t, double &s, double scale) {
    for (int iteration = 0; iteration < 80; ++iteration) {
        Vec3 d[4];
        surface.evaluate(t, v, 1, d);
        const Vec3 q = curve.point(s), a = d[Surface::derivativeIndex(1, 0, 1)], b = -curve.derivative(s), f = d[0] - q;
        const double aa = dot(a, a), ab = dot(a, b), bb = dot(b, b), det = aa * bb - ab * ab;
        if (!(std::fabs(det) > 1e-30 * std::max(aa * bb, 1.0))) return false;
        const double ra = -dot(a, f), rb = -dot(b, f);
        const double dt = (ra * bb - ab * rb) / det, ds = (aa * rb - ab * ra) / det;
        t += dt;
        s += ds;
        if (std::fabs(dt) + std::fabs(ds) < 1e-14 * (1.0 + std::fabs(t) + std::fabs(s))) break;
    }
    const double margin = 1e-8 * (1.0 + range.length());
    return s >= range.lo - margin && s <= range.hi + margin
        && distance(surface.point(t, v), curve.point(s)) <= 1e-9 * scale;
}

}  // namespace

namespace {

// Controllo del contorno ricostruito dal percorso intrinseco: i fianchi
// possono essere regolari ma contatti lontani dello stesso coperchio possono
// incontrarsi. I box dei poli di Bezier scartano le coppie disgiunte; sulle
// altre si usa l'intersezione delle curve, non dei segmenti campionati.
void checkGuidedCap(const Body &body, FaceId cap, double scale) {
    const Frame3 &frame = static_cast<const Plane &>(*body.face(cap).surface).frame();
    const double tolerance = 1e-10 * scale;
    for (LoopId loop : body.face(cap).loops) {
        struct Span { BSplineCurve<2> curve; Box box; std::size_t order; };
        std::vector<Span> spans;
        const auto append = [&](const BSplineCurve<3> &piece) {
            std::vector<Vec2> poles;
            Box box;
            for (const Vec3 &p : piece.poles()) {
                const Vec3 delta = p - frame.origin();
                const Vec2 q(dot(delta, frame.xDir()), dot(delta, frame.yDir()));
                poles.push_back(q);
                box.add(Vec3(q.x(), q.y(), 0.0));
            }
            BSplineCurve<2> curve(piece.degree(), piece.knots(), poles, piece.weights());
            spans.push_back({std::move(curve), box, spans.size()});
        };
        for (FinId fin : body.finCycle(loop)) {
            const Edge &edge = body.edge(body.fin(fin).edge);
            auto pieces = rationalBezierPieces(*edge.curve, edge.range);
            if (!body.fin(fin).sense) std::reverse(pieces.begin(), pieces.end());
            for (const auto &piece : pieces) append(piece);
        }
        std::vector<std::size_t> sorted;
        for (std::size_t i = 0; i < spans.size(); ++i) sorted.push_back(i);
        std::sort(sorted.begin(), sorted.end(), [&](std::size_t a, std::size_t b) { return spans[a].box.lo.x() < spans[b].box.lo.x(); });
        for (std::size_t a = 0; a < sorted.size(); ++a) {
            cancellationPoint();
            const Span &p = spans[sorted[a]];
            for (std::size_t b = a + 1; b < sorted.size(); ++b) {
                const Span &q = spans[sorted[b]];
                if (q.box.lo.x() > p.box.hi.x() + tolerance) break;
                if (!p.box.padded(tolerance).overlaps(q.box.padded(tolerance))) continue;
                const std::size_t gap = p.order > q.order ? p.order - q.order : q.order - p.order;
                const bool adjacent = gap == 1 || gap + 1 == spans.size();
                if (adjacent) continue; // giunto comune, gia' verificato da regolarita' e checkBody
                const auto hits = intersectCurves(p.curve, p.curve.domain(), q.curve, q.curve.domain(), tolerance, true);
                if (!hits.points.empty())
                    throw std::domain_error("blendEdges: il contorno del coperchio si sovrappone dopo il raccordo");
                if (hits.overlap)
                    throw std::domain_error("blendEdges: tratti sovrapposti sul coperchio raccordato");
            }
        }
    }
}

struct CornerSideTrace {
    SurfacePtr support;
    Vec2 start, end;
    double cap;
};

// The construction supplies an affine trace on the side support. Verify
// both fins before publishing any change to the edge or the missing fin.
bool completeCornerSideTrace(Body &result, EdgeId id, const CornerSideTrace &trace) {
    Edge &edge = result.edge(id);
    if (!edge.forward.valid() || !edge.backward.valid()) return false;
    const bool haveForward = bool(result.fin(edge.forward).pcurve);
    const bool haveBackward = bool(result.fin(edge.backward).pcurve);
    if (haveForward == haveBackward) return false;
    const FinId empty = haveForward ? edge.backward : edge.forward;
    const FinId mate = haveForward ? edge.forward : edge.backward;
    const SurfacePtr support = result.face(result.finFace(empty)).surface;
    if (support != trace.support || edge.range.lo != 0. || edge.range.hi != 1. ||
        !isFinite(trace.start) || !isFinite(trace.end)) return false;

    // The sample-based tolerance sets the scale of the expected error.
    // Allow one proof up to twice that estimate for a missed peak,
    // within the original cap. Publish only the resulting upper bounds.
    const double budget = std::min(trace.cap, 2. * edge.tolerance);
    if (!(edge.tolerance < budget)) return false;
    const auto &start = result.vertex(result.edgeStart(id));
    const auto &end = result.vertex(result.edgeEnd(id));
    const double startGap = distance(start.point, edge.curve->point(edge.range.lo));
    const double endGap = distance(end.point, edge.curve->point(edge.range.hi));
    if (!(startGap <= budget && endGap <= budget)) return false;

    const auto candidate = std::make_shared<BSplineCurve<2>>(1,
        std::vector<double>{edge.range.lo, edge.range.lo, edge.range.hi, edge.range.hi},
        std::vector<Vec2>{trace.start, trace.end});
    const auto proved = [&](const SurfacePtr &surface, const CurvePtr<2> &uv) -> std::optional<double> {
        const auto proof = detail::surfaceCurveResidualBound(edge.curve, surface, uv, edge.range, budget);
        if (proof.status != detail::SurfaceCurveBoundStatus::Certified ||
            !(pcurveDeviation(*surface, *edge.curve, *uv, edge.range) <= proof.upperBound)) return {};
        return proof.upperBound;
    };
    const auto deviation = proved(support, candidate);
    if (!deviation) return false;
    const auto mateDeviation = proved(result.face(result.finFace(mate)).surface, result.fin(mate).pcurve);
    if (!mateDeviation) return false;

    const double tolerance = std::max({edge.tolerance, startGap, endGap, *deviation, *mateDeviation});
    const double edgeAllowance = std::max(linearResolution(), tolerance);
    if (!(detail::surface_bounds::pointSum(edgeAllowance, *deviation).hi <= trace.cap &&
          detail::surface_bounds::pointSum(edgeAllowance, result.fin(mate).pcurveTolerance).hi <= trace.cap))
        return false;
    edge.tolerance = tolerance;
    Fin &fin = result.fin(empty);
    fin.pcurve = candidate;
    fin.pcurveTolerance = *deviation;
    return true;
}

struct EdgeLaw { const BlendRadiusPath *law; BlendPathEdge piece; double total; bool closed; };

// Una sola palla tangente a tutti gli appoggi. I contatti e le sezioni sono
// condivisi per incidenza (una per faccia e una per spigolo rispettivamente).
struct BallCorner {
    Vec3 center;
    double radius;
    bool convex;
    std::map<int, double> cuts;
    std::map<int, int> contacts;
    std::vector<int> arcs;
};

BallCorner solveBallCorner(const Body &body, Model &model, VertexId v, const std::set<int> &faces,
                           const std::vector<EdgeId> &edges, bool convex, double radius) {
    BallCorner ball{body.vertex(v).point, radius, convex, {}, {}, {}};
    const double offset = convex ? -radius : radius;
    // Newton sulle distanze orientate. Con piu' di tre appoggi il passo
    // minimizza il residuo, ma OGNI contatto deve soddisfare l'offset.
    for (int iteration = 0; ; ++iteration) {
        cancellationPoint();
        double matrix[3][3]{}, rhs[3]{};
        double error = 0.;
        std::map<int, Vec3> points;
        for (int id : faces) {
            const Face &face = body.face(FaceId(id));
            const auto q = projectPoint(*face.surface, ball.center);
            const Vec3 n = (face.sense ? 1. : -1.) * normalAt(*face.surface, q.u, q.v);
            const Vec3 delta = q.point + offset * n - ball.center;
            points.emplace(id, q.point);
            error = std::max(error, norm(delta));
            for (int i = 0; i < 3; ++i) {
                rhs[i] += n[i] * dot(n, delta);
                for (int j = 0; j < 3; ++j) matrix[i][j] += n[i] * n[j];
            }
        }
        if (!solveLinear<3>(matrix, rhs) || iteration >= 32)
            throw std::domain_error("blendEdges: gli appoggi del vertice non ammettono una sfera comune regolare");
        if (error <= 0.1 * linearResolution()) {
            for (const auto &[id, p] : points) {
                if (classifyPointOnFace(body, FaceId(id), p, linearResolution()) != PointLocation::Inside)
                    throw std::domain_error("blendEdges: contatto della sfera fuori dalla faccia o sul bordo");
                ball.contacts.emplace(id, model.addPoint(p));
            }
            break;
        }
        ball.center += Vec3(rhs[0], rhs[1], rhs[2]);
    }
    for (EdgeId e : edges) {
        const Edge &edge = body.edge(e);
        // Il piano normale usato da SectionSolver deve passare per il centro.
        const auto cut = projectPoint(*edge.curve, ball.center, edge.range);
        if (!(cut.parameter > edge.range.lo && cut.parameter < edge.range.hi))
            throw std::domain_error("blendEdges: la sfera di giunzione supera uno spigolo");
        ball.cuts.emplace(e.index, cut.parameter);
    }
    return ball;
}

struct JunctionFan {
    std::vector<EdgeId> convex, concave;
    std::set<int> faces;
    bool mixed() const { return !convex.empty() && !concave.empty(); }
};

// Solo stelle complete di spigoli vivi. Le cuciture e le continuazioni
// tangenti restano di competenza della costruzione per catene.
std::map<int, JunctionFan> junctionFans(const Body &body, const std::set<int> &selected) {
    std::map<int, std::vector<EdgeId>> incident;
    for (int id : selected) {
        const EdgeId e(id);
        incident[body.edgeStart(e).index].push_back(e);
        incident[body.edgeEnd(e).index].push_back(e);
    }
    for (auto e : body.edgeIds()) if (!selected.count(e.index)) {
        incident.erase(body.edgeStart(e).index);
        incident.erase(body.edgeEnd(e).index);
    }
    std::map<int, JunctionFan> fans;
    for (const auto &[id, edges] : incident) {
        if (edges.size() < 3) continue;
        cancellationPoint();
        JunctionFan fan;
        const VertexId v(id);
        const Vec3 p = body.vertex(v).point;
        for (auto e : edges) {
            const Edge &edge = body.edge(e);
            if (!edge.curve || body.isLaminar(e) || body.edgeStart(e) == body.edgeEnd(e)) break;
            const FaceId a = body.finFace(edge.forward), b = body.finFace(edge.backward);
            const Vec3 t = finTangent(body, edge.forward, body.finEnd(edge.forward) == v);
            const double side = dot(cross(faceNormal(body, b, p), -t), faceNormal(body, a, p));
            if (std::abs(side) < angularResolution()) break;
            (side < 0. ? fan.convex : fan.concave).push_back(e);
            fan.faces.insert(a.index);
            fan.faces.insert(b.index);
        }
        if (fan.faces.size() == edges.size() && fan.convex.size() + fan.concave.size() == edges.size())
            fans.emplace(id, std::move(fan));
    }
    return fans;
}

std::map<int, BallCorner> ballCorners(const Body &body, Model &model, const std::set<int> &selected,
                                      const std::map<int, EdgeLaw> &laws, double size, std::set<int> &stops) {
    std::map<int, BallCorner> corners;
    for (const auto &[id, fan] : junctionFans(body, selected)) {
        if (fan.mixed() || stops.count(id)) continue;
        const bool convex = fan.concave.empty();
        const auto &edges = convex ? fan.convex : fan.concave;
        const VertexId v(id);
        double radius = std::numeric_limits<double>::infinity();
        for (auto e : edges) {
            double value = size;
            if (const auto it = laws.find(e.index); it != laws.end()) {
                const auto &entry = it->second;
                const bool head = (body.edgeStart(e) == v) != entry.piece.reversed;
                if (entry.closed || (head ? entry.piece.offset != 0. : entry.piece.offset + entry.piece.length != entry.total))
                    throw std::domain_error("blendEdges: una legge continua attraversa il vertice della giunzione");
                value = head != entry.law->reverse ? entry.law->radii.front() : entry.law->radii.back();
            }
            radius = std::min(radius, value);
        }
        if (!(radius > linearResolution())) continue;
        corners.emplace(id, solveBallCorner(body, model, v, fan.faces, edges, convex, radius));
        stops.insert(id);
    }
    return corners;
}

void closeBallCorner(const Body &body, Model &model, int vertex, const BallCorner &ball,
                     const std::map<int, bool> &senses) {
    const Vec3 x = normalized(body.vertex(VertexId(vertex)).point - ball.center);
    const Vec3 ref = std::abs(x.z()) < 0.9 ? Vec3(0,0,1) : Vec3(1,0,0);
    const Frame3 frame(ball.center, cross(x, ref), x);
    std::map<int, Body::BuildFin> outgoing;
    for (int arc : ball.arcs) {
        const auto &edge = model.edges[std::size_t(arc)];
        const auto arcUse = senses.find(arc);
        if (arcUse == senses.end()) throw std::domain_error("blendEdges: arco scollegato dalla calotta");
        const bool sense = !arcUse->second;
        const int from = sense ? edge.start : edge.end, to = sense ? edge.end : edge.start;
        const Vec3 a = model.points[std::size_t(from)] - ball.center;
        const Vec3 b = model.points[std::size_t(to)] - ball.center;
        if (!(dot(a, x) > 0. && (ball.convex ? 1. : -1.) * dot(cross(a, b), x) > 0.)
            || !outgoing.emplace(from, Body::BuildFin{arc, sense, {}, 0.}).second)
            throw std::domain_error("blendEdges: contorno della calotta invertito o ripiegato");
    }
    std::vector<Body::BuildFin> loop;
    const int first = ball.contacts.begin()->second;
    int at = first;
    do {
        const auto it = outgoing.find(at);
        if (it == outgoing.end()) throw std::domain_error("blendEdges: giunzione sferica aperta");
        loop.push_back(it->second);
        const auto &edge = model.edges[std::size_t(it->second.edge)];
        at = it->second.sense ? edge.end : edge.start;
        outgoing.erase(it);
    } while (at != first);
    if (!outgoing.empty() || loop.size() != ball.cuts.size())
        throw std::domain_error("blendEdges: giunzione sferica incompleta");
    model.addGeneratedFace({std::make_shared<SphericalSurface>(frame, ball.radius), ball.convex, {loop}},
                           EntityKind::Vertex, vertex);
}

// Calotta polare G1 fra spigoli di segno diverso. Le sezioni dei
// raccordi e i ponti sugli appoggi formano un solo contorno tangente.
struct SaddleCap {
    Vec3 origin, normal;
    bool curved = false;
    std::map<int, Vec3> centers;
    std::map<int, FacePoint> supports;
    double reach = 0.;
    std::map<int, double> cuts;
    std::map<int, std::vector<int>> contacts;
    std::map<int, Vec3> radial;
    std::vector<int> arcs;
};

SaddleCap planSaddle(const Body &body, int id, const JunctionFan &fan, const std::map<int, EdgeLaw> &laws, double size, double fraction) {
    SaddleCap cap;
    const VertexId v(id);
    cap.origin = body.vertex(v).point;
    std::vector<Vec3> normals;
    for (int f : fan.faces) {
        if (body.face(FaceId(f)).surface->type() != SurfaceType::Plane) cap.curved = true;
        normals.push_back(faceNormal(body, FaceId(f), cap.origin));
        cap.normal += normals.back();
    }
    // Asse interno al cono delle direzioni di vista ammissibili.
    for (int k = 0; k < 128; ++k) {
        const auto n = *std::min_element(normals.begin(), normals.end(),
                                         [&](Vec3 a, Vec3 b) { return dot(a, cap.normal) < dot(b, cap.normal); });
        if (dot(n, cap.normal) > .05 * norm(cap.normal)) break;
        cap.normal += n;
    }
    cap.normal = normalized(cap.normal);
    for (auto n : normals)
        if (dot(n, cap.normal) <= angularResolution()) throw std::domain_error("blendEdges: vertice misto senza vista comune");
    std::vector<EdgeId> edges = fan.convex;
    edges.insert(edges.end(), fan.concave.begin(), fan.concave.end());
    double limit = std::numeric_limits<double>::max();
    for (auto e : edges) {
        const auto &edge = body.edge(e);
        if (edge.curve->type() != CurveType::Line) cap.curved = true;
        double r = size;
        if (auto it = laws.find(e.index); it != laws.end()) {
            const auto &law = *it->second.law;
            r = *std::max_element(law.radii.begin(), law.radii.end());
        }
        const Vec3 a = faceNormal(body, body.finFace(edge.forward), cap.origin);
        const Vec3 b = faceNormal(body, body.finFace(edge.backward), cap.origin);
        const double lateral = norm(a - b) / norm(a + b);
        limit = std::min(limit, .38 * distance(body.vertex(body.edgeStart(e)).point, body.vertex(body.edgeEnd(e)).point));
        cap.reach = std::max(cap.reach, r * std::max(24., 6. * lateral));
    }
    // Riserva una parte centrale anche per due tagli sullo stesso ramo.
    cap.reach = fraction * std::min(limit, cap.reach);
    if (!(cap.reach > linearResolution())) throw std::domain_error("blendEdges: spazio insufficiente per la calotta mista");
    for (auto e : edges) {
        cancellationPoint();
        const auto &edge = body.edge(e);
        const bool start = body.edgeStart(e) == v;
        if (edge.curve->type() == CurveType::Line) {
            const double dt = cap.reach / norm(edge.curve->derivative(edge.range.lo));
            cap.cuts[e.index] = start ? edge.range.lo + dt : edge.range.hi - dt;
        } else {
            double lo = edge.range.lo, hi = edge.range.hi;
            for (int i = 0; i < 52; ++i) {
                const double t = .5 * (lo + hi);
                const double length = arcLength(*edge.curve, start ? Interval{edge.range.lo, t} : Interval{t, edge.range.hi});
                if ((length < cap.reach) == start)
                    lo = t;
                else
                    hi = t;
            }
            cap.cuts[e.index] = .5 * (lo + hi);
        }
    }
    return cap;
}

// Grado limitato per evitare di accettare interpolazioni mal condizionate.
constexpr int kBridgeDegree = 12;
double saddleBinomial(int n, int i) {
    double c = 1.;
    for (int j = 1; j <= i; ++j) c = c * (n - j + 1) / j;
    return c;
}

// Interpolazione su nodi di Chebyshev interni con posizione e derivata
// prefissate alle due estremità (Hermite).
template <class Sample> std::vector<Vec3> saddleHermite(Vec3 a, Vec3 da, Vec3 b, Vec3 db, Sample evaluate) {
    constexpr int d = kBridgeDegree, m = d - 3;
    std::vector<Vec3> poles(d + 1);
    poles[0] = a;
    poles[1] = a + da / d;
    poles[d] = b;
    poles[d - 1] = b - db / d;
    double basis[m][d + 1];
    Vec3 values[m];
    for (int i = 0; i < m; ++i) {
        const double t = .5 - .5 * std::cos(kPi * (i + 1) / (m + 1));
        for (int j = 0; j <= d; ++j) basis[i][j] = saddleBinomial(d, j) * std::pow(t, j) * std::pow(1. - t, d - j);
        values[i] = evaluate(t) - a;
        for (int j : {1, d - 1, d}) values[i] -= basis[i][j] * (poles[j] - a);
    }
    for (int axis = 0; axis < 3; ++axis) {
        double matrix[m][m], rhs[m];
        for (int i = 0; i < m; ++i) {
            rhs[i] = values[i][axis];
            for (int j = 0; j < m; ++j) matrix[i][j] = basis[i][j + 2];
        }
        if (!solveLinear(matrix, rhs)) throw std::domain_error("blendEdges: interpolazione della calotta singolare");
        for (int i = 0; i < m; ++i) poles[i + 2][axis] = a[axis] + rhs[i];
    }
    return poles;
}

// D è la derivata radiale (a meno di scala), twist la sua derivata
// per unità di lunghezza lungo il bordo orientato.
struct SaddleJet {
    Vec3 d, twist;
};
struct SaddleBoundary {
    std::vector<Vec3> points, directions;
    std::vector<double> weights;
};

// Sul cerchio D è somma della direzione dei centri e di un termine
// tangenziale. Si impone n·D' = -n'·D sull'appoggio e sul cerchio
// per rendere compatibili le derivate miste agli estremi.
SaddleBoundary saddleArc(const BSplineCurve<3> &arc, Vec3 center, Vec3 axis, const FacePoint &a, const FacePoint &b, SaddleJet &ja,
                         SaddleJet &jb) {
    if (arc.poleCount() != 3 || arc.degree() != 2) throw std::domain_error("blendEdges: sezione della calotta non circolare");
    const auto z = normalized(axis);
    const auto skew = [&](const FacePoint &f, double t) {
        const auto tangent = normalized(arc.derivative(t));
        const double area = dot(cross(f.su, f.sv), f.n);
        const auto dn = (dot(cross(tangent, f.sv), f.n) * f.nu + dot(cross(f.su, tangent), f.n) * f.nv) / area;
        const Vec3 w = cross(z, arc.point(t) - center);
        const double denom = dot(dn, w) + dot(f.n, cross(z, tangent));
        if (std::abs(denom) <= angularResolution()) throw std::domain_error("blendEdges: tangenza singolare sul raccordo misto");
        return -dot(dn, axis) / denom;
    };
    const double s0 = skew(a, 0.), s1 = skew(b, 1.);
    const auto jet = [&](double t, double s) {
        const Vec3 w = cross(z, arc.point(t) - center), v = arc.derivative(t);
        return SaddleJet{axis + s * w, ((s1 - s0) * w + s * cross(z, v)) / norm(v)};
    };
    ja = jet(0., s0);
    jb = jet(1., s1);
    // Prodotto esatto fra il numeratore quadratico e lo scalare lineare.
    SaddleBoundary side;
    for (int i = 0; i <= 3; ++i) {
        const int l = std::max(0, i - 1), r = std::min(2, i);
        const double u = i / 3. * arc.weight(l), v = (1. - i / 3.) * arc.weight(r);
        const auto p = arc.poles()[l], q = arc.poles()[r];
        side.weights.push_back(u + v);
        side.points.push_back((u * p + v * q) / (u + v));
        side.directions.push_back(axis + cross(z, (u * s1 * (p - center) + v * s0 * (q - center)) / (u + v)));
    }
    return side;
}

struct SaddleFitError : std::domain_error {
    int vertex;
    SaddleFitError(int id, const char *reason) : std::domain_error(reason), vertex(id) {}
};

// Dopo aver estratto il fattore u del polo resta un polinomio di
// grado (4,3d-2). Se i coefficienti non decidono il segno, suddividi
// esattamente in base Bernstein. Mai accettare per soli campioni.
using SaddleJacobian = std::array<std::array<double, 3 * kBridgeDegree - 1>, 5>;
bool positiveProjection(const SaddleJacobian &net, int degree, int depth, int &budget) {
    if (--budget < 0) return false;
    bool positive = true;
    for (const auto &row : net)
        for (int j = 0; j <= degree; ++j)
            if (!(row[j] > 0.)) positive = false;
    if (positive) return true;
    if (depth >= 14) return false;
    for (int i : {0, 4})
        for (int j : {0, degree})
            if (!(net[i][j] > 0.)) return false;
    cancellationPoint();
    SaddleJacobian left{}, right{};
    const bool radial = depth % 2 == 0;
    const int d = radial ? 4 : degree;
    for (int i = 0; i <= (radial ? degree : 4); ++i) {
        std::array<double, 3 * kBridgeDegree - 1> line{};
        for (int j = 0; j <= d; ++j) line[j] = radial ? net[j][i] : net[i][j];
        for (int k = 0; k <= d; ++k) {
            (radial ? left[k][i] : left[i][k]) = line[0];
            (radial ? right[d - k][i] : right[i][d - k]) = line[d - k];
            for (int j = 0; j < d - k; ++j) line[j] = .5 * (line[j] + line[j + 1]);
        }
    }
    return positiveProjection(left, degree, depth + 1, budget) && positiveProjection(right, degree, depth + 1, budget);
}

// I pesi dipendono solo da v. Il segno del Jacobiano proiettato e'
// quello di (W Su x W² Sv)·asse. Accumula i coefficienti di Bernstein
// usando per W² Sv le coppie i<j con fattore (j-i) Bi Bj / (v(1-v)).
// I divisori binomiali finali sono positivi. La fila u=0 e' il polo.
void checkSaddleProjection(int vertex, const std::vector<Vec3> &p, const std::vector<double> &w, int n, Vec3 axis) {
    constexpr int choose[4][4] = {{1}, {1, 1}, {1, 2, 1}, {1, 3, 3, 1}};
    const int d = n - 1;
    double jac[6][3 * kBridgeDegree - 1]{};
    std::vector<double> coeff(n);
    for (int i = 0; i < n; ++i) coeff[i] = saddleBinomial(d, i) * w[i];
    for (int a = 0; a < 3; ++a)
        for (int b = 1; b <= 3; ++b)
            for (int k = 0; k < n; ++k) {
                const Vec3 du = p[(a + 1) * n + k] - p[a * n + k];
                const double scale = choose[2][a] * choose[3][b] * coeff[k];
                for (int i = 0; i < n; ++i)
                    for (int j = i + 1; j < n; ++j) {
                        const Vec3 dv = p[b * n + j] - p[b * n + i];
                        jac[a + b][k + i + j - 1] += scale * coeff[i] * coeff[j] * (j - i) * dot(cross(du, dv), axis);
                    }
            }
    const int degree = 3 * d - 2;
    SaddleJacobian net{};
    // Il fattore u sposta la riga i+1 sulla riga i di grado quattro.
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j <= degree; ++j) net[i][j] = jac[i + 1][j] / (saddleBinomial(4, i) * saddleBinomial(degree, j));
    int budget = 512;
    if (!positiveProjection(net, degree, 0, budget))
        throw SaddleFitError(vertex, "blendEdges: proiezione della calotta mista non regolare");
}

void closeSaddle(Model &model, int vertex, const SaddleCap &cap, const std::map<int, bool> &senses,
                 const std::function<void(int, int)> &trim) {
    struct Side {
        int edge, from, to;
        bool forward;
    };
    std::vector<Side> sides;
    std::map<int, Vec3> incoming, outgoing;
    std::map<int, SaddleJet> jets;
    std::map<int, SaddleBoundary> boundaries;
    for (int index : cap.arcs) {
        const auto &e = model.edges.at(index);
        const bool forward = !senses.at(index);
        const int a = forward ? e.start : e.end, b = forward ? e.end : e.start;
        const double sign = forward ? 1. : -1.;
        outgoing[a] = sign * normalized(e.curve->derivative(forward ? 0. : 1.));
        incoming[b] = sign * normalized(e.curve->derivative(forward ? 1. : 0.));
        if (cap.curved) {
            const auto &arc = static_cast<const BSplineCurve<3> &>(*e.curve);
            boundaries[index] = saddleArc(arc, cap.centers.at(index), cap.radial.at(a), cap.supports.at(e.start),
                                          cap.supports.at(e.end), jets[e.start], jets[e.end]);
            if (!forward)
                for (int id : {a, b}) jets[id].twist = -jets[id].twist;
        }
        sides.push_back({index, a, b, forward});
    }
    const std::vector<double> knots{0, 0, 0, 0, 1, 1, 1, 1};
    for (const auto &[face, pair] : cap.contacts) {
        if (pair.size() != 2) throw std::domain_error("blendEdges: contorno misto incompleto");
        int a = pair[0], b = pair[1];
        if (!incoming.count(a)) std::swap(a, b);
        if (!incoming.count(a) || !outgoing.count(b)) throw std::domain_error("blendEdges: orientamento misto incompatibile");
        const auto p = model.points[a], q = model.points[b];
        const double h = distance(p, q) / 3.;
        const std::vector<Vec3> poles{p, p + h * incoming.at(a), q - h * outgoing.at(b), q};
        BSplineCurve<3> bridge(3, knots, poles);
        SaddleBoundary boundary;
        if (cap.curved) {
            const auto &support = *model.faces.at(model.faceIndex.at(face)).surface;
            const auto ja = jets.at(a), jb = jets.at(b);
            const auto projected = [&](double t) { return projectPoint(support, bridge.point(t)); };
            boundary.points =
                saddleHermite(p, 3 * h * incoming.at(a), q, 3 * h * outgoing.at(b), [&](double t) { return projected(t).point; });
            boundary.directions = saddleHermite(ja.d, 3 * h * ja.twist, jb.d, 3 * h * jb.twist, [&](double t) {
                const auto uv = projected(t);
                const auto n = normalAt(support, uv.u, uv.v);
                const double u = 1. - t;
                const Vec3 v =
                    (1. + 2. * t) * u * u * ja.d + (1. + 2. * u) * t * t * jb.d + 3. * h * u * t * (u * ja.twist - t * jb.twist);
                return v - dot(n, v) * n;
            });
            boundary.weights.assign(kBridgeDegree + 1, 1.);
            std::vector<double> nodes(kBridgeDegree + 1, 0.);
            nodes.resize(2 * (kBridgeDegree + 1), 1.);
            bridge = BSplineCurve<3>(kBridgeDegree, nodes, boundary.points);
            const BSplineCurve<3> radial(kBridgeDegree, nodes, boundary.directions);
            for (int k = 1; k < 64; ++k) {
                const double t = k / 64.;
                const auto uv = projectPoint(support, bridge.point(t));
                const auto n = normalAt(support, uv.u, uv.v);
                if (uv.distance > linearResolution() || std::abs(dot(n, normalized(radial.point(t)))) > kSmooth)
                    throw SaddleFitError(vertex, "blendEdges: contorno misto fuori tolleranza");
            }
        }
        const int id = model.addEdge(a, b, std::make_shared<BSplineCurve<3>>(bridge), {0, 1});
        if (cap.curved) boundaries.emplace(id, std::move(boundary));
        trim(face, id);
        sides.push_back({id, a, b, true});
    }
    // In u=0 la prima fila non collassata giace nel piano tangente.
    // In u=1 la derivata è tangente al raccordo o all'appoggio.
    // Sul piano bastano le direzioni degli spigoli con twist nullo.
    const Vec3 center = cap.origin - .45 * cap.reach * cap.normal;
    const int pole = model.addPoint(center);
    std::map<int, int> spokes;
    auto uv = [](double x, double y, double dx, double dy) { return std::make_shared<Line<2>>(Vec2{x, y}, Vec2{dx, dy}); };
    for (const auto &side : sides) {
        cancellationPoint();
        const auto &curve = static_cast<const BSplineCurve<3> &>(*model.edges.at(side.edge).curve);
        const auto *edge = cap.curved ? &boundaries.at(side.edge) : nullptr;
        const int n = edge ? int(edge->points.size()) : curve.poleCount();
        if (n < 3 || n > kBridgeDegree + 1 || (!edge && ((n != 3 && n != 4) || curve.degree() != n - 1)))
            throw std::domain_error("blendEdges: sezione della calotta non Bézier");
        std::vector<Vec3> poles(4 * n);
        std::vector<double> weights(4 * n, 1.);
        for (int j = 0; j < n; ++j) {
            const int k = side.forward ? j : n - 1 - j;
            const Vec3 p = edge ? edge->points[k] : curve.poles()[k], d = p - center;
            const Vec3 tangent = edge ? edge->directions[k] : cap.radial.at(j < 2 ? side.from : side.to);
            poles[j] = center;
            poles[n + j] = center + (d - dot(d, cap.normal) * cap.normal) / 3.;
            poles[2 * n + j] = p - tangent / 6.;
            poles[3 * n + j] = p;
            for (int i = 0; i < 4; ++i) weights[i * n + j] = edge ? edge->weights[k] : curve.weight(k);
        }
        std::vector<double> nodes(n, 0.);
        nodes.resize(2 * n, 1.);
        auto patch = std::make_shared<BSplineSurface>(3, n - 1, knots, nodes, 4, n, poles, weights);
        checkSaddleProjection(cap.curved ? vertex : -1, poles, weights, n, cap.normal);
        for (int id : {side.from, side.to})
            if (!spokes.count(id))
                spokes[id] =
                    model.addEdge(pole, id, std::make_shared<BSplineCurve<3>>(patch->vIsoCurve(id == side.from ? 0. : 1.)), {0, 1});
        model.addGeneratedFace({patch,
                                true,
                                {{{spokes.at(side.from), true, uv(0, 0, 1, 0)},
                                  {side.edge, side.forward, side.forward ? uv(1, 0, 0, 1) : uv(1, 1, 0, -1)},
                                  {spokes.at(side.to), false, uv(0, 1, 1, 0)}}}},
                               EntityKind::Vertex, vertex);
    }
}

// Un toro intero non ha bordi. La distanza dalla pezza al cerchio
// direttore è 1-Lipschitz rispetto allo spostamento del centro del tubo.
// Scarta un arco solo se anche i suoi estremi più lontani sono al sicuro.
void checkTorusClearance(const Body &body, FaceId id, const ToroidalSurface &torus, const std::vector<EdgeId> &edges) {
    const auto &frame = torus.frame();
    const double r = torus.majorRadius(), limit = torus.minorRadius() + linearResolution();
    const auto &surface = *body.face(id).surface;
    std::vector<Interval> todo{{0., kTwoPi}};
    int budget = 4096;
    while (!todo.empty()) {
        cancellationPoint();
        const auto arc = todo.back();
        todo.pop_back();
        const double t = .5 * (arc.lo + arc.hi);
        const auto p = frame.origin() + r * (std::cos(t) * frame.xDir() + std::sin(t) * frame.yDir());
        const auto q = projectPoint(surface, p);
        const double reach = 2. * r * std::sin(.25 * arc.length());
        if (q.distance > limit + reach) continue;
        double distanceToPatch = q.distance;
        if (classifyPointOnFace(body, id, q.point, linearResolution()) == PointLocation::Outside) {
            distanceToPatch = std::numeric_limits<double>::infinity();
            for (auto e : edges) {
                const auto &edge = body.edge(e);
                distanceToPatch = std::min(distanceToPatch, projectPoint(*edge.curve, p, edge.range).distance);
            }
        }
        if (distanceToPatch <= limit) throw std::domain_error("blendEdges: interferenza con una cavità toroidale");
        if (distanceToPatch > limit + reach) continue;
        if (--budget <= 0 || reach < linearResolution())
            throw std::domain_error("blendEdges: distanza dalla cavità toroidale non risolta");
        todo.push_back({arc.lo, t});
        todo.push_back({t, arc.hi});
    }
}

// Una cavità interamente asportata può non intersecare alcun bordo
// del risultato. Le facce ereditate sono emesse nell'ordine del modello.
void checkShellNesting(const Body &source, const Body &result, const std::vector<FaceId> &faces) {
    if (source.isSheet() || source.shells().size() < 2) return;
    const auto before = source.faces();
    std::map<int, ShellId> original;
    for (std::size_t i = 0; i < before.size(); ++i) {
        const auto shell = result.face(faces.at(i)).shell;
        const auto parent = source.face(before[i]).shell;
        if (original.emplace(shell.index, parent).first->second != parent)
            throw std::domain_error("blendEdges: fusione di gusci non prevista");
    }
    std::set<int> changed;
    for (std::size_t i = before.size(); i < faces.size(); ++i) changed.insert(result.face(faces[i]).shell.index);
    for (int id : changed) {
        const ShellId shell(id);
        const SolidClassifier was(source, original.at(id), linearResolution());
        const SolidClassifier now(result, shell, linearResolution());
        for (const auto &[other, parent] : original)
            if (other != id) {
                cancellationPoint();
                const auto prior = was.classify(shellBoundaryPoint(source, parent));
                const auto current = now.classify(shellBoundaryPoint(result, ShellId(other)));
                if (current == PointLocation::Boundary || prior != current)
                    throw std::domain_error("blendEdges: il raccordo invade o separa un guscio interno");
            }
    }
}

// Su gusci distinti una componente di intersezione può chiudersi
// interamente dentro entrambe le facce, senza attraversare alcun bordo.
bool interiorContact(const Body &body, FaceId a, FaceId b, const Box &bounds, double tol) {
    const auto &sa = *body.face(a).surface, &sb = *body.face(b).surface;
    const auto inside = [&](Vec3 p) {
        return projectPoint(sa, p).distance <= tol && projectPoint(sb, p).distance <= tol &&
               classifyPointOnFace(body, a, p, tol) == PointLocation::Inside &&
               classifyPointOnFace(body, b, p, tol) == PointLocation::Inside;
    };
    // Alla tangenza il cerchio si riduce a un punto. Verificare anche
    // il piede sul raccordo, sempre entro i due domini rifilati.
    if (sb.type() == SurfaceType::Sphere) {
        const auto &sphere = static_cast<const SphericalSurface &>(sb);
        const auto q = projectPoint(sa, sphere.frame().origin());
        if (std::abs(q.distance - sphere.radius()) <= tol && inside(q.point)) return true;
    }
    const auto hits = intersectSurfaces(sa, sb, bounds, {}, {tol, kFitTolerance()});
    for (const auto *points : {&hits.isolatedPoints, &hits.tangentPoints, &hits.singularPoints})
        for (auto p : *points)
            if (inside(p)) return true;
    for (const auto *curves : {&hits.curves, &hits.tangentCurves})
        for (const auto &hit : *curves) {
            cancellationPoint();
            for (double f : {.5, .25, .75, 0.})
                if (inside(hit.curve->point(hit.range.lo + f * hit.range.length()))) return true;
        }
    return false;
}

// Su un estremo condiviso, un contatto doppio può separarsi in due
// radici per l'arrotondamento dei poli. La proprietà dell'inviluppo
// convesso certifica il lato del piano su tutta la campata terminale.
bool terminalContact(const Body &body, EdgeId id, FaceId face, double t) {
    const auto &edge = body.edge(id);
    const auto &target = body.face(face);
    if (target.surface->type()!=SurfaceType::Plane || edge.curve->type()!=CurveType::BSpline) return false;
    const auto &frame = static_cast<const Plane &>(*target.surface).frame();
    const bool start = t - edge.range.lo < edge.range.hi - t;
    const auto vertex = start ? body.edgeStart(id) : body.edgeEnd(id);
    bool shared = false;
    for (auto loop : target.loops)
        for (auto f : body.loopFins(loop))
            if (body.finStart(f)==vertex) shared = true;
    if (!shared) return false;
    const auto pieces = rationalBezierPieces(*edge.curve,edge.range);
    if (pieces.empty()) return false;
    const auto &piece = start ? pieces.front() : pieces.back();
    const auto &poles = piece.poles();
    if (poles.size()<3 || t<piece.domain().lo || t>piece.domain().hi) return false;
    int side = 0;
    for (std::size_t i=0; i<poles.size(); ++i) {
        const auto &p = poles[start ? i : poles.size()-1-i];
        const double delta = dot(p-frame.origin(),frame.zDir());
        const double error = std::min(linearResolution(), 16*kMachineEpsilon*(1.+norm(p)+norm(frame.origin())));
        if (std::abs(delta)<=error) continue;
        if (i<2 || side*delta<0.) return false;
        side = delta>0. ? 1 : -1;
    }
    return side!=0;
}

// I controlli dei loop non vedono una pezza che entra in una faccia
// distante. I box scartano solo coppie disgiunte. Il test geometrico
// richiede un contatto sul dominio rifilato, non sul supporto esteso.
void checkJunctionObstacles(const Body &body, const Body &source) {
    const auto inherited = source.faceIds().size();
    const auto faces = body.faces();
    const double tol = linearResolution();
    std::vector<Box> boxes;
    checkShellNesting(source, body, faces);
    for (auto f : faces) boxes.push_back(faceBox(body, f).padded(tol));
    const auto fail = [] { throw std::domain_error("blendEdges: interferenza della giunzione con una faccia non adiacente"); };
    for (std::size_t i = inherited; i < faces.size(); ++i) {
        cancellationPoint();
        const Face &patch = body.face(faces[i]);
        std::set<int> adjacent;
        std::vector<EdgeId> boundary;
        for (auto loop : patch.loops)
            for (auto fin : body.finCycle(loop)) {
                if (const auto mate = body.otherFin(fin); mate.valid()) adjacent.insert(body.finFace(mate).index);
                boundary.push_back(body.fin(fin).edge);
            }
        for (std::size_t j = 0; j < faces.size(); ++j) {
            if (i == j || adjacent.count(faces[j].index) || !boxes[i].overlaps(boxes[j])) continue;
            const auto &face = body.face(faces[j]);
            if (face.surface->type() == SurfaceType::Torus &&
                (face.loops.empty() || (face.loops.size() == 1 && body.loop(face.loops.front()).isolatedVertex.valid())))
                checkTorusClearance(body, faces[i], static_cast<const ToroidalSurface &>(*face.surface), boundary);
            // Una cavita' sferica intera puo' attraversare la pezza senza
            // tagliarne i bordi. Proiettare il centro sulla pezza rifilata.
            if (face.surface->type() == SurfaceType::Sphere && face.loops.size() == 1 &&
                body.loop(face.loops.front()).isolatedVertex.valid()) {
                const auto &sphere = static_cast<const SphericalSurface &>(*face.surface);
                const auto q = projectPoint(*patch.surface, sphere.frame().origin());
                if (q.distance <= sphere.radius() + tol &&
                    classifyPointOnFace(body, faces[i], q.point, tol) != PointLocation::Outside)
                    fail();
            }
            if (patch.shell != face.shell && (j < inherited || i < j) && face.surface->type() != SurfaceType::Plane &&
                patch.surface->type() != SurfaceType::Plane && !face.loops.empty() &&
                !body.loop(face.loops.front()).isolatedVertex.valid()) {
                Box overlap;
                for (int k = 0; k < 3; ++k) {
                    overlap.lo[k] = std::max(boxes[i].lo[k], boxes[j].lo[k]);
                    overlap.hi[k] = std::min(boxes[i].hi[k], boxes[j].hi[k]);
                }
                if (interiorContact(body, faces[i], faces[j], overlap, tol)) fail();
            }
            const auto checkEdge = [&](EdgeId id, std::size_t target) {
                const Edge &e = body.edge(id);
                if (!curveBox(*e.curve, e.range).padded(tol).overlaps(boxes[target])) return;
                cancellationPoint();
                const auto hits = intersectCurveSurface(*e.curve, e.range, *body.face(faces[target]).surface, tol);
                for (double t : hits.parameters) {
                    const auto p = e.curve->point(t);
                    if (distance(p, body.vertex(body.edgeStart(id)).point) <= tol ||
                        distance(p, body.vertex(body.edgeEnd(id)).point) <= tol)
                        continue;
                    if (classifyPointOnFace(body, faces[target], p, tol) == PointLocation::Inside &&
                        !terminalContact(body,id,faces[target],t)) fail();
                }
            };
            for (auto id : boundary) checkEdge(id, j);
            // Un foro o una cavità possono tagliare solo l'interno della
            // pezza. Fra due pezze nuove il ciclo esterno prova già i due versi.
            if (j < inherited)
                for (auto loop : face.loops) {
                    if (body.loop(loop).isolatedVertex.valid()) continue;
                    for (auto fin : body.finCycle(loop)) checkEdge(body.fin(fin).edge, i);
                }
        }
    }
}

// Variazione della normale uscente per unità di lunghezza nella
// direzione interna m. Il segno distingue una punta da una gola.
double normalTurn(const Body &body, FaceId id, Vec3 point, Vec3 m, double scale) {
    const auto &face = body.face(id);
    const auto uv = surfaceUV(*face.surface, point, scale);
    const auto p = facePoint(*face.surface, face.sense, uv.x(), uv.y());
    const auto normal = cross(p.su, p.sv);
    const double du = dot(cross(m, p.sv), normal) / dot(normal, normal);
    const double dv = dot(cross(p.su, m), normal) / dot(normal, normal);
    return dot(m, du * p.nu + dv * p.nv);
}

// Il seno orientato del diedro distingue i due lati del raccordo.
// Cercare anche gli estremi fra due stazioni: una coppia di inversioni
// ravvicinate può lasciare invariato il segno ai bordi dell'intervallo.
std::vector<double> inflectionCuts(const Body &body, EdgeId id) {
    const auto &edge = body.edge(id);
    if (body.isLaminar(id)) return {};
    auto freeform = [&](FinId f) {
        const auto type = body.face(body.finFace(f)).surface->type();
        return type == SurfaceType::BSpline || type == SurfaceType::Revolution || type == SurfaceType::Extrusion;
    };
    if (!freeform(edge.forward) && !freeform(edge.backward)) return {};
    struct Dihedral {
        double sine, cosine, slope;
    };
    const auto angle = [&](double t) {
        auto normal = [&](FinId fin) {
            const auto &face = body.face(body.finFace(fin));
            const auto &curve = *body.fin(fin).pcurve;
            Vec2 jet[2];
            curve.evaluate(t, 1, jet);
            const auto &uv = jet[0], &d = jet[1];
            const auto p = facePoint(*face.surface, face.sense, uv.x(), uv.y());
            return std::make_pair(p.n, d.x() * p.nu + d.y() * p.nv);
        };
        const auto [a, da] = normal(edge.forward);
        const auto [b, db] = normal(edge.backward);
        const auto tangent = normalized(edge.curve->derivative(t));
        // Il prodotto vettoriale delle normali è parallelo alla tangente.
        return Dihedral{dot(cross(a, b), tangent), dot(a, b), dot(cross(da, b) + cross(a, db), tangent)};
    };
    const auto root = [&](double lo, double hi, double Dihedral::*field) {
        const double left = angle(lo).*field;
        for (int j = 0; j < 64; ++j) {
            double m = .5 * (lo + hi);
            if (m == lo || m == hi) break;
            if (angle(m).*field * left > 0.)
                lo = m;
            else
                hi = m;
        }
        return .5 * (lo + hi);
    };
    std::vector<double> cuts;
    bool opposed = false;
    double prev = 0., last = 0.;
    const auto visit = [&](double t, Dihedral v) {
        const auto folded = [&] {
            throw std::domain_error("blendEdges: normali contrapposte lungo lo spigolo " + std::to_string(id.index) +
                                    ", impossibile mantenere un raggio positivo");
        };
        if (std::abs(v.sine) <= angularResolution()) {
            // Lungo una cuspide le normali restano opposte. Un
            // ripiegamento isolato non ammette la stessa continuazione.
            if (v.cosine < 0.) {
                if (prev != 0.) folded();
                opposed = true;
            }
            return;
        }
        if (opposed) folded();
        if (prev * v.sine < 0.) {
            const double m = root(last, t, &Dihedral::sine);
            const auto a = angle(m);
            if (a.cosine < 0.) folded();
            if (std::abs(a.sine) > angularResolution()) throw std::domain_error("blendEdges: inversione discontinua del diedro");
            cuts.push_back(m);
        }
        prev = v.sine;
        last = t;
    };
    if (!body.fin(edge.forward).pcurve || !body.fin(edge.backward).pcurve) return {};
    auto breaks = edge.curve->breakpoints(edge.range);
    for (auto f : {edge.forward, edge.backward}) {
        auto nodes = body.fin(f).pcurve->breakpoints(edge.range);
        breaks.insert(breaks.end(), nodes.begin(), nodes.end());
    }
    std::sort(breaks.begin(), breaks.end());
    breaks.erase(std::unique(breaks.begin(), breaks.end()), breaks.end());
    double before = 0., slope = 0.;
    for (std::size_t i = 1; i < breaks.size(); ++i) {
        cancellationPoint();
        double width = breaks[i] - breaks[i - 1];
        const int steps = std::max(2, int(std::ceil(32. * width / edge.range.length())));
        for (int j = 0; j <= steps; ++j) {
            if (j == 0 && i != 1) continue;
            double f = double(j) / steps;
            if (j == 0) f = 1.e-6;
            if (j == steps && i + 1 == breaks.size()) f = 1. - 1.e-6;
            double t = breaks[i - 1] + width * f;
            const auto v = angle(t);
            if (slope * v.slope < 0. && prev * v.sine >= 0.) {
                double m = root(before, t, &Dihedral::slope);
                visit(m, angle(m));
            }
            visit(t, v);
            slope = v.slope;
            before = t;
        }
    }
    return cuts;
}

void completeBlendHistory(const Body &result, BodyHistory &declared) {
    // I contatti e le chiusure nuovi provengono dalle pezze che li
    // usano. Dichiarali tramite l'incidenza, senza riassegnazioni per
    // prossimita'. I bordi/vertici originali gia' dichiarati restano tali.
    for (EdgeId e : result.edges()) if (!declared.isDeclared(EntityKind::Edge, e.index)) {
        std::vector<HistoryLink> origins;
        const Edge &edge = result.edge(e);
        for (FinId fin : {edge.forward, edge.backward}) if (fin.valid())
            for (const auto &link : declared.origins(EntityKind::Face, result.finFace(fin).index))
                if (link.relation == HistoryRelation::Generated) origins.push_back(link);
        if (!origins.empty()) declared.declareOrigins(EntityKind::Edge, e.index, std::move(origins));
    }
    // Riusa la lista gia' necessaria alla visita. Le dichiarazioni
    // successive riguardano ciascuna un solo vertice distinto.
    auto pendingVertices = result.vertices();
    pendingVertices.erase(std::remove_if(pendingVertices.begin(), pendingVertices.end(), [&](VertexId v) {
        return declared.isDeclared(EntityKind::Vertex, v.index);
    }), pendingVertices.end());
    detail::VertexEdges resultAdjacency(result, detail::VertexEdges::Distinct{pendingVertices.size()});
    for (VertexId v : pendingVertices) {
        std::vector<HistoryLink> origins;
        for (EdgeId e : resultAdjacency.at(v))
            for (auto link : declared.origins(EntityKind::Edge, e.index)) {
                link.relation = HistoryRelation::Generated;
                origins.push_back(link);
            }
        if (!origins.empty()) declared.declareOrigins(EntityKind::Vertex, v.index, std::move(origins));
    }
}

Body blendSurfaceChainsWithGuide(const Body &input, const std::vector<EdgeId> &selected, double size, bool chamfer, const std::vector<ChamferSides> *sides,
                                 BodyHistory *history, bool useGuide, bool boundaryMode = false, const BlendProfileSpec *profile = nullptr, bool propagate = true, bool trackContacts = true, bool consumeEnds = false,
                                 bool tangentRunout = false, const std::set<int> &stationary = {},
                                 const std::map<int, double> &reachFractions = {}, bool acrossCorner = false, bool crease = false,
                                 bool stabilizeEnds = false) {

    if (history) *history = BodyHistory();
    if (!(size > linearResolution())) throw std::domain_error("blendEdges: raggio o distanza non validi");
    Body body = input;
    std::map<int, int> edgeSources;
    std::map<int,EdgeLaw> edgeLaws;
    std::set<int> zeroEnds;
    if(profile)for(const auto &law:profile->paths) {
        const auto paths=blendPaths(input,law.edges);
        if(paths.size()!=1)throw std::domain_error("raggio variabile: percorso non valido");
        for(const auto &piece:paths[0].edges)edgeLaws.emplace(piece.edge.index,EdgeLaw{&law,piece,paths[0].length,paths[0].closed});
        if (!paths[0].closed && !law.radii.empty()) {
            // Gli estremi a zero si chiudono sul vertice senza calotta.
            const auto &head = paths[0].edges.front(), &tail = paths[0].edges.back();
            if ((law.reverse ? law.radii.back() : law.radii.front()) == 0.0)
                zeroEnds.insert((head.reversed ? input.edgeEnd(head.edge) : input.edgeStart(head.edge)).index);
            if ((law.reverse ? law.radii.front() : law.radii.back()) == 0.0)
                zeroEnds.insert((tail.reversed ? input.edgeStart(tail.edge) : input.edgeEnd(tail.edge)).index);
        }
    }
    std::vector<EdgeId> edges = selected;
    std::map<int, ChamferSides> sideOf;
    if (sides)
        for (std::size_t k = 0; k < selected.size() && k < sides->size(); ++k) sideOf[selected[k].index] = (*sides)[k];
    const auto runouts = tangentRunout ? splitBlendRunouts(body, edges, size, chamfer, sideOf, edgeSources, zeroEnds)
                                      : std::map<int, BlendRunout>();
    std::set<int> inflections;
    computePCurves(body);
    if (!chamfer && !tangentRunout && (!profile || (profile->rho == 0. && profile->conicRadius == 0.))) {
        // Il dièdro dipende solo dalle curve e dai supporti dei due lati.
        // Calcola le radici prima di modificare la topologia, poi applica
        // gli split nello stesso ordine della selezione.
        std::vector<std::vector<double>> roots(selected.size());
        std::set<int> unique;
        bool independent = selected.size() >= 2 && !parallelDepth;
        for (auto e : selected)
            if (!unique.insert(e.index).second) independent = false;
        if (independent) {
            std::vector<std::exception_ptr> failures(selected.size());
            parallelFor(selected.size(), std::min(threadCount(0), 8u), [&](std::size_t i) {
                try { roots[i] = inflectionCuts(body, selected[i]); }
                catch (...) { failures[i] = std::current_exception(); }
            });
            for (const auto &failure : failures)
                if (failure) std::rethrow_exception(failure);
        }
        for (std::size_t i = 0; i < selected.size(); ++i) {
            cancellationPoint();
            const auto e = selected[i];
            if (!independent) roots[i] = inflectionCuts(body, e);
            const auto &cuts = roots[i];
            // semv lascia il tratto iniziale sull'identificatore di partenza.
            // La legge e la storia restano riferite all'intero spigolo.
            for (auto it = cuts.rbegin(); it != cuts.rend(); ++it) {
                const auto split = body.semv(e, body.edge(e).curve->point(*it), *it);
                edgeSources[split.edge.index] = e.index;
                if (auto law = edgeLaws.find(e.index); law != edgeLaws.end()) edgeLaws.emplace(split.edge.index, law->second);
                edges.push_back(split.edge);
                inflections.insert(split.vertex.index);
                zeroEnds.insert(split.vertex.index);
            }
        }
    }
    // Un edge chiuso da solo si divide in due: le facce dei raccordi sono pezze aperte.
    for (std::size_t k = 0, count = edges.size(); k < count; ++k) {
        const EdgeId e = edges[k];
        if (body.edgeStart(e) != body.edgeEnd(e)) continue;
        const Edge &edge = body.edge(e);
        const double middle = 0.5 * (edge.range.lo + edge.range.hi);
        const EdgeId half = body.semv(e, edge.curve->point(middle), middle).edge;
        if (history || profile) edgeSources[half.index] = e.index;
        edges.push_back(half);
        if (sides) sideOf[half.index] = sideOf.at(e.index);
    }
    if (edges.size() != selected.size()) computePCurves(body);
    detail::VertexEdges adjacency(body);
    Box box;
    for (VertexId v : body.vertices()) box.add(body.vertex(v).point);
    for (FaceId f : body.faceIds()) box.add(faceBox(body, f));
    const double scale = std::max(box.diagonal(), 1.0);

    std::set<int> pending;
    for (EdgeId e : edges) pending.insert(e.index);
    Model model(body, history ? &input : nullptr, edgeSources);
    std::set<int> stops = zeroEnds, saddles;
    if (profile && profile->saddleRunout && !profile->paths.empty() && profile->rho == 0. && profile->conicRadius == 0.
        && pending.size() >= 4) {
        for (const auto &[id, fan] : junctionFans(body, pending))
            if (fan.faces.size() > 3) {
                saddles.insert(id);
                stops.insert(id);
            }
    }
    std::map<int,SaddleCap> caps;
    if (!chamfer && !tangentRunout && pending.size()>=4
        && (!profile || (!profile->saddleRunout && profile->rho==0. && profile->conicRadius==0.))) {
        for (const auto &[id,fan] : junctionFans(body,pending)) {
            if (!fan.mixed() || fan.faces.size()<4 || stops.count(id)) continue;
            const auto reach = reachFractions.find(id);
            caps.emplace(id, planSaddle(body, id, fan, edgeLaws, size, reach == reachFractions.end() ? 1. : reach->second));
            stops.insert(id);
        }
    }
    std::map<int, BallCorner> corners;
    // Anche su una lamina una stella interna completa ha due appoggi
    // per ogni ramo. junctionFans esclude i bordi liberi al vertice.
    if (!chamfer && !tangentRunout && pending.size() >= 3
        && (!profile || (profile->rho == 0. && profile->conicRadius == 0.)))
        corners = ballCorners(body, model, pending, edgeLaws, size, stops);
    std::vector<LoopChain> chains;
    while (!pending.empty()) {
        LoopChain chain = chainOf(adjacency, EdgeId(*pending.begin()), pending, propagate, &stops);
        if (!chain.closed) for (bool start : {true, false}) {
            ChainFin &cf = start ? chain.fins.front() : chain.fins.back();
            const int vertex = (start ? body.finStart(cf.fin) : body.finEnd(cf.fin)).index;
            if (!caps.count(vertex) && !corners.count(vertex)) continue;
            (start ? cf.start : cf.end) = caps.count(vertex) ? caps.at(vertex).cuts.at(cf.edge.index)
                                                           : corners.at(vertex).cuts.at(cf.edge.index);
            if ((cf.sense ? cf.end - cf.start : cf.start - cf.end) <= 0.
                || arcLength(*body.edge(cf.edge).curve, {std::min(cf.start,cf.end), std::max(cf.start,cf.end)}) <= linearResolution())
                throw std::domain_error("blendEdges: le giunzioni consumano lo stesso spigolo");
        }
        for (const ChainFin &f : chain.fins) pending.erase(f.edge.index);
        chains.push_back(std::move(chain));
    }
    std::vector<detail::BlendMitreUse> mitreCertificates;
    std::vector<detail::BlendBoundaryUse> boundaryCertificates;
    std::set<const Curve<3> *> certifiedMitreCurves;
    // Modifiche delle facce esistenti: edge tolti, fin nuove (con il verso) e
    // edge nuovi senza verso; alla fine i loop si ricollegano per i vertici.
    struct FaceEdit {
        std::set<int> removed;
        std::vector<Body::BuildFin> fixed;
        std::vector<int> free;
    };
    std::map<int, FaceEdit> edits;
    std::vector<std::pair<int, FaceEdit>> newFaces;
    std::set<int> usedVertices, usedCollapsedVertices;
    bool approximateCross = false;
    std::set<const Curve<3> *> ballArcs;
    std::set<const Surface *> guidedCaps;
    std::map<const Curve<3> *, CornerSideTrace> cornerSideTraces;

    for (const LoopChain &chain : chains) {
        const int n = int(chain.fins.size());
        // Nelle reti con calotte e mitre serve il supporto analitico dei
        // rami. I contorni lisci isolati mantengono le isocurve della guida.
        const bool analyticNetwork=!corners.empty() ||
            std::any_of(chain.joints.begin(),chain.joints.end(),[](Joint j) {
                return j==Joint::Mitre || j==Joint::MitreA;
            });
        // Convessita' dalla sezione a meta' della prima fin, con le facce viste come piani.
        const ChainFin &first = chain.fins.front();
        const Edge &firstEdge = body.edge(first.edge);
        const double tm = 0.5 * (firstEdge.range.lo + firstEdge.range.hi);
        const Vec3 pm = firstEdge.curve->point(tm);
        const Vec3 T = normalized(firstEdge.curve->derivative(tm));
        const Vec3 tA = first.sense ? T : -T;
        const Vec3 nA = faceNormal(body, first.a, pm), nB = faceNormal(body, first.b, pm);
        const Vec3 mA = normalized(cross(nA, tA)), mB = normalized(cross(nB, -tA));  // verso l'interno delle facce
        const double angle = std::acos(std::clamp(dot(mA, mB), -1.0, 1.0));
        if (angle > kPi - 1e-6) throw std::domain_error("blendEdges: spigolo liscio (facce tangenti), niente da raccordare");
        const bool cusp = angle < 1e-6;
        double opening = 0.;
        if (cusp) {
            if (chamfer || n != 1 || chain.closed || (profile && (profile->rho != 0. || profile->conicRadius != 0.)))
                throw std::domain_error("blendEdges: facce ripiegate sullo spigolo");
            opening = normalTurn(body, first.a, pm, mA, scale) + normalTurn(body, first.b, pm, mB, scale);
            if (!(std::abs(opening) * scale > angularResolution())) throw std::domain_error("blendEdges: cuspide senza apertura");
        }
        const bool convex = cusp ? opening < 0. : dot(mB, nA) < 0.0;
        // Distanze dello smusso sulle facce A e B (uguali lungo la catena).
        double sizeOnA = size, sizeOnB = size;
        bool haveSizes = false;
        if (sides) {
            for (std::size_t k = 0; k < chain.fins.size(); ++k) {
                const EdgeId e = chain.fins[k].edge;
                if (!sideOf.count(e.index)) continue;  // spigolo aggiunto per tangenza: le distanze della catena
                const auto [onForward, onBackward] = detail::chamferDistances(body, e, sideOf.at(e.index));
                const bool forward = body.edge(e).forward == chain.fins[k].fin;
                const double a = forward ? onForward : onBackward, b = forward ? onBackward : onForward;
                if (!haveSizes) sizeOnA = a, sizeOnB = b, haveSizes = true;
                else if (std::fabs(a - sizeOnA) > 1e-12 * size || std::fabs(b - sizeOnB) > 1e-12 * size)
                    throw std::domain_error("blendEdges: spigoli consecutivi della catena con distanze diverse dello smusso");
            }
        }
        const double reachA = chamfer ? sizeOnA : size;

        // Un coperchio piano chiuso su fianchi tangenti ammette un'altra
        // parametrizzazione della stessa intersezione degli offset: seguire
        // una coordinata monotona del fianco, anziche' le normali al vecchio
        // bordo (che possono intersecarsi anche con offset regolari).
        const bool guideChain = useGuide && !chamfer && chain.closed
            && body.face(chain.a).surface->type() == SurfaceType::Plane
            && std::all_of(chain.joints.begin(), chain.joints.end(), [](Joint j) {
                return j == Joint::Smooth || j == Joint::Split;
            });

        if (guideChain) guidedCaps.insert(body.face(chain.a).surface.get());

        // Pezzi: uno per fin, divisi nei giunti Split.
        std::vector<Piece> pieces;
        const auto makePiece = [&](int f, FaceId b, double from, double to, FaceId a = FaceId()) {
            Piece piece;
            piece.chainFin = f;
            piece.a = a.valid() ? a : chain.fins[std::size_t(f)].a;
            piece.b = b;
            piece.from = from;
            piece.to = to;
            const Edge &edge = body.edge(chain.fins[std::size_t(f)].edge);
            const Face &faceB = body.face(b), &faceA = body.face(piece.a);
            const CurvePtr<3> curve = detail::blendSectionCurve(edge.curve, edge.range, 50.0 * size);
            piece.solver = std::make_unique<SectionSolver>(
                curve, faceA.surface, faceA.sense, faceB.surface, faceB.sense, reachA, chamfer, convex, scale, chamfer ? sizeOnB : -1.0,
                guideChain && faceA.surface->type() == SurfaceType::Plane && faceB.surface->type() == SurfaceType::BSpline &&
                        piece.b == chain.fins[std::size_t(f)].b && piece.a == chain.fins[std::size_t(f)].a
                    ? body.fin(body.otherFin(chain.fins[std::size_t(f)].fin)).pcurve
                    : CurvePtr<2>(),
                0.5 * (edge.range.lo + edge.range.hi), edge.range, boundaryMode, crease);
            if (profile) {
                const int index = chain.fins[std::size_t(f)].edge.index;
                const EdgeId source(edgeSources.count(index) ? edgeSources.at(index) : index);
                const Edge &original = input.edge(source);
                const auto found=edgeLaws.find(source.index);
                if(found==edgeLaws.end()) piece.solver->setProfile(*profile, original.curve, original.range);
                else {
                    const auto &location=found->second;
                    BlendProfileSpec local=*profile; local.paths.clear();
                    local.radii=location.law->radii; local.smooth=location.law->smooth; local.reverse=location.law->reverse;
                    piece.solver->setProfile(local,original.curve,original.range,location.piece.offset,location.total,location.piece.reversed,location.closed);
                }
            }
            const ChainFin &cf = chain.fins[std::size_t(f)];
            piece.solver->setFinSense(cf.sense);
            for (bool start : {true, false}) {
                const int vertex = (start ? body.finStart(cf.fin) : body.finEnd(cf.fin)).index;
                if (caps.count(vertex)) piece.solver->flattenEnd(start ? cf.start : cf.end, start ? cf.end : cf.start);
                if (saddles.count(vertex)) piece.solver->fadeEnd(start ? cf.start : cf.end, start ? cf.end : cf.start);
                const auto it = corners.find(vertex);
                if (it != corners.end())
                    piece.solver->join(start ? cf.start : cf.end, start ? cf.end : cf.start, it->second.radius);
            }
            if (stationary.count(body.finStart(cf.fin).index)) piece.solver->flattenEnd(cf.start, cf.end);
            if (stationary.count(body.finEnd(cf.fin).index)) piece.solver->flattenEnd(cf.end, cf.start);
            const auto runout = runouts.find(cf.edge.index);
            if (runout != runouts.end()) piece.solver->setBlendRunout(runout->second);
            piece.blend = std::make_unique<EdgeBlend>(*piece.solver, curve, piece.rangeOf(), trackContacts && !piece.solver->analyticRunout());
            return piece;
        };
        // Seme di una sezione in t: continuazione nel raggio dalla stima piana.
        const auto seedAt = [&](Piece &piece, double t) {
            const Edge &edge = body.edge(chain.fins[std::size_t(piece.chainFin)].edge);
            const Vec3 p = edge.curve->point(t);
            const Face &faceB = body.face(piece.b), &faceA = body.face(piece.a);
            const Vec2 uvA = surfaceUV(*faceA.surface, p, scale), uvB = surfaceUV(*faceB.surface, p, scale);
            const FacePoint pa = facePoint(*faceA.surface, faceA.sense, uvA.x(), uvA.y()), pb = facePoint(*faceB.surface, faceB.sense, uvB.x(), uvB.y());
            const Vec3 tangent = normalized(edge.curve->derivative(t));
            const Vec3 ta = chain.fins[std::size_t(piece.chainFin)].sense ? tangent : -tangent;
            const Vec3 ma = normalized(cross(pa.n, ta)), mb = normalized(cross(pb.n, -ta));
            const double localAngle = std::acos(std::clamp(dot(ma, mb), -1.0, 1.0));
            const auto guess = [&](const FacePoint &q, const Vec3 &direction, double reach, double *uv, const Vec2 &at) {
                const Vec3 d = reach * direction;
                const double a11 = dot(q.su, q.su), a12 = dot(q.su, q.sv), a22 = dot(q.sv, q.sv);
                const double b1 = dot(q.su, d), b2 = dot(q.sv, d), det = a11 * a22 - a12 * a12;
                uv[0] = at.x() + (b1 * a22 - a12 * b2) / det;
                uv[1] = at.y() + (a11 * b2 - a12 * b1) / det;
            };
            Section seed;
            bool found = false;
            for (double fraction : {1.0 / 64.0, 1.0 / 32.0, 1.0 / 16.0, 1.0 / 8.0, 1.0 / 4.0, 1.0 / 2.0, 1.0}) {
                // Alla cuspide i piani tangenti coincidono. La distanza
                // fra gli appoggi cresce come |apertura| s²/2. Partire
                // da una distanza di 2R direttamente al raggio locale,
                // evitando archi quasi semicircolari a raggi intermedi fittizi.
                // Il contatto può saltare una piega C0. I raggi intermedi
                // possono non avere soluzione anche se quello richiesto esiste.
                if ((cusp || acrossCorner) && fraction != 1.) continue;
                const double r = fraction * reachA;
                Section trial = seed;
                bool ok = found && piece.solver->solve(t, false, trial, r);
                if (!ok) {
                    trial = Section();
                    const double reach = cusp      ? 2. * std::sqrt(piece.solver->radiusAt(t, false) / std::abs(opening))
                                         : chamfer ? r
                                                   : r / std::tan(0.5 * localAngle);
                    guess(pa, ma, reach, trial.x, uvA);
                    guess(pb, mb, chamfer ? r * sizeOnB / sizeOnA : reach, trial.x + 2, uvB);
                    ok = piece.solver->solve(t, false, trial, r);
                }
                if (ok) {
                    seed = trial;
                    found = true;
                } else if (fraction == 1.0 || found) {
                    throw std::domain_error("blendEdges: sezione del raccordo non trovata (raggio troppo grande?)");
                }
            }
            if (!found) throw std::domain_error("blendEdges: sezione del raccordo non trovata (raggio troppo grande?)");
            if (cusp && (!(dot(seed.row[0].p - p, ma) > 0.) || !(dot(seed.row[2].p - p, mb) > 0.)))
                throw std::domain_error("blendEdges: contatti dietro la cuspide");
            piece.blend->seed(seed);
        };
        // Seme dalla stessa palla su un'altra coppia di supporti (Split/SplitA).
        // `t`: il parametro del punto sull'edge del pezzo (nel vertice e' quello del suo edge, non dell'altro).
        const auto seedFrom = [&](Piece &piece, const Section &known, double t) {
            Section s = known;
            const Vec2 uvA = surfaceUV(*body.face(piece.a).surface, known.row[0].p, scale);
            s.x[0] = uvA.x();
            s.x[1] = uvA.y();
            const Vec2 uvB = surfaceUV(*body.face(piece.b).surface, known.row[2].p, scale);
            s.x[2] = uvB.x();
            s.x[3] = uvB.y();
            if (!piece.solver->solve(t, false, s)) throw std::domain_error("blendEdges: sezione del raccordo non trovata nel giunto della catena");
            piece.blend->seed(s);
        };

        // Il contatto (riga 0 su A, 2 su B) attraversa lo spigolo `boundary` della faccia `face`:
        // il parametro, da `inside` (contatto dentro la faccia) nel verso `direction` dell'edge.
        // Con `vertex` (estremi delle catene) si cerca l'attraversamento piu'
        // vicino al vertice: lungo uno spigolo che si avvolge attorno alla
        // faccia (un filetto su un cilindro) il contatto cambia lato rispetto
        // al bordo a ogni mezzo giro, e partendo da meta' spigolo si trovava
        // un attraversamento lontano, nel mezzo della catena.
        const auto crossing = [&](Piece &piece, int row, EdgeId boundary, FaceId face, double inside, double direction,
                                  bool extendBoundary = false, const Interval *endWindow = nullptr,
                                  double vertex = std::numeric_limits<double>::quiet_NaN(), const Plane *stop = nullptr) {
            const Edge &g = body.edge(boundary);
            const FinId gFin = g.forward.valid() && body.finFace(g.forward) == face ? g.forward : g.backward;
            const bool gSense = body.fin(gFin).sense;
            const Edge &edge = body.edge(chain.fins[std::size_t(piece.chainFin)].edge);
            // Senza finestre speciali il bordo e' la cucitura intera (seamChain).
            const std::vector<EdgeId> seam = extendBoundary ? std::vector<EdgeId>{boundary} : seamChain(adjacency, boundary);
            const auto sideOf = [&](const Vec3 &p) {
                if (stop) return dot(stop->frame().zDir(), p - stop->frame().origin());
                Interval window = g.range;
                if (extendBoundary && g.curve->type() == CurveType::Line) {
                    const double margin = 50.0 * size / norm(g.curve->derivative(0.5 * (g.range.lo + g.range.hi)));
                    window = {g.range.lo - margin, g.range.hi + margin};
                }
                if (endWindow) window = *endWindow;
                CurveProjection q = projectPoint(*g.curve, p, window);
                const Edge *on = &g;
                bool onSense = gSense;
                for (std::size_t k = 1; k < seam.size(); ++k) {
                    const Edge &other = body.edge(seam[k]);
                    const CurveProjection candidate = projectPoint(*other.curve, p, other.range);
                    if (candidate.distance < q.distance) {
                        q = candidate;
                        on = &other;
                        onSense = body.fin(body.finFace(other.forward) == face ? other.forward : other.backward).sense;
                    }
                }
                Vec3 tg = normalized(on->curve->derivative(q.parameter));
                if (!onSense) tg = -tg;
                const Vec3 m = cross(faceNormal(body, face, q.point), tg);  // verso l'interno della faccia
                return dot(p - q.point, m);
            };
            if (std::isfinite(vertex)) {
                // Il lato interno dallo spigolo stesso appena prima del vertice
                // (sta nella faccia), poi dal vertice verso l'interno fino al
                // primo contatto dentro la faccia.
                const double speed = norm(edge.curve->derivative(vertex));
                double reference = 0.0;
                for (double fraction : {1e-3, 1e-2, 1e-1}) {
                    reference = sideOf(edge.curve->point(vertex - direction * fraction * size / speed));
                    if (std::fabs(reference) > 1e-12 * scale) break;
                }
                if (std::fabs(reference) > 1e-12 * scale) {
                    const double sign = reference > 0.0 ? 1.0 : -1.0;
                    double t = vertex, step = 0.25 * size / speed;
                    while (true) {
                        if (direction * (inside - t) >= 0.0) break;  // oltre meta': si parte da li'
                        double value = 0.0;
                        try {
                            value = sign * sideOf(piece.blend->section(t).row[row].p);
                        } catch (const std::domain_error &) {
                            value = 0.0;
                        }
                        if (value > 1e-13 * scale) {
                            inside = t;
                            break;
                        }
                        t -= direction * step;
                        step = std::min(1.5 * step, 0.5 * size / speed);
                    }
                }
            }
            const auto rawSide = [&](double t) { return sideOf(piece.blend->section(t).row[row].p); };
            double t0 = inside;
            const double initialSide = rawSide(t0);
            if (std::fabs(initialSide) <= 1e-13 * scale)
                throw std::domain_error("blendEdges: il contatto del raccordo coincide con il bordo della faccia (raggio troppo grande?)");
            // Il verso topologico della fin e la parametrizzazione di una
            // pezza B-spline possono avere segni opposti. Il punto `inside`
            // e' verificato sulla faccia: il suo segno stabilisce una volta
            // per tutte quale semipiano e' l'interno.
            const double insideSign = initialSide > 0.0 ? 1.0 : -1.0;
            const auto side = [&](double t) { return insideSign * rawSide(t); };
            double g0 = insideSign * initialSide;
            const double speed = norm(edge.curve->derivative(inside));
            // Passi al piu' di mezza misura (oltre il vertice le superfici si prolungano: non troppo lontano).
            const double largest = 0.5 * size / speed;
            double step = direction * 0.25 * size / speed, t1 = t0, g1 = g0, travelled = 0.0;
            while (true) {
                t1 = t0 + step;
                bool computed = true;
                try {
                    g1 = side(t1);
                } catch (const std::domain_error &) {
                    computed = false;
                }
                if (!computed) {
                    step *= 0.25;
                    if (std::fabs(step) * speed < 1e-9 * size) {
                        // Su un angolo di un loft i due contatti possono
                        // incontrarsi tra loro senza attraversare il bordo
                        // della pezza B-spline. L'ultima sezione valida basta
                        // per estendere le due superfici fino alla mitra; le
                        // intersezioni e il controllo finale del body
                        // stabiliscono poi se il raggio e' davvero possibile.
                        return direction > 0.0 ? edge.range.hi : edge.range.lo;
                    }
                    continue;
                }
                if (!(g1 > 0.0)) break;
                t0 = t1;
                g0 = g1;
                // Il limite vale oltre il vertice (le superfici prolungate): lungo
                // lo spigolo il percorso dipende dalla sua lunghezza, non dal raggio
                // (su un arco lungo con un raggio piccolo si fermava prima del vertice).
                if (direction > 0.0 ? t1 > edge.range.hi : t1 < edge.range.lo) travelled += std::fabs(step) * speed;
                if (travelled > 50.0 * size) {
                    return direction > 0.0 ? edge.range.hi : edge.range.lo;
                }
                step = direction * std::min(1.5 * std::fabs(step), largest);
            }
            // Regula falsi (Illinois) tra t0 (dentro) e t1 (fuori).
            int stale = 0;
            for (int iteration = 0; iteration < 200; ++iteration) {
                const double t = std::fabs(g0 - g1) > 0.0 ? t1 - g1 * (t1 - t0) / (g1 - g0) : 0.5 * (t0 + t1);
                const double gt = side(t);
                if (std::fabs(gt) < 1e-13 * scale || std::fabs(t1 - t0) < 1e-15 * (1.0 + std::fabs(t))) return t;
                if (gt > 0.0) {
                    t0 = t, g0 = gt;
                    if (stale == -1) g1 *= 0.5;
                    stale = -1;
                } else {
                    t1 = t, g1 = gt;
                    if (stale == 1) g0 *= 0.5;
                    stale = 1;
                }
            }
            return 0.5 * (t0 + t1);
        };

        // Il test del lato puo' fermarsi sul vecchio vertice quando la
        // continuazione numerica raggiunge una cucitura tangente. Raffina il
        // contatto esatto contro la curva reale prima di cambiare appoggio:
        // il vertice del trim non e' necessariamente il punto di passaggio.
        const auto refineCrossing = [&](Piece &piece, int row, EdgeId boundary, double parameter) {
            const Edge &edge = body.edge(boundary);
            const auto contact = [&](double t) {
                const Section &s = piece.blend->section(t);
                return detail::BlendContactJet{s.row[row].p, s.drow[row].p};
            };
            const auto seam = [&](double t) {
                if (t < edge.range.lo || t > edge.range.hi)
                    throw std::domain_error("blendEdges: raffinamento fuori dalla cucitura");
                return detail::BlendContactJet{edge.curve->point(t), edge.curve->derivative(t)};
            };
            try {
                double t = parameter, onEdge = projectPoint(*edge.curve, contact(t).point, edge.range).parameter;
                const double tolerance = std::max(linearResolution(), edge.tolerance);
                if (distance(contact(t).point, seam(onEdge).point) <= tolerance) return parameter;
                detail::meetBlendContacts(contact, seam, size, scale, t, onEdge);
                if (distance(contact(t).point, seam(onEdge).point) <= tolerance) return t;
            } catch (const std::domain_error &) {
                // Il chiamante conserva la validazione originale del giunto.
            }
            return parameter;
        };
        for (int f = 0; f < n; ++f) {
            const ChainFin &cf = chain.fins[std::size_t(f)];
            pieces.push_back(makePiece(f, cf.b, cf.start, cf.end));
        }
        // La ricerca della prima sezione e' uno dei passi piu' costosi sui
        // raccordi tra superfici libere. I pezzi non condividono solver ne'
        // cache: si possono inizializzare in parallelo e si rilanciano gli
        // errori nell'ordine della catena.
        std::vector<std::exception_ptr> seedErrors(pieces.size());
        parallelFor(pieces.size(), threadCount(0), [&](std::size_t p) {
            try {
                const ChainFin &cf = chain.fins[std::size_t(pieces[p].chainFin)];
                seedAt(pieces[p], 0.5 * (cf.start + cf.end));
            } catch (...) {
                seedErrors[p] = std::current_exception();
            }
        });
        for (const std::exception_ptr &error : seedErrors)
            if (error) std::rethrow_exception(error);
        // Giunti Split/SplitA: il contatto sul supporto diviso attraversa c
        // prima o dopo il vertice; il pezzo di passaggio usa i due supporti reali.
        const int jointCount = chain.closed ? n : n - 1;
        std::vector<int> splitAt(static_cast<std::size_t>(jointCount), -1);  // indice del pezzo che comincia sul giunto di passaggio
        for (int j = jointCount - 1; j >= 0; --j) {
            const Joint joint = chain.joints[std::size_t(j)];
            if (joint != Joint::Split && joint != Joint::SplitA) continue;
            const bool onA = joint == Joint::SplitA;
            const int row = onA ? 0 : 2;
            const int i = j, k = (j + 1) % n;
            const ChainFin &fi = chain.fins[std::size_t(i)], &fk = chain.fins[std::size_t(k)];
            const EdgeId c = chain.third[std::size_t(j)];
            // Pezzi (nell'ordine attuale) delle fin i e k.
            int pi = -1;
            for (int q = 0; q < int(pieces.size()); ++q)
                if (pieces[std::size_t(q)].chainFin == i) pi = q;
            Piece &before = pieces[std::size_t(pi)];
            // Ogni coordinata intrinseca raggiunge la stessa cucitura con
            // un parametro proprio. Rifilare entrambi i pezzi sul contatto
            // reale evita i ponti costruiti sui vecchi piani di sezione.
            if (guideChain && !onA && before.a == fk.a) {
                int pk = -1;
                for (int r = 0; r < int(pieces.size()); ++r)
                    if (pieces[std::size_t(r)].chainFin == k && pk < 0) pk = r;
                Piece &rest = pieces[std::size_t(pk)];
                if (before.solver->intrinsicGuide() || rest.solver->intrinsicGuide()) {
                    const double dirI = fi.end > fi.start ? 1.0 : -1.0;
                    const double dirK = fk.end > fk.start ? 1.0 : -1.0;
                    double end = crossing(before, 2, c, before.b, 0.5*(fi.start+fi.end), dirI);
                    double start = crossing(rest, 2, c, rest.b, 0.5*(fk.start+fk.end), -dirK);
                    // Il bordo sorgente puo' essere approssimato: i due attraversamenti
                    // indipendenti non minimizzano lo scarto fra le sezioni. Raffinarne
                    // insieme i contatti, entro la risoluzione sorgente, prima dello
                    // stesso controllo di coincidenza. Nessuna tolleranza allargata.
                    const Section initialA = before.blend->section(end), initialB = rest.blend->section(start);
                    const auto mismatch = [](const Section &a, const Section &b) {
                        return squaredNorm(a.row[0].p-b.row[0].p) + squaredNorm(a.row[2].p-b.row[2].p);
                    };
                    if (std::max(distance(initialA.row[0].p,initialB.row[0].p),distance(initialA.row[2].p,initialB.row[2].p)) > 1e-9*scale) {
                        for (int iteration=0;iteration<6;++iteration) {
                            bool improved=false;
                            for (int side=0;side<2;++side) {
                                Piece &moving=side==0?before:rest;
                                double &parameter=side==0?end:start;
                                const Section a=moving.blend->section(parameter);
                                const Section b=(side==0?rest:before).blend->section(side==0?start:end);
                                const double speed2=squaredNorm(a.drow[0].p)+squaredNorm(a.drow[2].p);
                                if (!(speed2>0.)) continue;
                                const double step=(dot(b.row[0].p-a.row[0].p,a.drow[0].p)+dot(b.row[2].p-a.row[2].p,a.drow[2].p))/speed2;
                                if (!std::isfinite(step) || step*step*speed2 > linearResolution()*linearResolution()) continue;
                                Section candidate;
                                try { candidate=moving.blend->section(parameter+step); }
                                catch (const std::domain_error &) { continue; }
                                const Section &original=side==0?initialA:initialB;
                                if (std::max(distance(candidate.row[0].p,original.row[0].p),distance(candidate.row[2].p,original.row[2].p))>linearResolution()) continue;
                                const Edge &boundary=body.edge(c);
                                if (projectPoint(*boundary.curve,candidate.row[2].p,boundary.range).distance
                                    > std::max(linearResolution(),boundary.tolerance)) continue;
                                if (mismatch(candidate,b)<mismatch(a,b)) { parameter+=step; improved=true; }
                            }
                            if (!improved) break;
                        }
                    }
                    const Section &a = before.blend->section(end), &b = rest.blend->section(start);
                    if (std::max(distance(a.row[0].p, b.row[0].p), distance(a.row[2].p, b.row[2].p)) > 1e-9 * scale)
                        throw std::domain_error("blendEdges: i raccordi del coperchio non coincidono sulla cucitura del fianco");
                    before.to = end;
                    rest.from = start;
                    rest.startOnC = c;
                    rest.startVertex = body.finEnd(fi.fin);
                    continue;
                }
            }
            const Section &atVertex = before.blend->section(fi.end, fi.end == body.edge(fi.edge).range.hi);
            const Vec3 q = atVertex.row[row].p;
            const FaceId support = onA ? fi.a : fi.b;
            EdgeId nearestC = c;
            CurveProjection onC = projectPoint(*body.edge(c).curve, q, body.edge(c).range);
            for (EdgeId other : seamChain(adjacency, c)) {
                if (other == c) continue;  // gia' proiettato sullo stesso intervallo
                const CurveProjection candidate = projectPoint(*body.edge(other).curve, q, body.edge(other).range);
                if (candidate.distance < onC.distance) onC = candidate, nearestC = other;
            }
            Vec3 tg = normalized(body.edge(nearestC).curve->derivative(onC.parameter));
            const FinId cFin = body.finFace(body.edge(nearestC).forward) == support ? body.edge(nearestC).forward : body.edge(nearestC).backward;
            if (!body.fin(cFin).sense) tg = -tg;
            const double sideAtVertex = dot(q - onC.point, cross(faceNormal(body, support, onC.point), tg));
            // Il contatto attraversa c proprio nel vertice (sezione per c): il passaggio e' il vertice.
            if (std::fabs(sideAtVertex) <= 1e-9 * scale) continue;
            const auto nearVertex = [&](const ChainFin &cf, double t, double atVertex) {
                return std::fabs(t - atVertex) * norm(body.edge(cf.edge).curve->derivative(atVertex)) <= 1e-7 * size;
            };
            if (sideAtVertex < 0.0) {
                // Il contatto e' gia' sulla faccia di k nel vertice: si passa sulla fin i.
                const double dir = fi.end > fi.start ? 1.0 : -1.0;
                double t = crossing(before, row, c, support, 0.5 * (fi.start + fi.end), dir);
                if (onA || t == fi.end) t = refineCrossing(before, row, c, t);
                if (nearVertex(fi, t, fi.end)) continue;
                Piece after = makePiece(i, fk.b, t, fi.end, fk.a);
                after.startOnA = onA;
                after.startOnC = c;
                after.startVertex = body.finEnd(fi.fin);
                seedFrom(after, before.blend->section(t), t);
                before.to = t;
                pieces.insert(pieces.begin() + pi + 1, std::move(after));
                splitAt[std::size_t(j)] = pi + 1;
            } else {
                // Sulla fin k, ancora con la faccia di i.
                int pk = -1;
                for (int r = 0; r < int(pieces.size()); ++r)
                    if (pieces[std::size_t(r)].chainFin == k && pk < 0) pk = r;
                Piece bridge = makePiece(k, fi.b, fk.start, fk.end, fi.a);
                seedFrom(bridge, atVertex, fk.start);
                // La sezione nel vertice sull'edge k: lo stesso punto, un'altra curva.
                const double dir = fk.end > fk.start ? 1.0 : -1.0;
                double t = crossing(bridge, row, c, support, fk.start, dir);
                if (onA || t == fk.end) t = refineCrossing(bridge, row, c, t);
                if (nearVertex(fk, t, fk.start)) continue;
                bridge.to = t;
                Piece &rest = pieces[std::size_t(pk)];
                rest.from = t;
                rest.startOnA = onA;
                rest.startOnC = c;
                rest.startVertex = body.finEnd(fi.fin);
                pieces.insert(pieces.begin() + pk, std::move(bridge));
                splitAt[std::size_t(j)] = pk + 1;
                if (pk == 0) {
                    // Catena chiusa: il pezzo di passaggio sta all'inizio.
                }
            }
        }

        // Due cuciture tangenti su supporti opposti possono scambiarsi
        // l'ordine quando il raggio consuma il tratto fra i loro vertici.
        // Ricostruisci la coppia intermedia; se il passaggio supera anche
        // un vertice della guida, continua sulla fin adiacente reale.
        for (std::size_t pass = 0; pass < 2*pieces.size(); ++pass) {
            std::size_t p = 0;
            for (; p < pieces.size(); ++p) {
                const Piece &piece = pieces[p];
                const ChainFin &cf = chain.fins[std::size_t(piece.chainFin)];
                if ((cf.end-cf.start)*(piece.to-piece.from) < 0.0) break;
            }
            if (p == pieces.size()) break;
            if (pieces.size() < 3 || (!chain.closed && (p == 0 || p+1 == pieces.size())))
                throw std::domain_error("blendEdges: passaggio tangente oltre l'estremo della catena");
            Piece &middle = pieces[p], &before = pieces[(p+pieces.size()-1)%pieces.size()],
                  &after = pieces[(p+1)%pieces.size()];
            const ChainFin &cf = chain.fins[std::size_t(middle.chainFin)];
            const double direction = cf.end > cf.start ? 1.0 : -1.0;
            if (before.chainFin == middle.chainFin && after.chainFin != middle.chainFin &&
                middle.a == after.a && middle.b == after.b && middle.startOnC.valid()) {
                const ChainFin &following = chain.fins[std::size_t(after.chainFin)];
                const double nextDirection = following.end > following.start ? 1.0 : -1.0;
                Piece bridge = makePiece(after.chainFin, before.b, following.start, following.end, before.a);
                seedFrom(bridge, before.blend->section(cf.end), following.start);
                const bool onA = middle.startOnA;
                double end = crossing(bridge, onA ? 0 : 2, middle.startOnC, onA ? bridge.a : bridge.b,
                                      following.start, nextDirection);
                if (onA) end = refineCrossing(bridge, 0, middle.startOnC, end);
                before.to = cf.end;
                bridge.to = end;
                after.from = end;
                after.startOnC = middle.startOnC;
                after.startOnA = onA;
                after.startVertex = middle.startVertex;
                middle = std::move(bridge);
            } else if (before.chainFin != middle.chainFin && after.chainFin == middle.chainFin &&
                       middle.a == before.a && middle.b == before.b && after.startOnC.valid()) {
                const ChainFin &preceding = chain.fins[std::size_t(before.chainFin)];
                const double previousDirection = preceding.end > preceding.start ? 1.0 : -1.0;
                Piece bridge = makePiece(before.chainFin, after.b, preceding.start, preceding.end, after.a);
                seedFrom(bridge, after.blend->section(cf.start), preceding.end);
                const bool onA = after.startOnA;
                double start = crossing(bridge, onA ? 0 : 2, after.startOnC, onA ? bridge.a : bridge.b,
                                        preceding.end, -previousDirection);
                if (onA) start = refineCrossing(bridge, 0, after.startOnC, start);
                before.to = start;
                bridge.from = start;
                bridge.startOnC = after.startOnC;
                bridge.startOnA = onA;
                bridge.startVertex = after.startVertex;
                after.from = cf.start;
                after.startOnC = EdgeId();
                middle = std::move(bridge);
            } else if (before.chainFin == middle.chainFin && after.chainFin == middle.chainFin &&
                       middle.startOnC.valid() && after.startOnC.valid() && middle.startOnA != after.startOnA) {
                const bool firstOnA = after.startOnA;
                const EdgeId firstSeam = after.startOnC, secondSeam = middle.startOnC;
                const VertexId firstVertex = after.startVertex, secondVertex = middle.startVertex;
                const double first = refineCrossing(before, firstOnA ? 0 : 2, firstSeam, middle.to);
                Piece bridge = makePiece(middle.chainFin, firstOnA ? before.b : after.b,
                                         first, cf.end, firstOnA ? after.a : before.a);
                seedFrom(bridge, before.blend->section(first), first);
                const double second = refineCrossing(bridge, firstOnA ? 2 : 0, secondSeam, middle.from);
                if (!(direction*(second-first) > 0.0))
                    throw std::domain_error("blendEdges: passaggi tangenti sovrapposti non ordinabili");
                bridge.to = second;
                bridge.startOnC = firstSeam;
                bridge.startOnA = firstOnA;
                bridge.startVertex = firstVertex;
                before.to = first;
                after.from = second;
                after.startOnC = secondSeam;
                after.startOnA = !firstOnA;
                after.startVertex = secondVertex;
                middle = std::move(bridge);
            } else {
                throw std::domain_error("blendEdges: tratto consumato fra passaggi tangenti non ricostruibile");
            }
        }
        for (const Piece &piece : pieces) {
            const ChainFin &cf = chain.fins[std::size_t(piece.chainFin)];
            if (!((cf.end-cf.start)*(piece.to-piece.from) > 0.0))
                throw std::domain_error("blendEdges: passaggi tangenti senza avanzamento lungo la guida");
        }

        // Nelle inversioni e agli estremi tangenti piano/toro gli offset
        // hanno lo stesso centro. La sezione collassa nel vertice con
        // il raggio locale, senza attraversare il ventaglio.
        std::array<bool, 2> tangentTips{};
        if (!chain.closed && !chamfer) for (bool atStart : {true, false}) {
            const ChainFin &cf = chain.fins[std::size_t(atStart ? 0 : n - 1)];
            Piece &piece = atStart ? pieces.front() : pieces.back();
            const auto a = body.face(piece.a).surface->type(), b = body.face(piece.b).surface->type();
            const bool inversion = inflections.count((atStart ? body.finStart(cf.fin) : body.finEnd(cf.fin)).index);
            const bool planeTorus =
                (a == SurfaceType::Plane && b == SurfaceType::Torus) || (a == SurfaceType::Torus && b == SurfaceType::Plane);
            if (!inversion && (profile || !planeTorus)) continue;
            const double t = atStart ? cf.start : cf.end;
            if ((atStart ? piece.from : piece.to) != t || piece.solver->zeroEndpoint(t)) continue;
            const VertexId vertex = atStart ? body.finStart(cf.fin) : body.finEnd(cf.fin);
            const Vec3 point = body.vertex(vertex).point;
            const Vec3 normal = faceNormal(body, piece.a, point);
            if (norm(normal - faceNormal(body, piece.b, point)) > angularResolution()) {
                if (inversion) throw std::domain_error("blendEdges: tangenza non verificata nel cambio di concavità");
                continue;
            }

            const double step = 0.001 * ((atStart ? piece.to : piece.from) - t);
            const Section one = piece.blend->section(t + step), two = piece.blend->section(t + step / 2.0),
                          three = piece.blend->section(t + step / 4.0);
            Section limit = three;
            limit.t = t;
            limit.center = point + (convex ? -1. : 1.) * piece.solver->radiusAt(t, step < 0.) * normal;
            limit.residual = limit.noise = 0.0;
            for (int row = 0; row < 3; ++row) {
                const HPoint estimate = (1.0 / 3.0) * (one.row[row] - 6.0 * two.row[row] + 8.0 * three.row[row]);
                if (!(estimate.w > 0.0) || distance(estimate.p / estimate.w, point) > linearResolution())
                    throw std::domain_error("blendEdges: limite della sezione tangente non risolto");
                limit.row[row] = {point, 1.0};
                limit.drow[row] = (1.0 / 3.0) * (one.drow[row] - 6.0 * two.drow[row] + 8.0 * three.drow[row]);
            }
            for (int i = 0; i < 4; ++i) {
                limit.x[i] = (one.x[i] - 6.0 * two.x[i] + 8.0 * three.x[i]) / 3.0;
                limit.dx[i] = (one.dx[i] - 6.0 * two.dx[i] + 8.0 * three.dx[i]) / 3.0;
            }
            piece.blend->seed(limit);
            piece.tangentTip = tangentTips[atStart] = true;
        }

        // Se il contatto supera un bordo terminale, passa al supporto
        // tangente adiacente prima della chiusura sullo stesso coperchio.
        // Il bordo consumato scompare; i due contatti terminali possono
        // quindi accorciare bordi con vertici originali distinti.
        struct AdvancedEnd { EdgeId boundary; VertexId vertex; };
        std::map<std::pair<bool, bool>, AdvancedEnd> advancedEnds;
        if (!chain.closed && !chamfer) for (bool atStart : {true, false}) for (bool onA : {false, true}) {
            if (tangentTips[atStart]) continue;
            const ChainFin &cf = chain.fins[std::size_t(atStart ? 0 : n-1)];
            const int index = atStart ? 0 : int(pieces.size())-1;
            Piece &piece = pieces[std::size_t(index)];
            const VertexId vertex = atStart ? body.finStart(cf.fin) : body.finEnd(cf.fin);
            if (corners.count(vertex.index) || caps.count(vertex.index)) continue;
            const FinId fin = onA ? cf.fin : body.otherFin(cf.fin);
            const FinId boundaryFin = (atStart == onA) ? body.fin(fin).previous : body.fin(fin).next;
            const EdgeId boundary = body.fin(boundaryFin).edge;
            const Edge &edge = body.edge(boundary);
            if (!edge.curve || body.isLaminar(boundary) || adjacency.at(vertex).size() != 3) continue;
            const double endpoint = atStart ? cf.start : cf.end;
            const int row = onA ? 0 : 2;
            const FaceId support = onA ? piece.a : piece.b, other = onA ? piece.b : piece.a;
            const double dir = (cf.end > cf.start ? 1.0 : -1.0)*(atStart ? -1.0 : 1.0);
            double test = endpoint;
            try { test = crossing(piece, row, boundary, support, 0.5*(piece.from+piece.to), dir, false, &edge.range, endpoint); }
            catch (const std::domain_error &) { continue; }
            const Vec3 contact = piece.blend->section(test).row[row].p;
            const bool boundaryStart = body.edgeStart(boundary) == vertex;
            const double farParameter = boundaryStart ? edge.range.hi : edge.range.lo;
            const Vec3 farPoint = edge.curve->point(farParameter);
            const auto closest = projectPoint(*edge.curve, contact, edge.range);
            Vec3 jet[2];
            if (boundaryStart) edge.curve->evaluateLeft(farParameter, 1, jet);
            else edge.curve->evaluate(farParameter, 1, jet);
            if (!(norm(jet[1]) > 0.0)) continue;
            const Vec3 beyond = (boundaryStart ? 1.0 : -1.0)*normalized(jet[1]);
            if (distance(closest.point, farPoint) > 1e-7*scale || dot(contact-farPoint, beyond) <= 1e-8*scale) continue;
            const VertexId far = boundaryStart ? body.edgeEnd(boundary) : body.edgeStart(boundary);
            const FaceId cap = body.finFace(body.otherFin(boundaryFin));
            const auto at = adjacency.at(far);
            if (at.size() != 3) continue;
            EdgeId seam, nextBoundary;
            FaceId nextSupport;
            for (EdgeId candidate : at) {
                if (candidate == boundary || body.isLaminar(candidate)) continue;
                const Edge &g = body.edge(candidate);
                const FaceId a = body.finFace(g.forward), b = body.finFace(g.backward);
                if (a == support || b == support) { seam = candidate; nextSupport = a == support ? b : a; }
                if (a == cap || b == cap) nextBoundary = candidate;
            }
            if (!seam.valid() || !nextBoundary.valid() || nextSupport == cap || nextSupport == other) continue;
            const Edge &nb = body.edge(nextBoundary);
            if (body.finFace(nb.forward) != nextSupport && body.finFace(nb.backward) != nextSupport) continue;
            const Vec3 q = body.vertex(far).point;
            if (dot(faceNormal(body, support, q), faceNormal(body, nextSupport, q)) < 1.0-1e-6) continue;
            const double t = crossing(piece, row, seam, support, 0.5*(piece.from+piece.to), dir, false, nullptr, endpoint);
            const double inner = atStart ? piece.to : piece.from;
            const double margin = 0.25*size/norm(body.edge(cf.edge).curve->derivative(endpoint));
            if (dir*(t-inner) <= 1e-10 || dir*(t-endpoint) > 20.0*margin) continue;
            const double outer = dir*(t-endpoint)>0.0 ? t+dir*margin : endpoint;
            // Una radice sull'estremo non consuma il bordo successivo.
            // Non costruire una pezza [t,t] dopo il controllo della catena.
            if (outer == t) continue;
            const Section known = piece.blend->section(t);
            Piece extension = makePiece(piece.chainFin, onA ? piece.b : nextSupport,
                                        atStart ? outer : t, atStart ? t : outer, onA ? nextSupport : piece.a);
            seedFrom(extension, known, t);
            if (atStart) {
                piece.from = t;
                piece.startOnA = onA; piece.startOnC = seam; piece.startVertex = far;
                pieces.insert(pieces.begin(), std::move(extension));
            } else {
                piece.to = t;
                extension.startOnA = onA; extension.startOnC = seam; extension.startVertex = far;
                pieces.push_back(std::move(extension));
            }
            const int consumed = model.edgeIndex.at(boundary.index);
            model.edgeAlive[std::size_t(consumed)] = false;
            for (auto &face : model.faces) for (auto &loop : face.loops)
                loop.erase(std::remove_if(loop.begin(), loop.end(), [&](const Body::BuildFin &fin) { return fin.edge == consumed; }), loop.end());
            advancedEnds[{atStart, onA}] = {nextBoundary, far};
        }

        // Estremi delle catene aperte e angoli a mitra: tratti delle superfici oltre il vertice, punti e tagli.
        const int pieceCount = int(pieces.size());
        std::vector<Junction> junctions(static_cast<std::size_t>(chain.closed ? pieceCount : pieceCount + 1));
        // Tratto di superficie di ogni pezzo: di base il suo tratto d'edge.
        for (Piece &piece : pieces) {
            const Interval r = piece.rangeOf();
            piece.fitLo = r.lo;
            piece.fitHi = r.hi;
        }
        const auto fitPiece = [&](Piece &piece) {
            try {
                piece.fit = piece.blend->fit({piece.fitLo, piece.fitHi});
            } catch (const std::domain_error &) {
                // Alcune superfici B-spline di loft non ammettono la
                // continuazione della palla oltre il proprio tratto, anche
                // quando i due raccordi si incontrano correttamente entro il
                // vertice. Riprova sul dominio effettivo; le intersezioni
                // successive rifiuteranno comunque una mitra insufficiente.
                const Interval range = piece.rangeOf();
                piece.fitLo = std::max(piece.fitLo, range.lo);
                piece.fitHi = std::min(piece.fitHi, range.hi);
                piece.fit = piece.blend->fit({piece.fitLo, piece.fitHi});
            }
            if (piece.tangentTip && piece.fit.error > linearResolution())
                throw std::domain_error("blendEdges: fit del raccordo all'estremo tangente oltre la risoluzione");
            piece.surface = EdgeBlend::surface(piece.fit, chamfer);
        };
        // Indici dei pezzi attorno a un giunto (tra i pezzi p e p + 1).
        const auto next = [&](int p) { return (p + 1) % pieceCount; };

        // Giunti tra pezzi (mitre dopo aver esteso i tratti).
        // Giunti a mitra: gli angoli vivi di A (Mitre) e i passaggi da una faccia B
        // all'altra dove le due non sono tangenti (Split con le due palle diverse
        // nell'attraversamento di c: un loft da un cerchio a un quadrato, le cui
        // pezze sono tangenti solo sul cerchio). I due raccordi si tagliano lungo
        // la loro intersezione.
        struct MitreData {
            int before = -1, after = -1;
            bool commonB = false;
            EdgeId c;
            VertexId vertex;              // dove c si accorcia
            double tA0 = 0.0, tA1 = 0.0;  // parametri del punto comune in A sui due pezzi
            double q0 = 0.0, q1 = 0.0;    // parametri dove i contatti su B attraversano c
            Vec3 onC0, onC1;              // punti esatti su c (il fit puo' avere un piccolo scarto)
            bool haveOnC0 = false, haveOnC1 = false;
        };
        std::vector<MitreData> mitres;
        for (int p = 0; p < (chain.closed ? pieceCount : pieceCount - 1); ++p) {
            Piece &a = pieces[std::size_t(p)], &b = pieces[std::size_t(next(p))];
            MitreData m;
            m.before = p;
            m.after = next(p);
            if (a.chainFin != b.chainFin && chain.joints[std::size_t(a.chainFin)] == Joint::Cross) {
                continue;
            } else if (a.chainFin != b.chainFin &&
                       (chain.joints[std::size_t(a.chainFin)] == Joint::Mitre || chain.joints[std::size_t(a.chainFin)] == Joint::MitreA)) {
                m.commonB = chain.joints[std::size_t(a.chainFin)] == Joint::MitreA;
                m.c = chain.third[std::size_t(a.chainFin)];
                m.vertex = body.finEnd(chain.fins[std::size_t(a.chainFin)].fin);
            } else if (a.a != b.a || a.b != b.b) {
                // Passaggio Split: e' una mitra solo se le sezioni dei due pezzi non coincidono.
                if (b.startOnC.valid()) {
                    m.c = b.startOnC;
                    m.vertex = b.startVertex;
                } else {
                    m.c = chain.third[std::size_t(a.chainFin)];
                    m.vertex = body.finEnd(chain.fins[std::size_t(a.chainFin)].fin);
                }
                const Section &sa = a.blend->section(a.to), &sb = b.blend->section(b.from);
                // Facce B tangenti entro 1e-7 rad (pezze B-spline di un offset
                // cucito) danno due palle diverse per meno di un micron: e' la
                // stessa sezione, con lo scarto registrato sui punti del giunto.
                // Una mitra tra raccordi quasi coincidenti sarebbe degenere.
                const double passage = std::max(1e-9 * scale, kSplitPassageTolerance);
                if (distance(sa.row[0].p, sb.row[0].p) <= passage && distance(sa.row[2].p, sb.row[2].p) <= passage) continue;
                // Come per MitreA, il contatto comune può stare sul
                // secondo supporto. La mitra va risolta sull'altra fila.
                if (a.a != b.a && a.b != b.b)
                    throw std::domain_error("blendEdges: passaggio tangente senza supporto comune");
                m.commonB = a.a != b.a;
                b.startOnC = EdgeId();  // il giunto non e' piu' una sezione comune
            } else {
                continue;
            }
            // Il punto comune in A: Gauss-Newton sui contatti delle sezioni.
            const int commonRow = m.commonB ? 2 : 0, dividedRow = 2 - commonRow;
            double ta = a.to, tb = b.from;
            const auto contact = [commonRow](const Piece &piece, double t) {
                const Section section = piece.blend->section(t);
                return detail::BlendContactJet{section.row[commonRow].p, section.drow[commonRow].p};
            };
            detail::meetBlendContacts([&](double t) { return contact(a, t); }, [&](double t) { return contact(b, t); }, size, scale, ta,
                                      tb);
            if (distance(contact(a, ta).point, contact(b, tb).point) > 1e-9 * scale)
                throw std::domain_error("blendEdges: i contatti dei raccordi nell'angolo non si incontrano (raggio troppo grande)");

            m.tA0 = ta;
            m.tA1 = tb;
            const double dirA = a.to > a.from ? 1.0 : -1.0, dirB = b.to > b.from ? 1.0 : -1.0;
            m.q0 = crossing(a, dividedRow, m.c, m.commonB ? a.a : a.b, 0.5 * (a.from + a.to), dirA);
            m.q1 = crossing(b, dividedRow, m.c, m.commonB ? b.a : b.b, 0.5 * (b.from + b.to), -dirB);
            // Le superfici coprono il punto comune in A e l'attraversamento di c, con un margine,
            // inizialmente dalla parte del giunto.
            const CurvePtr<3> &ca = body.edge(chain.fins[std::size_t(a.chainFin)].edge).curve, &cb = body.edge(chain.fins[std::size_t(b.chainFin)].edge).curve;
            const double marginA = 0.25 * size / norm(ca->derivative(a.to)), marginB = 0.25 * size / norm(cb->derivative(b.from));
            if (dirA > 0) a.fitHi = std::max(a.fitHi, std::max({m.q0, a.to, ta}) + marginA);
            else a.fitLo = std::min(a.fitLo, std::min({m.q0, a.to, ta}) - marginA);
            if (dirB > 0) b.fitLo = std::min(b.fitLo, std::min({m.q1, b.from, tb}) - marginB);
            else b.fitHi = std::max(b.fitHi, std::max({m.q1, b.from, tb}) + marginB);
            // Un tratto corto puo' essere superato anche dalla parte opposta
            // al giunto: tutti i parametri usati devono appartenere al fit.
            const auto cover = [](Piece &piece, double t, double margin) {
                if (t < piece.fitLo) piece.fitLo = t - margin;
                if (t > piece.fitHi) piece.fitHi = t + margin;
            };
            cover(a, ta, marginA); cover(a, m.q0, marginA);
            cover(b, tb, marginB); cover(b, m.q1, marginB);
            mitres.push_back(m);
        }
        // Estremi delle catene aperte: la faccia d'estremita' E con gli spigoli su A e su B.
        struct EndData {
            int piece = -1;
            bool atStart = true;
            VertexId vertex, vertexA, vertexB;
            EdgeId onA, onB;
            Interval windowA, windowB;
            FaceId face;
            FaceId secondFace;
            EdgeId seam;
            int consumedSide = -1; // 0/1: il contatto ha consumato onA/onB fino alla quarta faccia
            bool earlyExit = false;
            bool collapsed = false;
            bool free = false;    // i due bordi terminano sulla frontiera della lamina
            std::shared_ptr<const Plane> stopPlane; // Pezza di arresto su due cuciture complanari
            bool normal = false;  // E piana e normale allo spigolo: la sezione nel vertice
            double tA = 0.0, tB = 0.0;
            Vec3 pointA, pointB;   // intersezioni raffinate fra superficie definitiva ed edge
            bool havePointA = false, havePointB = false;
        };
        std::vector<EndData> ends;
        if (!chain.closed)
            for (bool atStart : {true, false}) {
                EndData end;
                end.atStart = atStart;
                end.piece = atStart ? 0 : pieceCount - 1;
                const ChainFin &cf = chain.fins[std::size_t(atStart ? 0 : n - 1)];
                end.vertex = atStart ? body.finStart(cf.fin) : body.finEnd(cf.fin);
                const auto at = adjacency.at(end.vertex);
                Piece &terminal = pieces[std::size_t(end.piece)];
                const double endParameter = atStart ? cf.start : cf.end;
                if (corners.count(end.vertex.index) || caps.count(end.vertex.index)) {
                    end.normal = true;
                    end.tA = end.tB = endParameter;
                    ends.push_back(end);
                    continue;
                }
                end.collapsed = terminal.solver->zeroEndpoint(endParameter) || tangentTips[atStart];
                if (!end.collapsed && at.size() != 3 && at.size() != 4)
                    throw std::domain_error("blendEdges: estremo della catena con piu' di quattro spigoli (caso non gestito)");
                const FinId finB = body.otherFin(cf.fin);
                FinId onA = atStart ? body.fin(cf.fin).previous : body.fin(cf.fin).next;
                FinId onB = atStart ? body.fin(finB).next : body.fin(finB).previous;
                end.vertexA = end.vertexB = end.vertex;
                const auto advancedA = advancedEnds.find({atStart, true});
                const auto advancedB = advancedEnds.find({atStart, false});
                if (advancedA != advancedEnds.end()) {
                    const Edge &next = body.edge(advancedA->second.boundary);
                    end.vertexA = advancedA->second.vertex;
                    const FaceId support = pieces[std::size_t(end.piece)].a;
                    onA = body.finFace(next.forward) == support ? next.forward : next.backward;
                }
                if (advancedB != advancedEnds.end()) {
                    const Edge &next = body.edge(advancedB->second.boundary);
                    end.vertexB = advancedB->second.vertex;
                    const FaceId support = pieces[std::size_t(end.piece)].b;
                    onB = body.finFace(next.forward) == support ? next.forward : next.backward;
                }
                end.onA = body.fin(onA).edge;
                end.onB = body.fin(onB).edge;
                if (end.collapsed) {
                    end.free = true; end.tA = end.tB = endParameter;
                    end.windowA = body.edge(end.onA).range;
                    end.windowB = body.edge(end.onB).range;
                    ends.push_back(end);
                    continue;
                }
                const FinId acrossA = body.otherFin(onA), acrossB = body.otherFin(onB);
                end.free = !acrossA.valid() && !acrossB.valid();
                if (acrossA.valid() != acrossB.valid())
                    throw std::domain_error("blendEdges: estremita' con un solo bordo libero non ancora supportata");
                if (!end.free) {
                    end.face = body.finFace(acrossA);
                    end.secondFace = body.finFace(acrossB);
                }
                if (end.secondFace != end.face) {
                    if (at.size() != 4 || (chamfer && (propagate || !convex)))
                        throw std::domain_error("blendEdges: pezza d'angolo terminale non gestita");
                    for (EdgeId candidate : at) {
                        if (candidate == cf.edge || candidate == end.onA || candidate == end.onB) continue;
                        const Edge &edge = body.edge(candidate);
                        const FaceId f0 = body.finFace(edge.forward), f1 = body.finFace(edge.backward);
                        if ((f0 == end.face && f1 == end.secondFace) || (f1 == end.face && f0 == end.secondFace)) end.seam = candidate;
                    }
                    if (!end.seam.valid()) throw std::domain_error("blendEdges: cucitura della pezza d'angolo non trovata");
                    if (chamfer) {
                        // Con la propagazione disattivata, la catena puo' fermarsi
                        // su un giunto del contorno. Le due cuciture definiscono il
                        // piano di arresto, se entrambi i bordi gli appartengono.
                        const Vec3 p = body.vertex(end.vertex).point;
                        const Vec3 tangentA = finTangent(body, onA, !atStart);
                        const Vec3 tangentB = finTangent(body, onB, atStart);
                        const Vec3 crossNormal = cross(tangentA, tangentB);
                        if (norm(crossNormal) <= kSmooth)
                            throw std::domain_error("blendEdges: piano di arresto dello smusso degenere");
                        const Vec3 normal = normalized(crossNormal);
                        const double tolerance = std::max(linearResolution(), scaledAccuracy(1e-9 * scale));
                        const auto planar = [&](EdgeId id) {
                            const Edge &edge = body.edge(id);
                            const auto onPlane = [&](const Vec3 &q) { return std::fabs(dot(normal, q - p)) <= tolerance; };
                            if (edge.curve->type() == CurveType::Line)
                                return onPlane(edge.curve->point(edge.range.lo)) && onPlane(edge.curve->point(edge.range.hi));
                            if (edge.curve->type() != CurveType::BSpline) return false;
                            const auto &spline = static_cast<const BSplineCurve<3> &>(*edge.curve);
                            return std::all_of(spline.poles().begin(), spline.poles().end(), onPlane);
                        };
                        if (!planar(end.onA) || !planar(end.onB))
                            throw std::domain_error("blendEdges: le cuciture dello smusso non definiscono un piano di arresto");
                        end.stopPlane = std::make_shared<Plane>(Frame3(p, normal, tangentA));
                    }
                }
                // Un raccordo convesso puo' terminare contro una parete
                // concava: il contatto prolunga l'arco del bordo terminale.
                // Cerca solo oltre il vertice interessato, senza attraversare
                // l'altro estremo o fare un giro della curva periodica.
                // Anche quando la faccia del contatto gira attorno al vertice
                // (angolo concavo della faccia: un solco che finisce contro una
                // parete, con il cilindro che continua oltre la parete) il
                // contatto esce dalla faccia d'estremita' sul prolungamento del
                // bordo rettilineo, che si allunga.
                const auto reflexCorner = [&](FinId onFace, EdgeId other) {
                    const Vec3 p = body.vertex(end.vertex).point;
                    const bool fromVertex = body.finStart(onFace) == end.vertex;
                    const Vec3 inward = cross(faceNormal(body, body.finFace(onFace), p), finTangent(body, onFace, !fromVertex));
                    const Edge &edge = body.edge(other);
                    const bool start = body.edgeStart(other) == end.vertex;
                    const Vec3 leaving = normalized(edge.curve->derivative(start ? edge.range.lo : edge.range.hi));
                    return dot(start ? leaving : -leaving, inward) < -kSmooth;
                };
                const auto endWindow = [&](EdgeId id, bool reflex) {
                    const Edge &edge = body.edge(id);
                    Interval window = edge.range;
                    const bool circle = edge.curve->type() == CurveType::Circle;
                    const bool spline = edge.curve->type() == CurveType::BSpline;
                    // Una chiusura libera rientrante può allungare la retta
                    // terminale. Nessuna estrapolazione di curve libere.
                    if (end.stopPlane || (body.isLaminar(id) && (!end.free || edge.curve->type()!=CurveType::Line))) return window;
                    if (circle || ((!convex || reflex) && (edge.curve->type() == CurveType::Line || spline))) {
                        const VertexId vertex = id == end.onB ? end.vertexB : end.vertexA;
                        const bool start = body.edgeStart(id) == vertex;
                        const double t = start ? edge.range.lo : edge.range.hi;
                        double margin = (circle ? 2.0 : spline ? 5.0 : 50.0) * size / norm(edge.curve->derivative(t));
                        if (circle) margin = std::min(margin, 0.45 * std::max(0.0, kTwoPi - edge.range.length()));
                        if (start) window.lo -= margin;
                        else window.hi += margin;
                    }
                    if (spline && (window.lo < edge.range.lo || window.hi > edge.range.hi)) {
                        if (boundaryMode)
                            window = detail::extendBoundaryWindow(body, model, id, window, boundaryCertificates);
                        else
                            detail::extendBlendBoundary(body, model, id, window, false, boundaryCertificates);
                    }
                    return window;
                };
                end.windowA = endWindow(end.onA, advancedA != advancedEnds.end() ? false : reflexCorner(cf.fin, end.onA));
                end.windowB = endWindow(end.onB, advancedB != advancedEnds.end() ? false : reflexCorner(finB, end.onB));
                const Vec3 tangent = finTangent(body, cf.fin, !atStart);
                if (end.free) {
                    end.normal = body.edge(end.onA).curve->type() == CurveType::Line
                        && body.edge(end.onB).curve->type() == CurveType::Line
                        && std::fabs(dot(finTangent(body,onA,false),tangent)) < kSmooth
                        && std::fabs(dot(finTangent(body,onB,false),tangent)) < kSmooth;
                } else {
                    const Face &E = body.face(end.face);
                    end.normal = end.face == end.secondFace && E.surface->type() == SurfaceType::Plane
                        && std::fabs(dot(static_cast<const Plane &>(*E.surface).frame().zDir(), tangent)) >= 1.0 - kSmooth;
                }
                Piece &piece = pieces[std::size_t(end.piece)];
                const double vertexParameter = atStart ? cf.start : cf.end;
                // Il piano terminale può essere ortogonale allo spigolo
                // senza contenere i contatti su un fianco torto. In tal
                // caso cercare le due uscite e rifilare la pezza estesa.
                if (end.normal && !chamfer &&
                    (piece.tangentTip || body.face(piece.a).surface->type() == SurfaceType::BSpline ||
                     body.face(piece.b).surface->type() == SurfaceType::BSpline)) {
                    const auto &at = piece.blend->section(vertexParameter);
                    const auto onBoundary = [&](EdgeId id, Interval window, Vec3 point) {
                        return projectPoint(*body.edge(id).curve, point, window).distance <= linearResolution();
                    };
                    if (!onBoundary(end.onA, end.windowA, at.row[0].p) || !onBoundary(end.onB, end.windowB, at.row[2].p))
                        end.normal = false;
                }
                if (end.normal) {
                    end.tA = end.tB = vertexParameter;
                } else {
                    // Il raccordo prosegue fino a uscire da E: dove i contatti attraversano gli spigoli di E.
                    const double dir = (cf.end > cf.start ? 1.0 : -1.0) * (atStart ? -1.0 : 1.0);
                    const bool advanced = advancedA != advancedEnds.end() || advancedB != advancedEnds.end();
                    const double inside = advanced ? (atStart ? piece.to : piece.from) : 0.5*(piece.from+piece.to);
                    // Su una cucitura tangente il contatto opposto può
                    // uscire prima del vertice, anche prima di metà pezza.
                    // Orienta il piano con la normale uscente della calotta.
                    // La prima uscita si cerca dall'ingresso della pezza,
                    // sul tratto reale, senza usare il segno a metà arco.
                    const auto exitAtCap = [&](int row, FaceId support) -> std::optional<double> {
                        if (convex || chamfer || advanced || end.free || end.face != end.secondFace ||
                            body.face(end.face).surface->type() != SurfaceType::Plane) return {};
                        const Vec3 p = body.vertex(end.vertex).point;
                        const Vec3 n = faceNormal(body, end.face, p);
                        const FaceId other = row == 0 ? piece.b : piece.a;
                        if (dot(n,faceNormal(body,other,p)) < 1. - kSmooth ||
                            body.face(support).surface->type() != SurfaceType::Plane) return {};
                        const auto gap = [&](double t) {
                            return dot(n, piece.blend->section(t).row[row].p - p);
                        };
                        const double entry = atStart ? piece.to : piece.from;
                        if (!(gap(vertexParameter) > linearResolution() && gap(entry) < 0.)) return {};
                        double lo = entry, hi = vertexParameter;
                        for (int i = 1; i <= 32; ++i) {
                            hi = i == 32 ? vertexParameter : entry + (vertexParameter-entry)*i/32.;
                            if (gap(hi) >= 0.) break;
                            lo = hi;
                        }
                        for (int i = 0; i < 64; ++i) {
                            const double mid = lo + 0.5*(hi-lo);
                            if (mid == lo || mid == hi) break;
                            if (gap(mid) < 0.) lo = mid;
                            else hi = mid;
                        }
                        end.earlyExit = true;
                        return hi;
                    };
                    const auto contact = [&](int row, EdgeId edge, FaceId support, const Interval &window) {
                        if (auto t = exitAtCap(row,support)) return *t;
                        return crossing(piece, row, edge, support, inside, dir, !convex, &window, vertexParameter, end.stopPlane.get());
                    };
                    end.tA = contact(0, end.onA, piece.a, end.windowA);
                    end.tB = contact(2, end.onB, piece.b, end.windowB);
                    // Il contatto puo' oltrepassare l'altro vertice di un
                    // bordo terminale corto. Non e' piu' una chiusura su una
                    // sola faccia: emerge la quarta faccia del vertice vicino.
                    // Segui soltanto questa adiacenza dichiarata, senza
                    // aggiungere spigoli alla selezione o proiettare su facce
                    // estranee. La pezza d'angolo sostituisce il bordo consumato.
                    const auto advanceEnd = [&](bool onA) {
                        if (!consumeEnds || end.free || end.seam.valid()) return;
                        const EdgeId boundary = onA ? end.onA : end.onB;
                        const Edge &old = body.edge(boundary);
                        const int row = onA ? 0 : 2;
                        double &parameter = onA ? end.tA : end.tB;
                        const Vec3 contact = piece.blend->section(parameter).row[row].p;
                        if (projectPoint(*old.curve, contact, onA ? end.windowA : end.windowB).distance
                            <= std::max(linearResolution(), old.tolerance)) return;
                        const VertexId vertex = onA ? end.vertexA : end.vertexB;
                        if (vertex != end.vertex) return; // non sovrapporre due tipi di avanzamento
                        const VertexId next = body.edgeStart(boundary) == vertex ? body.edgeEnd(boundary) : body.edgeStart(boundary);
                        const auto incident = adjacency.at(next);
                        if (incident.size() != 3) return;
                        for (const LoopChain &other : chains) for (const ChainFin &fin : other.fins)
                            if (std::find(incident.begin(), incident.end(), fin.edge) != incident.end()) return;
                        const FaceId support = onA ? piece.a : piece.b;
                        EdgeId replacement;
                        FaceId nextCap;
                        double nextParameter = 0.0;
                        for (EdgeId candidate : incident) {
                            if (candidate == boundary || body.isLaminar(candidate)) continue;
                            const Edge &edge = body.edge(candidate);
                            const FaceId a = body.finFace(edge.forward), b = body.finFace(edge.backward);
                            if (a != support && b != support) continue;
                            const FaceId cap = a == support ? b : a;
                            if (cap == piece.a || cap == piece.b || cap == end.face) continue;
                            // La terza frontiera del vertice deve collegare i
                            // due coperchi: nessuna scelta per sola vicinanza.
                            bool capsMeet = false;
                            for (EdgeId join : incident) if (join != boundary && join != candidate && !body.isLaminar(join)) {
                                const Edge &edge = body.edge(join);
                                const FaceId a = body.finFace(edge.forward), b = body.finFace(edge.backward);
                                capsMeet = (a == end.face && b == cap) || (b == end.face && a == cap);
                            }
                            if (!capsMeet) continue;
                            double t;
                            try {
                                t = crossing(piece, row, candidate, support, inside, dir, false, &edge.range, vertexParameter);
                                const Vec3 p = piece.blend->section(t).row[row].p;
                                if (projectPoint(*edge.curve, p, edge.range).distance > std::max(linearResolution(), edge.tolerance)) continue;
                            } catch (const std::domain_error &) { continue; }
                            if (replacement.valid()) throw std::domain_error("blendEdges: avanzamento terminale ambiguo");
                            replacement = candidate; nextCap = cap; nextParameter = t;
                        }
                        if (!replacement.valid()) return;
                        end.seam = boundary;
                        end.consumedSide = onA ? 0 : 1;
                        parameter = nextParameter;
                        if (onA) {
                            end.onA = replacement; end.vertexA = next;
                            end.windowA = body.edge(replacement).range;
                            end.face = nextCap;
                        } else {
                            end.onB = replacement; end.vertexB = next;
                            end.windowB = body.edge(replacement).range;
                            end.secondFace = nextCap;
                        }
                    };
                    advanceEnd(false);
                    advanceEnd(true);
                    const double speed = norm(body.edge(cf.edge).curve->derivative(vertexParameter)), margin = 0.25 * size / speed;
                    if (dir > 0) piece.fitHi = std::max(piece.fitHi, std::max({end.tA, end.tB, vertexParameter}) + margin);
                    else piece.fitLo = std::min(piece.fitLo, std::min({end.tA, end.tB, vertexParameter}) - margin);
                }
                ends.push_back(end);
            }
        // L'approssimazione B-spline di ogni superficie di raccordo campiona
        // molte sezioni numeriche ed e' indipendente dagli altri pezzi.
        std::vector<std::exception_ptr> fitErrors(pieces.size());
        parallelFor(pieces.size(), threadCount(0), [&](std::size_t p) {
            try {
                fitPiece(pieces[p]);
            } catch (...) {
                fitErrors[p] = std::current_exception();
            }
        });
        for (const std::exception_ptr &error : fitErrors)
            if (error) std::rethrow_exception(error);
        // Raffina i punti in cui i contatti sui fianchi raggiungono lo
        // spigolo comune. La ricerca preliminare lavora sulle sezioni non
        // ancora interpolate e sui loft può arrestarsi al vertice; ora sono
        // disponibili le superfici definitive del raccordo.
        for (MitreData &mitre : mitres) {
            Piece &a = pieces[std::size_t(mitre.before)], &b = pieces[std::size_t(mitre.after)];
            const Edge &c = body.edge(mitre.c);
            const double atVertex = body.edgeStart(mitre.c) == mitre.vertex ? c.range.lo : c.range.hi;
            const auto refine = [&](Piece &piece, double &parameter, Vec3 &boundaryPoint, bool &haveBoundaryPoint) {
                double bestT = parameter, bestScore = std::numeric_limits<double>::infinity();
                double bestOnC = atVertex;
                bool found = false;
                // Il vecchio vertice e' sempre una stima allettante per
                // Newton, ma nei fianchi suddivisi di un loft puo' essere
                // l'intersezione banale sbagliata. Parti anche dall'interno
                // dell'isocurva di contatto e preferisci il punto su c la
                // cui distanza dal vertice e' dell'ordine del raggio.
                for (int i = 0; i <= 12; ++i)
                    for (double seedC : {atVertex, 0.5 * (c.range.lo + c.range.hi)}) {
                        double t = piece.fitLo + (piece.fitHi - piece.fitLo) * double(i) / 12.0;
                        double onC = seedC;
                        if (!surfaceCurveMeet(*piece.surface, mitre.commonB ? 0.0 : 1.0, *c.curve, c.range, t, onC, scale))
                            continue;
                        const double margin = 1e-8 * (1.0 + piece.fitHi - piece.fitLo);
                        if (t < piece.fitLo - margin || t > piece.fitHi + margin) continue;
                        const double travel = distance(c.curve->point(onC), body.vertex(mitre.vertex).point);
                        const double score = std::fabs(travel - size);
                        if (!found || score < bestScore) {
                            found = true;
                            bestScore = score;
                            bestT = t;
                            bestOnC = onC;
                        }
                    }
                if (found && distance(c.curve->point(bestOnC), body.vertex(mitre.vertex).point) > 0.05 * size) {
                    parameter = bestT;
                    boundaryPoint = c.curve->point(bestOnC);
                    haveBoundaryPoint = true;
                    return;
                }
                if (chamfer) return;

                // Se il fit conserva l'intersezione banale nel vecchio
                // vertice, ricava il contatto sulla cucitura imponendo alla
                // sfera, appoggiata al fianco, anche la distanza firmata dalla
                // faccia A. E' la costruzione geometrica del punto in cui il
                // supporto passa da una pezza laterale alla successiva.
                const Interval pr = piece.rangeOf();
                const Section &known = piece.blend->section(0.5 * (pr.lo + pr.hi));
                const FaceId faceA = chain.fins[std::size_t(piece.chainFin)].a;
                const double signA = dot(known.center - known.row[0].p, faceNormal(body, faceA, known.row[0].p)) >= 0.0 ? 1.0 : -1.0;
                const double signB = dot(known.center - known.row[2].p, faceNormal(body, piece.b, known.row[2].p)) >= 0.0 ? 1.0 : -1.0;
                const auto residual = [&](double s) {
                    const Vec3 q = c.curve->point(s);
                    const Vec3 center = q + signB * size * faceNormal(body, piece.b, q);
                    const SurfaceProjection onA = projectPoint(*body.face(faceA).surface, center);
                    const Vec3 pa = body.face(faceA).surface->point(onA.u, onA.v);
                    return dot(center - pa, faceNormal(body, faceA, pa)) - signA * size;
                };
                const double other = atVertex == c.range.lo ? c.range.hi : c.range.lo;
                double s0 = atVertex, f0 = residual(s0);
                bool bracketed = false;
                double s1 = s0, f1 = f0;
                for (int i = 1; i <= 128; ++i) {
                    s1 = atVertex + (other - atVertex) * double(i) / 128.0;
                    f1 = residual(s1);
                    if ((f0 <= 0.0 && f1 >= 0.0) || (f0 >= 0.0 && f1 <= 0.0)) {
                        bracketed = true;
                        break;
                    }
                    s0 = s1;
                    f0 = f1;
                }
                if (!bracketed) return;
                for (int iteration = 0; iteration < 80; ++iteration) {
                    const double sm = 0.5 * (s0 + s1), fm = residual(sm);
                    if ((f0 <= 0.0 && fm >= 0.0) || (f0 >= 0.0 && fm <= 0.0)) s1 = sm, f1 = fm;
                    else s0 = sm, f0 = fm;
                }
                const double onC = 0.5 * (s0 + s1);
                const Vec3 q = c.curve->point(onC);
                if (distance(q, body.vertex(mitre.vertex).point) <= 1e-6 * size) return;
                const CurvePtr<3> contact = std::make_shared<BSplineCurve<3>>(piece.surface->vIsoCurve(mitre.commonB ? 0.0 : 1.0));
                parameter = projectPoint(*contact, q, {piece.fitLo, piece.fitHi}).parameter;
                boundaryPoint = q;
                haveBoundaryPoint = true;
            };
            refine(a, mitre.q0, mitre.onC0, mitre.haveOnC0);
            refine(b, mitre.q1, mitre.onC1, mitre.haveOnC1);
        }
        // Anche agli estremi il primo attraversamento e' calcolato sulle
        // sezioni esatte. Nei loft guidati una pezza laterale puo' essere
        // molto compressa vicino al coperchio e la continuazione numerica
        // della sezione puo' fermarsi proprio sul vecchio vertice. Dopo il
        // fit intersechiamo quindi le due isocurve di contatto con gli edge
        // reali della faccia d'estremita': evita di scambiare quel limite
        // numerico per un raggio che non entra nella faccia.
        for (EndData &end : ends) {
            if (end.normal || end.collapsed) continue;
            Piece &piece = pieces[std::size_t(end.piece)];
            const auto refine = [&](double v, EdgeId boundary, const Interval &window, double &parameter,
                                    Vec3 &point, bool &havePoint) {
                if (end.earlyExit && end.consumedSide < 0) {
                    // Newton parte dai due contatti della palla. Non
                    // riordinare le radici di tutta la superficie estesa.
                    const Edge &edge = body.edge(boundary);
                    const Vec3 seed = piece.blend->section(parameter).row[v == 0. ? 0 : 2].p;
                    double onEdge = projectPoint(*edge.curve, seed, window).parameter;
                    double onBlend = parameter;
                    if (surfaceCurveMeet(*piece.surface, v, *edge.curve, window, onBlend, onEdge, scale)) {
                        parameter = onBlend;
                        point = edge.curve->point(onEdge);
                        havePoint = true;
                    }
                    return;
                }
                double bestT = parameter, bestScore = std::numeric_limits<double>::infinity();
                Vec3 bestPoint;
                bool found = false;
                // Il contatto puo' consumare uno o piu' tratti di un bordo
                // liscio. La cucitura topologica resta la sorgente del cammino:
                // non si cercano bordi vicini estranei alle due facce.
                for (EdgeId candidate : end.stopPlane ? std::vector<EdgeId>{boundary} : seamChain(adjacency, boundary)) {
                    const Edge &edge = body.edge(candidate);
                    const Interval localWindow = candidate == boundary ? window : edge.range;
                    const VertexId vertex = boundary == end.onB ? end.vertexB : end.vertexA;
                    const double atVertex = body.edgeStart(candidate) == vertex ? edge.range.lo : edge.range.hi;
                    for (int i = 0; i <= 16; ++i) {
                        const double seedT = piece.fitLo + (piece.fitHi-piece.fitLo)*double(i)/16.0;
                        for (double seedS : {atVertex, 0.5*(localWindow.lo+localWindow.hi), localWindow.lo, localWindow.hi}) {
                            double onBlend = seedT, onEdge = seedS;
                            if (!surfaceCurveMeet(*piece.surface, v, *edge.curve, localWindow, onBlend, onEdge, scale)) continue;
                            const double margin = 1e-8*(1.0+piece.fitHi-piece.fitLo);
                            if (onBlend < piece.fitLo-margin || onBlend > piece.fitHi+margin) continue;
                            const double score = std::fabs(onBlend-parameter);
                            if (!found || score < bestScore) {
                                found = true; bestScore = score; bestT = onBlend; bestPoint = edge.curve->point(onEdge);
                            }
                        }
                    }
                }
                if (!found) return;
                parameter = bestT; point = bestPoint; havePoint = true;
            };
            refine(0.0, end.onA, end.windowA, end.tA, end.pointA, end.havePointA);
            refine(1.0, end.onB, end.windowB, end.tB, end.pointB, end.havePointB);
        }
        {
            // Le catene si incontrano solo sulle calotte pianificate o a raggio nullo.
            std::set<int> own;
            for (const ChainFin &cf : chain.fins) own.insert({body.finStart(cf.fin).index, body.finEnd(cf.fin).index});
            for (const auto &end : ends) if (corners.count(end.vertex.index) || caps.count(end.vertex.index)) own.erase(end.vertex.index);
            for (const auto &end : ends) if (end.collapsed) {
                if (usedVertices.count(end.vertex.index))
                    throw std::domain_error("blendEdges: raccordi con e senza sezione collassata nello stesso vertice");
                own.erase(end.vertex.index);
                usedCollapsedVertices.insert(end.vertex.index);
            }
            for (int v : own)
                if (usedCollapsedVertices.count(v) || !usedVertices.insert(v).second)
                    throw std::domain_error("blendEdges: catene di raccordi che si toccano senza una giunzione compatibile");
        }

        // Estremi dei contatti di ogni pezzo: [lo, hi] nel parametro dell'edge.
        std::vector<double> aLo(pieces.size()), aHi(pieces.size()), bLo(pieces.size()), bHi(pieces.size());
        for (std::size_t p = 0; p < pieces.size(); ++p) {
            const Interval r = pieces[p].rangeOf();
            aLo[p] = bLo[p] = r.lo;
            aHi[p] = bHi[p] = r.hi;
        }
        // Estremo "iniziale" o "finale" del pezzo nel verso della catena.
        const auto setEnd = [&](std::vector<double> &lo, std::vector<double> &hi, int p, bool atChainEnd, double t) {
            const Piece &piece = pieces[std::size_t(p)];
            const bool increasing = piece.to > piece.from;
            // I due estremi si calcolano indipendentemente: entrambi possono
            // avanzare oltre il vecchio tratto di un bordo corto. Confrontarli
            // qui con l'altro estremo, ancora provvisorio, sposta il taglio.
            // Un intervallo consumato si riconosce solo dopo tutti i giunti.
            t = std::clamp(t, piece.fitLo, piece.fitHi);
            if (atChainEnd == increasing) hi[std::size_t(p)] = t;
            else lo[std::size_t(p)] = t;
        };

        // Giunti di sezione (Smooth, Split, e i passaggi Split sulla stessa fin): punti e arco.
        const auto sectionJunction = [&](Junction &junction, const Piece &piece, double t, bool onC, EdgeId c, VertexId vertex, bool onA = false) {
            const bool left = t == piece.rangeOf().hi && t == body.edge(chain.fins[std::size_t(piece.chainFin)].edge).range.hi;
            const Section &s = piece.blend->section(t, left);
            Vec3 pa = s.row[0].p, pb = s.row[2].p;
            if (onC && onA) pa = model.projectOnEdgeChain(model.edgeIndex.at(c.index), model.vertexIndex.at(vertex.index), pa);
            junction.pointA = model.addPoint(pa);
            if (onC && !onA) pb = model.projectOnEdgeChain(model.edgeIndex.at(c.index), model.vertexIndex.at(vertex.index), pb);
            junction.pointB = model.addPoint(pb);
            const double gapA = distance(pa, s.row[0].p), gapB = distance(pb, s.row[2].p);
            if (gapA > 1e-9 * scale) model.pointTolerance[std::size_t(junction.pointA)] = 2.0 * gapA;
            if (onC && gapB > 1e-9 * scale) model.pointTolerance[std::size_t(junction.pointB)] = 2.0 * distance(pb, s.row[2].p);
            junction.connector = model.addEdge(junction.pointA, junction.pointB, std::make_shared<BSplineCurve<3>>(piece.surface->uIsoCurve(t)), {0.0, 1.0},
                                               onC ? 2.0 * std::max(gapA, gapB) : 0.0);
        };

        // Giunti tra i pezzi p e p + 1.
        for (int p = 0; p < (chain.closed ? pieceCount : pieceCount - 1); ++p) {
            Junction &junction = junctions[std::size_t(chain.closed ? next(p) : p + 1)];
            Piece &a = pieces[std::size_t(p)], &b = pieces[std::size_t(next(p))];
            const MitreData *mitre = nullptr;
            for (const MitreData &m : mitres)
                if (m.before == p) mitre = &m;
            if (!mitre) {
                // Sezione comune: passaggio Split (il contatto su B attraversa c) o vertice.
                EdgeId c;
                VertexId v;
                bool onA = false;
                if (b.startOnC.valid()) {
                    onA = b.startOnA;
                    c = b.startOnC;
                    v = b.startVertex;
                } else if (a.chainFin != b.chainFin && (chain.joints[std::size_t(a.chainFin)] == Joint::Split || chain.joints[std::size_t(a.chainFin)] == Joint::SplitA)
                           && (a.a != b.a || a.b != b.b)) {
                    onA = chain.joints[std::size_t(a.chainFin)] == Joint::SplitA;
                    // Il contatto attraversa c proprio nel vertice.
                    c = chain.third[std::size_t(a.chainFin)];
                    v = body.finEnd(chain.fins[std::size_t(a.chainFin)].fin);
                }
                if (a.chainFin != b.chainFin && chain.joints[std::size_t(a.chainFin)] == Joint::Cross) {
                    // Stessa sezione sulle due coppie di facce: gli spigoli tra A e A' e tra B e B' vi si accorciano.
                    sectionJunction(junction, a, a.to, false, EdgeId(), VertexId());
                    const Section &sa = a.blend->section(a.to), &sb = b.blend->section(b.from);
                    junction.toleranceA = distance(sa.row[0].p, sb.row[0].p);
                    junction.toleranceB = distance(sa.row[2].p, sb.row[2].p);
                    approximateCross = approximateCross || junction.toleranceA > 1e-9 * scale
                        || junction.toleranceB > 1e-9 * scale;
                    const double crossTolerance = 0.01 * size;
                    if (junction.toleranceA > crossTolerance || junction.toleranceB > crossTolerance)
                        throw std::domain_error("blendEdges: le facce non sono tangenti dove lo spigolo prosegue (non gestito)");
                    model.pointTolerance[std::size_t(junction.pointA)] = std::max(
                        model.pointTolerance[std::size_t(junction.pointA)], 1.01 * junction.toleranceA);
                    model.pointTolerance[std::size_t(junction.pointB)] = std::max(
                        model.pointTolerance[std::size_t(junction.pointB)], 1.01 * junction.toleranceB);
                    const VertexId v = body.finEnd(chain.fins[std::size_t(a.chainFin)].fin);
                    const int vertex = model.vertexIndex.at(v.index);
                    try { model.moveEnd(model.edgeIndex.at(chain.third[std::size_t(a.chainFin)].index), vertex, junction.pointA); }
                    catch (const std::domain_error &failure) {
                        throw std::domain_error(std::string(failure.what()) + " (giunto Cross A, bordo "
                                                + std::to_string(chain.third[std::size_t(a.chainFin)].index) + ")");
                    }
                    try { model.moveEnd(model.edgeIndex.at(chain.fourth[std::size_t(a.chainFin)].index), vertex, junction.pointB); }
                    catch (const std::domain_error &failure) {
                        throw std::domain_error(std::string(failure.what()) + " (giunto Cross B, bordo "
                                                + std::to_string(chain.fourth[std::size_t(a.chainFin)].index) + ")");
                    }
                    continue;
                }
                sectionJunction(junction, a, a.to, c.valid(), c, v, onA);
                if (a.a != b.a || a.b != b.b) {
                    // Passaggio Split con le due sezioni uguali entro kSplitPassageTolerance.
                    const Section &sa = a.blend->section(a.to), &sb = b.blend->section(b.from);
                    const double gapA = distance(sa.row[0].p, sb.row[0].p), gapB = distance(sa.row[2].p, sb.row[2].p);
                    if (gapA > 1e-9 * scale)
                        model.pointTolerance[std::size_t(junction.pointA)] = std::max(model.pointTolerance[std::size_t(junction.pointA)], 2.0 * gapA);
                    if (gapB > 1e-9 * scale)
                        model.pointTolerance[std::size_t(junction.pointB)] = std::max(model.pointTolerance[std::size_t(junction.pointB)], 2.0 * gapB);
                }
                if (c.valid()) model.moveEndAlongChain(model.edgeIndex.at(c.index), model.vertexIndex.at(v.index), onA ? junction.pointA : junction.pointB);
                continue;
            }
            // Angolo a mitra.
            junction.commonB = mitre->commonB;
            const int commonRow = mitre->commonB ? 2 : 0;
            auto &commonLo = mitre->commonB ? bLo : aLo, &commonHi = mitre->commonB ? bHi : aHi;
            auto &dividedLo = mitre->commonB ? aLo : bLo, &dividedHi = mitre->commonB ? aHi : bHi;
            int &commonPoint = mitre->commonB ? junction.pointB : junction.pointA;
            int &dividedPoint = mitre->commonB ? junction.pointA : junction.pointB;
            const auto surfA = detail::orientBlendMitre(a.surface, mitre->commonB);
            const auto surfB = detail::orientBlendMitre(b.surface, mitre->commonB);
            const Vec3 pA = 0.5 * (a.blend->section(mitre->tA0).row[commonRow].p + b.blend->section(mitre->tA1).row[commonRow].p);
            commonPoint = model.addPoint(pA);
            setEnd(commonLo, commonHi, p, true, mitre->tA0);
            setEnd(commonLo, commonHi, next(p), false, mitre->tA1);
            // Punti tripli: il contatto su B di un raccordo sull'altro raccordo.
            double t0 = mitre->q0, s0 = mitre->q1, w0 = 1.0;
            const bool ok0 = surfaceBoundaryMeet(*surfA, *surfB, mitre->tA0, mitre->tA1, mitre->q0, mitre->q1, t0, s0, w0, scale);
            double t1 = mitre->q1, s1 = mitre->q0, w1 = 1.0;
            const bool ok1 = surfaceBoundaryMeet(*surfB, *surfA, mitre->tA1, mitre->tA0, mitre->q1, mitre->q0, t1, s1, w1, scale);
            if (!ok0 && !ok1) throw std::domain_error("blendEdges: i raccordi nell'angolo non si incontrano sui fianchi (raggio troppo grande?)");
            const bool symmetric = ok0 && ok1 && w0 >= 1.0 - 1e-7 && w1 >= 1.0 - 1e-7;
            // Il raccordo profondo e' quello il cui contatto su B arriva fino a c.
            junction.deep = symmetric ? -1 : (ok0 && (!ok1 || w0 < w1) ? 1 : 0);
            Vec3 X;
            if (junction.deep == 1)
                X = surfA->point(t0, 1.0); // sul contatto del primo (basso), il secondo va a c
            else if (junction.deep == 0)
                X = surfB->point(t1, 1.0);
            else
                X = 0.5 * (surfA->point(mitre->q0, 1.0) + surfB->point(mitre->q1, 1.0));
            dividedPoint = model.addPoint(X);
            // Contatti su B: il basso finisce in X, il profondo sull'attraversamento di c.
            const Vec3 onC0 = mitre->haveOnC0 ? mitre->onC0 : surfA->point(mitre->q0, 1.0);
            const Vec3 onC1 = mitre->haveOnC1 ? mitre->onC1 : surfB->point(mitre->q1, 1.0);
            const auto deepPoint = [&](const Vec3 &onC) {
                const double gap = distance(X, onC);
                if (gap <= std::max(1e-8 * scale, 0.01 * size)) {
                    if (gap > 1e-9 * scale)
                        model.pointTolerance[std::size_t(dividedPoint)] =
                            std::max(model.pointTolerance[std::size_t(dividedPoint)], 2.0 * gap);
                    return dividedPoint;
                }
                return model.addPoint(onC);
            };
            if (junction.deep == 1) {
                setEnd(dividedLo, dividedHi, p, true, t0);
                setEnd(dividedLo, dividedHi, next(p), false, mitre->q1);
                junction.deepPoint = deepPoint(onC1);
            } else if (junction.deep == 0) {
                setEnd(dividedLo, dividedHi, p, true, mitre->q0);
                setEnd(dividedLo, dividedHi, next(p), false, t1);
                junction.deepPoint = deepPoint(onC0);
            } else {
                setEnd(dividedLo, dividedHi, p, true, mitre->q0);
                setEnd(dividedLo, dividedHi, next(p), false, mitre->q1);
                junction.deepPoint = dividedPoint;
                const double gap = distance(onC0, onC1);
                if (gap > 1e-7 * scale)
                    model.pointTolerance[std::size_t(dividedPoint)] = gap;
            }
            // Gamma: i due raccordi tra il punto in A e X, tracciata direttamente (i raccordi vi si
            // incontrano anche sotto angoli piccoli, dove il tracciamento generale non basta).
            double Xp[4];
            if (junction.deep == 1) Xp[0] = t0, Xp[1] = 1.0, Xp[2] = s0, Xp[3] = w0;
            else if (junction.deep == 0) Xp[0] = s1, Xp[1] = w1, Xp[2] = t1, Xp[3] = 1.0;
            else Xp[0] = mitre->q0, Xp[1] = 1.0, Xp[2] = mitre->q1, Xp[3] = 1.0;
            Cut gamma;
            if (junction.deep == -1) {
                // Simmetrico: X su c; il punto comune esatto dei due contatti su B.
                Xp[0] = t0, Xp[1] = 1.0, Xp[2] = s0, Xp[3] = w0;
            }
            const double mitreTolerance = std::max({kFitTolerance(), a.fit.error, b.fit.error});
            const double admissibleMitreGap = std::max(linearResolution(), 0.01 * size);
            // Un primo nodo troppo vicino alla tangenza può convergere
            // sul ramo sbagliato. Ritracciare da un nodo meno singolare
            // solo se la mitra sarebbe respinta, con gli stessi limiti.
            for (bool retreat : {false,true}) {
                gamma = traceBlendMitre(*surfA, *surfB, mitre->tA0, mitre->tA1, Xp, scale, mitreTolerance, retreat);
                const Vec3 end = gamma.curve->point(gamma.range.hi), begin = gamma.curve->point(gamma.range.lo);
                gamma.gap = std::max({gamma.gap, distance(end, X), distance(begin, pA)});
                if (!std::isfinite(gamma.gap) || gamma.gap <= admissibleMitreGap || gamma.certificateBudget > 0.) break;
            }
            // Lo scarto gia' misurato dalla continuazione non deve diventare
            // una tolleranza arbitraria dell'edge. Una cubica instabile vicino
            // alla tangenza puo' passare checkBody con quella tolleranza e
            // produrre SP-curve fuori dalla pezza e triangoli attraverso il
            // modello. Applica anche qui il limite relativo al raggio usato
            // per gli altri contatti approssimati, prima di costruire il B-rep.
            if (!std::isfinite(gamma.gap) || gamma.gap > admissibleMitreGap)
                throw std::domain_error("blendEdges: raccordo non valido nell'angolo: scarto "
                    + std::to_string(gamma.gap) + " mm oltre il limite "
                    + std::to_string(admissibleMitreGap) + " mm; scegliere un raggio diverso");
            if (gamma.certificateBudget > 0.0) {
                const double budget = gamma.certificateBudget;
                if (!std::isfinite(gamma.gap) || gamma.gap > budget)
                    throw std::domain_error("blendEdges: estremi della mitra certificata oltre il budget fissato");
                // Undo the explicit carrier orientation in ORIGINAL UV data;
                // the final faces use a.surface/b.surface, not surfA/surfB.
                const auto uvA = detail::originalBlendMitreUV(gamma.pcurveS, mitre->commonB, a.surface->vDomain());
                const auto uvB = detail::originalBlendMitreUV(gamma.pcurveT, mitre->commonB, b.surface->vDomain());
                detail::requireBlendMitreCertificate(gamma.curve, a.surface, uvA, gamma.range, budget);
                detail::requireBlendMitreCertificate(gamma.curve, b.surface, uvB, gamma.range, budget);
                for (int point : {commonPoint, dividedPoint}) {
                    double &tolerance = model.pointTolerance[std::size_t(point)];
                    if (!std::isfinite(tolerance) || tolerance > budget)
                        throw std::domain_error("blendEdges: vertice della mitra oltre il budget fissato");
                    tolerance = budget;
                }
                junction.gamma = model.addEdge(commonPoint, dividedPoint, gamma.curve, gamma.range, budget);
                mitreCertificates.push_back({junction.gamma, gamma.curve, a.surface, uvA, gamma.range, budget});
                mitreCertificates.push_back({junction.gamma, gamma.curve, b.surface, uvB, gamma.range, budget});
                certifiedMitreCurves.insert(gamma.curve.get());
            } else {
                // The Newton continuation retains its legacy sampled budget;
                // it is outside the continuous affine ISO certificate.
                junction.gamma = model.addEdge(commonPoint, dividedPoint, gamma.curve, gamma.range, gamma.gap > 1e-7 ? 2.0 * gamma.gap : 0.0);
                if (gamma.gap > 1e-7)
                    model.pointTolerance[std::size_t(commonPoint)] = std::max(model.pointTolerance[std::size_t(commonPoint)], 2.0 * gamma.gap);
            }
            if (junction.deep >= 0 && junction.deepPoint != dividedPoint) {
                // Delta: il raccordo profondo con il fianco del basso, da X a c.
                const Piece &deepPiece = junction.deep == 1 ? b : a;
                const auto &deepSurface = junction.deep == 1 ? surfB : surfA;
                const FaceId other = junction.deep == 1 ? (mitre->commonB ? a.a : a.b) : (mitre->commonB ? b.a : b.b);
                const Vec3 to = model.points[std::size_t(junction.deepPoint)];
                Cut delta;
                try {
                    const Interval along{junction.deep == 1 ? w0 : w1, 1.};
                    delta = traceBetween(*deepSurface, *body.face(other).surface, X, to, scale, deepPiece.fit.error, &along);
                } catch (const std::domain_error &) {
                    try {
                        delta = traceBetween(*deepSurface, *body.face(other).surface, X, to, scale, deepPiece.fit.error);
                    } catch (const std::domain_error &) {
                        try {
                            delta = traceAlongSurfaceU(*deepSurface, *body.face(other).surface, X, to, scale, deepPiece.fit.error);
                            // U continuation can turn in V; it must still stay
                            // in the blend carrier, with the same UV guard as kappa.
                            if (delta.sV.lo < -1e-6 || delta.sV.hi > 1.0 + 1e-6)
                                throw std::domain_error("blendEdges: delta della mitra fuori dal dominio del raccordo");
                        } catch (const std::domain_error &failure) {
                            throw std::domain_error(std::string("blendEdges: delta della mitra: ") + failure.what());
                        }
                    }
                }
                junction.delta = delta.forward ? model.addEdge(dividedPoint, junction.deepPoint, delta.curve, delta.range,
                                                               delta.gap > 1e-7 ? 2.0 * delta.gap : 0.0)
                                               : model.addEdge(junction.deepPoint, dividedPoint, delta.curve, delta.range,
                                                               delta.gap > 1e-7 ? 2.0 * delta.gap : 0.0);
            }
            // c si accorcia fino al punto dove arriva il contatto profondo.
            try { model.moveEnd(model.edgeIndex.at(mitre->c.index), model.vertexIndex.at(mitre->vertex.index), junction.deepPoint); }
            catch (const std::domain_error &failure) {
                throw std::domain_error(std::string(failure.what()) + " (mitra, bordo " + std::to_string(mitre->c.index) + ")");
            }
        }
        std::vector<bool> skipA(pieces.size(), false), skipB(pieces.size(), false);
        std::vector<int> aStartOverride(pieces.size(), -1), aEndOverride(pieces.size(), -1);
        std::vector<int> bStartOverride(pieces.size(), -1), bEndOverride(pieces.size(), -1);
        std::vector<std::vector<int>> extraCaps(pieces.size());
        // Estremi delle catene aperte.
        for (const EndData &end : ends) {
            Junction &junction = junctions[std::size_t(end.atStart ? 0 : pieceCount)];
            Piece &piece = pieces[std::size_t(end.piece)];
            if (auto it = caps.find(end.vertex.index); it!=caps.end()) {
                auto &cap = it->second;
                sectionJunction(junction,piece,end.tA,false,EdgeId(),VertexId());
                const auto &cf = chain.fins.at(piece.chainFin);
                Vec3 direction = body.edge(cf.edge).curve->point(end.tA)-cap.origin;
                if(cap.curved) {
                    const auto &sec=piece.blend->section(end.tA);
                    cap.centers[junction.connector]=sec.center;
                    auto &a=cap.supports[junction.pointA],&b=cap.supports[junction.pointB];
                    a=facePoint(*body.face(piece.a).surface,true,sec.x[0],sec.x[1]);
                    b=facePoint(*body.face(piece.b).surface,true,sec.x[2],sec.x[3]);
                    const auto axis=normalized(cross(a.n,b.n));
                    direction=(dot(axis,direction)>0.?1.:-1.)*cap.reach*axis;
                }
                cap.contacts[piece.a.index].push_back(junction.pointA);
                cap.contacts[piece.b.index].push_back(junction.pointB);
                cap.radial[junction.pointA] = cap.radial[junction.pointB] = direction;
                cap.arcs.push_back(junction.connector);
                continue;
            }
            if (auto it = corners.find(end.vertex.index); it != corners.end()) {
                auto &ball = it->second;
                const auto &s = piece.blend->section(end.tA);
                if (ball.convex != convex || distance(s.center, ball.center) > linearResolution()
                    || !ball.contacts.count(piece.a.index) || !ball.contacts.count(piece.b.index))
                    throw std::domain_error("blendEdges: sezione incompatibile con la sfera di giunzione");
                junction.pointA = ball.contacts.at(piece.a.index);
                junction.pointB = ball.contacts.at(piece.b.index);
                auto arc = std::make_shared<BSplineCurve<3>>(piece.surface->uIsoCurve(end.tA));
                if (distance(arc->point(0.), model.points[std::size_t(junction.pointA)]) > linearResolution()
                    || distance(arc->point(1.), model.points[std::size_t(junction.pointB)]) > linearResolution())
                    throw std::domain_error("blendEdges: estremi incompatibili con i contatti della giunzione");
                junction.connector = model.addEdge(junction.pointA, junction.pointB, arc, {0., 1.});
                ballArcs.insert(arc.get());
                ball.arcs.push_back(junction.connector);
                continue;
            }
            if (end.collapsed) {
                junction.pointA = junction.pointB = model.vertexIndex.at(end.vertex.index);
                setEnd(aLo, aHi, end.piece, !end.atStart, end.tA);
                setEnd(bLo, bHi, end.piece, !end.atStart, end.tB);
            } else if (end.normal) {
                sectionJunction(junction, piece, end.atStart ? piece.from : piece.to, false, EdgeId(), VertexId());
            } else {
                // Le intersezioni preliminari danno i punti esatti sugli edge
                // terminali. Dopo il fit, riallinea separatamente i due
                // parametri alle isocurve di contatto definitive: presso una
                // singolarita' surfaceCurveMeet puo' convergere sull'altro
                // ramo della stessa curva chiusa.
                const Section &sa = piece.blend->section(end.tA), &sb = piece.blend->section(end.tB);
                Vec3 ra = end.havePointA ? end.pointA : projectPoint(*body.edge(end.onA).curve, sa.row[0].p, end.windowA).point;
                Vec3 rb = end.havePointB ? end.pointB : projectPoint(*body.edge(end.onB).curve, sb.row[2].p, end.windowB).point;
                double tA = end.tA, tB = end.tB;
                const BSplineCurve<3> contactA = piece.surface->vIsoCurve(0.0);
                const BSplineCurve<3> contactB = piece.surface->vIsoCurve(1.0);
                if (!end.havePointA) {
                    const CurveProjection aligned = projectPoint(contactA, ra, {piece.fitLo, piece.fitHi});
                    tA = aligned.parameter;
                }
                if (!end.havePointB) {
                    const CurveProjection aligned = projectPoint(contactB, rb, {piece.fitLo, piece.fitHi});
                    tB = aligned.parameter;
                }
                // Il coperchio puo' tagliare il contatto sul supporto comune
                // nella pezza precedente: la nuova pezza e' allora triangolare.
                int trimmedContact = -1, parentIndex = -1;
                double parentParameter = 0.0, splitParameter = 0.0, cutV = 0.0;
                Vec3 onSection;
                Cut parentCut, terminalCut;
                if (!end.free && !end.seam.valid() && body.face(end.face).surface->type() == SurfaceType::Plane) {
                    const int parent = end.atStart ? end.piece+1 : end.piece-1;
                    if (parent >= 0 && parent < pieceCount && pieces[std::size_t(parent)].chainFin == piece.chainFin) {
                        Piece &previous = pieces[std::size_t(parent)];
                        const bool changedA = previous.a != piece.a, changedB = previous.b != piece.b;
                        if (changedA != changedB) {
                            const int contact = changedB ? 0 : 1;
                            const EdgeId boundary = contact == 0 ? end.onA : end.onB;
                            const Interval window = contact == 0 ? end.windowA : end.windowB;
                            const Edge &edge = body.edge(boundary);
                            double best = 1e300, t = 0.0, s = 0.0;
                            const double approximate = contact == 0 ? tA : tB;
                            for (int k = 0; k <= 16; ++k) for (double seed : {window.lo, window.hi}) {
                                double x = previous.fitLo+(previous.fitHi-previous.fitLo)*k/16.0, y = seed;
                                if (!surfaceCurveMeet(*previous.surface, double(contact), *edge.curve, window, x, y, scale)) continue;
                                const Interval range = previous.rangeOf();
                                if (x < range.lo-1e-9 || x > range.hi+1e-9 || std::fabs(x-approximate) >= best) continue;
                                best = std::fabs(x-approximate); t = x; s = y;
                            }
                            const double split = end.atStart ? piece.to : piece.from;
                            const double outward = (piece.to > piece.from ? 1.0 : -1.0)*(end.atStart ? -1.0 : 1.0);
                            if (best < 1e300 && outward*(t-split) < -1e-9) {
                                const Plane &cap = static_cast<const Plane &>(*body.face(end.face).surface);
                                const auto residual = [&](double v) {
                                    return dot(piece.surface->point(split,v)-cap.frame().origin(),cap.frame().zDir());
                                };
                                double lo = 0.0, hi = 1.0, f = residual(lo);
                                if (f * residual(hi) < 0.0) {
                                    for (int k = 0; k < 60; ++k) {
                                        const double m = 0.5 * (lo + hi), g = residual(m);
                                        if (f * g <= 0.0) hi = m;
                                        else { lo = m; f = g; }
                                    }
                                    const double v = 0.5 * (lo + hi);
                                    const Vec3 x = piece.surface->point(split, v), terminal = edge.curve->point(s);
                                    const Interval alongParent{double(contact), v}, alongEnd{v, double(1-contact)};
                                    parentCut=traceBetween(*previous.surface,*body.face(end.face).surface,terminal,x,scale,
                                                           std::max(previous.fit.error,piece.fit.error),&alongParent);
                                    terminalCut=traceBetween(*piece.surface,*body.face(end.face).surface,x,contact==0?rb:ra,scale,
                                                             piece.fit.error,&alongEnd);
                                    trimmedContact = contact;
                                    parentIndex = parent; parentParameter = t;
                                    splitParameter = split; cutV = v; onSection = x;
                                    if (contact == 0) { ra = terminal; tA = t; }
                                    else { rb = terminal; tB = t; }
                                }
                            }
                        }
                    }
                }
                // I raccordi precedenti possono lasciare, presso il vertice,
                // un micro-edge tollerante con intervallo parametrico quasi
                // nullo. Non e' accorciabile ulteriormente: la nuova pezza
                // riusa il vertice comune e assorbe lo scarto nella propria
                // tolleranza geometrica.
                const auto microEdge = [&](EdgeId id) {
                    const Edge &edge = body.edge(id);
                    return edge.range.length() <= 1e-10 * std::max(1.0, std::fabs(edge.range.lo))
                        || distance(body.vertex(body.edgeStart(id)).point, body.vertex(body.edgeEnd(id)).point) <= 1e-3 * size;
                };
                const bool snapA = end.seam.valid() && end.consumedSide < 0 && microEdge(end.onA);
                const bool snapB = end.seam.valid() && end.consumedSide < 0 && microEdge(end.onB);
                if (snapA) ra = body.vertex(end.vertex).point;
                if (snapB) rb = body.vertex(end.vertex).point;
                const int oldVertex = model.vertexIndex.at(end.vertex.index);
                // Raccordo che svanisce: nel vertice l'angolo tra A e B va a
                // zero (la mitra di due raccordi uguali che nasce sulla faccia a
                // cui entrambi sono tangenti), la sezione si riduce a un punto e
                // i due contatti arrivano nel vertice stesso. Non c'e' una curva
                // di chiusura su E: il raccordo termina nel vertice, con la
                // tolleranza dello scarto misurato (la sezione vi e' mal
                // condizionata, vedi Section::noise).
                const Vec3 &vertexPoint = body.vertex(end.vertex).point;
                const double vanishLimit = std::max(1e-5 * size, 10.0 * piece.fit.error);
                const bool vanishing = !end.seam.valid() && distance(ra, vertexPoint) <= vanishLimit && distance(rb, vertexPoint) <= vanishLimit;
                junction.pointA = snapA || vanishing ? oldVertex : model.addPoint(ra);
                junction.pointB = snapB || vanishing ? oldVertex : model.addPoint(rb);
                if (trimmedContact != 0) setEnd(aLo, aHi, end.piece, !end.atStart, tA);
                if (trimmedContact != 1) setEnd(bLo, bHi, end.piece, !end.atStart, tB);
                // Una frontiera libera termina su una sezione trasversale
                // passante per i due contatti, senza creare una faccia tappo.
                SurfacePtr freeSupport;
                if (end.free && vanishing) freeSupport = piece.surface;
                else if (end.free) {
                    const Vec3 chord = normalized(rb-ra);
                    const Vec3 tangent = normalized(body.edge(chain.fins[std::size_t(piece.chainFin)].edge).curve->derivative(0.5*(tA+tB)));
                    freeSupport = std::make_shared<Plane>(Frame3(ra, tangent-dot(tangent,chord)*chord, chord));
                }
                const Surface &E = end.free ? *freeSupport : *body.face(end.face).surface;
                if (vanishing) {
                    double gap = std::max({distance(ra, vertexPoint), distance(rb, vertexPoint),
                                           distance(piece.surface->point(tA, 0.0), vertexPoint), distance(piece.surface->point(tB, 1.0), vertexPoint)});
                    if (gap > 1e-7 * scale)
                        model.pointTolerance[std::size_t(oldVertex)] = std::max(model.pointTolerance[std::size_t(oldVertex)], 1.01 * gap);
                } else if (trimmedContact >= 0) {
                    const std::size_t terminal = std::size_t(end.piece), parent = std::size_t(parentIndex);
                    Junction &middle = junctions[std::size_t(end.atStart ? end.piece+1 : end.piece)];
                    const int x = model.addPoint(onSection);
                    const int endpoint = trimmedContact == 0 ? junction.pointA : junction.pointB;
                    model.edgeAlive[std::size_t(middle.connector)] = false;
                    if (trimmedContact == 0) {
                        middle.pointA = x;
                        skipA[terminal] = true;
                        setEnd(aLo, aHi, parentIndex, !end.atStart, parentParameter);
                        (end.atStart ? aStartOverride : aEndOverride)[parent] = endpoint;
                    } else {
                        middle.pointB = x;
                        skipB[terminal] = true;
                        setEnd(bLo, bHi, parentIndex, !end.atStart, parentParameter);
                        (end.atStart ? bStartOverride : bEndOverride)[parent] = endpoint;
                    }
                    const double vLo = trimmedContact == 0 ? cutV : 0.0, vHi = trimmedContact == 0 ? 1.0 : cutV;
                    middle.connector = model.addEdge(middle.pointA, middle.pointB,
                        std::make_shared<BSplineCurve<3>>(piece.surface->uIsoCurve(splitParameter)), {vLo, vHi});
                    const double allowed = std::max(linearResolution(), 0.01 * size);
                    if (std::max(parentCut.gap, terminalCut.gap) > allowed)
                        throw std::domain_error("blendEdges: chiusura sul coperchio oltre la tolleranza del raccordo");
                    const int remaining = trimmedContact == 0 ? junction.pointB : junction.pointA;
                    junction.connector = model.addEdge(x, remaining, terminalCut.curve, terminalCut.range,
                                                        terminalCut.gap > 1e-7 ? 2.0 * terminalCut.gap : 0.0);
                    const int cap = model.addEdge(endpoint, x, parentCut.curve, parentCut.range,
                                                  parentCut.gap > 1e-7 ? 2.0 * parentCut.gap : 0.0);
                    extraCaps[parent].push_back(cap);
                    edits[model.faceIndex.at(end.face.index)].free.push_back(cap);
                } else if (end.stopPlane) {
                    if (!end.havePointA || !end.havePointB)
                        throw std::domain_error("blendEdges: contatto dello smusso assente sulle cuciture di arresto");
                    const Interval across{0.0, 1.0};
                    const Cut cut = traceBetween(*piece.surface, *end.stopPlane, ra, rb, scale, piece.fit.error, &across);
                    if (cut.sV.lo < -1e-6 || cut.sV.hi > 1.0 + 1e-6
                        || cut.gap > std::max(32 * kFitTolerance(), piece.fit.error))
                        throw std::domain_error("blendEdges: rifilo dello smusso sul piano di arresto non risolto");
                    junction.connector = cut.forward
                        ? model.addEdge(junction.pointA, junction.pointB, cut.curve, cut.range, cut.gap)
                        : model.addEdge(junction.pointB, junction.pointA, cut.curve, cut.range, cut.gap);

                    // Accorcia il bordo sul fianco dello smusso, ma conserva
                    // il tratto fino al vecchio vertice sulla faccia terminale.
                    // La faccia di arresto riusa entrambi questi tratti.
                    FaceEdit capEdit;
                    const auto keepSeamSegment = [&](EdgeId id, FaceId face, int point) {
                        const int index = model.edgeIndex.at(id.index);
                        const Edge &edge = body.edge(id);
                        const bool start = body.edgeStart(id) == end.vertex;
                        model.moveEnd(index, oldVertex, point);
                        const Interval shortened = model.edges[std::size_t(index)].range;
                        const int stub = start
                            ? model.addEdge(oldVertex, point, edge.curve, {edge.range.lo, shortened.lo}, edge.tolerance)
                            : model.addEdge(point, oldVertex, edge.curve, {shortened.hi, edge.range.hi}, edge.tolerance);
                        if (const auto origin = model.edgeSources.find(index); origin != model.edgeSources.end())
                            model.edgeSources[stub] = origin->second;
                        const FinId fin = body.finFace(edge.forward) == face ? edge.forward : edge.backward;
                        const Fin &data = body.fin(fin);
                        edits[model.faceIndex.at(face.index)].fixed.push_back({stub, data.sense, data.pcurve, data.pcurveTolerance});
                        capEdit.fixed.push_back({stub, !data.sense, nullptr, 0.0});
                        return data.sense == start;
                    };
                    const bool firstLeavesVertex = keepSeamSegment(end.onA, end.face, junction.pointA);
                    keepSeamSegment(end.onB, end.secondFace, junction.pointB);
                    Body::BuildFace cap;
                    cap.surface = end.stopPlane;
                    cap.sense = (dot(end.stopPlane->frame().zDir(), cross(ra - vertexPoint, rb - vertexPoint)) > 0.0)
                        != firstLeavesVertex;
                    const int capIndex = int(model.faces.size());
                    model.addGeneratedFace(std::move(cap), EntityKind::Vertex, end.vertex.index);
                    capEdit.free.push_back(junction.connector);
                    newFaces.push_back({capIndex, std::move(capEdit)});
                    continue;
                } else if (!end.seam.valid()) {
                    Cut kappa;

                    // Da A (v = 0) a B (v = 1), seguendo gli archi delle
                    // sezioni. La proiezione sulla corda puo' avere un estremo
                    // interno: tracciarla per prima produceva micro-campate
                    // rumorose, con SP-curve non ricostruibili. La corda resta
                    // un'alternativa quando la continuazione in v fallisce.
                    std::string failure;
                    bool traced = false;
                    try {
                        const Interval along{0.0, 1.0};
                        kappa = traceBetween(*piece.surface, E, ra, rb, scale, piece.fit.error, &along);
                        traced = kappa.sV.lo >= -1e-6 && kappa.sV.hi <= 1.0 + 1e-6;
                        if (!traced) failure = "blendEdges: curva di taglio fuori dal raccordo";
                    } catch (const std::domain_error &error) {
                        failure = error.what();
                    }
                    if (!traced) {
                        try {
                            kappa = traceBetween(*piece.surface, E, ra, rb, scale, piece.fit.error);
                            traced = kappa.sV.lo >= -1e-6 && kappa.sV.hi <= 1.0 + 1e-6;
                        } catch (const std::domain_error &) {
                        }
                    }
                    const auto tryStable = [&](bool damped) {
                        try {
                            const Interval along{0.0, 1.0};
                            Cut stable = traceBetween(*piece.surface, E, ra, rb, scale, piece.fit.error, &along, true, damped);
                            if (stable.sV.lo >= -1e-6 && stable.sV.hi <= 1.0 + 1e-6 &&
                                stable.gap <= std::max(32 * kFitTolerance(), 1e-3 * size)) {
                                kappa = stable;
                                traced = true;
                            }
                        } catch (const std::domain_error &) {
                        }
                    };
                    if (stabilizeEnds)
                        tryStable(true);
                    else if (boundaryMode && (!traced || kappa.gap > std::max(kFitTolerance(), piece.fit.error)))
                        tryStable(false);
                    // Anche un bordo analitico puo' terminare su una cucitura
                    // tangente. Smorza solo l'ultimo tentativo: conserva le
                    // continuazioni gia' valide e i loro budget geometrici.
                    if (!traced) tryStable(true);
                    if (!traced) {
                        try {
                            Cut stable = traceAlongSurfaceU(*piece.surface, E, ra, rb, scale, piece.fit.error);
                            if (stable.sV.lo >= -1e-6 && stable.sV.hi <= 1.0 + 1e-6 &&
                                stable.gap <= std::max(32 * kFitTolerance(), 1e-3 * size)) {
                                kappa = stable;
                                traced = true;
                            }
                        } catch (const std::domain_error &) {
                        }
                    }
                    const double closureBudget = std::max(32 * kFitTolerance(), 1e-3 * size);
                    if (boundaryMode && traced && kappa.gap > closureBudget) {
                        // La proiezione sul trim può aver fermato un contatto
                        // al vertice. Misura lo scarto dalla sezione richiesta
                        // prima del taglio. Non attribuirlo a spigoli vicini.
                        const auto checkStop = [&](EdgeId id, const Vec3 &contact, const Vec3 &actual) {
                            if (end.free || !id.valid() || !input.contains(id)) return;
                            const auto &edge = input.edge(id);
                            const auto a = edge.curve->point(edge.range.lo), b = edge.curve->point(edge.range.hi);
                            const auto tol = std::max(linearResolution(),edge.tolerance);
                            if (std::min(distance(actual,a),distance(actual,b)) <= tol &&
                                distance(actual,contact) > std::max(closureBudget,tol))
                                throw BlendClosureError(id,distance(a,b),kappa.gap);
                        };
                        checkStop(end.onA,sa.row[0].p,ra);
                        checkStop(end.onB,sb.row[2].p,rb);
                        throw std::domain_error("blendEdges: chiusura del raccordo non risolta con precisione sufficiente per questo raggio");
                    }
                    if (!traced) throw std::domain_error(std::string("blendEdges: chiusura dell'estremo: ") + failure);
                    junction.connector = kappa.forward ? model.addEdge(junction.pointA, junction.pointB, kappa.curve, kappa.range, kappa.gap > 1e-7 ? 2.0 * kappa.gap : 0.0)
                                                       : model.addEdge(junction.pointB, junction.pointA, kappa.curve, kappa.range, kappa.gap > 1e-7 ? 2.0 * kappa.gap : 0.0);
                } else {
                    // Pezza triangolare di Coons (il lato opposto al nuovo
                    // raccordo collassa nel vertice Q). I tre bordi cubici
                    // seguono le superfici adiacenti con le loro tangenti;
                    // la costruzione vale anche quando i raccordi terminali
                    // hanno un raggio diverso da quello nuovo.
                    const VertexId qVertex = body.edgeStart(end.seam) == end.vertex ? body.edgeEnd(end.seam) : body.edgeStart(end.seam);
                    const Vec3 q = body.vertex(qVertex).point;
                    // Cubiche di Hermite della traccia rettilinea nello spazio
                    // parametrico. Vicino ai poli o alle cuciture di una
                    // superficie di raccordo la parametrizzazione puo'
                    // accelerare molto: otto tratti uniformi trasformavano
                    // allora il bordo in una corda lontana oltre un millimetro
                    // dal supporto. Suddividi solo gli intervalli che non
                    // approssimano il proprio supporto entro la tolleranza.
                    const Surface &E = *body.face(end.face).surface;
                    const Surface &supportB = *body.face(end.secondFace).surface;
                    // Le proiezioni indipendenti possono cadere ai due lati
                    // del taglio periodico. Conservare il ramo locale anche
                    // nelle tracce UV usate per ricostruire le SP-curve.
                    const auto localEnd = [&](const Surface &surface, const SurfaceProjection &from) {
                        auto to = projectPoint(surface, q);
                        if (surface.isUPeriodic())
                            to.u = from.u + std::remainder(to.u - from.u, surface.uPeriod());
                        if (surface.isVPeriodic())
                            to.v = from.v + std::remainder(to.v - from.v, surface.vPeriod());
                        return to;
                    };
                    const SurfaceProjection ea = projectPoint(E, ra), eq = localEnd(E, ea);
                    const SurfaceProjection eb = projectPoint(supportB, rb), eq2 = localEnd(supportB, eb);
                    const double allowed = 0.01 * size;
                    const auto pathSample = [](const Surface &support, double u0, double v0, double u1, double v1,
                                               double f, Vec3 &p, Vec3 &dp) {
                        Vec3 d[4];
                        support.evaluate(u0 + f * (u1 - u0), v0 + f * (v1 - v0), 1, d);
                        p = d[0];
                        dp = (u1 - u0) * d[Surface::derivativeIndex(1, 0, 1)]
                           + (v1 - v0) * d[Surface::derivativeIndex(0, 1, 1)];
                    };
                    const auto segmentGap = [&](const Surface &support, double u0, double v0, double u1, double v1,
                                                double a, double b) {
                        Vec3 pa, pb, da, db;
                        pathSample(support, u0, v0, u1, v1, a, pa, da);
                        pathSample(support, u0, v0, u1, v1, b, pb, db);
                        const double h = b - a;
                        const Vec3 p1 = pa + (h / 3.0) * da, p2 = pb - (h / 3.0) * db;
                        double gap = 0.0;
                        for (double f : {0.25, 0.5, 0.75}) {
                            const double s = 1.0 - f;
                            const Vec3 point = (s * s * s) * pa + (3.0 * s * s * f) * p1
                                             + (3.0 * s * f * f) * p2 + (f * f * f) * pb;
                            gap = std::max(gap, projectPoint(support, point).distance);
                        }
                        return gap;
                    };
                    std::vector<double> breaks;
                    for (int k = 0; k <= 8; ++k) breaks.push_back(double(k) / 8.0);
                    const double pathTolerance = 0.2 * allowed;
                    for (int guard = 0; guard < 128; ++guard) {
                        int split = -1;
                        double worst = pathTolerance;
                        for (int k = 0; k + 1 < int(breaks.size()); ++k) {
                            const double a = breaks[std::size_t(k)], b = breaks[std::size_t(k + 1)];
                            const double gap = std::max({segmentGap(*piece.surface, tA, 0.0, tB, 1.0, a, b),
                                segmentGap(E, ea.u, ea.v, eq.u, eq.v, a, b),
                                segmentGap(supportB, eb.u, eb.v, eq2.u, eq2.v, a, b)});
                            if (gap > worst) worst = gap, split = k;
                        }
                        if (split < 0) break;
                        if (breaks.size() >= 65)
                            throw std::domain_error("blendEdges: bordo della pezza d'angolo troppo singolare");
                        breaks.insert(breaks.begin() + split + 1,
                                      0.5 * (breaks[std::size_t(split)] + breaks[std::size_t(split + 1)]));
                    }
                    std::vector<double> knots(4, 0.0);
                    for (std::size_t k = 1; k + 1 < breaks.size(); ++k)
                        for (int repeat = 0; repeat < 3; ++repeat) knots.push_back(breaks[k]);
                    knots.insert(knots.end(), 4, 1.0);
                    const auto surfacePath = [&](const Surface &support, double u0, double v0, double u1, double v1) {
                        std::vector<Vec3> control;
                        for (std::size_t k = 0; k + 1 < breaks.size(); ++k) {
                            const double a = breaks[k], b = breaks[k + 1];
                            Vec3 pa, pb, da, db;
                            pathSample(support, u0, v0, u1, v1, a, pa, da);
                            pathSample(support, u0, v0, u1, v1, b, pb, db);
                            if (k == 0) control.push_back(pa);
                            const double h = b - a;
                            control.push_back(pa + (h / 3.0) * da);
                            control.push_back(pb - (h / 3.0) * db);
                            control.push_back(pb);
                        }
                        return control;
                    };
                    std::vector<Vec3> c0 = surfacePath(*piece.surface, tA, 0.0, tB, 1.0);
                    std::vector<Vec3> ca = surfacePath(E, ea.u, ea.v, eq.u, eq.v);
                    std::vector<Vec3> cb = surfacePath(supportB, eb.u, eb.v, eq2.u, eq2.v);
                    c0.front() = ca.front() = ra;
                    c0.back() = cb.front() = rb;
                    ca.back() = cb.back() = q;
                    const int count = int(c0.size());
                    std::vector<double> parameters;
                    parameters.reserve(std::size_t(count));
                    for (int i = 0; i < count; ++i)
                        parameters.push_back((knots[std::size_t(i + 1)] + knots[std::size_t(i + 2)] + knots[std::size_t(i + 3)]) / 3.0);
                    std::vector<Vec3> poles;
                    poles.reserve(std::size_t(count * count));
                    for (int i = 0; i < count; ++i)
                        for (int j = 0; j < count; ++j) {
                            const double u = parameters[std::size_t(i)], v = parameters[std::size_t(j)], collapse = 1.0 - u;
                            const Vec3 ruled = (1.0 - v) * ca[std::size_t(i)] + v * cb[std::size_t(i)];
                            const Vec3 linear = (1.0 - v) * ra + v * rb;
                            poles.push_back(ruled + collapse * (c0[std::size_t(j)] - linear));
                        }
                    const auto surface = std::make_shared<BSplineSurface>(3, 3, knots, knots, count, count, poles, std::vector<double>());
                    const auto curve = [&](const std::vector<Vec3> &control) {
                        return std::make_shared<BSplineCurve<3>>(3, knots, control);
                    };
                    const auto curveGap = [&](const std::vector<Vec3> &control, const Surface &support) {
                        const BSplineCurve<3> candidate(3, knots, control);
                        double gap = 0.0;
                        for (int sample = 0; sample <= 32; ++sample)
                            gap = std::max(gap, projectPoint(support, candidate.point(sample / 32.0)).distance);
                        return gap;
                    };
                    const double gapNew = curveGap(c0, *piece.surface), gapA = curveGap(ca, E);
                    const double gapB = curveGap(cb, supportB);
                    // I punti di contatto possono appartenere a edge gia'
                    // tolleranti. Eredita soltanto lo scarto misurato agli
                    // estremi, e solo se coperto dalla tolleranza precedente.
                    const auto inheritedGap = [&](double gap, EdgeId edgeId, VertexId vertex) {
                        const double tolerance = std::max({linearResolution(), body.edge(edgeId).tolerance,
                                                           body.vertex(vertex).tolerance});
                        return gap <= tolerance ? gap : 0.0;
                    };
                    const double allowedA = std::max({allowed,
                        inheritedGap(ea.distance, end.onA, end.vertex), inheritedGap(eq.distance, end.seam, qVertex)});
                    const double allowedB = std::max({allowed,
                        inheritedGap(eb.distance, end.onB, end.vertex), inheritedGap(eq2.distance, end.seam, qVertex)});
                    if (gapNew > allowed || gapA > allowedA + linearResolution() || gapB > allowedB + linearResolution())
                        throw std::domain_error("blendEdges: la pezza d'angolo si discosta troppo dai raccordi adiacenti ("
                                                + std::to_string(gapNew) + ", " + std::to_string(gapA) + ", "
                                                + std::to_string(gapB) + "; limiti " + std::to_string(allowed) + ", "
                                                + std::to_string(allowedA) + ", " + std::to_string(allowedB) + ")");
                    const int pointQ = model.vertexIndex.at(qVertex.index);
                    junction.connector = model.addEdge(junction.pointA, junction.pointB, curve(c0), {0, 1}, 1.01 * gapNew);
                    const int first = model.addEdge(junction.pointA, pointQ, curve(ca), {0, 1}, 1.01 * gapA);
                    const int second = model.addEdge(junction.pointB, pointQ, curve(cb), {0, 1}, 1.01 * gapB);
                    cornerSideTraces.emplace(model.edges[std::size_t(first)].curve.get(),
                        CornerSideTrace{body.face(end.face).surface, {ea.u, ea.v}, {eq.u, eq.v}, allowed});
                    cornerSideTraces.emplace(model.edges[std::size_t(second)].curve.get(),
                        CornerSideTrace{body.face(end.secondFace).surface, {eb.u, eb.v}, {eq2.u, eq2.v}, allowed});
                    const int oldSeam = model.edgeIndex.at(end.seam.index);
                    model.edgeAlive[std::size_t(oldSeam)] = false;
                    edits[model.faceIndex.at(end.face.index)].removed.insert(oldSeam);
                    edits[model.faceIndex.at(end.secondFace.index)].removed.insert(oldSeam);
                    if (end.consumedSide >= 0)
                        edits[model.faceIndex.at((end.consumedSide == 0 ? piece.a : piece.b).index)].removed.insert(oldSeam);
                    edits[model.faceIndex.at(end.face.index)].free.push_back(first);
                    edits[model.faceIndex.at(end.secondFace.index)].free.push_back(second);
                    const Edge &oldSeamEdge = body.edge(end.seam);
                    const FinId seamOnFirst = body.finFace(oldSeamEdge.forward) == end.face ? oldSeamEdge.forward : oldSeamEdge.backward;
                    const bool firstFollowsOld = body.edgeStart(end.seam) == end.vertex;
                    bool firstSenseInOldFace = firstFollowsOld ? body.fin(seamOnFirst).sense : !body.fin(seamOnFirst).sense;
                    if (end.consumedSide == 0) {
                        // La prima faccia e' quella appena raggiunta da A:
                        // ricava il verso dal bordo sostitutivo, che essa usa.
                        const Edge &boundary = body.edge(end.onA);
                        const FinId onCap = body.finFace(boundary.forward) == end.face ? boundary.forward : boundary.backward;
                        firstSenseInOldFace = body.edgeStart(end.onA) == qVertex ? !body.fin(onCap).sense : body.fin(onCap).sense;
                    }
                    Body::BuildFace corner;
                    corner.surface = surface;
                    // Allinea la normale geometrica al verso del loop
                    // triangolare nel dominio (u,v).
                    corner.sense = !firstSenseInOldFace;
                    const int cornerFace = int(model.faces.size());
                    model.addGeneratedFace(std::move(corner), EntityKind::Vertex, end.vertex.index);
                    FaceEdit cornerEdit;
                    // Il triangolo percorre il primo lato nel verso opposto
                    // alla faccia che prima usava la cucitura rimossa.
                    const auto pcurve = [](const Vec2 &origin, const Vec2 &direction) {
                        return std::make_shared<Line<2>>(origin, direction);
                    };
                    cornerEdit.fixed.push_back({junction.connector, firstSenseInOldFace,
                                                pcurve(Vec2(0, 0), Vec2(0, 1)), 0.0});
                    cornerEdit.fixed.push_back({first, !firstSenseInOldFace,
                                                pcurve(Vec2(0, 0), Vec2(1, 0)), 0.0});
                    cornerEdit.fixed.push_back({second, firstSenseInOldFace,
                                                pcurve(Vec2(0, 1), Vec2(1, 0)), 0.0});
                    newFaces.push_back({cornerFace, std::move(cornerEdit)});
                }
            }
            try {
                const int vertexA = model.vertexIndex.at(end.vertexA.index);
                if (junction.pointA != vertexA) model.moveEndAlongChain(model.edgeIndex.at(end.onA.index), vertexA, junction.pointA, true, &end.windowA);
            }
            catch (const std::domain_error &failure) {
                throw std::domain_error(std::string(failure.what()) + " (estremo A, bordo " + std::to_string(end.onA.index)
                                        + ", t=" + std::to_string(end.tA) + ")");
            }
            try {
                const int vertexB = model.vertexIndex.at(end.vertexB.index);
                if (junction.pointB != vertexB) model.moveEndAlongChain(model.edgeIndex.at(end.onB.index), vertexB, junction.pointB, true, &end.windowB);
            }
            catch (const std::domain_error &failure) {
                throw std::domain_error(std::string(failure.what()) + " (estremo B, bordo " + std::to_string(end.onB.index)
                                        + ", t=" + std::to_string(end.tB) + ")");
            }
            if (!end.free && !end.seam.valid() && junction.connector >= 0) edits[model.faceIndex.at(end.face.index)].free.push_back(junction.connector);
        }

        std::vector<detail::RollingSupport> rolling;
        if (analyticNetwork && !body.isSheet() && !chamfer && !profile && !tangentRunout) {
            for (const auto &fin:chain.fins) {
                if (!detail::rollingSupport(body.face(fin.a),body.face(fin.b),body.edge(fin.edge),
                                            size,convex,rolling.emplace_back())) {
                    rolling.clear();
                    break;
                }
            }
        }
        // Contatti, facce nuove e modifiche di A e delle facce B.
        for (const ChainFin &cf : chain.fins) {
            const int old = model.edgeIndex.at(cf.edge.index);
            edits[model.faceIndex.at(cf.a.index)].removed.insert(old);
            edits[model.faceIndex.at(cf.b.index)].removed.insert(old);
            model.edgeAlive[std::size_t(old)] = false;
        }
        for (int p = 0; p < pieceCount; ++p) {
            Piece &piece = pieces[std::size_t(p)];
            const ChainFin &cf = chain.fins[std::size_t(piece.chainFin)];
            const bool increasing = piece.to > piece.from;
            const Junction &startJ = junctions[std::size_t(p)];
            const Junction &endJ = junctions[std::size_t(chain.closed ? next(p) : p + 1)];
            // Punti di inizio e fine dei contatti nel verso della catena.
            const bool startMitre = startJ.gamma >= 0, endMitre = endJ.gamma >= 0;
            int aStart = aStartOverride[std::size_t(p)] >= 0 ? aStartOverride[std::size_t(p)] : startJ.pointA;
            int aEnd = aEndOverride[std::size_t(p)] >= 0 ? aEndOverride[std::size_t(p)] : endJ.pointA;
            int bStart = bStartOverride[std::size_t(p)]>= 0 ? bStartOverride[std::size_t(p)] : startJ.pointB;
            int bEnd = bEndOverride[std::size_t(p)]>= 0 ? bEndOverride[std::size_t(p)] : endJ.pointB;
            if (startMitre && startJ.deep == 1)
                (startJ.commonB ? aStart : bStart) = startJ.deepPoint; // questo pezzo e' il profondo del giunto
            if (endMitre && endJ.deep == 0)
                (endJ.commonB ? aEnd : bEnd) = endJ.deepPoint;
            if (startMitre && startJ.deep == -1)
                (startJ.commonB ? aStart : bStart) = startJ.deepPoint;
            if (endMitre && endJ.deep == -1)
                (endJ.commonB ? aEnd : bEnd) = endJ.deepPoint;
            const Interval ra{aLo[std::size_t(p)], aHi[std::size_t(p)]}, rb{bLo[std::size_t(p)], bHi[std::size_t(p)]};
            if ((!skipA[std::size_t(p)] && !(ra.hi > ra.lo)) || (!skipB[std::size_t(p)] && !(rb.hi > rb.lo)))
                throw std::domain_error("blendEdges: tratto interamente consumato dai raccordi vicini; "
                                        "serve ricostruire il contatto oltre la piccola faccia (bordo "
                                        + std::to_string(cf.edge.index) + ")");
            const double fitSlack = piece.fit.error > 1e-8 ? 2.0 * piece.fit.error : 0.0;
            const double slackA = std::max({fitSlack, startJ.toleranceA, endJ.toleranceA});
            const double slackB = std::max({fitSlack, startJ.toleranceB, endJ.toleranceB});
            if (!skipA[std::size_t(p)]) piece.contactA = increasing ? model.addEdge(aStart, aEnd, std::make_shared<BSplineCurve<3>>(piece.surface->vIsoCurve(0.0)), ra, slackA)
                                        : model.addEdge(aEnd, aStart, std::make_shared<BSplineCurve<3>>(piece.surface->vIsoCurve(0.0)), ra, slackA);
            if (!skipB[std::size_t(p)]) piece.contactB = increasing ? model.addEdge(bStart, bEnd, std::make_shared<BSplineCurve<3>>(piece.surface->vIsoCurve(1.0)), rb, slackB)
                                        : model.addEdge(bEnd, bStart, std::make_shared<BSplineCurve<3>>(piece.surface->vIsoCurve(1.0)), rb, slackB);
            if (piece.contactA >= 0) edits[model.faceIndex.at(piece.a.index)].fixed.push_back({piece.contactA, cf.sense, nullptr, 0.0});
            FaceEdit &editB = edits[model.faceIndex.at(piece.b.index)];
            if (piece.contactB >= 0) editB.fixed.push_back({piece.contactB, !cf.sense, nullptr, 0.0});
            // Verso: normale uscente dal centro della palla sui convessi (materiale tolto), verso il centro sui concavi.
            const Interval r = piece.rangeOf();
            const double middle = 0.5 * (r.lo + r.hi);
            const Section &s = piece.blend->section(middle);
            Vec3 d[4];
            piece.surface->evaluate(middle, 0.5, 1, d);
            const Vec3 normal = cross(d[Surface::derivativeIndex(1, 0, 1)], d[Surface::derivativeIndex(0, 1, 1)]);
            const Vec3 outward = chamfer ? body.edge(cf.edge).curve->point(middle) - d[0] : (convex ? d[0] - s.center : s.center - d[0]);
            const bool faceSense = (dot(normal, outward) > 0.0) == (chamfer ? convex : true);
            Body::BuildFace face;
            face.surface = piece.surface;
            face.sense = faceSense;
            const bool analytic = !rolling.empty() && piece.contactA>=0 && piece.contactB>=0 &&
                                  piece.a==cf.a && piece.b==cf.b;
            if (analytic)
                rolling[std::size_t(piece.chainFin)].apply(face,model.edges[std::size_t(piece.contactA)],
                                                           model.edges[std::size_t(piece.contactB)]);
            piece.face = int(model.faces.size());
            model.addGeneratedFace(std::move(face), EntityKind::Edge, edgeSources.count(cf.edge.index) ? edgeSources.at(cf.edge.index) : cf.edge.index);
            FaceEdit edit;
            // I contatti sono isocurve della pezza: il loro parametro UV e'
            // noto esattamente, anche vicino a nodi multipli o tratti corti.
            if (piece.contactA >= 0) edit.fixed.push_back({piece.contactA, faceSense, analytic ? nullptr : std::make_shared<Line<2>>(Vec2(0,0),Vec2(1,0)), 0.0});
            if (piece.contactB >= 0) edit.fixed.push_back({piece.contactB, !faceSense, analytic ? nullptr : std::make_shared<Line<2>>(Vec2(0,1),Vec2(1,0)), 0.0});
            for (const Junction *j : {&startJ, &endJ}) {
                if (j->gamma >= 0) {
                    edit.free.push_back(j->gamma);
                    const bool thisIsDeep = (j == &startJ && j->deep == 1) || (j == &endJ && j->deep == 0);
                    if (thisIsDeep && j->delta >= 0) edit.free.push_back(j->delta);
                } else if (j->connector >= 0) {
                    edit.free.push_back(j->connector);
                }
            }
            for (int cap : extraCaps[std::size_t(p)]) edit.free.push_back(cap);
            newFaces.push_back({piece.face, std::move(edit)});
        }
        // Mitre: delta sta anche nel fianco del raccordo basso; i connettori dei giunti Split e dei vertici nelle facce B? No: solo nelle facce dei raccordi.
        for (int p = 0; p < (chain.closed ? pieceCount : pieceCount - 1); ++p) {
            const Junction &junction = junctions[std::size_t(chain.closed ? next(p) : p + 1)];
            if (junction.delta < 0) continue;
            const Piece &shallow = junction.deep == 1 ? pieces[std::size_t(p)] : pieces[std::size_t(next(p))];
            edits[model.faceIndex.at((junction.commonB ? shallow.a : shallow.b).index)].free.push_back(junction.delta);
        }
    }
    // Loop ricollegati per i vertici.
    const auto relink = [&](int face, std::vector<Body::BuildFin> fixed, const std::vector<int> &free) {
        std::vector<bool> fixedUsed(fixed.size(), false), freeUsed(free.size(), false);
        std::vector<std::vector<Body::BuildFin>> loops;
        const auto startOf = [&](const Body::BuildFin &f) { return f.sense ? model.edges[std::size_t(f.edge)].start : model.edges[std::size_t(f.edge)].end; };
        const auto endOf = [&](const Body::BuildFin &f) { return f.sense ? model.edges[std::size_t(f.edge)].end : model.edges[std::size_t(f.edge)].start; };
        while (true) {
            std::size_t first = fixed.size();
            for (std::size_t k = 0; k < fixed.size(); ++k)
                if (!fixedUsed[k]) {
                    first = k;
                    break;
                }
            if (first == fixed.size()) break;
            std::vector<Body::BuildFin> loop{fixed[first]};
            fixedUsed[first] = true;
            const int origin = startOf(fixed[first]);
            int at = endOf(fixed[first]);
            int guard = 0;
            while (at != origin) {
                if (++guard > 100000) throw std::domain_error("blendEdges: loop non ricollegato");
                int found = -1;
                for (std::size_t k = 0; k < fixed.size(); ++k)
                    if (!fixedUsed[k] && startOf(fixed[k]) == at) {
                        if (found >= 0) throw std::domain_error("blendEdges: loop ambiguo dopo il raccordo");
                        found = int(k);
                    }
                if (found >= 0) {
                    fixedUsed[std::size_t(found)] = true;
                    loop.push_back(fixed[std::size_t(found)]);
                    at = endOf(fixed[std::size_t(found)]);
                    continue;
                }
                bool linked = false;
                for (std::size_t k = 0; k < free.size() && !linked; ++k) {
                    if (freeUsed[k]) continue;
                    const Body::BuildEdge &e = model.edges[std::size_t(free[k])];
                    if (e.start == at || e.end == at) {
                        const bool sense = e.start == at;
                        freeUsed[k] = true;
                        loop.push_back({free[k], sense, nullptr, 0.0});
                        at = sense ? e.end : e.start;
                        linked = true;
                    }
                }
                if (!linked) throw std::domain_error("blendEdges: loop aperto dopo il raccordo (caso non gestito)");
            }
            loops.push_back(std::move(loop));
        }
        for (std::size_t k = 0; k < free.size(); ++k)
            if (!freeUsed[k]) throw std::domain_error("blendEdges: bordo del raccordo " + std::to_string(free[k])
                                                      + " non collegato nella faccia " + std::to_string(face));
        model.faces[std::size_t(face)].loops = std::move(loops);
    };
    for (auto &[face, edit] : newFaces) relink(face, edit.fixed, edit.free);
    if (!caps.empty() || !corners.empty()) {
        std::map<int, bool> senses;
        for (const auto &entry : newFaces)
            for (const auto &loop : model.faces[std::size_t(entry.first)].loops)
                for (const auto &fin : loop) senses.emplace(fin.edge, fin.sense);
        for (const auto &[id, cap] : caps)
            closeSaddle(model,id,cap,senses,[&](int face,int edge) {
                edits.at(model.faceIndex.at(face)).fixed.push_back({edge,false,{},0.});
            });
        for (const auto &[id, ball] : corners) closeBallCorner(body, model, id, ball, senses);
    }
    for (auto &[face, edit] : edits) {
        std::vector<Body::BuildFin> fixed;
        for (const auto &loop : model.faces[std::size_t(face)].loops)
            for (const Body::BuildFin &fin : loop)
                if (!edit.removed.count(fin.edge)) fixed.push_back(fin);
        fixed.insert(fixed.end(), edit.fixed.begin(), edit.fixed.end());
        relink(face, fixed, edit.free);
    }
    // Preserve planned UV before automatic projection/refitting.
    detail::installBlendBoundaryCertificates(model, boundaryCertificates);
    detail::installBlendMitreCertificates(model.faces, mitreCertificates);
    BodyHistory declared;
    Body result = model.build(history ? &declared : nullptr);
    detail::requireEmittedBlendMitres(result, mitreCertificates);
    detail::requireEmittedBlendBoundaries(result, boundaryCertificates);
    if (history) completeBlendHistory(result, declared);
    detail::PCurveChecks fitted;
    int missing = detail::PCurveChecks::compute(result, pCurveTolerance(), &fitted);
    // Le curve di mitra tra due raccordi su pezze B-spline quasi singolari
    // sono approssimate. Registra sul B-rep lo scarto effettivo, come edge
    // tollerante, invece di scartare un raccordo topologicamente valido. Un
    // limite relativo al raggio impedisce di nascondere costruzioni errate.
    // Leggi il corpo da tutti i worker e applica le tolleranze in sequenza
    // solo quando sono disponibili gli scarti di tutti gli spigoli.
    const Body &built = result;
    std::vector<EdgeId> gapEdges;
    for (EdgeId edgeId : built.edges()) {
        const Edge &edge = built.edge(edgeId);
        if (certifiedMitreCurves.count(edge.curve.get()) || std::any_of(boundaryCertificates.begin(), boundaryCertificates.end(),
            [&](const detail::BlendBoundaryUse &use) { return use.curve == edge.curve; })) continue;
        gapEdges.push_back(edgeId);
    }
    const double admissible = (approximateCross ? 0.05 : 0.01) * size;
    std::vector<double> gaps(gapEdges.size());
    const unsigned workers = gapEdges.size() >= 64 ? std::min(threadCount(0), 8u) : 1u;
    parallelFor(gapEdges.size(), workers, [&](std::size_t k) {
        const EdgeId edgeId = gapEdges[k];
        const Edge &edge = built.edge(edgeId);
        double gap = std::max(distance(built.vertex(built.edgeStart(edgeId)).point, edge.curve->point(edge.range.lo)),
                              distance(built.vertex(built.edgeEnd(edgeId)).point, edge.curve->point(edge.range.hi)));
        const double limit = ballArcs.count(edge.curve.get()) ? linearResolution()
            : std::max(linearResolution(), edge.tolerance);
        for (FinId fin : {edge.forward, edge.backward}) {
            if (!fin.valid()) continue;
            const Surface &surface = *built.face(built.finFace(fin)).surface;
            const auto &uvCurve = built.fin(fin).pcurve;
            for (int sample = 0; sample <= 16; ++sample) {
                cancellationPoint();
                const double t = edge.range.lo + edge.range.length() * sample / 16.0;
                const Vec3 point = edge.curve->point(t);
                // Un punto sul supporto entro il limite dimostra che la
                // distanza minima non può aumentare la tolleranza. Verifica
                // in 3D anche le SP-curve ereditate, senza fidarsi del fit.
                // Vicino alla soglia conserva la proiezione globale.
                if (surface.type() == SurfaceType::BSpline && uvCurve) {
                    // L'ultimo parametro calcolato puo' superare di un ulp il
                    // dominio. Basta un testimone sul supporto per il punto
                    // 3D originale, anche quando si usa l'estremo della SP.
                    Vec2 uv = uvCurve->point(uvCurve->domain().clamp(t));
                    if (isFinite(uv)) {
                        uv[0] = surface.uDomain().clamp(uv[0]);
                        uv[1] = surface.vDomain().clamp(uv[1]);
                        const Vec3 on = surface.point(uv.x(), uv.y());
                        const double margin = 512. * kMachineEpsilon * std::max({1., norm(point), norm(on)});
                        if (distance(point, on) + margin < 0.75 * limit) continue;
                    }
                }
                gap = std::max(gap, projectPoint(surface, point).distance);
            }
        }
        gaps[k] = gap;
    });
    for (std::size_t k = 0; k < gapEdges.size(); ++k) {
        Edge &edge = result.edge(gapEdges[k]);
        if (ballArcs.count(edge.curve.get()) && !(gaps[k] <= linearResolution()))
            throw std::domain_error("blendEdges: arco fuori dalla calotta di giunzione");
        if (gaps[k] > std::max(linearResolution(), edge.tolerance) && gaps[k] <= admissible)
            edge.tolerance = 1.01 * gaps[k];
    }
    // Le SP-curve di un contatto approssimato possono essere state rifiutate
    // prima di conoscere lo scarto misurato. Completa quelle mancanti con la
    // tolleranza dell'edge: senza di loro il solido passa checkBody ma alcune
    // facce non sono triangolabili nell'anteprima e nel risultato finale.
    if (missing != 0) missing = computePCurves(result);
    if (missing != 0) {
        // Consider only the two new side boundaries created by the
        // triangular corner construction.
        for (EdgeId id : result.edges()) {
            cancellationPoint();
            const Edge &edge = result.edge(id);
            const auto planned = cornerSideTraces.find(edge.curve.get());
            if (planned == cornerSideTraces.end() ||
                certifiedMitreCurves.count(edge.curve.get()) ||
                std::any_of(boundaryCertificates.begin(), boundaryCertificates.end(),
                    [&](const detail::BlendBoundaryUse &use) { return use.curve == edge.curve; })) continue;
            if (completeCornerSideTrace(result, id, planned->second) && --missing == 0) break;
        }
    }
    if (missing != 0) {
        // Distingui un contatto oltre il dominio del supporto da una sola
        // difficolta' numerica della SP-curve: quel caso richiede un altro
        // passaggio di faccia, non una tolleranza geometrica piu' larga.
        for (FaceId face : result.faces()) for (LoopId loop : result.face(face).loops)
            for (FinId fin : result.loopFins(loop)) {
                if (result.fin(fin).pcurve) continue;
                const Edge &edge = result.edge(result.fin(fin).edge);
                const double tolerance = std::max(pCurveTolerance(), edge.tolerance);
                const auto breaks = edge.curve->breakpoints(edge.range);
                for (std::size_t k = 1; k < breaks.size(); ++k) for (double f : {0.25, 0.5, 0.75}) {
                    const Vec3 point = edge.curve->point(breaks[k-1] + f*(breaks[k]-breaks[k-1]));
                    if (projectPoint(*result.face(face).surface, point).distance > tolerance)
                        throw std::domain_error("blendEdges: il contatto esce dal dominio del fianco F"
                            + std::to_string(face.index) + "; il passaggio su un altro supporto non e' ancora gestito per questo raggio");
                }
            }
        throw std::domain_error("blendEdges: impossibile ricostruire tutti i contorni del raccordo entro tolleranza; "
                                "il risultato non sarebbe completamente visualizzabile");
    }
    for (FaceId f : result.faces())
        if (guidedCaps.count(result.face(f).surface.get())) checkGuidedCap(result, f, scale);
    std::vector<FaceId> trimmedFaces;
    const auto resultFaces = result.faces();
    for (const auto &[face, edit] : edits) {
        (void)edit;
        trimmedFaces.push_back(resultFaces.at(std::size_t(face)));
    }
    validateBlendTrimOrientation(result, trimmedFaces);
    if (!caps.empty() || !corners.empty() || !saddles.empty() || !stationary.empty())
        checkJunctionObstacles(result, body);
    CheckOptions checks;
    checks.loopCrossings = true;  // un raccordo che invade un altro contorno della faccia
    const std::vector<CheckIssue> issues = fitted.check(result, checks);
    // Su una cucitura tangente un estremo di Hermite può invertire
    // il verso e creare un cappio. Ricalcola una sola volta dalla
    // B-rep originaria con la derivata unilaterale interna.
    if (!issues.empty() && issues.front().code == CheckCode::LoopsCross && boundaryMode && !stabilizeEnds)
        return blendSurfaceChainsWithGuide(input, selected, size, chamfer, sides, history, useGuide, boundaryMode,
                                           profile, propagate, trackContacts, consumeEnds, tangentRunout, stationary,
                                           reachFractions, acrossCorner, crease, true);
    if (!issues.empty()) detail::throwBlendIssue(issues.front());
    // computePCurves and all later checks must preserve actual controls,
    // parameter, UV maps and fixed budgets. This path performs no unify.
    detail::requireEmittedBlendMitres(result, mitreCertificates);
    detail::requireEmittedBlendBoundaries(result, boundaryCertificates);
    if (history) *history = std::move(declared);
    return result;
}

}  // namespace

SurfacePtr detail::fitBandPatch(const Face &base, const Face &side, double radius, const BandContact &start, const BandContact &end) {
    // Il parametro U del fianco identifica la sezione anche quando la palla
    // ha lasciato il fianco originale. La linea guida non e' un bordo del pezzo.
    const Interval range{std::min(start.side.x(), end.side.x()), std::max(start.side.x(), end.side.x())};
    const double middle = .5 * (range.lo + range.hi);
    const auto guide = std::make_shared<Line<2>>(Vec2(0, 0), Vec2(1, 0));
    const auto curve = side.surface->vIso(start.side.y());
    const double scale = std::max({1., radius, arcLength(*curve, range)});
    SectionSolver solver(curve, base.surface, base.sense, side.surface, side.sense, radius, false, true, scale, -1., guide, middle,
                         range, true);
    const auto &s = static_cast<const BSplineSurface &>(*side.surface);
    if (s.isRational() && s.vDegree() == 2 && s.vPoleCount() == 3 && s.vDomain().lo == 0. && s.vDomain().hi == 1.)
        solver.followCircularSections();
    EdgeBlend blend(solver, curve, range, true);
    for (const BandContact &cut : {start, end}) {
        Section s;
        s.x[0] = cut.base.x();
        s.x[1] = cut.base.y();
        s.x[2] = cut.side.x();
        s.x[3] = cut.side.y();
        if (!solver.solve(cut.side.x(), false, s) || distance(s.row[2].p, cut.point) > linearResolution())
            throw std::domain_error("blendEdges: sezione non risolta sul cambio di appoggio");
        blend.seed(s);
    }
    const auto fit = blend.fit();
    if (!(fit.error <= linearResolution())) throw std::domain_error("blendEdges: errore di raccordo sul cambio di appoggio");
    return EdgeBlend::surface(fit, false);
}

SurfacePtr detail::polarBlendPatch(const Body &body, EdgeId id, const Interval &range, double radius,
                                  bool convex, const std::array<std::optional<Vec3>,2> &collapsed,
                                  const std::array<std::optional<Vec3>,2> &centers) {
    const auto &edge = body.edge(id);
    const auto &a = body.face(body.finFace(edge.forward)), &b = body.face(body.finFace(edge.backward));
    const auto curve = detail::blendSectionCurve(edge.curve, edge.range);
    const double scale = std::max(1.,arcLength(*curve,edge.range));
    // La coordinata del meridiano evita i piani normali che si ripiegano
    // vicino ai cambi di convessita'. La regolarita' di entrambi gli offset
    // e' controllata dal solver; il raggio resta costante anche ai collassi.
    SectionSolver solver(curve,a.surface,a.sense,b.surface,b.sense,radius,false,convex,scale,-1.,
                         body.fin(edge.backward).pcurve,.5*(edge.range.lo+edge.range.hi),edge.range,true);
    const double mid = .5*(range.lo+range.hi);
    const auto ua = body.fin(edge.forward).pcurve->point(mid), ub = body.fin(edge.backward).pcurve->point(mid);
    Section seed; seed.x[0] = ua.x(); seed.x[1] = ua.y(); seed.x[2] = ub.x(); seed.x[3] = ub.y();
    for (double factor = 1./1024; factor <= 1.; factor *= 2)
        if (!solver.solve(mid,false,seed,factor*radius))
            throw std::domain_error("raccordo ai poli: raggio eccessivo o offset non regolare");
    EdgeBlend blend(solver,curve,range,true); blend.seed(seed);
    for (int end = 0; end < 2; ++end) if (centers[end]) {
        const double t = end ? range.hi : range.lo;
        const auto qa = projectPoint(*a.surface,*centers[end]), qb = projectPoint(*b.surface,*centers[end]);
        Section boundary = seed;
        boundary.x[0] = qa.u; boundary.x[1] = qa.v; boundary.x[2] = qb.u; boundary.x[3] = qb.v;
        if (!solver.solve(t,false,boundary) || distance(boundary.center,*centers[end]) > kFitTolerance())
            throw std::domain_error("raccordo ai poli: contatto sulla calotta non risolto");
        blend.seed(boundary);
    }
    for (int end = 0; end < 2; ++end) if (collapsed[end]) {
        const double t = end ? range.hi : range.lo, direction = end ? -1. : 1.;
        const double delta = .001*range.length();
        const Section one = blend.section(t+direction*delta), two = blend.section(t+direction*delta/2),
                      three = blend.section(t+direction*delta/4);
        Section limit = three; limit.t = t; limit.residual = 0; limit.noise = 0;
        for (int row = 0; row < 3; ++row) {
            limit.row[row] = {*collapsed[end],1.};
            limit.drow[row] = (1./3)*(one.drow[row]-6.*two.drow[row]+8.*three.drow[row]);
        }
        blend.seed(limit);
    }
    const auto fit = blend.fit();
    // Budget fissato prima della costruzione: il target nominale e' 1e-9,
    // ma la continuazione quasi tangente puo' arrivare alla risoluzione del
    // kernel. Oltre tale budget si rifiuta senza allargare edge o vertici.
    if (fit.error > linearResolution())
        throw std::domain_error("raccordo ai poli: fit oltre la risoluzione geometrica su E"+std::to_string(id.index)+" ("+std::to_string(fit.error)+" mm)");
    const auto result = EdgeBlend::surface(fit,false);
    for (std::size_t k = 1; k < fit.breaks.size(); ++k) {
        const double t = .5*(fit.breaks[k-1]+fit.breaks[k]);
        const auto &section = blend.section(t);
        for (double v : {0.,.25,.5,.75,1.})
            if (std::abs(distance(result->point(t,v),section.center)-radius) > linearResolution())
                throw std::domain_error("raccordo ai poli: raggio non conservato entro la risoluzione geometrica");
    }
    return result;
}

bool hasBlendZeroVertex(const Body &body, const std::vector<EdgeId> &edges) {
    if(edges.size()<4) return false;
    std::set<int> selected;
    for(auto e:edges) {
        if(!body.contains(e)) return false;
        selected.insert(e.index);
    }
    const auto fans=junctionFans(body,selected);
    return std::any_of(fans.begin(),fans.end(),[](const auto &entry){return entry.second.faces.size()>=4;});
}

// In un triedro misto la palla dovrebbe stare insieme dentro e fuori dal
// materiale. Raccorda prima il ramo isolato, poi percorri l'arco generato
// sul terzo appoggio. Ogni associazione deriva dalla storia e dall'incidenza.
std::optional<Body> detail::blendJunctions(const Body &body, const std::vector<EdgeId> &edges, double size,
                                           BodyHistory *history, const BlendProfileSpec *profile, bool propagate) {
    if (edges.size() < 3 || (profile && (profile->rho != 0. || profile->conicRadius != 0.))) return {};
    std::set<int> selected;
    for (auto e : edges) selected.insert(e.index);
    const auto fans = junctionFans(body, selected);
    if (fans.empty()) return {};
    if (profile && profile->saddleRunout && profile->paths.empty()
        && std::none_of(fans.begin(), fans.end(), [](const auto &entry) {
            return entry.second.faces.size() >= 4;
        })) return {};

    struct Bridge { int vertex; EdgeId stem, a, b; };
    std::vector<Bridge> bridges;
    std::set<int> firstIds;
    for (const auto &[id, fan] : fans) if (fan.mixed()) {
        if (fan.faces.size() != 3) continue;
        const auto &pair = fan.convex.size() == 2 ? fan.convex : fan.concave;
        const auto stem = fan.convex.size() == 1 ? fan.convex.front() : fan.concave.front();
        bridges.push_back({id, stem, pair[0], pair[1]});
        firstIds.insert(stem.index);
    }
    if (firstIds.empty()) {
        if (profile && profile->saddleRunout && profile->paths.empty()) {
            BlendProfileSpec constant = *profile;
            for (int id : selected) constant.paths.push_back({{EdgeId(id)}, {size, size}});
            return blendSurfaceChains(body, edges, size, false, nullptr, history, &constant, propagate);
        }
        return blendSurfaceChains(body, edges, size, false, nullptr, history, profile, propagate);
    }
    // Un ramo puo' finire in un'altra giunzione sul fondo della tasca.
    // Completa il primo gruppo per adiacenza fino al prossimo vertice misto.
    std::map<int, std::vector<int>> adjacent;
    for (int id : selected) {
        adjacent[body.edgeStart(EdgeId(id)).index].push_back(id);
        adjacent[body.edgeEnd(EdgeId(id)).index].push_back(id);
    }
    std::vector<int> queue(firstIds.begin(), firstIds.end());
    for (std::size_t i = 0; i < queue.size(); ++i) {
        cancellationPoint();
        const EdgeId e(queue[i]);
        for (auto v : {body.edgeStart(e), body.edgeEnd(e)}) {
            if (const auto it = fans.find(v.index); it != fans.end() && it->second.mixed()) continue;
            for (int id : adjacent[v.index])
                if (firstIds.insert(id).second) queue.push_back(id);
            adjacent[v.index].clear();
        }
    }
    for (const auto &joint : bridges)
        if (firstIds.count(joint.a.index) || firstIds.count(joint.b.index))
            throw std::domain_error("blendEdges: ordine incompatibile tra due giunzioni miste");
    std::vector<EdgeId> first, second;
    BlendProfileSpec firstProfile, secondProfile;
    firstProfile.saddleRunout = secondProfile.saddleRunout = profile && profile->saddleRunout;
    // Le stazioni dei rami superstiti sono riferite alla lunghezza dopo
    // il primo rifilo. Conservare il percorso intero, inclusi verso e nodi.
    std::vector<BlendRadiusPath> laws;
    if (profile) laws = profile->paths;
    if (laws.empty()) for (int id : selected) laws.push_back({{EdgeId(id)}, {size, size}});
    std::map<std::pair<int,int>, double> terminal;
    std::set<int> variable;
    for (const auto &law : laws) {
        const bool early = firstIds.count(law.edges.front().index);
        const auto path = blendPaths(body, law.edges).at(0);
        const auto &head = path.edges.front(), &tail = path.edges.back();
        const auto start = head.reversed ? body.edgeEnd(head.edge) : body.edgeStart(head.edge);
        const auto end = tail.reversed ? body.edgeStart(tail.edge) : body.edgeEnd(tail.edge);
        terminal[{head.edge.index,start.index}] = law.reverse ? law.radii.back() : law.radii.front();
        terminal[{tail.edge.index,end.index}] = law.reverse ? law.radii.front() : law.radii.back();
        const bool varying = std::any_of(law.radii.begin(), law.radii.end(), [&](double r) { return r != law.radii.front(); });
        for (auto e : law.edges) {
            if (bool(firstIds.count(e.index)) != early) return {};
            if (varying) variable.insert(e.index);
        }
        (early ? firstProfile : secondProfile).paths.push_back(law);
    }
    for (const auto &joint : bridges)
        for (auto e : {joint.a, joint.b, joint.stem})
            if (!(terminal[{e.index,joint.vertex}] > linearResolution())) return {};
    for (int id : firstIds) first.emplace_back(id);
    BodyHistory before, after;
    std::set<int> stemEnds;
    for (const auto &joint : bridges)
        if (variable.count(joint.stem.index)) stemEnds.insert(joint.vertex);
    auto mid = stemEnds.empty()
        ? blendSurfaceChains(body, first, size, false, nullptr, &before, &firstProfile, false)
        : blendSurfaceChainsWithGuide(body, first, size, false, nullptr, &before, false, false,
                                      &firstProfile, false, true, false, false, stemEnds);
    if (stemEnds.empty()) checkJunctionObstacles(mid, body);
    std::map<int, EdgeId> mapped;
    constexpr auto edge = EntityKind::Edge;
    for (int id : selected) if (!firstIds.count(id)) {
        const auto inherited = before.descendants(edge, 0, id);
        if (inherited.size() != 1) throw std::domain_error("blendEdges: ramo consumato o diviso nella giunzione mista");
        const auto e = EdgeId(inherited.front());
        mapped.emplace(id, e);
        second.push_back(e);
    }
    for (auto &law : secondProfile.paths)
        for (auto &e : law.edges) e = mapped.at(e.index);
    std::set<int> stationary;
    std::set<int> used;
    for (const auto &joint : bridges) {
        cancellationPoint();
        const auto a = mapped.at(joint.a.index), b = mapped.at(joint.b.index);
        const auto endsAt = [&](EdgeId e, VertexId v) { return mid.edgeStart(e) == v || mid.edgeEnd(e) == v; };
        EdgeId arc;
        bool reverse = false;
        for (int id : before.generated(edge, edge, 0, joint.stem.index)) {
            const EdgeId candidate(id);
            const auto v = mid.edgeStart(candidate), w = mid.edgeEnd(candidate);
            const bool forward = endsAt(a,v) && endsAt(b,w), backward = endsAt(a,w) && endsAt(b,v);
            if (!forward && !backward) continue;
            if (arc.valid() || (forward && backward)) throw std::domain_error("blendEdges: arco di giunzione ambiguo");
            arc = candidate;
            reverse = backward;
        }
        if (!arc.valid() || !used.insert(arc.index).second || blendPaths(mid, {a,arc,b}).size() != 1)
            throw std::domain_error("blendEdges: manca un arco tangente univoco nella giunzione mista");
        const double ra = terminal.at({joint.a.index,joint.vertex}), rb = terminal.at({joint.b.index,joint.vertex});
        if (variable.count(joint.a.index) || variable.count(joint.b.index)) {
            stationary.insert(mid.edgeStart(arc).index);
            stationary.insert(mid.edgeEnd(arc).index);
        }
        second.push_back(arc);
        // Tratti costanti alle estremita' per fare coincidere anche le derivate.
        secondProfile.paths.push_back({{arc}, {ra, ra, rb, rb}, true, reverse});
        before.declareOrigins(edge, arc.index, {{0, EntityKind::Vertex, joint.vertex, HistoryRelation::Generated}});
    }
    auto result = stationary.empty()
        ? blendSurfaceChains(mid, second, size, false, nullptr, history ? &after : nullptr, &secondProfile, false)
        : blendSurfaceChainsWithGuide(mid, second, size, false, nullptr, history ? &after : nullptr, false, false,
                                      &secondProfile, false, true, false, false, stationary);
    if (stationary.empty()) checkJunctionObstacles(result, mid);
    if (history) *history = BodyHistory::compose(before, after, 0);
    return result;
}

static Body blendSurfaceChainsAttempts(const Body &input, const std::vector<EdgeId> &selected, double size, bool chamfer,
                        const std::vector<ChamferSides> *sides, BodyHistory *history, const BlendProfileSpec *profile, bool propagate, bool trackContacts) {
    // Su un coperchio piano con fianchi suddivisi la sezione normale
    // al vecchio spigolo può introdurre un pezzo di passaggio artificiale.
    // La guida intrinseca taglia entrambe le fasce sulla stessa cucitura.
    // La prova ordinaria resta disponibile se la guida non è regolare.
    bool preferGuide = false;
    if (!chamfer && !profile && propagate) for (EdgeId id : selected) {
        if (input.isLaminar(id)) continue;
        const auto &edge = input.edge(id);
        for (FinId use : {edge.forward, edge.backward}) {
            if (input.face(input.finFace(use)).surface->type() != SurfaceType::Plane) continue;
            const auto side = input.finFace(input.otherFin(use));
            if (input.face(side).surface->type() != SurfaceType::BSpline) continue;
            const auto next = input.fin(use).next;
            if (input.isLaminar(input.fin(next).edge)) continue;
            const auto adjacent = input.finFace(input.otherFin(next));
            if (side != adjacent && input.face(adjacent).surface->type() == SurfaceType::BSpline)
                preferGuide = true;
        }
    }
    if (preferGuide) {
        try {
            return blendSurfaceChainsWithGuide(input, selected, size, false, sides, history, true, false, profile, propagate, trackContacts);
        } catch (const std::domain_error &) {}
    }
    try {
        // Una torsione dell'appoggio può invertire la proiezione della calotta.
        // Avvicinare il taglio al solo vertice interessato e ricalcolare le
        // sezioni dalla B-rep originale, senza cambiare la legge del raggio.
        std::map<int, double> reach;
        for (int attempt = 0;; ++attempt) {
            cancellationPoint();
            try {
                return blendSurfaceChainsWithGuide(input, selected, size, chamfer, sides, history, false, false, profile, propagate,
                                                   trackContacts, false, false, {}, reach);
            } catch (const SaddleFitError &err) {
                if (err.vertex < 0 || attempt >= 8) throw;
                double &fraction = reach[err.vertex];
                if (fraction == 0.) fraction = .55;
                else if (fraction > .4) fraction = .32;
                else throw;
            }
        }
    } catch (const std::domain_error &) {
        std::exception_ptr failure = std::current_exception();
        bool guided = false, boundary = false;
        if (!chamfer) for (EdgeId e : selected) {
            if (input.isLaminar(e)) continue;
            const auto a = input.face(input.finFace(input.edge(e).forward)).surface->type();
            const auto b = input.face(input.finFace(input.edge(e).backward)).surface->type();
            guided = guided || (a == SurfaceType::Plane && b == SurfaceType::BSpline) || (b == SurfaceType::Plane && a == SurfaceType::BSpline);
            boundary = boundary || input.edge(e).curve->type() == CurveType::BSpline;
        }
        if (guided && !preferGuide) {
            try {
                return blendSurfaceChainsWithGuide(input, selected, size, chamfer, sides, history, true, false, profile, propagate, trackContacts);
            } catch (const std::domain_error &) {
                failure = std::current_exception();
            }
        }
        // Cuciture tangenti e bordi terminali oltre il vecchio trim:
        // tentativo separato, mantenendo invariati i risultati precedenti.
        if (boundary) {
            try {
                return blendSurfaceChainsWithGuide(input, selected, size, chamfer, sides, history, false, true, profile, propagate, trackContacts);
            } catch (const std::domain_error &) { failure = std::current_exception(); }
            // Evento topologico distinto: un bordo d'estremita' e' consumato
            // e il raccordo raggiunge una quarta faccia. Tentativo atomico,
            // con gli stessi budget delle pezze d'angolo gia' supportate.
            if (!profile) {
                try {
                    return blendSurfaceChainsWithGuide(input, selected, size, chamfer, sides, history, false, true, profile, propagate, trackContacts, true);
                } catch (const std::domain_error &) { failure = std::current_exception(); }
                bool crease = false;
                for (EdgeId id : selected) {
                    const Edge &edge = input.edge(id);
                    for (FinId use : {edge.forward, edge.backward}) if (use.valid()) {
                        const auto *patch = dynamic_cast<const BSplineSurface *>(input.face(input.finFace(use)).surface.get());
                        if (!patch) continue;
                        const auto lines = patch->cachedSharpKnotLines();
                        crease |= !lines->u.empty() || !lines->v.empty();
                    }
                }
                if (crease) try {
                    return blendSurfaceChainsWithGuide(input, selected, size, false, sides, history, false, true,
                                                       nullptr, propagate, trackContacts, false, false, {}, {}, false, true);
                } catch (const std::domain_error &) {
                    // Conserva la diagnosi della costruzione ordinaria.
                }
            }
        }
        std::rethrow_exception(failure);
    }
}

Body blendSurfaceChains(const Body &input, const std::vector<EdgeId> &selected, double size, bool chamfer,
                        const std::vector<ChamferSides> *sides, BodyHistory *history, const BlendProfileSpec *profile, bool propagate) {

    if (history) *history = BodyHistory();
    BodyHistory working;
    BodyHistory *target = history ? &working : nullptr;
    if (!chamfer) {
        try {
            auto result = blendSurfaceChainsAttempts(input, selected, size, chamfer, sides, target, profile, propagate, true);
            if (history) *history = std::move(working);
            return result;
        } catch (const std::domain_error &) {
            // Il nuovo fit puo' cambiare anche il rifilo a valle. Ritentare
            // l'intera operazione precedente, non mescolare pezzi dei tentativi.
        }
    }
    try {
        auto result = blendSurfaceChainsAttempts(input, selected, size, chamfer, sides, target, profile, propagate, false);
        if (history) *history = std::move(working);
        return result;
    } catch (const std::domain_error &) {
        if (chamfer || profile || !input.isSheet() || selected.size() < 2) throw;
        const auto failure = std::current_exception();
        try {
            // Il contatto puo' superare il fianco e continuare sulla pezza
            // tangente adiacente. Ripartire sempre dalla lamina originale.
            auto result = detail::blendTangentBand(input, selected, size, target);
            if (history) {
                completeBlendHistory(result, working);
                *history = std::move(working);
            }
            return result;
        } catch (const std::domain_error &) {
            std::rethrow_exception(failure);
        }
    }
}

Body detail::blendAcrossCorner(const Body &body, const std::vector<EdgeId> &edges, double size, BodyHistory *history) {
    return blendSurfaceChainsWithGuide(body, edges, size, false, nullptr, history, false, false, nullptr, false, true, false,
                                       false, {}, {}, true);
}

Body blendRunouts(const Body &body, const std::vector<EdgeId> &edges, double size, bool chamfer,
                        const std::vector<ChamferSides> *sides, BodyHistory *history) {
    return blendSurfaceChainsWithGuide(body, edges, size, chamfer, sides, history, false, false, nullptr, false, true, false, true);
}

}

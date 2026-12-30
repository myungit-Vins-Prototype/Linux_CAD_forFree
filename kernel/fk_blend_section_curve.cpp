#include "fk_blend_section_curve.h"
#include "fk_bspline.h"
#include "fk_parallel.h"
#include "fk_curve_algo.h"
#include "fk_sheet.h"
#include "fk_precision.h"
#include "fk_blend_model.h"
#include "fk_curve_fit_bounds.h"
#include "fk_nurbs.h"
#include "fk_offset.h"
#include "fk_surface_algo.h"
#include <limits>
#include <stdexcept>
#include <algorithm>
#include <cmath>
#include <exception>
namespace ForgeCad::Kernel::detail {
// Curva dello spigolo per le sezioni. Un edge rifilato da una booleana a
// meno della risoluzione da un nodo della curva tracciata comincia (o finisce)
// con un tratto di Hermite lungo qualche 1e-8: li' la derivata seconda non ha
// significato geometrico e, attraverso il piano normale, fa tornare indietro
// le righe dei contatti. Il tratto si sostituisce con il prolungamento del
// tratto vicino (stesso polinomio, extendBSpline); la curva resta quella del
// B-rep altrove e gli estremi si spostano meno della risoluzione.
static CurvePtr<3> regularSectionCurve(const CurvePtr<3> &curve, const Interval &range) {
    const auto *spline = dynamic_cast<const BSplineCurve<3> *>(curve.get());
    if (!spline)
        return curve;
    double first = range.hi, last = range.lo;
    for (double k : spline->knots())
        if (k > range.lo && k < range.hi)
            first = std::min(first, k), last = std::max(last, k);
    if (!(first < range.hi))
        return curve;
    const bool head = distance(curve->point(range.lo), curve->point(first)) <= linearResolution();
    const bool tail = distance(curve->point(last), curve->point(range.hi)) <= linearResolution();
    if (!head && !tail)
        return curve;
    try {
        BSplineCurve<3> c = spline->clamped();
        const int p = c.degree();
        const auto cut = [&](double k, bool keepRight) {
            c = c.insertKnot(k, p - c.multiplicity(k));
            const std::vector<double> &knots = c.knots();
            const std::size_t s = std::size_t(std::lower_bound(knots.begin(), knots.end(), k) - knots.begin());
            std::vector<double> newKnots;
            std::vector<Vec3> poles;
            std::vector<double> weights;
            if (keepRight) {
                newKnots.push_back(k);
                newKnots.insert(newKnots.end(), knots.begin() + std::ptrdiff_t(s), knots.end());
                for (int i = int(s) - 1; i < c.poleCount(); ++i) {
                    poles.push_back(c.poles()[std::size_t(i)]);
                    if (c.isRational())
                        weights.push_back(c.weight(i));
                }
            } else {
                newKnots.assign(knots.begin(), knots.begin() + std::ptrdiff_t(s + std::size_t(p)));
                newKnots.push_back(k);
                for (int i = 0; i < int(s); ++i) {
                    poles.push_back(c.poles()[std::size_t(i)]);
                    if (c.isRational())
                        weights.push_back(c.weight(i));
                }
            }
            c = BSplineCurve<3>(p, newKnots, poles, weights);
        };
        if (head)
            cut(first, true);
        if (tail && last > first)
            cut(last, false);
        const auto regular = std::make_shared<BSplineCurve<3>>(extendBSpline(c, range.lo, range.hi));
        if (distance(regular->point(range.lo), curve->point(range.lo)) > linearResolution() ||
            distance(regular->point(range.hi), curve->point(range.hi)) > linearResolution())
            return curve;
        return regular;
    } catch (const std::exception &) {
        return curve;
    }
}

CurvePtr<3> blendSectionCurve(const CurvePtr<3> &input, const Interval &range, double reach) {
    const auto curve = regularSectionCurve(input, range);
    const auto *spline = dynamic_cast<const BSplineCurve<3> *>(curve.get());
    if (!spline || !(reach > 0.0))
        return curve;
    const double leftSpeed = norm(curve->derivative(range.lo));
    const double rightSpeed = norm(curve->derivative(range.hi));
    if (!(leftSpeed > 0.0 && rightSpeed > 0.0))
        return curve;
    try {
        // Stessi polinomi su un intervallo piu' ampio: evita la cancellazione
        // dell'estrapolazione su campate terminali di pochi ULP. Non e' un fit.
        return std::make_shared<BSplineCurve<3>>(extendBSpline(*spline, range.lo - reach / leftSpeed, range.hi + reach / rightSpeed));
    } catch (const std::domain_error &) {
        // Un prolungamento razionale puo' attraversare un polo: il percorso
        // precedente conserva il proprio dominio e i controlli di validita'.
        return curve;
    }
}


namespace {
// A cubic witness is auxiliary only: neither the original edge nor the
// emitted curve is replaced. Both oracles own ORIGINAL coefficient snapshots.
// Their outward sum bounds the actual curve/carrier residual by the triangle
// inequality, independently of how the witness was sampled for construction.
double outwardSum(double a, double b) {
    if (!std::isfinite(a) || !std::isfinite(b) || a < 0.0 || b < 0.0)
        return std::numeric_limits<double>::infinity();
    return std::nextafter(a + b, std::numeric_limits<double>::infinity());
}
// Due catene di Bezier C0 possono avere code diverse ma coincidere
// esattamente sul tratto interno. Richiedere i nodi ripetuti p volte
// isola i poli usati su [lo,hi], inclusi i due estremi condivisi.
bool identicalArc(const BSplineCurve<3> &a, const BSplineCurve<3> &b, const Interval &range) {
    const int p = a.degree();
    if (p < 1 || p != b.degree() || !a.isClamped() || !b.isClamped()) return false;
    const auto block = [&](const BSplineCurve<3> &c, int &first, int &last) {
        const auto &k = c.knots();
        const auto lo = std::equal_range(k.begin(), k.end(), range.lo);
        const auto hi = std::equal_range(k.begin(), k.end(), range.hi);
        if (lo.second - lo.first != p + (range.lo == c.domain().lo)
            || hi.second - hi.first != p + (range.hi == c.domain().hi)) return false;
        first = int(lo.second - k.begin()) - 1 - p;
        last = int(hi.first - k.begin()) - 1;
        return first >= 0 && last < c.poleCount() && last >= first + p;
    };
    int i, j, m, n;
    if (!block(a, i, j) || !block(b, m, n) || j - i != n - m) return false;
    for (; i <= j; ++i, ++m) {
        if (a.knots()[i + p] != b.knots()[m + p] || a.weight(i) != b.weight(m)) return false;
        for (int d = 0; d < 3; ++d)
            if (a.poles()[i][d] != b.poles()[m][d]) return false;
    }
    return true;
}

void requireCurveAgreement(const CurvePtr<3> &actual, const CurvePtr<3> &original,
                           const Interval &range, double budget) {
    const auto *ca = dynamic_cast<const BSplineCurve<3> *>(actual.get());
    const auto *cb = dynamic_cast<const BSplineCurve<3> *>(original.get());
    if (ca && cb && !ca->isPeriodic() && !cb->isPeriodic()
        && range.lo >= cb->domain().lo && range.hi <= cb->domain().hi) {
        const auto &k = cb->knots();
        const auto first = std::lower_bound(k.begin(), k.end(), range.lo);
        const auto end = std::upper_bound(k.begin(), k.end(), range.hi);
        if (first < end && *first < end[-1] && identicalArc(*ca, *cb, {*first, end[-1]})) {
            if (range.lo < *first) requireCurveAgreement(actual, original, {range.lo, *first}, budget);
            if (end[-1] < range.hi) requireCurveAgreement(actual, original, {end[-1], range.hi}, budget);
            return;
        }
    }
    const auto a = curvePositionErrorBound({{actual, range, range, false}});
    const auto b = curvePositionErrorBound({{original, range, range, false}});
    if (!a || !b) throw std::domain_error("blendEdges: preservazione del parametro non certificabile");
    // Una rifilatura può lasciare solo pochi valori rappresentabili
    // dopo l'ultimo nodo. Lì la derivata numerica della cubica ausiliaria
    // è instabile. Provare una cubica costante: la corda breve abilita
    // solo il tentativo. I due limiti continui coprono l'intero intervallo
    // nel parametro originale, inclusi eventuali ritorni fra gli estremi.
    const Vec3 anchor = original->point(range.lo);
    if (distance(anchor, original->point(range.hi)) <= budget) {
        const std::array<Vec3, 4> constant{anchor, anchor, anchor, anchor};
        if (outwardSum(a(range, constant), b(range, constant)) <= budget) return;
    }
    auto breaks = actual->breakpoints(range);
    const auto extra = original->breakpoints(range);
    breaks.insert(breaks.end(), extra.begin(), extra.end());
    fitCurveCertified([&](double t) { return 0.5 * actual->point(t) + 0.5 * original->point(t); }, range, breaks,
                      budget, [&](const Interval &span, const std::array<Vec3, 4> &poles) {
                          return outwardSum(a(span, poles), b(span, poles));
                      });
}
void requireBoundaryComposition(const CurvePtr<3> &curve, const SurfacePtr &surface, const CurvePtr<2> &pcurve,
                                const Interval &range, double budget) {
    const auto position = curvePositionErrorBound({{curve, range, range, false}});
    const auto composition = surfaceCompositionErrorBound(surface, pcurve, range);
    if (!position || !composition.bound)
        throw std::domain_error("blendEdges: composizione della frontiera ISO non certificabile");
    auto breaks = curve->breakpoints(range);
    breaks.insert(breaks.end(), composition.breaks.begin(), composition.breaks.end());
    fitCurveCertified([&](double t) {
        const Vec2 uv = pcurve->point(t);
        return 0.5 * curve->point(t) + 0.5 * surface->point(uv.x(), uv.y());
    }, range, breaks, budget, [&](const Interval &span, const std::array<Vec3, 4> &poles) {
        return outwardSum(position(span, poles), composition.bound(span, poles));
    });
}
// Retain the original two poles and their original knot interval. Generated
// exterior spans get their own anchors; no rounded global slope/intercept is
// substituted for the original map. Providers later read these actual poles.
CurvePtr<2> extendedIsoMap(const CurvePtr<2> &input, const Interval &window) {
    const Curve<2> *basis = input.get();
    while (basis && basis->type() == CurveType::Trimmed)
        basis = static_cast<const TrimmedCurve<2> *>(basis)->basis().get();
    if (!basis) throw std::domain_error("blendEdges: mappa ISO mancante");
    if (basis->type() == CurveType::Line) {
        const auto &line = static_cast<const Line<2> &>(*basis);
        const Vec2 d = line.direction();
        if ((d.x() == 0.0) == (d.y() == 0.0)) return {};
        return std::make_shared<Line<2>>(line);
    }
    const auto *s = dynamic_cast<const BSplineCurve<2> *>(basis);
    if (!s || s->degree() != 1 || s->poleCount() != 2 || !s->isClamped() || s->weight(0) != s->weight(1)) return {};
    const auto &p = s->poles();
    if ((p[0].x() == p[1].x()) == (p[0].y() == p[1].y())) return {};
    const Interval anchor = s->domain();
    std::vector<Vec2> poles;
    std::vector<double> knots;
    if (window.lo < anchor.lo) {
        poles.push_back(s->point(window.lo));
        knots = {window.lo, window.lo, anchor.lo};
    } else knots = {anchor.lo, anchor.lo};
    poles.push_back(p[0]); poles.push_back(p[1]);
    if (window.hi > anchor.hi) {
        knots.push_back(anchor.hi);
        poles.push_back(s->point(window.hi));
        knots.push_back(window.hi); knots.push_back(window.hi);
    } else { knots.push_back(anchor.hi); knots.push_back(anchor.hi); }
    return std::make_shared<BSplineCurve<2>>(1, knots, poles);
}
// Homogeneous degree elevation with ONE common scale per Bezier piece.
// Unlike standardBezierPieces this never applies a Moebius parameter change.
CurvePtr<3> concatenateBoundary(const std::vector<CurvePtr<3>> &curves,
                               const std::vector<Interval> &ranges, std::size_t originalPiece) {
    int degree = 3;
    for (const auto &curve : curves) {
        const auto *s = dynamic_cast<const BSplineCurve<3> *>(curve.get());
        if (!s) throw std::domain_error("blendEdges: frontiera non B-spline");
        degree = std::max(degree, s->degree());
    }
    std::vector<Vec3> poles;
    std::vector<double> weights, knots;
    double previousWeight = 1.0;
    std::size_t visits = 0;
    for (std::size_t k = 0; k < curves.size(); ++k) {
        for (const auto &segment : rationalBezierPieces(*curves[k], ranges[k])) {
            cancellationPoint();
            if (++visits > 100000 || poles.size() + std::size_t(degree + 1) > 2000000)
                throw std::domain_error("blendEdges: budget concatenazione frontiera esaurito");
            std::vector<Vec3> hp;
            std::vector<double> hw;
            for (int i = 0; i <= segment.degree(); ++i) {
                hw.push_back(segment.weight(i));
                hp.push_back(segment.weight(i) * segment.poles()[std::size_t(i)]);
            }
            for (int p = segment.degree(); p < degree; ++p) {
                std::vector<Vec3> np(std::size_t(p + 2));
                std::vector<double> nw(std::size_t(p + 2));
                for (int i = 0; i <= p + 1; ++i) {
                    const double a = double(i) / double(p + 1);
                    if (i) { np[std::size_t(i)] += a * hp[std::size_t(i - 1)]; nw[std::size_t(i)] += a * hw[std::size_t(i - 1)]; }
                    if (i <= p) { np[std::size_t(i)] += (1.0 - a) * hp[std::size_t(i)]; nw[std::size_t(i)] += (1.0 - a) * hw[std::size_t(i)]; }
                }
                hp = std::move(np); hw = std::move(nw);
            }
            const double factor = poles.empty() ? 1.0 : previousWeight / hw.front();
            if (!std::isfinite(factor) || !(factor > 0.0))
                throw std::domain_error("blendEdges: pesi della frontiera non risolti");
            if (poles.empty()) knots.assign(std::size_t(degree + 1), segment.domain().lo);
            // Preserve the source endpoint at the head seam. The actual
            // resulting exterior polynomial is then checked on both carriers.
            if (!poles.empty() && k == originalPiece && ranges[k].lo == segment.domain().lo)
                poles.back() = segment.poles().front();
            for (int i = poles.empty() ? 0 : 1; i <= degree; ++i) {
                poles.push_back(hp[std::size_t(i)] / hw[std::size_t(i)]);
                weights.push_back(factor * hw[std::size_t(i)]);
            }
            previousWeight = weights.back();
            knots.insert(knots.end(), std::size_t(degree), segment.domain().hi);
        }
    }
    knots.push_back(ranges.back().hi);
    return std::make_shared<BSplineCurve<3>>(degree, knots, poles, weights);
}
} // namespace

BlendBoundaryGuide blendBoundaryIsoGuide(const CurvePtr<3> &original,
    const std::array<CurvePtr<2>, 2> &pcurves, const std::array<SurfacePtr, 2> &supports,
    const Interval &originalRange, const Interval &window, double fitTolerance, double budget) {
    cancellationPoint();
    if (!original || !originalRange.isFinite() || !(originalRange.lo < originalRange.hi) || !window.isFinite()
        || window.lo > originalRange.lo || window.hi < originalRange.hi || !std::isfinite(window.length())
        || !std::isfinite(fitTolerance) || !(fitTolerance > 0.0) || !std::isfinite(budget) || !(budget > 0.0))
        throw std::domain_error("blendEdges: contratto della guida ISO non valido");
    BlendBoundaryGuide guide;
    for (int side = 0; side < 2; ++side) {
        if (!pcurves[side]) throw std::domain_error("blendEdges: mappa originale della frontiera assente");
        const Interval natural = pcurves[side]->domain();
        if (originalRange.lo < natural.lo || originalRange.hi > natural.hi)
            throw std::domain_error("blendEdges: parametro della frontiera fuori dalla mappa originale");
        guide.pcurves[side] = extendedIsoMap(pcurves[side], window);
        if (!guide.pcurves[side] || !supports[side] || supports[side]->type() != SurfaceType::BSpline) return {};
    }
    // Only after all families are recognized may any proof be attempted.
    // Failures below are terminal for this branch.
    const auto data = surfaceCompositionErrorBound(supports[0], guide.pcurves[0], window);
    const auto other = surfaceCompositionErrorBound(supports[1], guide.pcurves[1], window);
    if (!data.bound || !other.bound) return {};
    for (int side = 0; side < 2; ++side)
        requireBoundaryComposition(original, supports[side], guide.pcurves[side], originalRange, budget);
    auto breaks = data.breaks;
    breaks.insert(breaks.end(), other.breaks.begin(), other.breaks.end());
    breaks.push_back(originalRange.lo); breaks.push_back(originalRange.hi);
    guide.curve = fitCurveCertified([&](double t) {
        const Vec2 uv = guide.pcurves[0]->point(t);
        return supports[0]->point(uv.x(), uv.y());
    }, window, breaks, std::min(fitTolerance, 0.25 * budget), data.bound);
    for (int side = 0; side < 2; ++side)
        requireBoundaryComposition(guide.curve, supports[side], guide.pcurves[side], window, budget);
    guide.budget = budget;
    return guide;
}



namespace {
template <int N> bool solveLinear(double (&a)[N][N], double (&b)[N]) {
    for (int col = 0; col < N; ++col) {
        int pivot = col;
        for (int row = col + 1; row < N; ++row)
            if (std::fabs(a[row][col]) > std::fabs(a[pivot][col]))
                pivot = row;
        if (!(std::fabs(a[pivot][col]) > 0.0))
            return false;
        if (pivot != col) {
            for (int k = 0; k < N; ++k)
                std::swap(a[col][k], a[pivot][k]);
            std::swap(b[col], b[pivot]);
        }
        for (int row = col + 1; row < N; ++row) {
            const double f = a[row][col] / a[col][col];
            for (int k = col; k < N; ++k)
                a[row][k] -= f * a[col][k];
            b[row] -= f * b[col];
        }
    }
    for (int row = N - 1; row >= 0; --row) {
        double s = b[row];
        for (int k = row + 1; k < N; ++k)
            s -= a[row][k] * b[k];
        b[row] = s / a[row][row];
    }
    return true;
}

}

static CurvePtr<3> sampledBoundaryIsoGuide(const Body &body, EdgeId id, const std::array<SurfacePtr, 2> &supports) {
    const Edge &edge = body.edge(id);
    const FinId fins[2] = {edge.forward, edge.backward};
    for (int side = 0; side < 2; ++side) {
        if (supports[side]->type() != SurfaceType::BSpline) continue;
        const auto pc = body.fin(fins[side]).pcurve;
        const double middle = 0.5 * (edge.range.lo + edge.range.hi);
        const Vec2 uv = pc->point(middle), d = pc->derivative(middle);
        const int varying = std::fabs(d.x()) >= std::fabs(d.y()) ? 0 : 1;
        const int fixed = 1 - varying;
        const double slope = d[varying], offset = uv[varying] - slope * middle;
        if (!(std::fabs(slope) > 0.0)) continue;
        bool affine = true;
        for (int i = 0; i <= 32; ++i) {
            const double t = edge.range.lo + edge.range.length() * i / 32.0;
            const Vec2 p = pc->point(t);
            if (std::fabs(p[fixed] - uv[fixed]) > 1e-10 || std::fabs(p[varying] - (offset + slope * t)) > 1e-10) affine = false;
        }
        if (!affine) continue;
        const auto iso = varying == 0 ? supports[side]->vIso(uv.y()) : supports[side]->uIso(uv.x());
        const auto *spline = dynamic_cast<const BSplineCurve<3> *>(iso.get());
        if (!spline) continue;
        std::vector<double> knots = spline->knots(), weights = spline->weights();
        std::vector<Vec3> poles = spline->poles();
        for (double &k : knots) k = (k - offset) / slope;
        if (slope < 0.0) {
            std::reverse(knots.begin(), knots.end());
            std::reverse(poles.begin(), poles.end());
            std::reverse(weights.begin(), weights.end());
        }
        auto candidate = std::make_shared<BSplineCurve<3>>(spline->degree(), knots, poles, weights);
        bool agrees = true;
        for (int i = 0; i <= 32; ++i) {
            const double t = edge.range.lo + edge.range.length() * i / 32.0;
            if (distance(candidate->point(t), edge.curve->point(t)) > std::max(2 * scaledAccuracy(1e-9), 2 * edge.tolerance)) agrees = false;
        }
        if (agrees) return candidate;
    }
    return {};
}

namespace {
struct BoundaryPlan {
    CurvePtr<3> curve;
    std::array<SurfacePtr, 2> supports;
    double tolerance = 0.;
    std::vector<BlendBoundaryUse> certificates;
};

BoundaryPlan planBoundary(const Body &body, const BlendModel &model, EdgeId id, const Interval &window,
                          bool tangentSeams, const std::vector<BlendBoundaryUse> &certificates, bool probe = false) {
    cancellationPoint();
    const Edge &edge = body.edge(id);
    if (!edge.curve || !edge.range.isFinite() || !(edge.range.lo < edge.range.hi)
        || !window.isFinite() || !std::isfinite(window.length())
        || window.lo > edge.range.lo || window.hi < edge.range.hi
        || !std::isfinite(edge.tolerance) || edge.tolerance < 0.0
        || !edge.forward.valid() || !edge.backward.valid())
        throw std::domain_error("blendEdges: dati della frontiera da prolungare non validi");
    const auto validTolerance = [](double value) { return std::isfinite(value) && value >= 0.0; };
    if (!validTolerance(body.vertex(body.edgeStart(id)).tolerance)
        || !validTolerance(body.vertex(body.edgeEnd(id)).tolerance)
        || !validTolerance(body.fin(edge.forward).pcurveTolerance)
        || !validTolerance(body.fin(edge.backward).pcurveTolerance))
        throw std::domain_error("blendEdges: budget sorgente della frontiera non valido");
    // Validate planned provenance before any commit to body or model.
    (void)model.edges.at(std::size_t(model.edgeIndex.at(id.index)));
    for (FinId fin : {edge.forward, edge.backward})
        (void)model.faces.at(std::size_t(model.faceIndex.at(body.finFace(fin).index)));
    const CurvePtr<3> original = edge.curve;
    const CurvePtr<3> predictor = detail::blendSectionCurve(original, edge.range);
    const FinId fins[2] = {edge.forward, edge.backward};
    std::array<SurfacePtr, 2> supports;
    std::array<CurvePtr<2>, 2> originalUV;
    for (int side = 0; side < 2; ++side) {
        const Face &face = body.face(body.finFace(fins[side]));
        const auto pc = body.fin(fins[side]).pcurve;
        if (!pc) throw std::domain_error("blendEdges: SP-curve mancante nel prolungamento del bordo");
        supports[side] = face.surface;
        originalUV[side] = pc;
        if (face.surface->type() != SurfaceType::BSpline) continue;
        const Interval oldU = face.surface->uDomain(), oldV = face.surface->vDomain();
        Interval u = oldU, v = oldV;
        for (int sample = 0; sample <= 32; ++sample) {
            const double t = window.lo + window.length() * sample / 32.0;
            const double end = std::clamp(t, edge.range.lo, edge.range.hi);
            const Vec2 uv = pc->point(end) + (t - end) * pc->derivative(end);
            u.lo = std::min(u.lo, uv.x()); u.hi = std::max(u.hi, uv.x());
            v.lo = std::min(v.lo, uv.y()); v.hi = std::max(v.hi, uv.y());
        }
        // Existing polynomial carrier extension, with refinement margin.
        // The continuous certificate below covers the actual edge/fin uses;
        // it is not a runtime preservation proof on the whole old UV rectangle.
        if (u.lo < oldU.lo) u.lo -= 0.05 * oldU.length();
        if (u.hi > oldU.hi) u.hi += 0.05 * oldU.length();
        if (v.lo < oldV.lo) v.lo -= 0.05 * oldV.length();
        if (v.hi > oldV.hi) v.hi += 0.05 * oldV.length();
        if (u.lo != oldU.lo || u.hi != oldU.hi || v.lo != oldV.lo || v.hi != oldV.hi)
            supports[side] = std::make_shared<BSplineSurface>(
                extendBSplineSurface(static_cast<const BSplineSurface &>(*face.surface), u, v));
    }
    // This physical cap is fixed before constructing any extension. The
    // recognized branch never increases the source edge tolerance.
    const double budget = std::max(2 * scaledAccuracy(1e-9), edge.tolerance);
    const BlendBoundaryGuide certified = tangentSeams ? blendBoundaryIsoGuide(original, originalUV, supports,
        edge.range, window, scaledAccuracy(1e-9), budget) : BlendBoundaryGuide{};
    // Unsupported compositions retain the historical sampled branch; a
    // failed recognized proof has already thrown and cannot arrive here.
    const CurvePtr<3> isoGuide = certified.curve ? certified.curve
        : tangentSeams ? sampledBoundaryIsoGuide(body, id, supports) : CurvePtr<3>();
    if (probe && isoGuide) return {};
    double extensionDeviation = 0.0;
    const auto extension = [&](const Interval &range, bool head) -> CurvePtr<3> {
        if (certified.curve) return certified.curve;
        if (isoGuide) {
            double worst = 0.0;
            const auto breaks = isoGuide->breakpoints(range);
            for (std::size_t k = 1; k < breaks.size(); ++k)
                for (double fraction : {0.0, 0.25, 0.5, 0.75, 1.0}) {
                    const Vec3 p = isoGuide->point(breaks[k - 1] + fraction * (breaks[k] - breaks[k - 1]));
                    for (int side = 0; side < 2; ++side) worst = std::max(worst, projectPoint(*supports[side], p).distance);
                }
            if (worst > std::max(2 * scaledAccuracy(1e-9), edge.tolerance))
                throw std::domain_error("blendEdges: il prolungamento della cucitura tangente supera il supporto entro tolleranza");
            extensionDeviation = std::max(extensionDeviation, worst);
            return isoGuide;
        }
        const double endpoint = head ? edge.range.lo : edge.range.hi;
        Vec3 jet[2];
        if (head)
            predictor->evaluate(endpoint, 1, jet);
        else
            predictor->evaluateLeft(endpoint, 1, jet);
        const Vec3 origin = original->point(endpoint), tangent = normalized(jet[1]), velocity = jet[1];
        Vec2 uv[2][2];
        for (int side = 0; side < 2; ++side) {
            const auto pc = body.fin(fins[side]).pcurve;
            if (head)
                pc->evaluate(endpoint, 1, uv[side]);
            else
                pc->evaluateLeft(endpoint, 1, uv[side]);
        }
        const auto continuation = [&](double t) {
            const double dt = t - endpoint;
            const Vec3 anchor = origin + dt * velocity;
            const Vec2 pa = uv[0][0] + dt * uv[0][1], pb = uv[1][0] + dt * uv[1][1];
            double x[4] = {pa.x(), pa.y(), pb.x(), pb.y()};
            for (int iteration = 0; iteration < 30; ++iteration) {
                cancellationPoint();
                Vec3 a[4], b[4];
                supports[0]->evaluate(x[0], x[1], 1, a);
                supports[1]->evaluate(x[2], x[3], 1, b);
                const Vec3 f = a[0] - b[0];
                const double plane = dot(a[0] - anchor, tangent);
                if (norm(f) < 1e-11 && std::fabs(plane) < 1e-11) return 0.5 * (a[0] + b[0]);
                const Vec3 c[4] = {a[Surface::derivativeIndex(1, 0, 1)], a[Surface::derivativeIndex(0, 1, 1)],
                                   -b[Surface::derivativeIndex(1, 0, 1)], -b[Surface::derivativeIndex(0, 1, 1)]};
                double J[4][4] = {{c[0].x(), c[1].x(), c[2].x(), c[3].x()},
                                  {c[0].y(), c[1].y(), c[2].y(), c[3].y()},
                                  {c[0].z(), c[1].z(), c[2].z(), c[3].z()},
                                  {dot(c[0], tangent), dot(c[1], tangent), 0.0, 0.0}};
                double r[4] = {-f.x(), -f.y(), -f.z(), -plane};
                if (!solveLinear<4>(J, r)) break;
                for (int k = 0; k < 4; ++k) x[k] += r[k];
            }
            throw std::domain_error("blendEdges: prolungamento dell'intersezione non convergente");
        };
        if (probe) {
            continuation(head ? range.lo : range.hi);
            return {};
        }
        return fitCurve(continuation, range, {}, scaledAccuracy(1e-9));
    };
    std::vector<CurvePtr<3>> curves;
    std::vector<Interval> ranges;
    if (window.lo < edge.range.lo) {
        ranges.push_back({window.lo, edge.range.lo});
        curves.push_back(extension(ranges.back(), true));
    }
    curves.push_back(original);
    ranges.push_back(edge.range);
    if (window.hi > edge.range.hi) {
        ranges.push_back({edge.range.hi, window.hi});
        curves.push_back(extension(ranges.back(), false));
    }
    if (probe) return {};
    const std::size_t originalPiece = window.lo < edge.range.lo ? 1 : 0;
    const auto expanded = concatenateBoundary(curves, ranges, originalPiece);
    requireCurveAgreement(expanded, original, edge.range, budget);
    if (certified.curve)
        for (int side = 0; side < 2; ++side)
            requireBoundaryComposition(expanded, supports[side], certified.pcurves[side], window, budget);
    // Prepare provenance storage before mutating either representation.
    const int modelEdge = model.edgeIndex.at(id.index);
    auto nextCertificates = certificates;
    if (certified.curve) {
        const double vertexBudget = std::max({linearResolution(), edge.tolerance,
            body.vertex(body.edgeStart(id)).tolerance, body.vertex(body.edgeEnd(id)).tolerance});
        for (int side = 0; side < 2; ++side) {
            const int face = model.faceIndex.at(body.finFace(fins[side]).index);
            nextCertificates.erase(std::remove_if(nextCertificates.begin(), nextCertificates.end(), [&](const BlendBoundaryUse &use) {
                return use.edge == modelEdge && use.face == face;
            }), nextCertificates.end());
            nextCertificates.push_back({modelEdge, face, expanded, supports[side], certified.pcurves[side], window,
                                       budget, edge.tolerance, vertexBudget});
        }
    }
    return {expanded, supports, certified.curve ? edge.tolerance : std::max(edge.tolerance, 2 * extensionDeviation),
            std::move(nextCertificates)};
}

void commitBoundary(Body &body, BlendModel &model, EdgeId id, BoundaryPlan plan,
                    std::vector<BlendBoundaryUse> &certificates) {
    const auto &edge = body.edge(id);
    const FinId fins[] = {edge.forward, edge.backward};
    const int modelEdge = model.edgeIndex.at(id.index);
    body.edge(id).curve = plan.curve;
    body.edge(id).tolerance = plan.tolerance;
    model.edges[std::size_t(modelEdge)].curve = plan.curve;
    model.edges[std::size_t(modelEdge)].tolerance = body.edge(id).tolerance;
    for (int side = 0; side < 2; ++side) {
        const FaceId face = body.finFace(fins[side]);
        body.face(face).surface = plan.supports[side];
        model.faces[std::size_t(model.faceIndex.at(face.index))].surface = plan.supports[side];
    }
    certificates.swap(plan.certificates);
    for (auto &face : model.faces)
        for (auto &loop : face.loops)
            for (auto &fin : loop)
                if (fin.edge == modelEdge) { fin.pcurve.reset(); fin.pcurveTolerance = 0.0; }
}


}

void extendBlendBoundary(Body &body, BlendModel &model, EdgeId id, const Interval &window, bool tangentSeams, std::vector<BlendBoundaryUse> &certificates) {
    commitBoundary(body, model, id, planBoundary(body, model, id, window, tangentSeams, certificates), certificates);
}

// La finestra richiesta e' preventiva (5 volte il raggio), non il tratto
// effettivamente usato dalla chiusura. Un polo razionale o la fine del
// supporto lontano dal contatto non devono far fallire tutto il raccordo.
// Cerca la continuazione valida piu' lunga nella finestra, senza cambiare
// appoggi/tolleranze dopo un tentativo fallito. La chiusura finale deve
// comunque raggiungere il bordo costruito e superare tutti i controlli.
Interval extendBoundaryWindow(Body &body, BlendModel &model, EdgeId id, const Interval &requested,
                              std::vector<BlendBoundaryUse> &certificates) {
    const Interval original = body.edge(id).range;
    const auto window = [&](double f) {
        return Interval{original.lo + f * (requested.lo - original.lo), original.hi + f * (requested.hi - original.hi)};
    };
    try {
        auto plan = planBoundary(body, model, id, window(1.), true, certificates);
        commitBoundary(body, model, id, std::move(plan), certificates);
        return window(1.);
    } catch (const std::domain_error &) {}

    const auto search = [](const auto &accept) {
        double low = 0.;
        for (int attempt = 1; attempt <= 16; ++attempt) {
            const double f = std::ldexp(1., -attempt);
            if (accept(f)) { low = f; break; }
        }
        if (!low) return 0.;
        double high = 2. * low;
        for (int i = 0; i < 12; ++i) {
            const double mid = .5 * (low + high);
            if (accept(mid)) low = mid;
            else high = mid;
        }
        return low;
    };

    // Il solo estremo predice quali frazioni provare in parallelo. Ogni
    // decisione viene poi ripetuta con il fit e le certificazioni complete.
    // Una previsione errata riprende la bisezione esatta al primo bivio.
    struct Trial {
        double fraction;
        BoundaryPlan plan;
        std::exception_ptr error;
    };
    std::vector<Trial> trials;
    if (!parallelDepth && threadCount(0) > 1) {
        search([&](double f) {
            trials.push_back({f, {}, {}});
            try {
                planBoundary(body, model, id, window(f), true, certificates, true);
                return true;
            } catch (const std::domain_error &) { return false; }
        });
        parallelFor(trials.size(), std::min(8u, threadCount(0)), [&](std::size_t i) {
            auto &trial = trials[i];
            try {
                trial.plan = planBoundary(body, model, id, window(trial.fraction), true, certificates);
            } catch (const OperationCancelled &) { throw; }
            catch (...) { trial.error = std::current_exception(); }
        });
    }
    BoundaryPlan best;
    std::size_t next = 0;
    const double fraction = search([&](double f) {
        try {
            if (next < trials.size() && trials[next].fraction == f) {
                auto &trial = trials[next++];
                if (trial.error) std::rethrow_exception(trial.error);
                best = std::move(trial.plan);
            } else {
                best = planBoundary(body, model, id, window(f), true, certificates);
            }
            return true;
        } catch (const std::domain_error &) { return false; }
    });
    cancellationPoint();
    if (!fraction) return original;
    commitBoundary(body, model, id, std::move(best), certificates);
    return window(fraction);
}

} // namespace ForgeCad::Kernel::detail

namespace ForgeCad::Kernel::detail {
void installBlendBoundaryCertificates(BlendModel &model, std::vector<BlendBoundaryUse> &plans) {
    // Explicitly consumed edges no longer have an output fin obligation.
    plans.erase(std::remove_if(plans.begin(), plans.end(), [&](const BlendBoundaryUse &plan) {
        return !model.edgeAlive.at(std::size_t(plan.edge));
    }), plans.end());
    for (auto &plan : plans) {
        cancellationPoint();
        const auto &edge = model.edges.at(std::size_t(plan.edge));
        auto &face = model.faces.at(std::size_t(plan.face));
        if (edge.curve != plan.curve || edge.tolerance != plan.edgeTolerance
            || !edge.range.isFinite() || !(edge.range.lo < edge.range.hi)
            || edge.range.lo < plan.window.lo || edge.range.hi > plan.window.hi)
            throw std::domain_error("blendEdges: parametro o budget della frontiera pianificata modificato");
        // A later extension of this same source face may enlarge its carrier.
        // Its face index is explicit provenance; prove the final carrier anew.
        requireBoundaryComposition(edge.curve, face.surface, plan.pcurve, edge.range, plan.budget);
        plan.surface = face.surface;
        int uses = 0;
        for (auto &loop : face.loops) for (auto &fin : loop) if (fin.edge == plan.edge) {
            fin.pcurve = plan.pcurve;
            fin.pcurveTolerance = plan.budget;
            ++uses;
        }
        if (uses != 1)
            throw std::domain_error("blendEdges: incidenza della frontiera pianificata persa o ambigua");
    }
}
void requireEmittedBlendBoundaries(const Body &body, const std::vector<BlendBoundaryUse> &plans) {
    for (const auto &plan : plans) {
        cancellationPoint();
        // BlendModel::build preserves face order (the same map used by its
        // declared face history). Shared carrier pointers are therefore not
        // ambiguous: this ordinal is construction provenance, never proximity.
        const auto faces = body.faces();
        if (plan.face < 0 || std::size_t(plan.face) >= faces.size())
            throw std::domain_error("blendEdges: faccia della frontiera emessa non presente");
        const FaceId face = faces[std::size_t(plan.face)];
        if (body.face(face).surface != plan.surface)
            throw std::domain_error("blendEdges: supporto della frontiera emessa modificato");
        int uses = 0;
        for (LoopId loop : body.face(face).loops)
            for (FinId id : body.loopFins(loop)) {
                const Fin &fin = body.fin(id);
                const Edge &edge = body.edge(fin.edge);
                if (edge.curve != plan.curve) continue;
                if (fin.pcurve != plan.pcurve || fin.pcurveTolerance != plan.budget || edge.tolerance != plan.edgeTolerance
                    || !edge.range.isFinite() || !(edge.range.lo < edge.range.hi)
                    || edge.range.lo < plan.window.lo || edge.range.hi > plan.window.hi)
                    throw std::domain_error("blendEdges: contratto della frontiera emessa modificato");
                requireBoundaryComposition(edge.curve, body.face(face).surface, fin.pcurve, edge.range, plan.budget);
                for (const auto &end : {std::make_pair(body.edgeStart(fin.edge), edge.range.lo),
                                       std::make_pair(body.edgeEnd(fin.edge), edge.range.hi)}) {
                    const Vertex &vertex = body.vertex(end.first);
                    if (!isFinite(vertex.point) || !std::isfinite(vertex.tolerance) || vertex.tolerance < 0.0
                        || vertex.tolerance > plan.vertexBudget
                        || distance(vertex.point, edge.curve->point(end.second)) > plan.vertexBudget)
                        throw std::domain_error("blendEdges: estremo della frontiera oltre il budget prefissato");
                }
                ++uses;
            }
        if (uses != 1)
            throw std::domain_error("blendEdges: genealogia della frontiera emessa persa o ambigua");
    }
}
} // namespace ForgeCad::Kernel::detail

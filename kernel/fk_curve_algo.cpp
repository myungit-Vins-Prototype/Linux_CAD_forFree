#include "fk_curve_algo.h"

#include <algorithm>
#include <array>
#include <functional>
#include <limits>
#include <tuple>

#include "fk_cancel.h"

#include "fk_bernstein.h"
#include "fk_bspline.h"
#include "fk_precision.h"
#include "fk_quadrature.h"

namespace ForgeCad::Kernel {
namespace {

constexpr int kSamplesPerSpan = 16;

void requireFinite(const Interval &range) {
    if (!range.isFinite() || !(range.lo <= range.hi)) throw std::invalid_argument("intervallo non finito o vuoto");
}

template <int N>
CurveProjection<N> projectionAt(const Curve<N> &curve, const Vec<N> &p, double t) {
    const Vec<N> point = curve.point(t);
    return {t, point, distance(point, p)};
}

// Newton su f(t) = C'(t) . (C(t) - p) = 0, con passo di Gauss-Newton dove
// f' <= 0 e dimezzamento del passo se la distanza non diminuisce. Resta nel
// tratto liscio `range`: un minimo nel tratto vicino si trova partendo dai
// campioni di quel tratto, uno su uno spigolo (nodo C0) e' un breakpoint.
template <int N>
double refineProjection(const Curve<N> &curve, const Vec<N> &p, double t, const Interval &range) {
    // All'estremo destro del tratto servono le derivate del tratto stesso.
    const auto evaluate = [&](double u, Vec<N> *out) {
        if (u == range.hi) curve.evaluateLeft(u, 2, out);
        else curve.evaluate(u, 2, out);
    };
    Vec<N> d[3];
    evaluate(t, d);
    double current = squaredNorm(d[0] - p);
    for (int iteration = 0; iteration < 100; ++iteration) {
        const Vec<N> diff = d[0] - p;
        const double f = dot(d[1], diff);
        double fp = dot(d[2], diff) + squaredNorm(d[1]);
        if (!(fp > 0.0)) fp = squaredNorm(d[1]);
        if (!(fp > 0.0)) break;
        double step = -f / fp;
        double next = range.clamp(t + step);
        Vec<N> nd[3];
        evaluate(next, nd);
        double candidate = squaredNorm(nd[0] - p);
        // Vicino al minimo la distanza varia meno del suo arrotondamento:
        // si confronta con un margine, altrimenti Newton si fermerebbe presto.
        const double noise = 64.0 * kMachineEpsilon * (current + squaredNorm(d[0]) + squaredNorm(p));
        for (int halving = 0; halving < 40 && candidate > current + noise; ++halving) {
            step *= 0.5;
            next = range.clamp(t + step);
            evaluate(next, nd);
            candidate = squaredNorm(nd[0] - p);
        }
        if (candidate > current + noise) break;
        const double change = std::fabs(next - t);
        t = next;
        current = candidate;
        std::copy(nd, nd + 3, d);
        if (change <= 4.0 * kMachineEpsilon * std::max(1.0, std::fabs(t))) break;
    }
    return t;
}

template <int N>
using Candidates = std::vector<CurveProjection<N>>;

template <int N>
void addCandidate(const Curve<N> &curve, const Vec<N> &p, double t, Candidates<N> &out) {
    out.push_back(projectionAt(curve, p, t));
}

template <int N>
void lineCandidates(const Line<N> &line, const Vec<N> &p, const Interval &range, Candidates<N> &out) {
    addCandidate<N>(line, p, range.clamp(dot(p - line.origin(), line.direction())), out);
}

// Angolo di p nell'arco, altrimenti (fuori dall'arco la distanza cresce
// allontanandosi dall'angolo di p) i due estremi.
template <int N>
void circleCandidates(const Circle<N> &circle, const Vec<N> &p, const Interval &range, Candidates<N> &out) {
    const Vec<N> v = p - circle.center();
    const double x = dot(v, circle.xAxis());
    const double y = dot(v, circle.yAxis());
    if (x * x + y * y > 0.0) {  // al centro tutti i punti sono equidistanti
        double shifted = std::atan2(y, x) - range.lo;
        shifted -= kTwoPi * std::floor(shifted / kTwoPi);
        if (range.lo + shifted <= range.hi) addCandidate<N>(circle, p, range.lo + shifted, out);
    }
    addCandidate<N>(circle, p, range.lo, out);
    addCandidate<N>(circle, p, range.hi, out);
}

template <int N>
void genericCandidates(const Curve<N> &curve, const Vec<N> &p, const Interval &range, Candidates<N> &out) {
    addCandidate(curve, p, range.hi, out);
    const std::vector<double> breaks = curve.breakpoints(range);
    double samples[kSamplesPerSpan + 1];
    double squared[kSamplesPerSpan + 1];
    for (std::size_t span = 0; span + 1 < breaks.size(); ++span) {
        const double a = breaks[span], b = breaks[span + 1];
        addCandidate(curve, p, a, out);  // estremo o possibile spigolo
        if (!(b > a)) continue;
        for (int i = 0; i <= kSamplesPerSpan; ++i) {
            samples[i] = i == kSamplesPerSpan ? b : a + (b - a) * i / kSamplesPerSpan;
            squared[i] = squaredNorm(curve.point(samples[i]) - p);
        }
        for (int i = 0; i <= kSamplesPerSpan; ++i) {
            const bool leftOk = i == 0 || squared[i] <= squared[i - 1];
            const bool rightOk = i == kSamplesPerSpan || squared[i] <= squared[i + 1];
            if (leftOk && rightOk) addCandidate(curve, p, refineProjection(curve, p, samples[i], Interval{a, b}), out);
        }
    }
}

// Su ogni tratto di Bezier la condizione di stazionarieta' C'(t).(C(t) - p) = 0
// ha per numeratore un polinomio: A' . (A - p) di grado 2p - 1 per le curve
// polinomiali, (A' w - A w') . (A - p w) di grado 3p - 1 per le razionali
// (C = A / w in coordinate omogenee). Se ne trovano *tutte* le radici con
// l'isolamento di Bernstein, poi le si rifinisce con Newton sulla curva.
template <int N>
void segmentCandidates(const BSplineCurve<N> &curve, const BSplineCurve<N> &segment, const Vec<N> &p, const Interval &range,
                       Candidates<N> &out) {
    const Interval span = segment.domain();
    const Interval local{std::max(span.lo, range.lo), std::min(span.hi, range.hi)};
    if (!(local.lo <= local.hi)) return;
    addCandidate<N>(curve, p, local.lo, out);  // estremo o possibile spigolo

    const int degree = segment.degree();
    std::vector<double> weights(degree + 1);
    std::vector<std::vector<double>> homogeneous(N, std::vector<double>(degree + 1));
    for (int i = 0; i <= degree; ++i) {
        weights[i] = segment.weight(i);
        for (int c = 0; c < N; ++c) homogeneous[c][i] = weights[i] * segment.poles()[i][c];
    }
    const BernsteinPolynomial w(weights);
    BernsteinPolynomial stationary({0.0});
    for (int c = 0; c < N; ++c) {
        const BernsteinPolynomial a(homogeneous[c]);
        if (curve.isRational())
            stationary = stationary + (a.derivative() * w - a * w.derivative()) * (a - w * p[c]);
        else
            stationary = stationary + a.derivative() * (a - BernsteinPolynomial({p[c]}));
    }
    for (double s : stationary.roots()) {
        const double t = span.lo + s * (span.hi - span.lo);
        if (local.contains(t)) addCandidate<N>(curve, p, refineProjection<N>(curve, p, t, local), out);
    }
}

// Sotto questa soglia i box si ricavano dai poli a ogni richiesta; oltre conviene
// la gerarchia conservata nella curva (sempre usata se qualcuno l'ha gia' pronta).
constexpr std::ptrdiff_t kBoxTreeSegments = 32;

template <int N>
const SegmentBoxTree<N> *segmentBoxesFor(const BSplineCurve<N> &curve, std::ptrdiff_t count) {
    return count >= kBoxTreeSegments ? &curve.segmentBoxes() : curve.readySegmentBoxes();
}

// Pesi NURBS positivi: il tratto e' nel convex hull dei poli. Il box allargato
// contiene anche la sfera di distanza ammessa; margine prudenziale per gli
// arrotondamenti di valutazione e dei nodi.
template <int N>
double boxReach(const BSplineCurve<N> &curve, double maximumDistance, double lo, double hi, double p) {
    const double magnitude = std::max({1.0, std::fabs(lo), std::fabs(hi), std::fabs(p)});
    return maximumDistance + 256.0 * kMachineEpsilon * (curve.degree() + 1) * magnitude;
}
template <int N>
auto withinBoxes(const BSplineCurve<N> &curve, const Vec<N> &p, double maximumDistance) {
    using Tree = SegmentBoxTree<N>;
    return [&curve, p, maximumDistance](const typename Tree::Block &block, bool *open) {
        cancellationPoint();
        bool outside[Tree::kWidth] = {};
        for (int axis = 0; axis < N; ++axis)
            for (std::size_t k = 0; k < Tree::kWidth; ++k) {
                const double lo = block.lo[axis][k], hi = block.hi[axis][k];
                const double reach = boxReach(curve, maximumDistance, lo, hi, p[axis]);
                outside[k] |= bool((lo - p[axis] > reach) | (p[axis] - hi > reach));
            }
        for (std::size_t k = 0; k < Tree::kWidth; ++k) open[k] = !outside[k];
    };
}

template <int N>
void bsplineCandidates(const BSplineCurve<N> &curve, const Vec<N> &p, const Interval &range, Candidates<N> &out,
                       double maximumDistance) {
    addCandidate<N>(curve, p, range.hi, out);
    const auto segments = curve.cachedBezierSegments();
    // Tratti ordinati per parametro: includere entrambi i lati dei nodi e
    // degli intervalli puntuali, conservando l'ordine della scansione completa.
    // Le interrogazioni su piccoli intervalli non devono scandire tutta la curva.
    const auto first = std::lower_bound(segments->begin(), segments->end(), range.lo,
        [](const BSplineCurve<N> &s, double t) { return s.domain().hi < t; });
    const auto last = std::upper_bound(first, segments->end(), range.hi,
        [](double t, const BSplineCurve<N> &s) { return t < s.domain().lo; });
    if (!std::isfinite(maximumDistance)) {
        for (auto it = first; it != last; ++it) segmentCandidates(curve, *it, p, range, out);
        return;
    }
    if (const auto *boxes = segmentBoxesFor(curve, last - first)) {
        boxes->forEach(std::size_t(first - segments->begin()), std::size_t(last - segments->begin()),
            withinBoxes(curve, p, maximumDistance), [&](std::size_t i) {
                segmentCandidates(curve, (*segments)[i], p, range, out);
                return true;
            });
        return;
    }
    for (auto it = first; it != last; ++it) {
        cancellationPoint();
        const BSplineCurve<N> &segment = *it;
        bool outside = false;
        for (int axis = 0; axis < N; ++axis) {
            double lo = std::numeric_limits<double>::infinity(), hi = -lo;
            for (const auto &pole : segment.poles()) {
                lo = std::min(lo, pole[axis]); hi = std::max(hi, pole[axis]);
            }
            const double reach = boxReach(curve, maximumDistance, lo, hi, p[axis]);
            outside = outside || lo - p[axis] > reach || p[axis] - hi > reach;
        }
        if (!outside) segmentCandidates(curve, segment, p, range, out);
    }
}

// Solo il minimo globale su una B-spline: i tratti si esaminano in ordine di
// distanza dal box dei loro poli (che contiene il tratto) e ci si ferma
// quando quel limite inferiore supera il minimo gia' trovato.
template <int N>
CurveProjection<N> bsplineMinimum(const BSplineCurve<N> &curve, const Vec<N> &p, const Interval &range) {
    const auto segments = curve.cachedBezierSegments();
    std::vector<std::pair<double, std::size_t>> order;
    // Le pezze sono ordinate secondo i nodi. Il test precedente includeva
    // entrambi i lati di un estremo: bounds inclusivi conservano gli stessi
    // indici e l'ordine, evitando una scansione di tutti i domini per richiesta.
    auto first = segments->begin(), last = segments->end();
    const Interval domain = curve.domain();
    if (range.lo > domain.lo || range.hi < domain.hi) {
        first = std::lower_bound(first, last, range.lo,
            [](const BSplineCurve<N> &s, double t) { return s.domain().hi < t; });
        last = std::upper_bound(first, last, range.hi,
            [](double t, const BSplineCurve<N> &s) { return t < s.domain().lo; });
    }
    const auto distanceToSegmentBox = [&](std::size_t i) {
        const auto &segment = (*segments)[i];
        double gap = 0.0;
        for (int c = 0; c < N; ++c) {
            double lo = 1e300, hi = -1e300;
            for (const Vec<N> &pole : segment.poles()) {
                lo = std::min(lo, pole[c]);
                hi = std::max(hi, pole[c]);
            }
            const double outside = std::max({lo - p[c], p[c] - hi, 0.0});
            gap += outside * outside;
        }
        return std::sqrt(gap);
    };
    const std::greater<> nearer;
    using Tree = SegmentBoxTree<N>;
    const auto begin = std::size_t(first - segments->begin()), end = std::size_t(last - segments->begin());
    // Gruppi ancora chiusi: distanza dal box, livello dei figli, blocco.
    std::vector<std::tuple<double, std::size_t, std::size_t>> pending;
    const Tree *boxes = isFinite(p) ? segmentBoxesFor(curve, last - first) : nullptr;
    if (boxes && begin < end) pending.emplace_back(0., boxes->levels.size() - 1, 0);
    else {
        order.reserve(end - begin);
        for (auto i = begin; i < end; ++i) order.emplace_back(distanceToSegmentBox(i), i);
        std::make_heap(order.begin(), order.end(), nearer);
    }
    Candidates<N> candidates;
    addCandidate<N>(curve, p, range.lo, candidates);
    addCandidate<N>(curve, p, range.hi, candidates);
    double best = std::min(candidates[0].distance, candidates[1].distance);
    for (;;) {
        // Il box del gruppo contiene i box dei singoli tratti. Anche a
        // parità di distanza apri prima il gruppo, così il minimo e lo
        // spareggio per indice restano quelli della coda completa.
        if (!pending.empty() && std::get<0>(pending.front()) <= best &&
            (order.empty() || std::get<0>(pending.front()) <= order.front().first)) {
            cancellationPoint();
            const std::size_t level = std::get<1>(pending.front()), block = std::get<2>(pending.front());
            std::pop_heap(pending.begin(), pending.end(), nearer);
            pending.pop_back();
            const auto &group = boxes->levels[level][block];
            double gaps[Tree::kWidth] = {};
            for (int c = 0; c < N; ++c)
                for (std::size_t k = 0; k < Tree::kWidth; ++k) {
                    const double outside = std::max(std::max(group.lo[c][k] - p[c], p[c] - group.hi[c][k]), 0.0);
                    gaps[k] += outside * outside;
                }
            std::size_t span = 1;
            for (std::size_t k = 0; k < level; ++k) span *= Tree::kWidth;
            for (std::size_t k = 0; k < Tree::kWidth; ++k) {
                const std::size_t index = block * Tree::kWidth + k;
                if (index * span >= end) break;
                if ((index + 1) * span <= begin) continue;
                const double bound = std::sqrt(gaps[k]);
                if (!(bound <= best)) continue;
                if (level == 0) {
                    order.emplace_back(bound, index);
                    std::push_heap(order.begin(), order.end(), nearer);
                } else {
                    pending.emplace_back(bound, level - 1, index);
                    std::push_heap(pending.begin(), pending.end(), nearer);
                }
            }
            continue;
        }
        if (order.empty() || !(order.front().first <= best)) break;
        const auto index = order.front().second;
        std::pop_heap(order.begin(), order.end(), nearer);
        order.pop_back();
        const auto firstNew = candidates.size();
        segmentCandidates(curve, (*segments)[index], p, range, candidates);
        for (auto i = firstNew; i < candidates.size(); ++i) best = std::min(best, candidates[i].distance);
    }
    return *std::min_element(candidates.begin(), candidates.end(),
                             [](const CurveProjection<N> &a, const CurveProjection<N> &b) { return a.distance < b.distance; });
}

template <int N>
void collectCandidates(const Curve<N> &curve, const Vec<N> &p, const Interval &range, Candidates<N> &out,
                       double maximumDistance = std::numeric_limits<double>::infinity()) {
    if (!(range.lo <= range.hi)) throw std::invalid_argument("projectPoint: intervallo vuoto");
    switch (curve.type()) {
    case CurveType::Line:  // anche su intervalli infiniti
        lineCandidates(static_cast<const Line<N> &>(curve), p, range, out);
        return;
    case CurveType::Trimmed: {
        const auto &trimmed = static_cast<const TrimmedCurve<N> &>(curve);
        const Interval domain = trimmed.domain();
        collectCandidates(*trimmed.basis(), p, Interval{std::max(range.lo, domain.lo), std::min(range.hi, domain.hi)}, out, maximumDistance);
        return;
    }
    case CurveType::Transformed:
        if constexpr (N == 3) {
            // Una similitudine conserva i rapporti tra distanze: si lavora
            // sulla curva base con il punto riportato indietro.
            const auto &transformed = static_cast<const TransformedCurve &>(curve);
            double scale = 1.0;
            if (transformed.transform().isSimilarity(&scale)) {
                const std::size_t first = out.size();
                collectCandidates(*transformed.basis(), transformed.transform().inverted().applyToPoint(p), range, out, maximumDistance / scale);
                for (std::size_t i = first; i < out.size(); ++i) {
                    out[i].point = transformed.transform().applyToPoint(out[i].point);
                    out[i].distance *= scale;
                }
                return;
            }
        }
        break;
    default:
        break;
    }
    requireFinite(range);
    switch (curve.type()) {
    case CurveType::Circle:
        circleCandidates(static_cast<const Circle<N> &>(curve), p, range, out);
        return;
    case CurveType::BSpline:
        bsplineCandidates(static_cast<const BSplineCurve<N> &>(curve), p, range, out, maximumDistance);
        return;
    default:
        genericCandidates(curve, p, range, out);
        return;
    }
}

}

template <int N>
std::vector<CurveProjection<N>> projectPointCandidates(const Curve<N> &curve, const Vec<N> &p, const Interval &range) {
    Candidates<N> result;
    collectCandidates(curve, p, range, result);
    return result;
}

template <int N>
std::vector<CurveProjection<N>> projectPointCandidatesWithin(const Curve<N> &curve, const Vec<N> &p,
                                                            const Interval &range, double maximumDistance) {
    if (!(maximumDistance >= 0.0) || !isFinite(p))
        throw std::invalid_argument("projectPointCandidatesWithin: limite o punto non valido");
    cancellationPoint();
    Candidates<N> result;
    collectCandidates(curve, p, range, result, maximumDistance);
    result.erase(std::remove_if(result.begin(), result.end(), [&](const auto &q) { return q.distance > maximumDistance; }), result.end());
    return result;
}

template <int N>
CurveProjection<N> projectPoint(const Curve<N> &curve, const Vec<N> &p, const Interval &range) {
    const Curve<N> *base = &curve;
    Interval baseRange = range;
    while (base->type() == CurveType::Trimmed) {
        const auto &trimmed = static_cast<const TrimmedCurve<N> &>(*base);
        const Interval domain = trimmed.domain();
        baseRange = Interval{std::max(baseRange.lo, domain.lo), std::min(baseRange.hi, domain.hi)};
        base = trimmed.basis().get();
    }
    if (base->type() == CurveType::BSpline && baseRange.isFinite() && baseRange.lo <= baseRange.hi) {
        const auto &spline = static_cast<const BSplineCurve<N> &>(*base);
        // I pesi positivi garantiscono che il tratto stia nel box dei poli.
        bool positive = true;
        for (double w : spline.weights()) positive = positive && w > 0.0;
        if (positive) return bsplineMinimum(spline, p, baseRange);
    }
    const Candidates<N> candidates = projectPointCandidates(curve, p, range);
    return *std::min_element(candidates.begin(), candidates.end(),
                             [](const CurveProjection<N> &a, const CurveProjection<N> &b) { return a.distance < b.distance; });
}

template <int N>
bool curveWithin(const Curve<N> &curve, const Vec<N> &p, const Interval &range, double distance) {
    const Curve<N> *base = &curve;
    Interval baseRange = range;
    while (base->type() == CurveType::Trimmed) {
        const auto &trimmed = static_cast<const TrimmedCurve<N> &>(*base);
        const Interval domain = trimmed.domain();
        baseRange = Interval{std::max(baseRange.lo, domain.lo), std::min(baseRange.hi, domain.hi)};
        base = trimmed.basis().get();
    }
    if (base->type() == CurveType::BSpline && baseRange.isFinite() && baseRange.lo <= baseRange.hi
        && isFinite(p) && std::isfinite(distance)) {
        const auto &spline = static_cast<const BSplineCurve<N> &>(*base);
        const auto segments = spline.cachedBezierSegments();
        const auto first = std::lower_bound(segments->begin(), segments->end(), baseRange.lo,
            [](const BSplineCurve<N> &s, double t) { return s.domain().hi < t; });
        const auto last = std::upper_bound(first, segments->end(), baseRange.hi,
            [](double t, const BSplineCurve<N> &s) { return t < s.domain().lo; });
        if (const auto *boxes = segmentBoxesFor(spline, last - first)) {
            if (projectionAt(spline, p, baseRange.lo).distance <= distance
                || projectionAt(spline, p, baseRange.hi).distance <= distance) return true;
            bool found = false;
            Candidates<N> candidates;
            boxes->forEach(std::size_t(first - segments->begin()), std::size_t(last - segments->begin()),
                withinBoxes(spline, p, distance), [&](std::size_t i) {
                    candidates.clear();
                    segmentCandidates(spline, (*segments)[i], p, baseRange, candidates);
                    for (const auto &candidate : candidates) found = found || candidate.distance <= distance;
                    return !found;
                });
            return found;
        }
    }
    return projectPoint(curve, p, range).distance <= distance;
}

template <int N>
CurveProjection<N> projectPoint(const Curve<N> &curve, const Vec<N> &p) {
    return projectPoint(curve, p, curve.domain());
}

template <int N>
double detail::arcLengthSpeed(const Curve<N> &curve, double t, bool fromLeft) {
    cancellationPoint();
    if (!std::isfinite(t)) throw std::domain_error("arcLength: parametro non finito");
    Vec<N> d[2];
    if (fromLeft) curve.evaluateLeft(t, 1, d);
    else curve.evaluate(t, 1, d);
    if (!isFinite(d[1])) throw std::domain_error("arcLength: derivata non finita");
    const double squared = squaredNorm(d[1]);
    double value;
    if (std::isnormal(squared)) {
        value = std::sqrt(squared);
    } else {
        // Normalizza esplicitamente prima del quadrato. Anche una
        // derivata subnormale può integrare a una lunghezza normale.
        double scale = 0.0;
        for (int axis = 0; axis < N; ++axis)
            scale = std::max(scale, std::fabs(d[1][axis]));
        value = scale == 0.0 ? 0.0 : scale * norm(d[1] / scale);
    }
    if (!std::isfinite(value)) throw std::domain_error("arcLength: velocita' non finita");
    return value;
}

double detail::arcLengthSpanTolerance(const std::vector<double> &breaks, const Interval &range, double tolerance) {
    if (breaks.empty() || breaks.front() != range.lo || breaks.back() != range.hi)
        throw std::domain_error("arcLength: estremi dei tratti non validi");
    std::size_t spanCount = 0;
    for (std::size_t i = 0; i < breaks.size(); ++i) {
        cancellationPoint();
        if (!std::isfinite(breaks[i]) || breaks[i] < range.lo || breaks[i] > range.hi
            || (i > 0 && breaks[i] < breaks[i - 1]))
            throw std::domain_error("arcLength: suddivisione non valida");
        if (i > 0 && breaks[i] > breaks[i - 1]) ++spanCount;
    }
    return tolerance / std::max<std::size_t>(1, spanCount);
}

template <int N>
double detail::integrateArcLengthSpan(const Curve<N> &curve, Interval span, double tolerance) {
    const auto integrateSpeed = [&](const Curve<N> &basis, Interval range) {
        return integrate([&](double t) { return arcLengthSpeed(basis, t, t == range.hi); },
                         range.lo, range.hi, tolerance);
    };
    if (quadratureAdjacent(span.lo, span.hi, quadratureMiddle(span.lo, span.hi))) {
        const Curve<N> *basis = &curve;
        while (const auto *trimmed = dynamic_cast<const TrimmedCurve<N> *>(basis))
            basis = trimmed->basis().get();
        if (const auto *spline = dynamic_cast<const BSplineCurve<N> *>(basis)) {
            // A whole native knot span can have no interior double even
            // when its geometry has finite extent. Evaluate the identical
            // Bézier on [0,1], keeping the original absolute error budget.
            const int index = spline->findSpan(span.lo);
            if (spline->knots()[index] == span.lo && spline->knots()[index + 1] == span.hi) {
                const auto segments = spline->cachedBezierSegments();
                const auto segment = std::lower_bound(segments->begin(), segments->end(), span.lo,
                    [](const auto &piece, double start) { return piece.domain().lo < start; });
                if (segment != segments->end() && segment->domain().lo == span.lo && segment->domain().hi == span.hi) {
                    const std::size_t count = segment->poles().size();
                    std::vector<double> knots(2 * count, 1.);
                    std::fill(knots.begin(), knots.begin() + count, 0.);
                    const BSplineCurve<N> local(segment->degree(), std::move(knots), segment->poles(), segment->weights());
                    return integrateSpeed(local, {0., 1.});
                }
            }
        }
    }
    return integrateSpeed(curve, span);
}

template <int N>
double arcLength(const Curve<N> &curve, const Interval &range, double tolerance) {
    cancellationPoint();
    requireFinite(range);
    if (!std::isfinite(range.length())) throw std::domain_error("arcLength: ampiezza non finita");
    if (!std::isfinite(tolerance)) throw std::domain_error("arcLength: tolleranza non finita");
    const std::vector<double> breaks = curve.breakpoints(range);
    const double spanTolerance = detail::arcLengthSpanTolerance(breaks, range, tolerance);
    double length = 0.0;
    for (std::size_t span = 0; span + 1 < breaks.size(); ++span) {
        cancellationPoint();
        if (breaks[span + 1] > breaks[span]) {
            const double value = detail::integrateArcLengthSpan(curve, {breaks[span], breaks[span + 1]}, spanTolerance);
            if (!std::isfinite(value)) throw std::domain_error("arcLength: integrale non finito");
            length += value;
            if (!std::isfinite(length)) throw std::domain_error("arcLength: lunghezza non finita");
        }
    }
    cancellationPoint();
    return length;
}

template <int N>
double arcLength(const Curve<N> &curve, double tolerance) {
    cancellationPoint();
    return arcLength(curve, curve.domain(), tolerance);
}

template std::vector<CurveProjection<2>> projectPointCandidates<2>(const Curve<2> &, const Vec2 &, const Interval &);
template std::vector<CurveProjection<3>> projectPointCandidates<3>(const Curve<3> &, const Vec3 &, const Interval &);
template std::vector<CurveProjection<2>> projectPointCandidatesWithin<2>(const Curve<2> &, const Vec2 &, const Interval &, double);
template std::vector<CurveProjection<3>> projectPointCandidatesWithin<3>(const Curve<3> &, const Vec3 &, const Interval &, double);
template CurveProjection<2> projectPoint<2>(const Curve<2> &, const Vec2 &, const Interval &);
template bool curveWithin<2>(const Curve<2> &, const Vec2 &, const Interval &, double);
template bool curveWithin<3>(const Curve<3> &, const Vec3 &, const Interval &, double);
template CurveProjection<3> projectPoint<3>(const Curve<3> &, const Vec3 &, const Interval &);
template CurveProjection<2> projectPoint<2>(const Curve<2> &, const Vec2 &);
template CurveProjection<3> projectPoint<3>(const Curve<3> &, const Vec3 &);
template double detail::arcLengthSpeed<2>(const Curve<2> &, double, bool);
template double detail::arcLengthSpeed<3>(const Curve<3> &, double, bool);
template double detail::integrateArcLengthSpan<2>(const Curve<2> &, Interval, double);
template double detail::integrateArcLengthSpan<3>(const Curve<3> &, Interval, double);
template double arcLength<2>(const Curve<2> &, const Interval &, double);
template double arcLength<3>(const Curve<3> &, const Interval &, double);
template double arcLength<2>(const Curve<2> &, double);
template double arcLength<3>(const Curve<3> &, double);

}

#include "fk_curve_algo.h"

#include <algorithm>
#include <array>
#include <functional>
#include <limits>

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

// Gruppi consecutivi: il filtro mantiene l'ordine dei tratti e le
// due visite ai nodi. Conserva solo i box e un'identità debole della
// decomposizione immutabile. Costo limitato anche per curve molto fitte.
template <int N>
struct SegmentGroups {
    using Segments = std::vector<BSplineCurve<N>>;
    static constexpr std::size_t width = 32;
    struct Bounds { Vec<N> lo, hi; };
    std::weak_ptr<const Segments> source;
    std::vector<Bounds> boxes;

    static const SegmentGroups &get(const std::shared_ptr<const Segments> &segments) {
        static thread_local std::array<SegmentGroups, 8> cache;
        static thread_local unsigned next = 0;
        for (const auto &item : cache)
            if (item.source.lock() == segments) return item;
        auto &slot = cache[next++ % cache.size()];
        slot.source.reset();
        slot.boxes.clear();
        for (std::size_t i = 0; i < segments->size(); i += width) {
            cancellationPoint();
            const Vec<N> p = (*segments)[i].poles().front();
            Bounds box{p,p};
            for (std::size_t j = i; j < std::min(i + width, segments->size()); ++j)
                for (const auto &pole : (*segments)[j].poles())
                    for (int c = 0; c < N; ++c) {
                        box.lo[c] = std::min(box.lo[c], pole[c]);
                        box.hi[c] = std::max(box.hi[c], pole[c]);
                    }
            slot.boxes.push_back(box);
        }
        slot.source = segments;
        return slot;
    }
};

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
    using Groups = SegmentGroups<N>;
    const auto *groups = std::isfinite(maximumDistance) && last - first >= 128 && segments->size() <= 65536
        ? &Groups::get(segments) : nullptr;
    auto endGroup = first;
    for (auto it = first; it != last; ) {
        if (groups && it == endGroup) {
            cancellationPoint();
            const auto group = std::size_t(it - segments->begin()) / Groups::width;
            const auto &box = groups->boxes[group];
            bool outside = false;
            for (int c = 0; c < N; ++c) {
                const double magnitude = std::max({1., std::abs(box.lo[c]), std::abs(box.hi[c]), std::abs(p[c])});
                const double reach = maximumDistance + 256. * kMachineEpsilon * (curve.degree()+1) * magnitude;
                if (box.lo[c] - p[c] > reach || p[c] - box.hi[c] > reach) outside = true;
            }
            endGroup = segments->begin() + std::min((group + 1) * Groups::width, std::size_t(last - segments->begin()));
            if (outside) {
                it = endGroup;
                continue;
            }
        }
        const BSplineCurve<N> &segment = *it++;
        if (std::isfinite(maximumDistance)) {
            cancellationPoint();
            const auto span = segment.domain();
            if (span.hi < range.lo || span.lo > range.hi) continue;
            // Pesi NURBS positivi: il tratto e' nel convex hull dei poli.
            // Il box allargato contiene anche la sfera di distanza ammessa;
            // margine prudenziale per arrotondamenti di valutazione/nodi.
            bool outside = false;
            for (int axis = 0; axis < N; ++axis) {
                double lo = std::numeric_limits<double>::infinity(), hi = -lo;
                for (const auto &pole : segment.poles()) {
                    lo = std::min(lo, pole[axis]); hi = std::max(hi, pole[axis]);
                }
                const double magnitude = std::max({1.0, std::fabs(lo), std::fabs(hi), std::fabs(p[axis])});
                const double roundoff = 256.0 * kMachineEpsilon * (segment.degree() + 1) * magnitude;
                const double reach = maximumDistance + roundoff;
                outside = outside || lo - p[axis] > reach || p[axis] - hi > reach;
            }
            if (outside) continue;
        }
        segmentCandidates(curve, segment, p, range, out);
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
    using Groups = SegmentGroups<N>;
    const auto begin = std::size_t(first - segments->begin()), end = std::size_t(last - segments->begin());
    std::vector<std::pair<double, std::size_t>> pending;
    if (end - begin >= 128 && segments->size() <= 65536 && isFinite(p)) {
        const auto &boxes = Groups::get(segments).boxes;
        for (auto g = begin / Groups::width; g * Groups::width < end; ++g) {
            double gap = 0.;
            for (int c = 0; c < N; ++c) {
                const double lo = std::min(1e300, boxes[g].lo[c]), hi = std::max(-1e300, boxes[g].hi[c]);
                const double outside = std::max({lo - p[c], p[c] - hi, 0.});
                gap += outside * outside;
            }
            pending.emplace_back(std::sqrt(gap), g);
        }
        std::make_heap(pending.begin(), pending.end(), nearer);
    } else {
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
        if (!pending.empty() && pending.front().first <= best &&
            (order.empty() || pending.front().first <= order.front().first)) {
            cancellationPoint();
            const auto start = pending.front().second * Groups::width;
            std::pop_heap(pending.begin(), pending.end(), nearer);
            pending.pop_back();
            for (auto i = std::max(start, begin); i < std::min(start + Groups::width, end); ++i) {
                const double bound = distanceToSegmentBox(i);
                if (bound <= best) {
                    order.emplace_back(bound, i);
                    std::push_heap(order.begin(), order.end(), nearer);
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

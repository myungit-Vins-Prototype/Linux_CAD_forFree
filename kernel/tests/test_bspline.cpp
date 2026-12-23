#include "fk_test_util.h"
#include "fk_bspline_basis.h"
#include "fk_cancel.h"
#include <array>
#include <cstring>
#include <future>

using namespace fktest;

namespace {

// Tolleranza relativa per derivate di ordine k: le derivate alte di NURBS con
// pesi molto diversi crescono di ordini di grandezza, e con loro l'errore.
double derivativeTolerance(int order) { return 1e-12 * std::pow(10.0, order); }

template <int N>
bool sameCurve(const Curve<N> &a, const Curve<N> &b, const Interval &range, double tolerance) {
    for (int i = 0; i <= 50; ++i) {
        const double t = range.lo + range.length() * i / 50.0;
        if (!near(a.point(t), b.point(t), tolerance)) return false;
    }
    return true;
}

}

FK_TEST(BSplineEvaluateMatchesOcct3d) {
    std::mt19937 rng(20);
    for (int trial = 0; trial < 400; ++trial) {
        const BSplineCurve<3> curve = randomBSpline<3>(rng, trial % 2 == 1);
        const Handle(Geom_BSplineCurve) reference = toOcct(curve);
        const Interval domain = curve.domain();
        FK_CHECK_NEAR(reference->FirstParameter(), domain.lo, 0.0);
        FK_CHECK_NEAR(reference->LastParameter(), domain.hi, 0.0);
        const int maxOrder = curve.degree() + 2;
        std::vector<Vec3> d(maxOrder + 1);
        for (int i = 0; i <= 20; ++i) {
            // Anche esattamente sui nodi e sugli estremi.
            const double t = i % 5 == 0 ? curve.knots()[uniformInt(rng, curve.degree(), curve.poleCount())]
                                        : uniform(rng, domain.lo, domain.hi);
            curve.evaluate(t, maxOrder, d.data());
            gp_Pnt p;
            gp_Vec d1, d2, d3;
            reference->D3(t, p, d1, d2, d3);
            FK_CHECK(near(d[0], fromOcct(p), 1e-13));
            FK_CHECK(near(d[1], fromOcct(d1), derivativeTolerance(1)));
            FK_CHECK(near(d[2], fromOcct(d2), derivativeTolerance(2)));
            FK_CHECK(near(d[3], fromOcct(d3), derivativeTolerance(3)));
            for (int k = 4; k <= maxOrder; ++k) FK_CHECK(near(d[k], fromOcct(reference->DN(t, k)), derivativeTolerance(k)));
        }
    }
}

FK_TEST(BSplineEvaluateMatchesOcct2d) {
    std::mt19937 rng(21);
    for (int trial = 0; trial < 200; ++trial) {
        const BSplineCurve<2> curve = randomBSpline<2>(rng, trial % 2 == 0);
        const Handle(Geom2d_BSplineCurve) reference = toOcct(curve);
        const Interval domain = curve.domain();
        for (int i = 0; i < 20; ++i) {
            const double t = uniform(rng, domain.lo, domain.hi);
            Vec2 d[3];
            curve.evaluate(t, 2, d);
            gp_Pnt2d p;
            gp_Vec2d d1, d2;
            reference->D2(t, p, d1, d2);
            FK_CHECK(near(d[0], fromOcct(p), 1e-13));
            FK_CHECK(near(d[1], fromOcct(d1), derivativeTolerance(1)));
            FK_CHECK(near(d[2], fromOcct(d2), derivativeTolerance(2)));
        }
    }
}

FK_TEST(BSplineKnotInsertionMatchesOcct) {
    std::mt19937 rng(22);
    for (int trial = 0; trial < 300; ++trial) {
        const BSplineCurve<3> curve = randomBSpline<3>(rng, trial % 2 == 1);
        const Interval domain = curve.domain();
        // Meta' delle volte su un nodo esistente interno (se c'e').
        double u = uniform(rng, domain.lo, domain.hi);
        for (double knot : curve.knots())
            if (trial % 2 == 0 && knot > domain.lo && knot < domain.hi) { u = knot; break; }
        const int times = uniformInt(rng, 1, curve.degree());
        const BSplineCurve<3> refined = curve.insertKnot(u, times);

        FK_CHECK(refined.multiplicity(u) == std::min(curve.degree(), curve.multiplicity(u) + times));
        FK_CHECK(sameCurve(curve, refined, domain, 1e-13));

        const Handle(Geom_BSplineCurve) reference = toOcct(curve);
        reference->InsertKnot(u, times, 0.0, true);
        FK_CHECK(reference->NbPoles() == refined.poleCount());
        if (reference->NbPoles() != refined.poleCount()) continue;
        for (int i = 0; i < refined.poleCount(); ++i) {
            FK_CHECK(near(refined.poles()[i], fromOcct(reference->Pole(i + 1)), 1e-12));
            FK_CHECK_NEAR(refined.weight(i), reference->Weight(i + 1), 1e-12 * refined.weight(i));
        }
    }
}

FK_TEST(BSplineBezierSegments) {
    std::mt19937 rng(23);
    for (int trial = 0; trial < 200; ++trial) {
        const BSplineCurve<3> curve = randomBSpline<3>(rng, trial % 2 == 0);
        const std::vector<BSplineCurve<3>> segments = curve.bezierSegments();
        FK_CHECK(segments.size() == curve.breakpoints(curve.domain()).size() - 1);
        double previousEnd = curve.domain().lo;
        for (const BSplineCurve<3> &segment : segments) {
            FK_CHECK(segment.poleCount() == segment.degree() + 1);
            FK_CHECK(segment.domain().lo == previousEnd);
            previousEnd = segment.domain().hi;
            FK_CHECK(sameCurve<3>(curve, segment, segment.domain(), 1e-13));
            // Una Bezier clamped interpola i poli estremi.
            FK_CHECK(near(segment.point(segment.domain().lo), segment.poles().front(), 1e-13));
        }
        FK_CHECK(previousEnd == curve.domain().hi);
    }
}

// Nodi uniformi non clamped: la curva non interpola i poli estremi.
FK_TEST(BSplineUnclampedAndLeftLimit) {
    std::mt19937 rng(25);
    for (int trial = 0; trial < 100; ++trial) {
        const int degree = uniformInt(rng, 1, 5);
        const int poleCount = degree + 1 + uniformInt(rng, 0, 6);
        std::vector<double> knots(poleCount + degree + 1);
        for (std::size_t i = 0; i < knots.size(); ++i) knots[i] = double(i) * 0.5;
        std::vector<Vec3> poles(poleCount);
        for (Vec3 &pole : poles) pole = randomVec<3>(rng, 50.0);
        std::vector<double> weights;
        if (trial % 2) for (int i = 0; i < poleCount; ++i) weights.push_back(uniform(rng, 0.5, 2.0));
        const BSplineCurve<3> curve(degree, knots, poles, weights);
        FK_CHECK(!curve.isClamped());

        const Handle(Geom_BSplineCurve) reference = toOcct(curve);
        const BSplineCurve<3> clamped = curve.clamped();
        FK_CHECK(clamped.isClamped());
        FK_CHECK(clamped.domain().lo == curve.domain().lo && clamped.domain().hi == curve.domain().hi);
        for (int i = 0; i <= 30; ++i) {
            const double t = curve.domain().lo + curve.domain().length() * i / 30.0;
            FK_CHECK(near(curve.point(t), fromOcct(reference->Value(t)), 1e-13));
            FK_CHECK(near(clamped.point(t), curve.point(t), 1e-12));
        }
        double previousEnd = curve.domain().lo;
        for (const BSplineCurve<3> &segment : curve.bezierSegments()) {
            FK_CHECK(segment.domain().lo == previousEnd);
            previousEnd = segment.domain().hi;
            FK_CHECK(sameCurve<3>(curve, segment, segment.domain(), 1e-12));
        }
    }

    // Polilinea (grado 1): nel vertice la derivata sinistra e' quella del lato precedente.
    const BSplineCurve<2> polyline(1, {0, 0, 1, 2, 2}, {Vec2(0, 0), Vec2(1, 0), Vec2(1, 1)});
    FK_CHECK(near(polyline.derivative(1.0), Vec2(0, 1), 0.0));
    Vec2 left[2];
    polyline.evaluateLeft(1.0, 1, left);
    FK_CHECK(near(left[1], Vec2(1, 0), 0.0));
    FK_CHECK(near(left[0], Vec2(1, 0), 0.0));
}

FK_TEST(ConicArcsAreExact) {
    std::mt19937 rng(24);
    for (int trial = 0; trial < 200; ++trial) {
        const Frame3 frame(randomVec<3>(rng, 100.0), randomDirection(rng), randomDirection(rng));
        const double radius = uniform(rng, 0.1, 300.0);
        const Circle<3> circle = makeCircle(frame, radius);
        const double first = uniform(rng, -7.0, 7.0);
        const double sweep = trial == 0 ? kTwoPi : uniform(rng, 0.01, kTwoPi);
        const BSplineCurve<3> nurbs = toBSpline(circle, first, first + sweep);
        FK_CHECK(nurbs.degree() == 2);
        FK_CHECK(nurbs.poleCount() == 2 * int(std::ceil(sweep / kHalfPi - 1e-12)) + 1);
        FK_CHECK(near(nurbs.point(nurbs.domain().lo), circle.point(first), 1e-14));
        FK_CHECK(near(nurbs.point(nurbs.domain().hi), circle.point(first + sweep), 1e-14));
        for (int i = 0; i <= 100; ++i) {
            const double t = nurbs.domain().lo + nurbs.domain().length() * i / 100.0;
            const Vec3 local = frame.toLocal(nurbs.point(t));
            FK_CHECK_NEAR(local.z(), 0.0, 1e-12 * radius + 1e-13);
            FK_CHECK_NEAR(std::hypot(local.x(), local.y()), radius, 1e-14 * radius + 1e-13);
        }

        // Ellisse: (x/a)^2 + (y/b)^2 = 1. Il passaggio mondo->locale
        // perde precisione per ellissi piccole lontane dall'origine:
        // il residuo adimensionale amplifica l'errore cartesiano di 1/b.
        const double a = radius, b = radius * uniform(rng, 0.05, 1.0);
        const BSplineCurve<3> ellipse = toBSpline(makeEllipse(frame, a, b), first, first + sweep);
        const double residualTolerance = std::max(1e-13, 16.0 * std::numeric_limits<double>::epsilon() * (norm(frame.origin()) + a) / b);
        const auto centered = toBSpline(makeEllipse(Frame3(), a, b), first, first + sweep);
        for (int i = 0; i <= 100; ++i) {
            const Vec3 local = frame.toLocal(ellipse.point(ellipse.domain().lo + ellipse.domain().length() * i / 100.0));
            FK_CHECK_NEAR(std::pow(local.x() / a, 2) + std::pow(local.y() / b, 2), 1.0, residualTolerance);
            const Vec3 q = centered.point(centered.domain().lo + centered.domain().length() * i / 100.0);
            FK_CHECK_NEAR(std::pow(q.x() / a, 2) + std::pow(q.y() / b, 2), 1.0, 1e-13);
        }
    }
    FK_CHECK_THROWS(toBSpline(makeCircle(Vec2(), 1.0), 1.0, 1.0));
}

FK_TEST(BSplineValidation) {
    const std::vector<Vec2> poles{Vec2(0, 0), Vec2(1, 1), Vec2(2, 0)};
    FK_CHECK_THROWS(BSplineCurve<2>(0, {0, 1, 2}, {Vec2(), Vec2()}));
    FK_CHECK_THROWS(BSplineCurve<2>(2, {0, 0, 0, 1, 1}, poles));             // nodi mancanti
    FK_CHECK_THROWS(BSplineCurve<2>(2, {0, 0, 1, 0, 1, 1}, poles));          // non crescenti
    FK_CHECK_THROWS(BSplineCurve<2>(2, {0, 0, 0, 1, 1, 1}, poles, {1, -1, 1}));
    const std::vector<Vec2> five{Vec2(0, 0), Vec2(1, 1), Vec2(2, 0), Vec2(3, 1), Vec2(4, 0)};
    FK_CHECK_THROWS(BSplineCurve<2>(1, {0, 0, 0.5, 0.5, 0.5, 1, 1}, five));  // nodo interno > grado
    const BSplineCurve<2> ok(2, {0, 0, 0, 1, 1, 1}, poles);
    FK_CHECK(ok.isClamped());
    FK_CHECK_THROWS(ok.insertKnot(-0.5));        // fuori dal dominio
    FK_CHECK(ok.insertKnot(0.0).poleCount() == 3);  // estremo gia' clamped: invariata
    FK_CHECK(expandKnots({0.0, 0.5, 1.0}, {3, 1, 3}).size() == 7);
}

// Ordini piccoli usati dalle quadrature/proiezioni e ordini generali: ogni
// prefisso deve coincidere bit per bit, con confronto geometrico OCCT indipendente.
FK_TEST(BSplineLowOrdersMatchOcctAndFullEvaluation) {
    std::mt19937 rng(271027);
    const auto check = [&](const auto &curve) {
        using Vector = std::decay_t<decltype(curve.point(0.0))>;
        const auto reference = toOcct(curve);
        const int maximum = std::max(3, curve.degree() + 2);
        std::vector<double> parameters;
        const Interval domain = curve.domain();
        for (double knot : curve.breakpoints(domain)) {
            parameters.push_back(knot);
            if (knot > domain.lo) parameters.push_back(std::nextafter(knot, domain.lo));
            if (knot < domain.hi) parameters.push_back(std::nextafter(knot, domain.hi));
        }
        for (int i = 0; i < 12; ++i) parameters.push_back(uniform(rng, domain.lo, domain.hi));
        std::vector<Vector> full(maximum + 1);
        Vector guard; for (double &v : guard.c) v = 1234.5;
        for (double t : parameters) {
            curve.evaluate(t, maximum, full.data());
            // Le derivate OCCT possono scegliere l'altro lato a un ulp da
            // un nodo interno. In quei soli punti verifica prefisso e buffer;
            // posizione, nodo esatto e punti interni conservano il confronto OCCT.
            bool adjacent = false;
            for (double knot : curve.knots())
                if (knot > domain.lo && knot < domain.hi && t != knot
                    && (t == std::nextafter(knot, domain.lo) || t == std::nextafter(knot, domain.hi))) adjacent = true;
            for (int order : {0,1,2,3}) {
                std::vector<Vector> prefix(order + 3, guard);
                curve.evaluate(t, order, prefix.data() + 1);
                FK_CHECK(std::memcmp(prefix.data() + 1, full.data(), (order + 1) * sizeof(Vector)) == 0);
                FK_CHECK(std::memcmp(prefix.data(), &guard, sizeof(Vector)) == 0);
                FK_CHECK(std::memcmp(&prefix.back(), &guard, sizeof(Vector)) == 0);
                for (int k = 0; k <= order; ++k) {
                    if (k > 0 && adjacent) continue;
                    const Vector expected = k ? fromOcct(reference->DN(t, k)) : fromOcct(reference->Value(t));
                    FK_CHECK(near(prefix[k + 1], expected, k ? derivativeTolerance(k) : 1e-12));
                }
            }
        }
    };
    for (int degree : {1,2,3,4,5,6,7,9}) for (int trial = 0; trial < 10; ++trial) {
        const int count = degree + 1 + trial % 7;
        auto knots = randomKnots(rng, degree, count);
        if (trial % 3 == 0) { // Anche curve non clamped.
            knots.resize(count + degree + 1);
            for (std::size_t i = 0; i < knots.size(); ++i) knots[i] = 0.125 * i - 2.0;
        }
        std::vector<Vec2> poles2; std::vector<Vec3> poles3; std::vector<double> weights;
        for (int i = 0; i < count; ++i) {
            poles2.push_back(randomVec<2>(rng, 30)); poles3.push_back(randomVec<3>(rng, 30));
            if (trial % 2) weights.push_back(uniform(rng, 0.2, 5.0));
        }
        check(BSplineCurve<2>(degree, knots, poles2, weights));
        check(BSplineCurve<3>(degree, knots, poles3, weights));
    }
}

// Bernstein fornisce un riferimento analitico indipendente per il fallback
// ad alto grado e per campate corte. Il buffer di uscita resta delimitato.
FK_TEST(BSplineBasisBernsteinAndBufferBounds) {
    const auto choose = [](int n, int k) {
        if (k < 0 || k > n) return 0.0L;
        long double v = 1;
        for (int i = 1; i <= k; ++i) v = v * (n - k + i) / i;
        return v;
    };
    for (int p : {1,2,3,4,5,6,9,15,31}) for (double width : {1.0, 1e-6}) {
        std::vector<double> knots(p + 1, 0); knots.insert(knots.end(), p + 1, width);
        for (double u : {0.0, 0.03125, 0.25, 0.5, 0.75, 0.96875, 1.0})
            for (int n = 0; n <= std::min(p, 3); ++n) {
                const int size = (n + 1) * (p + 1);
                std::vector<double> values(size + 2, 1234567.25);
                ForgeCad::Kernel::detail::basisFunctionDerivatives(knots, p, u * width, p, n, values.data() + 1);
                FK_CHECK(values.front() == 1234567.25 && values.back() == 1234567.25);
                long double factor = 1;
                for (int k = 0; k <= n; ++k) {
                    for (int j = 0; j <= p; ++j) {
                        long double value = 0, magnitude = 0;
                        for (int i = 0; i <= k; ++i) {
                            const int q = j - i, d = p - k;
                            if (q < 0 || q > d) continue;
                            long double term = choose(k,i) * choose(d,q) * std::pow((long double)u,q) * std::pow(1-(long double)u,d-q);
                            magnitude += std::fabs(term);
                            value += (k-i)%2 ? -term : term;
                        }
                        const double expected = double(factor * value);
                        const double tolerance = double(5e-13L * std::max(1.0L, factor * magnitude));
                        FK_CHECK_NEAR(values[1 + k * (p + 1) + j], expected, tolerance);
                    }
                    factor *= (p - k) / (long double)width;
                }
            }
    }
}

FK_TEST(BSplineBasisConcurrentAndCancelled) {
    std::mt19937 rng(719);
    const auto curve = randomBSpline<3>(rng, true);
    std::vector<std::array<Vec3,4>> expected(100);
    for (int i = 0; i < 100; ++i) curve.evaluate(curve.domain().lo + curve.domain().length()*i/99.0,3,expected[i].data());
    std::vector<std::future<bool>> requests;
    for (int worker = 0; worker < 4; ++worker) requests.push_back(std::async(std::launch::async, [&] {
        for (int repeat=0;repeat<4;++repeat) for (int i=0;i<100;++i) for (int order=0;order<=3;++order) {
            Vec3 out[4]; curve.evaluate(curve.domain().lo + curve.domain().length()*i/99.0,order,out);
            if (std::memcmp(out,expected[i].data(),(order+1)*sizeof(Vec3))) return false;
        }
        return true;
    }));
    for (auto &request : requests) FK_CHECK(request.get());
    const auto token = std::make_shared<std::atomic<bool>>(true);
    for (int p : {1,2,3,4,5,9,15,31}) for (int n=0;n<=std::min(p,3);++n) {
        CancellationScope scope(token); bool cancelled = false;
        std::vector<double> knots(2*p+2,0), values((n+1)*(p+1),77);
        try { ForgeCad::Kernel::detail::basisFunctionDerivatives(knots,p,0,p,n,values.data()); }
        catch (const OperationCancelled &) { cancelled = true; }
        FK_CHECK(cancelled && std::all_of(values.begin(),values.end(),[](double v){return v==77;}));
    }
}


FK_TEST(BSplineRepeatedKnotOneSidedDerivatives) {
    for (int p=1;p<=5;++p) {
        std::vector<double> knots(p+1,0); knots.insert(knots.end(),p,1); knots.insert(knots.end(),p+1,2);
        std::vector<Vec2> poles;
        for (int i=0;i<=p;++i) poles.push_back(Vec2(i,0));
        for (int i=1;i<=p;++i) poles.push_back(Vec2(p,i));
        const BSplineCurve<2> curve(p,knots,poles);
        Vec2 left[4],right[4];curve.evaluateLeft(1,3,left);curve.evaluate(1,3,right);
        FK_CHECK(near(left[0],Vec2(p,0),0) && near(right[0],Vec2(p,0),0));
        FK_CHECK(near(left[1],Vec2(p,0),0) && near(right[1],Vec2(0,p),0));
        FK_CHECK(near(left[2],Vec2(),0) && near(right[2],Vec2(),0));
        FK_CHECK(near(left[3],Vec2(),0) && near(right[3],Vec2(),0));
        FK_CHECK(near(curve.derivative(std::nextafter(1.0,0.0)),Vec2(p,0),1e-12));
        FK_CHECK(near(curve.derivative(std::nextafter(1.0,2.0)),Vec2(0,p),1e-12));
    }
}

FK_TEST(BSplineBezierLocalInsertionOrder) {
    std::mt19937 rng(217);
    for (int p : {1, 2, 3, 5, 12, 34}) for (bool rational : {true, false}) {
        std::vector<double> t;
        for (int i = 0; i < 18; ++i)
            t.insert(t.end(), i % 4 == 0 ? p : 1 + rng() % p, i * .137);
        std::vector<Vec3> poles;
        std::vector<double> w;
        for (int i = 0; i < int(t.size()) - p - 1; ++i) {
            poles.emplace_back(i, std::sin(i), std::cos(i));
            if (rational) w.push_back(1. + .8 * std::sin(i));
        }
        const BSplineCurve<3> curve(p, t, poles, w);
        const auto pieces = curve.bezierSegments();
        std::size_t next = 0;
        for (int k = p; k < curve.poleCount(); ++k) if (t[k] < t[k + 1]) {
            std::vector<double> local;
            if (rational) local.assign(w.begin() + k - p, w.begin() + k + 1);
            const auto reference = BSplineCurve<3>(p, {t.begin() + k - p, t.begin() + k + p + 2},
                {poles.begin() + k - p, poles.begin() + k + 1}, local).clamped();
            const auto &piece = pieces.at(next++);
            FK_CHECK(piece.knots() == reference.knots());
            FK_CHECK(piece.weights() == reference.weights());
            FK_CHECK(std::memcmp(piece.poles().data(), reference.poles().data(), sizeof(Vec3) * (p + 1)) == 0);
            for (double x : {t[k], .5 * (t[k] + t[k + 1]), t[k + 1]}) {
                Vec3 low[2], full[3];
                piece.evaluate(x, 1, low);
                piece.evaluate(x, 2, full);
                FK_CHECK(std::memcmp(low, full, sizeof(low)) == 0);
            }
        }
        FK_CHECK(next == pieces.size());
    }
}

FK_TEST(BSplineHighDegreeWindowAndOrder) {
    for (int p : {8, 12, 34, 64}) {
        std::vector<double> knots(p + 1, 0.);
        knots.insert(knots.end(), p + 1, 1.);
        const auto row = [&](double u, int n) {
            std::vector<double> r((p + 1) * (n + 1));
            ForgeCad::Kernel::detail::basisFunctionDerivatives(knots, p, u, p, n, r.data());
            return r;
        };
        for (int n = 0; n <= 3; ++n) {
            const auto first = row(.25, n);
            FK_CHECK(first == row(.25, n));
            // Stesso indirizzo e parametro, ma finestra diversa.
            knots[p + 1] = .5;
            const auto changed = row(.25, n);
            FK_CHECK(first != changed);
            FK_CHECK_NEAR(changed.front(), std::pow(.5, p), 1e-20);
            FK_CHECK(changed == row(.25, n));
            knots[p + 1] = 1.;
            FK_CHECK(first == row(.25, n));
            FK_CHECK(first != row(.75, n));
        }
    }
}

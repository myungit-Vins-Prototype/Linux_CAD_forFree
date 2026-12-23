#include <optional>
#include "fk_classify.h"
#include "fk_classify_uv.h"
#include "fk_check_reuse.h"
#include "fk_bspline_surface.h"
#include "fk_curve_ops.h"
#include "fk_pcurve.h"
#include "fk_transform.h"
#include "fk_surface_algo.h"
#include "fk_curve_surface.h"
#include "fk_cycle_point_index.h"
#include "fk_boolean.h"
#include "fk_primitives.h"
#include "fk_solid_trim.h"
#include "fk_body_check.h"
#include <iostream>
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
using namespace ForgeCad::Kernel;
void require(bool b,const char *m){if(!b)throw std::runtime_error(m);}
class GenericPCurve final : public Curve<2> {
public:
    explicit GenericPCurve(CurvePtr<2> basis) : basis_(std::move(basis)) {}
    CurveType type() const override { return CurveType::Other; }
    Interval domain() const override { return basis_->domain(); }
    void evaluate(double t, int order, Vec2 *out) const override { basis_->evaluate(t, order, out); }
private:
    CurvePtr<2> basis_;
};
Body rectangle(const SurfacePtr &surface,Interval u,Interval v) {
    const std::vector<Vec3> points{surface->point(u.lo,v.lo),surface->point(u.hi,v.lo),surface->point(u.hi,v.hi),surface->point(u.lo,v.hi)};
    std::vector<Body::BuildEdge> edges{{0,1,surface->vIso(v.lo),u,0},{1,2,surface->uIso(u.hi),v,0},
        {3,2,surface->vIso(v.hi),u,0},{0,3,surface->uIso(u.lo),v,0}};
    Body::BuildFace face;face.surface=surface;face.loops={{{0,true,nullptr,0},{1,true,nullptr,0},{2,false,nullptr,0},{3,false,nullptr,0}}};
    auto result=Body::buildSheet(points,edges,{face});require(computePCurves(result)==0,"SP-curve rettangolo");return result;
}
void checkPeriodicLoopCrossing(const SurfacePtr &surface) {
    const auto makeSheet = [&](bool crossing, const Vec2 &phase) {
        std::vector<Vec3> vertices;
        std::vector<Body::BuildEdge> edges;
        Body::BuildFace face;
        face.surface = surface;
        const auto addLoop = [&](Interval u, Interval v, const Vec2 &shift, bool outer) {
            const int a = int(vertices.size());
            for (const Vec2 uv : {Vec2(u.lo, v.lo), Vec2(u.hi, v.lo),
                                  Vec2(u.hi, v.hi), Vec2(u.lo, v.hi)})
                vertices.push_back(surface->point(uv.x(), uv.y()));
            const int e = int(edges.size());
            edges.insert(edges.end(), {{a, a + 1, surface->vIso(v.lo), u, 0.},
                                      {a + 1, a + 2, surface->uIso(u.hi), v, 0.},
                                      {a + 3, a + 2, surface->vIso(v.hi), u, 0.},
                                      {a, a + 3, surface->uIso(u.lo), v, 0.}});
            std::vector<Body::BuildFin> loop{
                {e, true, std::make_shared<Line<2>>(shift + Vec2(0., v.lo), Vec2(1., 0.)), 0.},
                {e + 1, true, std::make_shared<Line<2>>(shift + Vec2(u.hi, 0.), Vec2(0., 1.)), 0.},
                {e + 2, false, std::make_shared<Line<2>>(shift + Vec2(0., v.hi), Vec2(1., 0.)), 0.},
                {e + 3, false, std::make_shared<Line<2>>(shift + Vec2(u.lo, 0.), Vec2(0., 1.)), 0.}};
            if (!outer) {
                std::reverse(loop.begin(), loop.end());
                for (auto &fin : loop) fin.sense = !fin.sense;
            }
            face.loops.push_back(std::move(loop));
        };
        addLoop({.2, 1.2}, {.1, 2.}, Vec2(), true);
        addLoop(crossing ? Interval{.8, 1.4} : Interval{.4, .8}, {.5, 1.5}, phase, false);
        return Body::buildSheet(vertices, edges, {face});
    };
    for (double turns : {0., 1., -1., 5., -5., 64., -64.}) {
        const Vec2 phase(turns * surface->uPeriod(), surface->isVPeriodic() ? -turns * surface->vPeriod() : 0.);
        const auto valid = makeSheet(false, phase);
        require(checkBody(valid, {true, true}).empty(), "foro periodico interno segnalato come incrocio");
        const auto crossing = makeSheet(true, phase);
        require(checkBody(crossing).empty(), "geometria dei contorni periodici non valida");
        const auto issues = checkBody(crossing, {true, true});
        require(issues.size() == 1 && issues.front().code == CheckCode::LoopsCross,
                "incrocio fra loop in fasi periodiche distanti non rilevato");
    }
}

void checkNarrowLoopCrossing() {
    const auto surface = std::make_shared<Plane>(Frame3());
    const std::vector<Vec2> uv{{0., 0.}, {10., 0.}, {10., 10.}, {0., 10.},
                               {2., 2.}, {2., 6.}, {8., 6.}, {8., 2.}};
    std::vector<Vec3> vertices;
    for (const Vec2 &p : uv) vertices.push_back(surface->point(p.x(), p.y()));
    for (bool rational : {false, true}) {
        for (double peak : {9., 10., 11.}) {
            // Un solo polo alza la curva, con supporto interamente fra due campioni.
            const double peakWeight = rational ? 3. : 1.;
            const double poleY = 6. + (peak - 6.) * (1. + 1. / (3. * peakWeight));
            const auto spline = std::make_shared<BSplineCurve<2>>(2,
                std::vector<double>{0., 0., 0., .5034, .5036, .5038, .504, 1., 1., 1.},
                std::vector<Vec2>{uv[5], {3.5, 6.}, {4.8, 6.}, {5., poleY}, {5.2, 6.}, {6.5, 6.}, uv[6]},
                rational ? std::vector<double>{1., 1., 1., peakWeight, 1., 1., 1.} : std::vector<double>{});
            const auto spike = std::make_shared<TrimmedCurve<2>>(spline, 0., 1.);
            Body::BuildFace face;
            face.surface = surface;
            face.loops.resize(2);
            std::vector<Body::BuildEdge> edges;
            for (int i = 0; i < 8; ++i) {
                const int next = i % 4 == 3 ? i - 3 : i + 1;
                const Vec2 direction = uv[next] - uv[i];
                CurvePtr<2> pc = std::make_shared<Line<2>>(uv[i], direction);
                Interval range{0., norm(direction)};
                if (i == 5) {
                    pc = spike;
                    range = {0., 1.};
                }
                edges.push_back({i, next, embedCurve(pc, Frame3()), range, 0.});
                face.loops[i / 4].push_back({i, true, pc, 0.});
            }
            const auto direct = intersectCurves(*face.loops[0][2].pcurve, edges[2].range, *spike, {0., 1.}, 1e-9);
            require(direct.points.empty() == (peak == 9.), "contatto diretto del picco");
            if (peak == 11.) require(direct.points.size() == 2, "attraversamento del bordo in due punti");
            const auto sheet = Body::buildSheet(vertices, edges, {face});
            require(checkBody(sheet).empty(), "contorni con picco geometricamente incoerenti");
            const auto issues = checkBody(sheet, {true, true});
            if (peak == 9.) require(issues.empty(), "foro con picco interno erroneamente rifiutato");
            else require(issues.size() == 1 && issues.front().code == CheckCode::LoopsCross,
                         "contatto fra contorni perso fra campioni UV");
        }
    }
}

class LiftedTrimLine final : public Curve<3> {
public:
    LiftedTrimLine(SurfacePtr surface, CurvePtr<2> curve)
        : surface_(std::move(surface)), curve_(std::move(curve)) {}
    CurveType type() const override { return CurveType::Other; }
    Interval domain() const override { return curve_->domain(); }
    void evaluate(double t, int order, Vec3 *out) const override {
        if (order > 2) throw std::invalid_argument("LiftedTrimLine: ordine > 2");
        Vec2 uv[3];
        curve_->evaluate(t, order, uv);
        Vec3 derivatives[9];
        surface_->evaluate(uv[0].x(), uv[0].y(), order, derivatives);
        const auto at = [&](int u, int v) { return derivatives[Surface::derivativeIndex(u, v, order)]; };
        out[0] = at(0, 0);
        if (order >= 1) out[1] = at(1, 0) * uv[1].x() + at(0, 1) * uv[1].y();
        if (order >= 2)
            out[2] = at(2, 0) * (uv[1].x() * uv[1].x()) + at(1, 1) * (2.0 * uv[1].x() * uv[1].y())
                + at(0, 2) * (uv[1].y() * uv[1].y()) + at(1, 0) * uv[2].x() + at(0, 1) * uv[2].y();
    }
private:
    SurfacePtr surface_;
    CurvePtr<2> curve_;
};

struct TrimCheckSheet {
    explicit TrimCheckSheet(SurfacePtr surface) { face.surface = std::move(surface); }

    void addLoop(const std::vector<Vec2> &uv, const Vec2 &phase = {}, int splineIndex = -1, CurvePtr<2> spline = {}) {
        const int first = int(vertices.size());
        for (const Vec2 &p : uv) vertices.push_back(face.surface->point(p.x(), p.y()));
        std::vector<Body::BuildFin> loop;
        for (std::size_t i = 0; i < uv.size(); ++i) {
            const std::size_t next = (i + 1) % uv.size();
            const Vec2 direction = uv[next] - uv[i];
            const CurvePtr<2> curve = int(i) == splineIndex ? spline : std::make_shared<Line<2>>(uv[i], direction);
            const Interval range = int(i) == splineIndex ? spline->domain() : Interval{0., norm(direction)};
            const CurvePtr<3> edge = face.surface->type() == SurfaceType::Plane ? embedCurve(curve, Frame3()) :
                std::make_shared<LiftedTrimLine>(face.surface, curve);
            loop.push_back({int(edges.size()), true, translatedCurve(curve, phase), 0.});
            edges.push_back({first + int(i), first + int(next), edge, range, 0.});
        }
        face.loops.push_back(std::move(loop));
    }

    std::vector<CheckIssue> checkCrossings() const {
        const auto sheet = Body::buildSheet(vertices, edges, {face});
        require(checkBody(sheet).empty(), "contorni con geometria incoerente");
        return checkBody(sheet, {true, true});
    }

    std::vector<Vec3> vertices;
    std::vector<Body::BuildEdge> edges;
    Body::BuildFace face;
};

void checkMissingLoopPCurve() {
    TrimCheckSheet sheet(std::make_shared<Plane>(Frame3()));
    sheet.addLoop({{0., 0.}, {4., 0.}, {4., 4.}, {0., 4.}});
    sheet.addLoop({{3., 1.}, {3., 2.}, {5., 2.}, {5., 1.}});
    const auto right = sheet.face.loops[0][1].pcurve;
    sheet.face.loops[0][1].pcurve.reset();
    const auto unresolved = sheet.checkCrossings();
    require(unresolved.size() == 1 && unresolved.front().code == CheckCode::LoopCrossingUnresolved,
            "controllo conclusivo con una SP-curva mancante");
    sheet.face.loops[0][1].pcurve = right;
    sheet.face.loops[0][0].pcurve.reset();
    const auto found = sheet.checkCrossings();
    require(found.size() == 1 && found.front().code == CheckCode::LoopsCross,
            "incrocio noto nascosto da una SP-curva mancante");
}

void checkSharedLoopVertices() {
    for (bool overlap : {false, true}) {
        const SurfacePtr surface = std::make_shared<CylindricalSurface>(Frame3(), 2.);
        const std::vector<Vec2> uv{{0., 0.}, {1., 0.}, {1., 1.}, {0., 1.},
                                   {0., -1.}, {1., -1.}, {0.7, -0.25}};
        std::vector<Vec3> points;
        for (const Vec2 &p : uv) points.push_back(surface->point(p.x(), p.y()));
        if (overlap) points.pop_back();
        std::vector<Body::BuildEdge> edges;
        Body::BuildFace face;
        face.surface = surface;
        const auto addLoop = [&](const std::array<int, 4> &indices, double shift) {
            std::vector<Body::BuildFin> loop;
            for (std::size_t i = 0; i < indices.size(); ++i) {
                const int start = indices[i], end = indices[(i + 1) % indices.size()];
                const Vec2 direction = uv[end] - uv[start];
                const CurvePtr<2> trace = std::make_shared<Line<2>>(uv[start], direction);
                const Interval range{0., norm(direction)};
                loop.push_back({int(edges.size()), true, translatedCurve(trace, Vec2(shift, 0.)), 0.});
                edges.push_back({start, end, std::make_shared<LiftedTrimLine>(surface, trace), range, 0.});
            }
            face.loops.push_back(std::move(loop));
        };
        addLoop({0, 1, 2, 3}, 0.);
        addLoop({0, 4, 5, overlap ? 1 : 6}, 5. * surface->uPeriod());
        const auto sheet = Body::buildSheet(points, edges, {face});
        require(checkBody(sheet).empty(), "contorni con vertici condivisi geometricamente incoerenti");
        const auto issues = checkBody(sheet, {true, true});
        if (overlap)
            require(issues.size() == 1 && issues.front().code == CheckCode::LoopsCross,
                    "sovrapposizione di contorni periodici non rilevata");
        else
            require(issues.empty(), "un solo vertice condiviso scambiato per sovrapposizione");
    }
}

void checkWoundLoopCrossing() {
    for (bool torus : {false, true}) {
        const SurfacePtr surface = torus ? SurfacePtr(std::make_shared<ToroidalSurface>(Frame3(), 20., 3.)) :
            std::make_shared<CylindricalSurface>(Frame3(), 2.);
        const double period = surface->uPeriod();
        const double pitch = torus ? 1. / 11. * surface->vPeriod() : 1.;
        const double width = 0.35 * pitch;
        for (double turns : {-20., 0., 20.}) {
            for (bool crossing : {false, true}) {
                TrimCheckSheet sheet(surface);
                // Una striscia elicoidale semplice: larghezza inferiore al passo.
                sheet.addLoop({{0., 0.}, {10. * period, 10. * pitch},
                               {10. * period, 10. * pitch + width}, {0., width}});
                const double y = (crossing ? 0.4 : 0.65) * pitch;
                const double top = y + 0.1 * pitch;
                const Vec2 phase(turns * period, torus ? -turns * surface->vPeriod() : 0.);
                sheet.addLoop({{.45 * period, y}, {.45 * period, top},
                               {.55 * period, top}, {.55 * period, y}}, phase);
                const auto hit = intersectCurves(*sheet.face.loops[0][0].pcurve, sheet.edges[0].range,
                    *translatedCurve(sheet.face.loops[1][0].pcurve, -phase), sheet.edges[4].range, 1e-9);
                require(hit.points.size() == (crossing ? 1u : 0u), "testimone UV della striscia elicoidale");
                const auto issues = sheet.checkCrossings();
                if (crossing)
                    require(issues.size() == 1 && issues.front().code == CheckCode::LoopsCross,
                            "incrocio lontano dal centro della fin elicoidale non rilevato");
                else
                    require(issues.empty(), "foro interno a una striscia elicoidale rifiutato");
            }
        }
    }
}

void checkOsculatingLoopContact() {
    constexpr int degree = 4;
    constexpr double root = 129. / 256.;
    const std::vector<double> knots{0., 0., 0., 0., 0., 1., 1., 1., 1., 1.};
    for (double gap : {0., 0.0001, -0.0001}) {
        std::vector<Vec2> outer, inner;
        for (int i = 0; i <= degree; ++i) {
            // Quota parabolica comune in X, elevata al quarto grado.
            const auto y = [&](double x0, double dx) {
                return 10. + (3. / 32.) * ((x0 - 5.) * (x0 - 5.) + 2. * (x0 - 5.) * dx * i / degree
                    + dx * dx * i * (i - 1) / (degree * (degree - 1)));
            };
            outer.emplace_back(9. - 8. * i / degree, y(9., -8.));
            // Coefficienti Bernstein della differenza (t-root)^4 + gap.
            inner.emplace_back(2. + 6. * i / degree, y(2., 6.) - std::pow(-root, degree - i) * std::pow(1. - root, i) - gap);
        }
        const auto a = std::make_shared<BSplineCurve<2>>(degree, knots, outer);
        const auto b = std::make_shared<BSplineCurve<2>>(degree, knots, inner);
        if (gap == 0.) {
            const double s = (9. - (2. + 6. * root)) / 8.;
            require(distance(a->point(s), b->point(root)) < 1e-13 &&
                    std::fabs(cross(a->derivative(s), b->derivative(root))) < 1e-12,
                    "testimone analitico della tangenza di ordine quattro");
        }
        TrimCheckSheet sheet(std::make_shared<Plane>(Frame3()));
        sheet.addLoop({{1., 0.}, {9., 0.}, a->point(0.), a->point(1.)}, {}, 2, a);
        sheet.addLoop({{2., 2.}, b->point(0.), b->point(1.), {8., 2.}}, {}, 1, b);
        const auto issues = sheet.checkCrossings();
        if (gap > 0.) require(issues.empty(), "B-spline disgiunte erroneamente rifiutate");
        else require(issues.size() == 1 &&
                     issues.front().code == (gap < 0. ? CheckCode::LoopsCross : CheckCode::LoopCrossingUnresolved),
                     "controllo inconcludente scambiato per assenza di tangenza");
    }
}

// Compose a quadratic arc with q(t)=(t+t^degree)/2 in homogeneous Bernstein form.
std::shared_ptr<const BSplineCurve<2>> pullbackQuadraticArc(int degree, double middleWeight,
                                                         int elevatedDegree = 0) {
    const int curveDegree = std::max(2 * degree, elevatedDegree);
    std::vector<double> knots(2 * (curveDegree + 1), 1.);
    std::fill_n(knots.begin(), curveDegree + 1, 0.);
    std::vector<Vec2> poles;
    std::vector<double> weights;
    for (int i = 0; i <= curveDegree; ++i) {
        const auto monomial = [&](int power) {
            if (power > i) return 0.;
            // Bernstein coefficient binomial(i,power)/binomial(curveDegree,power).
            double value = 1.;
            for (int k = 0; k < power; ++k)
                value *= double(i - k) / (curveDegree - k);
            return value;
        };
        const double q = (monomial(1) + monomial(degree)) / 2.;
        const double squared = (monomial(2) + 2. * monomial(degree + 1) + monomial(2 * degree)) / 4.;
        const double mixed = q - squared;
        const double weight = 1. + 2. * (middleWeight - 1.) * mixed;
        poles.emplace_back((squared + middleWeight * mixed) / weight, middleWeight * mixed / weight);
        if (middleWeight != 1.) weights.push_back(weight);
    }
    return std::make_shared<BSplineCurve<2>>(curveDegree, std::move(knots), std::move(poles), std::move(weights));
}

void checkSharedSplineVertices() {
    const auto a = std::make_shared<BSplineCurve<2>>(2, std::vector<double>{0.,0.,0.,1.,1.,1.},
        std::vector<Vec2>{{0.,0.},{.5,.5},{1.,0.}}, std::vector<double>{1.,2.,1.});
    const auto reversed = BSplineCurve<2>(2, {2.,2.,2.,6.,6.,6.},
        {{1.,0.},{.5,.5},{0.,0.}}, {1.,2.,1.});
    const auto projective = BSplineCurve<2>(2, {0.,0.,0.,1.,1.,1.},
        {{0.,0.},{.5,.5},{1.,0.}}, {1.,4.,4.});
    const auto projectiveReversed = BSplineCurve<2>(2, {2.,2.,2.,6.,6.,6.},
        {{1.,0.},{.5,.5},{0.,0.}}, {1.,4.,4.});
    const auto elevated = std::make_shared<BSplineCurve<2>>(3,
        std::vector<double>{0.,0.,0.,0.,1.,1.,1.,1.},
        std::vector<Vec2>{{0.,0.},{.4,.4},{.6,.4},{1.,0.}}, std::vector<double>{3.,5.,5.,3.});
    const auto polynomial = std::make_shared<BSplineCurve<2>>(2, std::vector<double>{0.,0.,0.,1.,1.,1.},
        std::vector<Vec2>{{0.,0.},{.5,.5},{1.,0.}});
    // A(t) = B(q(t)), q(t) = (t+t^2)/2. q is not projective.
    const auto quadraticParameter = std::make_shared<BSplineCurve<2>>(4,
        std::vector<double>{0.,0.,0.,0.,0.,1.,1.,1.,1.,1.},
        std::vector<Vec2>{{0.,0.},{.125,.125},{1./3.,7./24.},{.625,.375},{1.,0.}});
    // The same composition with the original quadratic rational arc a.
    const auto quadraticRational = std::make_shared<BSplineCurve<2>>(4,
        std::vector<double>{0.,0.,0.,0.,0.,1.,1.,1.,1.,1.},
        std::vector<Vec2>{{0.,0.},{.2,.2},{15./38.,7./19.},{4./7.,3./7.},{1.,0.}},
        std::vector<double>{1.,1.25,19./12.,1.75,1.});
    // Composition with q(t)=(3t+t^3)/4. These are degree-six
    // Bernstein controls, including the homogeneous rational case.
    const std::vector<double> degreeSixKnots{0.,0.,0.,0.,0.,0.,0.,1.,1.,1.,1.,1.,1.,1.};
    const auto cubicParameter = std::make_shared<BSplineCurve<2>>(6, degreeSixKnots,
        std::vector<Vec2>{{0.,0.},{1./8.,1./8.},{1./4.,17./80.},{31./80.,11./40.},
                          {11./20.,3./10.},{3./4.,1./4.},{1.,0.}});
    const auto cubicRational = std::make_shared<BSplineCurve<2>>(6, degreeSixKnots,
        std::vector<Vec2>{{0.,0.},{1./5.,1./5.},{37./114.,17./57.},{53./124.,11./31.},
                          {17./32.,3./8.},{2./3.,1./3.},{1.,0.}},
        std::vector<double>{1.,5./4.,57./40.,31./20.,8./5.,3./2.,1.});
    const auto cubicCut = cubicParameter->insertKnot(.42, 6).insertKnot(.44, 6);
    auto cubicBulged = cubicCut.poles();
    cubicBulged[9][1] += .02;
    const auto cubicNarrow = std::make_shared<BSplineCurve<2>>(6, cubicCut.knots(), cubicBulged);
    const auto quarticParameter = pullbackQuadraticArc(4, 1.);
    const auto quarticRational = pullbackQuadraticArc(4, 2.);
    const auto multipleTargetSpans = std::make_shared<BSplineCurve<2>>(polynomial->insertKnot(.375));
    const auto quarticCut = quarticParameter->insertKnot(.42, 8).insertKnot(.44, 8);
    auto quarticBulged = quarticCut.poles();
    quarticBulged[12][1] += .025;
    const auto quarticNarrow = std::make_shared<BSplineCurve<2>>(8, quarticCut.knots(), quarticBulged);
    const auto quinticParameter = pullbackQuadraticArc(5, 1.);
    const auto quinticRational = pullbackQuadraticArc(5, 2.);
    const auto quinticCut = quinticParameter->insertKnot(.42, 10).insertKnot(.44, 10);
    auto quinticBulged = quinticCut.poles();
    quinticBulged[15][1] += .033;
    const auto quinticNarrow = std::make_shared<BSplineCurve<2>>(10, quinticCut.knots(), quinticBulged);
    const auto sexticParameter = pullbackQuadraticArc(6, 1.);
    const auto septicParameter = pullbackQuadraticArc(7, 1.);
    const auto octicParameter = pullbackQuadraticArc(8, 1.);
    const auto octicRational = pullbackQuadraticArc(8, 2.);
    const auto octicCut = octicParameter->insertKnot(.42, 16).insertKnot(.44, 16);
    auto octicBulged = octicCut.poles();
    octicBulged[24][1] += .04;
    const auto octicNarrow = std::make_shared<BSplineCurve<2>>(16, octicCut.knots(), octicBulged);
    const auto nonicParameter = pullbackQuadraticArc(9, 1.);
    const auto nonicRational = pullbackQuadraticArc(9, 2.);
    const auto tenthDegreeRational = pullbackQuadraticArc(10, 2.);
    // Its pullback under the degree-ten map requires a UV residual of degree 80.
    const auto elevatedTarget = pullbackQuadraticArc(1, 2., 6);
    const auto quadraticReversed = std::make_shared<BSplineCurve<2>>(2,
        std::vector<double>{2.,2.,2.,6.,6.,6.},
        std::vector<Vec2>{{1.,0.},{.5,.5},{0.,0.}});
    const auto cut = quadraticParameter->insertKnot(.42, 4).insertKnot(.44, 4);
    auto bulged = cut.poles();
    bulged[6][1] += .015625;
    const auto quadraticNarrow = std::make_shared<BSplineCurve<2>>(4, cut.knots(), bulged);
    const auto displaced = BSplineCurve<2>(2, {0.,0.,0.,1.,1.,1.}, {{0.,0.},{.5,.5-5e-12},{1.,0.}})
        .insertKnot(.42, 2).insertKnot(.44, 2);
    auto displacedPoles = displaced.poles();
    displacedPoles[3] -= Vec2(0., .01);
    const auto narrow = std::make_shared<BSplineCurve<2>>(2, displaced.knots(), displacedPoles);
    // q(t) = 2t/(1+t). Pull back the knots and multiply each
    // quadratic basis weight by the two corresponding denominators.
    const auto inverseParameter = [](double q) { return q / (2. - q); };
    auto projectiveKnots = displaced.knots();
    for (double &knot : projectiveKnots) knot = inverseParameter(knot);
    std::vector<double> projectiveWeights(displacedPoles.size());
    for (std::size_t i = 0; i < projectiveWeights.size(); ++i)
        projectiveWeights[i] = (1. + projectiveKnots[i + 1]) * (1. + projectiveKnots[i + 2]);
    const auto projectiveNarrow = std::make_shared<BSplineCurve<2>>(
        2, projectiveKnots, displacedPoles, projectiveWeights);
    const auto gap = std::make_shared<BSplineCurve<2>>(2, std::vector<double>{0.,0.,0.,1.,1.,1.},
        std::vector<Vec2>{{0.,0.},{.5,.3},{1.,0.}});
    struct Case {
        const char *name;
        CurvePtr<2> first, second;
        std::optional<CheckCode> issue = CheckCode::LoopsCross;
        bool reverse = false, periodic = false;
    };
    for (const Case &test : std::vector<Case>{
             {"identica", a, a},
             {"inversa con nuovo dominio e nodo", a, std::make_shared<BSplineCurve<2>>(reversed.insertKnot(3.)), CheckCode::LoopsCross, true},
             {"parametro proiettivo", a, std::make_shared<BSplineCurve<2>>(projective)},
             {"parametro proiettivo inverso con nodo", a,
              std::make_shared<BSplineCurve<2>>(projectiveReversed.insertKnot(3.)), CheckCode::LoopsCross, true},
             {"parametro quadratico", quadraticParameter, polynomial},
             {"parametro quadratico con ruoli scambiati", polynomial, quadraticParameter},
             {"parametro quadratico e pesi razionali", quadraticRational, a},
             {"parametro quadratico e verso inverso", quadraticParameter, quadraticReversed, CheckCode::LoopsCross, true},
             {"scarto stretto con parametro quadratico", quadraticNarrow, polynomial, CheckCode::LoopCrossingUnresolved},
             {"parametro cubico", cubicParameter, polynomial},
             {"parametro cubico con ruoli scambiati", polynomial, cubicParameter},
             {"parametro cubico e pesi razionali", cubicRational, a},
             {"parametro cubico e verso inverso", cubicParameter, quadraticReversed, CheckCode::LoopsCross, true},
             {"scarto stretto con parametro cubico", cubicNarrow, polynomial, CheckCode::LoopCrossingUnresolved},
             {"parametro quartico", quarticParameter, polynomial},
             {"parametro quartico con ruoli scambiati", polynomial, quarticParameter},
             {"parametro quartico e pesi razionali", quarticRational, a},
             {"parametro quartico verso più campate", quarticParameter, multipleTargetSpans},
             {"parametro quartico e verso inverso", quarticParameter, quadraticReversed, CheckCode::LoopsCross, true},
             {"scarto stretto con parametro quartico", quarticNarrow, polynomial, CheckCode::LoopCrossingUnresolved},
             {"parametro quintico", quinticParameter, polynomial},
             {"parametro quintico con ruoli scambiati", polynomial, quinticParameter},
             {"parametro quintico e pesi razionali verso più campate", quinticRational,
              std::make_shared<BSplineCurve<2>>(a->insertKnot(.375))},
             {"parametro quintico e verso inverso", quinticParameter, quadraticReversed, CheckCode::LoopsCross, true},
             {"scarto stretto con parametro quintico", quinticNarrow, polynomial, CheckCode::LoopCrossingUnresolved},
             {"parametro sestico", sexticParameter, polynomial},
             {"parametro di settimo grado con ruoli scambiati", polynomial, septicParameter},
             {"parametro di ottavo grado", octicParameter, polynomial},
             {"parametro di ottavo grado e pesi razionali verso più campate", octicRational,
              std::make_shared<BSplineCurve<2>>(a->insertKnot(.375))},
             {"parametro di ottavo grado e verso inverso", octicParameter, quadraticReversed, CheckCode::LoopsCross, true},
             {"scarto stretto con parametro di ottavo grado", octicNarrow, polynomial, CheckCode::LoopCrossingUnresolved},
             {"parametro di nono grado", nonicParameter, polynomial},
             {"parametro di nono grado con ruoli scambiati", polynomial, nonicParameter},
             {"parametro di nono grado e pesi razionali verso più campate", nonicRational,
              std::make_shared<BSplineCurve<2>>(a->insertKnot(.375))},
             {"parametro di nono grado e verso inverso", nonicParameter, quadraticReversed, CheckCode::LoopsCross, true},
             {"parametro di decimo grado e pesi razionali verso più campate", tenthDegreeRational,
              std::make_shared<BSplineCurve<2>>(a->insertKnot(.375))},
             {"residuo razionale di grado 80 con più campate", tenthDegreeRational,
              std::make_shared<BSplineCurve<2>>(elevatedTarget->insertKnot(.375))},
             {"grado elevato", a, elevated},
             {"periodica", a, elevated, CheckCode::LoopsCross, false, true},
             {"scarto stretto", polynomial, narrow, CheckCode::LoopCrossingUnresolved},
             {"scarto stretto con parametro proiettivo", polynomial, projectiveNarrow,
              CheckCode::LoopCrossingUnresolved},
             {"soli estremi in comune", polynomial, gap, std::nullopt}}) {
        const SurfacePtr carrier = test.periodic ? SurfacePtr(std::make_shared<CylindricalSurface>(Frame3(), 2.)) :
                                                   SurfacePtr(std::make_shared<Plane>(Frame3()));
        const std::array<Vec2, 6> uv{{{0.,0.}, {1.,0.}, {1.,4.}, {0.,4.}, {1.,-2.}, {0.,-2.}}};
        std::vector<Vec3> vertices;
        for (const Vec2 &point : uv) vertices.push_back(carrier->point(point.x(), point.y()));
        std::vector<Body::BuildEdge> edges;
        Body::BuildFace face;
        face.surface = carrier;
        const auto addLoop = [&](const std::array<int, 4> &indices, const CurvePtr<2> &spline,
                                 bool reverse, double phase) {
            std::vector<Body::BuildFin> fins;
            for (std::size_t i = 0; i < indices.size(); ++i) {
                int first = indices[i], last = indices[(i + 1) % indices.size()];
                const bool forward = i != 0 || !reverse;
                if (!forward) std::swap(first, last);
                const Vec2 delta = uv[last] - uv[first];
                CurvePtr<2> curve = i == 0 ? spline : std::make_shared<Line<2>>(uv[first], delta);
                const Interval range = i == 0 ? spline->domain() : Interval{0., norm(delta)};
                const CurvePtr<3> edge = test.periodic ? std::make_shared<LiftedTrimLine>(carrier, curve) :
                                                       embedCurve(curve, Frame3());
                fins.push_back({int(edges.size()), forward, translatedCurve(curve, Vec2(phase, 0.)), 0.});
                edges.push_back({first, last, edge, range, 0.});
            }
            face.loops.push_back(std::move(fins));
        };
        addLoop({0, 1, 2, 3}, test.first, false, 0.);
        addLoop({0, 1, 4, 5}, test.second, test.reverse, test.periodic ? 5 * carrier->uPeriod() : 0.);
        const auto sheet = Body::buildSheet(vertices, edges, {face});
        require(checkBody(sheet).empty(), "contorni spline geometricamente incoerenti");
        if (test.second == narrow || test.second == projectiveNarrow) {
            // La finestra (.42,.44) sfugge alle nove proiezioni del candidato.
            const auto proposed = intersectCurves(*polynomial, polynomial->domain(),
                                                  *test.second, test.second->domain(), 1e-10);
            const double witness = test.second == narrow ? .43 : inverseParameter(.43);
            require(proposed.overlap && proposed.points.size() == 2 &&
                    distance(polynomial->point(.43), test.second->point(witness)) > .004,
                    "testimone dello scarto fra due proiezioni consecutive");
        }
        if (test.first == quadraticNarrow) {
            const auto proposed = intersectCurves(*test.first, test.first->domain(),
                                                   *test.second, test.second->domain(), 1e-10);
            require(proposed.overlap && proposed.points.size() == 2 &&
                    distance(test.first->point(.43), test.second->point(.5 * (.43 + .43 * .43))) > .005,
                    "scarto quadratico fra i campioni");
        }
        if (test.first == cubicNarrow) {
            constexpr double t = .43;
            const auto proposed = intersectCurves(*test.first, test.first->domain(),
                                                   *test.second, test.second->domain(), 1e-10);
            require(proposed.overlap && proposed.points.size() == 2 &&
                    distance(test.first->point(t), test.second->point((3. * t + t * t * t) / 4.)) > .006,
                    "scarto cubico fra i campioni");
        }
        if (test.first == quarticNarrow) {
            constexpr double t = .43;
            const auto proposed = intersectCurves(*test.first, test.first->domain(),
                                                   *test.second, test.second->domain(), 1e-10);
            require(proposed.overlap && proposed.points.size() == 2 &&
                    distance(test.first->point(t), test.second->point((t + t * t * t * t) / 2.)) > .006,
                    "scarto quartico fra i campioni");
        }
        if (test.first == quinticNarrow) {
            constexpr double t = .43;
            const auto proposed = intersectCurves(*test.first, test.first->domain(),
                                                   *test.second, test.second->domain(), 1e-10);
            require(proposed.overlap && proposed.points.size() == 2 &&
                    distance(test.first->point(t), test.second->point((t + t * t * t * t * t) / 2.)) > .008,
                    "scarto quintico fra i campioni");
        }
        if (test.first == octicNarrow) {
            constexpr double t = .43;
            const auto proposed = intersectCurves(*test.first, test.first->domain(),
                                                   *test.second, test.second->domain(), 1e-10);
            require(proposed.overlap && proposed.points.size() == 2 &&
                    distance(test.first->point(t), test.second->point((t + std::pow(t, 8)) / 2.)) > .007,
                    "scarto di ottavo grado fra i campioni");
        }
        const auto issues = checkBody(sheet, {true, true});
        require(test.issue ? issues.size() == 1 && issues.front().code == *test.issue : issues.empty(), test.name);
    }
}

void checkClosedSplineContours() {
    const auto outer = std::make_shared<BSplineCurve<2>>(2,
        std::vector<double>{0.,0.,0.,.25,.25,.5,.5,.75,.75,1.,1.,1.},
        std::vector<Vec2>{{0.,0.},{1.,0.},{2.,0.},{2.,1.},{2.,2.},{1.,2.},{0.,2.},{0.,1.},{0.,0.}});
    auto reversed = outer->poles();
    std::reverse(reversed.begin(), reversed.end());
    const auto duplicate = std::make_shared<BSplineCurve<2>>(2,
        std::vector<double>{2.,2.,2.,3.,3.,4.,4.,5.,5.,6.,6.,6.}, reversed);
    const auto tangent = std::make_shared<BSplineCurve<2>>(2,
        std::vector<double>{0.,0.,0.,.25,.25,.75,.75,1.,1.,1.},
        std::vector<Vec2>{{0.,0.},{.25,.5},{.5,1.},{.75,.75},{1.,.5},{.5,.25},{0.,0.}});
    for (bool coincident : {true, false}) {
        const CurvePtr<2> second = coincident ? duplicate : tangent;
        const std::vector<Body::BuildEdge> edges{
            {0, 0, embedCurve(outer, Frame3()), outer->domain()},
            {0, 0, embedCurve(second, Frame3()), second->domain()}
        };
        const Body::BuildFace face{std::make_shared<Plane>(Frame3()), true,
                                    {{{0, true, outer}}, {{1, true, second}}}};
        const auto sheet = Body::buildSheet({{0.,0.,0.}}, edges, {face});
        require(checkBody(sheet).empty(), "contorni chiusi con geometria incoerente");
        const auto issues = checkBody(sheet, {true, true});
        if (coincident)
            require(issues.size() == 1 && issues.front().code == CheckCode::LoopsCross,
                    "due bordi chiusi sovrapposti con lo stesso vertice di giuntura");
        else
            require(issues.empty(), "il solo vertice di giuntura non è una sovrapposizione");
    }
}

void checkClosedSplineExtentBetweenSeamSamples() {
    // Le coordinate sono F(t) e t*F(t), dove
    // F(t) = 1920*t*(t-1/4)*(t-1/2)*(t-3/4)*(t-1).
    std::vector<double> knots(14, 0.);
    std::fill(knots.begin() + 7, knots.end(), 1.);
    const auto spline = std::make_shared<BSplineCurve<2>>(6, knots, std::vector<Vec2>{
        {0., 0.}, {30., 0.}, {-40., 12.}, {0., -39.}, {40., 52.}, {-30., -30.}, {0., 0.}});
    for (double t : {0., .25, .5, .75, 1.})
        require(norm(spline->point(t)) < 1e-12, "le sonde precedenti ricadono sulla giuntura");
    require(norm(spline->point(.125)) > 1., "il contorno si discosta fra due ritorni alla giuntura");

    const auto intersection = intersectCurvesForLoopCheck(*spline, spline->domain(),
                                                          *spline, spline->domain(), 1e-9, 1e-10);
    require(intersection.hits.overlap && intersection.overlapPoint && !intersection.unresolvedOverlap,
            "i contorni coincidenti si estendono fra due ritorni alla giuntura");
}

void checkConicIntersectionAtTrimmedEnd() {
    const double centerOffset = 81.980312105371965, radius = 100.;
    const double corner = (centerOffset + std::sqrt(2. * radius * radius - centerOffset * centerOffset)) / 2.;
    const double start = std::atan2(corner, centerOffset - corner);
    const auto top = makeCircle(Vec2(0., centerOffset), radius);
    const auto left = makeCircle(Vec2(-centerOffset, 0.), radius);
    const Interval topArc{-1.57, 4.1};
    const Interval leftArc{start + 1e-12, 4.54};
    constexpr double tolerance = 1e-9;
    const auto hit = intersectCurves(top, topArc, left, leftArc, tolerance);
    const auto reverse = intersectCurves(left, leftArc, top, topArc, tolerance);
    require(hit.points.size() == 1 && reverse.points.size() == 1,
            "contatto tra archi all'estremo con entrambi gli ordini");
    require(distance(hit.points.front().point, left.point(leftArc.lo)) <= tolerance,
            "il contatto coincide con l'estremo del tratto rifilato");
    require(intersectCurves(top, topArc, left, {start + 1e-8, leftArc.hi}, tolerance).points.empty(),
            "estremo separato oltre tolleranza non produce un contatto");
}

void checkSplineWindows() {
    const auto uv = std::make_shared<BSplineCurve<2>>(2, std::vector<double>{0,0,0,.2,.6,.6,1,1,1},
        std::vector<Vec2>{{0,1},{1,4},{2,-5},{3,0},{4,7},{5,2}}, std::vector<double>{1,.7,1,2,4,1});
    for (const Interval range : {Interval{0,1}, Interval{.2,.6}, Interval{.24,.39}, Interval{.12,.82}, Interval{.6,.6}}) {
        const auto box = conservativePCurveBox(uv, range);
        const auto lifted = embedCurve(uv, Frame3());
        const auto reference = curveBox(*lifted, range);
        require(box && distance(box->lo, reference.lo) == 0. && distance(box->hi, reference.hi) == 0.,
                "limiti UV equivalenti alla spline immersa nel piano XY");
        for (int j = 0; j <= 100; ++j) {
            const auto p = uv->point(range.lo + range.length() * j / 100.);
            for (int d = 0; d < 2; ++d)
                require(p[d] >= box->lo[d] - 1e-13 && p[d] <= box->hi[d] + 1e-13, "campata esclusa dal box UV");
        }
    }
    require(!conservativePCurveBox(uv, {-.01,1}), "nessuna esclusione fuori dominio");
}

void checkMeasuredTrimReuse() {
    const auto plane = [](double z) {
        return std::make_shared<BSplineSurface>(1, 1, std::vector<double>{0,0,1,1}, std::vector<double>{0,0,1,1},
            2, 2, std::vector<Vec3>{{0,0,z},{0,1,z},{1,0,z},{1,1,z}});
    };
    auto body = rectangle(plane(0), {0,1}, {0,1});
    const auto face = body.faces().front();
    detail::CheckReuse reuse(true);
    require(checkBody(body).empty() && !reuse.previous.empty(), "misure memorizzate nella sequenza");
    require(checkBody(body).empty(), "riuso sullo stesso corpo");
    body.face(face).surface = plane(.01);
    require(!checkBody(body).empty(), "il nuovo supporto invalida la misura precedente");
    body.face(face).surface = plane(0);
    require(checkBody(body).empty(), "ripristino del supporto");
    const auto id = body.fins().front();
    auto &fin = body.fin(id);
    const auto &edge = body.edge(fin.edge);
    const auto a = fin.pcurve->point(edge.range.lo), b = fin.pcurve->point(edge.range.hi);
    fin.pcurve = std::make_shared<BSplineCurve<2>>(1, std::vector<double>{0,0,1,1},
        std::vector<Vec2>{a + Vec2(.001,0), b + Vec2(.001,0)});
    fin.pcurveTolerance = .002;
    require(checkBody(body).empty(), "scarto dichiarato entro budget");
    fin.pcurveTolerance = 0.;
    require(!checkBody(body).empty(), "il budget si controlla di nuovo anche con la stessa geometria");
}

int main(){try{
    checkSplineWindows();
    checkMeasuredTrimReuse();
    checkConicIntersectionAtTrimmedEnd();
    checkClosedSplineExtentBetweenSeamSamples();
    checkSharedSplineVertices();
    checkClosedSplineContours();
    checkMissingLoopPCurve();
    checkSharedLoopVertices();
    checkWoundLoopCrossing();
    checkOsculatingLoopContact();
    checkNarrowLoopCrossing();
    checkPeriodicLoopCrossing(std::make_shared<CylindricalSurface>(Frame3(), 2.));
    checkPeriodicLoopCrossing(std::make_shared<ToroidalSurface>(Frame3(), 20., 3.));
    // Una singola pezza Bezier molto piu' grande della faccia: anche la
    // suddivisione del box sul ritaglio deve conservare tutto il materiale.
    const std::vector<double> knots{0,0,0,1,1,1};std::vector<Vec3> poles;std::vector<double> weights;
    for(int i=0;i<3;++i)for(int j=0;j<3;++j){poles.emplace_back(50*i,50*j,i==1&&j==1?20.:0.);weights.push_back(1.+.1*i+.05*j);}
    for(bool rational:{false,true}) {
        auto surface=std::make_shared<BSplineSurface>(2,2,knots,knots,3,3,poles,rational?weights:std::vector<double>{});
        const Interval u{.4,.43},v{.2,.22};const auto face=rectangle(surface,u,v);const auto box=faceBox(face,face.faces()[0]);
        const auto other=rectangle(surface,{.6,.63},v);
        const auto shifted=faceBox(other,other.faces()[0]);
        const auto again=faceBox(face,face.faces()[0]);
        require(shifted.lo.x()>box.hi.x(),"finestra UV cambiata ignorata");
        require(distance(box.lo,again.lo)==0. && distance(box.hi,again.hi)==0.,"box di ritorno diverso");
        require(box.hi.x()-box.lo.x()<10&&box.hi.y()-box.lo.y()<10,"box locale invece del carrier intero");
        for(int i=0;i<=80;++i)for(int j=0;j<=80;++j){const auto p=surface->point(u.lo+u.length()*i/80.,v.lo+v.length()*j/80.);for(int axis=0;axis<3;++axis)require(p[axis]>=box.lo[axis]&&p[axis]<=box.hi[axis],"punto interno escluso dal box");}
        const auto whole=rectangle(surface,{0,1},{0,1});const auto all=faceBox(whole,whole.faces()[0]);require(all.lo.x()<=0&&all.hi.x()>=100,"carrier completo conservato quando richiesto");
    }
    // Ritagli periodici locali: coordinate delle fin in periodi diversi,
    // rotazione del carrier e verso della faccia invertito. Il box include
    // tutta la pezza senza includere il lato opposto del carrier.
    std::vector<SurfacePtr> periodic{
        std::make_shared<ToroidalSurface>(Frame3(),20.,3.),
        std::make_shared<RevolutionSurface>(std::make_shared<Circle<3>>(
            Vec3(-195,0,50),Vec3(1,0,0),Vec3(0,0,1),250.),Vec3(),Vec3(0,0,1))};
    for(const auto &surface:periodic) {
        const Interval u{-.08,.08},v{-.02,.02};auto patch=rectangle(surface,u,v);
        int n=0;
        for(auto fin:patch.fins()) {
            const Vec2 shift((n%2)*surface->uPeriod(),(n%3)*surface->vPeriod());
            patch.fin(fin).pcurve=translatedCurve(patch.fin(fin).pcurve,shift);++n;
        }
        const auto box=faceBox(patch,patch.faces()[0]);
        require(box.hi.x()-box.lo.x()<2&&box.hi.y()-box.lo.y()<10,"ritaglio periodico non limitato");
        for(int i=0;i<=80;++i)for(int j=0;j<=80;++j) {
            const auto p=surface->point(u.lo+u.length()*i/80.,v.lo+v.length()*j/80.);
            for(int k=0;k<3;++k)require(p[k]>=box.lo[k]&&p[k]<=box.hi[k],"punto periodico perso");
        }
        const auto rotated=transformBody(patch,Transform3::rotation(Vec3(),Vec3(0,0,1),kPi));
        require(!box.overlaps(faceBox(rotated,rotated.faces()[0])),"copie opposte falsamente sovrapposte");
        // Un foro sul carrier completo ha orientamento opposto: restringere
        // al foro perderebbe la maggior parte della faccia.
        auto complement=patch;complement.face(complement.faces()[0]).sense=false;
        const auto all=faceBox(complement,complement.faces()[0]);
        require(all.lo.x()<0&&all.hi.x()>0,"complemento periodico ristretto al foro");
        auto missing=patch;missing.fin(missing.fins()[0]).pcurve.reset();
        const auto conservative=faceBox(missing,missing.faces()[0]);
        require(conservative.lo.x()<0,"seam senza SP-curve deve restare conservativo");
    }
    // Una fascia che avvolge il toro non e' una pezza locale.
    auto belt=rectangle(periodic.front(),{0.,kTwoPi},{-.1,.1});
    const auto beltBox=faceBox(belt,belt.faces()[0]);
    require(beltBox.lo.x()<-20&&beltBox.hi.x()>20,"fascia periodica troncata");
    // Riproduzione sintetica HoneyRepeat: tredici solidi chiusi da due
    // rivoluzioni concentriche; due istanze circolari non si intersecano.
    // Il carrier esterno ha un meridiano periodico che attraversa l'asse:
    // avviare il marching sull'intero carrier rende questa prova lentissima.
    std::vector<Body> blocks;
    for(int i=0;i<13;++i)blocks.push_back(makeBox(Frame3({40,-3,2.+7*i},{0,0,1},{1,0,0}),20,6,5));
    std::vector<const Body*> operands;for(const auto &b:blocks)operands.push_back(&b);
    const auto source=Body::collect(operands);
    const auto inner=rectangle(periodic.back(),{-.2,.2},{-.21,.21});
    const auto outerSurface=std::make_shared<RevolutionSurface>(std::make_shared<Circle<3>>(
        Vec3(-195,0,50),Vec3(1,0,0),Vec3(0,0,1),251.),Vec3(),Vec3(0,0,1));
    const auto outer=rectangle(outerSurface,{-.2,.2},{-.21,.21});
    const auto trimmed=trimSolidBetweenFaces(source,inner,outer);
    require(trimmed.shells().size()==13&&checkBody(trimmed,{true,true}).empty(),"13 solidi sintetici tagliati");
    const auto opposite=transformBody(trimmed,Transform3::rotation(Vec3(),Vec3(0,0,1),kPi));
    BooleanOptions options;options.threads=1;
    const auto copies=booleanOperation(trimmed,opposite,BooleanOperation::Unite,options);
    require(copies.shells().size()==26&&checkBody(copies,{true,true}).empty(),"26 solidi nella ripetizione sintetica");
    // Picco di una SP-curve fra due campioni uniformi: il box deve usare
    // l'inviluppo della curva, non perdere il picco stretto del ritaglio.
    auto plane=std::make_shared<BSplineSurface>(1,1,std::vector<double>{0,0,1,1},std::vector<double>{0,0,1,1},2,2,
        std::vector<Vec3>{{0,0,0},{0,100,0},{100,0,0},{100,100,0}});
    for (const auto &point : std::vector<Vec3>{{41,21,0},{60,21,10},{41,60,10},{60,60,10},{-10,-10,2}}) {
        const auto projection = projectPoint(*plane, point, {.4,.43}, {.2,.22});
        const Vec3 expected(std::clamp(point.x(),40.,43.),std::clamp(point.y(),20.,22.),0.);
        require(distance(projection.point,expected)<1e-9,"minimo interno, su bordo o angolo del dominio limitato");
    }
    std::vector<Vec3> vertices{{40,20,0},{43,20,0},{43,22,0},{40,22,0}};std::vector<Body::BuildEdge> edges;std::vector<CurvePtr<2>> pcs;
    const auto addLine=[&](int a,int b){const auto d=vertices[b]-vertices[a];edges.push_back({a,b,std::make_shared<Line<3>>(vertices[a],normalized(d)),{0,norm(d)},0});pcs.push_back(std::make_shared<BSplineCurve<2>>(1,std::vector<double>{0,0,norm(d),norm(d)},std::vector<Vec2>{{vertices[a].x()/100,vertices[a].y()/100},{vertices[b].x()/100,vertices[b].y()/100}}));};
    addLine(0,1);addLine(1,2);
    const std::vector<double> spikeKnots{0,0,.5036,.5037,.5038,1,1};
    const std::vector<Vec2> spike{{.43,.22},{.41501,.22},{.415,.8},{.41499,.22},{.4,.22}};std::vector<Vec3> mapped;for(const auto &p:spike)mapped.emplace_back(100*p.x(),100*p.y(),0);
    edges.push_back({2,3,std::make_shared<BSplineCurve<3>>(1,spikeKnots,mapped),{0,1},0});pcs.push_back(std::make_shared<BSplineCurve<2>>(1,spikeKnots,spike));addLine(3,0);
    Body::BuildFace f;f.surface=plane;f.loops={{{0,true,pcs[0],0},{1,true,pcs[1],0},{2,true,pcs[2],0},{3,true,pcs[3],0}}};
    auto sharp=Body::buildSheet(vertices,edges,{f});const auto box=faceBox(sharp,sharp.faces()[0]);require(box.hi.y()>=80&&box.hi.x()-box.lo.x()<10,"picco UV non perso e box stretto");
    // Una curva UV generica o assente non autorizza una finestra ridotta:
    // mantieni il carrier completo anche se gli altri tre bordi sono noti.
    f.loops[0][2].pcurve = std::make_shared<GenericPCurve>(pcs[2]);
    auto generic = Body::buildSheet(vertices,edges,{f});
    require(faceBox(generic,generic.faces()[0]).hi.y()>=100,"carrier completo con SP-curve generica");
    f.loops[0][2].pcurve.reset();
    auto missing = Body::buildSheet(vertices,edges,{f});
    require(faceBox(missing,missing.faces()[0]).hi.y()>=100,"carrier completo con SP-curve assente");
    // Gli estremi della bisezione devono appartenere al tratto accettato:
    // la media fra l'ultimo punto interno e quello esterno puo' arrotondarsi
    // sul lato sbagliato e bloccare il successivo trasferimento SP-curve.
    const BSplineSurface unitPlane(1,1,{0,0,1,1},{0,0,1,1},2,2,
        {{0,0,0},{0,1,0},{1,0,0},{1,1,0}});
    constexpr double tolerance=1e-6;
    for(double root:{.12,.25,.33,.43,.51,.61,.76,.93})for(double slope:{1e-5,1.7e-5,3e-5}) {
        const BSplineCurve<3> crossing(1,{0,0,1,1},{{0,.5,-slope*root},{1,.5,slope*(1-root)}});
        const auto ranges=curveOnSurface(crossing,{0,1},unitPlane,tolerance);
        require(ranges.size()==1,"tratto vicino al piano non trovato");
        for(const auto &range:ranges)for(double t:{range.lo,range.hi})
            require(std::fabs(crossing.point(t).z())<=tolerance,"estremo del tratto oltre la tolleranza originale");
    }
    // L'indice deve restituire lo stesso minimo del confronto completo,
    // anche escludendo un ciclo e con le traslazioni delle superfici periodiche.
    std::vector<detail::CyclePointIndex::Point> points;
    for(int c=0;c<80;++c)for(int i=0;i<24;++i)
        points.push_back({Vec2(.03*c+.007*std::cos(i),.02*(c%7)+.009*std::sin(i)),c});
    const detail::CyclePointIndex index(points);
    for(int k=0;k<120;++k)for(const Vec2 shift:std::vector<Vec2>{{0,0},{1,0},{-1,0},{0,1},{0,-1},{1,1},{-1,-1}}) {
        const Vec2 query(.019*k,.017*(k%11));const int excluded=k%80;double brute=1e300;
        for(const auto &p:points)if(p.cycle!=excluded)brute=std::min(brute,distance(query,p.uv+shift));
        require(index.nearest(query,excluded,shift)==brute,"minimo indicizzato diverso dalla ricerca completa");
    }
    double allNearest=1e300;
    for(const auto &p:points)allNearest=std::min(allNearest,distance(Vec2(.4,.08),p.uv));
    require(index.nearest({.4,.08},-1)==allNearest,"ricerca senza esclusioni");
    require(detail::CyclePointIndex({{{0,0},3}}).nearest({0,0},3)==1e300,"ciclo unico escluso");
    require(detail::CyclePointIndex({}).nearest({0,0},0)==1e300,"indice vuoto");
    std::cout<<"PASS loop periodici, picchi dei trim, box NURBS, estremi coincidenti e 840 minimi UV identici al confronto completo\n";return 0;
}catch(const std::exception &e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}

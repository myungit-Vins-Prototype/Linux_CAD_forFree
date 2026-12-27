#include "fk_body_check.h"
#include "fk_helix.h"
#include "fk_mass.h"
#include "fk_nurbs.h"
#include "fk_sweep.h"
#include "fk_revolve.h"
#include "fk_precision.h"
#include "fk_test.h"
using namespace ForgeCad::Kernel;
using namespace fktest;
namespace {
// Costruttori locali: questo target non dipende dagli helper OCCT.
ProfileSegment lineSegment(const Vec2 &a, const Vec2 &b) {
    return {std::make_shared<Line<2>>(a, b - a), {0.0, distance(a, b)}};
}
ProfileSegment arcSegment(const Vec2 &center, double radius, double from, double to) {
    return {std::make_shared<Circle<2>>(makeCircle(center, radius)), {from, to}};
}
ProfileRegion circleRegion(double r, double hole = 0.0) {
    ProfileRegion region;
    region.outer.segments = {arcSegment(Vec2(0, 0), r, 0.0, kTwoPi)};
    if (hole > 0.0)
        region.holes.push_back(reversed(ProfileLoop{{arcSegment(Vec2(0, 0), hole, 0.0, kTwoPi)}}));
    return region;
}
} // namespace
namespace {
ProfileRegion k2Disk(const Vec2 &center, double radius, double hole = 0.0) {
    ProfileRegion p;
    p.outer.segments = {arcSegment(center, radius, 0, kTwoPi)};
    if (hole > 0)
        p.holes = {reversed(ProfileLoop{{arcSegment(center, hole, 0, kTwoPi)}})};
    return p;
}
} // namespace

FK_TEST(SweepRejectsGlobalTurnOverlap) {
    for (double scale : {0.01, 1.0, 10.0})
        for (int pose = 0; pose < 2; ++pose) {
            HelixSpec spec;
            spec.radius = scale;
            spec.pitch = .1 * scale;
            spec.turns = 2;
            if (pose)
                spec.frame = Frame3(Vec3(13, -7, 5), normalized(Vec3(1, 2, 3)), Vec3(0, 1, 0));
            const auto h = std::make_shared<HelixCurve>(spec);
            const Frame3 start(h->point(0), h->derivative(0), spec.frame.xDir());
            FK_CHECK_THROWS(sweepRegions(start, {circleRegion(.5 * scale)}, {{h, h->domain()}}));
        }
    // Riproduttore originale: quattro giri e volume maggiore del box contenitore.
    HelixSpec spec;
    spec.radius = 1;
    spec.pitch = .1;
    spec.turns = 4;
    const auto h = std::make_shared<HelixCurve>(spec);
    const Frame3 start(h->point(0), h->derivative(0), Vec3(1, 0, 0));
    FK_CHECK_THROWS(sweepRegions(start, {circleRegion(.5)}, {{h, h->domain()}}));
    // Dividere il percorso non deve occultare l'incrocio.
    const double mid = .5 * h->domain().hi;
    FK_CHECK_THROWS(sweepRegions(start, {circleRegion(.5)}, {{h, {0, mid}}, {h, {mid, h->domain().hi}}}));
    // Il foro non rimuove l'intersezione fra gli anelli delle spire.
    FK_CHECK_THROWS(sweepRegions(start, {circleRegion(.5, .2)}, {{h, h->domain()}}));
}

FK_TEST(SweepRejectsSingleFaceAndCapSideOverlap) {
    HelixSpec spec;
    spec.radius = 1;
    spec.pitch = .1;
    spec.turns = 2;
    const auto h = std::make_shared<HelixCurve>(spec);
    const Frame3 start(h->point(0), h->derivative(0), Vec3(1, 0, 0));
    // Unica faccia laterale: due parti lontane dello stesso ribbon si
    // attraversano.
    ProfileLoop ribbon;
    ribbon.segments = {lineSegment(Vec2(0, -.5), Vec2(0, .5))};
    FK_CHECK_THROWS(sweepChains(start, {ribbon}, {{h, h->domain()}}, SweepOrientation::Frenet));
    const auto circle = std::make_shared<Circle<3>>(Vec3(), Vec3(1, 0, 0), Vec3(0, 1, 0), 3);
    const Frame3 section(circle->point(0), circle->derivative(0), Vec3(1, 0, 0));
    // Un arco quasi chiuso resta valido: la coordinata angolare e' unica,
    // anche quando i centri delle due teste sono piu' vicini del diametro.
    const auto closeCaps = sweepRegions(section, {circleRegion(.5)}, {{circle, {0, kTwoPi - .1}}});
    FK_CHECK(checkBody(closeCaps).empty());
    FK_CHECK_NEAR(massProperties(closeCaps).volume, kPi * .25 * 3 * (kTwoPi - .1), 1e-8);
    // Elica aperta: il coperchio finale interseca il lato del giro precedente.
    // Il testimone sul carrier effettivo ha capRadius=.400013<.5.
    HelixSpec endSpec;
    endSpec.radius = 1;
    endSpec.pitch = .1;
    endSpec.turns = 1.125;
    const auto endPath = std::make_shared<HelixCurve>(endSpec);
    const Frame3 endSection(endPath->point(0), endPath->derivative(0), Vec3(1, 0, 0));
    FK_CHECK_THROWS(
        sweepRegions(endSection, {circleRegion(.5)}, {{endPath, endPath->domain()}}, SweepOrientation::Frenet));
    const auto valid = sweepRegions(section, {circleRegion(.1)}, {{circle, {0, kTwoPi - .1}}});
    FK_CHECK(checkBody(valid).empty());
    FK_CHECK_NEAR(massProperties(valid).volume, kPi * .01 * 3 * (kTwoPi - .1), 1e-9);
}

FK_TEST(SweepChecksDifferentRegionsAcrossTurns) {
    HelixSpec spec;
    spec.radius = 4;
    spec.pitch = .5;
    spec.turns = 2;
    const auto h = std::make_shared<HelixCurve>(spec);
    const Frame3 start(h->point(0), h->derivative(0), Vec3(1, 0, 0));
    const auto low = k2Disk(Vec2(0, -.25), .1), high = k2Disk(Vec2(0, .25), .1);
    // Ogni tubo isolato e' valido; solo le due regioni assieme si attraversano.
    for (const auto &p : {low, high}) {
        const auto body = sweepRegions(start, {p}, {{h, h->domain()}}, SweepOrientation::Frenet);
        FK_CHECK(checkBody(body).empty());
        FK_CHECK(massProperties(body).volume > 0);
    }
    FK_CHECK_THROWS(sweepRegions(start, {low, high}, {{h, h->domain()}}, SweepOrientation::Frenet));
    const auto separated = sweepRegions(start, {k2Disk(Vec2(-.3, 0), .1), k2Disk(Vec2(.3, 0), .1)}, {{h, h->domain()}},
                                        SweepOrientation::Frenet);
    FK_CHECK(checkBody(separated).empty());
    FK_CHECK_NEAR(massProperties(separated).volume, 2 * kPi * .01 * h->length(), 1e-7);
}

FK_TEST(SweepGlobalCheckPreservesClosedSeamsAndRepresentations) {
    const auto circle = std::make_shared<Circle<3>>(Vec3(), Vec3(1, 0, 0), Vec3(0, 1, 0), 3);
    const Frame3 start(circle->point(0), circle->derivative(0), Vec3(1, 0, 0));
    const auto nurbs = std::make_shared<BSplineCurve<3>>(toBSpline(*circle, 0, kTwoPi));
    for (int representation = 0; representation < 2; ++representation) {
        const CurvePtr<3> path = representation ? std::static_pointer_cast<const Curve<3>>(nurbs) : circle;
        for (int split = 0; split < 2; ++split) {
            std::vector<PathSegment> pieces;
            if (split)
                pieces = {{path, {0, kPi}}, {path, {kPi, kTwoPi}}};
            else
                pieces = {{path, {0, kTwoPi}}};
            const auto body = sweepRegions(start, {circleRegion(.5, .2)}, pieces);
            FK_CHECK(checkBody(body).empty());
            FK_CHECK_NEAR(massProperties(body).volume, 2 * kPi * kPi * 3 * (.25 - .04), 1e-7);
        }
    }
}

FK_TEST(SweepGlobalCheckPreservesSeparatedInterleavedRegions) {
    HelixSpec spec;
    spec.radius = 4;
    spec.pitch = .5;
    spec.turns = 2;
    const auto path = std::make_shared<HelixCurve>(spec);
    const Frame3 start(path->point(0), path->derivative(0), Vec3(1, 0, 0));
    // Le due famiglie restano separate: distanza fra curvecentro >.2495,
    // somma raggi=.2. L'inviluppo convesso comune invece si sovrappone.
    const auto body = sweepRegions(start, {k2Disk(Vec2(0, -.375), .1), k2Disk(Vec2(0, .375), .1)},
                                   {{path, path->domain()}}, SweepOrientation::Frenet);
    FK_CHECK(checkBody(body).empty());
    FK_CHECK_NEAR(massProperties(body).volume, 2 * kPi * .01 * path->length(), 1e-7);
}

FK_TEST(SweepGlobalCheckPreservesRankTwoSheet) {
    ProfileLoop profile;
    profile.segments = {{std::make_shared<BSplineCurve<2>>(2, std::vector<double>{0, 0, 0, 1, 1, 1},
                                                           std::vector<Vec2>{{-1, 0}, {0, .2}, {1, 0}}),
                         {0, 1}}};
    const auto body = sweepChains(Frame3(Vec3(), Vec3(0, 1, 0), Vec3(1, 0, 0)), {profile},
                                  {{std::make_shared<Line<3>>(Vec3(), Vec3(0, 0, 1)), {0, 2}}});
    FK_CHECK(body.isSheet());
    FK_CHECK(checkBody(body).empty());
    double area = 0;
    for (auto face : body.faces())
        area += faceArea(body, face);
    FK_CHECK_NEAR(area, 4, 1e-10);
}

FK_TEST(SweepGlobalCheckRejectsDuplicateMaterial) {
    const auto path = std::make_shared<Line<3>>(Vec3(), Vec3(0, 0, 1));
    const Frame3 frame;
    const std::vector<PathSegment> segments{{path, {0, 2}}};
    FK_CHECK_THROWS(sweepRegions(frame, {k2Disk(Vec2(), 2), k2Disk(Vec2(), .5)}, segments));
    FK_CHECK_THROWS(sweepRegions(frame, {k2Disk(Vec2(), 1), k2Disk(Vec2(), 1)}, segments));
    auto invalid = k2Disk(Vec2(), 2);
    invalid.holes = {reversed(ProfileLoop{{arcSegment(Vec2(3, 0), .2, 0, kTwoPi)}})};
    FK_CHECK_THROWS(sweepRegions(frame, {invalid}, segments));
    invalid = k2Disk(Vec2(), 2, 1);
    invalid.holes.push_back(reversed(ProfileLoop{{arcSegment(Vec2(), .5, 0, kTwoPi)}}));
    FK_CHECK_THROWS(sweepRegions(frame, {invalid}, segments));
    // L'isola nel foro e' una regione distinta valida, senza materiale duplicato.
    const auto body = sweepRegions(frame, {k2Disk(Vec2(), 2, 1), k2Disk(Vec2(), .5)}, segments);
    FK_CHECK(checkBody(body).empty());
    FK_CHECK_NEAR(massProperties(body).volume, kPi * (4 - 1 + .25) * 2, 1e-9);
}

FK_TEST(SweepGlobalFailureDoesNotPublishAliases) {
    HelixSpec spec;
    spec.radius = 1;
    spec.pitch = .1;
    spec.turns = 2;
    const auto path = std::make_shared<HelixCurve>(spec);
    const Frame3 start(path->point(0), path->derivative(0), Vec3(1, 0, 0));
    FaceAliases labels{{"stale"}};
    FK_CHECK_THROWS(
        sweepRegions(start, {circleRegion(.5)}, {{path, path->domain()}}, SweepOrientation::Frenet, &labels));
    FK_CHECK(labels.empty());
}

namespace {
struct SweepPath {
    Frame3 frame;
    bool rational;
    std::vector<PathSegment> segments;
    int cuts = 2;

    Vec3 point(double x, double y) const { return frame.origin() + x * frame.xDir() + y * frame.yDir(); }
    void line(Vec3 p, Vec3 q) {
        for (int i = 0; i < cuts; ++i) {
            const auto u = p+(q-p)*(double(i)/cuts), v = p+(q-p)*(double(i+1)/cuts);
            segments.push_back({std::make_shared<Line<3>>(u, v-u), {0., distance(u,v)}});
        }
    }
    void arc(Vec3 center, double radius, double start, double span) {
        auto x = std::cos(start)*frame.xDir() + std::sin(start)*frame.yDir();
        auto y = -std::sin(start)*frame.xDir() + std::cos(start)*frame.yDir();
        auto circle = std::make_shared<Circle<3>>(center,x,y,radius);
        if (rational) {
            auto curve = std::make_shared<BSplineCurve<3>>(toBSpline(*circle,0,span));
            segments.push_back({curve,curve->domain()});
        } else {
            for (int i = 0; i < cuts; ++i)
                segments.push_back({circle,{span*i/cuts,span*(i+1)/cuts}});
        }
    }
};

void checkRectangularSweep(const SweepPath &path, const Frame3 &start, double w, double outside, double height,
                           double straight, double rho, double turn, bool valid, double below = 0.) {
    ProfileRegion profile;
    const Vec2 p(-w,-below), q(outside,-below), r(outside,height-below), s(-w,height-below);
    profile.outer.segments = {lineSegment(p,q),lineSegment(q,r),lineSegment(r,s),lineSegment(s,p)};
    try {
        const Body result = sweepRegions(start,{profile},path.segments);
        FK_CHECK(valid);
        FK_CHECK(checkBody(result,{true,true}).empty());
        // Pappo: la lunghezza va misurata sul percorso del baricentro.
        const double volume = (w+outside)*height*(straight + turn*(rho + (outside-w)*.5));
        FK_CHECK_NEAR(massProperties(result).volume,volume,1.e-6*volume);
    } catch (const std::domain_error &) {
        FK_CHECK(!valid);
    }
}
} // namespace

FK_TEST(SweepRoundedRectangleCollapse) {
    constexpr double rho = 3., a = 47., b = 22.;
    for (bool rational : {false,true}) {
        SweepPath path{rational ? Frame3({14,-7,31},{.3,-1,.8},{1,.1,.2}) : Frame3(), rational, {}};
        const auto at = [&](double x,double y) { return path.point(x,y); };
        path.line(at(a+rho,-b),at(a+rho,b));
        path.arc(at(a,b),rho,0,kHalfPi);
        path.line(at(a,b+rho),at(-a,b+rho));
        path.arc(at(-a,b),rho,kHalfPi,kHalfPi);
        path.line(at(-a-rho,b),at(-a-rho,-b));
        path.arc(at(-a,-b),rho,kPi,kHalfPi);
        path.line(at(-a,-b-rho),at(a,-b-rho));
        path.arc(at(a,-b),rho,3*kHalfPi,kHalfPi);
        const Frame3 start(at(a+rho,-b),path.frame.yDir(),path.frame.xDir());
        for (double ratio : {.995,1.005})
            checkRectangularSweep(path,start,ratio*rho,.4,2.5,4*(a+b),rho,kTwoPi,ratio<1);
    }
}

FK_TEST(SweepOmegaRemoteIntersection) {
    constexpr double rho = 4., w = 1.2, d = .52;
    const double limit = (rho-w)*std::cos(d)/std::sin(d);
    for (bool rational : {false,true}) for (double ratio : {.997,1.003}) {
        SweepPath path{rational ? Frame3() : Frame3({37,-22,13},{.2,.9,.4},{1,.1,.2}), rational, {}};
        const auto radial = [&](double t) { return std::cos(t)*path.frame.xDir()+std::sin(t)*path.frame.yDir(); };
        const double length = ratio*limit;
        const Vec3 origin = path.frame.origin(), p = origin+rho*radial(-d), q = origin+rho*radial(kPi+d);
        const auto tangent = radial(kHalfPi-d), first = p-length*tangent;
        path.line(first,p);
        path.arc(origin,rho,-d,kPi+2*d);
        path.line(q,q+length*radial(3*kHalfPi+d));
        checkRectangularSweep(path,Frame3(first,tangent,radial(-d)),w,.6,1.5,2*length,rho,kPi+2*d,ratio<1);
    }
}

FK_TEST(SweepInclinedShortGenerators) {
    // Omega 41 e 55. La quota assiale della parete è circa 1,5 mm,
    // ma gli estremi sono ricavati a oltre 40 mm dall'origine.
    struct Case {
        double rho, d, w, outer, h1, h2, length;
        int cuts;
        Vec3 origin, axis;
    };
    for (const auto &c : {
        Case{1.5088894906453789,.58417332037352021,1.3646750464444501,2.2539097917266191,
             .32397605534642937,1.1722437722608448,.065438045128506761,2,
             {-36.363294045440853,-17.071229079738259,-2.0947141340002418},
             {-.53816751823570141,-.82329362375505599,.18045312798700514}},
        Case{1.4602285691536965,.5764477928867564,1.3176185069714472,2.407244768552482,
             1.2153525077505039,.22884979962836952,.065809576219118468,3,
             {21.435362845659256,-37.76153395883739,-11.38429082930088},
             {-.71304407113497148,.51615345152735026,.47450370609265968}}}) {
        SweepPath path{Frame3(c.origin,c.axis,{1,.1,.2}),false,{},c.cuts};
        const auto radial = [&](double t) { return std::cos(t)*path.frame.xDir()+std::sin(t)*path.frame.yDir(); };
        const auto tangent = [&](double t) { return -std::sin(t)*path.frame.xDir()+std::cos(t)*path.frame.yDir(); };
        const auto end = [&](double t, double offset) {
            return path.point(c.rho*std::cos(t)-offset*std::sin(t),c.rho*std::sin(t)+offset*std::cos(t));
        };
        const auto first = end(-c.d,-c.length);
        path.line(first,end(-c.d,0));
        path.arc(c.origin,c.rho,-c.d,kPi+2*c.d);
        path.line(end(kPi+c.d,0),end(kPi+c.d,c.length));
        checkRectangularSweep(path,Frame3(first,tangent(-c.d),radial(-c.d)),c.w,c.outer,c.h1+c.h2,
                              2*c.length,c.rho,kPi+2*c.d,true,c.h1);
    }
}

FK_TEST(SweepRevolutionPreservesShallowCones) {
    const Frame3 frame({40,-33,12},{.2,.9,.4},{1,.1,.2});
    for (double slope : {0., 4.e-12, 4.e-9, -4.e-9}) {
        const auto segment = lineSegment({2,0},{2+slope,1});
        const auto body = makeSheetRevolution(frame,{ProfileLoop{{segment}}},kTwoPi);
        const auto type = body.face(body.faces().front()).surface->type();
        FK_CHECK(type == (slope == 0 ? SurfaceType::Cylinder :
                         std::abs(slope) < angularResolution() ? SurfaceType::Revolution : SurfaceType::Cone));
    }
}

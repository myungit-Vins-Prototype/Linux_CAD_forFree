#include "fk_blend_triangle.h"
#include "fk_sew.h"
#include "fk_blend.h"
#include "fk_transform.h"
#include "fk_pcurve_checks.h"
#include <array>
#include <cmath>
#include <algorithm>
#include <stdexcept>
#include <limits>

#include "fk_bspline_surface.h"

#include "fk_body_check.h"
#include "fk_fill.h"
#include "fk_body_io.h"
#include "fk_parallel.h"
#include "fk_mass.h"
#include "fk_primitives.h"
#include "fk_revolve.h"
#include "fk_sew.h"
#include "fk_surface_algo.h"
#include "fk_tessellate.h"
#include "fk_test.h"

using namespace ForgeCad::Kernel;

namespace {


PathSegment line(const Vec3 &a, const Vec3 &b) { return {std::make_shared<Line<3>>(a, b - a), {0.0, distance(a, b)}}; }

PathSegment circle(const Vec3 &center, const Vec3 &x, const Vec3 &y, double radius, double from, double to) {
    return {std::make_shared<Circle<3>>(center, x, y, radius), {from, to}};
}

void checkValid(const Body &body) {
    FK_CHECK(body.isSheet());
    FK_CHECK(body.faces().size() == 1);
    for (const CheckIssue &issue : checkBody(body)) fktest::reportFailure(__FILE__, __LINE__, describe(issue.code) + ": " + issue.message);
    TessellationOptions options;
    options.deflection = 1e-3;
    FK_CHECK(tessellate(body, options).failedFaces == 0);
}

// Lamina con la sola faccia laterale di un solido di rivoluzione.
std::shared_ptr<const Body> sideSheet(const Body &solid, SurfaceType type, FaceId &face) {
    std::vector<FaceId> sides;
    for (FaceId f : solid.faces())
        if (solid.face(f).surface->type() == type) sides.push_back(f);
    auto sheet = std::make_shared<const Body>(facesAsSheet(solid, sides));
    for (FaceId f : sheet->faces()) face = f;
    return sheet;
}

double surfaceDistance(const Body &body, const Vec3 &p) {
    double best = 1e300;
    for (FaceId f : body.faces()) best = std::min(best, projectPoint(*body.face(f).surface, p).distance);
    return best;
}

}

FK_TEST(FillFreeProfilesFollowShuffledLoop) {
    const Vec3 a(0,0,0), b(2,0,0), c(2,1,0), d(0,1,0);
    const std::vector<PathSegment> pieces{line(a,b), line(d,c), line(b,c), line(a,d)};
    FillOptions options;
    options.continuity = 0;
    options.profiles = {{0}, {1,.7,2}, {}, {1,1.3,0}};
    const auto arrows = fillTangencies(pieces, {}, 0, options.profiles);
    FK_CHECK(arrows.size() == 2);
    FK_CHECK(distance(arrows[0].point, Vec3(1,1,0)) < 1e-10);
    FK_CHECK(distance(arrows[1].point, Vec3(0,.5,0)) < 1e-10);
    FillReport report;
    checkValid(fillSurface(pieces, {}, {}, options, &report));
    FK_CHECK(report.contactPieces == 2 && report.tangentAngle < 1e-6);
    options.profiles[1].direction = 1;
    bool rejected = false;
    try { fillSurface(pieces, {}, {}, options); } catch (const std::domain_error &) { rejected = true; }
    FK_CHECK(rejected);
}

// Contorno piano senza guide: il piano (la lastra di energia minima).
FK_TEST(FillPlanarSquare) {
    const Frame3 frame(Vec3(1, -2, 0.5), Vec3(0.2, 0.3, 1.0), Vec3(1, 0, 0));
    const auto at = [&](double x, double y) { return frame.toGlobal(Vec3(x, y, 0)); };
    const std::vector<PathSegment> pieces{line(at(0, 0), at(2, 0)), line(at(2, 0), at(2, 1.5)), line(at(0, 1.5), at(2, 1.5)), line(at(0, 0), at(0, 1.5))};
    FillReport report;
    const Body body = fillSurface(pieces, {}, {}, {}, &report);
    checkValid(body);
    FK_CHECK(report.boundaryDeviation < 1e-6);
    FK_CHECK_NEAR(faceArea(body, body.faces().front()), 3.0, 1e-6);
    for (double x : {0.3, 1.0, 1.7})
        for (double y : {0.2, 0.75, 1.3}) {
            const SurfaceProjection p = projectPoint(*body.face(body.faces().front()).surface, at(x, y));
            FK_CHECK(p.distance < 1e-6);
        }
}

// Calotta sferica: cerchio di bordo e due archi di meridiano che si
// incrociano nel polo. La superficie passa per tutte e tre le curve.
FK_TEST(FillSphericalCapThroughGuides) {
    const Vec3 c(-1, 2, 0);
    const double r = 1.5, height = 0.925, rim = std::sqrt(r * r - height * height);
    const Vec3 x(1, 0, 0), y(0, 1, 0), z(0, 0, 1);
    const Vec3 rimCenter = c + height * y;
    const std::vector<PathSegment> boundary{circle(rimCenter, x, z, rim, 0.0, 2.0 * kPi)};
    const double a = std::atan2(height, rim);
    // Archi nei piani xy e zy per il centro, dal bordo al bordo passando per il polo.
    const std::vector<PathSegment> guides{circle(c, x, y, r, a, kPi - a), circle(c, z, y, r, a, kPi - a)};
    FillReport report;
    const Body body = fillSurface(boundary, guides, {}, {}, &report);
    checkValid(body);
    FK_CHECK(report.boundaryDeviation < 1e-6);
    FK_CHECK(report.guideDeviation < 1e-6);
    // Fuori dalle guide la lastra non e' la sfera, ma le e' vicina.
    const double theta = 0.5 * std::atan2(rim, height);  // a meta' tra polo e bordo
    for (double phi : {0.4, 1.2, 2.0, 3.6, 5.5}) {
        const Vec3 p = c + r * (std::sin(theta) * (std::cos(phi) * x + std::sin(phi) * z) + std::cos(theta) * y);
        FK_CHECK(surfaceDistance(body, p) < 0.05);
    }
}

// Tubo cilindrico chiuso in tangenza: sul bordo la normale e' quella del cilindro.
FK_TEST(FillTangentToCylinder) {
    const Frame3 frame(Vec3(0, 0, 0), Vec3(0, 0, 1), Vec3(1, 0, 0));
    FaceId side;
    const auto tube = sideSheet(makeCylinder(frame, 1.0, 2.0), SurfaceType::Cylinder, side);
    const std::vector<PathSegment> boundary{circle(Vec3(0, 0, 2), Vec3(1, 0, 0), Vec3(0, 1, 0), 1.0, 0.0, 2.0 * kPi)};
    for (int continuity : {1, 2}) {
        FillOptions options;
        options.continuity = continuity;
        FillReport report;
        const Body body = fillSurface(boundary, {}, {{tube, side}}, options, &report);
        checkValid(body);
        FK_CHECK(report.contactPieces == 1);
        FK_CHECK(report.boundaryDeviation < 1e-6);
        FK_CHECK(report.tangentAngle < 0.5 * kPi / 180.0);
        // Il tappo sale sopra il bordo (continua le pareti verticali).
        const Surface &s = *body.face(body.faces().front()).surface;
        FK_CHECK(s.point(0.0, 0.0).z() > 2.1);
        // Cucito al tubo: un solo bordo libero (quello in basso).
        const SewResult sewn = sewSheets({tube.get(), &body}, 1e-6, false);
        FK_CHECK(sewn.freeEdges == 1);
    }
}

// Il caso di "superfice piana influenzata.prt": tronco di cono aperto in
// alto, tappo tangente al cono con due archi guida su una sfera. Le guide
// arrivano sul bordo con un angolo diverso dalla tangenza: il rapporto lo dice.
FK_TEST(FillConeWithConflictingGuides) {
    const Frame3 frame(Vec3(-0.9584606322, 1.000132852, 0), Vec3(0, 1, 0), Vec3(1, 0, 0));
    FaceId side;
    const double top = 1.180712488, bottom = 1.9724843912;
    const auto cone = sideSheet(makeCone(frame, bottom, top, 1.937757553), SurfaceType::Cone, side);
    const Vec3 c(-0.9584606322, 2.012732028, 0), x(1, 0, 0), y(0, 1, 0), z(0, 0, 1);
    const double r = 1.5, height = 2.937890405 - 2.012732028;
    const std::vector<PathSegment> boundary{circle(c + height * y, x, z, top, 0.0, 2.0 * kPi)};
    const double a = std::atan2(height, top);
    const std::vector<PathSegment> guides{circle(c, x, y, r, a, kPi - a), circle(c, z, y, r, a, kPi - a)};
    FillOptions options;
    FillReport report;
    const Body body = fillSurface(boundary, guides, {{cone, side}}, options, &report);
    checkValid(body);
    FK_CHECK(report.contactPieces == 1);
    FK_CHECK(report.boundaryDeviation < 1e-5);
    bool conflict = false;
    for (const std::string &note : report.notes) conflict = conflict || note.find("non sono compatibili") != std::string::npos;
    FK_CHECK(conflict);
    std::printf("cono: celle %d, contorno %.3g, guide %.3g, tangenza %.3g gradi\n", report.spans, report.boundaryDeviation,
                report.guideDeviation, report.tangentAngle * 180.0 / kPi);
    // Senza guide la tangenza e' rispettata.
    FillReport free;
    const Body cap = fillSurface(boundary, {}, {{cone, side}}, options, &free);
    checkValid(cap);
    FK_CHECK(free.tangentAngle < 0.5 * kPi / 180.0);
    std::printf("cono senza guide: celle %d, contorno %.3g, tangenza %.3g gradi\n", free.spans, free.boundaryDeviation, free.tangentAngle * 180.0 / kPi);
}

// Contatto ripido senza guide: il bordo da solo poteva risultare corretto
// anche quando al centro la calotta si invertiva.
FK_TEST(FillSteepSphericalCapWithoutInteriorGuides) {
    constexpr double height = 0.3;
    const Vec3 x(1, 0, 0), y(0, 1, 0), z(0, 0, 1);
    const double rim = std::sqrt(1.0 - height * height);
    ProfileLoop chain;
    chain.segments.push_back({std::make_shared<Circle<2>>(makeCircle(Vec2(), 1)), {-kPi / 6.0, std::asin(height)}});
    const auto zone = std::make_shared<const Body>(makeSheetRevolution(Frame3(Vec3(), y, x), {chain}, kTwoPi));
    const std::vector<PathSegment> boundary{circle(height * y, x, z, rim, 0.0, kTwoPi)};
    for (int continuity : {1, 2}) {
        FillOptions options;
        options.maxSpans = 64;
        options.continuity = continuity;
        FillReport report;
        const Body cap = fillSurface(boundary, {}, {{zone, zone->faces().front()}}, options, &report);
        checkValid(cap);
        FK_CHECK(report.contactPieces == 1);
        FK_CHECK(report.boundaryDeviation <= options.tolerance);
        FK_CHECK(report.curvaturePieces == (continuity == 2 ? 1 : 0));
        FK_CHECK(report.curvatureDeviation < 0.006);
        FK_CHECK(report.tangentAngle < 0.01 * kPi / 180.0);
        const Surface &surface = *cap.face(cap.faces().front()).surface;
        FK_CHECK_NEAR(surface.point(0, 0).y(), 1.0, 0.05);
        for (int i = 1; i < 10; ++i)
            for (int j = 0; j < 12; ++j) {
                const double phi = kTwoPi * j / 12;
                const double radius = rim * i / 10;
                const Vec3 p = surface.point(radius * std::cos(phi), radius * std::sin(phi));
                FK_CHECK(p.y() > height);
                FK_CHECK_NEAR(norm(p), 1.0, 0.05);
            }
    }
}

// Calotta che continua una zona sferica in curvatura con le guide sulla
// stessa sfera: condizioni compatibili, la superficie resta vicina alla sfera.
FK_TEST(FillCapContinuesSphereInCurvature) {
    const Vec3 c(-1, 2, 0), x(1, 0, 0), y(0, 1, 0), z(0, 0, 1);
    const double r = 1.5, height = 0.925, rim = std::sqrt(r * r - height * height);
    const double top = std::asin(height / r);
    ProfileLoop chain;
    chain.segments.push_back({std::make_shared<Circle<2>>(makeCircle(Vec2(0, 0), r)), {-kPi / 6.0, top}});
    const auto zone = std::make_shared<const Body>(makeSheetRevolution(Frame3(c, y, x), {chain}, 2.0 * kPi));
    FaceId face;
    for (FaceId f : zone->faces()) face = f;
    const std::vector<PathSegment> boundary{circle(c + height * y, x, z, rim, 0.0, 2.0 * kPi)};
    const double a = std::atan2(height, rim);
    const std::vector<PathSegment> guides{circle(c, x, y, r, a, kPi - a), circle(c, z, y, r, a, kPi - a)};
    FillOptions options;
    options.continuity = 2;
    FillReport report;
    const Body body = fillSurface(boundary, guides, {{zone, face}}, options, &report);
    checkValid(body);
    FK_CHECK(report.contactPieces == 1);
    for (const std::string &note : report.notes) FK_CHECK(note.find("non sono compatibili") == std::string::npos);
    FK_CHECK(report.boundaryDeviation < 1e-6);
    FK_CHECK(report.tangentAngle < 0.05 * kPi / 180.0);
    FK_CHECK(report.curvatureDeviation < 0.01);
    double worst = 0.0;
    const double theta = 0.5 * std::atan2(rim, height);
    for (double phi : {0.4, 1.2, 2.0, 3.6, 5.5}) {
        const Vec3 p = c + r * (std::sin(theta) * (std::cos(phi) * x + std::sin(phi) * z) + std::cos(theta) * y);
        worst = std::max(worst, surfaceDistance(body, p));
    }
    std::printf("sfera G2: celle %d, contorno %.3g, guide %.3g, tangenza %.3g gradi, curvatura %.3g, dalla sfera %.3g\n", report.spans,
                report.boundaryDeviation, report.guideDeviation, report.tangentAngle * 180.0 / kPi, report.curvatureDeviation, worst);
    FK_CHECK(worst < 0.01);
}

namespace {

// Tre facce adiacenti a una patch bilineare, con parametrizzazione obliqua
// rispetto al piano medio e versi delle normali indipendenti.
struct FillSaddleFixture {
    Frame3 frame{Vec3(3, -6, 8), Vec3(0.2, -0.3, 1), Vec3(1, 0.1, 0)};
    std::vector<PathSegment> boundary;
    std::vector<FillContact> contacts;

    Vec3 point(double x, double y) const { return frame.toGlobal(Vec3(x, y, 0.2 * x + 0.3 * y + 0.02 * x * y)); }

    std::shared_ptr<const Body> sheet(double x0, double x1, double y0, double y1, bool reversed) const {
        auto surface = std::make_shared<BSplineSurface>(1, 1, std::vector<double>{x0, x0, x1, x1},
            std::vector<double>{y0, y0, y1, y1}, 2, 2,
            std::vector<Vec3>{point(x0, y0), point(x0, y1), point(x1, y0), point(x1, y1)});
        const std::vector<Vec2> uv{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
        std::vector<Vec3> vertices;
        for (const Vec2 &p : uv) vertices.push_back(point(p.x(), p.y()));
        std::vector<Body::BuildEdge> edges;
        std::vector<Body::BuildFin> fins;
        for (int i = 0; i < 4; ++i) {
            const int j = (i + 1) % 4;
            const PathSegment segment = line(vertices[i], vertices[j]);
            edges.push_back({i, j, segment.curve, segment.range});
            auto pcurve = std::make_shared<BSplineCurve<2>>(1,
                std::vector<double>{0, 0, segment.range.hi, segment.range.hi}, std::vector<Vec2>{uv[i], uv[j]});
            fins.push_back({i, !reversed, pcurve});
        }
        if (reversed) std::reverse(fins.begin(), fins.end());
        return std::make_shared<const Body>(Body::buildSheet(vertices, edges, {{surface, !reversed, {fins}}}));
    }

    explicit FillSaddleFixture(bool reversed = false) {
        const Vec3 a = point(0, 0), b = point(36, 0), c = point(36, 13), d = point(0, 13);
        boundary = {line(a, b), line(b, c), line(c, d), line(d, a)};
        for (const auto &body : {sheet(0, 36, -2, 0, reversed), sheet(36, 38, 0, 13, !reversed), sheet(0, 36, 13, 15, reversed)})
            contacts.push_back({body, body->faces().front()});
        if (reversed) {
            // Cambia anche il verso del contorno, senza cambiare la geometria.
            boundary[0] = line(b, a);
            std::reverse(boundary.begin(), boundary.end());
        }
    }
};

}

FK_TEST(FillObliqueContactsPreserveInterior) {
    for (bool reversed : {false, true})
        for (int continuity : {1, 2}) {
            const FillSaddleFixture fixture(reversed);
            FillOptions options;
            options.continuity = continuity;
            options.maxSpans = 32;
            FillReport report;
            const Body body = fillSurface(fixture.boundary, {}, fixture.contacts, options, &report);
            checkValid(body);
            FK_CHECK(report.contactPieces == 3);
            FK_CHECK(report.boundaryDeviation < 1e-4);
            FK_CHECK(report.tangentAngle < 0.1 * kPi / 180.0);
            if (continuity == 2) FK_CHECK(report.curvatureDeviation < 1e-3);
            // I punti interni della mesh restano nella patch; nessuna punta
            // oltre il contorno. Controllo geometrico indipendente dal rapporto.
            TessellationOptions meshOptions;
            meshOptions.deflection = 0.02;
            const Tessellation mesh = tessellate(body, meshOptions);
            for (const FaceMesh &face : mesh.faces)
                for (const Vec3 &p : face.points) {
                    const Vec3 local = fixture.frame.toLocal(p);
                    FK_CHECK(local.x() >= -1e-3 && local.x() <= 36 + 1e-3);
                    FK_CHECK(local.y() >= -1e-3 && local.y() <= 13 + 1e-3);
                    FK_CHECK(local.z() >= -1e-3 && local.z() <= 21 + 1e-3);
                }
        }
}

// L'influenza controlla la forma, senza scalare la proiezione della G1.
// La vecchia implementazione ripiegava questa patch gia' con influenza 2.
FK_TEST(FillInfluencePreservesProjectionAndTangency) {
    const FillSaddleFixture fixture;
    Vec3 n;
    for (std::size_t i = 0; i < fixture.boundary.size(); ++i)
        n = n + cross(fixture.boundary[i].curve->point(fixture.boundary[i].range.lo),
                      fixture.boundary[(i + 1) % fixture.boundary.size()].curve->point(fixture.boundary[(i + 1) % fixture.boundary.size()].range.lo));
    n = normalized(n);
    for (double influence : {0.05, 0.5, 2.0, 10.0, 20.0}) {
        FillOptions options;
        options.influence = influence;
        options.maxSpans = 32;
        FillReport report;
        const Body body = fillSurface(fixture.boundary, {}, fixture.contacts, options, &report);
        checkValid(body);
        FK_CHECK(report.boundaryDeviation < 1e-4);
        FK_CHECK(report.tangentAngle < 0.1 * kPi / 180.0);
        const Surface &surface = *body.face(body.faces().front()).surface;
        for (int i = 1; i < 8; ++i)
            for (int j = 1; j < 8; ++j) {
                Vec3 d[4];
                surface.evaluate(surface.uDomain().lo + surface.uDomain().length() * i / 8.0,
                                 surface.vDomain().lo + surface.vDomain().length() * j / 8.0, 1, d);
                const Vec3 su = d[Surface::derivativeIndex(1, 0, 1)], sv = d[Surface::derivativeIndex(0, 1, 1)];
                // Jacobiano identicamente 1 anche tra i dati e fuori dal trim.
                FK_CHECK_NEAR(dot(cross(su, sv), n), 1.0, 1e-10);
            }
    }
}

// G1 lascia libera la curvatura trasversale. Il raccordo naturale deve pero'
// seguire il supporto: una semplice lastra minima produceva sul bordo una
// curvatura diversa di oltre 0.4 1/mm, pur avendo normali tangenti corrette.
FK_TEST(FillNaturalG1FollowsSupportCurvature) {
    const Vec3 c(-1, 2, 0), x(1, 0, 0), y(0, 1, 0), z(0, 0, 1);
    const double r = 1.5, height = 0.925, rim = std::sqrt(r * r - height * height);
    ProfileLoop chain;
    chain.segments.push_back({std::make_shared<Circle<2>>(makeCircle(Vec2(0, 0), r)), {-kPi / 6.0, std::asin(height / r)}});
    const auto zone = std::make_shared<const Body>(makeSheetRevolution(Frame3(c, y, x), {chain}, 2.0 * kPi));
    const std::vector<PathSegment> boundary{circle(c + height * y, x, z, rim, 0.0, 2.0 * kPi)};
    FillOptions options;
    options.continuity = 1;
    FillReport report;
    const Body body = fillSurface(boundary, {}, {{zone, zone->faces().front()}}, options, &report);
    checkValid(body);

    std::array<std::string, 2> copies;
    std::array<FillReport, 2> reports;
    detail::AssemblyGaps gaps;
    parallelFor(2, 2, [&](std::size_t job) {
        detail::RebuildScope scope(gaps, job ? 3 : 1);
        copies[job] = writeBodyBinary(fillSurface(boundary, {}, {{zone, zone->faces().front()}}, options, &reports[job]));
    });
    for (int i = 0; i < 2; ++i) {
        FK_CHECK(copies[i] == writeBodyBinary(body));
        FK_CHECK(reports[i].boundaryDeviation == report.boundaryDeviation);
        FK_CHECK(reports[i].tangentAngle == report.tangentAngle);
        FK_CHECK(reports[i].notes == report.notes);
    }
    FK_CHECK(report.boundaryDeviation < 1e-6);
    FK_CHECK(report.tangentAngle < 0.05 * kPi / 180.0);
    const Surface &surface = *body.face(body.faces().front()).surface;
    double worst = 0.0;
    for (int i = 0; i < 64; ++i) {
        Vec3 curve[2];
        boundary.front().curve->evaluate(2 * kPi * (i + 0.37) / 64, 1, curve);
        const SurfaceProjection near = projectPoint(surface, curve[0]);
        Vec3 d[9];
        surface.evaluate(near.u, near.v, 2, d);
        const Vec3 su = d[Surface::derivativeIndex(1, 0, 2)], sv = d[Surface::derivativeIndex(0, 1, 2)];
        const Vec3 normal = normalized(cross(su, sv));
        const Vec3 direction = normalized(cross(normal, curve[1]));
        const double a = dot(su, su), b = dot(su, sv), e = dot(sv, sv), determinant = a * e - b * b;
        const double u = (e * dot(su, direction) - b * dot(sv, direction)) / determinant;
        const double v = (a * dot(sv, direction) - b * dot(su, direction)) / determinant;
        const Vec3 second = u * u * d[Surface::derivativeIndex(2, 0, 2)]
                          + 2 * u * v * d[Surface::derivativeIndex(1, 1, 2)] + v * v * d[Surface::derivativeIndex(0, 2, 2)];
        // Sfera: II(D,D) = -N.(P-C)/r^2, con D unitario nel piano tangente.
        const double expected = -dot(normal, curve[0] - c) / (r * r);
        worst = std::max(worst, std::fabs(dot(normal, second) - expected));
    }
    std::printf("sfera G1 naturale: scarto curvatura %.3g 1/mm\n", worst);
    FK_CHECK(worst < 0.01);
}

FK_TEST(FillRejectsInvalidShapeParameters) {
    const FillSaddleFixture fixture;
    for (double influence : {0.0, -1.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
        FillOptions options;
        options.influence = influence;
        bool rejected = false;
        try { (void)fillSurface(fixture.boundary, {}, fixture.contacts, options); }
        catch (const std::domain_error &) { rejected = true; }
        FK_CHECK(rejected);
    }
}

FK_TEST(FillIndependentContactInfluences) {
    const FillSaddleFixture fixture;
    auto contacts = fixture.contacts;
    contacts[0].influence=0.2; contacts[1].influence=1.7; contacts[2].influence=3.0;
    FillOptions options; options.maxSpans=32; options.influence=0.5;
    FillReport a, b;
    const Body first = fillSurface(fixture.boundary,{},contacts,options,&a);
    options.influence=5.0;
    const Body second = fillSurface(fixture.boundary,{},contacts,options,&b);
    checkValid(first); checkValid(second);
    FK_CHECK(a.tangentAngle < 0.1*kPi/180); FK_CHECK(a.boundaryDeviation < 1e-4);
    const auto &sa=*first.face(first.faces().front()).surface, &sb=*second.face(second.faces().front()).surface;
    // Impostazioni esplicite per faccia: il default globale non le sovrascrive.
    for (int i=1;i<8;++i) for (int j=1;j<8;++j) {
        const double u=sa.uDomain().lo+sa.uDomain().length()*i/8.0, v=sa.vDomain().lo+sa.vDomain().length()*j/8.0;
        FK_CHECK(distance(sa.point(u,v),sb.point(u,v)) < 1e-10);
    }
    contacts[1].influence=std::numeric_limits<double>::quiet_NaN();
    bool rejected=false;try{(void)fillSurface(fixture.boundary,{},contacts,options);}catch(const std::domain_error &){rejected=true;}
    FK_CHECK(rejected);
}

FK_TEST(FillIgnoredGuidesPreserveLocalInfluence) {
    const FillSaddleFixture fixture;
    FillOptions options;options.guideWeight=0;options.maxSpans=32;
    const std::vector<PathSegment> guides{line(fixture.point(1,6),fixture.point(35,6))};
    const Body free=fillSurface(fixture.boundary,{},fixture.contacts,options);
    const Body ignored=fillSurface(fixture.boundary,guides,fixture.contacts,options);
    const auto &a=*free.face(free.faces().front()).surface,&b=*ignored.face(ignored.faces().front()).surface;
    for(int i=1;i<8;++i)for(int j=1;j<8;++j) {
        const double u=a.uDomain().lo+i*a.uDomain().length()/8.,v=a.vDomain().lo+j*a.vDomain().length()/8.;
        FK_CHECK(distance(a.point(u,v),b.point(u,v))<1e-10);
    }
}

FK_TEST(FillDirectionalProfilePreservesContacts) {
    for(bool reversed:{false,true}){
        const FillSaddleFixture fixture(reversed);FillOptions options;options.maxSpans=32;options.shapeContact=0;
        FillReport report;const Body body=fillSurface(fixture.boundary,{},fixture.contacts,options,&report);
        checkValid(body);FK_CHECK(report.contactPieces==3);FK_CHECK(report.boundaryDeviation<1e-4);FK_CHECK(report.tangentAngle<0.1*kPi/180);
        for(int i=1;i<8;++i)for(int j=1;j<8;++j)FK_CHECK(surfaceDistance(body,fixture.point(36*i/8.,13*j/8.))<0.03);
        options.shapeWeight=0;const Body ignored=fillSurface(fixture.boundary,{},fixture.contacts,options);
        options.shapeContact=-1;const Body natural=fillSurface(fixture.boundary,{},fixture.contacts,options);
        const auto &a=*ignored.face(ignored.faces().front()).surface;const auto &b=*natural.face(natural.faces().front()).surface;
        for(double u:{0.2,0.5,0.8})for(double v:{0.2,0.5,0.8})FK_CHECK(distance(a.point(a.uDomain().lo+u*a.uDomain().length(),a.vDomain().lo+v*a.vDomain().length()),b.point(b.uDomain().lo+u*b.uDomain().length(),b.vDomain().lo+v*b.vDomain().length()))<1e-10);
    }
}
FK_TEST(FillDirectionalProfileRejectsInvalidSelection) {
    const FillSaddleFixture fixture;
    for(int selected:{-2,3}){FillOptions options;options.shapeContact=selected;bool caught=false;try{fillSurface(fixture.boundary,{},fixture.contacts,options);}catch(const std::domain_error&){caught=true;}FK_CHECK(caught);}
    FillOptions options;options.shapeContact=0;options.continuity=0;bool caught=false;try{fillSurface(fixture.boundary,{},fixture.contacts,options);}catch(const std::domain_error&){caught=true;}FK_CHECK(caught);
}

// Una curva estratta puo' assegnare quasi tutto il dominio al tratto corto.
// Verificare il tratto lungo curvo indipendentemente dal rapporto del fill.
FK_TEST(FillUnequalCompoundBoundarySpans) {
    const double split=0.999;
    const auto z=[](double x){return 0.05*x*(10-x);};
    std::vector<Vec3> poles;
    for(const auto interval : {Interval{0,1},Interval{1,10}}) {
        const double a=interval.lo,b=interval.hi,h=b-a;
        std::vector<Vec3> part{{a,5,z(a)},{a+h/3,5,z(a)+h*(0.5-0.1*a)/3},
            {b-h/3,5,z(b)-h*(0.5-0.1*b)/3},{b,5,z(b)}};
        if(!poles.empty())part.erase(part.begin());
        poles.insert(poles.end(),part.begin(),part.end());
    }
    auto curve=std::make_shared<BSplineCurve<3>>(3,std::vector<double>{0,0,0,0,split,split,split,1,1,1,1},poles);
    std::vector<PathSegment> boundary{line({0,0,0},{10,0,0}),line({10,0,0},{10,5,0}),
        {curve,{0,1}},line({0,5,0},{0,0,0})};
    FillOptions options;options.continuity=0;options.maxSpans=32;
    FillReport report;const auto body=fillSurface(boundary,{}, {},options,&report);
    checkValid(body);
    FK_CHECK(report.boundaryDeviation<1e-4);
    for(int i=0;i<=64;++i) FK_CHECK(surfaceDistance(body,Vec3(1+9*i/64.0,5,z(1+9*i/64.0)))<1e-4);
}

FK_TEST(FillReportsBoundaryContactConflictAtCorner) {
    FillSaddleFixture fixture;
    // Vertici invariati, ma tangente del bordo libero sinistro fuori dal
    // piano del supporto inferiore nel vertice comune.
    auto curve=std::make_shared<BSplineCurve<3>>(3,std::vector<double>{0,0,0,0,1,1,1,1},
        std::vector<Vec3>{fixture.point(0,0),fixture.point(0,4)+fixture.frame.zDir(),fixture.point(0,9),fixture.point(0,13)});
    fixture.boundary[3]={curve,{0,1}};
    FillOptions options;options.maxSpans=16;
    FillReport report;fillSurface(fixture.boundary,{},fixture.contacts,options,&report);
    bool found=false;for(const auto &note:report.notes)
        found=found || (note.find("al vertice")!=std::string::npos && note.find("non sono compatibili")!=std::string::npos);
    FK_CHECK(found);
}

// L'override G0 rilascia il contatto anche con G2 comune; G2 esplicita
// funziona con impostazione comune G0. Le chiamate precedenti ereditano.
FK_TEST(FillPerFaceContinuityOverrides) {
    FaceId side;
    const auto tube=sideSheet(makeCylinder(Frame3(),1,2),SurfaceType::Cylinder,side);
    const std::vector<PathSegment> boundary{circle(Vec3(0,0,2),Vec3(1,0,0),Vec3(0,1,0),1,0,kTwoPi)};
    FillOptions global;global.continuity=2;FillReport inherited,released,explicitG2;
    const auto legacy=fillSurface(boundary,{},{{tube,side}},global,&inherited);
    const auto free=fillSurface(boundary,{},{{tube,side,-1,0}},global,&released);
    global.continuity=0;const auto forced=fillSurface(boundary,{},{{tube,side,-1,2}},global,&explicitG2);
    checkValid(free);checkValid(forced);
    FK_CHECK(inherited.contactPieces==1 && released.contactPieces==0 && explicitG2.contactPieces==1);
    FK_CHECK_NEAR(free.face(free.faces().front()).surface->point(0,0).z(),2,1e-7);
    FK_CHECK(forced.face(forced.faces().front()).surface->point(0,0).z()>2.1);
    FK_CHECK(released.curvaturePieces == 0 && inherited.curvaturePieces == 1 && explicitG2.curvaturePieces == 1);
    FK_CHECK(explicitG2.tangentAngle<.5*kPi/180);
    FK_CHECK_NEAR(inherited.curvatureDeviation,explicitG2.curvatureDeviation,1e-9);
    FK_CHECK_THROWS(fillSurface(boundary,{},{{tube,side,-1,3}},global));
    FK_CHECK_THROWS(fillSurface(boundary,{},{{tube,side,-1,-2}},global));
    global.shapeContact=0;global.shapeWeight=1;
    FK_CHECK_THROWS(fillSurface(boundary,{},{{tube,side,-1,0}},global));
    (void)legacy;
}

static std::vector<PathSegment> raisedArches() {
    // Tre sezioni verticali con estremi complanari. La proiezione media
    // incrocia i fianchi mentre le corde delle sezioni sono disgiunte.
    std::vector<PathSegment> boundary;
    const Vec3 v[] = {{10, 0, 0}, {-10, 0, 0}, {-16, 12, 0}, {-11, 18, 0}, {11, 18, 0}, {16, 12, 0}};
    for (int k = 0; k < 6; ++k) {
        const Vec3 a = v[k], b = v[(k + 1) % 6];
        if (k % 2)
            boundary.push_back(line(a, b));
        else
            boundary.push_back(circle(.5 * (a + b), normalized(a - b), {0, 0, 1}, .5 * distance(a, b), 0, kPi));
    }
    return boundary;
}

FK_TEST(FillRaisedArches) {
    const auto boundary = raisedArches();
    FillReport report;
    auto body = fillSurface(boundary, {}, {}, {}, &report);
    // Stessi coefficienti da un worker gia' impegnato (percorso seriale).
    const auto serial = [&] {
        struct Nested {
            Nested() { ++parallelDepth; }
            ~Nested() { --parallelDepth; }
        } nested;
        return fillSurface(boundary, {}, {}, {}, nullptr);
    };
    FK_CHECK(writeBodyBinary(body) == writeBodyBinary(serial()));
    FK_CHECK(report.boundaryDeviation < 1.e-4);
    FK_CHECK(body.edges().size() == 6);
    checkValid(body);
    FK_CHECK(checkBody(body, {true, true}).empty());
}

FK_TEST(FillRaisedArchesFirstAcceptedGrid) {
    const auto boundary = raisedArches();
    FillOptions options;
    options.tolerance = 1.25e-5;
    options.maxSpans = 32;
    FillReport coarse, result;
    const auto expected = fillSurface(boundary, {}, {}, options, &coarse);
    FK_CHECK(coarse.spans == 32 && coarse.boundaryDeviation <= options.tolerance);
    // Lo scarto a 16 campate può avviare anche il fit a 48. Quello a
    // 32 è già accettabile e deve conservare superficie e diagnostica.
    options.maxSpans = 48;
    const auto actual = fillSurface(boundary, {}, {}, options, &result);
    FK_CHECK(writeBodyBinary(actual) == writeBodyBinary(expected));
    FK_CHECK(result.spans == coarse.spans && result.notes == coarse.notes);
    FK_CHECK(result.boundaryDeviation == coarse.boundaryDeviation);
}

FK_TEST(FillRaisedArchesRejectG2Fold) {
    // Il vincolo G2 sul primo arco forza una piega interna. La verifica
    // per righe deve ancora rilevarla nella parte interna al contorno.
    FaceId side;
    const auto tube = sideSheet(makeCylinder(Frame3({0, -2, 0}, {0, 1, 0}, {1, 0, 0}), 10, 2), SurfaceType::Cylinder, side);
    FillOptions options;
    options.continuity = 2;
    options.maxSpans = 48;
    options.tolerance = 1.e-7;
    bool fold = false;
    try {
        (void)fillSurface(raisedArches(), {}, {{tube, side}}, options);
    } catch (const std::domain_error &error) {
        fold = std::string(error.what()).find("ripiegata") != std::string::npos;
    }
    FK_CHECK(fold);
}

namespace {
const std::array<Vec3, 3> roofPoints{Vec3(0, 0, 0), Vec3(22, 3, 0), Vec3(6, 17, 0)};
const std::array<double, 3> roofBend{4., 6., 3.};
// Contorno a tre parabole nel piano di una pianta scalena.
// Ogni appoggio ha una propria curvatura interna e lo stesso cambio
// proiettivo v=cw/(1-w+cw), che conserva la parametrizzazione dei giunti.
Body roofSupports(double crown, double c, double defect = 0.) {
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges(9);
    std::vector<Body::BuildFace> faces;
    const Vec3 center = (roofPoints[0] + roofPoints[1] + roofPoints[2]) / 3.;
    for (double a : {1., 2.})
        for (auto p : roofPoints)
            points.push_back(center + a * (p - center) + Vec3(0, 0, (1. - a) * 8.));
    const std::vector<double> u{0, 0, 0, 1, 1, 1}, v{0, 0, 0, 0, 1, 1, 1, 1};
    const std::array<Vec2, 4> square{Vec2(0, 0), Vec2(1, 0), Vec2(1, 1), Vec2(0, 1)};
    auto lineUV = [](Vec2 a, Vec2 b) {
        return std::make_shared<BSplineCurve<2>>(1, std::vector<double>{0, 0, 1, 1}, std::vector<Vec2>{a, b});
    };
    std::vector<Body::BuildFin> base;
    for (int e = 0; e < 3; ++e) {
        int next = (e + 1) % 3, prev = (e + 2) % 3;
        std::vector<Vec3> p;
        std::vector<double> weights;
        for (int i = 0; i < 3; ++i) {
            const double t = .5 * i, b = i == 1 ? .5 : 0.;
            const auto xy = roofPoints[e] * (1. - t) + roofPoints[next] * t;
            const double h = roofBend[e] * b;
            const double d =
                2. * h - (roofBend[e] + roofBend[next] * t + roofBend[prev] * (1. - t) + (crown + (e == 0 ? defect : 0.)) * b) / 3.;
            const double extra = (2. + e) * b;
            std::array<double, 4> z{h, h + d / 3., (2. * h + d - 8. + extra) / 3., -8.};
            for (int j = 0; j < 4; ++j) {
                p.push_back(xy + (xy - center) * (j / 3.) + Vec3(0, 0, z[j]));
                weights.push_back(std::pow(c, j));
            }
        }
        auto s = std::make_shared<BSplineSurface>(2, 3, u, v, 3, 4, p, weights);
        edges[e] = {e, next, std::make_shared<BSplineCurve<3>>(2, u, std::vector<Vec3>{p[0], p[4], p[8]}), {0., 1.}};
        edges[3 + e] = {e,
                        e + 3,
                        std::make_shared<BSplineCurve<3>>(3, v, std::vector<Vec3>(p.begin(), p.begin() + 4),
                                                          std::vector<double>(weights.begin(), weights.begin() + 4)),
                        {0., 1.}};
        edges[6 + e] = {e + 3,
                        next + 3,
                        std::make_shared<BSplineCurve<3>>(1, std::vector<double>{0., 0., 1., 1.},
                                                          std::vector<Vec3>{points[e + 3], points[next + 3]}),
                        {0., 1.}};
        faces.push_back({s,
                         false,
                         {{{e, false, lineUV(square[0], square[1])},
                           {3 + e, true, lineUV(square[0], square[3])},
                           {6 + e, true, lineUV(square[3], square[2])},
                           {3 + next, false, lineUV(square[1], square[2])}}}});
        const auto a = points[e + 3], b = points[next + 3];
        base.push_back({6 + e, false, lineUV({a.x(), a.y()}, {b.x(), b.y()})});
    }
    std::reverse(base.begin(), base.end());
    faces.push_back({std::make_shared<Plane>(Frame3(Vec3(0, 0, -8.), Vec3(0, 0, 1), Vec3(1, 0, 0))), false, {base}});
    return Body::buildSheet(points, edges, faces);
}

double roofVolume(double crown) {
    double sum = 8. + 13. / 12. + crown / 60.;
    for (double h : roofBend)
        sum += 2. / 3. * ((8. + h / 6.) * 11. / 12. - ((13. - h) / 6. + crown / 18.) / 4.);
    return 178. * (sum + 2. / 3. * 9. / 45.);
}
const std::array<EdgeId, 3> roofEdges{EdgeId{1}, EdgeId{0}, EdgeId{2}};
} // namespace
namespace {
Body roundedRoof(double radius) {
    auto box = makeBox(Frame3(), 30., 25., 20.);
    std::vector<EdgeId> selected;
    for (auto e : box.edgeIds())
        if (norm(box.vertex(box.edgeStart(e)).point) < linearResolution() ||
            norm(box.vertex(box.edgeEnd(e)).point) < linearResolution())
            selected.push_back(e);
    auto rounded = blendEdges(box, selected, radius, false);
    std::vector<FaceId> faces;
    for (auto f : rounded.faces())
        if (rounded.face(f).surface->type() != SurfaceType::Sphere)
            faces.push_back(f);
    return facesAsSheet(rounded, faces);
}
std::array<EdgeId, 3> roofOpening(const Body &b) {
    std::array<EdgeId, 3> selected;
    int count = 0;
    for (auto e : b.edgeIds())
        if (b.isLaminar(e))
            selected.at(count++) = e;
    if (count != 3)
        throw std::runtime_error("opening");
    return selected;
}

void checkClosure(const Body &sheet, const std::array<EdgeId, 3> &edges, double expected, int spans = 1) {
    BodyHistory history;
    const auto body = readBodyBinary(writeBodyBinary(blendThreeSupports(sheet, edges, &history)));
    FK_CHECK(!body.isSheet());
    FK_CHECK(checkBody(body, {true, true, true}).empty());
    FK_CHECK(tessellate(body, {}).failedFaces == 0);
    FK_CHECK_NEAR(massProperties(body, 1.e-11).volume, expected, expected * 1.e-7);
    const auto generated = body.faces().back();
    FK_CHECK(history.origins(EntityKind::Face, generated.index).size() == 3);
    for (auto edge : edges) {
        const auto faces = history.generated(EntityKind::Face, EntityKind::Edge, 0, edge.index);
        FK_CHECK(faces == std::vector<int>{generated.index});
    }
    for (auto f : body.loopFins(body.face(generated).loops.front())) {
        auto &edge = body.edge(body.fin(f).edge);
        for (int i = 0; i <= 16; ++i) {
            const auto t = edge.range.lo + edge.range.length() * i / 16.;
            auto normal = [&](FinId fin) {
                const auto p = body.fin(fin).pcurve->point(t);
                const auto &s = body.face(body.finFace(fin));
                FK_CHECK_NEAR(distance(s.surface->point(p.x(), p.y()), edge.curve->point(t)), 0., linearResolution());
                return s.surface->normal(p.x(), p.y()) * (s.sense ? 1. : -1.);
            };
            FK_CHECK_NEAR(distance(normal(f), normal(body.otherFin(f))), 0., angularResolution());
        }
    }
    auto part = std::make_shared<const Body>(sheet);
    std::vector<PathSegment> path;
    std::vector<FillContact> supports;
    for (auto id : edges) {
        auto &edge = part->edge(id);
        path.push_back({edge.curve, edge.range});
        supports.push_back({part, part->finFace(edge.forward.valid() ? edge.forward : edge.backward)});
    }
    std::rotate(supports.begin(), supports.begin() + 1, supports.end());
    FillReport report;
    auto face = fillSurface(path, {}, supports, {}, &report);
    FK_CHECK(report.contactPieces == 3 && report.spans == spans);
    FK_CHECK(report.boundaryDeviation <= linearResolution() && report.tangentAngle <= angularResolution());
    checkValid(readBodyBinary(writeBodyBinary(face)));
}
const auto roofPoses = std::array<Transform3, 3>{Transform3(), Transform3::rotation({-2447, 1832, 3266}, {1., .2, .7}, 1.7),
                                                 Transform3::reflection({1., 3., 5.}, {.3, -1., .5})};
} // namespace

FK_TEST(BlendTriangleFreeSupports) {
    for (double c : {1., 1.35})
        for (double k : {0., 12., -7.}) {
            auto src = roofSupports(k, c);
            FK_CHECK(checkBody(src, {true, true, true}).empty());
            for (auto pose : roofPoses) {
                auto sheet = readBodyBinary(writeBodyBinary(transformBody(src, pose)));
                checkClosure(sheet, roofEdges, roofVolume(k));
                const auto before = writeBodyBinary(sheet);
                FK_CHECK_THROWS(blendThreeSupports(sheet, {EdgeId{0}, EdgeId{1}, EdgeId{4}}));
                FK_CHECK(writeBodyBinary(sheet) == before);
            }
        }
    // La perturbazione cambia il getto misto a un vertice, pur lasciando
    // identici il bordo e il piano tangente ai due estremi.
    for (double d : {-.001, .001})
        for (auto pose : roofPoses) {
            auto b = readBodyBinary(writeBodyBinary(transformBody(roofSupports(12., 1.35, d), pose)));
            FK_CHECK_THROWS(blendThreeSupports(b, roofEdges));
        }
}

FK_TEST(BlendTriangleCylinders) {
    // Il raccordo G1 non impone la sfera iniziale. Il flusso della
    // cubica razionale sul triangolo unitario vale 0.523783711881473.
    for (double r : {2., 5.}) {
        const auto blank = roundedRoof(r);
        const auto V = 15000. - (1. - kPi / 4.) * (75. - 3. * r) * r * r - (1. - .523783711881473) * r * r * r;
        for (auto pose : roofPoses) {
            auto sheet = readBodyBinary(writeBodyBinary(transformBody(blank, pose)));
            checkClosure(sheet, roofOpening(sheet), V);
        }
    }
}
namespace {
// La quota del coperchio è k max(0,lambda_1-nodo)^3.
// Sui due lati variabili la terza derivata cambia al nodo.
Body splineWalls(double k, double c, double low = 0., double knot = .5) {
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges(9);
    std::vector<Body::BuildFace> faces;
    const Vec3 center = (roofPoints[0] + roofPoints[1] + roofPoints[2]) / 3.;
    for (int j = 0; j < 2; j++)
        for (int i = 0; i < 3; i++)
            points.push_back(center + (j + 1.) * (roofPoints[i] - center) +
                             Vec3(0, 0, j ? -8. : (i == 1 ? k * std::pow(1. - knot, 3) : 0.)));
    const std::vector<double> v{low, low, low, low, 1, 1, 1, 1};
    auto line = [](Vec2 a, Vec2 b) {
        return std::make_shared<BSplineCurve<2>>(1, std::vector<double>{0, 0, 1, 1}, std::vector<Vec2>{a, b});
    };
    std::vector<Body::BuildFin> base;
    for (int e = 0; e < 3; e++) {
        const int next = (e + 1) % 3;
        double l = 1. - knot, g = e == 0 ? knot : (e == 1 ? l : .5);
        const std::vector<double> u{0, 0, 0, 0, g, g, g, 1, 1, 1, 1};
        std::vector<Vec3> p;
        std::vector<double> weights;
        for (int i = 0; i < 7; i++) {
            // Interpolazione cubica di Hermite esatta sui due intervalli.
            const double t = i <= 3 ? g * i / 3. : g + (1 - g) * (i - 3) / 3.;
            int j = e == 0 ? i : (e == 1 ? 6 - i : -1);
            const double h = j == 6 ? k * l * l * l : 0.;
            const double d = j == 6 ? 2. * k * l * l : j == 5 ? k * l * l * (knot - 1. / 3.) : 0.;
            const Vec3 xy = (1. - t) * roofPoints[e] + t * roofPoints[next];
            const double z[4] = {h, h + d / 3., (2. * h + d - 8.) / 3., -8.};
            for (int j = 0; j < 4; j++) {
                p.push_back(xy + (j / 3.) * (xy - center) + Vec3(0, 0, z[j]));
                weights.push_back(std::pow(c, j));
            }
        }
        // Prolungamento esatto per polarizzazione. Lo zero della coordinata
        // meridiana diventa interno al supporto, senza bordo o nodo in zero.
        for (int i = 0; i < 7; i++) {
            int a = 4 * i;
            for (int j = 0; j < 4; j++) {
                Vec3 x;
                double d = 0.;
                for (int l = 0; l <= 3 - j; l++) {
                    double m = weights[a + j + l] * std::pow(low, l) * std::pow(1. - low, 3 - j - l);
                    if (l > 0 && l < 3 - j)
                        m *= 3 - j;
                    x += m * p[a + j + l];
                    d += m;
                }
                p[a + j] = x / d;
                weights[a + j] = d;
            }
        }
        points[e] = p[0];
        auto s = std::make_shared<BSplineSurface>(3, 3, u, v, 7, 4, p, weights);
        edges[e] = {e, next, std::make_shared<BSplineCurve<3>>(s->vIsoCurve(low)), {0., 1.}};
        edges[3 + e] = {e, e + 3, std::make_shared<BSplineCurve<3>>(s->uIsoCurve(0.)), {low, 1.}};
        edges[6 + e] = {e + 3,
                        next + 3,
                        std::make_shared<BSplineCurve<3>>(1, std::vector<double>{0., 0., 1., 1.},
                                                          std::vector<Vec3>{points[e + 3], points[next + 3]}),
                        {0., 1.}};
        auto vertical = [&](double x) {
            return std::make_shared<BSplineCurve<2>>(1, std::vector<double>{low, low, 1., 1.}, std::vector<Vec2>{{x, low}, {x, 1.}});
        };
        faces.push_back({s,
                         false,
                         {{{e, false, line({0, low}, {1, low})},
                           {3 + e, true, vertical(0.)},
                           {6 + e, true, line({0, 1}, {1, 1})},
                           {3 + next, false, vertical(1.)}}}});
        auto a = points[e + 3], b = points[next + 3];
        base.push_back({6 + e, false, line({a.x(), a.y()}, {b.x(), b.y()})});
    }
    std::reverse(base.begin(), base.end());
    faces.push_back({std::make_shared<Plane>(Frame3(Vec3(0, 0, -8.), Vec3(0, 0, 1), Vec3(1, 0, 0))), false, {base}});
    return Body::buildSheet(points, edges, faces);
}
double splineVolume(double k, double knot = .5) {
    double l = 1. - knot;
    double h = k * std::pow(l, 4) / 4., d = 3 * h + (knot - 1. / 3.) * k * std::pow(l, 3);
    return 178. * (8. + k * std::pow(l, 5) / 10. + 2. * 8. * 11. / 12. + 4. / 3. * (11. * h / 12. + d / 4.));
}
Body automaticFill(const Body &sheet, FillReport &report) {
    auto b = std::make_shared<const Body>(sheet);
    std::vector<FillContact> supports;
    for (auto e : sheet.edgeIds())
        if (sheet.isLaminar(e)) {
            const auto &edge = sheet.edge(e);
            supports.push_back({b, sheet.finFace(edge.forward.valid() ? edge.forward : edge.backward)});
        }
    std::reverse(supports.begin(), supports.end());
    return fillSurface({}, {}, supports, {}, &report);
}
} // namespace

FK_TEST(BlendTriangleAcrossKnots) {
    for (double k : {4., -2.})
        for (double c : {1., 1.25})
            for (auto pose : roofPoses) {
                auto sheet = readBodyBinary(writeBodyBinary(transformBody(splineWalls(k, c), pose)));
                FK_CHECK(checkBody(sheet, {true, true, true}).empty());
                FillReport report;
                auto fill = readBodyBinary(writeBodyBinary(automaticFill(sheet, report)));
                FK_CHECK(report.contactPieces == 3 && report.spans > 1);
                FK_CHECK(report.boundaryDeviation <= linearResolution() && report.tangentAngle <= angularResolution());
                checkValid(fill);
                checkClosure(sheet, roofEdges, splineVolume(k), 2);
            }
}

FK_TEST(BlendTriangleInteriorContacts) {
    for (double low : {-.125, -.001})
        for (double k : {4., -2.})
            for (double c : {1., 1.25})
                for (auto pose : roofPoses) {
                    auto sheet = readBodyBinary(writeBodyBinary(transformBody(splineWalls(k, c, low), pose)));
                    FK_CHECK(checkBody(sheet, {true, true, true}).empty());
                    auto before = writeBodyBinary(sheet);
                    FillReport report;
                    auto fill = readBodyBinary(writeBodyBinary(automaticFill(sheet, report)));
                    FK_CHECK(before == writeBodyBinary(sheet));
                    FK_CHECK(report.contactPieces == 3 && report.spans == 2);
                    FK_CHECK(report.boundaryDeviation <= linearResolution() && report.tangentAngle <= angularResolution());
                    checkValid(fill);
                    const auto &face = fill.face(fill.faces().front());
                    const auto &s = *face.surface;
                    // Flusso di z ez sopra il piano di riferimento. Ordine 8,
                    // separando le campate anche sul cateto interno alla diagonale.
                    const auto z = pose.applyToVector({0., 0., 1.}), o = pose.applyToPoint({});
                    auto gauss = [](double a, double b, auto f) {
                        const double x[] = {.1834346424956498, .525532409916329, .7966664774136267, .9602898564975363};
                        const double w[] = {.362683783378362, .3137066458778873, .2223810344533745, .1012285362903763};
                        double sum = 0.;
                        for (int j = 0; j < 4; j++)
                            for (double sign : {-1., 1.})
                                sum += w[j] * f(.5 * (a + b + sign * (b - a) * x[j]));
                        return sum * .5 * (b - a);
                    };
                    auto section = [&](double u) {
                        auto flux = [&](double v) {
                            Vec3 jet[4];
                            s.evaluate(u, v, 1, jet);
                            return dot(z, jet[0] - o) * std::abs(dot(z, cross(jet[2], jet[1])));
                        };
                        return gauss(0., std::min(.5, 1. - u), flux) + (u < .5 ? gauss(.5, 1. - u, flux) : 0.);
                    };
                    FK_CHECK_NEAR(gauss(0., .5, section) + gauss(.5, 1., section), 178. * k / 320., 178. * std::abs(k) / 320. * 1.e-7);
                    for (int e = 0; e < 3; e++) {
                        const auto &wall = *sheet.face(FaceId{e}).surface;
                        auto edge = fill.edge(EdgeId{e});
                        const auto &fin = fill.fin(edge.forward.valid() ? edge.forward : edge.backward);
                        for (int i = 0; i <= 16; i++) {
                            double t = i / 16.;
                            auto p = fin.pcurve->point(t);
                            FK_CHECK_NEAR(distance(edge.curve->point(t), wall.point(t, 0.)), 0., linearResolution());
                            FK_CHECK_NEAR(distance((face.sense ? 1. : -1.) * s.normal(p.x(), p.y()),
                                                   (sheet.face(FaceId{e}).sense ? 1. : -1.) * wall.normal(t, 0.)),
                                          0., angularResolution());
                        }
                    }
                }
}
FK_TEST(BlendTriangleContactLimits) {
    for (auto pose : roofPoses) {
        auto place = [&](const Body &b) { return readBodyBinary(writeBodyBinary(transformBody(b, pose))); };
        FillReport report;
        auto closed = place(roundedRoof(2.));
        checkValid(readBodyBinary(writeBodyBinary(automaticFill(closed, report))));
        FK_CHECK(report.contactPieces == 3 && report.spans == 1);
        auto sheet = place(roofSupports(12., 1.35));
        checkValid(readBodyBinary(writeBodyBinary(automaticFill(sheet, report))));
        FK_CHECK(report.contactPieces == 3 && report.spans == 1);
        for (double defect : {-.001, .001})
            FK_CHECK_THROWS(automaticFill(place(roofSupports(12., 1.35, defect)), report));
        FK_CHECK_THROWS(automaticFill(place(splineWalls(4., 1.25, .001)), report));
        auto b = std::make_shared<const Body>(sheet);
        auto other = std::make_shared<const Body>(sheet);
        std::vector<FillContact> c{{b, FaceId{0}}, {b, FaceId{1}}, {other, FaceId{2}}};
        FK_CHECK_THROWS(fillSurface({}, {}, c, {}, &report));
        c[2] = c[0];
        FK_CHECK_THROWS(fillSurface({}, {}, c, {}, &report));
    }
}

// Il complemento binario di 0,3 perde una cifra. La rete non deve
// aggiungere una cella infinitesima. La riflessione inverte le fin
// ma non può modificare la diagonale del dominio.
FK_TEST(BlendTriangleAsymmetricKnots) {
    for (double knot : {.25, .3})
        for (auto pose : roofPoses) {
            auto sheet = readBodyBinary(writeBodyBinary(transformBody(splineWalls(2., 1.25, 0., knot), pose)));
            FillReport report;
            auto fill = readBodyBinary(writeBodyBinary(automaticFill(sheet, report)));
            FK_CHECK(report.contactPieces == 3 && report.spans == 2);
            FK_CHECK(report.boundaryDeviation <= linearResolution() && report.tangentAngle <= angularResolution());
            checkValid(fill);
            checkClosure(sheet, roofEdges, splineVolume(2., knot), 2);
        }
}

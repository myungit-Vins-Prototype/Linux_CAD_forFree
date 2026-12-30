#include <BRepAdaptor_Curve.hxx>
#include <BRepGProp.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GProp_GProps.hxx>
#include <TopExp_Explorer.hxx>
#include <gp_Mat.hxx>

#include "fk_body_check.h"
#include "fk_cap_offset.h"
#include "fk_bspline_surface.h"
#include "fk_bspline.h"
#include "fk_extrude.h"
#include "fk_mass.h"
#include "fk_parallel.h"
#include "fk_body_io.h"
#include <cstring>
#include <future>
#include <typeinfo>
#include "fk_pcurve.h"
#include "fk_primitives.h"
#include "fk_revolve.h"
#include "fk_quadrature.h"
#include "fk_test_profiles.h"

using namespace fktest;

namespace {

using Matrix = std::array<std::array<double, 3>, 3>;

// Tensore d'inerzia locale (assi del sistema) portato negli assi globali: R I R^T.
Matrix toGlobal(const Frame3 &frame, const Matrix &local) {
    const Vec3 axes[3] = {frame.xDir(), frame.yDir(), frame.zDir()};
    Matrix result{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int a = 0; a < 3; ++a)
                for (int b = 0; b < 3; ++b) result[i][j] += axes[a][i] * local[a][b] * axes[b][j];
    return result;
}

// Tensore d'inerzia da momenti secondi centrali M: I = tr(M) Id - M.
Matrix inertiaFromMoments(const Matrix &m) {
    const double trace = m[0][0] + m[1][1] + m[2][2];
    Matrix result{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) result[i][j] = (i == j ? trace : 0.0) - m[i][j];
    return result;
}

Matrix fromOcct(const gp_Mat &m) {
    Matrix result{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) result[i][j] = m.Value(i + 1, j + 1);
    return result;
}

struct Expected {
    double volume, area;
    Vec3 centroid;
    Matrix inertia;
};

void checkProperties(const MassProperties &actual, const Expected &expected, double tolerance) {
    FK_CHECK_NEAR(actual.volume, expected.volume, tolerance * expected.volume);
    FK_CHECK_NEAR(actual.area, expected.area, tolerance * expected.area);
    const double size = std::cbrt(expected.volume);
    FK_CHECK_NEAR(distance(actual.centroid, expected.centroid), 0.0, tolerance * std::max(size, norm(expected.centroid)));
    double scale = 0.0;
    for (const auto &row : expected.inertia)
        for (double value : row) scale = std::max(scale, std::fabs(value));
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) FK_CHECK_NEAR(actual.inertia[i][j], expected.inertia[i][j], tolerance * scale);
}

// Momenti della regione piana con il teorema di Green lungo i tratti:
// A = \oint x dy, \int x = \oint x^2/2 dy, \int y = -\oint y^2/2 dx,
// \int x^2 = \oint x^3/3 dy, \int y^2 = -\oint y^3/3 dx, \int xy = \oint x^2 y/2 dy.
std::array<double, 6> greenMoments(const ProfileRegion &region) {
    std::array<double, 6> total{};
    auto addLoop = [&](const ProfileLoop &loop) {
        for (const ProfileSegment &segment : loop.segments) {
            const std::vector<double> breaks = segment.curve->breakpoints(segment.range);
            for (int k = 0; k < 6; ++k)
                for (std::size_t i = 0; i + 1 < breaks.size(); ++i)
                    total[k] += detail::integrate([&](double t) {
                        Vec2 d[2];
                        segment.curve->evaluate(t, 1, d);
                        const double x = d[0].x(), y = d[0].y(), dx = d[1].x(), dy = d[1].y();
                        switch (k) {
                        case 0: return x * dy;
                        case 1: return x * x / 2 * dy;
                        case 2: return -y * y / 2 * dx;
                        case 3: return x * x * x / 3 * dy;
                        case 4: return -y * y * y / 3 * dx;
                        default: return x * x * y / 2 * dy;
                        }
                    }, breaks[i], breaks[i + 1], 1e-15);
        }
    };
    addLoop(region.outer);
    for (const ProfileLoop &hole : region.holes) addLoop(hole);
    return total;
}

// Prisma retto su una regione piana: momenti della regione con il teorema di
// Green (integrali lungo le curve, indipendenti dall'integrazione sulle
// facce) e direzione di estrusione in forma chiusa; perimetro da OCCT.
// Niente BRepGProp::SurfaceProperties per i momenti secondi: sulla faccia con
// un foro a spline, anche con Eps = 1e-13, sbaglia I_xx di 3e-6 (relativo) e
// il baricentro di 1e-8, mentre l'area torna.
Expected prismReference(const ProfileRegion &region, const Frame3 &frame, double height) {
    const std::array<double, 6> g = greenMoments(region);
    const double area = g[0], cx = g[1] / area, cy = g[2] / area;
    const double h = std::fabs(height);
    Matrix m{};  // momenti secondi centrali del prisma, assi locali
    m[0][0] = (g[3] - area * cx * cx) * h;
    m[1][1] = (g[4] - area * cy * cy) * h;
    m[0][1] = m[1][0] = (g[5] - area * cx * cy) * h;
    m[2][2] = area * h * h * h / 12.0;

    const TopoDS_Face base = occtFace(region, Frame3());
    GProp_GProps properties;
    BRepGProp::SurfaceProperties(base, properties, 1e-13);
    FK_CHECK_NEAR(std::fabs(properties.Mass()), area, 1e-11 * area);
    double perimeter = 0.0;
    for (TopExp_Explorer edges(base, TopAbs_EDGE); edges.More(); edges.Next()) {
        BRepAdaptor_Curve curve(TopoDS::Edge(edges.Current()));
        perimeter += GCPnts_AbscissaPoint::Length(curve, 1e-12);
    }
    return {area * h, 2.0 * area + perimeter * h, frame.toGlobal(Vec3(cx, cy, 0.5 * height)),
            toGlobal(frame, inertiaFromMoments(m))};
}

// Dopo aver cambiato la geometria le SP-curve vanno ricalcolate.
void resetPCurves(Body &body) {
    for (FinId f : body.fins()) body.fin(f).pcurve = nullptr;
    FK_CHECK(computePCurves(body) == 0);
}

bool valid(const Body &body) {
    const std::vector<CheckIssue> issues = checkBody(body);
    for (const CheckIssue &issue : issues) reportFailure(__FILE__, __LINE__, describe(issue.code) + ": " + issue.message);
    return issues.empty();
}

// Solido con due facce e un solo edge chiuso (mvfs + mef): la faccia della
// fin forward (il cerchio percorso nel suo verso) prende `forwardSurface`,
// l'altra il piano del cerchio con la normale opposta all'asse. Senza
// SP-curve: qui le proprieta' di massa passano per l'inversione della superficie.
Body capBody(const Circle<3> &circle, const SurfacePtr &forwardSurface) {
    Body body;
    const Body::MvfsResult start = body.mvfs(circle.point(0.0));
    const Body::MefResult closing = body.mef(start.loop);
    Edge &edge = body.edge(closing.edge);
    edge.curve = std::make_shared<Circle<3>>(circle);
    edge.range = {0.0, kTwoPi};
    const Vec3 axis = cross(circle.xAxis(), circle.yAxis());
    const FaceId forward = body.finFace(edge.forward), backward = body.finFace(edge.backward);
    body.face(forward).surface = forwardSurface;
    body.face(backward).surface = std::make_shared<Plane>(Frame3(circle.center(), -axis, circle.xAxis()));
    return body;
}

}

// Parallelepipedi in posizione e orientamento casuali: tutto in forma chiusa.
FK_TEST(MassOfBoxes) {
    std::mt19937 rng(200);
    for (int trial = 0; trial < 20; ++trial) {
        const Frame3 frame = randomFrame(rng, 200.0);
        const double a = uniform(rng, 0.1, 50.0), b = uniform(rng, 0.1, 50.0), c = uniform(rng, 0.1, 50.0);
        const Body body = makeBox(frame, a, b, c);
        const double volume = a * b * c;
        Matrix local{};
        local[0][0] = volume * (b * b + c * c) / 12.0;
        local[1][1] = volume * (a * a + c * c) / 12.0;
        local[2][2] = volume * (a * a + b * b) / 12.0;
        checkProperties(massProperties(body), {volume, 2.0 * (a * b + b * c + a * c), frame.toGlobal(Vec3(a, b, c) * 0.5),
                                               toGlobal(frame, local)}, 1e-11);
    }
}

// Cilindri (fianco senza cucitura, due loop), anche con altezza negativa.
FK_TEST(MassOfCylinders) {
    std::mt19937 rng(201);
    for (int trial = 0; trial < 20; ++trial) {
        const Frame3 frame = randomFrame(rng, 200.0);
        const double r = uniform(rng, 0.1, 30.0), h = uniform(rng, 0.1, 60.0) * (trial % 2 ? -1.0 : 1.0);
        const Body body = makeCylinder(frame, r, h);
        const double volume = kPi * r * r * std::fabs(h);
        Matrix local{};
        local[0][0] = local[1][1] = volume * (3.0 * r * r + h * h) / 12.0;
        local[2][2] = volume * r * r / 2.0;
        checkProperties(massProperties(body), {volume, kTwoPi * r * (r + std::fabs(h)), frame.toGlobal(Vec3(0, 0, 0.5 * h)),
                                               toGlobal(frame, local)}, 1e-11);
    }
}

// Prismi poligonali con fori contro BRepGProp::VolumeProperties (esatto sulle
// facce piane).
FK_TEST(MassOfPrismsMatchesOcct) {
    std::mt19937 rng(202);
    for (int trial = 0; trial < 10; ++trial) {
        const Frame3 frame = randomFrame(rng, 100.0);
        std::vector<Vec2> outer;
        for (int i = 0; i < 14; ++i) {
            const double angle = kTwoPi * i / 14.0, radius = (i % 2 ? 6.0 : 12.0) * uniform(rng, 0.9, 1.1);
            outer.push_back(Vec2(radius * std::cos(angle), radius * std::sin(angle)));
        }
        const std::vector<std::vector<Vec2>> holes{{Vec2(-3, -1), Vec2(-1, -1), Vec2(-1, 1), Vec2(-3, 1)},
                                                   {Vec2(1, -1), Vec2(3, -2), Vec2(2.5, 1.5)}};
        const double height = uniform(rng, 1.0, 20.0);
        const Body body = makePrism(frame, outer, holes, height);
        const MassProperties actual = massProperties(body);

        ProfileRegion region;
        auto loop = [](const std::vector<Vec2> &points) {
            ProfileLoop result;
            for (std::size_t i = 0; i < points.size(); ++i) result.segments.push_back(lineSegment(points[i], points[(i + 1) % points.size()]));
            return result;
        };
        region.outer = loop(outer);
        for (const std::vector<Vec2> &hole : holes) region.holes.push_back(reversed(loop(hole)));
        const TopoDS_Shape reference = BRepPrimAPI_MakePrism(occtFace(region, frame), gp_Vec(toPnt(Vec3()), toPnt(height * frame.zDir()))).Shape();
        GProp_GProps volume, surface;
        BRepGProp::VolumeProperties(reference, volume, 1e-12);
        BRepGProp::SurfaceProperties(reference, surface, 1e-12);
        checkProperties(actual, {volume.Mass(), surface.Mass(), fromOcct(volume.CentreOfMass()), fromOcct(volume.MatrixOfInertia())},
                        1e-9);
    }
}

// Estrusioni di profili con archi, ellissi, spline e NURBS (fianchi
// cilindrici ed estrusi) contro il riferimento composto (prismReference).
FK_TEST(MassOfExtrusions) {
    std::mt19937 rng(203);
    for (int trial = 0; trial < 12; ++trial) {
        const Frame3 frame = randomFrame(rng, 50.0);
        const double height = uniform(rng, 0.5, 30.0) * (trial % 3 == 0 ? -1.0 : 1.0);
        std::vector<ProfileSegment> segments;
        switch (trial % 4) {
        case 0:
            segments = roundedRectangle(Vec2(-10, -6), 20.0, 12.0, 2.5);
            segments.push_back(arcSegment(Vec2(-4, 0), 2.0, 0.0, kTwoPi));
            segments.push_back(closedSpline(Vec2(4, 0), 2.0, false));
            break;
        case 1:
            segments = {closedSpline(Vec2(), 8.0, true),
                        {std::make_shared<Ellipse<2>>(makeEllipse(Vec2(0.5, 0.3), 2.0, 1.0)), {0.0, kTwoPi}}};
            break;
        case 2: {
            auto spline = std::make_shared<BSplineCurve<2>>(
                3, std::vector<double>{0, 0, 0, 0, 0.5, 1, 1, 1, 1},
                std::vector<Vec2>{Vec2(-5, 0), Vec2(-4, 4), Vec2(0, 6), Vec2(4, 2), Vec2(5, 0)});
            segments = {{spline, spline->domain()}, lineSegment(Vec2(5, 0), Vec2(0, -3)), lineSegment(Vec2(0, -3), Vec2(-5, 0))};
            break;
        }
        default:
            segments = {lineSegment(Vec2(0, -3), Vec2(0, 3)), arcSegment(Vec2(), 3.0, kHalfPi, 1.5 * kPi)};
            break;
        }
        const Profile profile = buildProfile(segments, 1e-6);
        FK_CHECK(profile.regions.size() == 1);
        if (profile.regions.size() != 1) continue;
        const ProfileRegion &region = profile.regions.front();
        const Body body = makeExtrusion(frame, region, height);
        checkProperties(massProperties(body), prismReference(region, frame, height), 1e-11);
    }
}

// Tronco di cono: il cilindro di makeCylinder con il cerchio superiore
// ristretto e il fianco conico. Confronto con la forma chiusa e con OCCT.
FK_TEST(MassOfConeFrustum) {
    std::mt19937 rng(204);
    for (int trial = 0; trial < 8; ++trial) {
        const Frame3 frame = randomFrame(rng, 100.0);
        const double r1 = uniform(rng, 1.0, 20.0), r2 = uniform(rng, 0.5, 20.0), h = uniform(rng, 1.0, 40.0);
        Body body = makeCylinder(frame, r1, h);
        for (EdgeId e : body.edges()) {
            Edge &edge = body.edge(e);
            const auto &circle = static_cast<const Circle<3> &>(*edge.curve);
            if (dot(circle.center() - frame.origin(), frame.zDir()) < 0.5 * h) continue;
            edge.curve = std::make_shared<Circle<3>>(circle.center(), circle.xAxis(), circle.yAxis(), r2);
            body.vertex(body.edgeStart(e)).point = edge.curve->point(edge.range.lo);
        }
        for (FaceId f : body.faces())
            if (body.face(f).surface->type() == SurfaceType::Cylinder)
                body.face(f).surface = std::make_shared<ConicalSurface>(frame, std::atan((r2 - r1) / h), r1);
        resetPCurves(body);
        FK_CHECK(valid(body));

        const double volume = kPi * h * (r1 * r1 + r1 * r2 + r2 * r2) / 3.0;
        const double zc = h * (r1 * r1 + 2.0 * r1 * r2 + 3.0 * r2 * r2) / (4.0 * (r1 * r1 + r1 * r2 + r2 * r2));
        const double slant = std::hypot(h, r2 - r1);
        const TopoDS_Shape cone = BRepPrimAPI_MakeCone(gp_Ax2(toPnt(frame.origin()), toDir(frame.zDir()), toDir(frame.xDir())), r1, r2, h).Shape();
        GProp_GProps properties;
        BRepGProp::VolumeProperties(cone, properties, 1e-12);
        const MassProperties actual = massProperties(body);
        checkProperties(actual, {volume, kPi * (r1 * r1 + r2 * r2 + (r1 + r2) * slant), frame.toGlobal(Vec3(0, 0, zc)),
                                 fromOcct(properties.MatrixOfInertia())}, 1e-9);
        FK_CHECK_NEAR(properties.Mass(), volume, 1e-9 * volume);
    }
}

// Facce che contengono un polo: cono fino al vertice, semisfera, sfera
// intera (faccia senza loop), toro intero e mezzo toro (fascia sul toro).
FK_TEST(MassWithPolesAndTori) {
    std::mt19937 rng(205);
    for (int trial = 0; trial < 6; ++trial) {
        const Frame3 frame = randomFrame(rng, 50.0);
        const double r = uniform(rng, 1.0, 15.0), h = uniform(rng, 1.0, 30.0);
        const Circle<3> base = makeCircle(frame, r);

        {  // cono pieno: la faccia conica contiene il vertice
            const Body cone = capBody(base, std::make_shared<ConicalSurface>(frame, -std::atan(r / h), r));
            FK_CHECK(valid(cone));
            const double volume = kPi * r * r * h / 3.0;
            Matrix local{};
            local[0][0] = local[1][1] = volume * (3.0 * r * r / 20.0 + 3.0 * h * h / 80.0);
            local[2][2] = volume * 3.0 * r * r / 10.0;
            checkProperties(massProperties(cone), {volume, kPi * r * (r + std::hypot(r, h)), frame.toGlobal(Vec3(0, 0, 0.25 * h)),
                                                   toGlobal(frame, local)}, 1e-11);
        }
        {  // semisfera: la faccia sferica contiene il polo nord
            const Body hemisphere = capBody(base, std::make_shared<SphericalSurface>(frame, r));
            FK_CHECK(valid(hemisphere));
            const double volume = 2.0 * kPi * r * r * r / 3.0;
            Matrix local{};
            local[0][0] = local[1][1] = volume * 83.0 * r * r / 320.0;
            local[2][2] = volume * 2.0 * r * r / 5.0;
            checkProperties(massProperties(hemisphere), {volume, 3.0 * kPi * r * r, frame.toGlobal(Vec3(0, 0, 3.0 * r / 8.0)),
                                                         toGlobal(frame, local)}, 1e-11);
        }
        {  // sfera intera: una faccia senza edge (loop di un vertice isolato)
            Body sphere;
            const Body::MvfsResult start = sphere.mvfs(frame.toGlobal(Vec3(r, 0, 0)));
            sphere.face(start.face).surface = std::make_shared<SphericalSurface>(frame, r);
            const double volume = 4.0 * kPi * r * r * r / 3.0;
            Matrix local{};
            local[0][0] = local[1][1] = local[2][2] = volume * 2.0 * r * r / 5.0;
            checkProperties(massProperties(sphere), {volume, 4.0 * kPi * r * r, frame.origin(), toGlobal(frame, local)}, 1e-11);
        }
        const double R = r + uniform(rng, 0.5, 10.0), rho = uniform(rng, 0.2, 1.0) * r;
        {  // toro intero
            Body torus;
            const Body::MvfsResult start = torus.mvfs(frame.toGlobal(Vec3(R + rho, 0, 0)));
            torus.face(start.face).surface = std::make_shared<ToroidalSurface>(frame, R, rho);
            const double volume = 2.0 * kPi * kPi * R * rho * rho;
            Matrix local{};
            local[0][0] = local[1][1] = volume * (4.0 * R * R + 5.0 * rho * rho) / 8.0;
            local[2][2] = volume * (4.0 * R * R + 3.0 * rho * rho) / 4.0;
            checkProperties(massProperties(torus), {volume, 4.0 * kPi * kPi * R * rho, frame.origin(), toGlobal(frame, local)}, 1e-11);
        }
        {  // cilindro di raggio R e altezza 2 rho con il fianco sostituito dalla meta' esterna del toro
            const Frame3 shifted(frame.origin() - rho * frame.zDir(), frame.zDir(), frame.xDir());
            Body body = makeCylinder(shifted, R, 2.0 * rho);
            for (FaceId f : body.faces())
                if (body.face(f).surface->type() == SurfaceType::Cylinder)
                    body.face(f).surface = std::make_shared<ToroidalSurface>(frame, R, rho);
            resetPCurves(body);
            FK_CHECK(valid(body));
            // Volume: cilindro + meta' esterna del toro (Pappo: semicerchio con baricentro a R + 4 rho / 3 pi).
            const double volume = 2.0 * kPi * R * R * rho + kPi * kPi * R * rho * rho + 4.0 * kPi * rho * rho * rho / 3.0;
            const double area = 2.0 * kPi * R * R + 2.0 * kPi * rho * (kPi * R + 2.0 * rho);
            const MassProperties actual = massProperties(body);
            FK_CHECK_NEAR(actual.volume, volume, 1e-9 * volume);
            FK_CHECK_NEAR(actual.area, area, 1e-9 * area);
            FK_CHECK(distance(actual.centroid, frame.origin()) <= 1e-9 * R);
        }
    }
}

FK_TEST(FaceAreas) {
    const Body box = makeBox(Frame3(), 2.0, 3.0, 5.0);
    double total = 0.0;
    for (FaceId f : box.faces()) {
        const double a = faceArea(box, f);
        FK_CHECK(std::fabs(a - 6.0) < 1e-12 || std::fabs(a - 10.0) < 1e-12 || std::fabs(a - 15.0) < 1e-12);
        total += a;
    }
    FK_CHECK_NEAR(total, 62.0, 1e-11);
}

// Vertici tolleranti (estremi dello schizzo uniti entro 1e-6) e casi non
// gestiti, che devono essere segnalati e non dare numeri sbagliati.
FK_TEST(QuadratureStopsOnIntegrandNoise) {
    // Integrando costante con un rumore deterministico poco sopra la stima di
    // arrotondamento (come le derivate di una B-spline con nodi molto fitti,
    // 1476.prt): la bisezione non riduce l'errore e senza il controllo del
    // rumore percorreva l'albero intero fino alla profondita' 30.
    long evaluations = 0;
    const auto f = [&](double s) {
        ++evaluations;
        detail::Evaluation<1> out;
        const double noise = std::sin(7.3e18 * s) * std::cos(1.9e19 * s);
        out.value[0] = 2.0 + 2e-12 * noise;
        out.magnitude[0] = 2.0;
        return out;
    };
    const detail::Evaluation<1> result = detail::integrateVector<1>(f, 0.0, 1e-10, 1e-14, 1e-15);
    FK_CHECK_NEAR(result.value[0], 2e-10, 1e-20);
    FK_CHECK(evaluations < 100000);
}

FK_TEST(PreliminaryVolumeCubicCap) {
    // Scatola unitaria con coperchio che si alza solo all'interno.
    // Integrale di una base N_i di grado p = (t[i+p+1]-t[i])/(p+1).
    const std::vector<double> u{0,0,0,1,1,1};
    const std::vector<double> v{0,0,0,0,.125,.25,.5,.75,.875,1,1,1,1};
    const int count = int(v.size()) - 4;
    for (double height : {-.2, .3}) {
        Body box = makeBox(Frame3(), 1, 1, 1);
        std::vector<Vec3> poles;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < count; ++j) {
                const double y = (v[j+1] + v[j+2] + v[j+3]) / 3.;
                const bool raised = i == 1 && j > 0 && j < count - 1;
                poles.emplace_back(i * .5, y, raised ? 1. + height : 1.);
            }
        for (FaceId id : box.faces()) {
            auto &surface = box.face(id).surface;
            if (surface->type() == SurfaceType::Plane && static_cast<const Plane &>(*surface).frame().zDir().z() == 1.)
                surface = std::make_shared<BSplineSurface>(2, 3, u, v, 3, count, poles);
        }
        const double expected = 1. + height / 3. * (1. - 2. * .125 / 4.);
        FK_CHECK_NEAR(detail::preliminaryVolume(box), expected, 1e-11);
        FK_CHECK_NEAR(massProperties(box).volume, expected, 1e-11);
    }
}

FK_TEST(MassEdgeCases) {
    const double gap = 5e-7;
    const std::vector<ProfileSegment> segments = {lineSegment(Vec2(0, 0), Vec2(10, 0)), lineSegment(Vec2(10, gap), Vec2(10, 10)),
                                                  lineSegment(Vec2(10, 10), Vec2(0, 10)), lineSegment(Vec2(0, 10), Vec2(0, 0))};
    const Body tolerant = makeExtrusion(Frame3(), buildProfile(segments, 1e-6).regions.front(), 2.0);
    const MassProperties properties = massProperties(tolerant);
    FK_CHECK_NEAR(properties.volume, 200.0, 1e-5);
    FK_CHECK(distance(properties.centroid, Vec3(5, 5, 1)) < 1e-6);

    Body open;  // piano senza bordo: faccia illimitata
    const Body::MvfsResult start = open.mvfs(Vec3());
    open.face(start.face).surface = std::make_shared<Plane>(Frame3());
    FK_CHECK_THROWS(massProperties(open));
    FK_CHECK_THROWS(detail::preliminaryVolume(open));
    Body noSurface = makeBox(Frame3(), 1, 1, 1);
    noSurface.face(noSurface.faces().front()).surface = nullptr;
    FK_CHECK_THROWS(massProperties(noSurface));
}

// Una guida UV verticale puo' essere razionale e avere molte campate:
// il suo contributo -G du resta nullo, senza valutazioni ripetute in 3D.
FK_TEST(MassVerticalSplineSkipsNullFlux) {
    class CountedEdge final : public Curve<3> {
    public:
        CountedEdge(CurvePtr<2> uv,int &calls):uv_(std::move(uv)),calls_(calls){}
        CurveType type() const override{return CurveType::Other;}
        Interval domain() const override{return uv_->domain();}
        std::vector<double> breakpoints(const Interval&r) const override{return uv_->breakpoints(r);}
        void evaluate(double t,int order,Vec3*out) const override {
            ++calls_;std::vector<Vec2> p(order+1);uv_->evaluate(t,order,p.data());
            for(int i=0;i<=order;++i)out[i]=Vec3(p[i].x(),p[i].y(),0);
        }
    private:CurvePtr<2> uv_;int &calls_;
    };
    for(bool rational:{false,true}) {
        const int count=64;std::vector<double> knots(4,0);
        for(int i=1;i<count;++i)knots.push_back(double(i)/count);
        knots.insert(knots.end(),4,1);
        const int n=int(knots.size())-4;std::vector<Vec2> poles;std::vector<double> weights;
        for(int i=0;i<n;++i){poles.emplace_back(1,double(i)/(n-1));if(rational)weights.push_back(i%2?2.:1.);}
        auto vertical=std::make_shared<BSplineCurve<2>>(3,knots,poles,weights);int calls=0;
        const std::vector<Vec3> points{{0,0,0},{1,0,0},{1,1,0},{0,1,0}};
        std::vector<Body::BuildEdge> edges;std::vector<Body::BuildFin> fins;
        for(int i=0;i<4;++i){CurvePtr<2> uv;CurvePtr<3> curve;
            if(i==1){uv=vertical;curve=std::make_shared<CountedEdge>(uv,calls);}
            else {uv=std::make_shared<BSplineCurve<2>>(1,std::vector<double>{0,0,1,1},std::vector<Vec2>{{points[i].x(),points[i].y()},{points[(i+1)%4].x(),points[(i+1)%4].y()}});curve=std::make_shared<Line<3>>(points[i],points[(i+1)%4]-points[i]);}
            edges.push_back({i,(i+1)%4,curve,{0,1}});fins.push_back({i,true,uv});}
        const Body body=Body::buildSheet(points,edges,{{std::make_shared<Plane>(Frame3()),true,{fins}}});
        calls=0;FK_CHECK_NEAR(faceArea(body,body.faces().front()),1.,1e-12);
        FK_CHECK(calls<30);
    }
}


// Stesse proprieta' bit per bit fra il percorso automatico e quello locale
// di un worker annidato. La formula del prisma fornisce un riferimento
// indipendente per volume, anche con verso di estrusione e spessore diversi.
FK_TEST(MassParallelPreservesResultsAndInput) {
    const auto equal=[](const MassProperties &a,const MassProperties &b) {
        const auto same=[](double x,double y){return std::memcmp(&x,&y,sizeof(x))==0;};
        FK_CHECK(same(a.volume,b.volume) && same(a.area,b.area));
        for(int i=0;i<3;++i) {
            FK_CHECK(same(a.centroid[i],b.centroid[i]));
            for(int j=0;j<3;++j)FK_CHECK(same(a.inertia[i][j],b.inertia[i][j]));
        }
    };
    std::vector<Vec2> polygon;
    for(int i=0;i<17;++i){const double t=kTwoPi*i/17.;polygon.emplace_back(3*std::cos(t),3*std::sin(t));}
    const double section=.5*17*9*std::sin(kTwoPi/17.);
    for(double height:{2.,-2.,1e-4})for(const Vec3 origin:{Vec3(),Vec3(1e5,-2e5,3e5)}) {
        const Body body=makePrism(Frame3(origin,Vec3(1,2,3),Vec3(2,-1,0)),polygon,{},height);
        const std::string input=writeBodyBinary(body);
        const auto serial=[&] {
            struct Local { unsigned saved=parallelDepth;Local(){++parallelDepth;}~Local(){parallelDepth=saved;} } local;
            return massProperties(body);
        };
        const auto reference=serial();
        const auto actual=massProperties(body);
        equal(actual,reference);
        FK_CHECK_NEAR(actual.volume,section*std::fabs(height),1e-6*section*std::fabs(height));
        auto first=std::async(std::launch::async,[&]{return massProperties(body);});
        auto second=std::async(std::launch::async,[&]{return massProperties(body);});
        equal(first.get(),reference);equal(second.get(),reference);
        FK_CHECK(writeBodyBinary(body)==input);
    }
    // Otto archi NURBS razionali: dieci facce e superfici estruse curve,
    // con volume/area del cilindro noti senza usare il solver di massa.
    ProfileRegion region;
    const Circle<2> circle(Vec2(),Vec2(1,0),Vec2(0,1),3.);
    for(int i=0;i<8;++i) {
        const double lo=kTwoPi*i/8.,hi=kTwoPi*(i+1)/8.;
        auto curve=std::make_shared<BSplineCurve<2>>(toBSpline(circle,lo,hi));
        region.outer.segments.push_back({curve,{lo,hi}});
    }
    const Body curved=makeExtrusion(Frame3(),region,2.);
    const auto original=writeBodyBinary(curved);
    const auto actual=massProperties(curved);
    MassProperties reference;
    {struct Local { unsigned saved=parallelDepth;Local(){++parallelDepth;}~Local(){parallelDepth=saved;} } local;reference=massProperties(curved);}
    equal(actual,reference);
    FK_CHECK_NEAR(detail::preliminaryVolume(curved), 18*kPi, 1e-9);
    FK_CHECK(curved.faces().size()==10);
    FK_CHECK_NEAR(actual.volume,18*kPi,1e-9);
    FK_CHECK_NEAR(actual.area,30*kPi,1e-9);
    FK_CHECK_NEAR(distance(actual.centroid,Vec3(0,0,1)),0,1e-10);
    FK_CHECK(writeBodyBinary(curved)==original);
}

FK_TEST(MassParallelPreservesFirstFailureAndCancellation) {
    std::vector<Vec2> polygon;
    for(int i=0;i<12;++i){const double t=kTwoPi*i/12.;polygon.emplace_back(std::cos(t),std::sin(t));}
    Body body=makePrism(Frame3(),polygon,{},1.);
    const auto faces=body.faces();
    body.face(faces[0]).loops.clear();
    body.face(faces[1]).surface=nullptr;
    const auto error=[&] {
        try{massProperties(body);}
        catch(const std::exception &e){return std::string(typeid(e).name())+":"+e.what();}
        return std::string();
    };
    std::string reference;
    {struct Local { unsigned saved=parallelDepth;Local(){++parallelDepth;}~Local(){parallelDepth=saved;} } local;reference=error();}
    FK_CHECK(!reference.empty());
    for(int repeat=0;repeat<4;++repeat)FK_CHECK(error()==reference);
    const Body valid=makePrism(Frame3(),polygon,{},1.);
    const auto token=std::make_shared<std::atomic<bool>>(true);
    bool cancelled=false;
    {CancellationScope scope(token);try{massProperties(valid);}catch(const OperationCancelled &){cancelled=true;}}
    FK_CHECK(cancelled);
    FK_CHECK_NEAR(massProperties(valid).volume,3.,1e-10);
}

FK_TEST(MassShortInnerAxisCubicCap) {
    // Calotta cubica su una rete allungata, con volume noto.
    const std::vector<double> u{0,0,0,1,1,1};
    std::vector<double> v(4, 0.);
    for (int j = 1; j < 256; ++j) v.push_back(j / 256.);
    v.insert(v.end(), 4, 1.);
    const int count = int(v.size()) - 4;
    for (bool rational : {false, true}) {
        Body box = makeBox(Frame3(), 1, 1, 1);
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < count; ++j) {
                const double y = (v[j+1] + v[j+2] + v[j+3]) / 3.;
                poles.emplace_back(i * .5, y, i == 1 && j > 0 && j + 1 < count ? 1.3 : 1.);
                if (rational) weights.push_back(2.);
            }
        for (FaceId id : box.faces()) {
            auto &surface = box.face(id).surface;
            if (surface->type() == SurfaceType::Plane && static_cast<const Plane &>(*surface).frame().zDir().z() == 1.)
                surface = std::make_shared<BSplineSurface>(2, 3, u, v, 3, count, poles, weights);
        }
        const auto before = writeBodyBinary(box);
        const double expected = 1. + .1 * (1. - 1. / 512.);
        for (auto id : box.shells()) FK_CHECK_NEAR(detail::shellSignedVolume(box, id), expected, 1e-10);
        FK_CHECK_NEAR(massProperties(box).volume, expected, 1e-11);
        FK_CHECK(before == writeBodyBinary(box));
        for (auto f : box.faces()) if (box.face(f).surface->type() == SurfaceType::BSpline) {
            for (auto loop : box.face(f).loops) for (auto fin : box.loopFins(loop)) box.fin(fin).pcurve.reset();
        }
        for (auto id : box.shells()) FK_CHECK_NEAR(detail::shellSignedVolume(box, id), expected, 1e-10);
    }
}

FK_TEST(MassTerminalInverseSpan) {
    // Una campata in U, molte in V. Le guide orizzontali sono
    // approssimate e richiedono l'inversione effettiva del bordo 3D.
    constexpr int p = 9;
    std::vector<double> u(p + 1, 0.), v(4, 0.);
    u.insert(u.end(), p + 1, 1.);
    for (int i = 1; i < 256; ++i) v.push_back(i / 256.);
    v.insert(v.end(), 4, 1.);
    const int count = int(v.size()) - 4;
    std::vector<Vec3> poles;
    for (int i = 0; i <= p; ++i) for (int j = 0; j < count; ++j) {
        const double y = (v[j+1] + v[j+2] + v[j+3]) / 3.;
        poles.emplace_back(double(i) / p, y, i && i < p && j && j + 1 < count ? 1.25 : 1.);
    }
    Body box = makeBox(Frame3(), 1, 1, 1);
    int guides = 0;
    for (auto id : box.faces()) {
        auto &face = box.face(id);
        if (face.surface->type() != SurfaceType::Plane || static_cast<const Plane &>(*face.surface).frame().zDir().z() != 1.) continue;
        face.surface = std::make_shared<BSplineSurface>(p, 3, u, v, p + 1, count, poles, std::vector<double>(poles.size(), 2.));
        for (auto l : face.loops) for (auto f : box.loopFins(l)) {
            auto &fin = box.fin(f);
            const auto &edge = box.edge(fin.edge);
            const auto a = edge.curve->point(edge.range.lo), b = edge.curve->point(edge.range.hi);
            if (a.y() != b.y()) continue;
            const double y = a.y() ? 1. - 2e-8 : 2e-8;
            fin.pcurve = std::make_shared<BSplineCurve<2>>(1,
                std::vector<double>{edge.range.lo, edge.range.lo, edge.range.hi, edge.range.hi},
                std::vector<Vec2>{{a.x(), y}, {b.x(), y}});
            fin.pcurveTolerance = 3e-8;
            ++guides;
        }
    }
    FK_CHECK(guides == 2);
    const auto before = writeBodyBinary(box);
    const double volume = 1. + .25 * (p - 1) / (p + 1) * (1. - 1. / 512.);
    for (auto id : box.shells()) FK_CHECK_NEAR(detail::shellSignedVolume(box, id), volume, 1e-10);
    FK_CHECK(writeBodyBinary(box) == before);
}

FK_TEST(MassProjectedInteriorSpans) {
    // I quattro spigoli restano rettilinei. Sul coperchio il solo
    // polo (4,1) crea un rilievo interamente fra due nodi di Gauss.
    // Le ascisse di Greville riproducono x=u, y=v. L'integrale di
    // ciascuna base è l'ampiezza del supporto divisa per grado+1.
    const std::vector<double> v{0., 0., 0., 1., 1., 1.};
    for (double center : {.25, .338})
        for (int mode : {0, 1, 2, 3})
            for (bool placed : {false, true}) {
                const Frame3 frame = placed ? Frame3({33., -25., 11.}, {.1, .7, .5}, {.6, .2, .3}) : Frame3();
                Body box = makeBox(frame, 1., 1., 1.);
                // Proiezione senza guida o con guida approssimata, poi
                // parametrizzazione quadratica esatta polinomiale o razionale.
                const bool rational = mode % 2;
                const double h = rational ? .03 : -.03;
                const std::vector<double> u{0., 0., 0., 0., center - .01, center - .005, center, center + .005, center + .01,
                                            1., 1., 1., 1.};
                std::vector<Vec3> poles;
                for (int i = 0; i < 9; ++i)
                    for (int j = 0; j < 3; ++j) {
                        const double x = (u[i + 1] + u[i + 2] + u[i + 3]) / 3.;
                        poles.push_back(frame.toGlobal({x, .5 * j, (i == 4 && j == 1) ? 1. + h : 1.}));
                    }
                for (auto id : box.faces()) {
                    auto &face = box.face(id);
                    if (dot(static_cast<const Plane &>(*face.surface).frame().zDir(), frame.zDir()) < .99) continue;
                    std::vector<double> weights;
                    if (rational) weights.assign(poles.size(), 2.);
                    face.surface = std::make_shared<BSplineSurface>(3, 2, u, v, 9, 3, poles, weights);
                    for (auto loop : face.loops)
                        for (auto fin : box.loopFins(loop)) {
                            if (mode == 0) {
                                box.fin(fin).pcurve.reset();
                                continue;
                            }
                            if (mode == 1) {
                                box.fin(fin).pcurveTolerance = 2e-8;
                                continue;
                            }
                            // La medesima retta con parametro quadratico non uniforme.
                            auto &e = box.edge(box.fin(fin).edge);
                            const auto f2 = box.otherFin(fin);
                            const auto &line = box.fin(f2).pcurve;
                            const double a = e.range.lo, b = e.range.hi;
                            const std::vector<double> knots{a, a, a, b, b, b};
                            std::vector<Vec3> xyz;
                            std::vector<Vec2> uv, other;
                            std::vector<double> w;
                            if (rational) w = {1., .8, 1.};
                            for (double t : {a, a + .35 * (b - a), b}) {
                                const auto p = e.curve->point(t), q = frame.toLocal(p);
                                xyz.push_back(p);
                                uv.emplace_back(q.x(), q.y());
                                other.push_back(line->point(t));
                            }
                            e.curve = std::make_shared<BSplineCurve<3>>(2, knots, xyz, w);
                            box.fin(fin).pcurve = std::make_shared<BSplineCurve<2>>(2, knots, uv, w);
                            box.fin(f2).pcurve = std::make_shared<BSplineCurve<2>>(2, knots, other, w);
                        }
                }
                if (placed) box = readBodyBinary(writeBodyBinary(box));
                const double extra = h * (u[8] - u[4]) / 12.;
                const Vec3 centroid = frame.toLocal(massProperties(box).centroid);
                FK_CHECK(checkBody(box).empty());
                FK_CHECK_NEAR(massProperties(box, 1e-8).volume, 1. + extra, 1e-11);
                FK_CHECK_NEAR(massProperties(box).volume, 1. + extra, 1e-11);
                FK_CHECK_NEAR(detail::preliminaryVolume(box), 1. + extra, 1e-11);
                FK_CHECK_NEAR(centroid.x(), (.5 + center * extra) / (1. + extra), 1e-11);
                FK_CHECK_NEAR(centroid.y(), .5, 1e-11);
            }
}

FK_TEST(MassProjectedCylinderFoot) {
    // I due dischi e le curve di bordo hanno raggio B. Il supporto
    // razionale dei fianchi ha raggio R, entro la risoluzione lineare.
    // La proiezione radiale lascia invariato l'angolo. La sola
    // pseudoinversa di [Su Sv] darebbe invece un fattore spurio B/R.
    constexpr double R = 2., H = 3.;
    for (double gap : {-5e-8, 5e-8}) {
        const double B = R + gap;
        ProfileRegion region;
        const Vec2 axis[] = {{1., 0.}, {0., 1.}, {-1., 0.}, {0., -1.}, {1., 0.}};
        const std::vector<double> u{0., 0., 0., 1., 1., 1.}, v{0., 0., H, H};
        const double w = std::sqrt(.5);
        for (int i = 0; i < 4; ++i) {
            const Vec2 p = B * axis[i], q = B * axis[i + 1];
            auto arc = std::make_shared<BSplineCurve<2>>(2, u, std::vector<Vec2>{p, p + q, q}, std::vector<double>{1., w, 1.});
            region.outer.segments.push_back({arc, {0., 1.}});
        }
        for (bool offset : {false, true})
            for (bool placed : {false, true}) {
                const Frame3 frame = placed ? Frame3({33., -25., 11.}, {.1, .7, .5}, {.6, .2, .3}) : Frame3();
                ExtrusionProvenance origins;
                Body body = makeExtrusion(frame, region, H, &origins);
                int arcs = 0;
                for (const auto &side : origins.faces) {
                    if (side.role != ExtrusionFaceRole::Side) continue;
                    auto &face = body.face(side.face);
                    const double distance = offset ? .25 : 0.;
                    const Vec2 p = (R + distance) * axis[side.segment], q = (R + distance) * axis[side.segment + 1];
                    std::vector<Vec3> poles;
                    for (auto xy : {p, p + q, q})
                        for (double z : {0., H}) poles.push_back(frame.toGlobal({xy.x(), xy.y(), z}));
                    auto support =
                        std::make_shared<BSplineSurface>(2, 1, u, v, 3, 2, poles, std::vector<double>{1., 1., w, w, 1., 1.});
                    face.surface = support;
                    if (offset)
                        face.surface = std::make_shared<CapOffsetSurface>(support, -distance, CapOffsetSurface::Kind::Freeform);
                    for (auto loop : face.loops)
                        for (auto fin : body.loopFins(loop)) body.fin(fin).pcurve.reset();
                    ++arcs;
                }
                FK_CHECK(arcs == 4);
                if (placed) body = readBodyBinary(writeBodyBinary(body));
                FK_CHECK(checkBody(body).empty());
                // La formula della divergenza dà 2 pi R² H/3 dai fianchi
                // e pi B² H/3 dalla coppia delle basi, per qualunque origine.
                const double expected = kPi * H * (2. * R * R + B * B) / 3.;
                const auto m = massProperties(body, 1e-10);
                FK_CHECK_NEAR(m.area, 2. * kPi * (R * H + B * B), 1e-10);
                FK_CHECK_NEAR(m.volume, expected, 1e-10);
                FK_CHECK_NEAR(detail::preliminaryVolume(body), expected, 1e-10);
                FK_CHECK_NEAR(distance(m.centroid, frame.toGlobal({0., 0., .5 * H})), 0., 1e-10);
            }
    }
}

FK_TEST(MassDoubleKnotCrossing) {
    // Bordo destro esatto x=q(y)=a+(y-r)^2. In una sola campata
    // entra ed esce dalla striscia a<=x<=a+d, senza che alcun nodo
    // di Gauss-Kronrod o campione a quarti vi cada.
    const double a = .25, r = .345, d = .002, b = a + d, h = .8;
    const Vec2 p{a + r * r, 0.}, q{a + (1. - r) * (1. - r), 1.};
    const std::vector<double> knots{0, 0, 0, 1, 1, 1};
    const std::vector<Vec2> arc{p, {a - r * (1. - r), .5}, q};
    const auto side = std::make_shared<BSplineCurve<2>>(2, knots, arc);
    const auto segment = [](Vec2 a, Vec2 b) { return ProfileSegment{std::make_shared<Line<2>>(a, b - a), {0., distance(a, b)}}; };
    ProfileRegion profile;
    profile.outer.segments = {segment({0., 0.}, p), {side, {0., 1.}}, segment(q, {0., 1.}), segment({0., 1.}, {0., 0.})};
    // Nel solo tratto centrale, z=1+h s(1-s) y(1-y)(x-q(y)), s=(x-a)/d.
    // Sui quattro lati la quota rimane 1 e le curve di bordo non cambiano.
    const std::vector<double> u{0, 0, 0, 0, a, a, a, b, b, b, 1, 1, 1, 1}, v{0, 0, 0, 0, 0, 1, 1, 1, 1, 1};
    const double f = 1. / 20. - r * (1. - r) / 6.;
    // Da ogni verticale x=a+d*s si sottrae la fascia esterna |y-r|<sqrt(d*s).
    const double expected = a + 1. / 3. - r + r * r +
                            h * d * (d / 72. - f / 6. - 16. * r * (1. - r) * std::pow(d, 1.5) / 189. + 16. * std::pow(d, 2.5) / 1485.);
    for (bool projected : {false, true})
        for (bool placed : {false, true}) {
            const Frame3 frame = placed ? Frame3({33., -25., 11.}, {.1, .7, .5}, {.6, .2, .3}) : Frame3();
            auto body = makeExtrusion(frame, profile, 1.);
            std::vector<Vec3> poles;
            for (int i = 0; i < 10; ++i)
                for (int j = 0; j < 5; ++j) {
                    const double x = (u[i + 1] + u[i + 2] + u[i + 3]) / 3.;
                    const double c = (i == 4 ? 0. : d);
                    const double factor[5] = {0., (c - r * r) / 4., (c + r * (1. - r)) / 3., (c - (1. - r) * (1. - r)) / 4., 0.};
                    poles.push_back(frame.toGlobal({x, .25 * j, (i == 4 || i == 5) ? 1. + h * factor[j] / 3. : 1.}));
                }
            for (auto id : body.faces()) {
                auto &face = body.face(id);
                if (face.surface->type() != SurfaceType::Plane ||
                    dot(static_cast<const Plane &>(*face.surface).frame().zDir(), frame.zDir()) < .99)
                    continue;
                face.surface = std::make_shared<BSplineSurface>(3, 4, u, v, 10, 5, poles);
                if (projected)
                    for (auto loop : face.loops)
                        for (auto fin : body.loopFins(loop)) body.fin(fin).pcurve.reset();
            }
            if (placed) body = readBodyBinary(writeBodyBinary(body));
            FK_CHECK(checkBody(body).empty());
            FK_CHECK_NEAR(massProperties(body).volume, expected, 1e-11);
            FK_CHECK_NEAR(massProperties(body, 1e-8).volume, expected, 1e-11);
            FK_CHECK_NEAR(detail::preliminaryVolume(body), expected, 1e-11);
        }
}

FK_TEST(MassShortAxisTolerantEnds) {
    // Rettangolo piano con molte campate in V. Le tracce verticali
    // hanno uno scarto in U entro il budget. Il loro contributo in
    // -G du è nullo e deve restarlo anche trasponendo la rete.
    for (bool trimmed : {false, true})
        for (bool placed : {false, true}) {
            const Frame3 frame = placed ? Frame3({33., -25., 11.}, {.1, .7, .5}, {.6, .2, .3}) : Frame3();
            Body box = makeBox(frame, 1., 1., 1.);
            const std::vector<double> u{0., 0., 1., 1.};
            std::vector<double> v{0.};
            for (int j = 0; j <= 32; ++j) v.push_back(j / 32.);
            v.push_back(1.);
            std::vector<Vec3> poles;
            for (double x : {0., 1.})
                for (int j = 0; j <= 32; ++j) poles.push_back(frame.toGlobal({x, j / 32., 1.}));
            int shifted = 0;
            FaceId top;
            for (auto id : box.faces()) {
                auto &face = box.face(id);
                if (dot(static_cast<const Plane &>(*face.surface).frame().zDir(), frame.zDir()) < .99) continue;
                top = id;
                face.surface = std::make_shared<BSplineSurface>(1, 1, u, v, 2, 33, poles);
                for (auto loop : face.loops)
                    for (auto id : box.loopFins(loop)) {
                        auto &fin = box.fin(id);
                        const auto t = box.edge(fin.edge).range;
                        const auto a = fin.pcurve->point(t.lo), b = fin.pcurve->point(t.hi);
                        const bool vertical = std::fabs(a.x() - b.x()) < std::fabs(a.y() - b.y());
                        if (trimmed) {
                            // Sui due lati orizzontali si ritira un estremo entro
                            // il vertice tollerante. Il tratto UV completa il lato.
                            if (vertical) continue;
                            auto &edge = box.edge(fin.edge);
                            edge.range.lo += 2.e-5;
                            box.vertex(box.finStart(edge.forward)).tolerance = 2.1e-5;
                            ++shifted;
                            continue;
                        }
                        if (!vertical) continue;
                        const double x = a.x() < .5 ? 5e-9 : 1. - 5e-9;
                        fin.pcurve = std::make_shared<BSplineCurve<2>>(1, std::vector<double>{t.lo, t.lo, t.hi, t.hi},
                                                                       std::vector<Vec2>{{x, a.y()}, {x, b.y()}});
                        fin.pcurveTolerance = 6e-9;
                        ++shifted;
                    }
            }
            FK_CHECK(shifted == 2);
            if (placed) box = readBodyBinary(writeBodyBinary(box));
            const auto before = writeBodyBinary(box);
            FK_CHECK(checkBody(box).empty());
            FK_CHECK_NEAR(faceArea(box, top), 1., 1e-11);
            const Matrix tensor{{{1. / 6., 0., 0.}, {0., 1. / 6., 0.}, {0., 0., 1. / 6.}}};
            checkProperties(massProperties(box), {1., 6., frame.toGlobal({.5, .5, .5}), tensor}, 1e-11);
            FK_CHECK(writeBodyBinary(box) == before);
        }
}

FK_TEST(MassProjectedNarrowKnots) {
    // Il coperchio resta un quadrato piano anche quando i pesi cambiano
    // la parametrizzazione. I passaggi sui nodi possono lasciare tratti
    // non più divisibili lungo il bordo o nella primitiva interna.
    for (double step : {1e-12, 1e-13, 1e-14, 1e-15}) {
        for (bool rational : {false, true}) for (bool placed : {false, true}) {
            const Frame3 frame = placed ? Frame3({33., -25., 11.}, {.1, .7, .5}, {.6, .2, .3}) : Frame3();
            Body box = makeBox(frame, 1., 1., 1.);
            const std::vector<double> u{0., 0., 0., .47, .47 + step, .47 + 2. * step, 1., 1., 1.};
            const std::vector<double> v{0., 0., 0., 0., 1., 1., 1., 1.};
            std::vector<Vec3> poles;
            std::vector<double> weights;
            for (int i = 0; i < 6; ++i) for (int j = 0; j < 4; ++j) {
                poles.push_back(frame.toGlobal({.5 * (u[i+1] + u[i+2]), j / 3., 1.}));
                if (rational) weights.push_back(1. + .04 * ((13 * i + 7 * j) % 12));
            }
            for (auto id : box.faces()) {
                auto &face = box.face(id);
                if (dot(static_cast<const Plane &>(*face.surface).frame().zDir(), frame.zDir()) < .99) continue;
                face.surface = std::make_shared<BSplineSurface>(2, 3, u, v, 6, 4, poles, weights);
                for (auto loop : face.loops) for (auto fin : box.loopFins(loop)) box.fin(fin).pcurve.reset();
            }
            if (placed) box = readBodyBinary(writeBodyBinary(box));
            FK_CHECK(checkBody(box).empty());
            FK_CHECK_NEAR(detail::shellSignedVolume(box, box.shells().front()), 1., 1e-10);
            FK_CHECK_NEAR(detail::preliminaryVolume(box), 1., 1e-10);
            const auto m = massProperties(box, 1e-8);
            FK_CHECK_NEAR(m.volume, 1., 1e-10);
            FK_CHECK_NEAR(m.area, 6., 1e-10);
        }
    }
}

FK_TEST(MassConstrainedProjection) {
    // Bordo quadratico entro la risoluzione lineare, leggermente esterno
    // al coperchio. La proiezione sulla superficie finita è un segmento:
    // la coordinata vincolata non segue il rigonfiamento dell'arco 3D.
    for (bool placed : {false, true}) for (bool right : {false, true}) {
        const Frame3 frame = placed ? Frame3({33., -25., 11.}, {.1, .7, .5}, {.6, .2, .3}) : Frame3();
        Body box = makeBox(frame, 1., 1., 1.);
        const std::vector<double> knots{0., 0., 1., 1.};
        FaceId top;
        int curved = 0;
        for (auto id : box.faces()) {
            auto &face = box.face(id);
            if (dot(static_cast<const Plane &>(*face.surface).frame().zDir(), frame.zDir()) < .99) continue;
            top = id;
            std::vector<Vec3> poles;
            for (double x : {0., 1.}) for (double y : {0., 1.}) poles.push_back(frame.toGlobal({x, y, 1.}));
            face.surface = std::make_shared<BSplineSurface>(1, 1, knots, knots, 2, 2, poles);
            for (auto loop : face.loops) for (auto fin : box.loopFins(loop)) {
                auto &e = box.edge(box.fin(fin).edge);
                const double a = e.range.lo, b = e.range.hi;
                const auto p = e.curve->point(a), q = e.curve->point(b);
                const auto mid = .5 * (p + q);
                if (std::abs(frame.toLocal(mid).x() - double(right)) > .25) continue;
                const auto pole = mid + (right ? 1.5e-7 : -1.5e-7) * frame.xDir();
                e.curve = std::make_shared<BSplineCurve<3>>(2, std::vector<double>{a, a, a, b, b, b},
                                                            std::vector<Vec3>{p, pole, q});
                box.fin(fin).pcurve.reset();
                ++curved;
            }
        }
        FK_CHECK(curved == 1);
        if (placed) box = readBodyBinary(writeBodyBinary(box));
        FK_CHECK(checkBody(box).empty());
        FK_CHECK_NEAR(faceArea(box, top), 1., 1e-11);
        FK_CHECK_NEAR(massProperties(box).volume, 1., 1e-11);
    }
}

FK_TEST(MassProjectedRevolutionFoot) {
    // Una fascia di rivoluzione tra le latitudini -a e +a. I cerchi
    // delle basi sono spostati di gap lungo la normale al meridiano.
    // La proiezione conserva entrambi gli angoli, la derivata del
    // bordo 3D invece cambia al variare dello scarto.
    const double r = 2., a = .62, s = std::sin(a), c = std::cos(a);
    for (double major : {0., 4.}) for (double gap : {-5e-8, 5e-8})
        for (bool general : {false, true}) for (bool placed : {false, true}) {
            const Frame3 frame = placed ? Frame3({33., -25., 11.}, {.1, .7, .5}, {.6, .2, .3}) : Frame3();
            const double b = r + gap, x = major + b * c, h = b * s;
            ProfileRegion profile;
            const auto line = [&](Vec2 p, Vec2 q) {
                profile.outer.segments.push_back({std::make_shared<Line<2>>(p, q - p), {0., distance(p, q)}});
            };
            line({0., -h}, {x, -h});
            profile.outer.segments.push_back({std::make_shared<Circle<2>>(makeCircle({major, 0.}, b)), {-a, a}});
            line({x, h}, {0., h});
            line({0., h}, {0., -h});
            auto body = makeRevolution(frame, profile);
            int sides = 0;
            for (auto id : body.faces()) {
                auto &face = body.face(id);
                if (face.surface->type() == SurfaceType::Plane) continue;
                if (general) {
                    auto meridian = std::make_shared<Circle<3>>(frame.toGlobal({major, 0., 0.}), frame.xDir(), frame.zDir(), r);
                    face.surface = std::make_shared<RevolutionSurface>(std::make_shared<TrimmedCurve<3>>(meridian, -1., 1.), frame.origin(), frame.zDir());
                } else if (major == 0.) face.surface = std::make_shared<SphericalSurface>(frame, r);
                else face.surface = std::make_shared<ToroidalSurface>(frame, major, r);
                for (auto loop : face.loops) for (auto fin : body.loopFins(loop)) body.fin(fin).pcurve.reset();
                ++sides;
            }
            FK_CHECK(sides == 1);
            if (placed) body = readBodyBinary(writeBodyBinary(body));
            FK_CHECK(checkBody(body).empty());
            // Su una fascia il flusso è l'integrale di
            // 2πr (major + r cos v)(r + major cos v)/3. Aggiungere i due dischi.
            const double volume = (2. * kPi / 3.) * (x * x * h + r * (major * r * (3. * a + s * c)
                + 2. * s * (r * r + major * major)));
            const double area = 2. * kPi * (x * x + 2. * r * (major * a + r * s));
            const auto m = massProperties(body, 1.e-10);
            FK_CHECK_NEAR(m.volume, volume, 1.e-9);
            FK_CHECK_NEAR(m.area, area, 1.e-9);
            FK_CHECK_NEAR(detail::preliminaryVolume(body), volume, 1.e-9);
            FK_CHECK_NEAR(distance(m.centroid, frame.origin()), 0., 1.e-9);
        }
}

FK_TEST(MassProjectedExtrusionFoot) {
    constexpr double r = 2., h = 3.;
    for (double gap : {-5.e-8, 5.e-8}) for (bool placed : {false, true}) {
        const Frame3 frame = placed ? Frame3({33., -25., 11.}, {.1, .7, .5}, {.6, .2, .3}) : Frame3();
        const double b = r + gap;
        auto body = makeCylinder(frame, b, h);
        for (auto id : body.faces()) {
            auto &face = body.face(id);
            if (face.surface->type() != SurfaceType::Cylinder) continue;
            auto base = std::make_shared<Circle<3>>(frame.origin(), frame.xDir(), frame.yDir(), r);
            face.surface = std::make_shared<ExtrusionSurface>(base, frame.zDir());
            for (auto loop : face.loops) for (auto fin : body.loopFins(loop)) body.fin(fin).pcurve.reset();
        }
        if (placed) body = readBodyBinary(writeBodyBinary(body));
        FK_CHECK(checkBody(body).empty());
        const auto m = massProperties(body, 1.e-10);
        FK_CHECK_NEAR(m.volume, kPi * h * (2. * r * r + b * b) / 3., 1.e-10);
        FK_CHECK_NEAR(m.area, 2. * kPi * (r * h + b * b), 1.e-10);
        FK_CHECK_NEAR(distance(m.centroid, frame.toGlobal({0., 0., h / 2.})), 0., 1.e-10);
    }
}

FK_TEST(MassShortSupportContacts) {
    // Bordo rettilineo x=0, supporto x_min=A-C(t-h)^2 in ogni campata.
    // La perdita di area è l’integrale della parte positiva di x_min.
    for (bool placed : {false, true})
        for (int count : {1, 8}) {
            const Frame3 frame = placed ? Frame3({33., -25., 11.}, {.1, .7, .5}, {.6, .2, .3}) : Frame3();
            Body box = makeBox(frame, 1., 1., 1.);
            const double a = 8e-8, c = .08;
            std::vector<double> knots{0.};
            std::vector<Vec3> poles;
            for (int j = 0; j < count; ++j) {
                const double h = j % 2 ? .73 : .27;
                const double x[] = {a - c * h * h, a + c * h * (1. - h), a - c * (1. - h) * (1. - h)};
                for (int k = j ? 1 : 0; k <= 2; ++k) poles.push_back({x[k], (j + .5 * k) / count, 1.});
                knots.insert(knots.end(), 2, double(j) / count);
            }
            knots.insert(knots.end(), 3, 1.);
            const int nv = int(poles.size());
            for (int i = 0; i < nv; ++i) poles.push_back({1., poles[i].y(), 1.});
            for (auto &p : poles) p = frame.toGlobal(p);
            FaceId top;
            for (auto id : box.faces()) {
                auto &face = box.face(id);
                if (dot(static_cast<const Plane &>(*face.surface).frame().zDir(), frame.zDir()) < .99)
                    continue;
                top = id;
                face.surface =
                    std::make_shared<BSplineSurface>(1, 2, std::vector<double>{0., 0., 1., 1.}, knots, 2, nv, poles);
                for (auto loop : face.loops)
                    for (auto fin : box.loopFins(loop)) box.fin(fin).pcurve.reset();
            }
            if (placed)
                box = readBodyBinary(writeBodyBinary(box));
            FK_CHECK(checkBody(box).empty());
            const double loss = 4. * a * std::sqrt(a / c) / 3.;
            FK_CHECK_NEAR(faceArea(box, top), 1. - loss, 1e-12);
            FK_CHECK_NEAR(massProperties(box).volume, 1. - loss / 6., 1e-12);
        }
}

FK_TEST(MassProjectionReturnsFromConstraint) {
    // Bordo 3D t -> (x(t), L t, 1), con x=h t(1-t)(t-a)(t-b).
    // Solo fra a e b il piede sul coperchio resta vincolato a x=0.
    // L'intervallo è interno a una sola campata e ai due campioni
    // che lo racchiudono il piede è libero.
    constexpr double a = .36, b = .39, h = 2.e-6, length = 50.;
    const auto primitive = [](double t) {
        return h * t * t * (a * b / 2 + t * (-(a + b + a * b) / 3 + t * ((1 + a + b) / 4 - t / 5)));
    };
    const double strip = length * (primitive(1.) + primitive(a) - primitive(b));
    for (bool placed : {false, true})
        for (bool right : {false, true}) {
            const Frame3 frame = placed ? Frame3({33., -25., 11.}, {.1, .7, .5}, {.6, .2, .3}) : Frame3();
            Body box = makeBox(frame, 1., length, 1.);
            FaceId top;
            int nedge = 0;
            for (auto id : box.faces()) {
                auto &face = box.face(id);
                if (dot(static_cast<const Plane &>(*face.surface).frame().zDir(), frame.zDir()) < .99)
                    continue;
                top = id;
                const std::vector<double> knots{0., 0., 1., 1.};
                std::vector<Vec3> poles;
                for (double x : {0., 1.})
                    for (double y : {0., length}) poles.push_back(frame.toGlobal({x, y, 1.}));
                face.surface = std::make_shared<BSplineSurface>(
                    1, 1, knots, std::vector<double>{0., 0., length, length}, 2, 2, poles);
                for (auto loop : face.loops)
                    for (auto fin : box.loopFins(loop)) {
                        auto &e = box.edge(box.fin(fin).edge);
                        const double lo = e.range.lo, hi = e.range.hi;
                        const auto p = e.curve->point(lo), q = e.curve->point(hi);
                        if (std::abs(frame.toLocal(.5 * (p + q)).x() - double(right)) > .25)
                            continue;
                        const Vec3 dx = (right ? -h : h) * frame.xDir();
                        std::vector<Vec3> cp{p, p + .25 * (q - p) + (a * b / 4) * dx,
                                             .5 * (p + q) + ((2 * a * b - a - b) / 6) * dx,
                                             q + .25 * (p - q) + ((1 - a) * (1 - b) / 4) * dx, q};
                        e.curve = std::make_shared<BSplineCurve<3>>(
                            4, std::vector<double>{lo, lo, lo, lo, lo, hi, hi, hi, hi, hi}, cp);
                        box.fin(fin).pcurve.reset();
                        ++nedge;
                    }
            }
            FK_CHECK(nedge == 1);
            if (placed)
                box = readBodyBinary(writeBodyBinary(box));
            FK_CHECK(checkBody(box).empty());
            FK_CHECK_NEAR(faceArea(box, top), length - strip, 1.e-11);
            FK_CHECK_NEAR(massProperties(box).volume, length - strip / 6, 1.e-11);
        }
}

// S(u,v) = ((1-v)u,v,0). Le due tracce arrivano al polo v=1
// con valori distinti di u. Il lato destro segue u=1-v/2.
FK_TEST(MassCollapsedSideCurvedTrim) {
    const std::vector<double> knots{0,0,1,1};
    const auto patch = std::make_shared<BSplineSurface>(1, 1, knots, knots, 2, 2,
        std::vector<Vec3>{{0,0,0},{0,1,0},{1,0,0},{0,1,0}});
    const std::vector<Vec3> points{{0,0,0},{1,0,0},{0,1,0}};
    const auto arc = std::make_shared<BSplineCurve<3>>(2, std::vector<double>{0,0,0,1,1,1},
        std::vector<Vec3>{{1,0,0},{.25,.5,0},{0,1,0}});
    const std::vector<Body::BuildEdge> edges{
        {0,1,std::make_shared<Line<3>>(points[0],Vec3(1,0,0)),{0,1}},
        {1,2,arc,{0,1}},
        {2,0,std::make_shared<Line<3>>(points[2],Vec3(0,-1,0)),{0,1}}};
    const auto uv = [&](Vec2 a, Vec2 b) {
        return std::make_shared<BSplineCurve<2>>(1, knots, std::vector<Vec2>{a,b});
    };
    const auto trim = uv({1,0},{.5+1e-7,1});
    const std::vector<Body::BuildFin> fins{{0,true,uv({0,0},{1,0})}, {1,true,trim,3e-8},
                                           {2,true,uv({0,1},{0,0})}};
    const Body body = Body::buildSheet(points,edges,{{patch,true,{fins}}});
    FK_CHECK_NEAR(faceArea(body, body.faces().front(), 1e-9), 5./12., 1e-10);
    FK_CHECK(body.fin(FinId(1)).pcurve == trim);
    FK_CHECK(body.fin(FinId(1)).pcurveTolerance == 3e-8);
}

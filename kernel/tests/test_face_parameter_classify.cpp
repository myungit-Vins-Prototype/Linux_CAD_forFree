#include "fk_test.h"
#include "fk_bspline_surface.h"
#include "fk_classify_uv.h"
#include "fk_body_check.h"
#include "fk_primitives.h"
#include "fk_revolve.h"
#include "fk_body_io.h"
#include "fk_mass.h"
#include "fk_boolean.h"
#include "fk_pcurve.h"
#include "fk_sheet.h"
#include <limits>
using namespace ForgeCad::Kernel;
namespace {
Body boundedPatch(double span, bool hole) {
    auto surface = std::make_shared<BSplineSurface>(1, 1,
        std::vector<double>{0,0,span,span}, std::vector<double>{0,0,span,span}, 2, 2,
        std::vector<Vec3>{{0,0,0},{0,4,0},{10,0,2},{10,4,2}});
    Body::BuildFace face; face.surface = surface;
    std::vector<Vec3> vertices;
    std::vector<Body::BuildEdge> edges;
    const auto loop = [&](const std::vector<Vec2> &uv) {
        std::vector<Body::BuildFin> fins;
        const int base = int(vertices.size());
        for (const auto &p : uv) vertices.push_back(surface->point(p.x(),p.y()));
        for (int i=0;i<int(uv.size());++i) {
            const int j=(i+1)%int(uv.size());
            const Vec3 delta=vertices[base+j]-vertices[base+i];
            const double length=norm(delta);
            Body::BuildEdge edge;edge.start=base+i;edge.end=base+j;
            edge.curve=std::make_shared<Line<3>>(vertices[base+i],delta);edge.range={0,length};
            Body::BuildFin fin;fin.edge=int(edges.size());
            // Le Line normalizzano la direzione: la SP-curve richiede la
            // velocita' UV per lo stesso parametro metrico dell'edge 3D.
            fin.pcurve=std::make_shared<BSplineCurve<2>>(1,std::vector<double>{0,0,length,length},std::vector<Vec2>{uv[i],uv[j]});
            edges.push_back(edge);fins.push_back(fin);
        }
        face.loops.push_back(std::move(fins));
    };
    loop({{0,0},{span,0},{span,span},{0,span}});
    if(hole)loop({{.4*span,.4*span},{.4*span,.6*span},{.6*span,.6*span},{.6*span,.4*span}});
    return Body::buildSheet(vertices,edges,{face});
}
}
FK_TEST(ParameterClassificationUsesPhysicalBoundaryBudget) {
    const double tolerance=1e-7;
    for(double span:{.001,1.,1000.}) {
        const Body body=boundedPatch(span,true);const auto face=body.faces().front();
        FK_CHECK(checkBody(body).empty());
        FaceParameterClassifier classifier(body,face,tolerance);
        const double du=.25*tolerance*span/std::sqrt(104.),dv=.25*tolerance*span/4.;
        for(const Vec2 &uv:std::vector<Vec2>{{-du,.25*span},{span+du,.75*span},{.25*span,-dv},{.75*span,span+dv},{-du,-dv},{span+du,span+dv}}) {
            FK_CHECK(classifier.classify(uv)==PointLocation::Boundary);
            const Vec3 point=body.face(face).surface->point(uv.x(),uv.y());
            FK_CHECK(classifyPointOnFace(body,face,point,tolerance)==PointLocation::Boundary);
        }
        for(const Vec2 &uv:std::vector<Vec2>{{-16*du,.5*span},{span+16*du,.5*span},{.5*span,-16*dv},{.5*span,span+16*dv}})
            FK_CHECK(classifier.classify(uv)==PointLocation::Outside);
        FK_CHECK(classifier.classify({.25*span,.25*span})==PointLocation::Inside);
        FK_CHECK(classifier.classify({.5*span,.5*span})==PointLocation::Outside);
        FK_CHECK(classifier.classify({.4*span,.5*span})==PointLocation::Boundary);
        FK_CHECK(classifier.classify({std::numeric_limits<double>::infinity(),0})==PointLocation::Outside);
        FK_CHECK(classifier.classify({0,std::numeric_limits<double>::quiet_NaN()})==PointLocation::Outside);
    }
}
FK_TEST(ParameterClassificationPreservesPeriodicWraps) {
    const Body body=makeCylinder(Frame3(),3,4);
    for(const auto id:body.faces())if(body.face(id).surface->type()==SurfaceType::Cylinder) {
        FaceParameterClassifier classifier(body,id,1e-7);
        for(int turn:{-3,0,4}) {
            FK_CHECK(classifier.classify({.4+turn*kTwoPi,2})==PointLocation::Inside);
            FK_CHECK(classifier.classify({.4+turn*kTwoPi,4+2e-8})==PointLocation::Boundary);
            FK_CHECK(classifier.classify({.4+turn*kTwoPi,4+4e-7})==PointLocation::Outside);
        }
    }
}

FK_TEST(PlanarTrimTangentVertexDoesNotExtendSection) {
    constexpr double radius = 24;
    constexpr double tolerance = 1e-6;
    const auto plane = std::make_shared<Plane>(Frame3());
    const auto arc = std::make_shared<Circle<3>>(Vec3(0, radius, 0), Vec3(-1, 0, 0), Vec3(0, -1, 0), radius);
    const Interval arcRange{std::acos(10. / radius), kPi / 2};
    const Vec3 left{-10, 0, 0}, tangent{}, upper = arc->point(arcRange.lo);
    const std::vector<Body::BuildEdge> edges{
        {0, 1, std::make_shared<Line<3>>(left, tangent - left), {0, 10}},
        {2, 1, arc, arcRange},
        {0, 2, std::make_shared<Line<3>>(left, Vec3(0, 1, 0)), {0, upper.y()}}
    };
    Body::BuildFace planar;
    planar.surface = plane;
    planar.loops.push_back({});
    for (int i = 0; i < int(edges.size()); ++i) {
        const auto &edge = edges[i];
        planar.loops.front().push_back({i, i == 0, exactPCurve(*plane, edge.curve, edge.range, tolerance)});
    }
    const Body body = Body::buildSheet({left, tangent, upper}, edges, {planar});
    FK_CHECK(checkBody(body).empty());
    const auto face = body.faces().front();
    const FaceClassifier points(body, face, tolerance);
    const FaceParameterClassifier parameters(body, face, tolerance);
    FK_CHECK(classifyPointOnFace(body, face, {0, 1, 0}, tolerance) == PointLocation::Outside);
    FK_CHECK(points.classify({0, 1, 0}) == PointLocation::Outside);
    FK_CHECK(parameters.classify({0, 1}) == PointLocation::Outside);
    FK_CHECK(parameters.classify({0, 0}) == PointLocation::Boundary);
    FK_CHECK(parameters.classify({-5, .25}) == PointLocation::Inside);

    const auto cutter = [](double x) { return makePlaneSheet(Frame3({x, 0, 0}, {1, 0, 0}, {0, 1, 0}), 30); };
    BooleanOptions options;
    options.tolerance = tolerance;
    FK_CHECK(bodySectionCurvesWithOrigins(cutter(0), body, options).empty());
    const auto cut = bodySectionCurvesWithOrigins(cutter(-5), body, options);
    FK_CHECK(cut.size() == 1);
    if (cut.size() == 1) {
        FK_CHECK(cut.front().secondFace == face);
        FK_CHECK_NEAR(cut.front().range.length(), radius - std::sqrt(radius * radius - 25), tolerance);
    }
}

FK_TEST(PeriodicVertexIntervalOnTrimmedCone) {
    // Le due immagini dello stesso vertice differiscono di 1,4e-8 mm.
    // La prima perturbazione negativa della semiretta cade ancora nel varco.
    for (bool moved : {false, true}) {
        Body body = makeCone(moved ? Frame3({120,-350,80},{2,3,5},{3,-2,0}) : Frame3(), 55, 57, 20);
        for (auto id : body.faces()) {
            if (body.face(id).surface->type() != SurfaceType::Cone) continue;
            for (auto loop : body.face(id).loops) for (auto f : body.finCycle(loop)) {
                auto &fin = body.fin(f);
                const auto range = body.edge(fin.edge).range;
                auto a = fin.pcurve->point(range.lo), b = fin.pcurve->point(range.hi);
                if (a.y() < 10.) continue;
                a[0] += 6e-11;
                b[0] -= 1.9e-10;
                fin.pcurve = std::make_shared<BSplineCurve<2>>(1,
                    std::vector<double>{range.lo,range.lo,range.hi,range.hi}, std::vector<Vec2>{a,b});
                fin.pcurveTolerance = 1.1e-8;
            }
        }
        if (moved) body = readBodyBinary(writeBodyBinary(body));
        FK_CHECK(checkBody(body).empty());
        int tested = 0;
        for (auto id : body.faces()) {
            const auto &s = *body.face(id).surface;
            if (s.type() != SurfaceType::Cone) continue;
            ++tested;
            FaceParameterClassifier classifier(body,id,1e-7);
            for (double u : {-kTwoPi, -1e-9, 0., 1e-9, kTwoPi}) {
                for (double v : {-2., 10., std::hypot(20.,2.), 27.}) {
                    const auto expected = v == 10. ? PointLocation::Inside :
                        v < 0. || v > 21. ? PointLocation::Outside : PointLocation::Boundary;
                    FK_CHECK(classifier.classify({u,v}) == expected);
                    FK_CHECK(classifyPointOnFace(body,id,s.point(u,v),1e-7) == expected);
                }
            }
        }
        FK_CHECK(tested == 1);
        FK_CHECK_NEAR(massProperties(body).volume, kPi * 20. * (55*55 + 55*57 + 57*57) / 3., 1e-5);
    }
}

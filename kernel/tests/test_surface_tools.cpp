#include "fk_match_surface.h"
#include "fk_section_strip.h"
#include "surface_tools_fixture.h"
#include "fk_test.h"
#include "fk_surface_refit.h"
#include "fk_surface_algo.h"
#include "fk_body_check.h"
#include "fk_classify.h"
#include "fk_mass.h"
#include "fk_sheet.h"
#include "fk_sew.h"
#include "fk_primitives.h"
#include "fk_tessellate.h"
#include "fk_extrude.h"
using namespace ForgeCad::Kernel;
namespace {
void valid(const Body &b) {
    for (const auto &issue : checkBody(b, {true, true}))
        fktest::reportFailure(__FILE__, __LINE__, issue.message);
    FK_CHECK(tessellate(b, {}).failedFaces == 0);
}
double area(const Body &b) {
    double value = 0;
    for (const auto f : b.faces())
        value += faceArea(b, f);
    return value;
}
} // namespace
FK_TEST(SurfaceNetworkCrossingFamilies) {
    std::vector<PathSegment> rows, columns;
    const auto at = [](double x, double y) { return Vec3(x, y, .1 * x * y); };
    for (double y : {0., 5., 10.})
        rows.push_back(surface_fixture::line(at(-2, y), at(12, y)));
    for (double x : {0., 5., 10.})
        columns.push_back(surface_fixture::line(at(x, -2), at(x, 12)));
    FaceAliases names;
    const auto body = curveNetworkSheet(rows, columns, 1e-6, &names);
    valid(body);
    FK_CHECK(body.faces().size() == 4);
    FK_CHECK(body.shells().size() == 1);
    FK_CHECK(names.size() == 4);
    for (const auto &family : {rows, columns})
        for (const auto &piece : family)
            for (int k = 0; k <= 10; ++k) {
                const auto p = piece.curve->point(piece.range.lo + piece.range.length() * (2. + k) / 14);
                double best = 1e300;
                for (const auto f : body.faces())
                    best = std::min(best, projectPoint(*body.face(f).surface, p).distance);
                FK_CHECK(best < 1e-6);
            }
    rows[1] = surface_fixture::line(at(12, 5), at(-2, 5));
    columns[2] = surface_fixture::line(at(10, 12), at(10, -2));
    valid(curveNetworkSheet(rows, columns));
    std::swap(columns[0], columns[1]);
    FK_CHECK_THROWS(curveNetworkSheet(rows, columns));
    std::swap(columns[0], columns[1]);
    columns[1] = columns[0];
    FK_CHECK_THROWS(curveNetworkSheet(rows, columns));
    columns[1] = surface_fixture::line(Vec3(5, -2, 4), Vec3(5, 12, 4));
    FK_CHECK_THROWS(curveNetworkSheet(rows, columns));
    FK_CHECK_THROWS(curveNetworkSheet({rows.front()}, columns));
    FK_CHECK_THROWS(curveNetworkSheet(rows, columns, 0));
}
FK_TEST(SurfaceExtendUntilPlaneAndCurvedFace) {
    const auto source = surface_fixture::patch();
    valid(source);
    const auto edge = surface_fixture::edgeNear(source, Vec3(10, 5, 0));
    const auto wall = [](double x, double slant = 0) {
        return makePlaneSheet(Frame3(Vec3(x, 5, 0), Vec3(1, slant, 0), Vec3(0, 0, 1)), 100);
    };
    BodyHistory history;
    const auto result = extendSheetTo(source, edge, wall(14), 10, false, 1e-6, &history);
    valid(result);
    FK_CHECK_NEAR(area(result), 140, 1e-5);
    const auto slanted = extendSheetTo(source, edge, wall(15, .2), 10);
    valid(slanted);
    FK_CHECK_NEAR(area(slanted), 150, 1e-5);
    FK_CHECK_THROWS(extendSheetTo(source, edge, wall(14), 2));
    FK_CHECK_THROWS(extendSheetTo(source, edge, wall(5), 10));
    const auto shortWall = makePlaneSheet(Frame3(Vec3(14, 5, 0), Vec3(1, 0, 0), Vec3(0, 0, 1)), 2);
    FK_CHECK_THROWS(extendSheetTo(source, edge, shortWall, 10));
    const auto cylinder = makeCylinder(Frame3(Vec3(30, 5, -3), Vec3(0, 0, 1), Vec3(1, 0, 0)), 16, 6);
    std::vector<FaceId> faces;
    for (const auto f : cylinder.faces())
        if (cylinder.face(f).surface->type() == SurfaceType::Cylinder)
            faces.push_back(f);
    const auto curved = extendSheetTo(source, edge, facesAsSheet(cylinder, faces), 10);
    valid(curved);
    FK_CHECK(area(curved) > 140 && area(curved) < 145);
    // Due pareti dividono il prolungamento in tre parti: deve restare
    // quella che contiene la base, indipendentemente dall'ordine dei target.
    const Body nearWall = wall(14), farWall = wall(18);
    for (bool reverse : {false, true}) {
        const auto target = sewSheets(reverse ? std::vector<const Body *>{&farWall, &nearWall}
                                             : std::vector<const Body *>{&nearWall, &farWall}, 1e-6, false);
        BodyHistory declared;
        const auto multiple = extendSheetTo(source, edge, target.body, 10, false, 1e-6, &declared);
        valid(multiple);
        FK_CHECK_NEAR(area(multiple), 140, 1e-5);
        FK_CHECK(declared.operandCount() == 1);
        for (const auto f : multiple.faces()) {
            for (const auto &origin : declared.origins(EntityKind::Face, f.index))
                FK_CHECK(origin.operand == 0 && source.contains(FaceId(origin.index)));
        }
    }
    FK_CHECK_NEAR(area(source), 100, 1e-8);
}
FK_TEST(SurfaceExtendUntilFacetedTarget) {
    const auto source = surface_fixture::patch();
    const std::vector<Vec2> points{{14, -1}, {16, 5}, {14, 11}};
    std::vector<ProfileSegment> segments;
    for (std::size_t i = 1; i < points.size(); ++i)
        segments.push_back({std::make_shared<Line<2>>(points[i - 1], points[i] - points[i - 1]),
                            {0, distance(points[i - 1], points[i])}});
    const auto profile = buildProfile(segments, 1e-9);
    const auto target = makeSheetExtrusion(Frame3(Vec3(0, 0, -2), Vec3(0, 0, 1), Vec3(1, 0, 0)), profile.chains, 4);
    const auto edge = surface_fixture::edgeNear(source, Vec3(10, 5, 0));
    for (const auto f : target.faces())
        FK_CHECK_THROWS(extendSheetTo(source, edge, facesAsSheet(target, {f}), 100));
    for (double maximum : {10., 100.}) {
        const auto result = extendSheetTo(source, edge, target, maximum);
        valid(result);
        FK_CHECK_NEAR(area(result), 455. / 3., 1e-5);
        for (double y : {0., 2.5, 5., 7.5, 10.}) {
            const double x = 16 - std::fabs(y - 5) / 3;
            FK_CHECK(classifyPointOnFace(result, result.faces().front(), Vec3(x - .01, y, 0), 1e-6) != PointLocation::Outside);
            FK_CHECK(classifyPointOnFace(result, result.faces().front(), Vec3(x + .01, y, 0), 1e-6) == PointLocation::Outside);
        }
    }
}
FK_TEST(SurfaceExtendUntilSplineExtrusion) {
    // Due estrusioni di spline con direzioni ortogonali. Il bordo lontano
    // generato da extendSheet e' una TransformedCurve della spline iniziale.
    const auto sheet = [](const Frame3 &frame, const std::vector<Vec2> &poles, double length) {
        const auto curve = std::make_shared<BSplineCurve<2>>(2, std::vector<double>{0, 0, 0, 1, 1, 1}, poles);
        const auto profile = buildProfile({{curve, curve->domain()}}, 1e-9);
        return makeSheetExtrusion(frame, profile.chains, length);
    };
    const auto source = sheet(Frame3(Vec3(), Vec3(1, 0, 0), Vec3(0, 1, 0)),
                              {Vec2(0, -1), Vec2(.4, 0), Vec2(0, 1)}, 1);
    const auto target = sheet(Frame3(Vec3(0, -2, 0), Vec3(0, 1, 0), Vec3(1, 0, 0)),
                              {Vec2(-2, -2), Vec2(-3, 0), Vec2(-2, 2)}, 4);
    const auto edge = surface_fixture::edgeNear(source, Vec3(0, .2, 0));
    for (double maximum : {5., 100.}) {
        const auto result = extendSheetTo(source, edge, target, maximum);
        valid(result);
        FK_CHECK(result.faces().size() == 1);
        FK_CHECK(area(result) > area(source));
        const auto face = result.faces().front();
        for (const auto e : source.edges()) {
            const auto &boundary = source.edge(e);
            for (int i = 0; i <= 8; ++i)
                FK_CHECK(classifyPointOnFace(result, face, boundary.curve->point(boundary.range.lo + boundary.range.length() * i / 8.), 1e-6)
                         != PointLocation::Outside);
        }
        bool reached = false;
        for (const auto e : result.edges()) {
            const auto &boundary = result.edge(e);
            const auto p = boundary.curve->point((boundary.range.lo + boundary.range.hi) / 2);
            reached = reached || projectPoint(*target.face(target.faces().front()).surface, p).distance < 1e-6;
        }
        FK_CHECK(reached);
    }
    FK_CHECK_THROWS(extendSheetTo(source, edge, target, .5));
}
FK_TEST(SurfacePolesPreserveTrimsAndTopology) {
    for (bool hole : {false, true}) {
        const auto source = surface_fixture::patch(hole);
        valid(source);
        BodyHistory history;
        const auto changed = editSheetPoles(source, {{1, 1, Vec3(0, 0, 2), 1.5}}, 1e-6, &history);
        valid(changed);
        const auto f = changed.faces().front();
        const auto *s = dynamic_cast<const BSplineSurface *>(changed.face(f).surface.get());
        FK_CHECK(s && s->uDegree() == 3 && s->vDegree() == 3 && s->uPoleCount() == 4);
        FK_CHECK_NEAR(s->point(.5, .5).z(), (3. * 9 / 64) / (1. + .5 * 9 / 64), 1e-10);
        FK_CHECK(changed.edges() == source.edges());
        FK_CHECK(changed.vertices() == source.vertices());
        FK_CHECK(changed.face(f).loops.size() == source.face(source.faces().front()).loops.size());
        FK_CHECK(classifyPointOnFace(changed, f, s->point(.5, .5), 1e-6) == (hole ? PointLocation::Outside : PointLocation::Inside));
        FK_CHECK_NEAR(source.face(source.faces().front()).surface->point(.5, .5).z(), 0, 0);
        const auto boundary = editSheetPoles(source, {{0, 1, Vec3(0, 0, 1), 1}}, 1e-6);
        valid(boundary);
        FK_CHECK(boundary.vertex(boundary.vertices().front()).point.z() == 0);
        FK_CHECK_THROWS(editSheetPoles(source, {{1, 1, Vec3(), 0}}));
        FK_CHECK_THROWS(editSheetPoles(source, {{1, 1, Vec3(), 1}, {1, 1, Vec3(0, 0, 1), 1}}));
        FK_CHECK_THROWS(editSheetPoles(source, {{4, 0, Vec3(), 1}}));
    }
    const auto source = surface_fixture::patch();
    std::vector<SurfacePoleChange> collapse;
    const auto *s = dynamic_cast<const BSplineSurface *>(source.face(source.faces().front()).surface.get());
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            collapse.push_back({i, j, -s->pole(i, j), 1});
    FK_CHECK_THROWS(editSheetPoles(source, collapse));
    FK_CHECK_THROWS(editSheetPoles(makePlaneSheet(Frame3(), 10), {{0, 0, Vec3(0, 0, 1), 1}}));
}

FK_TEST(SurfacePolesRefitControlCounts) {
    const auto source=surface_fixture::patch(true);
    const auto original=std::dynamic_pointer_cast<const BSplineSurface>(source.face(source.faces().front()).surface);
    const auto fitted=refitSurfacePoles(*original,6,9);
    FK_CHECK(fitted.surface->uPoleCount()==6 && fitted.surface->vPoleCount()==9);
    FK_CHECK(fitted.sampledDeviation<1e-10);
    BodyHistory history;
    const auto rebuilt=editSheetPoles(source,{},1e-6,&history,fitted.surface);
    valid(rebuilt);
    FK_CHECK(rebuilt.edges()==source.edges() && rebuilt.vertices()==source.vertices());
    FK_CHECK(rebuilt.face(rebuilt.faces().front()).loops.size()==2);
    const auto edited=editSheetPoles(source,{{2,4,Vec3(0,0,.2),1}},1e-6,&history,fitted.surface);
    valid(edited);
    FK_CHECK(original->uPoleCount()==4 && original->vPoleCount()==4);
    FK_CHECK_THROWS(refitSurfacePoles(*original,3,8));
    FK_CHECK_THROWS(refitSurfacePoles(*original,8,surfaceRefitMaxPoles+1));
    // Razionale curva: lo scarto scende aumentando i controlli; verifica su
    // una griglia indipendente da campioni e nodi usati dal ricostruttore.
    std::vector<Vec3> points;
    std::vector<double> weights(16,1.);
    for(int u=0;u<4;++u)for(int v=0;v<4;++v)points.emplace_back(u,v,u==1&&v==1?3.:0.);
    weights[5]=1.8;
    const BSplineSurface rational(3,3,{0,0,0,0,1,1,1,1},{0,0,0,0,1,1,1,1},4,4,points,weights);
    const auto coarse=refitSurfacePoles(rational,4,4),fine=refitSurfacePoles(rational,12,12);
    FK_CHECK(fine.sampledDeviation<coarse.sampledDeviation*.1);
    const auto automatic=refitSurfacePolesWithinTolerance({std::make_shared<const BSplineSurface>(rational)},4,4,.001);
    FK_CHECK(automatic.sampledDeviation<=.001);
    FK_CHECK(automatic.u>4 || automatic.v>4);
    FK_CHECK(automatic.faces.size()==1);
    FK_CHECK(automatic.u<=surfaceRefitMaxPoles && automatic.v<=surfaceRefitMaxPoles);
    FK_CHECK_THROWS(refitSurfacePolesWithinTolerance({},4,4,.001));
    FK_CHECK_THROWS(refitSurfacePolesWithinTolerance({original},4,4,0));
    const auto wide=refitSurfacePoles(*original,6,96);
    FK_CHECK(wide.sampledDeviation<1e-10 && wide.surface->vPoleCount()==96);
    double independent=0;
    for(int i=0;i<53;++i)for(int j=0;j<47;++j) {
        const double u=(i+.371)/53,v=(j+.619)/47;
        independent=std::max(independent,distance(rational.point(u,v),fine.surface->point(u,v)));
    }
    FK_CHECK(independent<=fine.sampledDeviation*1.1+1e-10);
}

FK_TEST(SurfacePolesMultipleConnectedFaces) {
    const auto source=surface_fixture::strip();valid(source);
    const auto faces=source.faces();FK_CHECK(faces.size()==3);
    FK_CHECK(dynamic_cast<const BSplineSurface *>(source.face(faces[0]).surface.get()));
    const auto fixed=source.face(faces[2]).surface;
    BodyHistory history;
    const auto edited=editBodyFacesPoles(source,{{faces[0],{{1,1,{0,0,.2},1}},{}},{faces[1],{{2,2,{0,0,.3},1}}, {}}},1e-6,&history);
    valid(edited);FK_CHECK(edited.faces()==faces && edited.edges()==source.edges());
    FK_CHECK(edited.face(faces[2]).surface==fixed);
    FK_CHECK(edited.face(faces[0]).surface->point(.5,.5).z()>0);
    FK_CHECK(edited.face(faces[1]).surface->point(.5,.5).z()>0);
    FK_CHECK(source.face(faces[0]).surface->point(.5,.5).z()==0);
    const auto joined=editBodyFacesPoles(source,{{faces[0],{{3,1,{0,0,.2},1}},{}},{faces[1],{{0,1,{0,0,.2},1}}, {}}});
    valid(joined);
    FK_CHECK_THROWS(editBodyFacesPoles(source,{{faces[0],{{3,1,{0,0,.2},1}}, {}}}));
    FK_CHECK_THROWS(editBodyFacesPoles(source,{{faces[0],{{1,1,{0,0,.2},1}},{}},{faces[0],{{2,2,{0,0,.3},1}}, {}}}));
    std::vector<SurfaceFacePoleChange> refitted;
    for (int i=0;i<2;++i) {
        const auto original=std::dynamic_pointer_cast<const BSplineSurface>(source.face(faces[i]).surface);
        refitted.push_back({faces[i],{},refitSurfacePoles(*original,6,8).surface});
    }
    const auto reduced=editBodyFacesPoles(source,refitted);valid(reduced);
    FK_CHECK(reduced.face(faces[2]).surface==fixed);
    for(const auto face:faces) FK_CHECK(!history.origins(EntityKind::Face,face.index).empty());
}

FK_TEST(SurfacePolesMultipleFacesOfSolid) {
    auto source=makeBox(Frame3(),10,10,10);
    FK_CHECK(computePCurves(source)==0);
    const auto faces=source.faces();
    for (int k=0;k<2;++k) {
        const auto face=faces[k];const auto plane=source.face(face).surface;
        double u0=1e30,u1=-1e30,v0=1e30,v1=-1e30;
        for(const auto loop:source.face(face).loops) for(const auto fin:source.loopFins(loop)) {
            const auto &e=source.edge(source.fin(fin).edge);
            for(const double t:{e.range.lo,e.range.hi}) {
                const auto q=source.fin(fin).pcurve->point(t);
                u0=std::min(u0,q.x());u1=std::max(u1,q.x());v0=std::min(v0,q.y());v1=std::max(v1,q.y());
            }
        }
        std::vector<Vec3> points;
        for(int i=0;i<4;++i)for(int j=0;j<4;++j)points.push_back(plane->point(u0+(u1-u0)*i/3,v0+(v1-v0)*j/3));
        source.face(face).surface=std::make_shared<BSplineSurface>(3,3,std::vector<double>{u0,u0,u0,u0,u1,u1,u1,u1},
            std::vector<double>{v0,v0,v0,v0,v1,v1,v1,v1},4,4,points);
    }
    valid(source);
    const auto edited=editBodyFacesPoles(source,{{faces[0],{{1,1,{0,0,.1},1}},{}},{faces[1],{{1,1,{0,0,.1},1}}, {}}});
    valid(edited);FK_CHECK(!edited.isSheet());FK_CHECK(edited.faces()==faces);
    for(int k=2;k<6;++k)FK_CHECK(edited.face(faces[k]).surface==source.face(faces[k]).surface);
}

FK_TEST(SurfacePolesPreserveDeclaredVertexTolerance) {
    auto source=surface_fixture::patch();
    const auto edge=source.edges().front();const auto fin=source.edge(edge).forward;
    const auto range=source.edge(edge).range;
    const auto uv=source.fin(fin).pcurve;
    const auto first=uv->point(range.lo),last=uv->point(range.hi);
    source.fin(fin).pcurve=std::make_shared<BSplineCurve<2>>(1,std::vector<double>{range.lo,range.lo,range.hi,range.hi},
        std::vector<Vec2>{first+Vec2(2e-7,0),last});
    const auto vertex=source.edgeStart(edge);
    source.vertex(vertex).tolerance=3e-6;source.edge(edge).tolerance=2.1e-6;
    valid(source);
    const auto edited=editSheetPoles(source,{{1,1,{0,0,.1},1}});
    valid(edited);
    FK_CHECK(edited.vertex(vertex).tolerance==source.vertex(vertex).tolerance);
    FK_CHECK(edited.edge(edge).tolerance==source.edge(edge).tolerance);
}

FK_TEST(MatchSurfaceOrdersAndGuards) {
    const Body source = surface_fixture::patch(true);
    const auto plane = surface_fixture::patch();
    // Guida curva e disgiunta. Spostare la prima fila agisce su G0,
    // le due file successive cambiano separatamente pendenza e curvatura.
    std::vector<SurfacePoleChange> edits;
    for (int j=0; j<4; ++j) {
        edits.push_back({1,j,{0,0,.2}});
        edits.push_back({2,j,{0,0,.6}});
    }
    const auto guide = transformBody(editSheetPoles(plane,edits),Transform3::translation({10.,0,.15}));
    const MatchBoundary a{source.faces().front(),surface_fixture::edgeNear(source,{10,5,0})};
    const MatchBoundary b{guide.faces().front(),surface_fixture::edgeNear(guide,{10,5,.15})};
    const auto target = guide.face(b.face).surface;
    for (int order=0; order<=2; ++order) {
        MatchOptions options;
        options.order=order;
        MatchReport report;
        auto body = matchSurface(source,a,guide,b,options,&report);
        valid(body);
        FK_CHECK(body.face(a.face).loops.size()==2);
        FK_CHECK(guide.face(b.face).surface==target);
        FK_CHECK(report.maxPoleShift>0 && report.maxPoleShift<=options.maxPoleShift);
        for (double t : {0.,.37,1.}) {
            Vec3 x[9],y[9];
            const auto s=body.face(a.face).surface;
            s->evaluate(1,t,2,x);
            target->evaluate(0,t,2,y);
            FK_CHECK(distance(x[0],y[0])<1e-10);
            const auto na=normalized(cross(x[3],x[1])), nb=normalized(cross(y[3],y[1]));
            const double tangent=norm(cross(na,nb));
            FK_CHECK(order ? tangent<1e-10 : tangent>.01);
            const double bend=std::abs(dot(x[6],na)/squaredNorm(x[3])-dot(y[6],nb)/squaredNorm(y[3]));
            FK_CHECK(order==2 ? bend<1e-10 : bend>1e-4);
            FK_CHECK(distance(s->point(0,t),source.face(a.face).surface->point(0,t))<1e-10);
        }
    }
    MatchOptions limits;
    limits.maxPoleShift=.01;
    FK_CHECK_THROWS(matchSurface(source,a,guide,b,limits));
    limits.maxPoleShift=100;
    limits.reverse=true;
    FK_CHECK_THROWS(matchSurface(source,a,guide,b,limits));
    const MatchBoundary hole{a.face,surface_fixture::edgeNear(source,{3,5,0})};
    FK_CHECK_THROWS(matchSurface(source,hole,guide,b,limits));
    FK_CHECK_THROWS(matchSurface(source,a,source,a,limits));
    limits.order=3;
    FK_CHECK_THROWS(matchSurface(source,a,guide,b,limits));
}

FK_TEST(MatchSurfaceSharedEdge) {
    const auto strip=surface_fixture::strip();
    const auto edge=surface_fixture::edgeNear(strip,{10,5,0});
    const auto &e=strip.edge(edge);
    const auto moving=strip.finFace(e.forward), fixed=strip.finFace(e.backward);
    const auto support=strip.face(fixed).surface;
    MatchReport r;
    const auto matched=matchSurface(strip,{moving,edge},strip,{fixed,edge},{2,false,1.,1.e-6},&r);
    valid(matched);
    FK_CHECK(r.gap<1.e-12 && r.angle<1.e-9 && r.curvature<1.e-9);
    FK_CHECK(matched.face(fixed).surface==support);
    FK_CHECK(!matched.isLaminar(edge) && matched.faces().size()==3);
}

namespace {
BSplineSurfacePtr grid(int degree,std::vector<double> interior={}) {
    std::vector<double> knots(degree+1,0.);
    knots.insert(knots.end(),interior.begin(),interior.end());
    knots.insert(knots.end(),degree+1,1.);
    const int n=int(knots.size())-degree-1;
    const auto coordinate=[&](int i) {
        double g=0;
        for (int j=1;j<=degree;++j) g+=knots[i+j];
        return g*10/degree;
    };
    std::vector<Vec3> poles;
    for (int i=0;i<n;++i) for (int j=0;j<n;++j)
        poles.push_back({coordinate(i),coordinate(j),0});
    return std::make_shared<BSplineSurface>(degree,degree,knots,knots,n,n,poles);
}
} // namespace

FK_TEST(MatchSurfaceG3DifferentBases) {
    auto source=surface_fixture::patch();
    auto face=source.faces().front();
    source.face(face).surface=grid(3,{.35,.8});
    const auto edge=surface_fixture::edgeNear(source,{10,5,0});
    const auto base=surface_fixture::patch();
    auto shape=grid(4,{.25,.25,.6});
    std::vector<SurfacePoleChange> edits;
    for (int j=0;j<shape->vPoleCount();++j)
        edits.push_back({3,j,{0,0,.03*(j+1)},1.01});
    auto guide=transformBody(editSheetPoles(base,edits,1.e-6,nullptr,shape),Transform3::translation({10.,0,.1}));
    const auto other=surface_fixture::edgeNear(guide,{10,5,.1});
    MatchReport r;
    auto body=matchSurface(source,{face,edge},guide,{guide.faces().front(),other},{3,false,1.,1.e-6},&r);
    valid(body);
    FK_CHECK(r.rate<1.e-8 && r.angle<1.e-8 && r.curvature<1.e-8 && r.gap<1.e-10);
    const auto &s=dynamic_cast<const BSplineSurface &>(*body.face(face).surface);
    FK_CHECK(s.vDegree()==4 && s.uDegree()>=3 && s.vPoleCount()>shape->vPoleCount());
    for (double t:{0.,.223,.35,.4,.75,.9,1.}) {
        FK_CHECK(distance(s.point(0,t),source.face(face).surface->point(0,t))<1.e-10);
        FK_CHECK(distance(s.point(1,t),guide.face(guide.faces().front()).surface->point(0,t))<1.e-10);
    }
    const auto flipped=transformBody(guide,Transform3::rotation({0,5,.1},{1,0,0},kPi));
    auto reversed=matchSurface(source,{face,edge},flipped,{flipped.faces().front(),other},{3,true,1.,1.e-6},&r);
    valid(reversed);
    FK_CHECK(r.rate<1.e-8 && r.gap<1.e-9);
    FK_CHECK_THROWS(matchSurface(source,{face,edge},guide,{guide.faces().front(),other},{4,false,1.,1.e-6}));
}

FK_TEST(MatchSurfaceCurvedTrim) {
    auto source=surface_fixture::patch();
    const auto edge=surface_fixture::edgeNear(source,{10,5,0});
    const auto face=source.faces().front();
    auto &e=source.edge(edge);
    const auto knots=std::vector<double>{0,0,0,1,1,1};
    const auto pc=std::make_shared<BSplineCurve<2>>(2,knots,std::vector<Vec2>{{1,0},{.53,.39},{1,1}});
    e.curve=std::make_shared<BSplineCurve<3>>(2,knots,std::vector<Vec3>{{10,0,0},{5.3,3.9,0},{10,10,0}});
    e.range={0,1};
    source.fin(e.forward.valid()?e.forward:e.backward).pcurve=pc;
    valid(source);
    std::vector<SurfacePoleChange> edits;
    for(int j=0;j<4;++j) edits.push_back({0,j,{0,0,.3}});
    auto guide=transformBody(editSheetPoles(source,edits),Transform3::translation({0,0,.08}));
    const MatchBoundary ref{face,edge};
    for (int order=0;order<=3;++order) {
        MatchReport r;
        auto body=matchSurface(source,ref,guide,ref,{order,false,1.,1.e-6},&r);
        valid(body);
        FK_CHECK(r.maxPoleShift>.07 && r.maxPoleShift<1.);
        for (int i=0;i<=91;++i) {
            const auto t=pc->point(i/91.);
            const auto x=body.face(face).surface->point(t.x(),t.y());
            const auto y=guide.face(face).surface->point(t.x(),t.y());
            FK_CHECK(distance(x,y)<1.e-6);
        }
        if (order==3) FK_CHECK(r.rate<1.e-7);
    }
    FK_CHECK_THROWS(matchSurface(source,ref,guide,ref,{3,false,.01,1.e-6}));
}

FK_TEST(MatchFairingPreservesJetsAndEdits) {
    auto body=surface_fixture::patch();
    const auto face=body.faces().front();
    body.face(face).surface=grid(10);
    auto noisy=editSheetPoles(body,{{5,5,{0,0,.35}}});
    const auto &initial=dynamic_cast<const BSplineSurface &>(*noisy.face(face).surface);
    const SurfaceFacePoleChange edit{face,{{4,4,{0,0,.05}}},{}};
    FairingReport report;
    auto result=regularizeSurfacePoles(noisy,edit,1.e-6,.1,report);
    valid(editBodyFacesPoles(noisy,{result}));
    FK_CHECK(report.moved>0 && report.after<report.before && report.shift<=.100000001);
    FK_CHECK(result.replacement->pole(4,4).z()==.05);
    FK_CHECK(result.replacement->pole(5,5).z()<.35);
    for (int i=0;i<11;++i) for (int j=0;j<11;++j) if (i<4 || j<4 || i>6 || j>6)
        FK_CHECK(distance(result.replacement->pole(i,j),initial.pole(i,j))==0);
    FK_CHECK_THROWS(regularizeSurfacePoles(noisy,edit,1.e-6,-1.,report));
}

FK_TEST(SectionFairingMatchKeepsThirdOrder) {
    // Gobba interna vicino a un bordo G3. Verifica sia U sia V e
    // confronta anche le derivate del lato opposto e del nodo centrale.
    for (bool alongV:{false,true}) {
        auto body=surface_fixture::patch();
        auto face=body.faces().front();
        body.face(face).surface=grid(10,std::vector<double>(7,.5));
        auto guide=transformBody(body,Transform3::translation(alongV?Vec3{0,10,0}:Vec3{10,0,0}));
        std::vector<SurfacePoleChange> edits;
        for (int j=4;j<=13;++j) {
            double w=std::sin(kPi*(j-3)/11.);
            edits.push_back({alongV?j:13,alongV?13:j,{0,0,.2*w*w}});
        }
        auto noisy=editSheetPoles(body,edits);
        auto middle=alongV?Vec3{5,10,0}:Vec3{10,5,0};
        auto moving=surface_fixture::edgeNear(noisy,middle);
        auto fixed=surface_fixture::edgeNear(guide,middle);
        MatchReport r;
        auto out=matchSurface(noisy,{face,moving},guide,{guide.faces().front(),fixed},
                              {3,false,1.,1.e-6,true,true},&r);
        valid(out);
        const auto &m=r.fair;
        FK_CHECK(m.sections>0 && m.moved>0 && m.after<m.before && m.shift<=1.);
        FK_CHECK(m.flipsAfter<=m.flipsBefore && m.turnsAfter<=m.turnsBefore);
        FK_CHECK(r.rate<1.e-8 && r.angle<1.e-8 && r.curvature<1.e-8 && r.gap<1.e-10);
        MatchReport cut;
        auto guided=matchSurface(noisy,{face,moving},guide,{guide.faces().front(),fixed},
                                 {3,false,1.,1.e-6,true,true,{{alongV?0:1,5.}}},&cut);
        valid(guided);
        FK_CHECK(cut.fair.planes.size()==1 && cut.fair.moved>0);
        const auto &profile=cut.fair.planes.front();
        FK_CHECK(profile.after<profile.before && profile.peakAfter<=profile.peakBefore);
        FK_CHECK(profile.turnsAfter<=profile.turnsBefore && profile.flipsAfter<=profile.flipsBefore);
        FK_CHECK(cut.rate<1.e-8 && cut.angle<1.e-8 && cut.curvature<1.e-8 && cut.gap<1.e-10);
        for (double t:{0.,.137,.5,.884,1.}) for (double q:{0.,.5,1.}) {
            Vec3 a[16],b[16];
            noisy.face(face).surface->evaluate(alongV?t:q,alongV?q:t,3,a);
            out.face(face).surface->evaluate(alongV?t:q,alongV?q:t,3,b);
            Vec3 c[16];
            guided.face(face).surface->evaluate(alongV?t:q,alongV?q:t,3,c);
            for (int i=0;i<4;++i) for (int j=0;j<=3-i;++j) {
                FK_CHECK(distance(a[4*i+j],b[4*i+j])<1.e-8);
                FK_CHECK(distance(a[4*i+j],c[4*i+j])<1.e-8);
            }
        }
    }
}

FK_TEST(SectionFairingLimitsAndManualEdits) {
    auto body=surface_fixture::patch();
    auto face=body.faces().front();
    auto plane=grid(10);
    body.face(face).surface=plane;
    FairingReport report;
    auto same=regularizeSurface(body,face,plane,{},.01,report,-1,false,true);
    FK_CHECK(same==plane && !report.moved);
    auto noisy=editSheetPoles(body,{{4,5,{0,0,.3}}});
    const SurfaceFacePoleChange edit{face,{{4,4,{0,0,.03}}},{}};
    auto change=regularizeSurfacePoles(noisy,edit,1.e-6,.002,report,true);
    FK_CHECK(report.moved && report.after<report.before && report.shift<=.0020000001);
    FK_CHECK(change.replacement->pole(4,4).z()==.03);
    FK_CHECK(change.replacement->pole(4,5).z()<.3);
    valid(editBodyFacesPoles(noisy,{change}));
    auto hole=surface_fixture::patch(true);
    hole.face(face).surface=plane;
    auto protectedSurface=regularizeSurface(hole,face,plane,{},.01,report,-1,false,true);
    FK_CHECK(protectedSurface==plane && !report.moved && !report.sections);
}

FK_TEST(PlaneFairingOnTrimmedFaceAndInvalidCuts) {
    auto body=surface_fixture::patch(true);
    auto face=body.faces().front();
    auto s=grid(10);
    body.face(face).surface=s;
    FairingReport report;
    auto same=regularizeSurface(body,face,s,{},.01,report,-1,false,true,{{1,5}});
    FK_CHECK(same==s && !report.moved && report.planes.size()==1 && report.planes[0].pieces==2);
    FK_CHECK(report.planes[0].before==0 && report.planes[0].after==0);
    for (const auto &cuts:std::vector<FairingPlanes>{{{1,5},{1,15}},{{2,0}},{{4,1}},{{1,5},{1,5}},
                                                    {{3,1,181,0}},{{3,1,0,91}},{{3,1,NAN,0}},{{1,5,0,0,true}},
                                                    {{3,4,90,5,true},{3,6,90,6}},
                                                    {{0,NAN}},FairingPlanes(maxFairingPlanes+1)}) {
        FK_CHECK_THROWS(regularizeSurface(body,face,s,{},.01,report,-1,false,true,cuts));
    }
    FK_CHECK_THROWS(regularizeSurface(body,face,s,{},.01,report,-1,false,false,{{1,5}}));
}

FK_TEST(PlaneFairingMultipleCutsAndManualPole) {
    auto body=surface_fixture::patch();
    auto face=body.faces().front();
    body.face(face).surface=grid(10);
    auto noisy=editSheetPoles(body,{{4,5,{0,0,.3}}});
    const SurfaceFacePoleChange edit{face,{{4,4,{0,0,.03}}},{}};
    FairingReport report;
    auto change=regularizeSurfacePoles(noisy,edit,1.e-6,.002,report,true,{{1,4},{1,6}});
    FK_CHECK(report.planes.size()==2 && report.moved>0 && report.shift<=.0020000001);
    for (const auto &p:report.planes) {
        FK_CHECK(p.pieces==1 && p.after<p.before && p.peakAfter<=p.peakBefore);
        FK_CHECK(p.turnsAfter<=p.turnsBefore && p.flipsAfter<=p.flipsBefore);
    }
    FK_CHECK(change.replacement->pole(4,4).z()==.03);
    valid(editBodyFacesPoles(noisy,{change}));
}

FK_TEST(ObliqueStripFairingProtectsBoundaryRows) {
    auto body=surface_fixture::patch();
    auto face=body.faces().front();
    body.face(face).surface=grid(10);
    auto noisy=editSheetPoles(body,{{4,5,{0,0,.3}}});
    const auto &s=dynamic_cast<const BSplineSurface&>(*noisy.face(face).surface);
    FairingReport report;
    auto change=regularizeSurfacePoles(noisy,{face,{},{}},1.e-6,.002,report,true,
                                       {{3,4,90,5,true},{3,6,90,5}});
    FK_CHECK(report.planes.size()==2 && report.moved>0 && report.shift<=.0020000001);
    const auto &band=report.planes.front();
    FK_CHECK(band.cells>0 && band.stripBefore>band.stripAfter && band.stripPeakBefore>=band.stripPeakAfter);
    FK_CHECK(band.stripMaximumBefore.complete && band.stripMaximumAfter.complete &&
             band.stripMaximumAfter.nonIncreasing);
    FK_CHECK(band.middleBefore.complete && band.middleAfter.complete);
    FK_CHECK(band.middleAfter.roots.size()<=band.middleBefore.roots.size());
    FK_CHECK(report.planes.back().cells==0);
    for (const auto &p:report.planes) {
        FK_CHECK(p.inflectionsBefore.complete && p.inflectionsAfter.complete);
        FK_CHECK(p.inflectionsAfter.roots.size()<=p.inflectionsBefore.roots.size());
        FK_CHECK(p.cutMaximumBefore.complete && p.cutMaximumAfter.complete && p.cutMaximumAfter.nonIncreasing);
        FK_CHECK(p.pieces==1 && p.after<=p.before && p.peakAfter<=p.peakBefore);
        FK_CHECK(p.turnsAfter<=p.turnsBefore && p.flipsAfter<=p.flipsBefore);
    }
    for (int i=0;i<11;++i) for (int j=0;j<11;++j) if (i<4 || j<4 || i>6 || j>6)
        FK_CHECK_NEAR(distance(change.replacement->pole(i,j),s.pole(i,j)),0.,0.);
    valid(editBodyFacesPoles(noisy,{change}));
}

FK_TEST(SectionStripParabolicCylinder) {
    // S=(u,v,u²). Alla quota Y=v la curvatura è 2/(1+4u²)^(3/2).
    auto body=surface_fixture::patch();
    auto s=std::make_shared<BSplineSurface>(2,1,std::vector<double>{0,0,0,1,1,1},
          std::vector<double>{0,0,1,1},3,2,std::vector<Vec3>{{0,0,0},{0,1,0},{.5,0,0},{.5,1,0},{1,0,1},{1,1,1}});
    body.face(body.faces().front()).surface=s;
    const std::vector<bool> fixed(6,false);
    double expected=0;
    for (int i=0;i<10000;++i) {
        double u=(i+.5)/10000;
        expected+=576*u*u/std::pow(1+4*u*u,5.5)/10000;
    }
    expected*=8./15; // integrale di (4t(1-t))²
    for (double width:{1.,1./256}) {
        detail::SectionStrip strip(body,*s,fixed,{1,width},{1,0},1.e-6);
        const auto m=strip.measure(*s);
        FK_CHECK(m.cells>0 && m.peak>1.9 && m.peak<=2.);
        FK_CHECK_NEAR(m.energy/width,expected,.002);
    }
}

FK_TEST(SectionStripDetectsInteriorRipple) {
    auto body=surface_fixture::patch();
    auto f=body.faces().front();
    auto flat=grid(10);
    body.face(f).surface=flat;
    const auto wave=editSheetPoles(body,{{5,5,{0,0,.3}}});
    const auto &s=dynamic_cast<const BSplineSurface&>(*wave.face(f).surface);
    // Il polo interno non modifica né le sezioni di bordo né le loro derivate G3.
    detail::SectionStrip strip(body,*flat,std::vector<bool>(121,false),{1,0},{1,10},1.e-6);
    FK_CHECK(strip.measure(*flat).energy==0.);
    const auto m=strip.measure(s);
    FK_CHECK(m.energy>0 && m.peak>0);
}

namespace {
// S=(u,v,A(u-a)²). Il massimo 2A è a metà fra due stazioni,
// la curvatura nelle stazioni può diminuire mentre il picco aumenta.
BSplineSurface peakParabola(double a,double amplitude) {
    std::vector<Vec3> poles;
    for (double z:{a*a,a*a-a,(1-a)*(1-a)}) {
        const double x=poles.size()/4.;
        for (int j=0;j<2;++j) poles.push_back({x,double(j),amplitude*z});
    }
    return BSplineSurface(2,1,{0,0,0,1,1,1},{0,0,1,1},3,2,poles);
}
} // namespace

FK_TEST(SectionPeakRejectsIncreasingMaximumBetweenSamples) {
    const double center=.5025;
    const auto a=peakParabola(center,150),b=peakParabola(center,500);
    double first=0,second=0;
    for (int j=0;j<=200;++j) {
        double d=j/200.-center;
        first=std::max(first,300/std::pow(1+90000*d*d,1.5));
        second=std::max(second,1000/std::pow(1+1000000*d*d,1.5));
    }
    FK_CHECK(second<first);
    const auto spans=detail::supportSpans(a);
    for (Interval cut: {Interval{.4,.4},Interval{.321,.326}}) {
        auto before=detail::sectionPeak(a,spans,{0,1,0},cut);
        auto after=detail::sectionPeak(b,spans,{0,1,0},cut,&a,before.lower);
        FK_CHECK(before.complete && before.lower<=300 && before.upper>=300 && before.upper-before.lower<.004);
        FK_CHECK(after.complete && after.lower<=1000 && after.upper>=1000 && !after.nonIncreasing);
        FK_CHECK(after.lower>before.upper);
        auto smooth=detail::sectionPeak(a,spans,{0,1,0},cut,&b,after.lower);
        FK_CHECK(smooth.complete && smooth.nonIncreasing);
    }
}

FK_TEST(SectionPeakInsideStripAndSingularity) {
    // κ al centro della fascia è 4, alle due quote estreme è nulla.
    std::vector<Vec3> poles;
    for (int i=0;i<3;++i) for (int j=0;j<3;++j)
        poles.push_back({i*.5,j*.5,j==1 ? (i==1?-1.:1.):0.});
    BSplineSurface s(2,2,{0,0,0,1,1,1},{0,0,0,1,1,1},3,3,poles);
    auto spans=detail::supportSpans(s);
    auto peak=detail::sectionPeak(s,spans,{0,1,0},{.1,.9});
    FK_CHECK(peak.complete && peak.lower<=4 && peak.upper>=4 && peak.lower>3.9999);
    const auto plane=peakParabola(.5,0);
    FK_CHECK(!detail::sectionPeak(plane,detail::supportSpans(plane),{0,0,1},{0,0}).complete);
}

FK_TEST(SectionPeakRationalTransformedSupport) {
    // Quarto di ellisse con semiassi 2 e 1. Massimo di curvatura 2.
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (int i=0;i<3;++i) for (int j=0;j<2;++j) {
        poles.push_back({i==2?0.:2.,i==0?0.:1.,double(j)});
        weights.push_back(i==1?std::sqrt(.5):1.);
    }
    auto s=std::make_shared<const BSplineSurface>(2,1,std::vector<double>{0,0,0,1,1,1},
                                                 std::vector<double>{0,0,1,1},3,2,poles,weights);
    auto placement=Transform3::translation({1000,-100,50})*Transform3::rotation({},{1,0,0},.63);
    BSplineSurface placed(s,placement);
    const auto n=placement.applyToVector({0,0,1});
    auto d=dot(placement.applyToPoint({0,0,.4}),n);
    auto peak=detail::sectionPeak(placed,detail::supportSpans(placed),n,{d,d});
    FK_CHECK(peak.complete && peak.lower<=2 && peak.upper>=2 && peak.upper-peak.lower<.00003);
}

namespace {
// z''(u) = 12 ((u-a)^2-h^2). I due flessi possono essere molto
// più vicini tra loro della distanza fra due stazioni del pettine.
BSplineSurface inflectionPair(double a,double h,bool rational=false) {
    std::vector<Vec3> poles;
    std::vector<double> weights;
    const double t=a*a-h*h;
    for (double z:{0.,0.,t,3*t-a,6*t-4*a+1}) {
        const int i=int(poles.size()/2);
        for (int j=0;j<2;++j) {
            poles.emplace_back(i*.25,j,z);
            if (rational) weights.push_back(double(1<<i));
        }
    }
    return BSplineSurface(4,1,{0,0,0,0,0,1,1,1,1,1},{0,0,1,1},5,2,poles,weights);
}
} // namespace

FK_TEST(SectionInflectionsHiddenPair) {
    const double a=.5025,h=.00001;
    for (int j=0;j<=200;++j) FK_CHECK(std::abs(j/200.-a)>h);
    const auto s=inflectionPair(a,h);
    for (double angle:{0.,.03}) {
        auto r=detail::sectionInflections(s,detail::supportSpans(s),{0,1,angle},.5);
        FK_CHECK(r.complete && r.roots.size()==2);
        if (r.roots.size()!=2) continue;
        for (int j=0;j<2;++j) {
            auto uv=r.roots[j];
            FK_CHECK_NEAR(uv.x(),a+(j?1.:-1.)*h,1.e-8);
            FK_CHECK_NEAR(dot(s.point(uv.x(),uv.y()),Vec3{0,1,angle}),.5,1.e-8);
        }
    }
}

FK_TEST(SectionInflectionsRationalPlacement) {
    const double a=.48,h=.01;
    auto basis=std::make_shared<const BSplineSurface>(inflectionPair(a,h,true));
    const auto tr=Transform3::translation({3.,-4.,10.})*Transform3::rotation({},{1,0,0},.63);
    BSplineSurface s(basis,tr);
    auto n=tr.applyToVector({0,1,0});
    auto r=detail::sectionInflections(s,detail::supportSpans(s),n,dot(n,tr.applyToPoint({0,.42,0})));
    FK_CHECK(r.complete && r.roots.size()==2);
    for (auto uv:r.roots) {
        FK_CHECK_NEAR(std::abs(2*uv.x()/(1+uv.x())-a),h,1.e-8);
        FK_CHECK_NEAR(uv.y(),.42,1.e-8);
    }
}

FK_TEST(SectionInflectionsContactAndSingularity) {
    const auto contact=inflectionPair(.5,0);
    const auto flat=peakParabola(.5,0);
    for (auto s:{&contact,&flat}) {
        const auto r=detail::sectionInflections(*s,detail::supportSpans(*s),{0,1,0},.4);
        FK_CHECK(r.complete && r.roots.empty());
    }
    FK_CHECK(!detail::sectionInflections(flat,detail::supportSpans(flat),{0,0,1},0).complete);
}

FK_TEST(SectionInflectionsOnKnotLine) {
    // z = (u-1/2)^3, v=.5 appartiene a entrambe le campate.
    std::vector<Vec3> poles;
    for (int i=0;i<4;i++) for (int j=0;j<3;j++)
        poles.emplace_back(i/3.,j*.5,i%2 ? .125 : -.125);
    BSplineSurface s(3,1,{0,0,0,0,1,1,1,1},{0,0,.5,1,1},4,3,poles);
    auto r=detail::sectionInflections(s,detail::supportSpans(s),{0,1,0},.5);
    FK_CHECK(r.complete && r.roots.size()==1);
    if (r.roots.size()==1) {
        FK_CHECK_NEAR(r.roots[0].x(),.5,1.e-8);
        FK_CHECK_NEAR(r.roots[0].y(),.5,1.e-8);
    }
}

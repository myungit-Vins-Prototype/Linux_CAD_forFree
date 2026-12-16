#include "fk_test.h"
#include "fk_draft.h"
#include "fk_intersect.h"
#include "fk_offset.h"
#include "fk_extrude.h"
#include "fk_revolve.h"
#include "fk_bspline.h"
#include "fk_nurbs.h"
#include "fk_sew.h"
#include "fk_blend.h"
#include "fk_primitives.h"
#include "fk_precision.h"
#include "fk_mass.h"
#include "fk_body_check.h"
#include "fk_body_io.h"
#include "fk_tessellate.h"
#include "fk_transform.h"
#include "fk_boolean.h"
#include "fk_history.h"
using namespace ForgeCad::Kernel;

namespace {
std::vector<FaceId> sides(const Body &body) {
    std::vector<FaceId> faces;
    for (FaceId f : body.faces())
        if (std::fabs(static_cast<const Plane &>(*body.face(f).surface).frame().zDir().z()) < 0.1) faces.push_back(f);
    return faces;
}
}
FK_TEST(DraftBoxNeutralPlane) {
    const Body box = makeBox(Frame3(), 20, 10, 5);
    const auto bytes = writeBodyBinary(box);
    const auto faces = sides(box);
    FK_CHECK(faces.size() == 4);
    for (double sign : {-1.0, 1.0}) {
        const double angle = sign * 5 * kPi / 180.0, t = std::tan(angle), h = 5;
        const Body result = draftFaces(box, faces, Vec3(), Vec3(0,0,1), angle);
        FK_CHECK(checkBody(result, {true,true}).empty());
        FK_CHECK_NEAR(massProperties(result).volume, 200*h - 30*t*h*h + 4*t*t*h*h*h/3, 1e-7);
        for (VertexId v : box.vertices()) {
            const Vec3 old = box.vertex(v).point, now = result.vertex(v).point;
            if (std::fabs(old.z()) < 1e-8) FK_CHECK(distance(old,now) < 1e-8);
        }
        FK_CHECK(tessellate(result, {}).failedFaces == 0);
        FK_CHECK(result.faces().size() == box.faces().size());
    }
    FK_CHECK(writeBodyBinary(box) == bytes);
    // Piano neutro superiore e direzione invertita.
    const Body reverse = draftFaces(box, faces, Vec3(0,0,5), Vec3(0,0,-1), 5*kPi/180);
    for (VertexId v : box.vertices()) if (box.vertex(v).point.z() == 5) FK_CHECK(distance(box.vertex(v).point, reverse.vertex(v).point) < 1e-8);
    // Un'unica parete cambia il volume di un cuneo esatto.
    const Body one = draftFaces(box, {faces.front()}, Vec3(), Vec3(0,0,1), 0.1);
    const Vec3 n = static_cast<const Plane &>(*box.face(faces.front()).surface).frame().zDir();
    const double width = std::fabs(n.x()) > 0.5 ? 10 : 20;
    FK_CHECK_NEAR(massProperties(one).volume, 1000 - width*25*std::tan(0.1)/2, 1e-7);
}
FK_TEST(DraftRotatedAndInvalid) {
    const Body box = makeBox(Frame3(),20,10,5);
    const auto faces = sides(box);
    const Transform3 move = Transform3::translation(Vec3(12,-7,31)) * Transform3::rotation(Vec3(),Vec3(1,1,0),0.7);
    const Body transformed = transformBody(box,move);
    const Body drafted = draftFaces(transformed,faces,move.applyToPoint(Vec3()),move.applyToVector(Vec3(0,0,1)),0.1);
    const Body expected = transformBody(draftFaces(box,faces,Vec3(),Vec3(0,0,1),0.1),move);
    for (VertexId v : expected.vertices()) FK_CHECK(distance(expected.vertex(v).point,drafted.vertex(v).point)<1e-7);
    FK_CHECK_THROWS(draftFaces(box,{},Vec3(),Vec3(0,0,1),0.1));
    FK_CHECK_THROWS(draftFaces(box,faces,Vec3(),Vec3(),0.1));
    FK_CHECK_THROWS(draftFaces(box,faces,Vec3(),Vec3(0,0,1),0.0));
    FK_CHECK_THROWS(draftFaces(box,faces,Vec3(),Vec3(0,0,1),1.4));
    FK_CHECK_THROWS(draftFaces(box,{FaceId(99999)},Vec3(),Vec3(0,0,1),0.1));
    for (FaceId f : box.faces()) if (std::fabs(static_cast<const Plane &>(*box.face(f).surface).frame().zDir().z())>0.9)
        FK_CHECK_THROWS(draftFaces(box,{f},Vec3(),Vec3(0,0,1),0.1));

}

FK_TEST(SheetDraftAndBlend) {
    const Body box = makeBox(Frame3(),20,10,5);
    const auto walls = sides(box);
    for (int count : {1,2,4}) {
        // Una faccia isolata, una coppia cucita, un guscio laterale aperto.
        std::vector<FaceId> selected;
        for (int i = 0; i < count; ++i) selected.push_back(walls[std::size_t(i)]);
        const Body sheet = facesAsSheet(box,selected);
        const Body drafted = draftFaces(sheet,sheet.faces(),Vec3(),Vec3(0,0,1),0.1);
        FK_CHECK(drafted.isSheet());
        FK_CHECK(checkBody(drafted,{true,true}).empty());
        FK_CHECK(tessellate(drafted,{}).failedFaces == 0);
        for (VertexId v : sheet.vertices()) {
            const Vec3 a = sheet.vertex(v).point, b = drafted.vertex(v).point;
            FK_CHECK_NEAR(a.z(),b.z(),1e-8);
            if (std::fabs(a.z()) < 1e-8) FK_CHECK(distance(a,b) < 1e-8);
        }
    }
    const Body sheet = facesAsSheet(box,walls);
    std::vector<EdgeId> seams;
    for (EdgeId e : sheet.edges()) if (!sheet.isLaminar(e)) seams.push_back(e);
    FK_CHECK(seams.size() == 4);
    for (bool chamfer : {false,true}) {
        const Body result = blendEdges(sheet,{seams.front()},0.5,chamfer);
        FK_CHECK(result.isSheet());
        FK_CHECK(checkBody(result,{true,true}).empty());
        FK_CHECK(result.faces().size() == sheet.faces().size()+1);
        FK_CHECK(tessellate(result,{}).failedFaces == 0);
        int free = 0;
        for (EdgeId e : result.edges()) if (result.isLaminar(e)) ++free;
        FK_CHECK(free > 0);
        const Body all = blendEdges(sheet,seams,0.5,chamfer);
        FK_CHECK(all.isSheet() && checkBody(all,{true,true}).empty());
        FK_CHECK(tessellate(all,{}).failedFaces == 0);
    }
    const Body drafted = draftFaces(sheet,sheet.faces(),Vec3(),Vec3(0,0,1),0.1);
    for (bool chamfer : {false,true}) {
        const Body result = blendEdges(drafted,{seams.front()},0.3,chamfer);
        FK_CHECK(result.isSheet() && checkBody(result,{true,true}).empty());
        FK_CHECK(tessellate(result,{}).failedFaces == 0);
    }
    FK_CHECK_THROWS(blendEdges(sheet,{seams.front()},100,false));
    for (EdgeId e : sheet.edges()) if (sheet.isLaminar(e)) {
        FK_CHECK_THROWS(blendEdges(sheet,{e},0.5,false)); break;
    }
}

FK_TEST(DraftCurvedAndConcaveSolids) {
    for (double sign : {-1., 1.}) {
        const Body cylinder = makeCylinder(Frame3(), 4, 5);
        FaceId side;
        for (FaceId f : cylinder.faces()) if (cylinder.face(f).surface->type() == SurfaceType::Cylinder) side = f;
        const auto bytes = writeBodyBinary(cylinder);
        const double angle = sign * .2 * kPi / 180., top = 4 - 5 * std::tan(angle);
        BodyHistory h;
        const Body drafted = draftFaces(cylinder, {side}, {}, {0,0,1}, angle, &h);
        FK_CHECK(checkBody(drafted, {true,true}).empty());
        FK_CHECK_NEAR(massProperties(drafted).volume, kPi*5*(16+4*top+top*top)/3, 1e-6);
        FK_CHECK(tessellate(drafted, {}).failedFaces == 0);
        FK_CHECK(writeBodyBinary(cylinder) == bytes);
        FK_CHECK(h.descendants(EntityKind::Face, 0, side.index).size() == 1);
        FaceId cone;
        for (FaceId f : drafted.faces()) if (drafted.face(f).surface->type() == SurfaceType::Cone) cone = f;
        const double nextAngle = -2*angle, nextTop = 4-5*std::tan(nextAngle);
        const Body redrafted = draftFaces(drafted,{cone},{},{0,0,1},nextAngle);
        FK_CHECK_NEAR(massProperties(redrafted).volume,kPi*5*(16+4*nextTop+nextTop*nextTop)/3,1e-6);
        FK_CHECK(checkBody(redrafted,{true,true}).empty());
        FK_CHECK_THROWS(draftFaces(cylinder,{side},{},{0,0,1},1.4));
        const Body again = readBodyBinary(writeBodyBinary(drafted));
        FK_CHECK(checkBody(again, {true,true}).empty());
    }
    // Il foro passante rende il corpo concavo; il fianco da sformare resta
    // piano, ma il corpo contiene anche una faccia cilindrica.
    const Body stock = makeBox(Frame3(), 20, 10, 5);
    const Body hole = makeCylinder(Frame3({10,5,-1},{0,0,1},{1,0,0}), 1, 7);
    const Body mixed = booleanOperation(stock, hole, BooleanOperation::Subtract);
    FaceId wall;
    for (FaceId f : mixed.faces()) if (mixed.face(f).surface->type() == SurfaceType::Plane) {
        const auto &frame = static_cast<const Plane &>(*mixed.face(f).surface).frame();
        if (frame.origin().x() == 20 && std::fabs(frame.zDir().x()) > .9) wall = f;
    }
    FK_CHECK(wall.valid());
    BodyHistory h;
    const Body out = draftFaces(mixed, {wall}, {}, {0,0,1}, .2*kPi/180, &h);
    FK_CHECK(checkBody(out, {true,true}).empty());
    FK_CHECK_NEAR(massProperties(out).volume, 1000-5*kPi-125*std::tan(.2*kPi/180), 1e-6);
    FK_CHECK(tessellate(out, {}).failedFaces == 0);
    for (FaceId f : out.faces()) if (out.face(f).surface->type() == SurfaceType::Cylinder)
        FK_CHECK_NEAR(static_cast<const CylindricalSurface &>(*out.face(f).surface).radius(), 1., 1e-12);
    const Transform3 move = Transform3::translation({12,-7,31}) * Transform3::rotation({}, {1,1,0}, .7);
    const Body rotated = draftFaces(transformBody(mixed,move), {wall}, move.applyToPoint({}), move.applyToVector({0,0,1}), .2*kPi/180);
    FK_CHECK(checkBody(rotated, {true,true}).empty());
    FK_CHECK_NEAR(massProperties(rotated).volume, massProperties(out).volume, 1e-6);
}

// Le ripetizioni dello sformo devono conservare la sezione analitica; un fit
// entro il budget locale del bordo non basta a controllare l'errore di volume.
FK_TEST(DraftCircularSectionsStayAnalytic) {
    for(double scale:{0.1,1.0,20.0}) {
        const Frame3 frame(Vec3(1000,-2000,500),Vec3(1,1,1),Vec3(1,-1,0));
        const double radius=4*scale,height=5*scale;
        Body current=makeCylinder(frame,radius,height);
        for(double degrees:{0.2,-0.4,1.2,-0.1,0.8,-0.6}) {
            FaceId selected;
            for(FaceId f:current.faces())if(current.face(f).surface->type()==SurfaceType::Cylinder
                ||current.face(f).surface->type()==SurfaceType::Cone)selected=f;
            FK_CHECK(selected.valid());
            const double angle=degrees*kPi/180.;
            const Body next=draftFaces(current,{selected},frame.origin(),frame.zDir(),angle);
            FK_CHECK(checkBody(next,{true,true}).empty());
            const double top=radius-height*std::tan(angle);
            const double expected=kPi*height*(radius*radius+radius*top+top*top)/3.;
            FK_CHECK_NEAR(massProperties(next).volume,expected,1e-10*expected);
            FK_CHECK(next.edges().size()==2);
            for(EdgeId e:next.edges()) {
                const auto &edge=next.edge(e);
                FK_CHECK(edge.curve->type()==CurveType::Circle);
                for(int k=0;k<=8;++k) {
                    const auto p=frame.toLocal(edge.curve->point(edge.range.lo+edge.range.length()*k/8.));
                    const double z=std::fabs(p.z())<std::fabs(p.z()-height)?0.0:height;
                    FK_CHECK_NEAR(p.z(),z,1e-9*scale);
                    FK_CHECK_NEAR(std::hypot(p.x(),p.y()),z==0?radius:top,1e-9*scale);
                }
            }
            current=readBodyBinary(writeBodyBinary(next));
        }
        FK_CHECK(tessellate(current,{}).failedFaces==0);
    }
}

namespace {
ProfileSegment draftLine(Vec2 a, Vec2 b) {
    return {std::make_shared<Line<2>>(a,b-a), {0.,distance(a,b)}};
}
ProfileSegment draftSpline(std::vector<Vec2> poles, bool rational) {
    std::vector<double> weights;
    if (rational) weights = {1.,.85,1.1,1.};
    return {std::make_shared<BSplineCurve<2>>(3,std::vector<double>{0,0,0,0,1,1,1,1},
                                             std::move(poles),weights), {0.,1.}};
}
ProfileLoop mixedDraftLoop(bool rational) {
    return {{draftSpline({{0,0},{3,-2},{7,-2},{10,0}},rational),
             draftLine({10,0},{10,8}),draftLine({10,8},{0,8}),draftLine({0,8},{0,0})}};
}
void checkProfileDraft(const Body &out) {
    FK_CHECK(checkBody(out,{true,true}).empty());
    FK_CHECK(tessellate(out,{}).failedFaces==0);
    const auto loaded = readBodyBinary(writeBodyBinary(out));
    FK_CHECK(checkBody(loaded,{true,true}).empty());
}
}
FK_TEST(DraftOpenSpline) {
    for (bool rational : {false,true}) {
        auto loop = mixedDraftLoop(rational);
        loop.segments.resize(1);
        const auto sheet = makeSheetExtrusion(Frame3(),{loop},5.);
        for (double angle : {.08,-.08}) {
            const auto out = draftFaces(sheet,sheet.faces(),{0,0,2},{0,0,1},angle);
            FK_CHECK(out.isSheet());
            checkProfileDraft(out);
            const auto &face = out.face(out.faces().front());
            for (double t : {.1,.3,.5,.75,.9}) {
                const auto p = loop.segments[0].curve->point(t);
                FK_CHECK(distance(face.surface->point(t,0.),{p.x(),p.y(),2.})<linearResolution());
                FK_CHECK_NEAR(face.surface->normal(t,2.).z()*(face.sense?1.:-1.),std::sin(angle),1e-6);
            }
        }
    }
}
FK_TEST(DraftMixedSolid) {
    for (bool rational : {false,true}) {
        const auto body = makeExtrusion(Frame3(),{mixedDraftLoop(rational),{}},5.);
        const auto original = writeBodyBinary(body);
        std::vector<FaceId> selected;
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Extrusion) selected.push_back(f);
        for (bool all : {false,true}) {
            if (all) for (auto f : body.faces()) {
                const auto &s = *body.face(f).surface;
                if (s.type()==SurfaceType::Plane && std::abs(s.normal(0,0).z())<.1) selected.push_back(f);
            }
            for (double angle : {.06,-.06}) {
                BodyHistory history;
                const auto out = draftFaces(body,selected,{}, {0,0,1},angle,&history);
                FK_CHECK(!out.isSheet());
                checkProfileDraft(out);
                FK_CHECK((massProperties(body).volume-massProperties(out).volume)*angle>0.);
                for (auto f : body.faces()) FK_CHECK(history.descendants(EntityKind::Face,0,f.index).size()==1);
                for (auto v : body.vertices()) if (body.vertex(v).point.z()==0.)
                    FK_CHECK(distance(body.vertex(v).point,out.vertex(v).point)<linearResolution());
                FK_CHECK(writeBodyBinary(body)==original);
            }
        }
    }
}
FK_TEST(DraftSplineChain) {
    ProfileLoop chain{{draftSpline({{0,0},{2,-1},{4,0},{6,0}},false),
                       draftSpline({{6,0},{8,0},{10,2},{12,1}},true),
                       draftLine({12,1},{12,8})}};
    auto sheet = makeSheetExtrusion(Frame3(),{chain},5.);
    checkProfileDraft(draftFaces(sheet,sheet.faces(),{0,0,5},{0,0,-1},.05));
    const auto propagated = draftFaces(sheet,{sheet.faces().front()},{},{0,0,1},.05);
    checkProfileDraft(propagated);
    for (auto f : propagated.faces()) {
        const auto &s = *propagated.face(f).surface;
        if (s.type()==SurfaceType::Plane) FK_CHECK_NEAR(s.normal(0,0).z(),0.,1e-8);
        else FK_CHECK_NEAR(std::abs(s.normal(.5,2.).z()),std::sin(.05),1e-6);
    }
}
FK_TEST(DraftPeriodicAndPlane) {
    auto ellipse = std::make_shared<Ellipse<2>>(Vec2{},Vec2{1,0},Vec2{0,1},10.,6.);
    auto rational = std::make_shared<BSplineCurve<2>>(toBSpline(*ellipse,0.,kTwoPi));
    ProfileLoop loop{{{rational,rational->domain()}}};
    const auto body = makeExtrusion(Frame3(),{loop,{}},4.);
    FaceId side,cap;
    for (auto f : body.faces()) {
        if (body.face(f).surface->type()==SurfaceType::Extrusion) side=f;
        else cap=f;
    }
    const auto out = draftFaces(body,{side},{},{0,0,1},.08);
    checkProfileDraft(out);
    FK_CHECK(massProperties(out).volume<massProperties(body).volume);
    FK_CHECK(out.face(side).surface->isUPeriodic());
    const auto plane = facesAsSheet(body,{cap});
    checkProfileDraft(draftFaces(plane,plane.faces(),{},{1,0,0},.1));
    FK_CHECK_THROWS(draftFaces(body,{side},{},{0,0,1},1.2));
}
FK_TEST(DraftNurbsSheetAndArc) {
    const auto spline = draftSpline({{0,0},{3,-1},{6,-1},{10,0}},true);
    auto arc = std::make_shared<Circle<2>>(Vec2{8,0},Vec2{1,0},Vec2{0,1},2.);
    ProfileLoop profile{{spline,{arc,{0.,kHalfPi}},draftLine({8,2},{0,2}),draftLine({0,2},{0,0})}};
    auto body = makeExtrusion(Frame3(),{profile,{}},2.);
    std::vector<FaceId> selected;
    for (auto f : body.faces()) {
        auto &s = body.face(f).surface;
        if (s->type()==SurfaceType::Extrusion) s=std::make_shared<BSplineSurface>(toBSplineSurface(*s,{0,1},{0,2}));
        if (s->type()!=SurfaceType::Plane || std::abs(s->normal(0,0).z())<.1) selected.push_back(f);
    }
    checkProfileDraft(draftFaces(body,selected,{},{0,0,1},.04));
    auto sheet = facesAsSheet(body,selected);
    checkProfileDraft(draftFaces(sheet,sheet.faces(),{},{0,0,1},.04));
}
FK_TEST(DraftFreeNurbsNeutralSection) {
    auto loop = mixedDraftLoop(true);
    loop.segments.resize(1);
    auto body = makeSheetExtrusion(Frame3(),{loop},5.);
    const auto id = body.faces().front();
    auto &s = body.face(id).surface;
    const auto base = toBSplineSurface(*s,{0,1},{0,5});
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (int i=0; i<4; ++i) for (int j=0; j<3; ++j) {
        auto p = base.pole(i,0);
        p[2] = 2.5*j;
        if ((i==1 || i==2) && j==1) p[1] -= 2.;
        poles.push_back(p);
        weights.push_back(base.weight(i,0));
    }
    s = std::make_shared<BSplineSurface>(3,2,base.uKnots(),std::vector<double>{0,0,0,5,5,5},4,3,poles,weights);
    FK_CHECK(checkBody(body,{true,true}).empty());
    const auto out = draftFaces(body,{id},{0,0,2.5},{0,0,1},.08);
    checkProfileDraft(out);
    for (double t : {.1,.3,.5,.75,.9}) {
        FK_CHECK(distance(out.face(id).surface->point(t,0.),s->point(t,2.5))<linearResolution());
        FK_CHECK_NEAR(out.face(id).surface->normal(t,1.).z(),std::sin(.08),1e-6);
    }
}

FK_TEST(DraftCompositeSplineSolid) {
    const Frame3 frame({12,-7,31},{1,1,1},{1,-1,0});
    ProfileLoop loop{{draftSpline({{-6,0},{-6,-6},{6,-6},{6,0}},false),
                      draftSpline({{6,0},{6,6},{-6,6},{-6,0}},true)}};
    const auto body = makeExtrusion(frame,{loop,{}},5.);
    std::vector<FaceId> sides;
    for (auto f : body.faces())
        if (body.face(f).surface->type()==SurfaceType::Extrusion) sides.push_back(f);
    FK_CHECK(sides.size()==2);
    const auto out = draftFaces(body,sides,frame.origin(),frame.zDir(),.05);
    checkProfileDraft(out);
    FK_CHECK(massProperties(out).volume<massProperties(body).volume);
}

FK_TEST(DraftMixedHole) {
    auto circle = std::make_shared<Circle<2>>(Vec2{5,4},Vec2{1,0},Vec2{0,-1},1.);
    const ProfileLoop hole{{{circle,{0.,kTwoPi}}}};
    const auto body = makeExtrusion(Frame3(),{mixedDraftLoop(true),{hole}},3.);
    std::vector<FaceId> sides;
    FaceId inner;
    for (auto f : body.faces()) {
        const auto &s = *body.face(f).surface;
        if (s.type()==SurfaceType::Cylinder) inner=f;
        if (s.type()!=SurfaceType::Plane || std::abs(s.normal(0,0).z())<.1) sides.push_back(f);
    }
    FK_CHECK(inner.valid());
    const auto out = draftFaces(body,sides,{},{0,0,1},.05);
    checkProfileDraft(out);
    auto point = out.face(inner).surface->point(.3,3.);
    FK_CHECK_NEAR(distance(point,Vec3{5,4,3}),1.+3.*std::tan(.05),linearResolution());
}

FK_TEST(DraftTrimmedNurbsHole) {
    // Bordo obliquo, foro circolare in UV e sezione z=2 non isoparametrica.
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (int i=0;i<3;++i) for (int j=0;j<3;++j) {
        poles.push_back({5.*i,(i==1 ? -2. : 0.)+(j==1 ? .5 : 0.),2.5*j+.5*i});
        weights.push_back(i==1 ? .85 : 1.);
    }
    const std::vector<double> knots{0,0,0,1,1,1};
    auto s = std::make_shared<BSplineSurface>(2,2,knots,knots,3,3,poles,weights);
    std::vector<Vec3> vertices;
    std::vector<Body::BuildEdge> edges;
    Body::BuildFace face{s,true,{{},{}}};
    const auto at = [&](Vec2 uv) { return s->point(uv.x(),uv.y()); };
    const auto add = [&](int a,int b,CurvePtr<2> path,Interval r,int loop) {
        auto edge = fitCurve([&](double t){return at(path->point(t));},r,path->breakpoints(r),linearResolution()*.1);
        face.loops[loop].push_back({int(edges.size()),true,path,linearResolution()*.1});
        edges.push_back({a,b,edge,r});
    };
    const std::vector<Vec2> polygon{{.05,.05},{.95,.15},{.85,.9},{.1,.95}};
    for (int i=0;i<4;++i) {
        vertices.push_back(at(polygon[i]));
        auto line = draftLine(polygon[i],polygon[(i+1)%4]);
        add(i,(i+1)%4,line.curve,line.range,0);
    }
    auto circle = std::make_shared<Circle<2>>(Vec2{.5,.5},Vec2{1,0},Vec2{0,-1},.14);
    vertices.push_back(at(circle->point(0.)));
    add(4,4,circle,{0.,kTwoPi},1);
    auto body = Body::buildSheet(vertices,edges,{face});
    FK_CHECK(checkBody(body,{true,true}).empty());
    for (double angle : {.08,-.08}) {
        const auto out = draftFaces(body,body.faces(),{0,0,2},{0,0,1},angle);
        checkProfileDraft(out);
        const auto &result = out.face(out.faces().front());
        FK_CHECK(result.loops.size()==2);
        for (double u : {.2,.4,.7}) {
            const double v = (2.-s->point(u,0.).z())/5.;
            FK_CHECK(distance(s->point(u,v),result.surface->point(u,v))<linearResolution());
            FK_CHECK_NEAR(result.surface->normal(u,.75).z(),std::sin(angle),1e-6);
        }
        for (auto v : out.vertices())
            FK_CHECK_NEAR(out.vertex(v).point.z(),body.vertex(v).point.z(),linearResolution());
    }
}

FK_TEST(DraftChamferTopology) {
    // Il piccolo smusso finisce prima della base alta. Con il piano
    // neutro sotto al pezzo lo stesso smusso scompare completamente.
    ProfileLoop polygon{{draftLine({0,0},{10,0}),draftLine({10,0},{10,9}),
                         draftLine({10,9},{9,10}),draftLine({9,10},{0,10}),draftLine({0,10},{0,0})}};
    auto body = makeExtrusion(Frame3(),{polygon,{}},5.);
    FaceId bevel;
    for (auto f : sides(body)) {
        const auto n = body.face(f).surface->normal(0,0);
        if (std::abs(n.x()*n.y())>.4) bevel = f;
    }
    FK_CHECK(bevel.valid());
    for (double z : {0.,-5.}) {
        BodyHistory history;
        auto out = draftFaces(body,sides(body),{0,0,z},{0,0,1},std::atan(.4),&history);
        checkProfileDraft(out);
        FK_CHECK(out.faces().size()==(z==0. ? 7u : 6u));
        FK_CHECK(history.deleted(EntityKind::Face,0,bevel.index)==(z<0.));
        bool generated = false;
        for (auto edge : out.edges()) {
            FK_CHECK(history.isDeclared(EntityKind::Edge,edge.index));
            generated |= history.origins(EntityKind::Edge,edge.index).front().relation==HistoryRelation::Generated;
        }
        FK_CHECK(generated);
        const double a = 10.+.8*z, b = a-4.;
        const double lost = z==0. ? 1./(6.*.4*(2.-std::sqrt(2.))) : 0.;
        FK_CHECK_NEAR(massProperties(out).volume,5.*(a*a+a*b+b*b)/3.-lost,1e-6);
    }
}

FK_TEST(DraftMixedChamferTopology) {
    ProfileLoop polygon{{draftSpline({{0,0},{3,-1},{7,-1},{10,0}},true),draftLine({10,0},{10,9}),
                         draftLine({10,9},{9,10}),draftLine({9,10},{0,10}),draftLine({0,10},{0,0})}};
    auto body = makeExtrusion(Frame3(),{polygon,{}},5.);
    std::vector<FaceId> selected;
    FaceId curved;
    for (auto f : body.faces()) {
        const auto &s = *body.face(f).surface;
        if (s.type()==SurfaceType::Extrusion) curved=f;
        if (s.type()!=SurfaceType::Plane || std::abs(s.normal(0,0).z())<.1) selected.push_back(f);
    }
    BodyHistory history;
    const auto out = draftFaces(body,selected,{},{0,0,1},std::atan(.4),&history);
    checkProfileDraft(out);
    const auto ids = history.descendants(EntityKind::Face,0,curved.index);
    FK_CHECK(ids.size()==1);
    const auto &s = *out.face(FaceId(ids.at(0))).surface;
    FK_CHECK(s.type()==SurfaceType::BSpline);
    FK_CHECK_NEAR(std::abs(s.normal(.5,3.).z()),std::sin(std::atan(.4)),1e-6);
    int transitions = 0;
    for (auto v : out.vertices()) {
        const double h = out.vertex(v).point.z();
        if (h>linearResolution() && h<5.-linearResolution()) {
            FK_CHECK_NEAR(h,1./(.4*(2.-std::sqrt(2.))),linearResolution());
            ++transitions;
        }
    }
    FK_CHECK(transitions==1);
    const auto noChamfer = draftFaces(body,selected,{0,0,-5},{0,0,1},std::atan(.4));
    checkProfileDraft(noChamfer);
    FK_CHECK(noChamfer.faces().size()==6);
    FK_CHECK_THROWS(draftFaces(body,selected,{},{0,0,1},1.4));
    FK_CHECK(massProperties(out).volume<massProperties(body).volume);
}

FK_TEST(DraftArcAutomaticChain) {
    auto arc = std::make_shared<Circle<2>>(Vec2{8,2},Vec2{1,0},Vec2{0,1},2.);
    ProfileLoop loop{{draftLine({0,0},{8,0}),{arc,{-kHalfPi,0.}},draftLine({10,2},{10,8}),
                      draftLine({10,8},{0,8}),draftLine({0,8},{0,0})}};
    auto body = makeExtrusion(Frame3(),{loop,{}},4.);
    FaceId side;
    for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Cylinder) side=f;
    FK_CHECK(side.valid());
    const auto out = draftFaces(body,{side},{},{0,0,1},.05);
    checkProfileDraft(out);
    int inclined = 0;
    for (auto f : out.faces()) {
        const auto &s = *out.face(f).surface;
        if (s.type()==SurfaceType::Plane && std::abs(std::abs(s.normal(0,0).z())-std::sin(.05))<1e-8) ++inclined;
    }
    FK_CHECK(inclined==2);
    // Partendo da una parete piana deve attraversare l'arco e raggiungere l'altra.
    for (auto f : body.faces()) {
        const auto &wall = *body.face(f).surface;
        if (wall.type()!=SurfaceType::Plane) continue;
        const auto &frame = static_cast<const Plane &>(wall).frame();
        if (std::abs(frame.zDir().y())<.99 || std::abs(frame.origin().y())>linearResolution()) continue;
        const auto byLine = draftFaces(body,{f},{},{0,0,1},.05);
        FK_CHECK_NEAR(massProperties(byLine).volume,massProperties(out).volume,1e-7);
        return;
    }
    FK_CHECK(false);
}

FK_TEST(DraftTrimmedExtrusion) {
    auto base = std::make_shared<BSplineCurve<3>>(2,std::vector<double>{0,0,0,1,1,1},
        std::vector<Vec3>{{0,0,0},{5,-2,0},{10,0,0}});
    auto support = std::make_shared<ExtrusionSurface>(base,Vec3{0,0,1});
    Body::BuildFace face{support,true,{{}}};
    std::vector<Vec3> vertices;
    std::vector<Body::BuildEdge> edges;
    const std::vector<Vec2> polygon{{.1,0},{.9,.8},{.75,4.},{.25,4.5}};
    for (int i=0;i<4;++i) {
        const auto line = draftLine(polygon[i],polygon[(i+1)%4]);
        auto onSurface = [&](double t) {
            const auto p = line.curve->point(t);
            return support->point(p.x(),p.y());
        };
        auto edge = fitCurve(onSurface,line.range,{},linearResolution()*.1);
        face.loops.front().push_back({i,true,line.curve,linearResolution()*.1});
        vertices.push_back(onSurface(0.));
        edges.push_back({i,(i+1)%4,edge,line.range});
    }
    const auto body = Body::buildSheet(vertices,edges,{face});
    FK_CHECK(checkBody(body,{true,true}).empty());
    const auto out = draftFaces(body,body.faces(),{0,0,2},{0,0,-1},.09);
    checkProfileDraft(out);
    const auto &s = *out.face(out.faces().front()).surface;
    FK_CHECK(distance(s.point(.5,2.),support->point(.5,2.))<linearResolution());
    FK_CHECK_NEAR(s.normal(.5,3.).z(),-std::sin(.09),1e-6);
    FK_CHECK_THROWS(draftFaces(body,body.faces(),{},{1,0,0},.09));
}

FK_TEST(DraftTwoNeutralBranches) {
    ProfileLoop chain{{draftSpline({{-3,-1},{-1,2},{1,2},{3,-1}},true)}};
    const auto body=makeSheetExtrusion(Frame3(),{chain},4.);
    const auto source=body.faces().front();
    BodyHistory history;
    const auto result=draftFaces(body,{source},{},{0,1,0},-.4,&history);
    checkProfileDraft(result);
    FK_CHECK(result.faces().size()==2);
    FK_CHECK(result.edges().size()==7);
    FK_CHECK(history.evolution(EntityKind::Face,0,source.index)==Evolution::Split);
    for (auto f : result.faces()) {
        const auto &face=result.face(f);
        FK_CHECK_NEAR(face.surface->normal(1.,.4).y()*(face.sense ? 1. : -1.),std::sin(-.4),1e-6);
    }
    FK_CHECK_THROWS(draftFaces(body,{source},{},{0,1,0},.4));
}

FK_TEST(DraftCurvedNeutralBranches) {
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (int i=0;i<3;++i) {
        const double r=6.+2.*i, z=i==1 ? 3. : -1.;
        poles.insert(poles.end(),{{r,0,z},{r,r,z},{0,r,z}});
        weights.insert(weights.end(),{1.,std::sqrt(.5),1.});
    }
    const std::vector<double> knots{0,0,0,1,1,1};
    auto s=std::make_shared<BSplineSurface>(2,2,knots,knots,3,3,poles,weights);
    std::vector<Vec3> vertices{s->point(0,0),s->point(1,0),s->point(1,1),s->point(0,1)};
    std::vector<Body::BuildEdge> edges{{0,1,s->vIso(0),{0,1}},{1,2,s->uIso(1),{0,1}},
                                       {3,2,s->vIso(1),{0,1}},{0,3,s->uIso(0),{0,1}}};
    Body::BuildFace face{s,true,{{{0,true,draftLine({0,0},{1,0}).curve},{1,true,draftLine({1,0},{1,1}).curve},
                                  {2,false,draftLine({0,1},{1,1}).curve},{3,false,draftLine({0,0},{0,1}).curve}}}};
    auto body=Body::buildSheet(vertices,edges,{face});
    FK_CHECK(checkBody(body,{true,true}).empty());
    const auto result=draftFaces(body,body.faces(),{},{0,0,1},.5);
    checkProfileDraft(result);
    FK_CHECK(result.faces().size()==2);
    for (auto f : result.faces()) {
        const auto &patch=result.face(f);
        for (double t : {.1,.45,.9}) {
            const auto &surface=*patch.surface;
            const auto roots=planeRoots(*surface.uIso(t),{0,1},Vec3{0,0,1},0.,linearResolution());
            FK_CHECK(roots.parameters.size()==1);
            FK_CHECK_NEAR(std::abs(norm(surface.point(t,roots.parameters.at(0)))-8.),std::sqrt(2.),linearResolution());
            FK_CHECK_NEAR(surface.normal(t,.4).z()*(patch.sense ? 1. : -1.),std::sin(.5),1e-6);
        }
    }
}

FK_TEST(DraftConcaveBridge) {
    const std::vector<Vec2> polygon{{0,0},{8,0},{8,3},{14,3},{14,0},{22,0},
                                    {22,8},{14,8},{14,5},{8,5},{8,8},{0,8}};
    const auto body=makePrism(Frame3(),polygon,{},5.);
    for (double sign : {1.,-1.}) {
        BodyHistory history;
        const auto out=draftFaces(body,sides(body),{0,0,sign>0 ? 0. : 5.},{0,0,sign},std::atan(.4),&history);
        checkProfileDraft(out);
        FK_CHECK(!out.isSheet() && out.shells().size()==1);
        FK_CHECK_NEAR(massProperties(out).volume,390.,1e-6);
        for (auto f : body.faces()) {
            const auto &face=body.face(f);
            const auto n=face.surface->normal(0,0)*(face.sense ? 1. : -1.);
            if (sign*n.z()>.99) FK_CHECK(history.descendants(EntityKind::Face,0,f.index).size()==2);
        }
    }
}

FK_TEST(DraftConcaveVertexSplit) {
    const auto body=makePrism(Frame3(),{{0,0},{20,0},{20,10},{12,10},{10,3},{8,10},{0,10}},{},5.);
    FaceId side;
    for (auto f : sides(body)) {
        const auto &face=body.face(f);
        const auto &plane=static_cast<const Plane &>(*face.surface);
        if (std::abs(plane.frame().origin().y())<linearResolution() && std::abs(plane.frame().zDir().y())>.99) side=f;
    }
    FK_CHECK(side.valid());
    BodyHistory history;
    const auto out=draftFaces(body,{side},{},{0,0,1},std::atan(.8),&history);
    checkProfileDraft(out);
    FK_CHECK(history.descendants(EntityKind::Face,0,side.index).size()==3);
    FK_CHECK_NEAR(massProperties(out).volume,730.+2./(21.*.8),1e-6);
}

FK_TEST(DraftConcaveNurbsSplit) {
    const std::vector<Vec2> polygon{{0,0},{8,0},{8,3},{14,3},{14,0},{22,0},
                                    {22,8},{14,8},{14,5},{8,5},{8,8},{0,8}};
    ProfileLoop loop;
    for (std::size_t i=0;i+1<polygon.size();++i)
        loop.segments.push_back(draftLine(polygon[i],polygon[i+1]));
    loop.segments.push_back(draftSpline({{0,8},{-1,6},{-1,2},{0,0}},true));
    auto body=makeExtrusion(Frame3(),{loop,{}},5.);
    std::vector<FaceId> selected;
    FaceId side;
    for (auto f : body.faces()) {
        const auto &s=*body.face(f).surface;
        if (s.type()==SurfaceType::Extrusion) side=f;
        if (s.type()!=SurfaceType::Plane || std::abs(s.normal(0,0).z())<.1) selected.push_back(f);
    }
    FK_CHECK(side.valid());
    BodyHistory history;
    const auto out=draftFaces(body,selected,{},{0,0,1},22.*kPi/180.,&history);
    checkProfileDraft(out);
    const auto ids=history.descendants(EntityKind::Face,0,side.index);
    FK_CHECK(ids.size()==2);
    for (int id : ids) {
        const auto &face=out.face(FaceId(id));
        FK_CHECK(face.surface->type()==SurfaceType::BSpline);
        FK_CHECK_NEAR(face.surface->normal(.5,2.5).z()*(face.sense ? 1. : -1.),std::sin(22.*kPi/180.),1e-6);
    }
    const auto smaller=draftFaces(body,selected,{},{0,0,1},std::atan(.4));
    checkProfileDraft(smaller);
    FK_CHECK(massProperties(smaller).volume>390.);
    const auto separate=draftFaces(body,selected,{0.,0.,-6.},{0,0,1},std::atan(.2),&history);
    checkProfileDraft(separate);
    FK_CHECK(separate.shells().size()==2);
    FK_CHECK(history.descendants(EntityKind::Face,0,side.index).size()==1);
    FK_CHECK(massProperties(out).volume<massProperties(smaller).volume);
}

FK_TEST(DraftThreeNeutralBranches) {
    // y(t) = 50 (t-.2)(t-.5)(t-.8). Le due creste cadono su lati opposti.
    ProfileLoop chain{{draftSpline({{-6,-4},{-2,7},{2,-7},{6,4}},false)}};
    const auto body=makeSheetExtrusion(Frame3(),{chain},4.);
    BodyHistory history;
    const auto out=draftFaces(body,body.faces(),{},{0,1,0},-std::atan(.5),&history);
    checkProfileDraft(out);
    FK_CHECK(out.faces().size()==3);
    const auto generated=history.generated(EntityKind::Edge,EntityKind::Face,0,body.faces().front().index);
    FK_CHECK(generated.size()==2);
    for (auto index : generated) {
        const auto &edge=out.edge(EdgeId(index));
        FK_CHECK(edge.forward.valid() && edge.backward.valid());
        FK_CHECK_NEAR(std::abs(edge.curve->point(edge.range.lo).y()),3.6,linearResolution());
    }
}

FK_TEST(DraftRotatedConcaveBridge) {
    const Frame3 frame({10,-17,31},{1,2,3},{0,1,0});
    const auto body=makePrism(frame,{{0,0},{8,0},{8,3},{14,3},{14,0},{22,0},
                                     {22,8},{14,8},{14,5},{8,5},{8,8},{0,8}},{},5.);
    std::vector<FaceId> selected;
    for (auto f : body.faces()) if (std::abs(dot(body.face(f).surface->normal(0,0),frame.zDir()))<.1) selected.push_back(f);
    const auto out=draftFaces(body,selected,frame.origin()+frame.zDir(),frame.zDir(),std::atan(.4));
    checkProfileDraft(out);
    FK_CHECK(out.shells().size()==1);
    // La sezione neutra interna deve conservare tutti i dodici vertici.
    for (auto v : body.vertices()) {
        auto p=frame.toLocal(body.vertex(v).point);
        p[2]=1.;
        bool found=false;
        for (auto u : out.vertices()) if (distance(out.vertex(u).point,frame.toGlobal(p))<linearResolution()) found=true;
        FK_CHECK(found);
    }
}

FK_TEST(DraftHoleOpensToOutside) {
    // Solo la parete x=0 avanza. Il primo foro diventa una rientranza,
    // il secondo resta chiuso e deve essere assegnato alla base giusta.
    const auto body=makePrism(Frame3(),{{0,0},{20,0},{20,12},{0,12}},
        {{{2,4},{2,8},{7,8},{7,4}},{{12,3},{12,6},{15,6},{15,3}}},5.);
    FaceId left;
    for (auto f : sides(body)) {
        const auto &s=static_cast<const Plane &>(*body.face(f).surface);
        if (std::abs(s.frame().zDir().x())>.99 && std::abs(s.frame().origin().x())<linearResolution()) left=f;
    }
    FK_CHECK(left.valid());
    for (double dir : {1.,-1.}) {
        BodyHistory history;
        auto out=draftFaces(body,{left},{0,0,dir>0 ? 0. : 5.},{0,0,dir},std::atan(.8),&history);
        checkProfileDraft(out);
        FK_CHECK_NEAR(massProperties(out).volume,945.,1e-6);
        FK_CHECK(history.descendants(EntityKind::Face,0,left.index).size()==3);
        for (auto f : out.faces()) {
            const auto &face=out.face(f);
            const double n=face.surface->normal(0,0).z()*(face.sense ? 1. : -1.);
            if (std::abs(n)>.99) FK_CHECK(face.loops.size()==(n*dir>0. ? 2u : 3u));
        }
    }
}

FK_TEST(DraftHoleSplitsCap) {
    auto body=makePrism(Frame3(),{{0,0},{20,0},{20,10},{0,10}},
                        {{{8,2},{8,8},{12,8},{12,2}}},4.);
    const auto out=draftFaces(body,sides(body),{},{0,0,1},std::atan(.5));
    checkProfileDraft(out);
    int caps=0;
    for (auto f : out.faces()) {
        const auto &face=out.face(f);
        if (face.surface->normal(0,0).z()*(face.sense ? 1. : -1.)>.99) ++caps;
    }
    FK_CHECK(caps==2);
}

FK_TEST(DraftCircularHoleContact) {
    const auto circle=std::make_shared<Circle<2>>(Vec2{4,5},Vec2{1,0},Vec2{0,-1},2.);
    ProfileLoop outer{{draftLine({0,0},{16,0}),draftLine({16,0},{16,10}),draftLine({16,10},{0,10}),draftLine({0,10},{0,0})}};
    auto body=makeExtrusion(Frame3(),{outer,{ProfileLoop{{{circle,{0.,kTwoPi}}}}}},5.);
    FaceId left,hole;
    for (auto f : body.faces()) {
        const auto &s=*body.face(f).surface;
        if (s.type()==SurfaceType::Cylinder) hole=f;
        if (s.type()==SurfaceType::Plane && std::abs(s.normal(0,0).x())>.99 &&
            std::abs(static_cast<const Plane &>(s).frame().origin().x())<linearResolution()) left=f;
    }
    FK_CHECK(left.valid() && hole.valid());
    BodyHistory history;
    const auto result=draftFaces(body,{left},{},{0,0,1},std::atan(.8),&history);
    checkProfileDraft(result);
    FK_CHECK(!history.deleted(EntityKind::Face,0,left.index));
    FK_CHECK(!history.deleted(EntityKind::Face,0,hole.index));
    // Il piano inclinato taglia a meta il cerchio sulla base alta.
    FK_CHECK_NEAR(massProperties(result).volume,700.-20.*kPi+16./(3.*.8),1e-5);
    std::vector<FaceId> all;
    for (auto id : body.faces()) {
        const auto &s=*body.face(id).surface;
        if (s.type()!=SurfaceType::Plane || std::abs(s.normal(0,0).z())<.1) all.push_back(id);
    }
    const auto both=draftFaces(body,all,{},{0,0,1},std::atan(.25),&history);
    checkProfileDraft(both);
    const auto ids=history.descendants(EntityKind::Face,0,hole.index);
    FK_CHECK(!ids.empty());
    for (auto id : ids) FK_CHECK(both.face(FaceId(id)).surface->type()==SurfaceType::Cone);
    FK_CHECK(!history.deleted(EntityKind::Face,0,left.index));
}

FK_TEST(DraftNurbsContact) {
    ProfileLoop loop{{draftLine({0,0},{18,0}),draftLine({18,0},{18,10}),draftLine({18,10},{12,10}),
        draftSpline({{12,10},{12,1},{6,1},{6,10}},true),draftLine({6,10},{0,10}),draftLine({0,10},{0,0})}};
    const auto body=makeExtrusion(Frame3(),{loop,{}},5.);
    FaceId side,curved;
    for (auto f : body.faces()) {
        const auto &s=*body.face(f).surface;
        if (s.type()==SurfaceType::Extrusion) curved=f;
        if (s.type()==SurfaceType::Plane && std::abs(s.normal(0,0).y())>.99 &&
            std::abs(static_cast<const Plane &>(s).frame().origin().y())<linearResolution()) side=f;
    }
    FK_CHECK(side.valid() && curved.valid());
    BodyHistory history;
    const auto result=draftFaces(body,{side},{},{0,0,1},std::atan(1.),&history);
    checkProfileDraft(result);
    int caps=0;
    for (auto f : result.faces()) {
        const auto &face=result.face(f);
        if (face.surface->type()==SurfaceType::Plane && face.surface->normal(0,0).z()*(face.sense ? 1. : -1.)>.99) ++caps;
    }
    FK_CHECK(caps==2);
    FK_CHECK(!history.deleted(EntityKind::Face,0,curved.index));
    FK_CHECK(!history.deleted(EntityKind::Face,0,side.index));
}

FK_TEST(DraftVariableBranches) {
    // y=0 interseca la parabola in u=.25 e .75. Il bordo obliquo
    // passa da u=.05 a .35 e lascia fuori la prima traccia alla fine.
    auto base=std::make_shared<BSplineCurve<3>>(2,std::vector<double>{0,0,0,1,1,1},
        std::vector<Vec3>{{-4,-3,0},{0,5,0},{4,-3,0}});
    auto support=std::make_shared<ExtrusionSurface>(base,Vec3{0,0,1});
    for (bool nurbs : {false,true}) for (bool reverse : {false,true}) {
        Body::BuildFace face{support,true,{{}}};
        std::vector<Vec3> vertices;
        std::vector<Body::BuildEdge> edges;
        const std::vector<Vec2> polygon{{reverse ? .35 : .05,0},{1,0},{1,5},{reverse ? .05 : .35,5}};
        for (int i=0;i<4;++i) {
            const auto path=draftLine(polygon[i],polygon[(i+1)%4]);
            const auto onSurface=[&](double t) {
                const auto p=path.curve->point(t);
                return support->point(p.x(),p.y());
            };
            auto edge=fitCurve(onSurface,path.range,{},linearResolution()*.1);
            vertices.push_back(onSurface(0.));
            edges.push_back({i,(i+1)%4,edge,path.range});
            face.loops.front().push_back({i,true,path.curve,linearResolution()*.1});
        }
        if (nurbs) face.surface=std::make_shared<BSplineSurface>(toBSplineSurface(*support,{0,1},{0,5}));
        const auto body=Body::buildSheet(vertices,edges,{face});
        FK_CHECK(checkBody(body,{true,true}).empty());
        BodyHistory history;
        auto result=draftFaces(body,body.faces(),{},{0,1,0},-std::atan(.5),&history);
        checkProfileDraft(result);
        FK_CHECK(result.faces().size()==2);
        for (double t : {.1,4.9}) {
            int visible=0;
            for (auto f : result.faces()) {
                auto curve=result.face(f).surface->uIso(t);
                const auto roots=planeRoots(*curve,{0.,1.},Vec3{0,1,0},0.,linearResolution());
                visible+=int(roots.parameters.size());
                for (auto r : roots.parameters) FK_CHECK_NEAR(std::abs(curve->point(r).x()),2.,linearResolution());
            }
            FK_CHECK(visible==((t<2.5)!=reverse ? 2 : 1));
        }
    }
}

FK_TEST(DraftRoundHolesMeet) {
    ProfileLoop outer{{draftLine({0,0},{22,0}),draftLine({22,0},{22,14}),draftLine({22,14},{0,14}),draftLine({0,14},{0,0})}};
    const auto hole=[](double x) {
        auto circle=std::make_shared<Circle<2>>(Vec2{x,7},Vec2{1,0},Vec2{0,-1},2.);
        return ProfileLoop{{{circle,{0.,kTwoPi}}}};
    };
    const auto body=makeExtrusion(Frame3(),{outer,{hole(8.),hole(14.)}},5.);
    std::vector<FaceId> selected;
    for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Cylinder) selected.push_back(f);
    FK_CHECK(selected.size()==2);
    BodyHistory history;
    const auto result=draftFaces(body,selected,{},{0,0,1},std::atan(.25),&history);
    checkProfileDraft(result);
    for (auto f : selected) FK_CHECK(!history.deleted(EntityKind::Face,0,f.index));
    for (auto f : result.faces()) {
        const auto &face=result.face(f);
        if (face.surface->type()!=SurfaceType::Plane) continue;
        const double n=face.surface->normal(0,0).z()*(face.sense ? 1. : -1.);
        if (std::abs(n)>.99) FK_CHECK(face.loops.size()==(n>0. ? 2u : 3u));
    }
}

FK_TEST(DraftSeparatedSolids) {
    const auto body=makePrism(Frame3(),{{0,0},{8,0},{8,3},{14,3},{14,0},{22,0},
                                     {22,8},{14,8},{14,5},{8,5},{8,8},{0,8}},{},4.);
    for (double sign : {1.,-1.}) {
        BodyHistory history;
        auto out=draftFaces(body,sides(body),{0,0,sign>0 ? -6. : 10.},{0,0,sign},std::atan(.2),&history);
        checkProfileDraft(out);
        FK_CHECK(out.shells().size()==2);
        FK_CHECK(out.regions().size()==3);
        FK_CHECK_NEAR(massProperties(out).volume,8.*(5.6*5.6+5.6*4.+16.)/3.,1e-6);
        for (auto f : out.faces()) FK_CHECK(!history.origins(EntityKind::Face,f.index).empty());
        auto restored=readBodyBinary(writeBodyBinary(out));
        FK_CHECK(restored.regions().size()==3);
        for (auto shell : restored.shells()) {
            auto part=closedFacesAsSolid(restored,restored.shell(shell).faces);
            FK_CHECK_NEAR(massProperties(part).volume,.5*massProperties(out).volume,1e-6);
        }
    }
}

FK_TEST(DraftMovingSplineContact) {
    ProfileLoop loop{{draftSpline({{-8,-4},{-4,0},{4,0},{8,-4}},false),draftLine({8,-4},{8,4}),
                      draftSpline({{8,4},{4,0},{-4,0},{-8,4}},true),draftLine({-8,4},{-8,-4})}};
    auto body=makeExtrusion(Frame3(),{loop,{}},5.);
    std::vector<FaceId> selected;
    for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Extrusion) selected.push_back(f);
    for (double sign : {1.,-1.}) {
        BodyHistory history;
        auto out=draftFaces(body,selected,{0,0,sign>0 ? 0. : 5.},{0,0,sign},std::atan(.3),&history);
        checkProfileDraft(out);
        FK_CHECK(out.faces().size()==7);
        for (auto f : out.faces()) FK_CHECK(!history.origins(EntityKind::Face,f.index).empty());
        int seams=0;
        for (auto id : out.edges()) {
            const auto &e=out.edge(id);
            auto a=out.finFace(e.forward),b=out.finFace(out.otherFin(e.forward));
            if (out.face(a).surface->type()!=SurfaceType::BSpline || out.face(b).surface->type()!=SurfaceType::BSpline) continue;
            ++seams;
            for (auto fin : {e.forward,out.otherFin(e.forward)}) {
                const auto &face=out.face(out.finFace(fin));
                for (double t : {.1,.3,.5,.7,.9}) {
                    const auto uv=out.fin(fin).pcurve->point(t);
                    const auto n=face.surface->normal(uv.x(),uv.y());
                    FK_CHECK_NEAR(sign*(face.sense ? 1. : -1.)*n.z(),std::sin(std::atan(.3)),1.e-6);
                    FK_CHECK(distance(e.curve->point(t),face.surface->point(uv.x(),uv.y()))<=linearResolution());
                }
            }
            const double z=e.curve->point(.5*(e.range.lo+e.range.hi)).z();
            FK_CHECK(z>0. && z<5.);
        }
        FK_CHECK(seams==1);
    }
}

namespace {
Body draftPatch(const std::shared_ptr<BSplineSurface> &s) {
    std::vector<Vec3> vertices{s->point(0,0),s->point(1,0),s->point(1,1),s->point(0,1)};
    std::vector<Body::BuildEdge> edges{{0,1,s->vIso(0),{0,1}},{1,2,s->uIso(1),{0,1}},
                                       {3,2,s->vIso(1),{0,1}},{0,3,s->uIso(0),{0,1}}};
    Body::BuildFace face{s,true,{{{0,true,draftLine({0,0},{1,0}).curve},{1,true,draftLine({1,0},{1,1}).curve},
                                  {2,false,draftLine({0,1},{1,1}).curve},{3,false,draftLine({0,0},{0,1}).curve}}}};
    return Body::buildSheet(vertices,edges,{face});
}
}

FK_TEST(DraftNeutralSaddle) {
    const std::vector<double> k{0,0,1,1};
    for (double width : {2.,4.,5.}) {
        const auto weights=width==5. ? std::vector<double>{1.,2.,3.,6.} : std::vector<double>{};
        auto body=draftPatch(std::make_shared<BSplineSurface>(1,1,k,k,2,2,
            std::vector<Vec3>{{-width,-2,1},{-width,2,-1},{width,-2,-1},{width,2,1}},weights));
        for (double sign : {1.,-1.}) {
            BodyHistory history;
            auto out=draftFaces(body,body.faces(),{},{0,0,sign},sign*.4,&history);
            checkProfileDraft(out);
            FK_CHECK(out.faces().size()==8);
            int neutral=0;
            for (auto v : out.vertices()) if (std::abs(out.vertex(v).point.z())<linearResolution()) ++neutral;
            FK_CHECK(neutral==5);
            for (auto f : out.faces()) {
                FK_CHECK_NEAR(out.face(f).surface->normal(0,0).z(),std::sin(.4),1.e-9);
                FK_CHECK(!history.origins(EntityKind::Face,f.index).empty());
            }
        }
    }
}

FK_TEST(DraftNeutralTurn) {
    const std::vector<double> k{0,0,1,1},q{0,0,0,1,1,1};
    auto s=std::make_shared<BSplineSurface>(2,1,q,k,3,2,
        std::vector<Vec3>{{-4,0,.2},{-4,4,3.2},{0,0,-1.8},{0,4,1.2},{4,0,.2},{4,4,3.2}});
    auto body=draftPatch(s);
    auto out=draftFaces(body,body.faces(),{},{0,0,1},.4);
    checkProfileDraft(out);
    auto &wall=*out.face(out.faces().front()).surface;
    for (double t : {.1,.3,.5,.7,.9}) {
        const double v=-s->point(t,0).z()/3.;
        FK_CHECK(distance(wall.point(t,v),s->point(t,v))<=linearResolution());
        FK_CHECK_NEAR(wall.normal(t,v).z(),std::sin(.4),1.e-6);
    }
}

FK_TEST(DraftDoubleSplineContact) {
    const auto side=[](double sign) -> ProfileSegment {
        const std::vector<double> knots{0,0,0,0,0,1,1,1,1,1};
        const std::vector<Vec2> poles{{-10,-2.125},{-5,.875},{0,-83./24.},{5,.875},{10,-2.125}};
        auto oriented=poles;
        for (auto &point : oriented) point=sign*point;
        return {std::make_shared<BSplineCurve<2>>(4,knots,oriented),{0,1}};
    };
    ProfileLoop loop{{side(1),draftLine({10,-2.125},{10,2.125}),side(-1),draftLine({-10,2.125},{-10,-2.125})}};
    auto body=makeExtrusion(Frame3(),{loop,{}},5.);
    std::vector<FaceId> selected;
    for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Extrusion) selected.push_back(f);
    BodyHistory history;
    auto out=draftFaces(body,selected,{},{0,0,1},std::atan(.212),&history);
    checkProfileDraft(out);
    FK_CHECK(out.faces().size()==8);
    for (auto f : out.faces()) FK_CHECK(!history.origins(EntityKind::Face,f.index).empty());
    const auto touch=draftFaces(body,selected,{},{0.,0.,1.},std::atan(.2));
    checkProfileDraft(touch);
    FK_CHECK(touch.faces().size()==8);
    FK_CHECK(touch.vertices().size()==10);
    const auto three=draftFaces(body,selected,{0.,0.,-52.},{0.,0.,1.},std::atan(.0195),&history);
    checkProfileDraft(three);
    FK_CHECK(three.shells().size()==3);
    for (auto f : selected) FK_CHECK(history.descendants(EntityKind::Face,0,f.index).size()==3);
}

FK_TEST(DraftNeutralNetwork) {
    const std::vector<double> knots{0,0,0,1,1,1};
    for (bool tangent : {false,true}) {
        std::vector<Vec3> poles;
        std::vector<double> weights;
        const double a[]={3.,-5.,3.},b[]={1.,-1.,1.};
        for (int i=0;i<3;++i) for (int j=0;j<3;++j) {
            poles.push_back({6.*(i-1),4.*(j-1),tangent ? b[i] : a[i]*a[j]});
            weights.push_back(tangent ? 1. : (i==1 ? .9 : 1.)*(j==1 ? 1.1 : 1.));
        }
        auto s=std::make_shared<BSplineSurface>(2,2,knots,knots,3,3,poles,weights);
        auto body=draftPatch(s);
        BodyHistory history;
        auto out=draftFaces(body,body.faces(),{},{0,0,1},.4,&history);
        checkProfileDraft(out);
        FK_CHECK(out.faces().size()==(tangent ? 2 : 24));
        int neutral=0;
        for (auto v : out.vertices()) {
            if (std::abs(out.vertex(v).point.z())<linearResolution()) ++neutral;
            FK_CHECK(!history.origins(EntityKind::Vertex,v.index).empty());
        }
        FK_CHECK(neutral==(tangent ? 2 : 12));
        for (auto f : out.faces()) FK_CHECK_NEAR(out.face(f).surface->normal(0,0).z(),std::sin(.4),1.e-9);
    }
}

FK_TEST(DraftSplineCapTouch) {
    ProfileLoop loop{{draftSpline({{-8,-4},{-4,0},{4,0},{8,-4}},false),draftLine({8,-4},{8,4}),
                      draftSpline({{8,4},{4,0},{-4,0},{-8,4}},false),draftLine({-8,4},{-8,-4})}};
    auto body=makeExtrusion(Frame3(),{loop,{}},5.);
    std::vector<FaceId> selected;
    for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Extrusion) selected.push_back(f);
    auto out=draftFaces(body,selected,{},{0,0,1},std::atan(.2));
    checkProfileDraft(out);
    FK_CHECK(out.faces().size()==7);
    FK_CHECK(out.vertices().size()==9);
    for (double sign : {-1.,1.}) {
        BodyHistory history;
        auto split=draftFaces(body,selected,{0.,0.,sign>0 ? -6. : 11.},{0.,0.,sign},std::atan(.2),&history);
        checkProfileDraft(split);
        FK_CHECK(split.shells().size()==2);
        FK_CHECK(split.regions().size()==3);
        for (auto f : selected) FK_CHECK(history.descendants(EntityKind::Face,0,f.index).size()==2);
    }
}

FK_TEST(DraftSplineCapBores) {
    ProfileLoop loop{{draftSpline({{-8,-4},{-4,0},{4,0},{8,-4}},false),draftLine({8,-4},{8,4}),
                      draftSpline({{8,4},{4,0},{-4,0},{-8,4}},false),draftLine({-8,4},{-8,-4})}};
    ProfileRegion profile{loop,{}};
    for (double x : {-6.,6.}) {
        auto c=std::make_shared<Circle<2>>(Vec2{x,0},Vec2{1,0},Vec2{0,-1},.3);
        profile.holes.push_back(ProfileLoop{{{c,{0.,kTwoPi}}}});
    }
    auto body=makeExtrusion(Frame3(),profile,5.);
    std::vector<FaceId> selected;
    for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Extrusion) selected.push_back(f);
    auto out=draftFaces(body,selected,{},{0,0,1},std::atan(.3));
    checkProfileDraft(out);
    int caps=0;
    for (auto f : out.faces()) {
        const auto &face=out.face(f);
        if (face.surface->type()==SurfaceType::Plane && face.loops.size()==2) ++caps;
    }
    FK_CHECK(caps==2);
}

FK_TEST(DraftObliqueNeutralNetwork) {
    const std::vector<double> knots{0,0,0,1,1,1};
    for (double scale : {1.,.5}) {
        // h=x²-scale*y², con x,y in [-1,1].
        const double a[]={1.,-1.,1.};
        std::vector<Vec3> poles;
        for (int i=0;i<3;++i) for (int j=0;j<3;++j)
            poles.push_back({4.*(i-1),3.*(j-1),a[i]-scale*a[j]});
        auto s=std::make_shared<BSplineSurface>(2,2,knots,knots,3,3,poles);
        auto body=draftPatch(s);
        auto out=draftFaces(body,body.faces(),{},{0,0,1},.4);
        checkProfileDraft(out);
        FK_CHECK(out.faces().size()==8);
        int neutral=0;
        for (auto v : out.vertices()) {
            const auto p=out.vertex(v).point;
            if (std::abs(p.z())>linearResolution()) continue;
            FK_CHECK_NEAR(p.x()*p.x()/16.,scale*p.y()*p.y()/9.,linearResolution());
            ++neutral;
        }
        FK_CHECK(neutral==5);
    }
}

FK_TEST(DraftExtrusionNeutralTouch) {
    ProfileLoop chain{{draftSpline({{-3,3},{-1,-1},{1,-1},{3,3}},false)}};
    auto body=makeSheetExtrusion(Frame3(),{chain},4.);
    auto out=draftFaces(body,body.faces(),{},{0,1,0},-.4);
    checkProfileDraft(out);
    FK_CHECK(out.faces().size()==2);
}

FK_TEST(DraftUnequalNecks) {
    for (double tilt : {-.12,.12}) {
        const auto side=[&](double sign) -> ProfileSegment {
            const std::vector<double> knots{0,0,0,0,0,1,1,1,1,1};
            std::vector<Vec2> poles{{-10,-2.125},{-5,.875},{0,-83./24.},{5,.875},{10,-2.125}};
            for (auto &p : poles) p=Vec2{sign*p.x(),sign*(p.y()+sign*tilt*p.x()/20.)};
            return {std::make_shared<BSplineCurve<2>>(4,knots,poles),{0,1}};
        };
        auto a=side(1),b=side(-1);
        ProfileLoop loop{{a,draftLine(a.end(),b.start()),b,draftLine(b.end(),a.start())}};
        auto body=makeExtrusion(Frame3(),{loop,{}},5.);
        std::vector<FaceId> selected;
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Extrusion) selected.push_back(f);
        for (double sign : {1.,-1.}) {
            auto out=draftFaces(body,selected,{0.,0.,sign>0 ? -62.5 : 67.5},{0.,0.,sign},std::atan(.016));
            checkProfileDraft(out);
            FK_CHECK(out.shells().size()==2);
            FK_CHECK(out.faces().size()==11);
        }
    }
}

FK_TEST(DraftParallelNeutralTouches) {
    // y=(4t-1)^2*(4t-3)^2, due radici doppie a 1/4 e 3/4.
    const std::vector<double> knots{0,0,0,0,0,1,1,1,1,1};
    const std::vector<Vec2> poles{{-8,9},{-4,-15},{0,59./3.},{4,-15},{8,9}};
    ProfileLoop chain{{{std::make_shared<BSplineCurve<2>>(4,knots,poles),{0,1}}}};
    auto body=makeSheetExtrusion(Frame3(),{chain},4.);
    auto out=draftFaces(body,body.faces(),{},{0,1,0},-.4);
    checkProfileDraft(out);
    FK_CHECK(out.faces().size()==4);
    int fixed=0;
    for (auto v : out.vertices()) {
        auto p=out.vertex(v).point;
        if (std::abs(p.y())>linearResolution()) continue;
        FK_CHECK_NEAR(std::abs(p.x()),4.,linearResolution());
        ++fixed;
    }
    FK_CHECK(fixed==4);
    FK_CHECK_THROWS(draftFaces(body,body.faces(),{},{0,1,0},.4));
}

FK_TEST(DraftRotatedSplineThreshold) {
    ProfileLoop loop{{draftSpline({{-8,-4},{-4,0},{4,0},{8,-4}},false),draftLine({8,-4},{8,4}),
                      draftSpline({{8,4},{4,0},{-4,0},{-8,4}},false),draftLine({-8,4},{-8,-4})}};
    std::vector<double> reference;
    for (const auto &frame : {Frame3(),Frame3({10,-17,31},{1,2,3},{0,1,0})}) {
        auto body=makeExtrusion(frame,{loop,{}},5.);
        std::vector<FaceId> selected;
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Extrusion) selected.push_back(f);
        for (double sign : {1.,-1.}) {
            const auto origin=frame.origin()+(sign>0 ? 0. : 5.)*frame.zDir();
            double previous=1.e6;
            std::size_t index=0;
            for (double delta : {-1.e-2,-1.e-3,-1.e-4,-1.e-5,-1.e-6,0.,1.e-6,1.e-5,1.e-4,1.e-3,1.e-2}) {
                auto out=draftFaces(body,selected,origin,sign*frame.zDir(),std::atan((1.+delta)/5.));
                FK_CHECK(checkBody(out,{true,true}).empty());
                FK_CHECK(out.faces().size()==(delta<0. ? 6 : 7));
                const double volume=massProperties(out).volume;
                FK_CHECK(volume>0. && volume<previous);
                if (index==reference.size()) reference.push_back(volume);
                else FK_CHECK_NEAR(volume,reference.at(index),1.e-6);
                ++index;
                previous=volume;
            }
        }
    }
}

FK_TEST(DraftBoreThroughSplineRidge) {
    ProfileLoop loop{{draftSpline({{-8,-4},{-4,0},{4,0},{8,-4}},false),draftLine({8,-4},{8,4}),
                      draftSpline({{8,4},{4,0},{-4,0},{-8,4}},false),draftLine({-8,4},{-8,-4})}};
    for (double x : {0.,3.7}) {
        auto c=std::make_shared<Circle<2>>(Vec2{x,0},Vec2{1,0},Vec2{0,-1},.4);
        auto body=makeExtrusion(Frame3(),{loop,{ProfileLoop{{{c,{0.,kTwoPi}}}}}},5.);
        std::vector<FaceId> selected;
        FaceId bore;
        for (auto f : body.faces()) {
            if (body.face(f).surface->type()==SurfaceType::Extrusion) selected.push_back(f);
            if (body.face(f).surface->type()==SurfaceType::Cylinder) bore=f;
        }
        for (double sign : {1.,-1.}) {
            BodyHistory history;
            auto out=draftFaces(body,selected,{0.,0.,sign>0 ? 0. : 5.},{0.,0.,sign},std::atan(.3),&history);
            checkProfileDraft(out);
            FK_CHECK(!history.descendants(EntityKind::Face,0,bore.index).empty());
            FK_CHECK(out.faces().size()==8);
            for (auto f : out.faces()) FK_CHECK(!history.origins(EntityKind::Face,f.index).empty());
        }
    }
}

FK_TEST(DraftNestedProfiles) {
    ProfileLoop outer{{draftSpline({{-8,-4},{-4,0},{4,0},{8,-4}},false),draftLine({8,-4},{8,4}),
                       draftSpline({{8,4},{4,0},{-4,0},{-8,4}},true),draftLine({-8,4},{-8,-4})}};
    auto circle=[](double x,double r) {
        auto c=std::make_shared<Circle<2>>(Vec2{x,0},Vec2{1,0},Vec2{0,-1},r);
        return ProfileLoop{{{c,{0.,kTwoPi}}}};
    };
    ProfileLoop mixed{{draftLine({-.6,-.3},{-.6,.3}),draftSpline({{-.6,.3},{-.3,.5},{.3,.5},{.6,.3}},true),
                       draftLine({.6,.3},{.6,-.3}),draftLine({.6,-.3},{-.6,-.3})}};
    for (int mode : {0,1,2,3}) {
        ProfileRegion profile{outer,{mode==1 || mode==2 ? mixed : circle(0.,.4)}};
        if (mode==3) profile.holes={circle(-.6,.35),circle(.6,.35)};
        ExtrusionProvenance provenance;
        auto body=makeExtrusion(Frame3(),profile,5.,&provenance);
        std::vector<FaceId> selected;
        for (const auto &entry : provenance.faces) {
            if (entry.role!=ExtrusionFaceRole::Side || (mode==1 && entry.loop!=0)) continue;
            const auto f=entry.face;
            const auto &s=*body.face(f).surface;
            if (mode==3 && s.type()!=SurfaceType::Cylinder) continue;
            selected.push_back(f);
        }
        BodyHistory history;
        auto out=draftFaces(body,selected,{},{0.,0.,1.},std::atan(mode==1 ? .3 : mode==3 ? .07 : .12),&history);
        checkProfileDraft(out);
        FK_CHECK(out.shells().size()==1);
        for (auto f : out.faces()) FK_CHECK(!history.origins(EntityKind::Face,f.index).empty());
        int cones=0,openings=0;
        for (auto f : out.faces()) {
            const auto &face=out.face(f);
            if (face.surface->type()==SurfaceType::Cone) ++cones;
            if (face.surface->type()==SurfaceType::Plane && face.surface->normal(0,0).z()*(face.sense ? 1. : -1.)>.99)
                openings+=int(face.loops.size())-1;
        }
        if (mode==0 || mode==3) FK_CHECK(cones>=1);
        FK_CHECK(openings==(mode==3 ? 1 : 0));
    }
}

FK_TEST(DraftThreeObliqueLines) {
    // h=(x-c)(y²-x²/4). Le tre rette hanno un punto triplo oppure
    // tre intersezioni distinte che delimitano un triangolo interno.
    const std::vector<double> u{0,0,0,0,1,1,1,1},v{0,0,0,1,1,1};
    const double x[]={-1.,-1./3.,1./3.,1.},x2[]={1.,-1./3.,-1./3.,1.},x3[]={-1.,1.,-1.,1.};
    for (double c : {0.,.35}) {
        std::vector<Vec3> poles;
        for (int i=0;i<4;++i) for (int j=0;j<3;++j) {
            const double h=(x[i]-c)*(j==1 ? -1. : 1.)-.25*(x3[i]-c*x2[i]);
            poles.push_back({6.*x[i],4.*(j-1),h});
        }
        auto body=draftPatch(std::make_shared<BSplineSurface>(3,2,u,v,4,3,poles));
        BodyHistory history;
        auto out=draftFaces(body,body.faces(),{},{0,0,1},.4,&history);
        checkProfileDraft(out);
        int neutral=0;
        for (auto vertex : out.vertices()) {
            auto p=out.vertex(vertex).point;
            if (std::abs(p.z())>linearResolution()) continue;
            const auto a=p.x()/6.,b=p.y()/4.;
            FK_CHECK_NEAR((a-c)*(b*b-.25*a*a),0.,linearResolution());
            ++neutral;
        }
        FK_CHECK(neutral==(c==0. ? 7 : 9));
        FK_CHECK(out.faces().size()==(c==0. ? 12 : 18));
        for (auto f : out.faces()) {
            FK_CHECK_NEAR(out.face(f).surface->normal(0,0).z(),std::sin(.4),1.e-9);
            FK_CHECK(!history.origins(EntityKind::Face,f.index).empty());
        }
    }
}

FK_TEST(DraftCircularNeutralBowl) {
    const std::vector<double> knots{0,0,0,1,1,1};
    for (double sign : {1.,-1.}) {
        const double sq[]={1.,-1.,1.};
        std::vector<Vec3> poles;
        for (int i=0;i<3;++i) for (int j=0;j<3;++j)
            poles.push_back({4.*(i-1),3.*(j-1),sign*(16.*sq[i]+9.*sq[j]-4.)/8.});
        auto body=draftPatch(std::make_shared<BSplineSurface>(2,2,knots,knots,3,3,poles));
        BodyHistory history;
        auto out=draftFaces(body,body.faces(),{},{0,0,1},.4,&history);
        checkProfileDraft(out);
        const auto &face=out.face(out.faces().front());
        FK_CHECK(face.surface->type()==SurfaceType::Cone);
        for (double t : {0.,1.,2.,3.,4.,5.}) {
            auto p=face.surface->point(t,0.);
            FK_CHECK_NEAR(norm(p),2.,linearResolution());
            FK_CHECK_NEAR(p.z(),0.,linearResolution());
            FK_CHECK_NEAR(face.surface->normal(t,0.).z()*(face.sense ? 1. : -1.),std::sin(.4),1.e-9);
        }
        FK_CHECK_NEAR(faceArea(out,out.faces().front()),48./std::sin(.4),1.e-5);
        for (auto e : out.edges()) FK_CHECK(!history.origins(EntityKind::Edge,e.index).empty());
    }
}

FK_TEST(DraftRevolvedNurbs) {
    const Frame3 frame({10,-17,31},{1,2,3},{0,1,0});
    for (double sweep : {kTwoPi,kHalfPi,-1.5*kPi})
    for (bool rational : {false,true}) for (bool sheet : {false,true}) {
        auto meridian=draftSpline({{5,0},{6,2},{7,4},{5,6}},rational);
        ProfileLoop loop{{draftLine({2,0},{5,0}),meridian,draftLine({5,6},{2,6}),draftLine({2,6},{2,0})}};
        auto body=sheet ? makeSheetRevolution(frame,{ProfileLoop{{meridian}}},sweep)
                        : makeRevolution(frame,{loop,{}},sweep);
        std::vector<FaceId> selected;
        for (auto f : body.faces()) if (body.face(f).surface->type()!=SurfaceType::Plane) selected.push_back(f);
        const auto neutral=meridian.curve->point(.5);
        if (!sheet) FK_CHECK_THROWS(draftFaces(body,selected,frame.origin()+neutral.y()*frame.zDir(),
                                              frame.zDir(),std::atan(.85)));
        for (double sign : {1.,-1.}) {
            BodyHistory history;
            auto out=draftFaces(body,selected,frame.origin()+neutral.y()*frame.zDir(),
                                sign*frame.zDir(),std::atan(.15),&history);
            checkProfileDraft(out);
            FK_CHECK(out.isSheet()==sheet);
            for (auto f : selected) {
                const auto &face=out.face(f);
                FK_CHECK(face.surface->type()==SurfaceType::Cone);
                const auto &cone=static_cast<const ConicalSurface &>(*face.surface);
                FK_CHECK_NEAR(cone.referenceRadius(),face.sense ? neutral.x() : 2.,linearResolution());
                FK_CHECK_NEAR(dot(cone.normal(0,0),sign*frame.zDir())*(face.sense ? 1. : -1.),std::sin(std::atan(.15)),1.e-9);
                FK_CHECK(history.descendants(EntityKind::Face,0,f.index).size()==1);
            }
        }
    }
}

FK_TEST(DraftRevolvedBranches) {
    for (double sweep : {kTwoPi,kHalfPi,-1.5*kPi}) for (bool sheet : {true,false}) {
        auto meridian=draftSpline({{3,-1},{5,2},{7,2},{9,-1}},true);
        ProfileLoop loop{{meridian,draftLine({9,-1},{3,-1})}};
        auto body=sheet ? makeSheetRevolution(Frame3(),{ProfileLoop{{meridian}}},sweep)
                        : makeRevolution(Frame3(),{loop,{}},sweep);
        FaceId side;
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Revolution) side=f;
        BodyHistory history;
        auto out=draftFaces(body,{side},{},{0,0,1},sheet ? -.6 : .6,&history);
        checkProfileDraft(out);
        FK_CHECK(out.faces().size()==(sheet ? 2 : sweep==kTwoPi ? 3 : 5));
        FK_CHECK(history.descendants(EntityKind::Face,0,side.index).size()==2);
        FK_CHECK(history.generated(EntityKind::Edge,EntityKind::Face,0,side.index).size()==1);
        for (auto f : out.faces()) if (out.face(f).surface->type()==SurfaceType::Cone) {
            const auto &face=out.face(f);
            FK_CHECK_NEAR(face.surface->normal(0,0).z()*(face.sense ? 1. : -1.),std::sin(sheet ? -.6 : .6),1.e-9);
        }
        FK_CHECK_THROWS(draftFaces(body,{side},{},{0,0,1},sheet ? .6 : -.6));
    }
}

FK_TEST(DraftRevolvedTangent) {
    auto meridian=draftSpline({{3,3},{5,-1},{7,-1},{9,3}},false);
    for (double sweep : {kTwoPi,kHalfPi}) {
        auto body=makeSheetRevolution(Frame3(),{ProfileLoop{{meridian}}},sweep);
        for (double sign : {1.,-1.}) {
            BodyHistory history;
            auto out=draftFaces(body,body.faces(),{},{0,0,sign},-sign*.4,&history);
            checkProfileDraft(out);
            FK_CHECK(out.faces().size()==2);
            const auto ridges=history.generated(EntityKind::Edge,EntityKind::Face,0,body.faces().front().index);
            FK_CHECK(ridges.size()==1);
            const auto &ridge=out.edge(EdgeId(ridges.at(0)));
            FK_CHECK_NEAR(norm(ridge.curve->point(ridge.range.lo)),6.,linearResolution());
            FK_CHECK_NEAR(ridge.curve->point(ridge.range.hi).z(),0.,linearResolution());
            FK_CHECK_THROWS(draftFaces(body,body.faces(),{},{0,0,sign},sign*.4));
        }
    }
}

FK_TEST(DraftRevolvedArc) {
    for (double offset : {0.,5.}) {
        auto arc=std::make_shared<Circle<2>>(Vec2{offset,0},Vec2{1,0},Vec2{0,1},2.);
        ProfileLoop loop{{{arc,{-.6,.6}}}};
        auto body=makeSheetRevolution(Frame3(),{loop},kTwoPi);
        auto out=draftFaces(body,body.faces(),{},{0,0,1},.2);
        checkProfileDraft(out);
        auto &face=out.face(out.faces().front());
        FK_CHECK(face.surface->type()==SurfaceType::Cone);
        FK_CHECK_NEAR(norm(face.surface->point(0.,0.)),2.+offset,linearResolution());
    }
}

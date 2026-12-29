#include "fk_apparent_contour.h"
#include "fk_iges.h"
#include "fk_classify.h"
#include "fk_cap_offset.h"
#include "fk_step.h"
#include "fk_unify.h"
#include "fk_test.h"
#include "fk_curve_surface.h"
#include <algorithm>
#include <map>
#include "fk_draft.h"
#include "fk_intersect.h"
#include "fk_offset.h"
#include "fk_extrude.h"
#include "fk_revolve.h"
#include "fk_surface_algo.h"
#include "fk_bspline.h"
#include "fk_bernstein.h"
#include "fk_pcurve.h"
#include "fk_curve_ops.h"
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
#include "fk_shell.h"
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
FK_TEST(DraftHollowWallInversion) {
    // Alla quota h lo spessore è w - 2 h tan(a). Sopra la soglia il
    // doppio contorno si scambia e il piano della bocca cambia verso.
    const double h = 12., wall = 1.;
    const Body box = makeBox(Frame3(),30.,22.,h);
    FaceId top;
    for (FaceId f : box.faces())
        if (std::abs(box.face(f).surface->point(0,0).z()-h) < linearResolution() &&
            std::abs(box.face(f).surface->normal(0,0).z()) > 0.99) top = f;
    const auto hollow = shellBody(box,{top},wall);
    const auto move = Transform3::translation(Vec3(6,-3,10))*Transform3::rotation(Vec3(),Vec3(1,2,0),0.4);
    for (bool rotated : {false,true}) {
        const Body part = rotated ? transformBody(hollow,move) : hollow;
        const Vec3 origin = rotated ? move.applyToPoint(Vec3()) : Vec3();
        const Vec3 pull = rotated ? move.applyToVector(Vec3(0,0,1)) : Vec3(0,0,1);
        const auto sides = draftSideFaces(part,pull);
        const auto original = writeBodyBinary(part);
        for (double factor : {-1.,0.99,1.01,1.68}) {
            BodyHistory history;
            bool rejected = false;
            try {
                const auto out = draftFaces(part,sides,origin,pull,std::atan(factor*wall/(2*h)),rotated ? &history : nullptr);
                FK_CHECK(checkBody(out,{true,true}).empty());
            } catch (const std::domain_error &) {
                rejected = true;
            }
            FK_CHECK(rejected == (factor > 1.));
            FK_CHECK(writeBodyBinary(part) == original);
        }
    }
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
FK_TEST(DraftObliqueMixedProfile) {
    for (bool rational : {false,true}) {
        const auto body=makeExtrusion(Frame3(),{mixedDraftLoop(rational),{}},5.);
        for (bool all : {false,true}) {
            std::vector<FaceId> selected;
            for (auto f : body.faces()) {
                const auto &s=*body.face(f).surface;
                if (s.type()==SurfaceType::Extrusion || (all && std::abs(s.normal(0,0).z())<.1))
                    selected.push_back(f);
            }
            for (double sign : {1.,-1.}) {
                const auto pull=sign*normalized(Vec3{.1,.05,1});
                const auto out=draftFaces(body,selected,{5,2,2},pull,sign*.06);
                checkProfileDraft(out);
                FK_CHECK(massProperties(out).volume>0.);
                for (auto f : selected) {
                    const auto &face=out.face(f);
                    const auto &s=*face.surface;
                    const auto u=s.uDomain();
                    const auto n=s.normal(s.type()==SurfaceType::Plane ? 0. : u.lo+.5*u.length(),0.);
                    FK_CHECK_NEAR(dot(n,pull)*(face.sense ? 1. : -1.),std::sin(sign*.06),1e-6);
                }
            }
        }
    }
}
FK_TEST(DraftClosedSplineCorners) {
    // Un solo bordo con quattro campate e due coppie di maniglie scollegate.
    for (bool rational : {false,true}) {
        std::vector<Vec2> poles{{0,0},{5,0},{10,-3},{16,0},{18,3},{25,7},{20,12},
                                {14,17},{8,18},{2,14},{-4,10},{0,5},{0,0}};
        std::vector<double> weights;
        if (rational) {
            weights.assign(poles.size(),1.);
            weights[4]=.9;
            weights[7]=1.1;
        }
        auto spline=std::make_shared<BSplineCurve<2>>(3,expandKnots({0,1,2,3,4},{4,3,3,3,4}),poles,weights);
        const auto body=makeExtrusion(Frame3(),{ProfileLoop{{{spline,spline->domain()}}},{}},5.);
        FaceId side;
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Extrusion) side=f;
        for (double angle : {.05,-.05}) {
            BodyHistory history;
            auto out=draftFaces(body,{side},{},{0,0,1},angle,&history);
            checkProfileDraft(out);
            FK_CHECK((massProperties(body).volume-massProperties(out).volume)*angle>0.);
            FK_CHECK(history.descendants(EntityKind::Face,0,side.index).size()==1);
            const auto &face=out.face(side);
            FK_CHECK(face.surface->isUPeriodic());
            for (double t : {0.,.5,1.,1.5,2.,2.5,3.,3.5,4.}) {
                const auto p=spline->point(t);
                FK_CHECK(distance(face.surface->point(t,0.),Vec3{p.x(),p.y(),0.})<linearResolution());
                FK_CHECK_NEAR(face.surface->normal(t,2.).z()*(face.sense ? 1. : -1.),std::sin(angle),1e-5);
            }
        }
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
    const auto tilted=draftFaces(body,{side},{0,0,2},{.1,.05,1},.08);
    checkProfileDraft(tilted);
    FK_CHECK(tilted.face(side).surface->isUPeriodic());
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

FK_TEST(DraftNonIsoNurbsSolid) {
    auto body=makeExtrusion(Frame3(),{mixedDraftLoop(true),{}},5.);
    FaceId side;
    for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Extrusion) side=f;
    auto &support=body.face(side).surface;
    const auto base=toBSplineSurface(*support,{0,1},{0,5});
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (int i=0;i<4;++i) for (int j=0;j<3;++j) {
        auto p=base.pole(i,0);
        p[2]=2.5*j;
        if ((i==1 || i==2) && j==1) {
            p[1]-=1.5;
            p[2]+=i==1 ? -1.5 : 1.5;
        }
        poles.push_back(p);
        weights.push_back(base.weight(i,0));
    }
    support=std::make_shared<BSplineSurface>(3,2,base.uKnots(),std::vector<double>{0,0,0,5,5,5},4,3,poles,weights);
    FK_CHECK(checkBody(body,{true,true}).empty());
    for (double sign : {1.,-1.}) {
        const auto out=draftFaces(body,{side},{0,0,2.5},{0,0,sign},.04);
        checkProfileDraft(out);
        const Vec3 pull=normalized(Vec3{.12,-.05,sign}), origin{5,0,2.5};
        FK_CHECK(draftSideFaces(body,pull).size()==4);
        const auto oblique=draftFaces(body,{side},origin,pull,.04);
        checkProfileDraft(oblique);
        const auto &tilted=oblique.face(side);
        for (double t : {.15,.3,.5,.75,.9}) {
            const auto meridian=tilted.surface->uIso(t);
            const auto roots=planeRoots(*meridian,meridian->domain(),pull,dot(origin,pull),linearResolution()*.001);
            FK_CHECK(roots.parameters.size()==1);
            const double h=roots.parameters.at(0);
            FK_CHECK(projectPoint(*support,meridian->point(h)).distance<=linearResolution());
            FK_CHECK_NEAR(dot(tilted.surface->normal(t,h),pull)*(tilted.sense?1.:-1.),std::sin(.04),1e-6);
        }
        const auto &face=out.face(side);
        for (double u : {.1,.3,.5,.7,.9}) {
            const auto &s=*face.surface;
            const auto p=s.point(u,0.);
            FK_CHECK(projectPoint(*support,p).distance<linearResolution());
            FK_CHECK_NEAR(p.z(),2.5,linearResolution());
            FK_CHECK_NEAR(sign*s.normal(u,1.).z()*(face.sense?1.:-1.),std::sin(.04),1e-5);
        }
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
    for (double sign : {1.,-1.}) {
        const Vec3 pull=normalized(Vec3{.1,-.05,sign});
        const auto tilted=draftFaces(body,{side},{5,4,2},pull,.05);
        checkProfileDraft(tilted);
        int count=0;
        for (auto f : tilted.faces()) {
            const auto &face=tilted.face(f);
            const auto &s=*face.surface;
            if (s.type()==SurfaceType::Plane &&
                std::abs(dot(s.normal(0,0),pull)*(face.sense ? 1. : -1.)-std::sin(.05))<1e-8) ++count;
        }
        FK_CHECK(count==2);
    }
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
    const Vec3 origin{5,-1,2};
    for (double sign : {1.,-1.}) {
        const auto pull=sign*normalized(Vec3{.1,.05,1});
        const auto tilted=draftFaces(body,body.faces(),origin,pull,.09);
        checkProfileDraft(tilted);
        const auto &wall=*tilted.face(tilted.faces().front()).surface;
        for (double u : {.3,.4,.5,.6,.7}) {
            const double v=dot(origin-support->point(u,0.),pull)/pull.z();
            FK_CHECK(distance(wall.point(u,v),support->point(u,v))<linearResolution());
            FK_CHECK_NEAR(dot(wall.normal(u,v),pull),std::sin(.09),1e-6);
        }
    }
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

FK_TEST(DraftPeriodicNurbsSheet) {
    // L'anello non ha bordi di testa piani. La quota oscilla in U o in V.
    const auto ring=toBSpline(Ellipse<2>({},{1,0},{0,1},6.,4.),0.,kTwoPi);
    const auto k=ring.knots();
    const std::vector<double> q{0,0,0,1,1,1};
    const int n=ring.poleCount();
    for (bool swap : {false,true}) {
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i=0;i<(swap?3:n);++i) for (int j=0;j<(swap?n:3);++j) {
            const int a=swap ? j:i,b=swap ? i:j;
            auto p=ring.poles()[a];
            poles.push_back({p.x(),p.y(),3.*(b-1)+.3*p.x()});
            weights.push_back(ring.weight(a));
        }
        auto s=std::make_shared<BSplineSurface>(2,2,swap?q:k,swap?k:q,swap?3:n,swap?n:3,
                                                poles,weights,!swap,swap);
        const auto iso=[&](double r){return swap ? s->uIso(r):s->vIso(r);};
        const auto r=ring.domain();
        const auto uv=[&](double h){return std::make_shared<Line<2>>(swap?Vec2{h,0}:Vec2{0,h},
                                                                       swap?Vec2{0,1}:Vec2{1,0});};
        Body::BuildFace face{s,!swap,{{{0,true,uv(0.)}},{{1,false,uv(1.)}}}};
        const auto body=Body::buildSheet({iso(0)->point(r.lo),iso(1)->point(r.lo)},
                                         {{0,0,iso(0),r},{1,1,iso(1),r}},{face});
        FK_CHECK(checkBody(body,{true,true}).empty());
        auto out=draftFaces(body,body.faces(),{},{0,0,1},.08);
        checkProfileDraft(out);
        const auto &wall=*out.face(out.faces().front()).surface;
        FK_CHECK(wall.isUPeriodic()==!swap && wall.isVPeriodic()==swap);
        for (double t : {.1,.3,.5,.75,.9}) {
            const double a=r.lo+t*r.length(),b=.5-.05*ring.point(a).x();
            const auto u=swap?b:a,v=swap?a:b;
            FK_CHECK(distance(wall.point(u,v),s->point(u,v))<=linearResolution());
            FK_CHECK_NEAR(wall.normal(u,v).z()*(swap ? -1.:1.),std::sin(.08),1e-6);
        }
    }
}

FK_TEST(DraftOverlappingNurbsRows) {
    // Le file si sovrappongono in quota, ma sono ordinate per ogni isocurva.
    const std::vector<double> k{0,0,0,1,1,1};
    for (bool transpose : {false,true}) for (double sign : {1.,-1.}) {
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i=0;i<3;++i) for (int j=0;j<3;++j) {
            const int a=transpose ? j : i, b=transpose ? i : j;
            poles.push_back({5.*a,a==1 ? -1. : 0.,sign*(3.*a+4.*b-7.)});
            weights.push_back(1.+.05*a*b);
        }
        auto s=std::make_shared<BSplineSurface>(2,2,k,k,3,3,poles,weights);
        auto body=draftPatch(s);
        const auto out=draftFaces(body,body.faces(),{},{0,0,1},.09);
        checkProfileDraft(out);
        const auto &wall=*out.face(out.faces().front()).surface;
        for (double t : {.1,.3,.5,.7,.9}) {
            const auto curve=transpose ? s->vIso(t) : s->uIso(t);
            const auto roots=planeRoots(*curve,{0.,1.},{0,0,1},0.,linearResolution()*.001);
            FK_CHECK(roots.parameters.size()==1);
            const double r=roots.parameters.at(0);
            FK_CHECK(distance(wall.point(transpose ? r:t,transpose ? t:r),curve->point(r))<linearResolution());
            FK_CHECK_NEAR(wall.normal(transpose ? r:t,transpose ? t:r).z(),std::sin(.09),1e-6);
        }
    }
}
FK_TEST(DraftExteriorRuledPatch) {
    const std::vector<double> k{0,0,1,1}, q{0,0,0,1,1,1};
    auto s=std::make_shared<BSplineSurface>(2,1,q,k,3,2,
        std::vector<Vec3>{{-4,0,0},{-4,4,3},{0,-1,3},{0,3,6},{4,0,6},{4,4,9}});
    auto body=draftPatch(s);
    for (double z : {-2.,11.}) {
        const auto out=draftFaces(body,body.faces(),{0,0,z},{0,0,1},.08);
        checkProfileDraft(out);
        const auto &wall=*out.face(out.faces().front()).surface;
        for (double t : {.1,.5,.9}) {
            const auto p=s->point(t,0.),d=s->point(t,1.)-p;
            const auto a=wall.point(t,0.),b=wall.point(t,1.);
            FK_CHECK(distance(p+((z-p.z())/d.z())*d,a+((z-a.z())/(b.z()-a.z()))*(b-a))<linearResolution());
            FK_CHECK_NEAR(wall.normal(t,.5).z(),std::sin(.08),1e-6);
        }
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

FK_TEST(DraftToroidalBranches) {
    for (double sweep : {kTwoPi,kHalfPi,-1.5*kPi}) for (bool sheet : {false,true}) {
        auto arc=std::make_shared<Circle<2>>(Vec2{6,0},Vec2{1,0},Vec2{0,1},2.);
        const Interval span{-.45,kPi+.45};
        ProfileLoop loop{{{arc,span},draftLine(arc->point(span.hi),arc->point(span.lo))}};
        const std::vector<ProfileLoop> arcs{ProfileLoop{{{arc,span}}}};
        const auto body=sheet ? makeSheetRevolution(Frame3(),arcs,sweep)
                              : makeRevolution(Frame3(),{loop,{}},sweep);
        FaceId side;
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Torus) side=f;
        FK_CHECK(side.valid());
        for (double z : {0.,2.}) {
            BodyHistory history;
            auto out=draftFaces(body,{side},{0,0,z},{0,0,1},.4,&history);
            checkProfileDraft(out);
            FK_CHECK(history.descendants(EntityKind::Face,0,side.index).size()==2);
            FK_CHECK(out.faces().size()==body.faces().size()+1);
            int bands=0;
            for (auto f : out.faces()) {
                const auto &face=out.face(f);
                if (face.surface->type()!=SurfaceType::Cone) continue;
                const auto &cone=static_cast<const ConicalSurface &>(*face.surface);
                FK_CHECK_NEAR(cone.referenceRadius(),z==2. ? 6. : face.sense ? 8. : 4.,linearResolution());
                FK_CHECK_NEAR(cone.normal(0.,0.).z()*(face.sense?1.:-1.),std::sin(.4),1.e-8);
                ++bands;
            }
            FK_CHECK(bands==2);
            FK_CHECK_THROWS(draftFaces(body,{side},{0,0,z},{0,0,1},-.4));
        }
    }
}

FK_TEST(DraftObliqueTorusSeam) {
    for (double offset : {0.,5.}) for (double sweep : {kTwoPi,kHalfPi,-1.5*kPi}) {
        auto arc=std::make_shared<Circle<2>>(Vec2{offset,0},Vec2{1,0},Vec2{0,1},2.);
        const ProfileLoop loop{{{arc,{-.6,.6}}}};
        const auto body=makeSheetRevolution(Frame3(),{loop},sweep);
        const Vec3 pull=normalized(Vec3{.05,.03,1});
        const auto out=draftFaces(body,body.faces(),{},pull,.09);
        checkProfileDraft(out);
        const auto &face=out.face(out.faces().front());
        const auto &wall=*face.surface;
        const auto u=wall.uDomain();
        for (double f : {.15,.5,.85}) {
            const double a=u.lo+f*u.length();
            auto line=wall.uIso(a);
            auto roots=planeRoots(*line,wall.vDomain(),pull,0.,linearResolution()*.001);
            FK_CHECK(roots.parameters.size()==1);
            const auto v=roots.parameters.at(0);
            const auto p=line->point(v);
            const double r=std::hypot(p.x(),p.y())-offset;
            FK_CHECK(r>0.);
            FK_CHECK_NEAR(std::hypot(r,p.z()),2.,linearResolution());
            FK_CHECK_NEAR(dot(wall.normal(a,v),pull)*(face.sense?1.:-1.),std::sin(.09),1e-6);
        }
    }
}

FK_TEST(DraftObliqueRevolution) {
    for (double sweep : {kTwoPi,kHalfPi,-1.5*kPi}) for (bool sheet : {true,false}) for (bool spline : {false,true}) {
        auto meridian=spline ? draftSpline({{5,0},{6,2},{7,4},{5,6}},true) : draftLine({5,0},{5,6});
        ProfileLoop loop{{draftLine({2,0},{5,0}),meridian,draftLine({5,6},{2,6}),draftLine({2,6},{2,0})}};
        auto body=sheet ? makeSheetRevolution(Frame3(),{ProfileLoop{{meridian}}},sweep)
                        : makeRevolution(Frame3(),{loop,{}},sweep);
        std::vector<FaceId> selected;
        for (auto f : body.faces()) if (body.face(f).surface->type()!=SurfaceType::Plane) selected.push_back(f);
        const Vec3 origin{0,0,3},pull=(sweep<0. ? -1. : 1.)*normalized(Vec3{.12,-.07,1});
        FK_CHECK(draftSideFaces(body,pull)==selected);
        BodyHistory history;
        auto out=draftFaces(body,selected,origin,pull,.09,&history);
        checkProfileDraft(out);
        FK_CHECK(out.isSheet()==sheet);
        for (auto f : selected) {
            const auto &face=out.face(f);
            const auto &s=*face.surface;
            FK_CHECK(s.type()==SurfaceType::BSpline);
            FK_CHECK(s.isUPeriodic()==(sweep==kTwoPi));
            const auto u=s.uDomain();
            for (double t : {.1,.4,.7,.9}) {
                const double a=u.lo+t*u.length();
                const auto n=s.normal(a,.5)*(face.sense ? 1. : -1.);
                FK_CHECK_NEAR(dot(n,pull),std::sin(.09),1.e-6);
                const auto mer=s.uIso(a);
                const auto roots=planeRoots(*mer,s.vDomain(),pull,dot(origin,pull),linearResolution()*.01);
                FK_CHECK(roots.parameters.size()==1);
                const auto q=mer->point(roots.parameters.at(0));
                FK_CHECK(projectPoint(*body.face(f).surface,q).distance<=linearResolution());
                const double z0=s.point(a,0.).z(),z1=s.point(a,1.).z();
                FK_CHECK_NEAR(std::min(z0,z1),0.,linearResolution());
                FK_CHECK_NEAR(std::max(z0,z1),6.,linearResolution());
            }
            FK_CHECK(history.descendants(EntityKind::Face,0,f.index).size()==1);
        }
    }
}

FK_TEST(DraftObliqueExternalPlane) {
    for (const auto &body : {makeCylinder(Frame3(),4.,6.),makeCone(Frame3(),4.,5.,6.)}) {
        FaceId side;
        for (auto f : body.faces()) if (body.face(f).surface->type()!=SurfaceType::Plane) side=f;
        const Vec3 origin{0,0,-2};
        const auto out=draftFaces(body,{side},origin,normalized(Vec3{.12,-.07,1}),.08);
        checkProfileDraft(out);
        FK_CHECK(massProperties(out).volume<massProperties(body).volume);
        FK_CHECK_THROWS(draftFaces(body,{side},origin,{1,0,0},.08));
    }
}

FK_TEST(DraftObliqueBranches) {
    for (bool torus : {false,true}) for (double sweep : {kTwoPi,kHalfPi,-1.5*kPi}) for (bool sheet : {true,false}) {
        auto meridian=draftSpline({{3,-1},{5,2},{7,2},{9,-1}},true);
        auto closing=draftLine({9,-1},{3,-1});
        if (torus) {
            auto arc=std::make_shared<Circle<2>>(Vec2{6,0},Vec2{1,0},Vec2{0,1},2.);
            const Interval span{-.45,kPi+.45};
            meridian={arc,span};
            closing=draftLine(arc->point(span.hi),arc->point(span.lo));
        }
        auto body=sheet ? makeSheetRevolution(Frame3(),{ProfileLoop{{meridian}}},sweep)
                        : makeRevolution(Frame3(),{ProfileLoop{{meridian,closing}},{}},sweep);
        FaceId side;
        for (auto f : body.faces()) if (body.face(f).surface->type()==
            (torus ? SurfaceType::Torus : SurfaceType::Revolution)) side=f;
        const Vec3 pull=normalized(Vec3{.03,-.02,1.});
        const double angle=torus ? .4 : sheet ? -.6 : .6;
        BodyHistory history;
        const auto sides=draftSideFaces(body,pull);
        FK_CHECK(sides==std::vector<FaceId>{side});
        auto out=draftFaces(body,sides,{},pull,angle,&history);
        checkProfileDraft(out);
        FK_CHECK(history.descendants(EntityKind::Face,0,side.index).size()==2);
        FK_CHECK(history.generated(EntityKind::Edge,EntityKind::Face,0,side.index).size()==1);
        for (auto f : out.faces()) {
            const auto &face=out.face(f);
            const auto &wall=*face.surface;
            if (wall.type()!=SurfaceType::BSpline) continue;
            FK_CHECK(wall.isUPeriodic()==(sweep==kTwoPi));
            const auto u=wall.uDomain();
            for (double fraction : {.12,.5,.81}) {
                const double a=u.lo+fraction*u.length();
                auto roots=planeRoots(*wall.uIso(a),wall.vDomain(),pull,0.,linearResolution()*.001);
                FK_CHECK(roots.parameters.size()==1);
                const auto v=roots.parameters.at(0);
                FK_CHECK(projectPoint(*body.face(side).surface,wall.point(a,v)).distance<=linearResolution());
                FK_CHECK_NEAR(dot(wall.normal(a,v),pull)*(face.sense?1.:-1.),std::sin(angle),1e-6);
            }
        }
        FK_CHECK_THROWS(draftFaces(body,{side},{},pull,-angle));
    }
}

FK_TEST(DraftObliqueThreeBranches) {
    auto meridian=draftSpline({{3,-1},{5,3},{7,-3},{9,1}},false);
    const Frame3 frame({10,-4,7},{0,1,0},{1,0,0});
    for (double sweep : {kTwoPi,-kHalfPi}) {
        auto body=makeSheetRevolution(frame,{ProfileLoop{{meridian}}},sweep);
        const auto side=body.faces().front();
        const Vec3 pull=normalized(Vec3{.015,1.,-.01});
        for (double sign : {1.,-1.}) {
            BodyHistory history;
            auto out=draftFaces(body,{side},frame.origin(),sign*pull,-sign*.6,&history);
            checkProfileDraft(out);
            FK_CHECK(out.faces().size()==3);
            FK_CHECK(history.generated(EntityKind::Edge,EntityKind::Face,0,side.index).size()==2);
            for (auto f : out.faces()) {
                const auto &face=out.face(f);
                const auto &s=*face.surface;
                for (double fraction : {.17,.54,.91}) {
                    const double a=s.uDomain().lo+fraction*s.uDomain().length();
                    auto roots=planeRoots(*s.uIso(a),s.vDomain(),pull,dot(frame.origin(),pull),linearResolution()*.001);
                    FK_CHECK(roots.parameters.size()==1);
                    const auto v=roots.parameters.at(0);
                    FK_CHECK(projectPoint(*body.face(side).surface,s.point(a,v)).distance<=linearResolution());
                    FK_CHECK_NEAR(dot(s.normal(a,v),pull)*(face.sense?1.:-1.),std::sin(-.6),1.e-6);
                }
            }
        }
        FK_CHECK_THROWS(draftFaces(body,{side},frame.origin(),{.12,1.,0.},-.6));
    }
}

FK_TEST(DraftObliqueClippedMeridian) {
    for (double sweep : {kTwoPi,kHalfPi,-1.5*kPi}) for (int kind=0;kind<6;++kind) {
        auto m=draftSpline({{5,0},{6,2},{7,4},{5,6}},kind==1);
        if (kind==4) m.curve=std::make_shared<TrimmedCurve<2>>(m.curve,0.,1.);
        else if (kind==5) m={std::make_shared<Ellipse<2>>(Vec2{5,0},Vec2{1,0},Vec2{0,1},3.,2.),{-.12,.12}};
        else if (kind>=2) {
            auto arc=std::make_shared<Circle<2>>(Vec2{kind==2 ? 0. : 5.,0},Vec2{1,0},Vec2{0,1},2.);
            m={arc,{-.12,.12}};
        }
        const auto body=makeSheetRevolution(Frame3(),{ProfileLoop{{m}}},sweep);
        const Vec3 pull=normalized(Vec3{.16,-.08,1.});
        const auto out=draftFaces(body,body.faces(),{},pull,.09);
        checkProfileDraft(out);
        const auto &face=out.face(out.faces().front());
        const auto &wall=*face.surface;
        const auto u=wall.uDomain();
        int hits=0,misses=0;
        for (int i=0;i<32;++i) {
            const double a=u.lo+u.length()*(i+.5)/32.;
            auto roots=planeRoots(*wall.uIso(a),wall.vDomain(),pull,0.,linearResolution()*.001);
            for (double b : roots.parameters) {
                ++hits;
                FK_CHECK(projectPoint(*body.face(body.faces().front()).surface,wall.point(a,b)).distance<=linearResolution());
            }
            if (roots.parameters.empty()) ++misses;
            FK_CHECK_NEAR(dot(wall.normal(a,.5),pull)*(face.sense?1.:-1.),std::sin(.09),1e-6);
            for (double b : {0.,1.}) {
                const double z=wall.point(a,b).z();
                FK_CHECK(std::min(std::abs(z-m.curve->point(m.range.lo).y()),
                                  std::abs(z-m.curve->point(m.range.hi).y()))<=linearResolution());
            }
        }
        FK_CHECK(hits>0 && misses>0);
    }
}

FK_TEST(DraftObliqueClippedBranches) {
    for (double sweep : {kTwoPi,kHalfPi,-1.5*kPi}) for (bool torus : {false,true}) {
        auto m=draftSpline({{3,-1},{5,2},{7,2},{9,-1}},true);
        if (torus) {
            auto arc=std::make_shared<Circle<2>>(Vec2{6,0},Vec2{1,0},Vec2{0,1},2.);
            m={arc,{-.35,kPi+.35}};
        }
        const auto close=draftLine(m.curve->point(m.range.hi),m.curve->point(m.range.lo));
        const auto body=makeRevolution(Frame3(),{ProfileLoop{{m,close}},{}},sweep);
        const Vec3 pull=normalized(Vec3{.13,-.04,1.});
        const auto sides=draftSideFaces(body,pull);
        FK_CHECK(sides.size()==1);
        const double angle=torus ? .4 : .6;
        BodyHistory history;
        auto out=draftFaces(body,sides,{},pull,angle,&history);
        checkProfileDraft(out);
        const auto side=sides.at(0);
        FK_CHECK(history.generated(EntityKind::Edge,EntityKind::Face,0,side.index).size()==1);
        int clipped=0,hits=0;
        for (auto f : out.faces()) {
            const auto &face=out.face(f);
            const auto &wall=*face.surface;
            if (wall.type()!=SurfaceType::BSpline) continue;
            const auto u=wall.uDomain();
            for (int i=0;i<16;++i) {
                const double a=u.lo+u.length()*(i+.5)/16.;
                const auto roots=planeRoots(*wall.uIso(a),wall.vDomain(),pull,0.,linearResolution()*.001);
                if (roots.parameters.empty()) ++clipped;
                for (double b : roots.parameters) {
                    ++hits;
                    FK_CHECK(projectPoint(*body.face(side).surface,wall.point(a,b)).distance<=linearResolution());
                }
                FK_CHECK_NEAR(dot(wall.normal(a,.5),pull)*(face.sense?1.:-1.),std::sin(angle),1e-6);
            }
        }
        FK_CHECK(clipped>0 && hits>0);
        FK_CHECK_THROWS(draftFaces(body,sides,{},pull,-angle));
    }
}

FK_TEST(DraftSphereOffAxisCircle) {
    auto arc=std::make_shared<Circle<2>>(Vec2{},Vec2{1,0},Vec2{0,1},5.);
    const Interval span{.25,1.3};
    const ProfileSegment m{arc,span};
    const auto a=arc->point(span.lo),b=arc->point(span.hi);
    const Vec2 c{0,b.y()},d{0,a.y()};
    ProfileLoop loop{{m,draftLine(b,c),draftLine(c,d),draftLine(d,a)}};
    const Vec3 pull=normalized(Vec3{.8,0,.6});
    for (double offset : {3.,4.}) {
        const Vec3 origin=offset*pull;
        for (bool sheet : {true,false}) {
            auto body=sheet ? makeSheetRevolution(Frame3(),{ProfileLoop{{m}}},kTwoPi)
                            : makeRevolution(Frame3(),{loop,{}},kTwoPi);
            const auto sides=draftSideFaces(body,pull);
            FK_CHECK(sides.size()==1);
            for (double sign : {1.,-1.}) {
                auto out=draftFaces(body,sides,origin,sign*pull,sign*.08);
                checkProfileDraft(out);
                const auto &face=out.face(sides.front());
                const auto &wall=*face.surface;
                int hits=0;
                for (int i=0;i<32;++i) {
                    const double u=wall.uDomain().lo+i*wall.uDomain().length()/32.;
                    const auto roots=planeRoots(*wall.uIso(u),wall.vDomain(),pull,offset,linearResolution()*.001);
                    for (double v : roots.parameters) {
                        ++hits;
                        FK_CHECK_NEAR(norm(wall.point(u,v)),5.,linearResolution());
                    }
                    FK_CHECK_NEAR(dot(wall.normal(u,.5),pull)*(face.sense?1.:-1.),std::sin(.08),1e-6);
                }
                FK_CHECK(hits>0 && hits<32);
            }
            FK_CHECK_THROWS(draftFaces(body,sides,5.*pull,pull,.08));
            FK_CHECK_THROWS(draftFaces(body,sides,origin,pull,.8));
        }
    }
}

FK_TEST(DraftVanishingRound) {
    auto arc=std::make_shared<Circle<2>>(Vec2{9,1},Vec2{1,0},Vec2{0,1},1.);
    ProfileLoop loop{{draftLine({0,0},{9,0}),{arc,{-kHalfPi,0.}},draftLine({10,1},{10,8}),
                      draftLine({10,8},{0,8}),draftLine({0,8},{0,0})}};
    auto body=makeExtrusion(Frame3(),{loop,{}},5.);
    FaceId side;
    for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Cylinder) side=f;
    for (bool all : {false,true}) for (double sign : {1.,-1.}) for (double offset : {0.,-6.}) {
        const Vec3 pull{0,0,sign},origin{0,0,(sign>0 ? 0. : 5.)+sign*offset};
        const auto sides=all ? draftSideFaces(body,pull) : std::vector<FaceId>{side};
        BodyHistory history;
        auto out=draftFaces(body,sides,origin,pull,std::atan(.25),&history);
        checkProfileDraft(out);
        FK_CHECK(massProperties(out).volume<massProperties(body).volume);
        FK_CHECK(history.deleted(EntityKind::Face,0,side.index)==(offset<0.));
        FK_CHECK(out.faces().size()==(offset<0. ? 6 : 7));
        if (offset==0.) {
            // Rettangolo a lati variabili meno il raccordo che si annulla
            // dopo i primi quattro mm di altezza.
            const double rate=all ? .5 : .25;
            const double volume=400.-225.*rate+125.*rate*rate/3.-(1.-kPi/4.)*4./3.;
            FK_CHECK_NEAR(massProperties(out).volume,volume,1.e-5);
            const auto ids=history.descendants(EntityKind::Face,0,side.index);
            const auto &face=out.face(FaceId(ids.at(0)));
            FK_CHECK(face.surface->type()==SurfaceType::Cone);
            bool apex=false;
            for (auto v : out.vertices())
                if (distance(out.vertex(v).point,Vec3{9,1,sign>0 ? 4. : 1.})<linearResolution()) apex=true;
            FK_CHECK(apex);
        }
    }
}

FK_TEST(DraftObliqueMixedChamfer) {
    ProfileLoop polygon{{draftSpline({{0,0},{3,-1},{7,-1},{10,0}},true),draftLine({10,0},{10,9}),
                         draftLine({10,9},{9,10}),draftLine({9,10},{0,10}),draftLine({0,10},{0,0})}};
    auto body=makeExtrusion(Frame3(),{polygon,{}},5.);
    const Vec3 pull=normalized(Vec3{.03,.04,1.});
    const auto selected=draftSideFaces(body,pull);
    auto out=draftFaces(body,selected,{5,5,0},pull,std::atan(.45));
    checkProfileDraft(out);
    int peaks=0;
    for (auto v : out.vertices()) {
        const auto z=out.vertex(v).point.z();
        if (z>linearResolution() && z<5.-linearResolution()) ++peaks;
    }
    FK_CHECK(peaks==1);
}

FK_TEST(DraftRoundTransitions) {
    for (bool notch : {false,true}) for (double slope : {.2,.3,.4}) {
        auto first=std::make_shared<Circle<2>>(Vec2{11,1},Vec2{1,0},Vec2{0,1},1.);
        auto second=std::make_shared<Circle<2>>(Vec2{10.5,10.5},Vec2{1,0},Vec2{0,1},1.5);
        ProfileLoop loop{{draftLine({0,0},{11,0}),{first,{-kHalfPi,0.}},draftLine({12,1},{12,10.5}),
                          {second,{0.,kHalfPi}},draftLine({10.5,12},{0,12})}};
        if (notch) {
            loop.segments.back()=draftLine({10.5,12},{6,12});
            loop.segments.push_back(draftLine({6,12},{6,7}));
            loop.segments.push_back(draftLine({6,7},{0,7}));
        }
        loop.segments.push_back(draftLine(notch ? Vec2{0,7} : Vec2{0,12},{0,0}));
        auto body=makeExtrusion(Frame3(),{loop,{}},5.);
        const auto selected=draftSideFaces(body,{0,0,1});
        auto out=draftFaces(body,selected,{},{0,0,1},std::atan(slope));
        checkProfileDraft(out);
        for (auto point : {Vec3{11,1,1./slope},Vec3{10.5,10.5,1.5/slope}}) {
            if (point.z()>5.+linearResolution()) continue;
            bool found=false;
            for (auto v : out.vertices()) if (distance(out.vertex(v).point,point)<linearResolution()) found=true;
            FK_CHECK(found);
        }
    }
}

FK_TEST(DraftTrimAdjacentSpline) {
    for (auto [slope,offset] : {std::pair{.4,0.},std::pair{.2,0.},std::pair{.15,-1.}})
    for (bool rational : {false,true}) for (double sign : {1.,-1.}) {
        ProfileLoop loop{{draftLine({1,0},{10,0}),draftLine({10,0},{11,1}),draftLine({11,1},{11,8}),
                          draftLine({11,8},{0,8}),draftLine({0,8},{0,1}),draftSpline({{0,1},{.2,.6},{.7,.1},{1,0}},rational)}};
        auto body=makeExtrusion(Frame3(),{loop,{}},5.);
        FaceId side,curve;
        for (auto f : body.faces()) {
            const auto &face=body.face(f);
            if (face.surface->type()==SurfaceType::Extrusion) curve=f;
            if (face.surface->type()==SurfaceType::Plane && face.surface->normal(0,0).y()*(face.sense?1.:-1.)<-.99) side=f;
        }
        BodyHistory history;
        const Vec3 origin{0,0,(sign>0 ? 0. : 5.)+sign*offset};
        auto out=draftFaces(body,{side},origin,{0,0,sign},std::atan(slope),&history);
        checkProfileDraft(out);
        FK_CHECK(!history.deleted(EntityKind::Face,0,curve.index));
        FK_CHECK(!history.deleted(EntityKind::Face,0,side.index));
        bool peak=false;
        for (auto v : out.vertices()) {
            const auto p=out.vertex(v).point;
            FK_CHECK(p.y()>=slope*sign*(p.z()-origin.z())-linearResolution());
            if (distance(p,origin+Vec3{11,1,sign/slope})<=linearResolution()) peak=true;
        }
        FK_CHECK(peak==(slope*(5.-offset)>=1.));
    }
}

FK_TEST(DraftVariableFillet) {
    auto box=makeBox(Frame3(),12,10,5);
    for (bool smooth : {false,true}) for (bool both : {false,true}) {
        BlendProfileSpec spec;
        spec.radii={1.,1.5,.8};
        spec.smooth=smooth;
        std::vector<EdgeId> edges{nearestEdge(box,{12,0,2.5},.01)};
        if (both) edges.push_back(nearestEdge(box,{0,10,2.5},.01));
        auto body=blendProfileEdges(box,edges,1.5,spec,false);
        std::vector<FaceId> blends;
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::BSpline) blends.push_back(f);
        FK_CHECK(blends.size()==edges.size());
        for (double z : {0.,2.5,5.}) {
            const Vec3 origin{0,0,z},pull{0,0,z==5. ? -1. : 1.};
            const double slope=z==2.5 ? .75 : .4;
            BodyHistory history;
            auto out=draftFaces(body,blends,origin,pull,std::atan(slope),&history);
            checkProfileDraft(out);
            for (auto blend : blends) {
                const auto ids=history.descendants(EntityKind::Face,0,blend.index);
                FK_CHECK(ids.size()==1);
                const auto &face=out.face(FaceId(ids.at(0)));
                FK_CHECK(face.surface->type()==SurfaceType::Cone);
                const auto &cone=dynamic_cast<const ConicalSurface &>(*face.surface);
                const auto &s=*body.face(blend).surface;
                auto roots=planeRoots(*s.vIso(s.vDomain().lo),s.uDomain(),pull,dot(origin,pull),linearResolution()*.001);
                const auto arc=s.uIso(roots.parameters.at(0));
                for (double t : {.1,.5,.9}) {
                    const auto p=arc->point(arc->domain().lo+t*arc->domain().length());
                    FK_CHECK_NEAR(distance(p,cone.frame().origin()),cone.referenceRadius(),linearResolution());
                }
                bool apex=false;
                for (auto v : out.vertices())
                    if (distance(out.vertex(v).point,cone.frame().origin()+(cone.referenceRadius()/slope)*pull)<linearResolution()) apex=true;
                FK_CHECK(apex);
            }
        }
    }
}

FK_TEST(DraftSplitMovingCurves) {
    for (bool hole : {false,true}) for (bool both : {false,true}) for (bool rational : {false,true}) {
        auto a=draftSpline({{-8,-4},{-4,0},{4,0},{8,-4}},rational);
        auto b=draftSpline({{8,4},{4,0},{-4,0},{-8,4}},false);
        ProfileLoop loop{{{a.curve,{0.,.5}},{a.curve,{.5,1.}},draftLine({8,-4},{8,4})}};
        if (both) {
            loop.segments.push_back({b.curve,{0.,.5}});
            loop.segments.push_back({b.curve,{.5,1.}});
        } else loop.segments.push_back(b);
        loop.segments.push_back(draftLine({-8,4},{-8,-4}));
        ProfileRegion profile{loop,{}};
        if (hole) {
            auto circle=std::make_shared<Circle<2>>(Vec2{-7,0},Vec2{1,0},Vec2{0,-1},.3);
            profile.holes.push_back(ProfileLoop{{{circle,{0.,kTwoPi}}}});
        }
        auto body=makeExtrusion(Frame3(),profile,5.);
        std::vector<FaceId> selected;
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Extrusion) selected.push_back(f);
        FK_CHECK(selected.size()==(both ? 4 : 3));
        BodyHistory history;
        auto out=draftFaces(body,selected,{},{0,0,1},std::atan(.3),&history);
        checkProfileDraft(out);
        for (auto f : selected) FK_CHECK(!history.deleted(EntityKind::Face,0,f.index));
        int cylinders=0,seams=0;
        for (auto f : out.faces()) if (out.face(f).surface->type()==SurfaceType::Cylinder) ++cylinders;
        for (auto e : out.edges()) {
            const auto &edge=out.edge(e);
            const auto a=out.finFace(edge.forward),b=out.finFace(edge.backward);
            if (out.face(a).surface->type()!=SurfaceType::BSpline ||
                out.face(b).surface->type()!=SurfaceType::BSpline) continue;
            ++seams;
            for (auto f : {edge.forward,edge.backward}) {
                const auto &face=out.face(out.finFace(f));
                const auto uv=out.fin(f).pcurve->point(edge.range.lo+.5*edge.range.length());
                FK_CHECK_NEAR(face.surface->normal(uv.x(),uv.y()).z()*(face.sense?1.:-1.),std::sin(std::atan(.3)),1e-6);
            }
        }
        FK_CHECK(seams==1);
        FK_CHECK(cylinders==(hole ? 1 : 0));
    }
}

FK_TEST(DraftSimultaneousMovingChains) {
    const std::vector<double> knots{0,0,0,0,0,1,1,1,1,1};
    ProfileLoop loop;
    for (double sign : {1.,-1.}) {
        std::vector<Vec2> poles{{-10,-2.125},{-5,.875},{0,-83./24.},{5,.875},{10,-2.125}};
        for (auto &point : poles) point=sign*point;
        auto curve=std::make_shared<BSplineCurve<2>>(4,knots,poles);
        for (auto r : {Interval{0,.25},Interval{.25,.75},Interval{.75,1.}})
            loop.segments.push_back({curve,r});
        loop.segments.push_back(draftLine(poles.back(),-poles.front()));
    }
    const auto body=makeExtrusion(Frame3(),{loop,{}},5.);
    std::vector<FaceId> selected;
    for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Extrusion) selected.push_back(f);
    FK_CHECK(selected.size()==6);
    for (double sign : {1.,-1.}) for (bool through : {false,true}) {
        const Vec3 pull{0,0,sign};
        const Vec3 origin=Vec3{0,0,sign>0 ? 0. : 5.}-(through ? 52. : 0.)*pull;
        BodyHistory history;
        auto out=draftFaces(body,selected,origin,pull,std::atan(through ? .0195 : .212),&history);
        checkProfileDraft(out);
        FK_CHECK(out.shells().size()==(through ? 3 : 1));
        for (auto f : selected) FK_CHECK(!history.deleted(EntityKind::Face,0,f.index));
    }
}

FK_TEST(DraftFourVariableFilletsRotated) {
    const Frame3 frame({10,3,-8},{2,-3,1},{1,0,0});
    auto box=makeBox(frame,18,14,5);
    BlendProfileSpec spec;
    spec.radii={1.,1.5,.8};
    std::vector<EdgeId> edges;
    for (double x : {0.,18.}) for (double y : {0.,14.})
        edges.push_back(nearestEdge(box,frame.toGlobal({x,y,2.5}),.01));
    auto body=blendProfileEdges(box,edges,1.5,spec,false);
    for (double z : {0.,2.,5.}) {
        const auto origin=frame.toGlobal({0,0,z});
        const auto pull=(z==5. ? -1. : 1.)*frame.zDir();
        auto sides=draftSideFaces(body,pull);
        if (z==2.) {
            for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::BSpline) {
                sides={f};
                break;
            }
        }
        auto out=draftFaces(body,sides,origin,pull,std::atan(.6));
        checkProfileDraft(out);
        int cones=0;
        for (auto f : out.faces()) {
            const auto &s=*out.face(f).surface;
            if (s.type()!=SurfaceType::Cone) continue;
            const auto &cone=static_cast<const ConicalSurface &>(s);
            FK_CHECK_NEAR(dot(cone.frame().origin()-origin,pull),0.,linearResolution());
            FK_CHECK_NEAR(cone.semiAngle(),-std::atan(.6),1.e-8);
            ++cones;
        }
        FK_CHECK(cones==4);
    }
}

void checkDraftJunction(const Frame3 &frame,bool both,bool rational,double shift,bool reverse) {
    auto a=draftSpline({{-8,-4},{-5,-2.5},{-2,-1.5},{shift,-1}},rational);
    auto b=draftSpline({{shift,-1},{2,-1.5},{5,-2.5},{8,-4}},false);
    auto c=draftSpline({{8,4},{4,0},{-4,0},{-8,4}},false);
    ProfileLoop loop{{a,b,draftLine({8,-4},{8,4})}};
    if (both) {
        loop.segments.push_back(draftSpline({{8,4},{5,2.5},{2,1.5},{-shift,1}},false));
        loop.segments.push_back(draftSpline({{-shift,1},{-2,1.5},{-5,2.5},{-8,4}},false));
    } else loop.segments.push_back(c);
    loop.segments.push_back(draftLine({-8,4},{-8,-4}));
    auto body=makeExtrusion(frame,{loop,{}},5.);
    std::vector<FaceId> selected;
    for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Extrusion) selected.push_back(f);
    BodyHistory history;
    const double z=reverse ? 5. : 0.;
    auto out=draftFaces(body,selected,frame.toGlobal({0,0,z}),(reverse ? -1. : 1.)*frame.zDir(),std::atan(.3),&history);
    checkProfileDraft(out);
    FK_CHECK(selected.size()==(both ? 4 : 3));
    for (auto f : selected) {
        const auto ids=history.descendants(EntityKind::Face,0,f.index);
        FK_CHECK(ids.size()==1);
        const auto loop=out.face(FaceId(ids.at(0))).loops.front();
        for (auto fin : body.loopFins(body.face(f).loops.front())) {
            const auto p=body.vertex(body.finStart(fin)).point;
            if (std::abs(frame.toLocal(p).z()-z)<linearResolution()) {
                bool found=false;
                for (auto use : out.loopFins(loop))
                    if (distance(p,out.vertex(out.finStart(use)).point)<linearResolution()) found=true;
                FK_CHECK(found);
            }
        }
    }
    // Con due spigoli speculari le due confluenze coincidono.
    const bool same=both && !rational && shift==0.;
    int peaks=0;
    for (auto v : out.vertices()) {
        const double h=frame.toLocal(out.vertex(v).point).z();
        if (h<=linearResolution() || h>=5.-linearResolution()) continue;
        ++peaks;
        int valence=0;
        for (auto e : out.edges()) if (out.edgeStart(e)==v || out.edgeEnd(e)==v) ++valence;
        FK_CHECK(valence==(same ? 4 : 3));
    }
    FK_CHECK(peaks==(both && !same ? 2 : 1));
}

FK_TEST(DraftTripleJunction) {
    for (bool both : {false,true}) for (bool rational : {false,true}) for (double shift : {0.,.65})
        checkDraftJunction(Frame3(),both,rational,shift,both);
}

FK_TEST(DraftExtendedJunction) {
    const Frame3 frame({10,3,-8},{2,-3,1},{1,0,0});
    for (bool reverse : {false,true}) for (bool both : {false,true}) for (bool rational : {false,true})
        checkDraftJunction(frame,both,rational,.85,reverse);
}

FK_TEST(DraftTrimmedConicEnds) {
    const Frame3 frame({10,3,-8},{2,-3,1},{1,0,0});
    auto box=makeBox(frame,18,14,5);
    std::vector<EdgeId> edges;
    for (double x : {0.,18.}) for (double y : {0.,14.})
        edges.push_back(nearestEdge(box,frame.toGlobal({x,y,2.5}),.01));
    for (bool smooth : {false,true}) {
        BlendProfileSpec spec;
        spec.rho=.2;
        spec.radii={1.,1.5,.8};
        spec.smooth=smooth;
        auto body=blendProfileEdges(box,edges,1.5,spec,false);
        for (double z : {0.,5.}) {
            const auto origin=frame.toGlobal({0,0,z});
            const auto pull=(z==5. ? -1. : 1.)*frame.zDir();
            auto out=draftFaces(body,draftSideFaces(body,pull),origin,pull,std::atan(.035));
            checkProfileDraft(out);
            int caps=0;
            for (auto f : out.faces()) {
                const auto &s=*out.face(f).surface;
                if (s.type()!=SurfaceType::BSpline) continue;
                ++caps;
                const auto u=s.uDomain();
                for (double h : {0.,5.}) {
                    const auto a=frame.toLocal(s.point(u.lo,h)),b=frame.toLocal(s.point(u.hi,h));
                    const double radius=z==0. ? 1. : .8;
                    // I due punti di tangenza scorrono sui piani. Dopo il
                    // taglio il contatto arretra rispetto alla tangente iniziale.
                    const double chord=distance(a,b);
                    if (h==0.) FK_CHECK_NEAR(chord,std::sqrt(2.)*radius,linearResolution());
                    else FK_CHECK(chord>std::sqrt(2.)*(radius-h*.035)+linearResolution());
                }
            }
            FK_CHECK(caps==4);
        }
    }
}

FK_TEST(DraftVariableConicFillet) {
    auto box=makeBox(Frame3(),12,10,5);
    for (double rho : {.33,.5,.56}) {
        BlendProfileSpec spec;
        spec.rho=rho;
        spec.radii={1.,1.5,.8};
        auto body=blendProfileEdges(box,{nearestEdge(box,{12,0,2.5},.01)},1.5,spec,false);
        int count=0;
        for (auto f : body.faces()) {
            const auto &s=*body.face(f).surface;
            if (s.type()!=SurfaceType::BSpline) continue;
            ++count;
            for (double z : {0.,2.5,5.}) for (double slope : {-.035,.035}) {
                const Vec3 origin{0,0,z},pull{0,0,z==5. ? -1. : 1.};
                BodyHistory history;
                auto out=draftFaces(body,{f},origin,pull,std::atan(slope),&history);
                checkProfileDraft(out);
                const auto ids=history.descendants(EntityKind::Face,0,f.index);
                FK_CHECK(ids.size()==1);
                const auto &support=*out.face(FaceId(ids.at(0))).surface;
                FK_CHECK(support.type()==SurfaceType::BSpline);
                const auto roots=planeRoots(*s.vIso(s.vDomain().lo),s.uDomain(),pull,dot(origin,pull),linearResolution()*.001);
                const auto arc=s.uIso(roots.parameters.at(0));
                for (double t : {.1,.5,.9}) {
                    const auto p=arc->point(arc->domain().lo+t*arc->domain().length());
                    FK_CHECK(projectPoint(support,p).distance<linearResolution());
                }
            }
        }
        FK_CHECK(count==1);
    }
}

FK_TEST(DraftConicCollapse) {
    const Frame3 frame({10,3,-8},{2,-3,1},{1,0,0});
    auto box=makeBox(frame,18,14,5);
    for (double rho : {.2,.5,.56}) {
        BlendProfileSpec spec;
        spec.rho=rho;
        spec.radii={1.,1.5,.8};
        auto body=blendProfileEdges(box,{nearestEdge(box,frame.toGlobal({18,0,2.5}),.01)},1.5,spec,false);
        FaceId blend;
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::BSpline) blend=f;
        FK_CHECK(blend.valid());
        for (double slope : {.165,.2,.35,-.35}) {
            const double z=slope<0. ? 5. : 0.;
            const auto origin=frame.toGlobal({0,0,z}),pull=frame.zDir();
            BodyHistory history;
            auto out=draftFaces(body,{blend},origin,pull,std::atan(slope),&history);
            checkProfileDraft(out);
            FK_CHECK(massProperties(out).volume>0.);
            const double radius=slope<0. ? .8 : 1.;
            const double weight=rho/(1.-rho);
            const double tip=rho>.4 ? radius : radius*(1.-rho)/(2.-std::sqrt(2.));
            const auto children=history.descendants(EntityKind::Face,0,blend.index);
            FK_CHECK(children.size()==(rho>.4 ? 2 : 1));
            const auto vertexAt=[&](Vec3 p) {
                for (auto v : out.vertices())
                    if (distance(out.vertex(v).point,frame.toGlobal(p))<linearResolution()) return true;
                return false;
            };
            FK_CHECK(vertexAt({18.-radius,0,z}));
            FK_CHECK(vertexAt({18.,radius,z}));
            if (tip<=5.*std::abs(slope)) {
                FK_CHECK(vertexAt({18.-tip,tip,z+tip/slope}));
                const double d=5.*std::abs(slope);
                FK_CHECK(vertexAt({18.-d,d,5.-z}));
            }
            if (rho>.4) {
                const double first=radius/(std::sqrt(2.)*weight);
                const double inset=.5*radius/(1.+weight)+first/std::sqrt(2.);
                FK_CHECK(vertexAt({18.-inset,inset,z+first/slope}));
            }
        }
    }
}

FK_TEST(DraftIndependentJunction) {
    const Frame3 frame({10,3,-8},{2,-3,1},{1,0,0});
    for (int count : {3,4,5,6}) for (bool reverse : {false,true}) {
        ProfileLoop loop;
        const double x=1.+13.*std::pow(1./std::tan(kPi/count),2),k=(4.-x)/3.;
        const auto p=[&](int i,double a,double b) {
            const double t=i*kTwoPi/count;
            return Vec2{a*std::cos(t)-b*std::sin(t),a*std::sin(t)+b*std::cos(t)};
        };
        const bool rational=count==3 && reverse;
        for (int i=0;i<count;++i) {
            loop.segments.push_back(draftSpline({p(i,x,-6),p(i,k,-2),p(i,k,2),p(i,x,6)},rational && i==0));
            loop.segments.push_back(draftLine(p(i,x,6),p((i+1)%count,x,-6)));
        }
        auto body=makeExtrusion(frame,{loop,{}},5.);
        std::vector<FaceId> selected;
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Extrusion) selected.push_back(f);
        const auto origin=frame.toGlobal({0,0,reverse ? 5. : 0.});
        const auto pull=(reverse ? -1. : 1.)*frame.zDir();
        BodyHistory history;
        auto out=draftFaces(body,selected,origin,pull,std::atan(.25),&history);
        checkProfileDraft(out);
        FK_CHECK(int(out.faces().size())==3*count+1);
        for (auto f : selected) FK_CHECK(history.descendants(EntityKind::Face,0,f.index).size()==1);
        int nodes=0;
        for (auto v : out.vertices()) {
            const auto p=out.vertex(v).point;
            const double h=dot(p-origin,pull);
            if (h<=linearResolution() || h>=5.-linearResolution()) continue;
            ++nodes;
            if (!rational) FK_CHECK(distance(p,origin+4.*pull)<linearResolution());
            int degree=0;
            for (auto e : out.edges()) if (out.edgeStart(e)==v || out.edgeEnd(e)==v) ++degree;
            FK_CHECK(degree==count);
        }
        FK_CHECK(nodes==1);
    }
}

FK_TEST(DraftAsymmetricConic) {
    const Frame3 frame({10,3,-8},{2,-3,1},{1,0,0});
    for (double a : {.7,1.3}) for (double weight : {.25,1.}) {
        auto arc=std::make_shared<BSplineCurve<2>>(2,std::vector<double>{0,0,0,1,1,1},
            std::vector<Vec2>{{-a,0},{0,0},{0,1}},std::vector<double>{1,weight,1});
        ProfileLoop loop{{draftLine({-8,0},{-a,0}),{arc,{0,1}},draftLine({0,1},{0,8}),
                          draftLine({0,8},{-8,8}),draftLine({-8,8},{-8,0})}};
        auto body=makeExtrusion(frame,{loop,{}},5.);
        FaceId side;
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Extrusion) side=f;
        FK_CHECK(side.valid());
        for (double d : {.8,1.2,1.8,-1.8}) {
            const double z=d<0. ? 5. : 0.;
            BodyHistory history;
            auto out=draftFaces(body,{side},frame.toGlobal({0,0,z}),frame.zDir(),std::atan(d/5.),&history);
            checkProfileDraft(out);
            const auto children=history.descendants(EntityKind::Face,0,side.index);
            const auto found=[&](Vec3 p) {
                for (auto v : out.vertices()) if (distance(out.vertex(v).point,frame.toGlobal(p))<linearResolution()) return true;
                return false;
            };
            FK_CHECK(found({-a,0,z}));
            FK_CHECK(found({0,1,z}));
            if (weight==1.) {
                FK_CHECK(children.size()==2);
                const double tip=std::max(a,1.);
                if (std::abs(d)>=tip) {
                    FK_CHECK(found({-tip,tip,z+5.*tip/d}));
                    FK_CHECK(found({-std::abs(d),std::abs(d),5.-z}));
                }
            } else FK_CHECK(children.size()==1);
        }
    }
}

FK_TEST(DraftZeroRadius) {
    const Frame3 frame({10,3,-8},{2,-3,1},{1,0,0});
    auto box=makeBox(frame,12,10,5);
    for (bool both : {false,true}) for (bool conic : {false,true}) {
        BlendProfileSpec spec;
        if (conic) spec.rho=.5;
        spec.radii={0.,1.5,both ? 0. : .8};
        auto body=blendProfileEdges(box,{nearestEdge(box,frame.toGlobal({12,0,2.5}),.01)},1.5,spec,false);
        FaceId side;
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::BSpline) side=f;
        FK_CHECK(side.valid());
        for (double z : {0.,2.5,5.}) for (double slope : {-.035,.035}) {
            BodyHistory history;
            const auto origin=frame.toGlobal({0,0,z});
            auto out=draftFaces(body,{side},origin,frame.zDir(),std::atan(slope),&history);
            checkProfileDraft(out);
            const bool pole=z==0. || (z==5. && both);
            const bool gone=pole && ((z==0.)==(slope>0.));
            const auto children=history.descendants(EntityKind::Face,0,side.index);
            FK_CHECK(children.size()==(gone ? 0 : 1));
            if (pole) {
                bool apex=false;
                for (auto v : out.vertices())
                    if (distance(out.vertex(v).point,frame.toGlobal({12,0,z}))<linearResolution()) apex=true;
                FK_CHECK(apex);
            } else {
                const auto &s=*body.face(side).surface;
                const auto roots=planeRoots(*s.vIso(s.vDomain().lo),s.uDomain(),frame.zDir(),dot(origin,frame.zDir()),linearResolution()*.001);
                const auto p=s.point(roots.parameters.at(0),s.vDomain().lo+.5*s.vDomain().length());
                FK_CHECK(projectPoint(*out.face(FaceId(children.at(0))).surface,p).distance<linearResolution());
            }
        }
    }
}

FK_TEST(DraftMultipleJunctions) {
    const Frame3 frame({10,3,-8},{2,-3,1},{1,0,0});
    for (int count : {4,5,6}) for (bool reverse : {false,true}) {
        ProfileLoop loop;
        const double x=1.+13.*std::pow(1./std::tan(kPi/count),2);
        const auto p=[&](int i,double a,double b) {
            const double t=i*kTwoPi/count;
            return Vec2{a*std::cos(t)-b*std::sin(t),a*std::sin(t)+b*std::cos(t)};
        };
        for (int i=0;i<count;++i) {
            const double k=(4.*(1.+.035*std::cos(i*2.7))-x)/3.;
            loop.segments.push_back(draftSpline({p(i,x,-6),p(i,k,-2),p(i,k,2),p(i,x,6)},false));
            loop.segments.push_back(draftLine(p(i,x,6),p((i+1)%count,x,-6)));
        }
        auto body=makeExtrusion(frame,{loop,{}},5.);
        std::vector<FaceId> selected;
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Extrusion) selected.push_back(f);
        const auto origin=frame.toGlobal({0,0,reverse ? 5. : 0.});
        const auto pull=(reverse ? -1. : 1.)*frame.zDir();
        BodyHistory history;
        auto out=draftFaces(body,selected,origin,pull,std::atan(.25),&history);
        checkProfileDraft(out);
        FK_CHECK(int(out.faces().size())==3*count+1);
        for (auto f : selected) FK_CHECK(history.descendants(EntityKind::Face,0,f.index).size()==1);
        int nodes=0;
        for (auto v : out.vertices()) {
            const auto p=out.vertex(v).point;
            const double h=dot(p-origin,pull);
            if (h<=linearResolution() || h>=5.-linearResolution()) continue;
            ++nodes;
            // Il nodo deve essere interno anche rispetto ai fianchi
            // che non confluiscono in quel punto.
            const auto local=frame.toLocal(p);
            for (int i=0;i<count;++i) {
                const double t=i*kTwoPi/count;
                const double a=local.x()*std::cos(t)+local.y()*std::sin(t);
                const double b=-local.x()*std::sin(t)+local.y()*std::cos(t);
                const double start=1.+.035*std::cos(i*2.7),k=(x-start)/36.;
                double l=-6.,r=6.;
                for (int j=0;j<48;++j) {
                    const double y=.5*(l+r);
                    if (y+.25*h*2.*k*y/std::hypot(1.,2.*k*y)<b) l=y;
                    else r=y;
                }
                FK_CHECK(a<=start+k*l*l-.25*h/std::hypot(1.,2.*k*l)+linearResolution());
            }
            int degree=0;
            for (auto e : out.edges()) if (out.edgeStart(e)==v || out.edgeEnd(e)==v) ++degree;
            FK_CHECK(degree==3);
        }
        FK_CHECK(nodes==count-2);
    }
}

FK_TEST(DraftPerforatedNetwork) {
    const Frame3 frame({10,3,-8},{2,-3,1},{1,0,0});
    enum Case { Tangency, CentralIsland, OnCap, Arms, Ring, Crossings };
    for (int count : {3,4,5}) for (auto mode : {Tangency,CentralIsland,OnCap,Arms,Ring,Crossings}) {
        const double x=1.+13.*std::pow(1./std::tan(kPi/count),2),k=(4.-x)/3.;
        const auto p=[&](double i,double a,double b) {
            const double t=i*kTwoPi/count;
            return Vec2{a*std::cos(t)-b*std::sin(t),a*std::sin(t)+b*std::cos(t)};
        };
        ProfileRegion profile;
        const auto hole=[&](Vec2 q,double r) {
            auto c=std::make_shared<Circle<2>>(q,Vec2{1,0},Vec2{0,-1},r);
            profile.holes.push_back(ProfileLoop{{{c,{0.,kTwoPi}}}});
        };
        for (int i=0;i<count;++i) {
            profile.outer.segments.push_back(draftSpline({p(i,x,-6),p(i,k,-2),p(i,k,2),p(i,x,6)},false));
            profile.outer.segments.push_back(draftLine(p(i,x,6),p(i+1,x,-6)));
            if (mode==Arms || mode==Ring) hole(p(i+.5,.8*std::hypot(x,6.),0),.12);
            if (mode==Crossings) hole(p(i+.5,1.3,0),.15);
        }
        if (mode==Ring || mode==CentralIsland) hole({},.25);
        auto body=makeExtrusion(frame,profile,5.);
        std::vector<FaceId> selected;
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Extrusion) selected.push_back(f);
        // Il primo contatto è alla distanza della tangente parallela alla bisettrice.
        const double advance=mode==Tangency ? 4.*std::sin(kPi/count)/13. :
                             mode==CentralIsland ? .55 : mode==OnCap ? 1. : 1.25;
        BodyHistory history;
        auto out=draftFaces(body,selected,frame.origin(),frame.zDir(),std::atan(advance/5.),&history);
        checkProfileDraft(out);
        int regions=0,holes=0;
        for (auto f : out.faces()) {
            const auto &face=out.face(f);
            if (face.surface->type()!=SurfaceType::Plane ||
                std::abs(dot(face.surface->normal(0,0),frame.zDir()))<.99 ||
                frame.toLocal(face.surface->point(0,0)).z()<4.) continue;
            ++regions;
            holes+=int(face.loops.size())-1;
        }
        FK_CHECK(regions==count+(mode==Tangency || mode==CentralIsland));
        // A tre bracci il taglio supera anche i fori periferici.
        const int surviving=(mode==Arms || mode==Ring) && count>3 ? count : 0;
        FK_CHECK(holes==(mode==CentralIsland ? 1 : surviving));
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Cylinder)
            FK_CHECK(!history.deleted(EntityKind::Face,0,f.index));
    }
}

FK_TEST(DraftFiveBores) {
    ProfileLoop loop{{draftSpline({{-8,-4},{-4,0},{4,0},{8,-4}},false),draftLine({8,-4},{8,4}),
                      draftSpline({{8,4},{4,0},{-4,0},{-8,4}},false),draftLine({-8,4},{-8,-4})}};
    for (double y : {0.,.2}) {
        ProfileRegion profile{loop,{}};
        for (double x : {-3.7,-1.2,0.,1.2,3.7}) {
            auto c=std::make_shared<Circle<2>>(Vec2{x,y},Vec2{1,0},Vec2{0,-1},.4);
            profile.holes.push_back(ProfileLoop{{{c,{0.,kTwoPi}}}});
        }
        auto body=makeExtrusion(Frame3(),profile,5.);
        std::vector<FaceId> selected;
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Extrusion) selected.push_back(f);
        BodyHistory history;
        auto out=draftFaces(body,selected,{},{0,0,1},std::atan(.4),&history);
        checkProfileDraft(out);
        FK_CHECK(out.faces().size()==12);
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Cylinder)
            FK_CHECK(!history.deleted(EntityKind::Face,0,f.index));
    }
}

FK_TEST(DraftArcThroughHoles) {
    for (bool rev : {false,true}) for (const Frame3 &frame : {Frame3(),Frame3({10,3,-8},{2,-3,1},{1,0,0}),
                                                            Frame3({-45,100,21},{1,2,-1},{1,0,0})}) {
        auto arc=std::make_shared<Circle<2>>(Vec2{8,2},Vec2{1,0},Vec2{0,1},2.);
        ProfileLoop loop{{draftLine({0,0},{8,0}),{arc,{-kHalfPi,0.}},draftLine({10,2},{10,8}),
                          draftLine({10,8},{0,8}),draftLine({0,8},{0,0})}};
        ProfileRegion profile{loop,{}};
        for (double x : {2.,4.,6.}) {
            auto c=std::make_shared<Circle<2>>(Vec2{x,1.},Vec2{1,0},Vec2{0,-1},.4);
            profile.holes.push_back(ProfileLoop{{{c,{0.,kTwoPi}}}});
        }
        for (bool rounded : {true,false}) {
            if (!rounded) profile.outer={{draftLine({0,0},{10,0}),draftLine({10,0},{10,8}),
                                         draftLine({10,8},{0,8}),draftLine({0,8},{0,0})}};
            auto body=makeExtrusion(frame,profile,4.);
            FaceId side;
            std::vector<FaceId> holes;
            for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Cylinder) {
                if (body.face(f).loops.size()==1) side=f;
                else holes.push_back(f);
            }
            if (!rounded) for (auto f : body.faces()) {
                const auto &surface=*body.face(f).surface;
                if (surface.type()==SurfaceType::Plane && std::abs(dot(surface.normal(0,0),frame.yDir()))>.99 &&
                    std::abs(frame.toLocal(surface.point(0,0)).y())<linearResolution()) side=f;
            }
            FK_CHECK(side.valid() && holes.size()==3);
            for (double slope : {.149,.15,.151,.25,.349,.35,.351,.45,.5,.6}) {
                BodyHistory history;
                auto out=draftFaces(body,{side},frame.toGlobal({0,0,rev ? 4. : 0.}),frame.zDir()*(rev ? -1. : 1.),std::atan(slope),&history);
                checkProfileDraft(out);
                for (auto f : holes) FK_CHECK(!history.deleted(EntityKind::Face,0,f.index));
                int loops=0;
                for (auto f : out.faces()) {
                    const auto &face=out.face(f);
                    if (face.surface->type()==SurfaceType::Plane && std::abs(dot(face.surface->normal(0,0),frame.zDir()))>.99 &&
                        std::abs(frame.toLocal(face.surface->point(0,0)).z()-(rev ? 0. : 4.))<.01) loops+=int(face.loops.size());
                }
                FK_CHECK(loops==(slope<.15 ? 4 : 1));
                if (slope==.15 || slope==.35) {
                    int touches=0;
                    for (auto v : out.vertices()) {
                        const auto p=frame.toLocal(out.vertex(v).point);
                        if (std::abs(p.z()-(rev ? 0. : 4.))<linearResolution() && std::abs(p.y()-4.*slope)<linearResolution()
                            && p.x()>1. && p.x()<7.) ++touches;
                    }
                    FK_CHECK(touches==3);
                }
            }
        }
    }
}

FK_TEST(DraftThreeBoresTouch) {
    ProfileLoop outer{{draftLine({0,0},{26,0}),draftLine({26,0},{26,14}),draftLine({26,14},{0,14}),draftLine({0,14},{0,0})}};
    const auto hole=[](double x) {
        auto circle=std::make_shared<Circle<2>>(Vec2{x,7},Vec2{1,0},Vec2{0,-1},2.);
        return ProfileLoop{{{circle,{0.,kTwoPi}}}};
    };
    const auto body=makeExtrusion(Frame3(),{outer,{hole(8.),hole(14.),hole(20.)}},5.);
    std::vector<FaceId> selected;
    for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Cylinder) selected.push_back(f);
    FK_CHECK(selected.size()==3);
    BodyHistory history;
    const auto result=draftFaces(body,selected,{},{0,0,1},std::atan(.2),&history);
    checkProfileDraft(result);
    for (auto f : selected) FK_CHECK(!history.deleted(EntityKind::Face,0,f.index));
    for (auto f : result.faces()) {
        const auto &face=result.face(f);
        if (face.surface->type()!=SurfaceType::Plane) continue;
        const double n=face.surface->normal(0,0).z()*(face.sense ? 1. : -1.);
        if (std::abs(n)>.99) FK_CHECK(face.loops.size()==(n>0. ? 2u : 4u));
    }
}

FK_TEST(DraftConcavePole) {
    const Frame3 frame({10,3,-8},{2,-3,1},{1,0,0});
    const auto polygon=[](std::vector<Vec2> pts) {
        ProfileLoop loop;
        for (std::size_t i=0;i<pts.size();++i)
            loop.segments.push_back(draftLine(pts[i],pts[(i+1)%pts.size()]));
        return loop;
    };
    ProfileRegion region{polygon({{0,0},{12,0},{12,5},{6,5},{6,10},{0,10}}),{}};
    for (bool hole : {false,true}) {
        if (hole) region.holes.push_back(polygon({{2,2},{2,4},{4,4},{4,2}}));
        auto blank=makeExtrusion(frame,region,5.);
        for (bool conic : {false,true}) {
            BlendProfileSpec spec;
            if (conic) spec.rho=.5;
            spec.radii={0.,1.5,0.};
            auto body=blendProfileEdges(blank,{nearestEdge(blank,frame.toGlobal({12,0,2.5}),.01),
                                               nearestEdge(blank,frame.toGlobal({0,10,2.5}),.01)},1.5,spec,false);
            std::vector<FaceId> sides;
            for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::BSpline) sides.push_back(f);
            FK_CHECK(sides.size()==2);
            for (double z : {0.,5.}) for (double slope : {-.035,.035}) {
                BodyHistory history;
                auto out=draftFaces(body,sides,frame.toGlobal({0,0,z}),frame.zDir(),std::atan(slope),&history);
                checkProfileDraft(out);
                for (auto side : sides)
                    FK_CHECK(history.descendants(EntityKind::Face,0,side.index).size()==((z==0.)==(slope>0.) ? 0 : 1));
            }
        }
    }
}

FK_TEST(DraftRadialFamily) {
    for (bool triple : {false,true}) for (double dx : {0.,.35}) for (double sign : {1.,-1.}) {
        const Frame3 frame({10,3,-8},{2,-3,1},{1,0,0});
        const int degree=triple ? 6 : 4;
        std::vector<double> knots(degree+1,0.);
        knots.resize(2*(degree+1),1.);
        const BernsteinPolynomial u({-4.-dx,4.-dx}),v({-4.,4.});
        const auto x=(u*u).elevated(degree),y=(v*v).elevated(degree);
        const auto xx=(u*u*u*u).elevated(degree),yy=(v*v*v*v).elevated(degree);
        const auto xxx=u*u*u*u*u*u,yyy=v*v*v*v*v*v;
        std::vector<Vec3> poles;
        for (int i=0;i<=degree;++i) for (int j=0;j<=degree;++j) {
            const double a=x.coefficients()[i],b=y.coefficients()[j];
            const double ab=xx.coefficients()[i]+yy.coefficients()[j]+2*a*b;
            const double cube=xxx.coefficients()[i]+yyy.coefficients()[j]+3*(xx.coefficients()[i]*b+yy.coefficients()[j]*a);
            const double z=triple ? (cube-14*ab+49*(a+b)-36)/1000. : (ab-10*(a+b)+9)/100.;
            poles.push_back(frame.toGlobal({8.*i/degree-4,8.*j/degree-4,z}));
        }
        auto body=draftPatch(std::make_shared<BSplineSurface>(degree,degree,knots,knots,degree+1,degree+1,poles));
        BodyHistory history;
        auto out=draftFaces(body,body.faces(),frame.origin(),sign*frame.zDir(),sign*.4,&history);
        checkProfileDraft(out);
        int ridges=0;
        for (auto e : out.edges()) if (out.edge(e).curve->type()==CurveType::Circle) {
            ++ridges;
            const auto p=frame.toLocal(out.edge(e).curve->point(0.));
            const double radius=std::hypot(p.x()-dx,p.y());
            FK_CHECK_NEAR(std::abs(p.z()),(triple ? .5 : 1.)/std::tan(.4),linearResolution());
            FK_CHECK_NEAR(triple ? std::abs(radius-2.) : radius,triple ? .5 : 2.,linearResolution());
        }
        FK_CHECK(ridges==(triple ? 2 : 1));
        double area=0.;
        for (auto f : out.faces()) {
            FK_CHECK(out.face(f).surface->type()==SurfaceType::Cone);
            area+=faceArea(out,f);
        }
        FK_CHECK(out.faces().size()==(triple ? 3 : 2));
        FK_CHECK_NEAR(area,64./std::sin(.4),1.e-5);
    }
}

FK_TEST(DraftSingularGrid) {
    const std::vector<double> k{0,0,0,0,1,1,1,1};
    const BernsteinPolynomial t({-1.,1.});
    const auto a=(t*t).elevated(3),b=t.elevated(3),c=t*t*t;
    std::vector<Vec3> poles;
    for (int i=0;i<4;++i) for (int j=0;j<4;++j)
        poles.push_back({2.*i-3,2.*j-3,a.coefficients()[i]*b.coefficients()[j]+.4*c.coefficients()[i]*a.coefficients()[j]});
    auto body=draftPatch(std::make_shared<BSplineSurface>(3,3,k,k,4,4,poles));
    auto out=draftFaces(body,body.faces(),{},{0,0,1},.4);
    checkProfileDraft(out);
    FK_CHECK(out.faces().size()==8);
}

FK_TEST(DraftHighOrderNecks) {
    for (int degree : {4,6,8}) for (double offset : {0.,.13,.19,-.17}) {
        const auto side=[&](double sign) -> ProfileSegment {
            std::vector<double> knots(degree+1,0.);
            knots.resize(2*(degree+1),1.);
            std::vector<Vec2> poles;
            const BernsteinPolynomial t({-sign-offset,sign-offset});
            auto power=t;
            for (int i=1;i<degree;++i) power=power*t;
            for (int i=0;i<=degree;++i)
                poles.push_back({sign*(12.*i/degree-6),-sign*(1.+power.coefficients()[i])});
            return {std::make_shared<BSplineCurve<2>>(degree,knots,poles),{0,1}};
        };
        auto a=side(1),b=side(-1);
        ProfileLoop loop{{a,draftLine(a.end(),b.start()),b,draftLine(b.end(),a.start())}};
        auto body=makeExtrusion(Frame3(),{loop,{}},5.);
        std::vector<FaceId> selected;
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::Extrusion) selected.push_back(f);
        for (double slope : {.199,.2,.201,.22,.25}) {
            if (offset!=0. && slope!=.2) continue;
            auto out=draftFaces(body,selected,{},{0,0,1},std::atan(slope));
            checkProfileDraft(out);
            FK_CHECK(out.faces().size()==(slope<.2 ? 6 : 7));
            if (slope==.2) {
                int tips=0;
                for (auto v : out.vertices()) if (distance(out.vertex(v).point,{6.*offset,0,5})<linearResolution()) ++tips;
                FK_CHECK(tips==1);
            }
        }
    }
}

FK_TEST(DraftClipRound) {
    auto arc=std::make_shared<Circle<2>>(Vec2{1,2},Vec2{1,0},Vec2{0,1},2.);
    for (double height : {3.,8.}) {
        ProfileLoop loop{{draftLine({0,0},{1,0}),{arc,{-kHalfPi,0.}},draftLine({3,2},{3,height}),
                          draftLine({3,height},{0,height}),draftLine({0,height},{0,0})}};
        for (const auto &frame : {Frame3(),Frame3({-2,7,5},{1,2,-1},{1,0,0})}) {
            auto body=makeExtrusion(frame,{loop,{}},4.);
            std::vector<FaceId> sides;
            FaceId round;
            for (auto f : body.faces()) {
                const auto &s=*body.face(f).surface;
                if (s.type()==SurfaceType::Cylinder) round=f;
                else if (height==3. && std::abs(dot(s.normal(0,0),frame.yDir()))>.99 &&
                         frame.toLocal(s.point(0,0)).y()>2.99) sides.push_back(f);
                else if (std::abs(dot(s.normal(0,0),frame.xDir()))>.99 &&
                         std::abs(frame.toLocal(s.point(0,0)).x())<linearResolution()) sides.push_back(f);
            }
            sides.push_back(round);
            for (double sign : {1.,-1.}) for (double slope : {.25,.251,.3,.35}) {
                BodyHistory history;
                auto out=draftFaces(body,sides,frame.toGlobal({0,0,sign>0 ? 0. : 4.}),sign*frame.zDir(),std::atan(slope),&history);
                checkProfileDraft(out);
                const auto ids=history.descendants(EntityKind::Face,0,round.index);
                FK_CHECK(ids.size()==1);
                FK_CHECK(massProperties(out).volume<massProperties(body).volume);
                for (auto f : sides) FK_CHECK(!history.deleted(EntityKind::Face,0,f.index));
                for (auto id : ids) FK_CHECK(out.face(FaceId(id)).surface->type()==SurfaceType::Cone);
            }
        }
    }
}

FK_TEST(DraftClipVariableRound) {
    const Frame3 frame({10,3,-8},{2,-3,1},{1,0,0});
    auto stock=makeBox(frame,3.,8.,4.);
    BlendProfileSpec spec;
    spec.radii={2.,1.5,2.};
    auto body=blendProfileEdges(stock,{nearestEdge(stock,frame.toGlobal({3,0,2}),.01)},2.,spec,false);
    std::vector<FaceId> sides;
    for (auto f : body.faces()) {
        const auto &s=*body.face(f).surface;
        if (s.type()==SurfaceType::BSpline || (std::abs(dot(s.normal(0,0),frame.xDir()))>.99 &&
             std::abs(frame.toLocal(s.point(0,0)).x())<linearResolution())) sides.push_back(f);
    }
    FK_CHECK(sides.size()==2);
    for (double sign : {1.,-1.}) {
        BodyHistory history;
        auto out=draftFaces(body,sides,frame.toGlobal({0,0,sign>0 ? 0. : 4.}),sign*frame.zDir(),std::atan(.3),&history);
        checkProfileDraft(out);
        int cones=0;
        for (auto f : out.faces()) if (out.face(f).surface->type()==SurfaceType::Cone) ++cones;
        FK_CHECK(cones==1);
        for (auto f : sides) FK_CHECK(!history.deleted(EntityKind::Face,0,f.index));
    }
}

FK_TEST(DraftSolidRidges) {
    for (bool radial : {false,true}) for (double weight : {1.,1.2}) {
        if (radial && weight!=1.) continue;
        const int n=radial ? 4 : 3;
        std::vector<double> knots(n+1,0.);
        knots.resize(2*(n+1),1.);
        const BernsteinPolynomial t({-1.,1.});
        const auto sq=(t*t).elevated(n),quartic=t*t*t*t,cube=t*t*t;
        std::vector<Vec3> poles;
        for (int i=0;i<=n;++i) for (int j=0;j<=n;++j) {
            const double a=sq.coefficients()[i],b=sq.coefficients()[j];
            const double h=radial ? (256*(quartic.coefficients()[i]+quartic.coefficients()[j]+2*a*b)-160*(a+b)+9)/100. :
                a*(2.*j/n-1.)+.4*cube.coefficients()[i]*b;
            poles.push_back({8.*i/n-4.,8.*j/n-4.,h});
        }
        std::vector<double> weights;
        if (weight!=1.) for (int i=0;i<=n;++i) for (int j=0;j<=n;++j)
            weights.push_back(std::pow(weight,i-j));
        auto roof=std::make_shared<BSplineSurface>(n,n,knots,knots,n+1,n+1,poles,weights);
        auto body=makeBox(Frame3({-4,-4,-12},{0,0,1},{1,0,0}),8.,8.,12.);
        FaceId cap;
        for (auto f : body.faces()) if (body.face(f).surface->point(0,0).z()>-1. &&
            std::abs(body.face(f).surface->normal(0,0).z())>.99) cap=f;
        const auto uv=[](Vec3 p){return Vec2{(p.x()+4.)/8.,(p.y()+4.)/8.};};
        body.face(cap).surface=roof;
        body.face(cap).sense=true;
        for (auto v : body.vertices()) {
            auto &p=body.vertex(v).point;
            if (p.z()>-1.) p=roof->point(uv(p).x(),uv(p).y());
        }
        for (auto f : body.fins()) body.fin(f).pcurve.reset();
        for (auto id : body.edges()) {
            auto &e=body.edge(id);
            const auto p=body.vertex(body.edgeStart(id)).point,q=body.vertex(body.edgeEnd(id)).point;
            if (p.z()>-10. && q.z()>-10.) {
                const auto a=uv(p),b=uv(q);
                e.curve=a.x()==b.x() ? roof->uIso(a.x()) : roof->vIso(a.y());
                e.range={0.,1.};
                if (a.x()+a.y()>b.x()+b.y()) {
                    e.curve=reversedCurve(e.curve);
                    e.range={-1.,0.};
                }
                const auto f=body.finFace(e.forward)==cap ? e.forward : e.backward;
                body.fin(f).pcurve=std::make_shared<Line<2>>(a-e.range.lo*(b-a),b-a);
            } else {
                e.curve=std::make_shared<Line<3>>(p,q-p);
                e.range={0.,norm(q-p)};
            }
        }
        FK_CHECK(computePCurves(body)==0);
        checkProfileDraft(body);
        for (double rot : {0.,.7,-1.2}) for (double sign : {1.,-1.}) {
            const auto pose=Transform3::translation({12,-7,31})*Transform3::rotation({},{1,1,0},rot);
            BodyHistory history;
            auto out=draftFaces(transformBody(body,pose),{cap},pose.applyToPoint({}),
                                pose.applyToVector({0,0,sign}),sign*.4,&history);
            checkProfileDraft(out);
            FK_CHECK(history.descendants(EntityKind::Face,0,cap.index).size()==(radial ? 2 : 8));
            for (auto f : body.faces()) FK_CHECK(!history.deleted(EntityKind::Face,0,f.index));
            FK_CHECK(massProperties(out).volume>0.);
            if (!radial) FK_CHECK_NEAR(massProperties(out).volume,768.,1.e-6);
            for (double angle : {.06,.08}) {
                const double t=std::tan(angle);
                BodyHistory trimmed;
                auto cut=draftFaces(transformBody(body,pose),{cap},pose.applyToPoint({}),
                                    pose.applyToVector({0,0,sign}),sign*angle,&trimmed);
                checkProfileDraft(cut);
                FK_CHECK(cut.shells().size()==(radial ? 2 : 1));
                FK_CHECK(trimmed.descendants(EntityKind::Face,0,cap.index).size()==(radial ? 2 : 6));
                for (auto f : body.faces()) FK_CHECK(!trimmed.deleted(EntityKind::Face,0,f.index));
                // Volume sotto la calotta integra, più il materiale sotto
                // il piano di taglio (due cunei o una gola anulare).
                // Integrale di r−3 sul quadrato, corretto di 2(2−r) nel disco di raggio 2.
                const double integral=radial ? 256./3*(std::sqrt(2.)+std::asinh(1.))-192.+16*std::acos(-1.)/3 : 0.;
                const double removed=radial ? 4*std::acos(-1.)*std::pow(1.-12*t,2)
                                            : 2*std::pow(4.-12*t,3)/3;
                FK_CHECK_NEAR(massProperties(cut).volume,768.+(integral+removed)/t,1.e-6);
            }
        }
    }
}

namespace {
std::shared_ptr<BSplineSurface> ringPatch(const std::vector<Vec3> &rings,bool oval=false,bool tilted=false) {
    const int n=2*int(rings.size());
    std::vector<double> knots(n+1,0.);
    knots.resize(2*(n+1),1.);
    std::vector<double> h((n+1)*(n+1));
    const int base=tilted ? 3 : 2;
    const int combinations=int(std::pow(base,rings.size()));
    for (int mask=0;mask<combinations;++mask) {
        int terms=mask;
        BernsteinPolynomial u({1.}),v({1.});
        for (int k=0;k<int(rings.size());++k,terms/=base) {
            const auto &p=rings[k];
            const double cy=oval ? (tilted ? .1*k : 0.) : p.y();
            const BernsteinPolynomial x({-4.-p.x(),4.-p.x()}),y({-4.-cy,4.-cy});
            if (oval) {
                const double r=tilted ? .25+.45*k : 0.,c=std::cos(r),s=std::sin(r);
                const double A=1./(p.y()*p.y()),B=1./(p.z()*p.z());
                if (terms%base==0) u=u*((x*x)*(c*c*A+s*s*B)-BernsteinPolynomial({1.}));
                else if (terms%base==1) v=v*y*y*(s*s*A+c*c*B);
                else {u=u*x*(2*c*s*(A-B));v=v*y;}
            } else {
                if (mask&(1<<k)) u=u*(x*x-BernsteinPolynomial({p.z()*p.z()}));
                else v=v*y*y;
            }
        }
        u=u.elevated(n);
        v=v.elevated(n);
        for (int i=0;i<=n;++i) for (int j=0;j<=n;++j)
            h[i*(n+1)+j]+=u.coefficients()[i]*v.coefficients()[j];
    }
    std::vector<Vec3> poles;
    for (int i=0;i<=n;++i) for (int j=0;j<=n;++j)
        poles.push_back({8.*i/n-4.,8.*j/n-4.,h[i*(n+1)+j]/(oval ? 10. : std::pow(10.,rings.size()))});
    return std::make_shared<BSplineSurface>(n,n,knots,knots,n+1,n+1,poles);
}

Body roofBody(SurfacePtr roof,SurfacePtr floor,FaceId &cap) {
    auto body=makeBox(Frame3({-4,-4,-12},{0,0,1},{1,0,0}),8.,8.,12.);
    FaceId bottom;
    for (auto f : body.faces()) if (body.face(f).surface->point(0,0).z()<-11. &&
        std::abs(body.face(f).surface->normal(0,0).z())>.99) bottom=f;
    if (floor) {
        body.face(bottom).surface=floor;
        body.face(bottom).sense=false;
    }
    for (auto f : body.faces()) if (body.face(f).surface->point(0,0).z()>-1. &&
        std::abs(body.face(f).surface->normal(0,0).z())>.99) cap=f;
    const auto uv=[](Vec3 p){return Vec2{(p.x()+4.)/8.,(p.y()+4.)/8.};};
    const auto floorUV=[&](Vec3 p) {
        if (floor->type()==SurfaceType::Cylinder) return Vec2{std::asin(p.x()/10.),p.y()};
        return uv(p);
    };
    body.face(cap).surface=roof;
    body.face(cap).sense=true;
    for (auto v : body.vertices()) {
        auto &p=body.vertex(v).point;
        if (p.z()>-1.) p=roof->point(uv(p).x(),uv(p).y());
        else if (floor) p=floor->point(floorUV(p).x(),floorUV(p).y());
    }
    for (auto f : body.fins()) body.fin(f).pcurve.reset();
    for (auto id : body.edges()) {
        auto &e=body.edge(id);
        const auto p=body.vertex(body.edgeStart(id)).point,q=body.vertex(body.edgeEnd(id)).point;
        const auto left=body.finFace(e.forward),right=body.finFace(e.backward);
        if (left==cap || right==cap || (floor && (left==bottom || right==bottom))) {
            const auto f=left==cap || left==bottom ? e.forward : e.backward;
            const auto &patch=body.finFace(f)==cap ? roof : floor;
            const auto a=body.finFace(f)==cap ? uv(p) : floorUV(p);
            const auto b=body.finFace(f)==cap ? uv(q) : floorUV(q);
            e.curve=a.x()==b.x() ? patch->uIso(a.x()) : patch->vIso(a.y());
            const int axis=a.x()==b.x() ? 1 : 0;
            e.range={std::min(a[axis],b[axis]),std::max(a[axis],b[axis])};
            if (a.x()+a.y()>b.x()+b.y()) {
                e.curve=reversedCurve(e.curve);
                e.range={-e.range.hi,-e.range.lo};
            }
            body.fin(f).pcurve=std::make_shared<Line<2>>(a-e.range.lo*normalized(b-a),b-a);
        } else {
            e.curve=std::make_shared<Line<3>>(p,q-p);
            e.range={0.,norm(q-p)};
        }
    }
    FK_CHECK(computePCurves(body)==0);
    checkProfileDraft(body);
    return body;
}

SurfacePtr bowl(double factor) {
    std::vector<Vec3> poles;
    if (factor==1.) return std::make_shared<CylindricalSurface>(Frame3({0,0,-22},{0,1,0},{0,0,1}),10.);
    std::vector<double> knots{0,0,0,1,1,1};
    for (int i=0;i<3;++i) for (int j=0;j<3;++j)
        poles.push_back({4.*i-4.,4.*j-4.,-12.+factor*((i==1 ? -1. : 1.)+(j==1 ? -1. : 1.))});
    return std::make_shared<BSplineSurface>(2,2,knots,knots,3,3,poles);
}
}

// Ogni terna contiene centro XY e raggio di un fattore della quota.
FK_TEST(DraftRingNetwork) {
    for (const auto &rings : std::vector<std::vector<Vec3>>{
         {{0,0,3},{1.6,1.2,1}},{{0,0,3},{-.6,0,.6},{.7,0,.7}},
         {{0,0,3},{-1,0,.5},{1,0,.5},{0,1,.5},{0,-1,.5}},
         {{0,0,3},{.45,.3,1}},{{0,0,3},{.45,.15,.035}},{{0,0,3},{1.,0,1.}},{{0,0,3},{.35,.2,2},{.1,-.2,1}},
         {{0,0,3},{-1,0,.65},{1,0,.65}},{{0,0,3},{-1.1,.2,.6},{1,-.2,.7}},
         {{0,0,3},{-1,-.5,.55},{1,-.5,.6},{.1,1,.65}}}) {
        auto roof=ringPatch(rings);
        auto sheet=draftPatch(roof);
        for (double sign : {1.,-1.}) {
            BodyHistory history;
            const auto pose=Transform3::translation({1210,-700,3100})*Transform3::rotation({},{1,1,0},.7);
            auto out=draftFaces(transformBody(sheet,pose),sheet.faces(),pose.applyToPoint({}),
                                pose.applyToVector({0,0,sign}),sign*.4,&history);
            checkProfileDraft(out);
            FK_CHECK(history.descendants(EntityKind::Face,0,sheet.faces().front().index).size()==rings.size());
            std::map<int,int> degree;
            for (auto e : out.edges()) if (!out.isLaminar(e)) {
                ++degree[out.edgeStart(e).index];
                ++degree[out.edgeEnd(e).index];
                const auto &edge=out.edge(e);
                for (double t : {.1,.5,.9}) {
                    const auto p=pose.inverted().applyToPoint(edge.curve->point(t));
                    // La cresta è equidistante dalle due tracce più vicine.
                    std::vector<double> distances;
                    for (auto ring : rings)
                        distances.push_back(std::abs(std::hypot(p.x()-ring.x(),p.y()-ring.y())-ring.z()));
                    std::sort(distances.begin(),distances.end());
                    FK_CHECK_NEAR(distances[0],distances[1],linearResolution());
                    FK_CHECK_NEAR(distances[0],std::abs(p.z()*std::tan(.4)),linearResolution());
                }
            }
            const auto nodes=std::count_if(degree.begin(),degree.end(),[](auto p){return p.second==3;});
            if (rings.size()==5) {
                FK_CHECK(nodes==4);
                FK_CHECK(std::count_if(degree.begin(),degree.end(),[](auto p){return p.second==4;})==1);
            } else {
                const bool nested=rings.size()==2 || rings[1].z()>=1.;
                FK_CHECK(nodes==(nested ? 0 : 2*int(rings.size())-4));
            }
        }
    }
}

FK_TEST(DraftAtlasRidges) {
    for (bool along : {false,true}) for (bool solid : {false,true}) {
        auto roof=ringPatch({{0,0,3},{-1,0,.65},{1,0,.7}});
        const auto parts=splitPatch(*roof,along);
        auto piece=[&](const BSplineSurface &s,double k){
            const int n=s.uDegree();
            std::vector<double> knots(n+1,0.);
            knots.resize(2*(n+1),1.);
            const int nu=along ? n+2 : n,nv=along ? n : n+2;
            std::vector<double> raised(n+3,0.);
            raised.resize(2*(n+3),1.);
            std::vector<Vec3> poles((nu+1)*(nv+1));
            const BernsteinPolynomial factor(k>0 ? std::vector<double>{1.,1.,1.+k} :
                                                   std::vector<double>{1.-k,1.,1.});
            for (int j=0;j<=n;++j) {
                std::vector<double> z;
                for (int i=0;i<=n;++i) z.push_back((along ? s.pole(i,j) : s.pole(j,i)).z());
                const auto scaled=BernsteinPolynomial(z)*factor;
                for (int i=0;i<=n+2;++i) {
                    const double f=double(i)/(n+2);
                    auto p=(1-f)*(along ? s.pole(0,j) : s.pole(j,0))+f*(along ? s.pole(n,j) : s.pole(j,n));
                    p[2]=scaled.coefficients()[i];
                    poles[along ? i*(nv+1)+j : j*(nv+1)+i]=p;
                }
            }
            return draftPatch(std::make_shared<BSplineSurface>(nu,nv,along ? raised : knots,
                             along ? knots : raised,nu+1,nv+1,poles));
        };
        auto a=piece(parts.first,solid ? 0. : -.15),b=piece(parts.second,solid ? 0. : .35);
        std::vector<const Body *> sheets{&a,&b};
        Body rest;
        if (solid) {
            FaceId cap;
            auto body=roofBody(roof,nullptr,cap);
            auto sides=body.faces();
            sides.erase(std::find(sides.begin(),sides.end(),cap));
            rest=facesAsSheet(body,sides);
            sheets.push_back(&rest);
        }
        auto joined=sewSheets(sheets,linearResolution(),solid);
        auto &body=joined.body;
        checkProfileDraft(body);
        std::vector<FaceId> selected;
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::BSpline) selected.push_back(f);
        FK_CHECK(selected.size()==2);
        FK_CHECK(body.isSheet()!=solid);
        BodyHistory history;
        auto out=draftFaces(body,selected,{},{0,0,1},.4,&history);
        checkProfileDraft(out);
        for (auto f : selected) FK_CHECK(history.descendants(EntityKind::Face,0,f.index).size()==3);
    }
}

FK_TEST(DraftCurveBase) {
    for (double offset : {0.,.4}) for (double factor : {1.,.4,-.4}) {
        auto roof=ringPatch({{0,0,3},{offset,0,1}});
        FaceId cap;
        auto body=roofBody(roof,bowl(factor),cap);
        for (double angle : {.4,.06}) {
            BodyHistory history;
            auto pose=Transform3::translation({12,-7,31})*Transform3::rotation({},{1,1,0},.7);
            auto out=draftFaces(transformBody(body,pose),{cap},pose.applyToPoint({}),
                                pose.applyToVector({0,0,1}),angle,&history);
            checkProfileDraft(out);
            FK_CHECK(out.shells().size()==(angle==.4 ? 1 : 2));
            FK_CHECK(history.descendants(EntityKind::Face,0,cap.index).size()==2);
            for (auto f : body.faces()) FK_CHECK(!history.deleted(EntityKind::Face,0,f.index));
            if (angle==.4) {
                // Integrale di r−3 sul quadrato, corretto sulla regione
                // ellittica dove il cono interno sostituisce quello esterno.
                const double roofIntegral=256./3*(std::sqrt(2.)+std::asinh(1.))-192.+
                    kPi/12*std::pow(16.-offset*offset,1.5);
                const double baseIntegral=factor==1. ? 8*(4*std::sqrt(84.)+100*std::asin(.4)-80) : 128*factor/3;
                FK_CHECK_NEAR(massProperties(out).volume,768.+roofIntegral/std::tan(angle)-baseIntegral,1.e-6);
            }
        }
    }
}

FK_TEST(DraftObliqueContacts) {
    for (double slope : {.5,1.}) for (int power : {1,2}) for (bool weighted : {false,true}) {
        // (x-slope*y)^2 (x+y/2)^power, eventualmente moltiplicata per 1+xy/4.
        const int n=2+power+int(weighted);
        std::vector<double> knots(n+1,0.);
        knots.resize(2*(n+1),1.);
        const BernsteinPolynomial t({-1.,1.});
        std::vector<double> h((n+1)*(n+1));
        for (int mask=0;mask<(1<<n);++mask) {
            BernsteinPolynomial u({1.}),v({1.});
            for (int k=0;k<2+power;++k) {
                if (mask&(1<<k)) u=u*t;
                else v=v*t*(k<2 ? -slope : .5);
            }
            if (weighted && (mask&(1<<(n-1)))) {u=u*t;v=v*t*.25;}
            u=u.elevated(n);
            v=v.elevated(n);
            for (int i=0;i<=n;++i) for (int j=0;j<=n;++j)
                h[i*(n+1)+j]+=u.coefficients()[i]*v.coefficients()[j];
        }
        std::vector<Vec3> poles;
        for (int i=0;i<=n;++i) for (int j=0;j<=n;++j)
            poles.push_back({8.*i/n-4.,8.*j/n-4.,h[i*(n+1)+j]});
        auto roof=std::make_shared<BSplineSurface>(n,n,knots,knots,n+1,n+1,poles);
        for (bool solid : {false,true}) {
            FaceId cap;
            auto body=solid ? roofBody(roof,nullptr,cap) : draftPatch(roof);
            if (!solid) cap=body.faces().front();
            BodyHistory history;
            auto out=draftFaces(body,{cap},{},{0,0,1},.4,&history);
            checkProfileDraft(out);
            FK_CHECK(history.descendants(EntityKind::Face,0,cap.index).size()==8);
            for (auto v : out.vertices()) {
                const auto p=out.vertex(v).point;
                if (p.z()<-11.9) continue;
                const double a=p.x()-slope*p.y(),b=p.x()+.5*p.y();
                const double h=std::min(std::abs(a)/std::hypot(1.,slope),std::abs(b)/std::sqrt(1.25))/std::tan(.4);
                FK_CHECK_NEAR(p.z(),power==1 && b<0 ? -h : h,linearResolution());
            }
        }
    }
}

FK_TEST(DraftFoldedBase) {
    const std::vector<double> u{0,0,0,0,1,1,1,1},v{0,0,1,1};
    std::vector<Vec3> poles;
    const double xs[]={-4.,6.,-6.,4.};
    for (int i=0;i<4;++i) for (double y : {-4.,4.})
        poles.push_back({xs[i],y,-13.+2.*i/3});
    auto base=std::make_shared<BSplineSurface>(3,1,u,v,4,2,poles);
    auto roof=ringPatch({{0,0,3},{.4,0,1}});
    FaceId cap;
    auto body=roofBody(roof,base,cap);
    BodyHistory history;
    auto out=draftFaces(body,{cap},{},{0,0,1},.4,&history);
    checkProfileDraft(out);
    const double integral=256./3*(std::sqrt(2.)+std::asinh(1.))-192.+kPi/12*std::pow(16.-.16,1.5);
    FK_CHECK_NEAR(massProperties(out).volume,768.+integral/std::tan(.4),1.e-6);
    int unchanged=0;
    for (auto f : out.faces()) if (out.face(f).surface==base) ++unchanged;
    FK_CHECK(unchanged==1);
    auto split=draftFaces(body,{cap},{},{0,0,1},.06,&history);
    checkProfileDraft(split);
    FK_CHECK(split.shells().size()==2);
    // Quadratura indipendente del volume residuo con Jacobiano orientato della base.
    FK_CHECK_NEAR(massProperties(split).volume,1126.34172938,1.e-5);
}

FK_TEST(DraftSharpRidges) {
    for (bool along : {false,true}) for (bool solid : {false,true}) {
        auto roof=ringPatch({{0,0,3},{-1,0,.65},{1,0,.7}});
        const auto parts=splitPatch(*roof,along);
        auto piece=[&](const BSplineSurface &s,double k){
            const int n=s.uDegree();
            std::vector<double> knots(n+3,0.);
            knots.resize(2*(n+3),1.);
            // La perturbazione si annulla sul perimetro di ciascuna
            // carta, ma ha pendenza diversa ai due lati della giunzione.
            const BernsteinPolynomial bump({0.,.5,0.});
            std::vector<Vec3> poles;
            std::vector<double> base((n+3)*(n+1));
            std::vector<double> tmp((n+3)*(n+1));
            for (int j=0;j<=n;++j) {
                std::vector<double> col;
                for (int i=0;i<=n;++i) col.push_back(s.pole(i,j).z());
                const auto elevated=BernsteinPolynomial(col).elevated(n+2);
                for (int i=0;i<=n+2;++i) base[i*(n+1)+j]=elevated.coefficients()[i];
                const auto t=BernsteinPolynomial(col)*bump;
                for (int i=0;i<=n+2;++i) tmp[i*(n+1)+j]=t.coefficients()[i];
            }
            for (int i=0;i<=n+2;++i) {
                std::vector<double> col;
                for (int j=0;j<=n;++j) col.push_back(tmp[i*(n+1)+j]);
                const auto t=BernsteinPolynomial(col)*bump;
                col.clear();
                for (int j=0;j<=n;++j) col.push_back(base[i*(n+1)+j]);
                const auto initial=BernsteinPolynomial(col).elevated(n+2);
                for (int j=0;j<=n+2;++j) poles.push_back({s.pole(0,0).x()+double(i)/(n+2)*(s.pole(n,0).x()-s.pole(0,0).x()),
                    s.pole(0,0).y()+double(j)/(n+2)*(s.pole(0,n).y()-s.pole(0,0).y()),initial.coefficients()[j]+k*t.coefficients()[j]});
            }
            return draftPatch(std::make_shared<BSplineSurface>(n+2,n+2,knots,knots,n+3,n+3,poles));
        };
        auto a=piece(parts.first,1.),b=piece(parts.second,2.);
        std::vector<const Body *> sheets{&a,&b};
        Body rest;
        if (solid) {
            FaceId cap;
            auto body=roofBody(roof,nullptr,cap);
            auto sides=body.faces();
            sides.erase(std::find(sides.begin(),sides.end(),cap));
            rest=facesAsSheet(body,sides);
            sheets.push_back(&rest);
        }
        auto joined=sewSheets(sheets,linearResolution(),solid);
        auto &body=joined.body;
        checkProfileDraft(body);
        std::vector<FaceId> selected;
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::BSpline) selected.push_back(f);
        FK_CHECK(selected.size()==2);
        FK_CHECK(!unifyTangentNurbsSupports(body));
        FK_CHECK(body.isSheet()!=solid);
        BodyHistory history;
        auto out=draftFaces(body,selected,{},{0,0,1},.4,&history);
        checkProfileDraft(out);
        for (auto f : selected) FK_CHECK(history.descendants(EntityKind::Face,0,f.index).size()==3);
    }
}

FK_TEST(DraftCircleContacts) {
    for (double d : {1.5,1.99,2.,2.5}) for(double diff : {0.,.2})  for(bool solid : {false,true}) {
        const double spin=.45,angle=.4;
        const double x=.5*d*std::cos(spin),y=.5*d*std::sin(spin);
        auto roof=ringPatch({{-x,-y,1.-diff},{x,y,1.+diff}});
        FaceId cap;
        auto body=solid ? roofBody(roof,nullptr,cap) : draftPatch(roof);
        if (!solid) cap=body.faces().front();
        BodyHistory history;
        auto out=draftFaces(body,{cap},{},{0,0,1},angle,&history);
        checkProfileDraft(out);
        FK_CHECK(history.descendants(EntityKind::Face,0,cap.index).size()==(d<2. ? 4 : 2));
        if (!solid) for (auto e : out.edges()) {
            const auto &edge=out.edge(e);
            for (double t : {.1,.5,.9}) {
                const auto p=edge.curve->point(edge.range.lo+t*edge.range.length());
                const double a=std::hypot(p.x()+x,p.y()+y)-(1.-diff);
                const double b=std::hypot(p.x()-x,p.y()-y)-(1.+diff);
                FK_CHECK_NEAR(p.z()*std::tan(angle),std::copysign(std::min(std::abs(a),std::abs(b)),a*b),linearResolution());
            }
        }
    }
}

FK_TEST(DraftEllipse) {
    for(double rot : {0.,.35}) for(double offset : {0.,.4}) for(bool solid : {false,true})
    for (double angle : {.12,.16,.4}) for (bool weighted : {false,true}) {
        const std::vector<double> knots{0,0,0,1,1,1};
        const BernsteinPolynomial x({-4.-offset,4.-offset}),y({-4.,4.});
        const auto xx=x*x,yy=y*y;
        const double c=std::cos(rot),s=std::sin(rot);
        std::vector<Vec3> poles;
        for(int i=0;i<3;++i) for(int j=0;j<3;++j) {
            double xy=x.elevated(2).coefficients()[i]*y.elevated(2).coefficients()[j];
            double h=(c*c/9.+s*s/4.)*xx.coefficients()[i]+(s*s/9.+c*c/4.)*yy.coefficients()[j]+2*c*s*(1./9.-1./4.)*xy-1.;
            poles.push_back({4.*i-4.,4.*j-4.,h});
        }
        auto roof=std::make_shared<BSplineSurface>(2,2,knots,knots,3,3,poles);
        if (weighted) {
            // La quota viene moltiplicata per 1 + x/8. La traccia resta invariata.
            std::vector<Vec3> raised;
            for (int i=0;i<4;++i) for (int j=0;j<3;++j) {
                const auto q=BernsteinPolynomial({poles[j].z(),poles[3+j].z(),poles[6+j].z()})*BernsteinPolynomial({.5,1.5});
                raised.push_back({8.*i/3.-4.,4.*j-4.,q.coefficients()[i]});
            }
            roof=std::make_shared<BSplineSurface>(3,2,std::vector<double>{0,0,0,0,1,1,1,1},knots,4,3,raised);
        }
        FaceId cap;
        auto body=solid ? roofBody(roof,nullptr,cap) : draftPatch(roof);
        if (!solid) cap=body.faces().front();
        BodyHistory history;
        auto out=draftFaces(body,{cap},{},{0,0,1},angle,&history);
        checkProfileDraft(out);
        FK_CHECK(history.descendants(EntityKind::Face,0,cap.index).size()>=6);
        if (solid) {
            if (angle==.4) FK_CHECK_THROWS(draftFaces(body,{cap},{},{0,0,1},std::atan(1./6.)));
            if (!rot && !offset && angle==.16)
                FK_CHECK_NEAR(massProperties(out).volume,1022.839001856722,1.e-6);
            int holes=0;
            for (auto f : out.faces()) if (out.face(f).loops.size()==2) ++holes;
            FK_CHECK(holes==(angle<.4 ? 1 : 0));
        } else {
            for (double sign : {-1.,1.}) {
                Vec3 end{offset+sign*c*5./3.,sign*s*5./3.,-4./(3.*std::tan(angle))};
                bool found=false;
                for (auto v : out.vertices()) if (norm(out.vertex(v).point-end)<linearResolution()) found=true;
                FK_CHECK(found);
            }
        }
    }
}

FK_TEST(DraftIntersectingRings) {
    int k=0;
    for (const auto &rings : std::vector<std::vector<Vec3>>{
         {{-1.5,0,1},{0,0,1},{1.5,0,1}},
         {{-.7,-.5,1.3},{.7,-.5,1.3},{0,.8,1.3}},
         {{-.7,-.5,1.1},{.8,-.4,1.2},{.1,.8,1.3}},
         {{-.8,-.8,1.4},{.8,-.8,1.4},{.8,.8,1.4},{-.8,.8,1.4}},
         {{-2,0,.7},{0,0,.7},{2,0,.7}},
         {{0,0,3},{-.6,0,1.},{.6,0,1.}},
         {{-2,0,1},{-.7,0,1},{.7,0,1},{2,0,1}},
         {{-1,-1,1.1},{1,-1,1.1},{1,1,1.1},{-1,1,1.1}},
         {{-1,0,1.2},{1,0,1.2},{0,1,1.2},{0,-1,1.2}},
         {{0,0,3.3},{-.7,-.5,1.3},{.7,-.5,1.3},{0,.8,1.3}},
         {{-2.,0,1},{0,0,1},{2.,0,1}},
         {{-1.,0,1},{.2,0,1},{2.2,0,1}},
         {{-1.,0,1},{1.,0,1},{0,1,1}},
         {{-1.,0,1},{.5,.8660254037844386,1},{.5,-.8660254037844386,1}},
         {{-2.,.2,1.1},{-1.,-.1,1},{0.,.1,.8},{1.,0.,1.},{2.,0.,1.1}},
         {{-1.1,0.,1.1},{0.,1.1,1.1},{1.1,0.,1.1},{0.,-1.1,1.1}}}) {
        ++k;
        for(bool solid : {false,true}) {
            auto roof=ringPatch(rings);
            FaceId cap;
            auto body=solid ? roofBody(roof,nullptr,cap) : draftPatch(roof);
            if(!solid) cap=body.faces().front();
            BodyHistory history;
            auto out=draftFaces(body,{cap},{},{0,0,1},.4,&history);
            checkProfileDraft(out);
            FK_CHECK(history.descendants(EntityKind::Face,0,cap.index).size()>=rings.size());
            if (solid) {
                // Quadratura sul quadrato della distanza minima con segno.
                const double reference[]={976.2475302,950.1570515,961.4030901,898.2075724,1002.2131977,
                                          823.3878659,957.9075857,899.4721260,941.6369689};
                if (k<=9) FK_CHECK_NEAR(massProperties(out).volume,reference[k-1],3.e-5);
                continue;
            }
            for (auto e : out.edges()) {
                const auto &edge=out.edge(e);
                for (double t : {.1,.5,.9}) {
                    const auto p=edge.curve->point(edge.range.lo+t*edge.range.length());
                    double nearest=100.,sign=1.;
                    for (auto r : rings) {
                        const double d=std::hypot(p.x()-r.x(),p.y()-r.y())-r.z();
                        if (d<0.) sign=-sign;
                        nearest=std::min(nearest,std::abs(d));
                    }
                    FK_CHECK_NEAR(p.z()*std::tan(.4),sign*nearest,linearResolution());
                }
            }
        }
    }
}

// Terne (ascissa del centro, semiasse maggiore, semiasse minore).
FK_TEST(DraftOvals) {
    for (const auto &rings : std::vector<std::vector<Vec3>>{
         {{0,3,2.6},{0,1.8,1.45}},
         {{0,3,2.6},{.2,1.8,1.45}},
         {{0,3,2.6},{0,2.1,1.8},{0,1.15,.95}},
         {{0,3,2.6},{-.15,2.1,1.8},{.1,1.15,.95}},
         {{0,3,2.6},{0,2.4,2.05},{0,1.85,1.6},{0,1.25,1.05}}}) {
        for (bool tilted : {false,true}) for (bool solid : {false,true}) {
            auto roof=ringPatch(rings,true,tilted);
            FaceId cap;
            auto body=solid ? roofBody(roof,nullptr,cap) : draftPatch(roof);
            if(!solid) cap=body.faces().front();
            BodyHistory history;
            auto out=draftFaces(body,{cap},{},{0,0,1},.4,&history);
            checkProfileDraft(out);
            FK_CHECK(history.descendants(EntityKind::Face,0,cap.index).size()==(tilted ? 10 : 6)*rings.size());
            const auto &inner=rings.back();
            for (double dir : {-1.,1.}) {
                const double r=inner.z()*inner.z()/inner.y();
                const double t=tilted ? .25+.45*(rings.size()-1) : 0.;
                const double y=tilted ? .1*(rings.size()-1) : 0.;
                const Vec3 tip{inner.x()+dir*(inner.y()-r)*std::cos(t),y+dir*(inner.y()-r)*std::sin(t),
                               (rings.size()%2 ? -r : r)/std::tan(.4)};
                bool found=false;
                for (auto v : out.vertices()) if (distance(tip,out.vertex(v).point)<linearResolution()) found=true;
                FK_CHECK(found);
            }
        }
    }
}

FK_TEST(DraftRepeatedFolds) {
    const std::vector<double> u{0,0,0,0,0,0,1,1,1,1,1,1},v{0,0,1,1};
    std::vector<Vec3> poles;
    const double xs[]={-4.,12.,-18.,18.,-12.,4.};
    for (int i=0;i<6;++i) for (double y : {-4.,4.})
        poles.push_back({xs[i],y,-13.+2.*i/5});
    for (bool rational : {false,true}) {
        // La riparametrizzazione cambia la velocità lungo la stessa curva.
        std::vector<double> weights;
        if (rational) for (int i=0;i<12;++i) weights.push_back(std::pow(1.05,i/2));
        auto base=std::make_shared<BSplineSurface>(5,1,u,v,6,2,poles,weights);
        auto roof=ringPatch({{0,0,3},{.4,0,1}});
        FaceId cap;
        auto body=roofBody(roof,base,cap);
        BodyHistory history;
        for (double angle : {.07,.06}) {
            auto out=draftFaces(body,{cap},{},{0,0,1},angle,&history);
            checkProfileDraft(out);
            FK_CHECK(out.shells().size()==2);
            FK_CHECK_NEAR(massProperties(out).volume,angle==.07 ? 1065.17811766 : 1126.27153324,1.e-5);
        }
    }
}

FK_TEST(DraftUnequalCharts) {
    for (bool along : {false,true}) for (bool solid : {false,true}) {
        auto roof=ringPatch({{0,0,3},{-1,0,.65},{1,0,.7}});
        const auto parts=splitPatch(*roof,along);
        auto piece=[&](const BSplineSurface &s,double k){
            const int n=s.uDegree();
            std::vector<double> knots(n+3,0.);
            knots.resize(2*(n+3),1.);
            // La perturbazione si annulla sul perimetro di ciascuna
            // carta, ma ha pendenza diversa ai due lati della giunzione.
            const BernsteinPolynomial bump({0.,.5,0.});
            std::vector<Vec3> poles;
            std::vector<double> base((n+3)*(n+1));
            std::vector<double> tmp((n+3)*(n+1));
            for (int j=0;j<=n;++j) {
                std::vector<double> col;
                for (int i=0;i<=n;++i) col.push_back(s.pole(i,j).z());
                const auto elevated=BernsteinPolynomial(col).elevated(n+2);
                for (int i=0;i<=n+2;++i) base[i*(n+1)+j]=elevated.coefficients()[i];
                const auto t=BernsteinPolynomial(col)*bump;
                for (int i=0;i<=n+2;++i) tmp[i*(n+1)+j]=t.coefficients()[i];
            }
            for (int i=0;i<=n+2;++i) {
                std::vector<double> col;
                for (int j=0;j<=n;++j) col.push_back(tmp[i*(n+1)+j]);
                const auto t=BernsteinPolynomial(col)*bump;
                col.clear();
                for (int j=0;j<=n;++j) col.push_back(base[i*(n+1)+j]);
                const auto initial=BernsteinPolynomial(col).elevated(n+2);
                for (int j=0;j<=n+2;++j) poles.push_back({s.pole(0,0).x()+double(i)/(n+2)*(s.pole(n,0).x()-s.pole(0,0).x()),
                    s.pole(0,0).y()+double(j)/(n+2)*(s.pole(0,n).y()-s.pole(0,0).y()),initial.coefficients()[j]+k*t.coefficients()[j]});
            }
            return draftPatch(std::make_shared<BSplineSurface>(n+2,n+2,knots,knots,n+3,n+3,poles));
        };
        auto a=piece(parts.first,1.);
        const auto &s=parts.second;
        const int n=s.uDegree();
        std::vector<double> knots(n+1,0.);
        knots.resize(2*(n+1),1.);
        std::vector<double> extra=knots;
        extra.insert(extra.begin()+n+1,.37);
        std::vector<Vec3> poles((n+1)*(n+2));
        for (int i=0;i<=n;++i) {
            std::vector<Vec3> row;
            for (int j=0;j<=n;++j) row.push_back(along ? s.pole(i,j) : s.pole(j,i));
            const auto curve=BSplineCurve<3>(n,knots,row).insertKnot(.37);
            for (int j=0;j<=n+1;++j) poles[along ? i*(n+2)+j : j*(n+1)+i]=curve.poles()[j];
        }
        auto b=draftPatch(std::make_shared<BSplineSurface>(n,n,along ? knots : extra,along ? extra : knots,
                                                          n+1+int(!along),n+1+int(along),poles));
        std::vector<const Body *> sheets{&a,&b};
        Body rest;
        if (solid) {
            FaceId cap;
            auto body=roofBody(roof,nullptr,cap);
            auto sides=body.faces();
            sides.erase(std::find(sides.begin(),sides.end(),cap));
            rest=facesAsSheet(body,sides);
            sheets.push_back(&rest);
        }
        auto joined=sewSheets(sheets,linearResolution(),solid);
        auto &body=joined.body;
        checkProfileDraft(body);
        std::vector<FaceId> selected;
        for (auto f : body.faces()) if (body.face(f).surface->type()==SurfaceType::BSpline) selected.push_back(f);
        FK_CHECK(selected.size()==2);
        FK_CHECK(!unifyTangentNurbsSupports(body));
        FK_CHECK(body.isSheet()!=solid);
        BodyHistory history;
        auto out=draftFaces(body,selected,{},{0,0,1},.4,&history);
        checkProfileDraft(out);
        for (auto f : selected) FK_CHECK(history.descendants(EntityKind::Face,0,f.index).size()==3);
    }
}

FK_TEST(DraftRotatedRingFamilies) {
    for(int count : {3,4,5,6}) for (int k=0;k<12;++k) {
        std::vector<Vec3> rings;
        for(int i=0;i<count;++i) {
            double t=k*.137+i*kTwoPi/count;
            rings.push_back({1.3*std::cos(t),1.1*std::sin(t),.95+.22*std::cos(2*t+.2)+.04*k});
        }
        auto roof=ringPatch(rings);
        auto body=draftPatch(roof);
        BodyHistory history;
        auto out=draftFaces(body,body.faces(),{},{0,0,1},.4,&history);
        checkProfileDraft(out);
        FK_CHECK(history.descendants(EntityKind::Face,0,body.faces().front().index).size()>=rings.size());
    }
}

FK_TEST(DraftOvalIslands) {
    for (bool tilted : {false,true}) {
        // Dopo la separazione completa, traslare l'isola centrale
        // lascia invariato il volume dei due componenti.
        double initial=0.;
        for (double offset : {0.,.2}) {
            auto roof=ringPatch({{0,3,2.6},{offset,1.8,1.45}},true,tilted);
            FaceId cap;
            auto body=roofBody(roof,nullptr,cap);
            auto out=draftFaces(body,{cap},{},{0,0,1},.025);
            checkProfileDraft(out);
            FK_CHECK(out.shells().size()==2);
            if (!offset) initial=massProperties(out).volume;
            else FK_CHECK_NEAR(massProperties(out).volume,initial,1.e-6);
        }
        auto roof=ringPatch({{0,3,2.6},{0,2.4,2.05},{0,1.85,1.6},{0,1.25,1.05}},true,tilted);
        FaceId cap;
        auto body=roofBody(roof,nullptr,cap);
        BodyHistory history;
        auto out=draftFaces(body,{cap},{},{0,0,1},.01,&history);
        checkProfileDraft(out);
        FK_CHECK(out.shells().size()==3);
        FK_CHECK(history.descendants(EntityKind::Face,0,cap.index).size()==(tilted ? 40 : 24));
    }
}

FK_TEST(DraftEgg) {
    for (bool swap : {false,true}) for (bool weights : {false,true}) for (bool solid : {false,true}) for (double angle : {.4,.12,.1,.075}) {
        const double skew=angle<.12 ? -.035 : .05;
        const BernsteinPolynomial X({-4.,4.}),Y({-4.,4.});
        const auto f=(BernsteinPolynomial({1.})-X*X*(1./9.))*(BernsteinPolynomial({1.})+X*skew)*4.;
        const auto square=Y*Y;
        const std::vector<double> u{0,0,0,0,1,1,1,1},v{0,0,0,1,1,1};
        std::vector<Vec3> poles(12);
        std::vector<double> w;
        if (weights) w.resize(12);
        for (int i=0;i<4;++i) for (int j=0;j<3;++j) {
            double x=8.*i/3.-4.,y=4.*j-4.;
            const int k=swap ? j*4+i : i*3+j;
            poles[k]={swap ? y : x,swap ? x : y,square.coefficients()[j]-f.coefficients()[i]};
            if (weights) w[k]=std::pow(1.35,i)*std::pow(.7,j);
        }
        auto roof=std::make_shared<BSplineSurface>(swap ? 2 : 3,swap ? 3 : 2,swap ? v : u,swap ? u : v,swap ? 3 : 4,swap ? 4 : 3,poles,w);
        FaceId cap;
        auto body=solid ? roofBody(roof,nullptr,cap) : draftPatch(roof);
        if (!solid) cap=body.faces().front();
        BodyHistory history;
        auto out=draftFaces(body,{cap},{},{0,0,1},angle,&history);
        checkProfileDraft(out);
        if (solid) {
            // Quadratura indipendente della distanza dalla curva neutra.
            const double expected=angle==.4 ? 865.4368118 : angle==.12 ? 1114.1784603 :
                                  angle==.1 ? 1191.75926175 : 1356.55038952;
            FK_CHECK_NEAR(massProperties(out).volume,expected,1.e-5);
        } else for (double x : {-3.,3.}) {
            const double shift=-4.*x*(1.+skew*x)/9.;
            const Vec3 end{swap ? 0. : x+shift,swap ? x+shift : 0.,-std::abs(shift)/std::tan(angle)};
            bool found=false;
            for (auto v : out.vertices()) if (distance(end,out.vertex(v).point)<linearResolution()) found=true;
            FK_CHECK(found);
        }
    }
}

FK_TEST(DraftCrossOval) {
    for (double rot : {0.,.23,.7853981633974483}) for (double offset : {0.,.3}) for (bool solid : {false,true}) {
        const double a=2.7,b=2.;
        const BernsteinPolynomial X({-4.-offset,4.-offset}),Y({-4.+offset*.5,4.+offset*.5});
        const auto square=X*X,squareY=Y*Y;
        const double A=1./(a*a),B=1./(b*b),c=std::cos(rot),s=std::sin(rot);
        const auto fourth=square*square,fourthY=squareY*squareY;
        const auto q=square.elevated(4),r=squareY.elevated(4);
        std::vector<Vec3> poles;
        for (int i=0;i<5;++i) for (int j=0;j<5;++j) {
            double x=q.coefficients()[i],y=r.coefficients()[j];
            const double higher=fourth.coefficients()[i]+fourthY.coefficients()[j];
            const double odd=X.elevated(4).coefficients()[i]*(Y*squareY).elevated(4).coefficients()[j]
                -(X*square).elevated(4).coefficients()[i]*Y.elevated(4).coefficients()[j];
            const double mixed=c*c*s*s*(higher-2*x*y)+std::pow(c*c-s*s,2)*x*y+2*c*s*(c*c-s*s)*odd;
            double h=1.-(x+y)*(A+B)+(higher+2*x*y)*A*B+mixed*(A-B)*(A-B);
            poles.push_back({2.*i-4.,2.*j-4.,h});
        }
        const std::vector<double> knots{0,0,0,0,0,1,1,1,1,1};
        auto roof=std::make_shared<BSplineSurface>(4,4,knots,knots,5,5,poles);
        FaceId cap;
        auto body=solid ? roofBody(roof,nullptr,cap) : draftPatch(roof);
        if (!solid) cap=body.faces().front();
        BodyHistory history;
        auto out=draftFaces(body,{cap},{},{0,0,1},.4,&history);
        checkProfileDraft(out);
        FK_CHECK(history.descendants(EntityKind::Face,0,cap.index).size()>=32);
        const double radius=a*b/std::hypot(a,b);
        for (double x : {-radius,radius}) for (double y : {-radius,radius}) {
            const Vec3 point{offset+c*x-s*y,-offset*.5+s*x+c*y,0.};
            bool found=false;
            for (auto v : out.vertices()) if (distance(point,out.vertex(v).point)<linearResolution()) found=true;
            FK_CHECK(found);
        }
        if (solid && rot==0. && offset==0.) {
            FK_CHECK_NEAR(massProperties(out).volume,910.70537477,4.e-6);
        }
    }
}

FK_TEST(DraftDoubleFold) {
    std::vector<double> knots{0,0,0,0,1,1,1,1};
    std::vector<Vec3> poles;
    const double xs[]={-4.,6.,-6.,4.};
    for (int i=0;i<4;++i) for (int j=0;j<4;++j)
        poles.push_back({j==0 ? xs[i] : 8.*i/3-4.,i==0 ? xs[j] : 8.*j/3-4.,-13.+(i+j)/3.});
    auto base=std::make_shared<BSplineSurface>(3,3,knots,knots,4,4,poles);
    auto roof=ringPatch({{0,0,3},{.4,0,1}});
    FaceId cap;
    auto body=roofBody(roof,base,cap);
    BodyHistory history;
    for (double angle : {.07,.06}) {
        auto out=draftFaces(body,{cap},{},{0,0,1},angle,&history);
        checkProfileDraft(out);
        FK_CHECK(out.shells().size()==(angle==.07 ? 1u : 2u));
        FK_CHECK_NEAR(massProperties(out).volume,angle==.07 ? 1066.97613336 : 1128.01627882,1.e-5);
    }
}

FK_TEST(DraftNonlinearChart) {
    // Carte quadratiche indipendenti in U e V, anche composte con Möbius.
    const BernsteinPolynomial X({-4.,-1.,4.}),Y({-4.,1.5,4.});
    const auto f=(BernsteinPolynomial({1.})-X*X*(1./9.))*(BernsteinPolynomial({1.})+X*.05)*4.;
    const auto square=Y*Y,x=X.elevated(6),y=Y.elevated(4);
    const std::vector<double> u{0,0,0,0,0,0,0,1,1,1,1,1,1,1},v{0,0,0,0,0,1,1,1,1,1};
    for (bool rational : {false,true}) for (bool solid : {false,true}) {
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i=0;i<7;++i) for (int j=0;j<5;++j) {
            poles.push_back({x.coefficients()[i],y.coefficients()[j],square.coefficients()[j]-f.coefficients()[i]});
            if (rational) weights.push_back(std::pow(.85,i)*std::pow(1.2,j));
        }
        auto roof=std::make_shared<BSplineSurface>(6,4,u,v,7,5,poles,weights);
        FaceId cap;
        auto body=solid ? roofBody(roof,nullptr,cap) : draftPatch(roof);
        if (!solid) cap=body.faces().front();
        BodyHistory history;
        auto out=draftFaces(body,{cap},{},{0,0,1},.4,&history);
        checkProfileDraft(out);
        FK_CHECK(history.descendants(EntityKind::Face,0,cap.index).size()==6);
        if (solid) FK_CHECK_NEAR(massProperties(out).volume,865.4368118,1.e-5);
    }
}

FK_TEST(DraftObliqueEllipses) {
    for (double rot : {.17,.43,.65,.7853981633974483}) for (double offset : {0.,.3}) for (bool solid : {false,true}) {
        const double a=2.7,b=2.;
        const BernsteinPolynomial X({-4.-offset,4.-offset}),Y({-4.+offset*.5,4.+offset*.5});
        const auto square=X*X,squareY=Y*Y;
        const double A=1./(a*a),B=1./(b*b),c=std::cos(rot),s=std::sin(rot);
        const auto fourth=square*square,fourthY=squareY*squareY;
        const auto q=square.elevated(4),r=squareY.elevated(4);
        std::vector<Vec3> poles;
        for (int i=0;i<5;++i) for (int j=0;j<5;++j) {
            double x=q.coefficients()[i],y=r.coefficients()[j];
            const double U=A*c*c+B*s*s,V=B*c*c+A*s*s,C=(A-B)*c*s;
            const double h=1.-2*(U*x+V*y)+U*U*fourth.coefficients()[i]+V*V*fourthY.coefficients()[j]+(2*U*V-4*C*C)*x*y;
            poles.push_back({2.*i-4.,2.*j-4.,h});
        }
        const std::vector<double> knots{0,0,0,0,0,1,1,1,1,1};
        auto roof=std::make_shared<BSplineSurface>(4,4,knots,knots,5,5,poles);
        FaceId cap;
        auto body=solid ? roofBody(roof,nullptr,cap) : draftPatch(roof);
        if (!solid) cap=body.faces().front();
        BodyHistory history;
        auto out=draftFaces(body,{cap},{},{0,0,1},.4,&history);
        checkProfileDraft(out);
        const double u=1./std::sqrt(A*c*c+B*s*s),v=1./std::sqrt(B*c*c+A*s*s);
        for (auto delta : {Vec3{u,0,0},Vec3{-u,0,0},Vec3{0,v,0},Vec3{0,-v,0}}) {
            const auto point=Vec3{offset,-.5*offset,0}+delta;
            bool found=false;
            for (auto id : out.vertices()) if (distance(point,out.vertex(id).point)<linearResolution()) found=true;
            FK_CHECK(found);
        }
        if (solid && offset==0.) {
            const double expected=rot==.17 ? 929.137966604 : rot==.43 ? 913.024227624 :
                                  rot==.65 ? 905.053395858 : 903.631996669;
            FK_CHECK_NEAR(massProperties(out).volume,expected,1.e-5);
        }
    }
}

FK_TEST(DraftRationalWidth) {
    for (bool swap : {false,true}) for (bool weights : {false,true}) for (bool solid : {false,true}) for (double angle : {.4,.12}) {
        const BernsteinPolynomial X({-4.,4.}),Y({-4.,4.});
        const auto f=(BernsteinPolynomial({1.})-X*X*(1./9.))*(BernsteinPolynomial({1.})+X*.05)*4.;
        const auto square=Y*Y;
        const std::vector<double> u{0,0,0,0,1,1,1,1},v{0,0,0,1,1,1};
        std::vector<Vec3> poles(12);
        std::vector<double> w;
        if (weights) w.resize(12);
        for (int i=0;i<4;++i) for (int j=0;j<3;++j) {
            double x=8.*i/3.-4.,y=4.*j-4.;
            const int k=swap ? j*4+i : i*3+j;
            poles[k]={swap ? y : x,swap ? x : y,(1.+.025*x)*square.coefficients()[j]-f.coefficients()[i]};
            if (weights) w[k]=std::pow(1.35,i)*std::pow(.7,j);
        }
        auto roof=std::make_shared<BSplineSurface>(swap ? 2 : 3,swap ? 3 : 2,swap ? v : u,swap ? u : v,swap ? 3 : 4,swap ? 4 : 3,poles,w);
        FaceId cap;
        auto body=solid ? roofBody(roof,nullptr,cap) : draftPatch(roof);
        if (!solid) cap=body.faces().front();
        BodyHistory history;
        auto out=draftFaces(body,{cap},{},{0,0,1},angle,&history);
        checkProfileDraft(out);
        if (solid) {
            FK_CHECK_NEAR(massProperties(out).volume,angle==.4 ? 865.451276522 : 1114.20725421,1.e-5);
        } else for (double x : {-3.,3.}) {
            const double shift=-4.*x*(1.+.05*x)/(9.*(1.+.025*x));
            const Vec3 tip{swap ? 0. : x+shift,swap ? x+shift : 0.,-std::abs(shift)/std::tan(angle)};
            bool found=false;
            for (auto id : out.vertices()) if (distance(tip,out.vertex(id).point)<linearResolution()) found=true;
            FK_CHECK(found);
        }
    }
}

FK_TEST(DraftHiddenFold) {
    std::vector<double> knots{0,0,0,0,1,1,1,1};
    std::vector<Vec3> poles;
    const double xs[]={-4.,6.,-6.,4.};
    for (int i=0;i<4;++i) for (int j=0;j<4;++j)
        poles.push_back({j==1 || j==2 ? 1.5*xs[i]-(8.*i/3-4.)*.5 : 8.*i/3-4.,8.*j/3-4.,-13.+(i+j)/3.});
    auto base=std::make_shared<BSplineSurface>(3,3,knots,knots,4,4,poles);
    Vec3 d[4];
    for (double v : {0.,.5,1.}) {
        base->evaluate(.5,v,1,d);
        FK_CHECK((v==.5 ? -1. : 1.)*cross(d[2],d[1]).z()>0.);
    }
    auto roof=ringPatch({{0,0,3},{.4,0,1}});
    FaceId cap;
    auto body=roofBody(roof,base,cap);
    BodyHistory history;
    for (double angle : {.07,.06}) {
        auto out=draftFaces(body,{cap},{},{0,0,1},angle,&history);
        checkProfileDraft(out);
        FK_CHECK(out.shells().size()==(angle==.07 ? 1u : 2u));
        FK_CHECK_NEAR(massProperties(out).volume,angle==.07 ? 1065.96826677 : 1127.05022989,1.e-5);
    }
}

FK_TEST(DraftCoupledChart) {
    // X e Y contengono entrambi la bolla u(1-u)v(1-v).
    const BernsteinPolynomial T({-4.,4.}),W({0.,.5,0.}),one({1.});
    const auto F=(one-T*T*(1./9.))*(one+T*.05)*4.;
    const auto F1=F.derivative()*(1./8.),F2=F1.derivative()*(1./16.),F3=F2.derivative()*(1./24.);
    const auto W2=W*W,W3=W2*W;
    const std::vector<double> knots{0,0,0,0,0,0,0,1,1,1,1,1,1,1};
    for (bool solid : {false,true}) for (bool rational : {false,true}) {
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i=0;i<7;++i) for (int j=0;j<7;++j) {
            const auto term=[&](const BernsteinPolynomial &a,const BernsteinPolynomial &b){
                return a.elevated(6).coefficients()[i]*b.elevated(6).coefficients()[j];
            };
            const double h=term(one,T*T)-4*term(W,T*W)+4*term(W2,W2)
                -term(F,one)-3*term(F1*W,W)-9*term(F2*W2,W2)-27*term(F3*W3,W3);
            poles.push_back({term(T,one)+3*term(W,W),term(one,T)-2*term(W,W),h});
            if (rational) weights.push_back(std::pow(.9,i)*std::pow(1.1,j));
        }
        auto roof=std::make_shared<BSplineSurface>(6,6,knots,knots,7,7,poles,weights);
        FaceId cap;
        auto body=solid ? roofBody(roof,nullptr,cap) : draftPatch(roof);
        if (!solid) cap=body.faces().front();
        BodyHistory history;
        auto out=draftFaces(body,{cap},{},{0,0,1},.4,&history);
        checkProfileDraft(out);
        if (solid) FK_CHECK_NEAR(massProperties(out).volume,865.4368118,1.e-5);
    }
}

FK_TEST(DraftOvalDegree) {
    const BernsteinPolynomial T({-4.,4.}),one({1.});
    const auto F=(one-T*T*(1./9.))*4.,W=one+T*.025;
    const std::vector<double> u{0,0,0,1,1,1};
    for (int degree : {2,4}) for (bool swap : {false,true}) for (double angle : {.4,.1}) {
        std::vector<double> v(degree+1,0.);
        v.insert(v.end(),degree+1,1.);
        const auto square=(T*T).elevated(degree),y=T.elevated(degree);
        std::vector<Vec3> poles(3*(degree+1));
        for (int i=0;i<3;++i) for (int j=0;j<=degree;++j) {
            const double x=4.*i-4.,t=y.coefficients()[j];
            const double h=W.elevated(2).coefficients()[i]*square.coefficients()[j]-F.coefficients()[i];
            poles[swap ? 3*j+i : (degree+1)*i+j]={swap ? t : x,swap ? x : t,h};
        }
        auto roof=std::make_shared<BSplineSurface>(swap ? degree : 2,swap ? 2 : degree,
            swap ? v : u,swap ? u : v,swap ? degree+1 : 3,swap ? 3 : degree+1,poles);
        FaceId cap;
        auto body=roofBody(roof,nullptr,cap);
        BodyHistory history;
        auto out=draftFaces(body,{cap},{},{0,0,1},angle,&history);
        checkProfileDraft(out);
        FK_CHECK_NEAR(massProperties(out).volume,angle==.4 ? 865.166477228 : 1191.02425944,1.e-5);
    }
}

FK_TEST(DraftNarrowFold) {
    std::vector<double> knots{0,0,0,0,1,1,1,1};
    std::vector<Vec3> poles;
    const double xs[]={-4.,6.,-6.,4.};
    for (int i=0;i<4;++i) for (int j=0;j<4;++j)
        poles.push_back({j==1 ? (5.*xs[i]-2.*(8.*i/3-4.))/3. : 8.*i/3-4.,8.*j/3-4.,-13.+(i+j)/3.});
    auto base=std::make_shared<BSplineSurface>(3,3,knots,knots,4,4,poles);
    // La piega cade fra le isoparametriche a un quarto e a metà.
    Vec3 d[4];
    for (double v : {0.,.25,1./3.,.5,.75,1.}) {
        base->evaluate(.5,v,1,d);
        FK_CHECK((v==1./3. ? -1. : 1.)*cross(d[2],d[1]).z()>0.);
    }
    auto roof=ringPatch({{0,0,3},{.4,0,1}});
    FaceId cap;
    auto body=roofBody(roof,base,cap);
    BodyHistory history;
    for (double angle : {.07,.06}) {
        auto out=draftFaces(body,{cap},{},{0,0,1},angle,&history);
        checkProfileDraft(out);
        FK_CHECK(out.shells().size()==(angle==.07 ? 1u : 2u));
        FK_CHECK_NEAR(massProperties(out).volume,angle==.07 ? 1066.1310589 : 1127.21642748,1.e-5);
    }
}
FK_TEST(StressHollowThresholds) {
    // Le tre soglie della sonda esterna, sui due lati e nelle due pose.
    const Vec3 z(0,0,1);
    const auto pose = Transform3::rotation(Vec3(12,-23,7), Vec3(1,2,.3), .42);
    const auto top = [](const Body &b) {
        for (auto f : b.faces()) {
            const auto &s = *b.face(f).surface;
            if (s.type()==SurfaceType::Plane && std::abs(s.normal(0,0).z()) > .99 &&
                std::abs(s.point(0,0).z()-20.) < linearResolution()) return f;
        }
        throw std::runtime_error("piano di apertura mancante");
    };
    const auto box = makeBox(Frame3(),30,30,20);
    const auto pocket = booleanOperation(makeBox(Frame3(),20,30,20),
        makeCylinder(Frame3(Vec3(10,15,8),z,Vec3(1,0,0)),5.4,20),BooleanOperation::Subtract);
    const auto open = shellBody(box,{top(box)},1.);
    const auto closed = shellBody(box,{},.7);
    for (bool rotated : {false,true}) {
        const auto up = rotated ? pose.applyToVector(z) : z;
        const auto origin = rotated ? pose.applyToPoint(Vec3()) : Vec3();
        const auto hollow = rotated ? transformBody(open,pose) : open;
        const auto drilled = rotated ? transformBody(pocket,pose) : pocket;
        const auto thin = rotated ? transformBody(closed,pose) : closed;
        const auto edge = nearestEdge(thin,origin+10.*up,linearResolution());
        FK_CHECK(edge.valid());
        for (double degrees : {-2.,1.4,1.5,2.}) {
            bool refused = false;
            try {
                auto out = draftFaces(hollow,draftSideFaces(hollow,up),origin,up,degrees*kPi/180.);
                FK_CHECK(checkBody(out,{true,true,true}).empty());
            } catch (const std::domain_error &) { refused = true; }
            FK_CHECK(refused == (degrees*kPi/180. > std::atan(1./40.)));
        }
        for (double w : {2.2,2.29,2.31,2.5}) {
            bool refused = false;
            try {
                auto out = shellBody(drilled,{top(pocket)},w);
                FK_CHECK(checkBody(out,{true,true,true}).empty());
            } catch (const std::domain_error &) { refused = true; }
            FK_CHECK(refused == (2.*w > 10.-5.4));
        }
        for (double radius : {2.,2.35,2.42,4.}) {
            const bool breaksThrough = radius*(1.-1./std::sqrt(2.)) > .7;
            bool refused = false;
            try {
                auto out = blendEdges(thin,{edge},radius,false);
                FK_CHECK(checkBody(out,{true,true,true}).empty());
                FK_CHECK(out.shells().size() == (breaksThrough ? 1u : 2u));
            } catch (const std::domain_error &) { refused = true; }
            FK_CHECK(!refused || breaksThrough);
        }
    }
}

FK_TEST(StressFaceCrossingAndConcaveDraft) {
    const auto box = makeBox(Frame3(),10,10,10);
    const auto other = makeBox(Frame3(Vec3(7,7,7),Vec3(0,0,1),Vec3(1,0,0)),10,10,10);
    const auto invalid = Body::collect({&box,&other});
    FK_CHECK(checkBody(invalid,{true,true}).empty());
    const auto issues = checkBody(invalid,{true,true,true});
    FK_CHECK(!issues.empty() && issues.front().code==CheckCode::FaceCrossing);
    const auto part = makePrism(Frame3(),{{0,0},{32,0},{32,13},{16,13},{16,28},{0,28}}, {},20);
    const auto pose = Transform3::rotation(Vec3(12,-23,7), Vec3(1,2,.3), .42);
    double reference=0.;
    for (bool rotated : {false,true}) {
        const auto b = rotated ? transformBody(part,pose) : part;
        const auto up = rotated ? pose.applyToVector(Vec3(0,0,1)) : Vec3(0,0,1);
        const auto origin = rotated ? pose.applyToPoint(Vec3()) : Vec3();
        const auto d = draftFaces(b,draftSideFaces(b,up),origin,up,3.*kPi/180.);
        const auto s = shellBody(d,{},1.);
        FK_CHECK(checkBody(s,{true,true,true}).empty());
        const auto v = massProperties(s).volume;
        if (rotated) FK_CHECK(std::abs(v-reference) < 1e-8*reference);
        reference=v;
    }
}

FK_TEST(StressDraftAfterOpenCornerCut) {
    // ID 567. La parete piana è ancora positiva quando la diagonale
    // dell'angolo interno raggiunge il raccordo esterno conico.
    constexpr double w=.065716, h=1.2;
    const Vec3 up(0,0,1);
    const auto box=makeBox(Frame3(),3.,2.2,h);
    FaceId top;
    for (auto f : box.faces()) {
        const auto &s=*box.face(f).surface;
        if (std::abs(s.normal(0,0).z())>.99 && std::abs(s.point(0,0).z()-h)<linearResolution()) top=f;
    }
    const auto shell=shellBody(box,{top},w);
    const auto rounded=blendEdges(shell,{nearestEdge(shell,Vec3(0,0,h/2),linearResolution())},w,false);
    const auto tool=makeBox(Frame3(Vec3(-.1,-.4,-.1),up,Vec3(1,0,0)),2.5,3.,1.5);
    const auto cut=booleanOperation(rounded,tool,BooleanOperation::Intersect);
    const auto sides=draftSideFaces(cut,up);
    for (double degrees : {1.27,1.4,1.5527774063436146}) {
        const auto angle=degrees*kPi/180., shift=h*std::tan(angle);
        FK_CHECK(w-2*shift>0.);
        const auto margin=w-2*shift-(w-shift)*(1.-1./std::sqrt(2.));
        bool crossing=false;
        try {
            const auto part=draftFaces(cut,sides,Vec3(),up,angle);
            FK_CHECK(checkBody(part,{true,true,true}).empty());
        } catch (const std::domain_error &error) {
            crossing=std::string(error.what()).find("attraversa la faccia")!=std::string::npos;
            FK_CHECK(crossing);
        }
        FK_CHECK(crossing==(margin<0.));
    }
}

namespace {
// Il raccordo resta un cilindro tangente a due piani. Le rette di
// contatto e le sezioni terminali sono verificate sul B-rep risultante.
void checkDraftedRounds(const Body &before, const Body &out, const BodyHistory &history,
                        int expected, double radius) {
    FK_CHECK(!out.isSheet() && out.shells().size() == 1);
    FK_CHECK(checkBody(out, {true,true,true}).empty());
    FK_CHECK(massProperties(out).volume > 0.);
    int count = 0;
    for (auto id : before.faces()) {
        if (before.face(id).surface->type() != SurfaceType::Cylinder) continue;
        const auto mapped = history.descendants(EntityKind::Face, 0, id.index);
        FK_CHECK(mapped.size() == 1);
        if (mapped.size() != 1) continue;
        const auto &face = out.face(FaceId(mapped.front()));
        if (face.surface->type() != SurfaceType::Cylinder) continue; // Foro assiale diventato conico.
        ++count;
        const auto &c = static_cast<const CylindricalSurface &>(*face.surface);
        FK_CHECK_NEAR(c.radius(), radius, linearResolution());
        int rails = 0;
        for (auto loop : face.loops) for (auto fin : out.loopFins(loop)) {
            const auto &edge = out.edge(out.fin(fin).edge);
            if (edge.curve->type() != CurveType::Line) {
                FK_CHECK(edge.curve->type() == CurveType::Ellipse || edge.curve->type() == CurveType::Circle);
                continue;
            }
            ++rails;
            const auto &plane = out.face(out.finFace(out.otherFin(fin)));
            FK_CHECK(plane.surface->type() == SurfaceType::Plane);
            const Vec3 n = plane.surface->normal(0,0) * (plane.sense ? 1. : -1.);
            FK_CHECK(std::abs(dot(n,c.frame().zDir())) <= angularResolution());
            for (double t : {edge.range.lo, edge.range.hi}) {
                const auto p = edge.curve->point(t) - c.frame().origin();
                const auto radial = p - dot(p,c.frame().zDir())*c.frame().zDir();
                FK_CHECK(distance(radial, n*(face.sense ? radius : -radius)) <= linearResolution());
            }
        }
        FK_CHECK(rails == 2);
    }
    FK_CHECK(count == expected);
}
}

FK_TEST(DraftAfterTransverseRound) {
    const auto box = makeBox(Frame3(),40,30,20);
    const Vec3 up(0,0,1);
    for (double degrees : {2.,5.}) {
        const double angle = degrees*kPi/180.;
        const auto sharp = draftFaces(box,draftSideFaces(box,up),{},up,angle);
        int cases = 0;
        for (auto id : box.edges()) {
            const auto &edge = box.edge(id);
            if (std::abs(dot(edge.curve->derivative(edge.range.lo),up)) > angularResolution()) continue;
            for (double radius : {1.,2.}) {
                const auto source = blendEdges(box,{id},radius,false);
                const auto bytes = writeBodyBinary(source);
                BodyHistory history;
                const auto result = draftFaces(source,draftSideFaces(source,up),{},up,angle,&history);
                checkDraftedRounds(source,result,history,1,radius);
                FK_CHECK(writeBodyBinary(source) == bytes);
                // Le facce piane di questo prisma conservano gli indici.
                const auto reference = blendEdges(sharp,{id},radius,false);
                FK_CHECK_NEAR(massProperties(result).volume,massProperties(reference).volume,1e-6);
                ++cases;
            }
        }
        FK_CHECK(cases == 16);
    }
}

FK_TEST(DraftAfterTransverseRoundProfiles) {
    const auto box = makeBox(Frame3(),40,30,20);
    const Vec3 up(0,0,1);
    const auto pose = Transform3::rotation({-5200,300,4100},{1,.35,.6},2.35);
    const auto exercise = [&](const Body &blank, bool rim) {
        std::vector<EdgeId> picked;
        for (auto id : blank.edges()) {
            const auto &edge = blank.edge(id);
            if (edge.curve->type() == CurveType::Line &&
                edge.curve->point(edge.range.lo).z()>19. && edge.curve->point(edge.range.hi).z()>19.) {
                picked.push_back(id);
                if (!rim) break;
            }
        }
        FK_CHECK(picked.size() == (rim ? 4u : 1u));
        const auto source = blendEdges(blank,picked,1.,false);
        const auto rotated = readBodyBinary(writeBodyBinary(transformBody(source,pose)));
        for (double degrees : {-3.,5.}) {
            double volume = 0.;
            for (bool placed : {false,true}) {
                const auto &body = placed ? rotated : source;
                const Vec3 axis = placed ? pose.applyToVector(up) : up;
                const Vec3 origin = placed ? pose.applyToPoint({}) : Vec3();
                BodyHistory history;
                const auto out = draftFaces(body,draftSideFaces(body,axis),origin,axis,degrees*kPi/180.,&history);
                checkDraftedRounds(body,out,history,int(picked.size()),1.);
                FK_CHECK(tessellate(out,{}).failedFaces == 0);
                if (placed) FK_CHECK_NEAR(massProperties(out).volume,volume,1e-6);
                else volume = massProperties(out).volume;
            }
        }
    };
    exercise(box,true);
    exercise(makePrism(Frame3(),{{0,0},{35,0},{43,21},{21,38},{0,29}},{},20),false);
    exercise(makePrism(Frame3(),{{0,0},{40,0},{40,12},{16,12},{16,30},{0,30}},{},20),false);
    exercise(booleanOperation(box,makeCylinder(Frame3({20,15,-1},up,{1,0,0}),5,22),BooleanOperation::Subtract),false);

    // Foro passante trasversale: manca la coppia di appoggi tangenti.
    const auto drilled = booleanOperation(box,makeCylinder(Frame3({-1,15,10},{1,0,0},up),3,42),BooleanOperation::Subtract);
    const auto bytes = writeBodyBinary(drilled);
    BodyHistory history;
    FK_CHECK_THROWS(draftFaces(drilled,draftSideFaces(drilled,up),{},up,.05,&history));
    FK_CHECK(history.operandCount() == 0 && writeBodyBinary(drilled) == bytes);
}

FK_TEST(DraftMixedRoundIntersection) {
    const Vec3 up(0,0,1);
    const auto pose = Transform3::rotation({2600,1900,-750},{.45,.2,-1},.77);
    const auto exercise = [&](const Body &blank, double slope) {
        const double cy=slope+std::hypot(1.,slope);
        const auto corner = Vec3(0,0,20);
        std::vector<EdgeId> picked;
        for (auto e : blank.edges()) {
            const auto p = blank.vertex(blank.edgeStart(e)).point;
            const auto q = blank.vertex(blank.edgeEnd(e)).point;
            if (std::min(distance(p,corner),distance(q,corner))<linearResolution() &&
                std::abs(p.x()-q.x())<linearResolution()) picked.push_back(e);
        }
        FK_CHECK(picked.size()==2);
        const auto source = blendEdges(blank,picked,1.,false);
        const auto placed = readBodyBinary(writeBodyBinary(transformBody(source,pose)));
        for (double degrees : {-3.,2.,5.,12.}) {
            const double angle = degrees*kPi/180.;
            double volume = 0.;
            for (bool moved : {false,true}) {
                const auto &body = moved ? placed : source;
                const auto axis = moved ? pose.applyToVector(up) : up;
                const auto origin = moved ? pose.applyToPoint({}) : Vec3();
                BodyHistory history;
                const auto result = draftFaces(body,draftSideFaces(body,axis),origin,axis,angle,&history);
                FK_CHECK(result.faces().size()==source.faces().size());
                FK_CHECK(!result.isSheet() && result.shells().size()==1);
                FK_CHECK(checkBody(result,{true,true,true}).empty());
                FK_CHECK(tessellate(result,{}).failedFaces==0);
                if (moved) FK_CHECK_NEAR(massProperties(result).volume,volume,1e-6);
                else volume = massProperties(result).volume;
                FaceId cone, cylinder;
                for (auto id : body.faces()) {
                    if (body.face(id).surface->type()!=SurfaceType::Cylinder) continue;
                    const auto mapped = history.descendants(EntityKind::Face,0,id.index);
                    FK_CHECK(mapped.size()==1);
                    const FaceId f(mapped.at(0));
                    if (result.face(f).surface->type()==SurfaceType::Cone) cone=f;
                    else cylinder=f;
                }
                FK_CHECK(cone.valid() && cylinder.valid());
                const auto &c = dynamic_cast<const CylindricalSurface &>(*result.face(cylinder).surface);
                FK_CHECK_NEAR(c.radius(),1.,linearResolution());
                bool shared=false;
                for (auto e : result.edges()) {
                    const auto &edge = result.edge(e);
                    const auto a=result.finFace(edge.forward), b=result.finFace(edge.backward);
                    if (!((a==cone && b==cylinder) || (a==cylinder && b==cone))) continue;
                    shared=true;
                    for (int i=0;i<=32;++i) {
                        const auto p=edge.curve->point(edge.range.lo+edge.range.length()*i/32.);
                        const auto q=moved ? pose.inverted().applyToPoint(p) : p;
                        FK_CHECK_NEAR(std::hypot(q.x()-1.,q.y()-cy),1.-q.z()*std::tan(angle),linearResolution());
                        FK_CHECK_NEAR(norm(cross(p-c.frame().origin(),c.frame().zDir())),1.,linearResolution());
                    }
                }
                FK_CHECK(shared==(degrees<5.));
                if (!shared) {
                    const Vec3 tip = origin+axis/std::tan(angle)+(moved ? pose.applyToVector({1,cy,0}) : Vec3(1,cy,0));
                    bool found=false;
                    for (auto v : result.vertices()) found |= distance(result.vertex(v).point,tip)<=linearResolution();
                    FK_CHECK(found);
                }
            }
        }
    };
    for (double dy : {-16.,0.,16.})
        exercise(makePrism(Frame3(),{{0,0},{40,dy},{40,35},{0,30}},{},20),dy/40.);
    exercise(makePrism(Frame3(),{{0,0},{40,0},{40,12},{16,12},{16,30},{0,30}},{},20),0.);
}

FK_TEST(DraftRoundedOpening) {
    const Vec3 up(0,0,1);
    const auto box=makeBox(Frame3(),40,30,20);
    const auto edge=nearestEdge(box,{20,0,20},linearResolution());
    const auto rounded=blendEdges(box,{edge},2.,false);
    for (double degrees : {-3.,4.}) {
        const double angle=degrees*kPi/180.;
        const auto solid=draftFaces(rounded,draftSideFaces(rounded,up),{},up,angle);
        FaceId top;
        for (auto f : solid.faces()) {
            const auto &face=solid.face(f);
            if (face.surface->type()==SurfaceType::Plane &&
                dot(face.surface->normal(0,0),up)*(face.sense ? 1. : -1.)>.999) top=f;
        }
        FK_CHECK(top.valid());
        const auto out=shellBody(solid,{top},1.);
        FK_CHECK(!out.isSheet() && out.shells().size()==1);
        FK_CHECK(checkBody(out,{true,true,true}).empty());
        FK_CHECK(massProperties(out).volume<massProperties(solid).volume);
        // Il piano interno taglia il cilindro esterno prima dell'apertura.
        bool trimmed=false;
        for (auto e : out.edges()) {
            const auto &line=out.edge(e);
            auto a=out.finFace(line.forward), b=out.finFace(line.backward);
            if (out.face(b).surface->type()==SurfaceType::Cylinder) std::swap(a,b);
            if (out.face(a).surface->type()!=SurfaceType::Cylinder ||
                out.face(b).surface->type()!=SurfaceType::Plane || line.curve->type()!=CurveType::Line) continue;
            const auto p=line.curve->point(line.range.lo+.5*line.range.length());
            if (std::abs(p.y()*std::cos(angle)-p.z()*std::sin(angle)-1.)>linearResolution()) continue;
            FK_CHECK(p.z()<20. && p.z()>18.);
            trimmed=true;
        }
        FK_CHECK(trimmed);
    }
}

FK_TEST(DraftMixedShell) {
    const Vec3 up(0,0,1);
    const auto box=makeBox(Frame3(),40,30,20);
    const auto top = [&](const Body &body) {
        for (auto f : body.faces()) {
            const auto &face=body.face(f);
            if (face.surface->type()==SurfaceType::Plane &&
                dot(face.surface->normal(0,0),up)*(face.sense ? 1. : -1.)>.999) return f;
        }
        return FaceId{};
    };
    const auto open=shellBody(box,{top(box)},2.);
    const auto inner=blendEdges(open,{nearestEdge(open,{2,2,11},linearResolution()),
                                     nearestEdge(open,{40,15,0},linearResolution())},1.,false);
    const double angle=4.*kPi/180.;
    const auto drafted=draftFaces(inner,draftSideFaces(inner,up),{},up,-angle);
    FK_CHECK(checkBody(drafted,{true,true,true}).empty());
    bool tip=false;
    for (auto v : drafted.vertices())
        tip |= distance(drafted.vertex(v).point,Vec3(3,3,1./std::tan(angle)))<=linearResolution();
    FK_CHECK(tip);

    const auto mixed=blendEdges(box,{nearestEdge(box,{0,0,10},linearResolution()),
                                     nearestEdge(box,{0,15,0},linearResolution())},1.,false);
    const auto solid=draftFaces(mixed,draftSideFaces(mixed,up),{},up,angle);
    const auto out=shellBody(solid,{top(solid)},1.5);
    FK_CHECK(!out.isSheet() && out.shells().size()==1);
    FK_CHECK(checkBody(out,{true,true,true}).empty());
    FK_CHECK(massProperties(out).volume<massProperties(solid).volume);
}

namespace {
const Vec3 draftZ(0,0,1);
const auto draftPose = Transform3::rotation({-24,31,110},{1,.35,.6},2.35);

Body roundAt(const Body &b, const std::vector<Vec3> &points, double r) {
    std::vector<EdgeId> edges;
    for (auto p : points) edges.push_back(nearestEdge(b,p,linearResolution()));
    return blendEdges(b,edges,r,false);
}

template<class Area>
double draftIntegral(double lo, double hi, Area area) {
    // Sezioni esatte, cambio di variabile per le tangenti orizzontali.
    constexpr int n=512;
    double sum=0.;
    for (int i=1;i<n;++i) {
        const double a=i*kPi/n;
        sum+=(i%2 ? 4. : 2.)*std::sin(a)*area(lo+.5*(hi-lo)*(1.-std::cos(a)));
    }
    return sum*kPi*(hi-lo)/(6.*n);
}

void checkDraftVolume(const Body &b, double volume) {
    FK_CHECK(checkBody(b,{true,true,true}).empty());
    FK_CHECK_NEAR(massProperties(b,1e-10).volume,volume,volume*1.e-7);
    FK_CHECK(!tessellate(b,{}).failedFaces);
}

void checkDraftTangency(const Body &b, FinId fin) {
    const auto &edge=b.edge(b.fin(fin).edge);
    for (int j=1;j<16;++j) {
        const double t=edge.range.lo+edge.range.length()*j/16.;
        auto normal=[&](FinId f) {
            const auto &face=b.face(b.finFace(f));
            const auto uv=b.fin(f).pcurve->point(t);
            FK_CHECK_NEAR(distance(face.surface->point(uv.x(),uv.y()),edge.curve->point(t)),0.,linearResolution());
            return (face.sense ? 1. : -1.)*face.surface->normal(uv.x(),uv.y());
        };
        FK_CHECK_NEAR(distance(normal(fin),normal(b.otherFin(fin))),0.,linearResolution());
    }
}

double capVolume(int count, double a) {
    const double r=2., slope=std::tan(a);
    const double lo=count==12 ? r+r*std::sin(a) : 0., hi=18.+r*std::sin(a);
    auto area=[&](double z,double b,double rho) {
        const double offset=b+(count==3 ? z*slope : b);
        return (30.-offset)*(25.-offset)-(count==3 ? 1. : 4.)*(1.-kPi/4.)*rho*rho;
    };
    auto cap=[&](double seam,double pole,double angle) {
        const double rho=r-seam*slope, m=r-pole*slope;
        const double w=std::cos(.5*(kHalfPi-angle));
        return draftIntegral(0.,1.,[&](double v) {
            const double u=1.-v, d=u*u+2.*w*u*v+v*v;
            const double z=pole+(seam-pole)*u*u/d;
            const double dz=2.*std::abs(pole-seam)*u*(w*u+v)/(d*d);
            const double h=z-(pole==0. ? 2. : 18.);
            const double b=(z-h)*slope+r/std::cos(a)-std::sqrt(std::max(0.,r*r-h*h));
            return dz*area(z,b,(rho*u*u+2.*w*m*u*v)/d);
        });
    };
    return draftIntegral(lo,hi,[&](double z){return area(z,z*slope,r-z*slope);})+
           cap(hi,20.,a)+(count==12 ? cap(lo,0.,-a) : 0.);
}
}

FK_TEST(DraftThreeRounds) {
    const auto box=makeBox(Frame3(),30,25,20);
    const std::vector<Vec3> points{{0,0,10},{15,0,20},{0,12,20},{30,0,10},{0,25,10},{30,25,10},
                                   {30,12,20},{15,25,20},{30,12,0},{15,25,0},{15,0,0},{0,12,0}};
    for (int count : {3,8,12}) {
        const auto src=roundAt(box,{points.begin(),points.begin()+count},2.);
        for (auto pose : {Transform3(),draftPose}) {
            const auto b=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
            const auto up=pose.applyToVector(draftZ), origin=pose.applyToPoint({});
            auto run=[&](double a){return draftFaces(b,draftSideFaces(b,up),origin,up,a);};
            for (double a : {2.*kPi/180.,std::atan(.1)-1.e-4}) {
                const auto out=run(a);
                checkDraftVolume(out,capVolume(count,a));
                int seams=0;
                for (auto f : out.faces()) if (out.face(f).surface->type()==SurfaceType::BSpline)
                    for (auto fin : out.loopFins(out.face(f).loops.front())) {
                        checkDraftTangency(out,fin);
                        ++seams;
                    }
                FK_CHECK(seams==(count==3 ? 3 : count==8 ? 12 : 24));
            }
            FK_CHECK_THROWS(run(std::atan(.1)+1.e-4));
        }
    }
}

namespace {
// A quota z il raccordo verticale toglie al rettangolo un segmento
// curvilineo. Il cilindro trasversale può tagliarlo solo in parte.
double mixedVolume(double a,double t=0.,bool open=false) {
    const double slope=std::tan(a), shift=t/std::cos(a), limit=open ? 20. : 20.-t;
    const double r=open ? 2. : std::max(0.,2.-t), center=18.*slope+2./std::cos(a);
    const double contact=18.+r*std::sin(a);
    const auto area=[&](double z) {
        const double d=z*slope+shift;
        double b=d;
        if (r>0. && z>contact)
            b=std::max(d,center-std::sqrt(std::max(0.,r*r-(z-18.)*(z-18.))));
        const double rho=2.-d, u=2.-b;
        double section=(30.-b-d)*(25.-2.*d);
        if (u>0.) section-=rho*u-.5*(u*std::sqrt(std::max(0.,rho*rho-u*u))+rho*rho*std::asin(u/rho));
        return section;
    };
    std::vector<double> cuts{t,limit};
    auto split=[&](double z){if (t<z && z<limit) cuts.push_back(z);};
    split(contact);
    split((2.-shift)/slope);
    if (r>0. && std::abs(center-2.)<r) split(18.+std::sqrt(r*r-(center-2.)*(center-2.)));
    if (open && t<2.) split(18.+2.*std::sin(a+std::acos(1.-t/2.)));
    std::sort(cuts.begin(),cuts.end());
    double sum=0.;
    for (size_t i=1;i<cuts.size();++i) sum+=draftIntegral(cuts[i-1],cuts[i],area);
    return sum;
}

Body mixedSource() {
    return roundAt(makeBox(Frame3(),30,25,20),{{0,0,10},{0,12,20}},2.);
}

void checkConeRails(const Body &b) {
    int rails=0;
    for (auto f : b.faces()) if (b.face(f).surface->type()==SurfaceType::Cone)
        for (auto fin : b.loopFins(b.face(f).loops.front())) {
            if (b.edge(b.fin(fin).edge).curve->type()!=CurveType::Line) continue;
            checkDraftTangency(b,fin);
            ++rails;
        }
    FK_CHECK(rails>=2);
}
}

namespace {
// Sezione del prisma a cinque lati. Il piano obliquo si sposta della
// stessa distanza normale degli altri quattro. Separando l'apice, l'area
// è quadratica in quota e la formula di Simpson è esatta.
double draftedPentagon(double lo, double h, double r, double inset, double rate, double second=0.) {
    auto area=[&](double z) {
        const double d=inset+rate*z, leg=5.+(std::sqrt(2.)-2.)*d;
        const double rho=std::max(0.,r-d);
        const double rho2=second>0. ? std::max(0.,second-d) : 0.;
        return (30.-2.*d)*(22.-2.*d)-.5*leg*leg-(1.-kPi/4.)*(rho*rho+rho2*rho2);
    };
    auto integral=[&](double a,double b) {
        return (b-a)*(area(a)+4.*area((a+b)/2.)+area(b))/6.;
    };
    const double tip=std::clamp((r-inset)/rate,lo,h);
    const double other=second>0. ? std::clamp((second-inset)/rate,lo,h) : tip;
    const auto a=std::min(tip,other),b=std::max(tip,other);
    return integral(lo,a)+integral(a,b)+integral(b,h);
}

Body drilledPentagon(double r,double second=0.) {
    auto b=makePrism(Frame3(),{{0,0},{30,0},{30,17},{25,22},{0,22}}, {},12.);
    b=roundAt(b,{{0,0,6}},r);
    if (second>0.) b=roundAt(b,{{30,0,6}},second);
    for (double x : {8.,20.}) {
        auto bit=makeCylinder(Frame3({x,10,-1},draftZ,{1,0,0}),1.5,14.);
        b=booleanOperation(b,bit,BooleanOperation::Subtract);
    }
    return b;
}

double drilledVolume(double r,double rate,double lo,double hi) {
    const double a=r+rate*lo,b=r+rate*hi;
    return kPi*(hi-lo)*(a*a+a*b+b*b)/3.;
}
}

FK_TEST(DraftVanishingRoundWithTwoBores) {
    constexpr double r=1.,h=12.;
    const auto source=drilledPentagon(r);
    for (auto pose : {Transform3(),draftPose}) {
        const auto b=readBodyBinary(writeBodyBinary(transformBody(source,pose)));
        const auto up=pose.applyToVector(draftZ), origin=pose.applyToPoint({});
        for (double factor : {.9999,1.0001,1.2}) {
            const double rate=factor*r/h;
            BodyHistory history;
            auto out=draftFaces(b,draftSideFaces(b,up),origin,up,std::atan(rate),&history);
            checkDraftVolume(out,draftedPentagon(0.,h,r,0.,rate)-2.*drilledVolume(1.5,rate,0.,h));
            checkConeRails(out);
            int holes=0;
            for (auto id : b.faces()) {
                const auto &face=b.face(id);
                if (face.surface->type()!=SurfaceType::Cylinder || face.loops.size()!=2) continue;
                const auto ids=history.descendants(EntityKind::Face,0,id.index);
                FK_CHECK(ids.size()==1);
                const auto &cone=out.face(FaceId(ids.at(0)));
                FK_CHECK(!cone.sense && cone.surface->type()==SurfaceType::Cone && cone.loops.size()==2);
                for (auto loop : face.loops) {
                    const auto edge=b.fin(b.loopFins(loop).front()).edge;
                    const auto edges=history.descendants(EntityKind::Edge,0,edge.index);
                    FK_CHECK(edges.size()==1);
                    const EdgeId child(edges.at(0));
                    FK_CHECK(out.edgeStart(child)==out.edgeEnd(child));
                    const auto vertices=history.descendants(EntityKind::Vertex,0,b.edgeStart(edge).index);
                    FK_CHECK(vertices.size()==1 && vertices.front()==out.edgeStart(child).index);
                    FK_CHECK(out.edge(child).curve->type()==CurveType::Circle);
                }
                ++holes;
            }
            FK_CHECK(holes==2);
        }
    }
}

FK_TEST(DraftInnerApexAfterShellWithTwoBores) {
    constexpr double r=1.5,w=1.25,h=12.;
    const auto source=drilledPentagon(r);
    FaceId top;
    for (auto f : source.faces()) {
        const auto &s=*source.face(f).surface;
        if (s.type()==SurfaceType::Plane && std::abs(s.point(0,0).z()-h)<linearResolution()) top=f;
    }
    const auto shell=shellBody(source,{top},w);
    for (auto pose : {Transform3(),draftPose}) {
        const auto b=readBodyBinary(writeBodyBinary(transformBody(shell,pose)));
        const auto up=pose.applyToVector(draftZ), origin=pose.applyToPoint({});
        for (double factor : {.9999,1.0001,2.5}) {
            const double rate=-factor*(r-w)/h;
            auto out=draftFaces(b,draftSideFaces(b,up),origin,up,std::atan(rate));
            // I due tubi sono uniti al fondo. Le pareti della cavità
            // seguono la pendenza opposta.
            const double volume=draftedPentagon(0.,h,r,0.,rate)-draftedPentagon(w,h,r,w,-rate)
                -2.*drilledVolume(1.5,rate,0.,h)+2.*drilledVolume(1.5+w,-rate,w,h);
            checkDraftVolume(out,volume);
            int rails=0;
            for (auto id : out.faces()) {
                const auto &face=out.face(id);
                if (face.surface->type()!=SurfaceType::Cone || face.sense || face.loops.size()!=1) continue;
                for (auto fin : out.loopFins(face.loops.front())) {
                    if (out.edge(out.fin(fin).edge).curve->type()!=CurveType::Line) continue;
                    checkDraftTangency(out,fin);
                    ++rails;
                }
            }
            FK_CHECK(rails==2);
        }
    }
}

FK_TEST(DraftTwoApexHeightsAfterReread) {
    constexpr double h=12.;
    const auto far=Transform3::rotation({5000,-3200,2100},{-.7,.4,1},2.13);
    for (bool hollow : {false,true}) {
        const double r=hollow ? 1.5 : 1., second=1.3*r, w=hollow ? 1.25 : 0.;
        auto source=drilledPentagon(r,second);
        if (hollow) {
            FaceId top;
            for (auto f : source.faces()) {
                const auto &s=*source.face(f).surface;
                if (s.type()==SurfaceType::Plane && std::abs(s.point(0,0).z()-h)<linearResolution()) top=f;
            }
            source=shellBody(source,{top},w);
        }
        for (auto pose : {Transform3(),draftPose,far}) {
            const auto b=readBodyBinary(writeBodyBinary(transformBody(source,pose)));
            const auto up=pose.applyToVector(draftZ), origin=pose.applyToPoint({});
            for (double radius : {r,second}) for (double factor : {.9999,1.0001,1.2}) {
                const double rate=(hollow ? -1. : 1.)*factor*(radius-w)/h;
                auto out=draftFaces(b,draftSideFaces(b,up),origin,up,std::atan(rate));
                double expected=draftedPentagon(0.,h,r,0.,rate,second)-2.*drilledVolume(1.5,rate,0.,h);
                if (hollow)
                    expected-=draftedPentagon(w,h,r,w,-rate,second)-2.*drilledVolume(1.5+w,-rate,w,h);
                checkDraftVolume(out,expected);
                int rails=0;
                for (auto id : out.faces()) {
                    const auto &face=out.face(id);
                    if (face.surface->type()!=SurfaceType::Cone || face.loops.size()!=1) continue;
                    for (auto fin : out.loopFins(face.loops.front())) {
                        if (out.edge(out.fin(fin).edge).curve->type()!=CurveType::Line) continue;
                        checkDraftTangency(out,fin);
                        ++rails;
                    }
                }
                FK_CHECK(rails==(hollow ? 8 : 4));
            }
        }
    }
}

FK_TEST(DraftMixedCavitySections) {
    const auto source=mixedSource();
    for (double degrees : {2.,5.,6.2}) {
        const double a=degrees*kPi/180.;
        const auto d=draftFaces(source,draftSideFaces(source,draftZ),{},draftZ,a);
        for (auto pose : {Transform3(),draftPose}) {
            const auto body=readBodyBinary(writeBodyBinary(transformBody(d,pose)));
            FaceId top;
            for (auto f : body.faces()) {
                const auto &face=body.face(f);
                if (face.surface->type()==SurfaceType::Plane &&
                    dot(face.surface->normal(0,0),pose.applyToVector(draftZ))*(face.sense ? 1. : -1.)>.999) top=f;
            }
            FK_CHECK(top.valid());
            for (bool open : {false,true}) {
                std::vector<double> thickness{.5,1.,1.5,2.5};
                if (degrees==2.) {
                    const double threshold=(2.-20.*std::tan(a))*std::cos(a)/(open ? 1. : 1.-std::sin(a));
                    thickness.push_back(threshold-.001);
                    thickness.push_back(threshold+.001);
                }
                std::vector<FaceId> removed;
                if (open) removed.push_back(top);
                for (auto t : thickness) {
                    const auto result=shellBody(body,removed,t);
                    checkDraftVolume(result,mixedVolume(a)-mixedVolume(a,t,open));
                    checkConeRails(result);
                }
            }
        }
    }
}

FK_TEST(DraftUnequalRollingRadii) {
    const auto axial=roundAt(makeBox(Frame3(),30,25,20),{{0,0,10}},4.);
    const auto source=roundAt(axial,{{0,12,20}},2.);
    const double limit=std::acos(2./std::hypot(4.,18.))-std::atan2(18.,4.);
    for (auto pose : {Transform3(),draftPose}) {
        const auto body=readBodyBinary(writeBodyBinary(transformBody(source,pose)));
        const auto up=pose.applyToVector(draftZ);
        auto run=[&](double a){return draftFaces(body,draftSideFaces(body,up),pose.applyToPoint({}),up,a);};
        for (double a : {2.*kPi/180.,limit-.0001}) {
            const double meet=18.+2.*std::sin(a);
            auto area=[&](double z) {
                const double b=z<=meet ? z*std::tan(a) :
                    18.*std::tan(a)+2./std::cos(a)-std::sqrt(4.-(z-18.)*(z-18.));
                const double w=b+z*std::tan(a);
                return (30.-w)*(25.-w)-(1.-kPi/4.)*(4.-b)*(4.-b);
            };
            const auto result=run(a);
            checkDraftVolume(result,draftIntegral(0.,meet,area)+draftIntegral(meet,20.,area));
            int seams=0;
            for (auto f : result.faces()) if (result.face(f).surface->type()==SurfaceType::Torus)
                for (auto fin : result.loopFins(result.face(f).loops.front())) {
                    checkDraftTangency(result,fin);
                    ++seams;
                }
            FK_CHECK(seams==4);
        }
        FK_CHECK_THROWS(run(limit+.0001));
    }
}

FK_TEST(DraftUnequalPocketStops) {
    const auto block=makeBox(Frame3({-10,-10,-8},draftZ,{1,0,0}),50,45,28);
    const auto pocket=booleanOperation(block,makeBox(Frame3(),30,25,20),BooleanOperation::Subtract);
    for (bool axialFirst:{false,true}) for (bool pair:{false,true}) {
        const double r=2., R=axialFirst ? 1.5 : 2.5;
        std::vector<Vec3> bottom{{0,12,0}};
        if (pair) bottom.push_back({15,0,0});
        const auto src=axialFirst ? roundAt(roundAt(pocket,{{0,0,10}},R),bottom,r)
                                  : roundAt(roundAt(pocket,bottom,r),{{0,0,10}},R);
        for (auto pose:{Transform3(),draftPose,Transform3::reflection({1,3,5},{.3,-1,.5})}) {
            const auto body=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
            const auto up=pose.applyToVector(draftZ);
            std::vector<FaceId> inside;
            for (auto id:draftSideFaces(body,up)) {
                const auto f=body.loopFins(body.face(id).loops.front()).front();
                const auto p=pose.inverted().applyToPoint(body.vertex(body.finStart(f)).point);
                if (p.x()>-5. && p.x()<35. && p.y()>-5. && p.y()<30.) inside.push_back(id);
            }
            const double a=.15, slope=std::tan(a), meet=r-r*std::sin(a);
            const double limit=R/slope+(axialFirst ? 0. : meet);
            for (double z0:{0.,limit-.1,limit+.1}) {
                const auto apply=[&](){return draftFaces(body,inside,pose.applyToPoint({0,0,z0}),up,a);};
                if (z0>limit) {
                    bool rejected=false;
                    try { (void)apply(); } catch (const std::domain_error &) { rejected=true; }
                    FK_CHECK(rejected);
                    continue;
                }
                const auto result=readBodyBinary(writeBodyBinary(apply()));
                const auto area=[&](double z) {
                    const double d=(z0-z)*slope, rho=R-d;
                    const double b=z>=meet ? d : r/std::cos(a)+(z0-r)*slope-std::sqrt(z*(2.*r-z));
                    const double p=b-d, q=pair ? p : 0.;
                    double s=(30.-b-d)*(25.-2.*d-q);
                    if (z>=meet || axialFirst) s-=(1.-kPi/4.)*rho*rho;
                    if (axialFirst) s+=(p+q)*rho-p*q+std::max(0.,p-rho)*std::max(0.,q-rho);
                    return s;
                };
                checkDraftVolume(result,50.*45.*28.-draftIntegral(0.,meet,area)-draftIntegral(meet,20.,area));
                int contacts=0;
                for (auto f:result.faces()) {
                    const auto &face=result.face(f);
                    if (face.surface->type()!=SurfaceType::Cone && face.surface->type()!=SurfaceType::Cylinder) continue;
                    for (auto fin:result.loopFins(face.loops.front())) {
                        const auto &other=result.face(result.finFace(result.otherFin(fin)));
                        if (other.surface->type()!=SurfaceType::Plane) continue;
                        if (face.surface->type()==SurfaceType::Cylinder &&
                            std::abs(dot(static_cast<const CylindricalSurface &>(*face.surface).frame().zDir(),
                                         other.surface->normal(0,0)))>angularResolution()) continue;
                        const double nz=std::abs(dot(up,other.surface->normal(0,0)));
                        if (std::abs(nz-std::sin(a))>angularResolution() &&
                            !(face.surface->type()==SurfaceType::Cylinder && nz>1.-angularResolution() &&
                              std::abs(dot(up,static_cast<const Plane &>(*other.surface).frame().origin()-pose.applyToPoint({})))<=linearResolution())) continue;
                        checkDraftTangency(result,fin);
                        ++contacts;
                    }
                }
                FK_CHECK(contacts==(pair ? 6 : 4));
            }
        }
    }
}

FK_TEST(DraftUnequalConeMitre) {
    auto base=roundAt(makeBox(Frame3(),30,25,20),{{0,12,20},{15,0,20}},1.);
    for (double R:{3.,4.}) {
        const auto src=roundAt(base,{{0,0,10}},R);
        // Il piano di testa taglia il cono prima della bisettrice
        // quando la semilarghezza u supera rho/sqrt(2).
        const auto gap=[&](double a) {
            return (R-20.*std::tan(a))*(1.-std::sqrt(.5))+std::tan(a)-1./std::cos(a);
        };
        double lo=-.1,hi=.1;
        for (int i=0;i<50;++i) {
            const double a=.5*(lo+hi);
            (gap(a)>0. ? lo : hi)=a;
        }
        for (double a:{lo-.001,hi+.001}) {
            const double slope=std::tan(a), meet=19.+std::sin(a);
            const auto area=[&](double z) {
                const double d=z*slope, rho=R-d;
                const double b=z<=meet ? d : 19.*slope+1./std::cos(a)-std::sqrt((20.-z)*(z-18.));
                const double u=std::min(R-b,rho);
                double s=(30.-b-d)*(25.-b-d);
                if (u>rho*std::sqrt(.5))
                    s-=u*(u-std::sqrt(std::max(0.,rho*rho-u*u)))-rho*rho*(std::asin(u/rho)-kPi/4.);
                return s;
            };
            const double volume=draftIntegral(0.,meet,area)+draftIntegral(meet,20.,area);
            for (auto pose:{Transform3(),draftPose,Transform3::reflection({1,3,5},{.3,-1,.5})}) {
                const auto b=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
                const auto up=pose.applyToVector(draftZ);
                const auto result=readBodyBinary(writeBodyBinary(
                    draftFaces(b,draftSideFaces(b,up),pose.applyToPoint({}),up,a)));
                checkDraftVolume(result,volume);
                int contacts=0, arc=0;
                for (auto f:result.faces()) {
                    auto &face=result.face(f);
                    if (face.surface->type()!=SurfaceType::Cone && face.surface->type()!=SurfaceType::Cylinder) continue;
                    for (auto fin:result.loopFins(face.loops.front())) {
                        auto &side=result.face(result.finFace(result.otherFin(fin)));
                        if (side.surface->type()!=SurfaceType::Plane) continue;
                        const auto n=side.surface->normal(0,0);
                        if (face.surface->type()==SurfaceType::Cylinder) {
                            if (std::abs(dot(n,static_cast<const CylindricalSurface &>(*face.surface).frame().zDir()))>angularResolution()) continue;
                        } else if (std::abs(dot(n,up))>1.-angularResolution()) {
                            if (dot(up,static_cast<const Plane &>(*side.surface).frame().origin()-pose.applyToPoint({}))>10.) ++arc;
                            continue;
                        }
                        checkDraftTangency(result,fin);
                        ++contacts;
                    }
                }
                FK_CHECK(contacts==6 && arc==(gap(a)>0. ? 1 : 0));
            }
        }
    }
}

// Flusso attraverso l'inviluppo calcolato in coordinate polari sul
// cerchio caratteristico, indipendentemente dai poli della NURBS.
// Il campo (x-piano(z),0,0) ha divergenza unitaria.
double channelCut(double R,double r,double a,double dz,double tOffset=0.) {
    const double s=std::sin(a), c=std::cos(a);
    const double g0=(R+dz*s-r*c)/(c*c), g1=R-r, factor=std::min(g1/g0,std::pow(g1/g0,.75));
    const double k=factor*std::tan(.5*(kHalfPi-a)), start=2.*k*g0*s/c;
    const Vec3 A(c,0.,s);
    const auto integral=[](double hi,auto f) {
        const int n=96;
        double sum=f(0.)+f(hi);
        for (int i=1;i<n;++i) sum+=(i%2 ? 4. : 2.)*f(hi*i/n);
        return sum*hi/(3.*n);
    };
    const double flux=integral(1.,[&](double v) {
        const double g=g0+(g1-g0)*v*v*(3.-2.*v)+start*v*(1.-v)*(1.-v);
        const double q=R-g, d=6.*(g1-g0)*v*(1.-v)+start*(1.-v)*(1.-3.*v);
        const double dd=6.*(g1-g0)*(1.-2.*v)+start*(6.*v-4.);
        const double w=1.+(factor-1.)*v, den=w*w+k*k*v*v;
        const double theta=a+2.*std::atan(k*v/w), dt=2.*k/den, ddt=-dt*2.*(w*(factor-1.)+k*k*v)/den;
        const Vec3 N(0,std::cos(theta),std::sin(theta)), L(0,-N.z(),N.y());
        auto dx=[&](Vec3 p,double h){return Vec3((h-s*p.z())/c,p.y(),p.z());};
        const auto center=dx(g*N+Vec3(0,0,dz),r*c-q);
        const auto t=dx(d*N+g*dt*L,d);
        const auto acc=dx((dd-g*dt*dt)*N+(2.*d*dt+g*ddt)*L,dd);
        const auto axis=normalized(t);
        const double m=d/norm(t), l=std::sqrt(1.-m*m);
        const auto U=(A-m*axis)/l,V=cross(axis,U);
        const double angle=std::atan2(dot(N,V),dot(N,U));
        return integral(angle,[&](double u) {
            const auto normal=m*axis+l*(std::cos(u)*U+std::sin(u)*V);
            const auto pt=center+q*normal;
            const double live=std::max(0.,q-tOffset);
            const double speed=(dot(t,t)-d*d+live*(dd-dot(normal,acc)))/norm(t);
            // La parallela sposta anche il piano di riferimento. Se
            // il cerchio si esaurisce, il flusso residuo è nullo.
            return (r-pt.z()*std::tan(a)-pt.x()+tOffset*(normal.x()+normal.z()*std::tan(a)-1./c))*live*normal.x()*speed;
        });
    });
    R-=tOffset;
    r-=tOffset;
    const auto excess=integral(kHalfPi-a,[&](double u) {
        const double theta=u+a, h=r*(1.-std::sin(theta));
        const double shift=r*((1.-s*std::sin(theta))/c-std::cos(theta));
        return shift*std::sqrt(h*(2.*R-h))*r*std::cos(theta);
    });
    return flux-excess;
}
FK_TEST(DraftCircularChannel) {
    // Il raccordo minore prosegue lungo la testa per tangenza.
    const auto src=roundAt(roundAt(makeBox(Frame3(),30,25,20),{{15,0,20}},3.),{{0,0,10}},1.);
    double lo=0.,hi=.1;
    for (int i=0;i<50;++i) {
        const double a=.5*(lo+hi), c=std::cos(a);
        (3.+17.*std::sin(a)<3.*c*c+c ? lo : hi)=a;
    }
    for (double a:{-.04,.035,lo-.0005,hi+.0005}) for (auto pose:{Transform3(),draftPose,
             Transform3::reflection({1,3,5},{.3,-1,.5})}) {
        const auto b=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
        const auto up=pose.applyToVector(draftZ);
        const auto apply=[&](){return draftFaces(b,draftSideFaces(b,up),pose.applyToPoint({}),up,a);};
        if (a>hi) {
            bool refused=false;
            try { (void)apply(); } catch (const std::domain_error &) { refused=true; }
            FK_CHECK(refused);
            continue;
        }
        const auto result=readBodyBinary(writeBodyBinary(apply()));
        const double meet=17.+3.*std::sin(a), small=19.+std::sin(a);
        const auto area=[&](double z) {
            const double d=z*std::tan(a);
            const auto trim=[&](double r) {
                return z<=20.-r+r*std::sin(a) ? d : (20.-r)*std::tan(a)+r/std::cos(a)
                    -std::sqrt((20.-z)*(z-20.+2.*r));
            };
            const double base=(30.-d-trim(1.))*(25.-d-trim(3.));
            return z<=meet ? base-(1.-kPi/4.)*(1.-d)*(1.-d) : base;
        };
        const double expected=draftIntegral(0.,meet,area)+draftIntegral(meet,small,area)
            +draftIntegral(small,20.,area)-channelCut(3.,1.,a,17.);
        checkDraftVolume(result,expected);
        int contacts=0;
        for (auto id:result.faces()) {
            const auto &face=result.face(id);
            if (face.surface->type()!=SurfaceType::BSpline) continue;
            for (auto fin:result.loopFins(face.loops.front())) {
                checkDraftTangency(result,fin);
                ++contacts;
            }
        }
        FK_CHECK(contacts==4);
    }
}

FK_TEST(DraftRollingPocket911) {
    // rb 911. Due raccordi del fondo proseguono l'uno nell'altro
    // sul toro. Nella sezione la riduzione del raggio è b, non d.
    const double x=37.836711723357439, y=37.382037285715342, h=25.525414117146283;
    const double r=.3121415467467159, R=1.4531454124487937, a=.0627304460669363;
    const auto block=makeBox(Frame3({-10,-10,-8},draftZ,{1,0,0}),x+20.,y+20.,h+8.);
    const auto pocket=booleanOperation(block,makeBox(Frame3(),x,y,h),BooleanOperation::Subtract);
    const auto src=roundAt(roundAt(pocket,{{0,0,h/2}},R),{{0,y/2,0},{x/2,0,0},{x/2,y,0}},r);
    const double meet=r-r*std::sin(a);
    auto area=[&](double z) {
        const double d=-z*std::tan(a);
        const double b=z>=meet ? d : r/std::cos(a)-r*std::tan(a)-std::sqrt(z*(2.*r-z));
        return (x-b-d)*(y-2.*b)-(1.-kPi/4.)*(R-b)*(R-b);
    };
    const double expected=(x+20.)*(y+20.)*(h+8.)-draftIntegral(0.,meet,area)-draftIntegral(meet,h,area);
    for (auto pose : {Transform3(),draftPose}) {
        const auto body=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
        const auto up=pose.applyToVector(draftZ);
        std::vector<FaceId> inside;
        for (auto id : draftSideFaces(body,up)) {
            const auto f=body.loopFins(body.face(id).loops.front()).front();
            const auto p=pose.inverted().applyToPoint(body.vertex(body.finStart(f)).point);
            if (p.x()>-5. && p.x()<x+5. && p.y()>-5. && p.y()<y+5.) inside.push_back(id);
        }
        checkDraftVolume(draftFaces(body,inside,pose.applyToPoint({}),up,a),expected);
    }
}

FK_TEST(DraftPocketAxialTip) {
    const auto block=makeBox(Frame3({-10,-10,-8},draftZ,{1,0,0}),50,45,28);
    const auto pocket=booleanOperation(block,makeBox(Frame3(),30,25,20),BooleanOperation::Subtract);
    for (double r : {1.,2.5}) {
        const auto src=roundAt(pocket,{{0,0,10}},r);
        for (auto pose : {Transform3(),draftPose}) {
            const auto body=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
            const auto up=pose.applyToVector(draftZ);
            std::vector<FaceId> inside;
            for (auto id : draftSideFaces(body,up)) {
                const auto f=body.loopFins(body.face(id).loops.front()).front();
                const auto p=pose.inverted().applyToPoint(body.vertex(body.finStart(f)).point);
                if (p.x()>-5. && p.x()<35. && p.y()>-5. && p.y()<30.) inside.push_back(id);
            }
            FK_CHECK(inside.size()==5);
            const double limit=std::atan(r/20.);
            for (double a : {3.*kPi/180.,6.*kPi/180.,9.*kPi/180.,12.*kPi/180.,limit-.0001,limit+.0001}) {
                const auto out=draftFaces(body,inside,pose.applyToPoint({}),up,-a);
                const double k=std::tan(a), h=std::min(20.,r/k);
                const double sharp=30.*25.*20.-55.*k*400.+4.*k*k*8000./3.;
                const double corner=(1.-kPi/4.)*h*(r*r-r*h*k+h*h*k*k/3.);
                checkDraftVolume(out,50.*45.*28.-sharp+corner);
                int rails=0;
                for (auto id : out.faces()) if (out.face(id).surface->type()==SurfaceType::Cone)
                    for (auto fin : out.loopFins(out.face(id).loops.front())) {
                        const auto &adj=out.face(out.finFace(out.otherFin(fin)));
                        if (adj.surface->type()!=SurfaceType::Plane || std::abs(dot(adj.surface->normal(0,0),up))>.99) continue;
                        checkDraftTangency(out,fin);
                        ++rails;
                    }
                FK_CHECK(rails==2);
            }
        }
    }
}

FK_TEST(DraftTipAtMovedContact) {
    const auto source=mixedSource();
    // (18 + 2 sin(a)) tan(a) = 2.
    double lo=0., hi=.2;
    for (int i=0;i<60;++i) {
        const double a=.5*(lo+hi);
        if ((18.+2.*std::sin(a))*std::tan(a)<2.) lo=a;
        else hi=a;
    }
    const double axisLimit=std::atan(2./18.);
    for (auto pose : {Transform3(),draftPose}) {
        const auto body=readBodyBinary(writeBodyBinary(transformBody(source,pose)));
        const auto up=pose.applyToVector(draftZ);
        for (double a : {lo-.00001,hi+.00001,6.28*kPi/180.,6.31*kPi/180.,6.34*kPi/180.,
                         axisLimit-.00001,axisLimit+.00001}) {
            const auto result=draftFaces(body,draftSideFaces(body,up),pose.applyToPoint({}),up,a);
            checkDraftVolume(result,mixedVolume(a));
            checkConeRails(result);
            const auto tip=pose.applyToPoint({2.,2.,2./std::tan(a)});
            bool found=false;
            for (auto v : result.vertices()) found|=distance(result.vertex(v).point,tip)<=linearResolution();
            FK_CHECK(found==(a>hi));
        }
    }
}

FK_TEST(DraftReopenCone) {
    for (bool mixed : {false,true}) {
        const auto src=roundAt(makeBox(Frame3(),30,25,20),{{mixed ? 0. : 30.,0,10},{0,12,20}},2.);
        const auto apply=[](const Body &b,const Transform3 &pose,double a) {
            const auto up=pose.applyToVector(draftZ);
            return draftFaces(b,draftSideFaces(b,up),pose.applyToPoint({}),up,a);
        };
        const double limit=mixed ? 6.264845801378625*kPi/180. : std::atan(.1);
        for (auto initial : {2.*kPi/180.,8.*kPi/180.}) {
            const auto first=apply(src,Transform3(),initial);
            for (auto pose : {Transform3(),draftPose}) {
                const auto input=readBodyBinary(writeBodyBinary(transformBody(first,pose)));
                for (auto a : {-3.*kPi/180.,limit-.0001,limit+.0001,9.*kPi/180.}) {
                    const auto twice=apply(input,pose,a);
                    const auto direct=apply(src,Transform3(),a);
                    double expected=mixedVolume(a);
                    if (!mixed) {
                        auto area=[&](double z) {
                            const double d=z*std::tan(a);
                            const double b=z<18.+2.*std::sin(a) ? d : 18.*std::tan(a)+2./std::cos(a)-
                                std::sqrt(std::max(0.,4.-(z-18.)*(z-18.)));
                            const double r=std::max(0.,2.-d);
                            return (30.-b-d)*(25.-2.*d)-(1.-kPi/4.)*r*r;
                        };
                        const double h=18.+2.*std::sin(a);
                        expected=draftIntegral(0.,h,area)+draftIntegral(h,20.,area);
                    }
                    checkDraftVolume(twice,expected);
                    FK_CHECK_NEAR(massProperties(direct,1.e-10).volume,expected,expected*1.e-7);
                    const auto up=pose.applyToVector(draftZ);
                    int rails=0;
                    for (auto id : twice.faces()) if (twice.face(id).surface->type()==SurfaceType::Cone)
                        for (auto fin : twice.loopFins(twice.face(id).loops.front())) {
                            const auto &adj=twice.face(twice.finFace(twice.otherFin(fin)));
                            if (adj.surface->type()!=SurfaceType::Plane || std::abs(dot(adj.surface->normal(0,0),up))>.99) continue;
                            checkDraftTangency(twice,fin);
                            ++rails;
                        }
                    FK_CHECK(rails==2);
                }
            }
        }
    }
}

FK_TEST(DraftMixedCavityMovedPlane) {
    // sh 596. L'apice interno supera il nuovo coperchio, ma resta
    // sotto il piano esterno. Il raccordo termina con un arco.
    const double x=27.39166820421815, y=21.5370551450178, h=24.97409834852442;
    const double r=1.181739853159524, R=1.860528515721671, t=.7784780849236995, a=.04387200275421915;
    const auto top=roundAt(makeBox(Frame3(),x,y,h),{{0,y/2,h},{x/2,0,h}},r);
    const auto source=roundAt(top,{{x,0,h/2},{x,y,h/2}},R);
    const auto volume=[&](double offset) {
        const double radius=r-offset, meet=h-r+radius*std::sin(a);
        const auto area=[&](double z) {
            const double d=z*std::tan(a)+offset/std::cos(a), rho=R-d;
            const double b=z<=meet ? d : (h-r)*std::tan(a)+r/std::cos(a)-
                std::sqrt(std::max(0.,radius*radius-(z-h+r)*(z-h+r)));
            const double u=std::max(0.,R-b);
            return (x-b-d)*(y-b-d)-(1.-kPi/4.)*rho*rho-
                (rho*u-.5*(u*std::sqrt(std::max(0.,rho*rho-u*u))+rho*rho*std::asin(u/rho)));
        };
        return draftIntegral(offset,meet,area)+draftIntegral(meet,h-offset,area);
    };
    for (auto pose : {Transform3(),draftPose}) {
        const auto body=readBodyBinary(writeBodyBinary(transformBody(source,pose)));
        const auto up=pose.applyToVector(draftZ);
        const auto result=shellBody(draftFaces(body,draftSideFaces(body,up),pose.applyToPoint({}),up,a),{},t);
        const double expected=volume(0.)-volume(t);
        checkDraftVolume(result,expected);
        const auto mesh=tessellate(result,{});
        double triangles=0.;
        for (const auto &f : mesh.faces) for (auto tri : f.triangles)
            triangles+=dot(f.points[tri[0]],cross(f.points[tri[1]],f.points[tri[2]]))/6.;
        FK_CHECK_NEAR(triangles,expected,.01*expected);
        for (auto id : result.faces()) {
            const auto &face=result.face(id);
            if (face.sense || face.surface->type()!=SurfaceType::Cone) continue;
            for (auto fin : result.loopFins(face.loops.front())) {
                const auto p=pose.inverted().applyToPoint(result.vertex(result.finStart(fin)).point);
                FK_CHECK(p.z()<=h-t+linearResolution());
                if (result.edge(result.fin(fin).edge).curve->type()==CurveType::Line)
                    checkDraftTangency(result,fin);
            }
        }
    }
}

namespace {
// Geometrie in memoria dalla campagna sh, in millimetri e radianti.
// Maschere dei lati in ordine x-, x+, y-, y+. Per gli spigoli assiali
// il bit 2*i+j indica il vertice (i*x,j*y). Le ultime due maschere
// descrivono i fianchi effettivi dopo la propagazione del Raggio.
struct DraftShellCase {
    int seed;
    double x,y,h,r,rv,z0,a,t;
    int top,bottom,axial;
    bool verticalFirst,open;
    int topAfter,bottomAfter;
};

Body roundedBlank(const DraftShellCase &c) {
    std::vector<Vec3> flat, vertical;
    const Vec3 mid[]={{0,c.y/2,0},{c.x,c.y/2,0},{c.x/2,0,0},{c.x/2,c.y,0}};
    for (int i=0;i<4;++i) {
        if (c.top&(1<<i)) flat.push_back(mid[i]+draftZ*c.h);
        if (c.bottom&(1<<i)) flat.push_back(mid[i]);
        if (c.axial&(1<<i)) vertical.emplace_back(i/2 ? c.x : 0.,i%2 ? c.y : 0.,c.h/2.);
    }
    const auto box=makeBox(Frame3(),c.x,c.y,c.h);
    if (c.r==c.rv) {
        flat.insert(flat.end(),vertical.begin(),vertical.end());
        return roundAt(box,flat,c.r);
    }
    if (c.verticalFirst) return roundAt(roundAt(box,vertical,c.rv),flat,c.r);
    return roundAt(roundAt(box,flat,c.r),vertical,c.rv);
}

// Le due pezze hanno lo stesso contorno. Per correggere il volume
// ottenuto dalle sezioni circolari basta integrare la differenza di
// flusso di (0,0,z) fra la parallela e la pezza a raggio ridotto.
// Coordinate angolari fisiche, indipendenti dai parametri razionali.
double capFlux(double R,double a,double delta,double t) {
    const double s=std::sin(a), c=std::cos(a), drift=delta/(1.-s);
    return draftIntegral(a,kHalfPi,[&](double q) {
        const double sn=std::sin(q), cs=std::cos(q);
        const double C=drift*(1.-std::cos(q-a)), D=drift*std::sin(q-a);
        return draftIntegral(0.,kHalfPi,[&](double phi) {
            const double n=std::cos(phi)+std::sin(phi), m=std::cos(phi)-std::sin(phi);
            const double x=R*cs,y=R*sn-D*(n-1.),L=std::hypot(x,y);
            const double psiQ=R*(R-drift*(n-1.)*c)/(L*L),psiPhi=-x*D*m/(L*L);
            const double b=x+delta-C-t*x/L, z=R*sn-t*y/L;
            const double bPhi=t*y/L*psiPhi, bQ=-R*sn-D+t*y/L*psiQ;
            const double reduced=(R-t)*cs+delta-C;
            return z*(bPhi*D*m-b*(bQ+D*n))-
                   (R-t)*sn*reduced*((R-t)*sn-D*(n-1.));
        });
    });
}

// Volume indipendente dalla B-rep. Si integra la sezione rettangolare
// ritagliata dai cilindri e dai settori circolari ancora visibili.
double draftShellSections(const DraftShellCase &c,double t,bool mitre=false) {
    const double s=std::sin(c.a),co=std::cos(c.a),slope=std::tan(c.a);
    const double bottom=std::max(0.,c.r-t), top=c.open ? c.r : bottom;
    const double lo=c.r+bottom*s,hi=c.h-c.r+top*s,limit=c.h-(c.open ? 0. : t);
    auto area=[&](double z) {
        const double side=(z-c.z0)*slope+t/co, rho=c.rv-side;
        const bool upper=z>hi;
        const double center=upper ? c.h-c.r : c.r;
        const double r=upper ? top : bottom;
        const int mask=upper ? c.topAfter : c.bottomAfter;
        const double inset=(center-c.z0)*slope+c.r/co-std::sqrt(std::max(0.,r*r-(z-center)*(z-center)));
        const bool cut=r>0. && (upper || z<lo) && inset>side;
        auto at=[&](int i){return cut && (mask&(1<<i)) ? inset : side;};
        double section=(c.x-at(0)-at(1))*(c.y-at(2)-at(3));
        if (rho<=0.) return section;
        for(int i=0;i<4;++i) if(c.axial&(1<<i)) {
            const bool x=at(i/2)>side,y=at(2+i%2)>side;
            double radius=rho;
            if (x && y && c.a==0. && c.open && upper && c.r==c.rv) {
                // Senza pendenza le sezioni concentriche si scambiano a r=R-t.
                radius=c.r-inset;
            } else if (x && y && c.r==c.rv) {
                // La calotta esterna ha sezioni circolari a centro mobile.
                const double sign=upper ? 1. : -1., pole=upper ? limit : t;
                const double h=r*(1.-sign*s), m=c.rv-(pole-c.z0)*slope-t/co;
                const double w=std::cos(.5*(kHalfPi-sign*c.a));
                double l=0.,u=1.;
                for(int j=0;j<52;++j) {
                    const double v=.5*(l+u),q=1.-v;
                    if(h*q*q>std::abs(z-pole)*(q*q+2.*w*q*v+v*v)) l=v; else u=v;
                }
                const double q=1.-u;
                radius=((m+sign*h*slope)*q*q+2.*w*q*u*m)/(q*q+2.*w*q*u+u*u);
            } else if (x && y && mitre) {
                // Il quarto di disco è tagliato da entrambe le corde.
                // Il settore oltre la bisettrice scompare per u <= rho/√2.
                const double u=std::min(c.rv-inset,rho);
                if (u>rho*std::sqrt(.5))
                    section-=u*(u-std::sqrt(std::max(0.,rho*rho-u*u)))-rho*rho*(std::asin(u/rho)-kPi/4.);
                continue;
            } else if (x && y) {
                radius=std::max(0.,c.rv-inset);
            } else if (x || y) {
                const double d=std::clamp(c.rv-inset,0.,rho);
                section-=rho*d-.5*(d*std::sqrt(std::max(0.,rho*rho-d*d))+rho*rho*std::asin(d/rho));
                continue;
            }
            section-=(1.-kPi/4.)*radius*radius;
        }
        return section;
    };
    std::vector<double> cuts{t,limit};
    auto split=[&](double z){if(t<z && z<limit) cuts.push_back(z);};
    split(lo);split(hi);if (slope!=0.) split(c.z0+(c.rv-t/co)/slope);
    if (c.open && t<c.r) split(c.h-c.r+c.r*std::sin(c.a+std::acos(1.-t/c.r)));
    for(bool upper:{false,true}) {
        const double center=upper ? c.h-c.r : c.r;
        const double r=upper ? top : bottom, gap=(center-c.z0)*slope+c.r/co-c.rv;
        if(std::abs(gap)<r) for(double sign:{-1.,1.}) split(center+sign*std::sqrt(r*r-gap*gap));
    }
    std::sort(cuts.begin(),cuts.end());
    double volume=0.;
    for(size_t i=1;i<cuts.size();++i) volume+=draftIntegral(cuts[i-1],cuts[i],area);
    if (t>0. && t<c.r && c.rv==c.r) for (bool upper:{false,true}) {
        if (upper && c.open) continue;
        const int mask=upper ? c.topAfter : c.bottomAfter;
        const double center=upper ? c.h-c.r : c.r;
        const double delta=c.rv-(center-c.z0)*slope-c.r/co;
        for(int i=0;i<4;++i)
            if ((c.axial&(1<<i)) && (mask&(1<<(i/2))) && (mask&(1<<(2+i%2))))
                volume+=capFlux(c.r,upper ? c.a : -c.a,delta,t);
    }
    return volume;
}

void checkParallelCaps(const Body &shell,double t,int expected) {
    int count=0;
    for (auto id:shell.faces()) {
        const auto &face=shell.face(id);
        if (face.surface->type()!=SurfaceType::CapOffset) continue;
        ++count;
        const auto &cap=static_cast<const CapOffsetSurface &>(*face.surface);
        const auto &base=*cap.basis();
        FK_CHECK_NEAR(std::abs(cap.offset()),t,linearResolution());
        FK_CHECK(offsetSurface(cap,-cap.offset(),cap.uDomain(),cap.vDomain())==cap.basis());
        if (count==1) {
            // Stesso dominio e rete ma un nodo esterno diverso. La
            // B-spline risultante non conserva la curva di bordo.
            auto knots=base.uKnots();
            knots.front()-=1.;
            std::vector<Vec3> poles;
            std::vector<double> weights;
            for (int i=0;i<3;++i) for (int j=0;j<3;++j) {
                poles.push_back(base.pole(i,j));
                weights.push_back(base.weight(i,j));
            }
            auto other=std::make_shared<BSplineSurface>(2,2,knots,base.vKnots(),3,3,poles,weights);
            FK_CHECK_THROWS(CapOffsetSurface(other,cap.offset()));
        }
        for (auto fin:shell.loopFins(face.loops.front())) checkDraftTangency(shell,fin);
        for (int i=0;i<=12;++i) for (int j=0;j<12;++j) {
            const double u=i/12.,v=j/12.;
            const auto n=base.normal(u,v);
            FK_CHECK_NEAR(distance(cap.point(u,v),base.point(u,v)+cap.offset()*n),0.,linearResolution());
            FK_CHECK_NEAR(distance(cap.normal(u,v),n),0.,linearResolution());
        }
        FK_CHECK_NEAR(distance(cap.point(.5,1.),cap.point(0.,1.)),0.,linearResolution());
    }
    FK_CHECK(count==expected);
}

void checkShellRounds(const Body &shell,const BodyHistory &history,int lenses) {
    int found=0;
    for(auto id:shell.faces()) {
        auto &face=shell.face(id);
        FK_CHECK(!history.origins(EntityKind::Face,id.index).empty());
        auto type=face.surface->type();
        auto fins=shell.loopFins(face.loops.front());
        if(type==SurfaceType::Cone && !face.sense && fins.size()==2) {
            ++found;
            bool seam=false,rail=false;
            for(auto fin:fins) {
                auto other=shell.otherFin(fin);
                auto &adj=shell.face(shell.finFace(other));
                if(adj.surface->type()==SurfaceType::Plane) {
                    checkDraftTangency(shell,fin);
                    rail=true;
                } else {
                    FK_CHECK(adj.surface->type()==SurfaceType::Cylinder);
                    auto &edge=shell.edge(shell.fin(fin).edge);
                    for(int i=1;i<16;++i) for(auto use:{fin,other}) {
                        double u=edge.range.lo+edge.range.length()*i/16.;
                        auto uv=shell.fin(use).pcurve->point(u);
                        auto &s=*shell.face(shell.finFace(use)).surface;
                        FK_CHECK_NEAR(distance(s.point(uv.x(),uv.y()),edge.curve->point(u)),0.,linearResolution());
                    }
                    seam=true;
                }
            }
            FK_CHECK(rail && seam);
        }
        if(type==SurfaceType::Plane) continue;
        for(auto fin:fins) {
            auto &other=shell.face(shell.finFace(shell.otherFin(fin)));
            if(face.sense!=other.sense) continue;
            if(type==SurfaceType::Torus || type==SurfaceType::BSpline ||
               (other.surface->type()==SurfaceType::Plane &&
                shell.edge(shell.fin(fin).edge).curve->type()==CurveType::Line)) checkDraftTangency(shell,fin);
        }
    }
    FK_CHECK(found==lenses);
}
}

FK_TEST(DraftMitreConicalParallelMesh) {
    // sh 2990. Valore di riferimento per sezioni di disco ritagliate
    // dai trasversali, integrato separatamente per esterno e cavità.
    const DraftShellCase c{2990,23.927961755543947,23.269213056191802,22.503903045784682,
        .37519868121016769,2.9754739687778056,-.0036250148345389199,-.11876937503377066,
        .5921700110193342,2,7,5,false,true,2,7};
    const auto src=roundedBlank(c);
    const auto pose=Transform3::rotation({23.295467644929886,41.104682246223092,-42.880687024444342},
        {-.76493091555312276,.95097610680386424,.23560534662101418},.81438355511054383);
    for (auto tr:{Transform3(),pose,Transform3::reflection({1,3,5},{.3,-1,.5})*pose}) {
        const auto b=readBodyBinary(writeBodyBinary(transformBody(src,tr)));
        const auto up=tr.applyToVector(draftZ);
        const auto out=draftFaces(b,draftSideFaces(b,up),tr.applyToPoint({0,0,c.z0}),up,c.a);
        std::vector<FaceId> lid;
        for (auto id:out.faces()) {
            const auto &face=out.face(id);
            if (face.surface->type()==SurfaceType::Plane &&
                dot(face.surface->normal(0,0)*(face.sense?1.:-1.),up)>1.-angularResolution()) lid.push_back(id);
        }
        FK_CHECK(lid.size()==1);
        auto shell=shellBody(out,lid,c.t);
        const double expected=1628.013990688181;
        checkDraftVolume(shell,expected);
        const TessellationOptions options;
        const auto mesh=tessellate(shell,options);
        double volume=0.;
        for (const auto &patch:mesh.faces) {
            const auto &surface=*shell.face(patch.face).surface;
            for (auto tri:patch.triangles) {
                const auto p=patch.points[tri[0]], q=patch.points[tri[1]], r=patch.points[tri[2]];
                volume+=dot(p,cross(q,r))/6.;
                if (surface.type()==SurfaceType::Cone)
                    FK_CHECK(projectPoint(surface,(p+q+r)/3.).distance<=options.deflection);
            }
        }
        FK_CHECK_NEAR(volume,expected,.01*expected);
    }
}

FK_TEST(DraftShellResidualRounds) {
    const DraftShellCase cases[]={
        {87, 35.74799953494221, 21.559480065479875, 25.516688246745616, 2.7587378543335945, 2.7587378543335945, 22.684983452414599, -0.084124983689145172, 1.3531817872077228, 7, 4, 10, 0, 1, 7, 4},
        {89, 27.851914600469172, 38.504573334939778, 26.320439774543047, 1.1594197261612862, 2.4926884468412025, 9.6667255582954841, 0.13962240691329816, 1.1323610496241601, 1, 8, 14, 0, 1, 1, 8},
        {106, 23.651157100684941, 38.401845269836485, 17.800295020919293, 1.7311818588757888, 0.92962075886316597, 0, 0.17936368355514679, 0.59409268018789585, 6, 8, 10, 1, 1, 6, 8},
        {117, 21.355819273740053, 23.330436833202839, 16.331593566108495, 2.4281855880981311, 1.6323569724569098, 0, -0.021431538380200885, 0.3338114217855036, 1, 4, 1, 1, 1, 1, 4},
        {131, 25.324472044594586, 28.20815528742969, 15.18812457844615, 0.97351673946250239, 1.1503774830373004, 0, -0.079458431869546653, 0.4472162892110646, 5, 1, 1, 1, 1, 5, 5},
        {159, 34.280286617577076, 33.620296157896519, 21.253959045745432, 0.74279150292277341, 0.74279150292277341, 0, 0.043647879376676101, 2.374534729355946, 0, 6, 4, 0, 0, 0, 6},
        {176, 25.978397880680859, 32.927023451775312, 17.079625693149865, 1.7507891057990492, 1.7507891057990492, 6.3183105160447131, 0.069404654355136042, 1.3829820170532914, 3, 12, 10, 0, 1, 3, 12},
        {198, 37.516096481122077, 31.121333232149482, 22.298182826023549, 2.4381255035055802, 1.3155176492175089, 1.2724202911410565, 0.052484904642503376, 0.3829705466516316, 9, 2, 8, 1, 1, 9, 2},
        {249, 26.674244641326368, 24.873931417241693, 17.16155803296715, 0.46285614303778855, 1.3585845889756458, 1.0996721575652364, -0.090183250800922599, 1.719646823918447, 1, 10, 3, 1, 0, 13, 15},
        {255, 24.268575613386929, 22.524617118760943, 25.644286805763841, 0.70835282618645579, 1.3077954043401405, 18.602475053285218, 0.046124896283388651, 1.6521408860106022, 1, 4, 4, 1, 0, 1, 6},
        {273, 28.896279456093907, 33.928905525244772, 16.435739316046238, 1.5960588629124688, 2.4252978284144775, 0, 0.021090535764136668, 2.285484414640814, 12, 0, 6, 1, 1, 15, 0},
        {285, 22.239079056307673, 33.030638601630926, 26.053956001996994, 2.5234631246421486, 2.5345284526236354, 0, -0.1218476670461953, 1.9576023671310396, 1, 8, 3, 1, 1, 13, 13},
        {353, 20.620624921284616, 23.217659643851221, 24.689809025265276, 0.63917800211347642, 0.63917800211347642, 1.7895639132121524, 0.19521261042980531, 1.1741945884190501, 1, 6, 4, 0, 1, 1, 6},
        {362, 21.582309124059975, 37.590300370939076, 18.287626511417329, 2.6103337514447049, 1.2574647718342022, 0, -0.075544325986373395, 2.3637531464453785, 2, 5, 12, 1, 1, 2, 5},
        {364, 25.431051370687783, 32.119141966104507, 18.928466455545276, 2.0344291453482586, 2.0344291453482586, 0, 0.19144457646171678, 1.595368941500783, 1, 3, 7, 0, 0, 1, 3},
        {376, 27.075928603298962, 22.80384408775717, 25.865982728078961, 1.800627914001234, 2.5546936979284509, 0, 0.082894989565302044, 0.59225070169195537, 1, 8, 12, 1, 0, 1, 14},
        {422, 22.762434156611562, 31.206822134554386, 19.288929902482778, 0.90714010982774207, 0.90714010982774207, 21.811584602778815, 0.1281955904178583, 1.0284711388871075, 2, 8, 1, 0, 1, 2, 8},
        {444, 28.865351481363177, 20.723858922719955, 27.462371400557458, 0.66021820495370775, 0.66021820495370775, 0, -0.051910601012007521, 1.9630214043427261, 10, 0, 8, 0, 1, 10, 0},
        {453, 32.210380653850734, 33.769053271971643, 14.992296801414341, 2.0086789700668306, 2.0086789700668306, 0, 0.046319979054702455, 0.46230251709930598, 4, 10, 6, 0, 1, 4, 10},
        {456, 28.792096278630197, 37.660196316428483, 24.618968857452273, 2.7807745552388949, 2.9089543587528168, 0, 0.072196403884106572, 2.3717728129588069, 2, 2, 10, 0, 1, 2, 2},
        {464, 33.153156721964478, 35.621837144717574, 15.947639918886125, 2.8858349986374376, 2.8858349986374376, 0, 0.082833279763349019, 1.770176707254723, 2, 3, 11, 0, 1, 2, 3},
        {493, 21.038728803396225, 35.985483676195145, 19.015335089527071, 1.0141040274873376, 2.4530137487920003, 0, -0.10421763153397473, 0.89257107917219414, 2, 1, 9, 1, 1, 10, 5},
        {1043, 37.248379564844072, 27.020433791913092, 27.955600893124938, 2.0659532658755779, 2.0659532658755779, 0, -0.147045599593355, 0.96169694704003628, 4, 10, 8, 0, 1, 4, 10},
        {501, 35.471951183862984, 29.082986456342041, 14.78738818038255, 2.1481420111376792, 2.1481420111376792, 0, 0.030267983078861083, 1.9205608899705113, 0, 6, 4, 0, 0, 0, 6},
        {517, 28.470128285698593, 22.904137554578483, 18.584948942996562, 1.1434776298468934, 1.1434776298468934, 0, 0.036634525143019736, 0.74363993708975618, 12, 2, 12, 0, 1, 12, 2},
        {520, 34.977448708377779, 37.549616945907474, 24.186759701464325, 1.6806094170548023, 1.7260583677561956, 0, -0.03233229933588741, 1.5468343355692924, 8, 11, 8, 1, 1, 10, 11},
        {550, 26.095301927998662, 34.37994753010571, 14.423444965388626, 0.58263875751290473, 0.58263875751290473, 0, 0.042920089709442166, 1.3100399714428932, 3, 3, 2, 0, 0, 3, 3},
        {560, 38.703467748127878, 33.592332215048373, 15.99560538912192, 1.7316623883554714, 2.0016995112178848, 0, -0.1335372368965258, 2.1262208480387925, 4, 4, 8, 1, 1, 4, 4},
        {585, 25.087272925302386, 26.256818203255534, 18.031597509980202, 1.4808626278303565, 2.0702748760348189, 17.075631873904243, 0.079804682253153847, 0.32911240626126526, 6, 12, 12, 1, 1, 14, 14},
        {587, 35.685746134258807, 37.16488937381655, 17.232582258991897, 2.4773463384713978, 2.4773463384713978, 0, 0.065427420017393378, 1.8982061924412847, 4, 1, 9, 0, 1, 4, 1},
    };
    for(const auto &c:cases) {
        const auto src=roundedBlank(c);
        const double volume=draftShellSections(c,0.);
        std::vector<double> thickness{c.t};
        const double touch=(c.rv-c.r*std::tan(c.a)*(1.+std::sin(c.a)))/std::cos(c.a);
        const double vanish=c.rv-c.r*std::tan(c.a)-c.r/std::cos(c.a)+c.r;
        if(c.seed==364) for(double q:{touch,vanish}) for(double d:{-.001,.001}) thickness.push_back(q+d);
        if(c.seed==249) for(double d:{-.001,.001}) thickness.push_back(c.r+d);
        // Limiti del certificato di curvatura calcolati sulle due basi.
        const double previous=c.seed==501 ? 1.9890885414801576 : c.seed==1043 ? 1.4388580746567512 : 0.;
        // Valori di curvatura al bordo (501) e al polo (1043).
        const double bound=c.seed==501 ? 2.04582455 : c.seed==1043 ? 1.80274862 : 0.;
        if(bound>0.) for (double t:{previous-.001,previous+.001,bound-.001}) thickness.push_back(t);
        for(auto pose:{Transform3(),draftPose}) {
            const auto body=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
            const auto up=pose.applyToVector(draftZ);
            const auto solid=draftFaces(body,draftSideFaces(body,up),pose.applyToPoint(c.z0*draftZ),up,c.a);
            checkDraftVolume(solid,volume);
            std::vector<FaceId> removed;
            if(c.open) for(auto id:solid.faces()) {
                const auto &f=solid.face(id);
                if(f.surface->type()==SurfaceType::Plane && dot(up,f.surface->normal(0,0))*(f.sense?1.:-1.)>.999)
                    removed.push_back(id);
            }
            FK_CHECK(removed.size()==(c.open?1u:0u));
            if(bound>0.) {
                bool rejected=false;
                try { (void)shellBody(solid,removed,bound+.001); }
                catch (const std::domain_error &error) {
                    rejected=std::string(error.what()).find("calotta")!=std::string::npos;
                }
                FK_CHECK(rejected);
            }
            for(double t:thickness) {
                BodyHistory history;
                const auto shell=shellBody(solid,removed,t,&history);
                const double expected=volume-draftShellSections(c,t);
                checkDraftVolume(shell,expected);
                if(c.seed==501 || c.seed==1043) {
                    checkParallelCaps(shell,t,1);
                    const auto moved=readBodyBinary(writeBodyBinary(transformBody(shell,draftPose)));
                    checkDraftVolume(moved,expected);
                    checkParallelCaps(moved,t,1);
                    ExchangeBody item;
                    item.name="Calotta";
                    item.body=shell;
                    const auto step=readStep(writeStep({item}));
                    FK_CHECK(step.bodies.size()==1);
                    if (step.bodies.size()==1) {
                        checkDraftVolume(step.bodies.front().body,expected);
                        checkParallelCaps(step.bodies.front().body,t,1);
                    }
                }
                checkShellRounds(shell,history,c.seed==364 && t>touch && t<vanish ? 3 : 0);
            }
        }
    }
}

FK_TEST(DraftShellBevelledPolygon) {
    // Due smussi sul lato opposto. Il poligono di supporto ha sei lati.
    DraftShellCase c{0,30,25,20,2.,2.,0.,.19,1.575,1,1,3,false,false,1,1};
    const auto prism=makePrism(Frame3(),{{0,0},{25,0},{30,5},{30,20},{25,25},{0,25}},{},20.);
    const auto src=roundAt(prism,{{0,12,0},{0,12,20},{0,0,10},{0,25,10}},2.);
    auto volume=[&](double t) {
        const double cut=draftIntegral(t,c.h-t,[&](double z) {
            const double d=z*std::tan(c.a)+t/std::cos(c.a);
            const double leg=5.+(std::sqrt(2.)-2.)*d;
            return leg*leg;
        });
        return draftShellSections(c,t)-cut;
    };
    for(auto pose:{Transform3(),draftPose}) {
        const auto blank=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
        const auto up=pose.applyToVector(draftZ);
        auto solid=draftFaces(blank,draftSideFaces(blank,up),pose.applyToPoint({}),up,c.a);
        checkDraftVolume(solid,volume(0.));
        for(double t:{1.575,2.2}) {
            BodyHistory history;
            auto shell=shellBody(solid,{},t,&history);
            checkDraftVolume(shell,volume(0.)-volume(t));
            checkShellRounds(shell,history,t<2. ? 2 : 0);
        }
    }
}

FK_TEST(DraftShellMitreWithoutCone) {
    // sh 746. L'asse viene dalla base aperta. Al collasso del
    // cilindro inferiore può restare un taglio sul raccordo superiore.
    const DraftShellCase c{746,22.673293021507561,32.879059477709234,21.624986757989973,
        .8495352711528541,.8495352711528541,0.,-.16747596141034293,.9893031388521194,9,8,0,false,true,9,8};
    const auto src=roundedBlank(c);
    const double contact=c.r*(1.-std::sin(c.a)),volume=draftShellSections(c,0.);
    for(auto pose:{Transform3(),draftPose}) {
        const auto blank=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
        const auto up=pose.applyToVector(draftZ);
        auto solid=draftFaces(blank,draftSideFaces(blank,up),pose.applyToPoint({}),up,c.a);
        checkDraftVolume(solid,volume);
        FaceId opening;
        for(auto id:solid.faces()) {
            const auto &face=solid.face(id);
            if(face.surface->type()==SurfaceType::Plane && dot(up,face.surface->normal(0,0))*(face.sense?1.:-1.)>.999)
                opening=id;
        }
        FK_CHECK(opening.valid());
        for(double t:{c.t,c.r-.001,c.r+.001,contact-.001,contact+.001}) {
            BodyHistory history;
            auto shell=shellBody(solid,{opening},t,&history);
            checkDraftVolume(shell,volume-draftShellSections(c,t));
            checkShellRounds(shell,history,0);
        }
    }
}

FK_TEST(DraftShellParallelCaps) {
    // Otto calotte sui due lati di un piano neutro interno.
    const DraftShellCase c{0,30,25,20,2.,2.,10.,.02,.5,15,15,15,false,false,15,15};
    const auto src=roundedBlank(c);
    const double volume=draftShellSections(c,0.);
    for(auto pose:{Transform3(),draftPose}) {
        const auto blank=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
        const auto up=pose.applyToVector(draftZ);
        auto solid=draftFaces(blank,draftSideFaces(blank,up),pose.applyToPoint(c.z0*draftZ),up,c.a);
        checkDraftVolume(solid,volume);
        BodyHistory history;
        const auto shell=shellBody(solid,{},c.t,&history);
        const double expected=volume-draftShellSections(c,c.t);
        checkDraftVolume(shell,expected);
        checkParallelCaps(shell,c.t,8);
        checkShellRounds(shell,history,0);
        const auto mirror=Transform3::reflection({1.,3.,5.},{.3,-1.,.5});
        const auto copy=readBodyBinary(writeBodyBinary(transformBody(shell,mirror)));
        checkDraftVolume(copy,expected);
        checkParallelCaps(copy,c.t,8);
    }
}

namespace {
const auto capMirror = Transform3::reflection({1.,3.,5.},{.3,-1.,.5});

Body draftTray(double a, bool open) {
    const DraftShellCase c{0,30,25,20,2.,2.,0.,a,1.,0,15,15,false,open,0,15};
    auto blank=roundedBlank(c);
    if (a!=0.) blank=draftFaces(blank,draftSideFaces(blank,draftZ),{},draftZ,a);
    std::vector<FaceId> removed;
    if (open) for (auto f:blank.faces()) {
        const auto &face=blank.face(f);
        if (face.surface->type()==SurfaceType::Plane &&
            dot(face.surface->normal(0,0),draftZ)*(face.sense?1.:-1.)>.99) removed.push_back(f);
    }
    FK_CHECK(removed.size()==(open?1u:0u));
    const auto shell=shellBody(blank,removed,c.t);
    checkDraftVolume(shell,draftShellSections(c,0.)-draftShellSections(c,c.t));
    if (a!=0.) checkParallelCaps(shell,c.t,4);
    return shell;
}

// Parametri fisici della calotta di fondo. Calcola il bersaglio prima
// della posa, senza interrogare la superficie o proiettare il raggio.
Vec3 innerCorner(double a, double q, double phi) {
    const double delta=2.-2.*std::tan(a)-2./std::cos(a), drift=delta/(1.+std::sin(a));
    const double c=drift*(1.-std::cos(q+a)), co=std::cos(phi), si=std::sin(phi);
    const double x=2.*std::cos(q), z=2.*std::sin(q), r=x+delta-c;
    const Vec3 normal=normalized(Vec3(x*co,x*si,z-drift*std::sin(q+a)*(co+si-1.)));
    return Vec3(2.-c-r*co,2.-c-r*si,2.-z)+normal;
}
}

FK_TEST(DraftTrayRayAndClassifier) {
    for (double a : {0.,2.*kPi/180.}) for (bool open : {false,true}) {
        const auto tray=draftTray(a,open);
        for (auto pose : {Transform3(),draftPose,capMirror}) {
            const auto body=readBodyBinary(writeBodyBinary(transformBody(tray,pose)));
            const auto center=pose.applyToPoint({15.,12.5,10.});
            const SolidClassifier classifier(body,linearResolution(),true);
            FaceId corner;
            for (auto f:body.faces()) {
                const auto &s=*body.face(f).surface;
                if (a==0.) {
                    if (s.type()!=SurfaceType::Sphere) continue;
                    const auto &sphere=static_cast<const SphericalSurface &>(s);
                    if (std::abs(sphere.radius()-1.)>linearResolution()) continue;
                } else if (s.type()!=SurfaceType::CapOffset) continue;
                const auto p=s.point(.5,.5)-center;
                if (dot(p,pose.applyToVector({1,0,0}))<0. && dot(p,pose.applyToVector({0,1,0}))<0.) {
                    FK_CHECK(!corner.valid());
                    corner=f;
                }
            }
            FK_CHECK(corner.valid());
            for (double q : {.1,.55,1.3}) for (double phi : {.2,.85,1.3}) {
                const Vec3 point=pose.applyToPoint(innerCorner(a,q,phi)), unit=normalized(point-center);
                FaceId face;
                double t=0.;
                FK_CHECK(firstRayHit(body,center,unit,linearResolution(),t,&face));
                FK_CHECK(face==corner);
                FK_CHECK_NEAR(t,distance(point,center),linearResolution());
                FK_CHECK(classifier.classify(point-.05*unit)==PointLocation::Outside);
                FK_CHECK(classifier.classify(point+.05*unit)==PointLocation::Inside);
            }
        }
    }
}

FK_TEST(DraftTrayCutsAndSections) {
    for (double a : {0.,2.*kPi/180.}) {
        const Body tray=draftTray(a,true);
        const double volume=massProperties(tray,1e-10).volume;
        for (auto pose : {Transform3(),draftPose,capMirror}) {
            const Body body=readBodyBinary(writeBodyBinary(transformBody(tray,pose)));
            for (const Vec3 n : {Vec3(1,0,0),draftZ,normalized(Vec3(1,-1,0))}) {
                const auto x=n.z()==1. ? Vec3(1,0,0) : draftZ, y=cross(n,x);
                const auto o=(n.z()==1. ? 1.4 : n.x()==1. ? 1.6 : 0.)*n;
                const auto cutter=transformBody(makeBox(Frame3(o-60.*(x+y),n,x),120,120,50),pose);
                const auto sections=bodySectionCurvesWithOrigins(cutter,body);
                int seen=0;
                for (const auto &cut:sections) {
                    const auto &s=*body.face(cut.secondFace).surface;
                    if (s.type()==(a==0. ? SurfaceType::Sphere : SurfaceType::CapOffset)) ++seen;
                    for (int i=1;i<8;++i) {
                        const Vec3 p=cut.curve->point(cut.range.lo+cut.range.length()*i/8.);
                        FK_CHECK_NEAR(dot(p-pose.applyToPoint(o),pose.applyToVector(n)),0.,booleanConnectionTolerance());
                        FK_CHECK_NEAR(projectPoint(s,p).distance,0.,booleanConnectionTolerance());
                    }
                }
                FK_CHECK(seen>0);
                if (n.z()==1.) {
                    const auto left=booleanOperation(body,cutter,BooleanOperation::Subtract);
                    const auto right=booleanOperation(body,cutter,BooleanOperation::Intersect);
                    FK_CHECK(checkBody(left,{true,true,true}).empty() && checkBody(right,{true,true,true}).empty());
                    FK_CHECK_NEAR(massProperties(left,1e-10).volume+massProperties(right,1e-10).volume,volume,volume*1.e-7);
                }
            }
            const auto hole=transformBody(makeCylinder(Frame3({1.6,1.6,-5},draftZ,{1,0,0}),.6,8),pose);
            const auto cut=booleanOperation(body,hole,BooleanOperation::Subtract);
            FK_CHECK(checkBody(cut,{true,true,true}).empty());
            const auto axis=pose.applyToVector(draftZ), origin=pose.applyToPoint({1.6,1.6,0});
            int shared=0;
            for (auto f:cut.faces()) {
                const auto &surface=*cut.face(f).surface;
                if (surface.type()!=(a==0. ? SurfaceType::Sphere : SurfaceType::CapOffset)) continue;
                for (auto loop:cut.face(f).loops) for (auto fin:cut.loopFins(loop)) {
                    const auto &other=*cut.face(cut.loop(cut.fin(cut.otherFin(fin)).loop).face).surface;
                    if (other.type()!=SurfaceType::Cylinder ||
                        std::abs(static_cast<const CylindricalSurface &>(other).radius()-.6)>linearResolution()) continue;
                    ++shared;
                    const auto &e=cut.edge(cut.fin(fin).edge);
                    for (int j=1;j<12;++j) {
                        const auto p=e.curve->point(e.range.lo+e.range.length()*j/12.);
                        FK_CHECK_NEAR(norm(cross(p-origin,axis)),.6,booleanConnectionTolerance());
                        FK_CHECK_NEAR(projectPoint(surface,p).distance,0.,booleanConnectionTolerance());
                    }
                }
            }
            FK_CHECK(shared>0);
        }
    }
}

FK_TEST(DraftTrayIgesAndContours) {
    for (double a : {0.,2.*kPi/180.}) {
        const auto blank=draftTray(a,true);
        const auto expected=massProperties(blank,1e-10).volume;
        for (auto pose : {Transform3(),draftPose,capMirror}) {
            const Body tray=readBodyBinary(writeBodyBinary(transformBody(blank,pose)));
            const auto view=pose.applyToVector({1,0,0});
            int count=0;
            for (auto f:tray.faces()) {
                const auto &s=*tray.face(f).surface;
                if (s.type()!=SurfaceType::BSpline && s.type()!=SurfaceType::CapOffset && s.type()!=SurfaceType::Sphere) continue;
                const auto contours=faceApparentContours(tray,f,view);
                FK_CHECK(contours.size()==1);
                for (const auto &line:contours) {
                    ++count;
                    for (int j=1;j<8;++j) {
                        auto p=line.curve->point(line.range.lo+line.range.length()*j/8.);
                        auto q=projectPoint(s,p);
                        FK_CHECK_NEAR(q.distance,0.,linearResolution());
                        FK_CHECK_NEAR(dot(s.normal(q.u,q.v),view),0.,linearResolution());
                    }
                }
            }
            FK_CHECK(count==8);
            for (const auto mode:{IgesMode::Solids,IgesMode::Surfaces}) {
                ExchangeBody item;
                item.body=tray;
                item.name="Guscio";
                IgesWriteOptions options;
                options.mode=mode;
                const auto output=readIges(writeIges({item},options));
                FK_CHECK(output.bodies.size()==1);
                if (output.bodies.size()!=1) continue;
                const auto &copy=output.bodies.front().body;
                checkDraftVolume(copy,expected);
                if (a!=0.) checkParallelCaps(copy,1.,4);
            }
        }
    }
}

FK_TEST(DraftTopCapCurvature) {
    const DraftShellCase c{0,30,25,20,2.,2.,0.,kPi/90.,1.,15,0,15,false,false,15,0};
    const auto src=roundedBlank(c);
    // Sul bordo g=0, al limite per q che tende al polo, L=R.
    const double d=(c.r-(c.h-c.r)*std::tan(c.a)-c.r/std::cos(c.a))/(1.-std::sin(c.a));
    const double A=1./(c.r+d*std::cos(c.a)), h=d*std::cos(c.a)/c.r, C=1./c.r;
    const double limit=2./(A*(1.+h*h)+C+std::hypot(A*(1.-h*h)-C,2.*A*h));
    for (auto pose:{Transform3(),draftPose,capMirror}) {
        const auto blank=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
        const auto z=pose.applyToVector(draftZ);
        const auto solid=draftFaces(blank,draftSideFaces(blank,z),pose.applyToPoint({}),z,c.a);
        FK_CHECK_THROWS(shellBody(solid,{},limit+.001));
        for (double t:{.8,1.,limit-.001}) {
            const auto body=readBodyBinary(writeBodyBinary(shellBody(solid,{},t)));
            checkParallelCaps(body,t,4);
            checkDraftVolume(body,draftShellSections(c,0.)-draftShellSections(c,t));
        }
    }
}

FK_TEST(DraftTrayStraightOpenRounds) {
    for (int kind=0;kind<4;++kind) {
        const int upper=kind==0 ? 1 : kind==1 ? 5 : 15;
        const int lower=kind==3 ? 15 : 0;
        const DraftShellCase c{0,30,25,20,2.,2.,0.,0.,1.,upper,lower,kind<2?1:15,false,true,upper,lower};
        const auto src=roundedBlank(c);
        const auto volume=draftShellSections(c,0.);
        for (auto pose:{Transform3(),draftPose,capMirror}) {
            const auto body=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
            std::vector<FaceId> removed;
            for (auto f:body.faces()) {
                const auto &face=body.face(f);
                if (face.surface->type()==SurfaceType::Plane &&
                    dot(face.surface->normal(0,0),pose.applyToVector(draftZ))*(face.sense?1.:-1.)>.99) removed.push_back(f);
            }
            FK_CHECK(removed.size()==1);
            for (double t:{.5,1.,1.5,1.999,2.001,2.5}) {
                BodyHistory history;
                const auto shell=shellBody(body,removed,t,&history);
                checkDraftVolume(shell,volume-draftShellSections(c,t));
                checkShellRounds(shell,history,0);
            }
        }
    }
}

FK_TEST(DraftMitreWithSplineGuideKeepsCommonTrims) {
    // Rettangolo con un lato cubico a velocità variabile. Le quattro
    // guide devono conservare una parametrizzazione coerente ai giunti.
    ProfileLoop loop{{draftSpline({{0,0},{3,0},{7,0},{10,0}},false),
                      draftLine({10,0},{10,8}),draftLine({10,8},{0,8}),draftLine({0,8},{0,0})}};
    const auto src=makeExtrusion(Frame3(),ProfileRegion{loop,{}},10.);
    // R1 nella fascia superiore. A quota 9+t i lati sono
    // 8+2 sqrt(1-t²) e 6+2 sqrt(1-t²).
    const double volume=9.*80.+48.+7.*kPi+8./3.;
    for (auto pose:{Transform3(),draftPose,capMirror}) {
        const auto blank=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
        std::vector<Vec3> points;
        for (auto p:{Vec3(5,0,10),Vec3(10,4,10),Vec3(5,8,10),Vec3(0,4,10)})
            points.push_back(pose.applyToPoint(p));
        const auto solid=readBodyBinary(writeBodyBinary(roundAt(blank,points,1.)));
        checkDraftVolume(solid,volume);
        int contacts=0;
        for (auto id:solid.faces()) {
            const auto &face=solid.face(id);
            if (face.surface->type()!=SurfaceType::BSpline) continue;
            for (auto f:solid.loopFins(face.loops.front())) {
                const auto adj=solid.face(solid.finFace(solid.otherFin(f))).surface->type();
                if (adj!=SurfaceType::Plane && adj!=SurfaceType::Extrusion) continue;
                checkDraftTangency(solid,f);
                ++contacts;
            }
        }
        FK_CHECK(contacts==8);
    }
}

FK_TEST(DraftRollingMitres) {
    // Uno o due vertici raccordati nella stessa rete di tagli a mitra.
    for (double rv:{2.,4.}) for (int axial:{1,9}) {
        DraftShellCase c{0,30,25,20,2.,rv,0.,0.,1.,15,0,axial,true,false,15,0};
        const auto src=roundedBlank(c);
        for (auto f:src.faces()) FK_CHECK(src.face(f).surface->type()!=SurfaceType::BSpline);
        for (auto pose:{Transform3(),draftPose,capMirror}) {
            const auto body=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
            const auto z=pose.applyToVector(draftZ);
            auto check=[&](const Body &solid,double angle) {
                c.a=angle;
                checkDraftVolume(solid,draftShellSections(c,0.));
                int corners=0;
                for (auto f:solid.faces()) {
                    auto kind=solid.face(f).surface->type();
                    if (kind!=SurfaceType::BSpline && kind!=SurfaceType::Sphere && kind!=SurfaceType::Torus) continue;
                    FK_CHECK(kind==(rv>c.r ? SurfaceType::Torus : angle!=0. ? SurfaceType::BSpline : SurfaceType::Sphere));
                    ++corners;
                    for (auto fin:solid.loopFins(solid.face(f).loops.front())) checkDraftTangency(solid,fin);
                }
                FK_CHECK(corners==(axial==1 ? 1 : 2));
            };
            check(body,0.);
            for (double a:{-kPi/90.,kPi/90.}) {
                const auto solid=draftFaces(body,draftSideFaces(body,z),pose.applyToPoint({}),z,a);
                const auto again=readBodyBinary(writeBodyBinary(solid));
                check(again,a);
                const auto other=draftFaces(again,draftSideFaces(again,z),pose.applyToPoint({}),z,-a);
                check(readBodyBinary(writeBodyBinary(other)),-a);
            }
        }
    }
}

FK_TEST(DraftTorusMajorLimit) {
    DraftShellCase c{0,30,25,20,2.,3.,0.,0.,1.,15,0,1,true,false,15,0};
    const auto src=roundedBlank(c);
    // M cos(a) = Rv cos(a) - (H-R) sin(a) - R.
    const double limit=std::acos(c.r/std::hypot(c.rv,c.h-c.r))-std::atan2(c.h-c.r,c.rv);
    for (auto pose:{Transform3(),draftPose,capMirror}) {
        const auto blank=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
        const auto z=pose.applyToVector(draftZ);
        auto at=[&](double angle) {
            return draftFaces(blank,draftSideFaces(blank,z),pose.applyToPoint({}),z,angle);
        };
        c.a=limit-1e-4;
        const auto result=at(c.a);
        checkDraftVolume(result,draftShellSections(c,0.));
        for (auto id:result.faces()) if (result.face(id).surface->type()==SurfaceType::Torus)
            for (auto fin:result.loopFins(result.face(id).loops.front())) checkDraftTangency(result,fin);
        bool refused=false;
        try { (void)at(limit+1e-4); }
        catch (const std::domain_error &e) {
            refused=std::string(e.what()).find("raggio maggiore")!=std::string::npos;
        }
        FK_CHECK(refused);
    }
}

FK_TEST(DraftShellSmallConeSection) {
    const DraftShellCase c{2983,38.556390856392682,23.198629026301205,19.612206934485584,
        1.6507051831344144,.440974608133547,0.,-.17369343230508902,.52311772308312354,
        8,0,14,true,true,8,0};
    const auto src=roundedBlank(c);
    const double limit=c.rv*std::cos(c.a)/(1.+std::sin(c.a));
    for (auto pose:{Transform3(),draftPose,capMirror}) {
        const auto blank=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
        const auto z=pose.applyToVector(draftZ);
        const auto solid=draftFaces(blank,draftSideFaces(blank,z),pose.applyToPoint({}),z,c.a);
        std::vector<FaceId> removed;
        for (auto f:solid.faces()) {
            const auto &face=solid.face(f);
            if (face.surface->type()==SurfaceType::Plane &&
                dot(face.surface->normal(0,0),z)*(face.sense?1.:-1.)>.99) removed.push_back(f);
        }
        FK_CHECK(removed.size()==1);
        for (double t:{c.t,limit-.001,limit+.001}) {
            BodyHistory history;
            auto shell=readBodyBinary(writeBodyBinary(shellBody(solid,removed,t,&history)));
            checkDraftVolume(shell,draftShellSections(c,0.)-draftShellSections(c,t));
            checkShellRounds(shell,history,0);
        }
    }
}

FK_TEST(DraftMitreApexAndCavity) {
    for (double rv : {1.,4.}) {
        DraftShellCase c{0,30,25,20,1.5,rv,0.,0.,.3,5,0,1,rv<1.5,false,5,0};
        const auto src=roundedBlank(c);
        // Il residuo al contatto con la coppia di cilindri è
        // rv - t/cos(a) - (H-R+(R-t)sin(a))tan(a).
        auto threshold=[&](double t) {
            double lo=0.,hi=.3;
            for (int i=0;i<50;++i) {
                const double a=.5*(lo+hi);
                (rv-t/std::cos(a)>(c.h-c.r+(c.r-t)*std::sin(a))*std::tan(a) ? lo : hi)=a;
            }
            return lo;
        };
        for (auto pose:{Transform3(),draftPose,capMirror}) {
            const auto part=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
            const auto up=pose.applyToVector(draftZ);
            auto check=[&](const Body &b, double volume) {
                checkDraftVolume(b,volume);
                int rails=0;
                for (auto id:b.faces()) {
                    auto &face=b.face(id);
                    if (face.surface->type()!=SurfaceType::Cone) continue;
                    for (auto f:b.loopFins(face.loops.front())) {
                        auto &s=*b.face(b.finFace(b.otherFin(f))).surface;
                        if (s.type()==SurfaceType::Plane && std::abs(dot(up,s.normal(0,0)))<.5) {
                            checkDraftTangency(b,f);
                            ++rails;
                        }
                    }
                }
                FK_CHECK(rails>=2);
            };
            for (double t : {0.,c.t}) for (double d : {-.001,.001}) {
                c.a=threshold(t)+d;
                const auto solid=readBodyBinary(writeBodyBinary(
                    draftFaces(part,draftSideFaces(part,up),pose.applyToPoint({}),up,c.a)));
                const double outer=draftShellSections(c,0.,true);
                check(solid,outer);
                if (t>0.) {
                    auto shell=readBodyBinary(writeBodyBinary(shellBody(solid,{},t)));
                    FK_CHECK(shell.shells().size()==2);
                    check(shell,outer-draftShellSections(c,t,true));
                }
            }
        }
    }
}

FK_TEST(DraftShellCircularChannel) {
    // Volumi da sezioni rettangolari con segmenti circolari e flusso
    // sul cerchio di contatto, calcolati senza interrogare la B-rep.
    struct Example { DraftShellCase c; double expected; };
    const Example examples[]={
        {{90,27.804522044025362,35.788458050228655,16.497796113602817,2.0490876701194796,
          1.8649359180126341,0,0.096671265280323507,1.6370549900457265,
          6,0,8,false,false,0,0},5365.9648455875},
        {{562,22.830234244465828,25.042697163298726,15.148045105859637,2.8534174761967734,
          0.94390507335774609,16.435458776135675,-0.035996342450942659,0.75822045668028304,
          8,3,8,false,true,0,0},1295.695369336},
        {{995,28.468075296841562,29.934368818067014,25.642422640230507,2.8065407169051468,
          1.4202406610827893,0,0.15949741104299656,1.0274229259230196,
          4,5,10,false,true,0,0},3187.4043331901},
        {{1253,33.617173237726092,39.705580696463585,27.848368639592081,2.624233649019152,
          0.35771491338964551,20.128461397462665,0.065770547505713095,0.94413410983979706,
          0,1,6,false,true,0,0},5104.5339832569},
        {{1497,39.232905893586576,31.364998980425298,24.978575377259403,2.4686191308544947,
          0.83739475349430004,0,-0.057413488265159213,1.8862214201129974,
          6,2,8,false,false,0,0},10457.446491144},
        {{2336,24.472116022370756,28.806226621381938,19.258273019921035,2.7964462584815921,
          2.6743804733036085,6.2131881395542887,-0.088414101587740809,2.4566745809279382,
          0,1,6,false,false,0,0},7004.2635145646},
        {{2483,26.847346290014684,27.781367665156722,25.269577127415687,1.3766523162368687,
          0.68055819722358146,-0.83063164114266952,-0.022123452054008071,0.71379997632466252,
          1,0,7,false,false,0,0},2934.2928503954},
        {{888,30,25,20,3,
          1,0,.035,.999,
          4,0,1,false,false,0,0},3244.2299370003},
        {{0,30,25,20,3.,1.,0.,.035,.2,4,0,1,false,false,0,0},692.5239544991},
        {{0,30,25,20,3.,1.,0.,.035,1.001,4,0,1,false,false,0,0},3250.1942485988},
        {{578,20.929077197797596,38.660100810229778,25.991280337795615,2.8849368605297059,
          1.1758981194812805,9.9611487429932879,.045066132104404466,1.1455071997828783,
          8,2,5,false,true,0,0},4115.3934743658},
        {{98,26.312483246438205,27.782937432639301,17.040742168668658,2.500479013239965,
          2.000490080541931,13.048297869810678,-.017779808894502171,2.242311548162252,
          3,5,10,false,true,0,0},4653.787645481}};
    for (const auto &[c,expected]:examples) {
        const auto src=roundedBlank(c);
        for (auto pose:{Transform3(),draftPose,capMirror}) {
            const auto part=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
            const auto up=pose.applyToVector(draftZ);
            const auto solid=readBodyBinary(writeBodyBinary(
                draftFaces(part,draftSideFaces(part,up),pose.applyToPoint(draftZ*c.z0),up,c.a)));
            std::vector<FaceId> removed;
            if (c.open) for (auto id:solid.faces()) {
                const auto &face=solid.face(id);
                if (face.surface->type()==SurfaceType::Plane &&
                    dot(face.surface->normal(0,0),up)*(face.sense?1.:-1.)>.99) removed.push_back(id);
            }
            FK_CHECK(removed.size()==(c.open?1u:0u));
            BodyHistory history;
            auto shell=readBodyBinary(writeBodyBinary(shellBody(solid,removed,c.t,&history)));
            checkDraftVolume(shell,expected);
            int contacts=0;
            for (auto id:shell.faces()) {
                FK_CHECK(!history.origins(EntityKind::Face,id.index).empty());
                const auto &face=shell.face(id);
                if (face.surface->type()!=SurfaceType::BSpline) continue;
                for (auto f:shell.loopFins(face.loops.front())) {
                    if (c.open && shell.face(shell.finFace(shell.otherFin(f))).sense!=face.sense) continue;
                    checkDraftTangency(shell,f);
                    ++contacts;
                }
            }
            FK_CHECK(contacts>0);

        }
    }
}

FK_TEST(DraftShellChannelOnPentagonalPrism) {
    ProfileLoop polygon;
    const Vec2 p[]={{0,0},{30,0},{30,18},{23,25},{0,25},{0,0}};
    for (int i=0;i<5;++i) {
        const auto d=p[i+1]-p[i];
        polygon.segments.push_back({std::make_shared<Line<2>>(p[i],d),{0.,norm(d)},i+1});
    }
    const auto prism=makeExtrusion(Frame3(),{polygon,{}},20.);
    const auto src=roundAt(roundAt(prism,{{15,0,20}},3.),{{0,0,10}},1.);
    const double a=.035;
    // Alla sezione di quota z, il quinto fianco sottrae un triangolo
    // di cateto 7 - (2-√2) d alla scatola di riferimento.
    auto wedge=[&](double t) {
        const double slope=(2.-std::sqrt(2.))*std::tan(a);
        const double leg=7.-(2.-std::sqrt(2.))*t/std::cos(a);
        const double x=leg-slope*t,y=leg-slope*(20.-t);
        return (20.-2.*t)*(x*x+x*y+y*y)/6.;
    };
    for (auto pose:{Transform3(),draftPose,capMirror}) {
        const auto part=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
        const auto up=pose.applyToVector(draftZ);
        auto solid=draftFaces(part,draftSideFaces(part,up),pose.applyToPoint({}),up,a);
        for (auto [t,v]:{std::pair{.2,692.5239544991},std::pair{.999,3244.2299370003},std::pair{1.001,3250.1942485988}}) {
            const auto body=readBodyBinary(writeBodyBinary(shellBody(solid,{},t)));
            checkDraftVolume(body,v-wedge(0.)+wedge(t));
            for (auto id:body.faces()) {
                const auto &face=body.face(id);
                if (face.surface->type()==SurfaceType::BSpline)
                    for (auto fin:body.loopFins(face.loops.front())) checkDraftTangency(body,fin);
            }
        }
    }
}


FK_TEST(DraftConstantRoundTrip) {
    // L'area tagliata dal raccordo nel piano normale alla guida è
    // R²(tan(beta/2)-beta/2). Proiezione obliqua sul piano di quota.
    for (double angle : {-.04, .04})
        for (int count : {1, 2, 4, 8, 12})
            for (int pose = 0; pose < 2; ++pose) {
                auto body = makeBox(Frame3(), 60, 40, 25);
                std::vector<EdgeId> selected;
                for (auto e : body.edges()) {
                    const auto &edge = body.edge(e);
                    auto m = edge.curve->point((edge.range.hi + edge.range.lo) / 2);
                    if (count == 12 || (count == 8 && m.z() > 0) ||
                        (m.z() == 12.5 && (count == 4 || (m.x() == 0 && m.y() == 0))))
                        selected.push_back(e);
                }
                body = blendEdges(body, selected, 4, false);
                if (count == 2)
                    body = blendEdges(body, {nearestEdge(body, {60, 40, 12.5}, linearResolution())}, 2, false);
                const auto T = Transform3::rotation({310, -270, 95}, {1, 2, .3}, pose ? .42 : 0.);
                body = readBodyBinary(writeBodyBinary(transformBody(body, T)));
                auto z = T.applyToVector({0, 0, 1});
                BodyHistory h;
                const auto out = draftConstantRadius(body, draftSideFaces(body, z), T.applyToPoint({}), z, angle, &h);
                FK_CHECK(checkBody(out, {true, true, true}).empty());
                int cylinders = 0, small = 0;
                for (auto f : out.faces()) {
                    auto c = dynamic_cast<const CylindricalSurface *>(out.face(f).surface.get());
                    if (!c)
                        continue;
                    ++cylinders;
                    if (std::abs(c->radius() - 2) < linearResolution())
                        ++small;
                    else
                        FK_CHECK_NEAR(c->radius(), 4, linearResolution());
                    bool named = false;
                    for (auto link : h.origins(EntityKind::Face, f.index))
                        if (link.kind == EntityKind::Face &&
                            body.face(FaceId{link.index}).surface->type() == SurfaceType::Cylinder)
                            named = true;
                    FK_CHECK(named);
                    for (auto l : out.face(f).loops)
                        for (auto i : out.loopFins(l)) {
                            auto j = out.otherFin(i);
                            const auto &other = out.face(out.finFace(j));
                            if (other.surface->type() != SurfaceType::Plane ||
                                std::abs(dot(z, other.surface->normal(0, 0))) > .99)
                                continue;
                            const auto &edge = out.edge(out.fin(i).edge);
                            const auto uv = out.fin(i).pcurve->point((edge.range.lo + edge.range.hi) / 2);
                            FK_CHECK(norm(cross(c->normal(uv.x(), uv.y()), other.surface->normal(0, 0))) <
                                     linearResolution());
                        }
                }
                FK_CHECK(cylinders == count);
                FK_CHECK(small == (count == 2 ? 1 : 0));
                const auto v = massProperties(out, 1e-9).volume;
                FK_CHECK_NEAR(massProperties(readBodyBinary(writeBodyBinary(out)), 1e-9).volume, v, 1e-7 * v);
                if (count <= 4) {
                    const double t = std::tan(angle), beta = std::acos(std::sin(angle) * std::sin(angle)), height = 25.;
                    const double loss =
                        (count == 2 ? 20. : count * 16.) * (std::tan(beta / 2) - beta / 2) * std::sqrt(1. + 2. * t * t);
                    const double expected =
                        height * (2400. - 100. * t * height + (4. / 3.) * t * t * height * height - loss);
                    FK_CHECK_NEAR(v, expected, 1e-7 * expected);
                }
            }
}

FK_TEST(DraftConstantMixedRing) {
    for (bool full : {false, true})
        for (bool placed : {false, true}) {
            const Vec3 up{0, 0, 1};
            const auto box = makeBox(Frame3(), 60, 40, 25);
            auto round = [&](Body b) {
                std::vector<EdgeId> vertical;
                for (auto e : b.edges()) {
                    const auto p = b.vertex(b.edgeStart(e)).point, q = b.vertex(b.edgeEnd(e)).point;
                    if (std::abs(p.z() - q.z()) < 24.)
                        continue;
                    if (full || ((p + q).x() < 5 && (p + q).y() < 5))
                        vertical.push_back(e);
                }
                b = blendEdges(b, vertical, 4, false);
                return blendEdges(b, {nearestEdge(b, {30, 0, 0}, linearResolution())}, 2, false);
            };
            auto ref = round(draftFaces(box, draftSideFaces(box, up), {}, up, .04));
            const auto t = Transform3::rotation({310, -270, 95}, {1, 2, .3}, placed ? .42 : 0.);
            auto b = readBodyBinary(writeBodyBinary(transformBody(round(box), t)));
            const auto z = t.applyToVector(up);
            auto d = draftConstantRadius(b, draftSideFaces(b, z), t.applyToPoint({}), z, .04);
            FK_CHECK(d.faces().size() == ref.faces().size());
            FK_CHECK(checkBody(d, {true, true, true}).empty());
            auto v = massProperties(ref, 1e-9).volume;
            FK_CHECK_NEAR(massProperties(d, 1e-9).volume, v, 1e-7 * v);
        }
}

FK_TEST(DraftShellFoldedCap) {
    // Con la prima configurazione il determinante cambia segno solo
    // all'interno. I quattro limiti agli estremi sono tutti positivi.
    const DraftShellCase cases[] = {
        {207,38.502748487517238,23.942534462548792,14.453241537325084,
         2.6963602858129887,2.6963602858129887,0.,.16117801518074595,2.0845834006555379,
         9,10,13,false,true,9,10},
        {368,28.161751683801413,25.490070725791156,23.902543700300157,
         2.6677172795869408,2.6677172795869408,0.,-.12284826177437885,1.8582987583242359,
         9,1,3,false,false,9,1}
    };
    for (const auto &c:cases) {
        const auto src=roundedBlank(c);
        for (auto pose:{Transform3(),draftPose}) {
            const auto blank=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
            const auto z=pose.applyToVector(draftZ);
            const auto solid=draftFaces(blank,draftSideFaces(blank,z),pose.applyToPoint({}),z,c.a);
            checkDraftVolume(solid,draftShellSections(c,0.));
            std::vector<FaceId> removed;
            if (c.open) for (auto f:solid.faces()) {
                const auto &face=solid.face(f);
                if (face.surface->type()==SurfaceType::Plane &&
                    dot(face.surface->normal(0,0),z)*(face.sense?1.:-1.)>.99) removed.push_back(f);
            }
            FK_CHECK(removed.size()==(c.open?1u:0u));
            bool folded=false;
            try { (void)shellBody(solid,removed,c.t); }
            catch (const std::domain_error &error) {
                folded=std::string(error.what()).find("calotta interna si ripiega")!=std::string::npos;
            }
            FK_CHECK(folded);
        }
    }
}

FK_TEST(DraftCircularBands) {
    DraftShellCase c{0,30,25,20,2.,3.,0.,0.,.5,15,15,15,true,false,15,15};
    const auto src=roundedBlank(c);
    int patches=0;
    for (auto id:src.faces()) if (src.face(id).surface->type()==SurfaceType::BSpline) ++patches;
    FK_CHECK(patches==16);
    const double limit=std::acos(c.r/std::hypot(c.rv,c.h-c.r))-std::atan2(c.h-c.r,c.rv);
    for (auto pose:{Transform3(),draftPose}) {
        const auto blank=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
        const auto z=pose.applyToVector(draftZ);
        auto at=[&](double angle) {
            return draftFaces(blank,draftSideFaces(blank,z),pose.applyToPoint({}),z,angle);
        };
        for (double angle:{-.1,limit-1e-4}) {
            c.a=angle;
            const auto body=at(angle);
            checkDraftVolume(body,draftShellSections(c,0.));
            int tori=0;
            for (auto id:body.faces()) if (body.face(id).surface->type()==SurfaceType::Torus) {
                ++tori;
                for (auto fin:body.loopFins(body.face(id).loops.front())) checkDraftTangency(body,fin);
            }
            FK_CHECK(tori==8);
            checkDraftVolume(shellBody(body,{},c.t),draftShellSections(c,0.)-draftShellSections(c,c.t));
        }
        bool refused=false;
        try { (void)at(limit+1e-4); }
        catch (const std::domain_error &e) {
            refused=std::string(e.what()).find("raggio maggiore")!=std::string::npos;
        }
        FK_CHECK(refused);
    }
}

FK_TEST(DraftCircularBandChannels) {
    // Il raccordo minore si propaga lungo entrambi i montanti
    // e sulle due basi di uno stesso fianco (seme 756).
    const DraftShellCase c{756,25.410707788541913,26.937361685559154,22.665803658775985,
        2.0038970117457211,1.8205997655401007,0.,.073051123244312968,1.806908466620371,3,3,2,false,false,3,3};
    const auto src=roundedBlank(c);
    auto volume=[&](double t) {
        const double s=std::sin(c.a),co=std::cos(c.a),k=std::tan(c.a);
        const double lower=c.r+(c.r-t)*s,upper=c.h-c.r+(c.r-t)*s;
        auto area=[&](double z) {
            const double d=z*k+t/co;
            auto cut=[&](double R) {
                const double r=R-t;
                if (z>=R+r*s && z<=c.h-R+r*s) return d;
                const double zc=z<c.h/2.?R:c.h-R;
                return zc*k+R/co-std::sqrt(std::max(0.,r*r-(z-zc)*(z-zc)));
            };
            const double rho=std::max(0.,c.rv-d);
            const double corner=z>=lower && z<=upper ? (1.-kPi/4.)*rho*rho : 0.;
            return (c.x-2.*cut(c.r))*(c.y-d-cut(c.rv))-2.*corner;
        };
        std::vector<double> cuts{t,c.rv+(c.rv-t)*s,lower,upper,c.h-c.rv+(c.rv-t)*s,c.h-t};
        double v=0.;
        for (std::size_t i=1;i<cuts.size();++i) v+=draftIntegral(cuts[i-1],cuts[i],area);
        return v-2.*(channelCut(c.r,c.rv,c.a,c.h-c.r,t)+channelCut(c.r,c.rv,-c.a,-c.r,t));
    };
    const double outside=volume(0.);
    for (auto pose:{Transform3(),draftPose}) {
        const auto blank=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
        const auto z=pose.applyToVector(draftZ);
        const auto solid=draftFaces(blank,draftSideFaces(blank,z),pose.applyToPoint({}),z,c.a);
        checkDraftVolume(solid,outside);
        int contacts=0;
        for (auto id:solid.faces()) if (solid.face(id).surface->type()==SurfaceType::BSpline)
            for (auto fin:solid.loopFins(solid.face(id).loops.front())) {
                checkDraftTangency(solid,fin);
                ++contacts;
            }
        FK_CHECK(contacts==16);
        checkDraftVolume(shellBody(solid,{},c.t),outside-volume(c.t));
    }
}

FK_TEST(DraftConeEndTrims) {
    const DraftShellCase cases[]={
        {612,26.535059055313468,38.823943790048361,22.345221554394811,
         .90993385284673423,.90975208457093681,15.758366140925535,-.12375527111356165,2.4935761739034206,
         3,0,9,true,false,3,0},
        {827,31.409571287222207,20.082476921379566,16.850455822888762,
         2.5065847052028403,.56876195878721769,0.,.19639093313707257,.8219362559262664,12,1,11,true,false,12,1},
        {1171,20.018220879137516,25.548417516984046,15.907669966574758,
         .98418900920078167,.98418900920078167,18.621968658518526,-.049458382253157997,1.4651403794996443,
         10,1,8,false,false,10,1},
        {2893,29.323028586804867,28.08233582880348,27.353512425906956,
         1.8674519801046701,1.8674519801046701,0.,.06652867194152777,2.4259412975981833,8,11,14,false,true,8,11},
        {1233,31.99398354627192,23.819146016612649,23.809527259320021,
         1.8322506830329077,.52169881761074066,-2.0039326107198274,.19975678836372282,2.160657105827704,
         11,6,4,true,true,11,6}
    };
    for (auto c:cases) {
        const auto src=roundedBlank(c);
        std::vector<double> angles{c.a};
        if (c.seed==827) {
            // Le due radiali sono ortogonali. Il massimo si annulla
            // quando Rv = r (tan(a) + sec(a) - 1).
            const double limit=2.*std::atan(1.+c.rv/c.r)-kHalfPi;
            angles.insert(angles.end(),{limit-.0005,limit+.0005});
        }
        for (auto pose:{Transform3(),draftPose}) for (double angle:angles) {
            c.a=angle;
            const auto blank=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
            const auto z=pose.applyToVector(draftZ);
            BodyHistory history;
            const auto solid=draftFaces(blank,draftSideFaces(blank,z),pose.applyToPoint({0,0,c.z0}),z,c.a,&history);
            const auto outer=draftShellSections(c,0.,true);
            checkDraftVolume(solid,outer);
            int lenses=0;
            std::vector<FaceId> removed;
            for (auto id:solid.faces()) {
                const auto &face=solid.face(id);
                if (face.surface->type()==SurfaceType::Cone) {
                    const auto fins=solid.loopFins(face.loops.front());
                    if (fins.size()==2) {
                        ++lenses;
                        const auto parents=history.origins(EntityKind::Face,id.index);
                        FK_CHECK(parents.size()==1 && parents.front().kind==EntityKind::Face);
                        FK_CHECK(blank.face(FaceId(parents.front().index)).surface->type()==SurfaceType::Cylinder);
                    }
                    for (auto fin:fins) {
                        const auto &other=solid.face(solid.finFace(solid.otherFin(fin)));
                        if (other.surface->type()==SurfaceType::Plane && std::abs(dot(z,other.surface->normal(0,0)))<.9)
                            checkDraftTangency(solid,fin);
                    }
                }
                if (c.open && face.surface->type()==SurfaceType::Plane &&
                    dot(z,face.surface->normal(0,0))*(face.sense?1.:-1.)>.99) removed.push_back(id);
            }
            if (c.seed==827) FK_CHECK(lenses==(c.rv>c.r*(std::tan(angle)+1./std::cos(angle)-1.)?2:0));
            FK_CHECK(removed.size()==(c.open?1u:0u));
            checkDraftVolume(shellBody(solid,removed,c.t),outer-draftShellSections(c,c.t,true));
        }
    }
}

FK_TEST(DraftConeEndPentagon) {
    // Il piano obliquo tronca l'estremità opposta del raccordo.
    // Alla base larga resta una lente solo sopra il raggio limite.
    const double r=2.5,a=.2,k=std::tan(a),co=std::cos(a),s=std::sin(a);
    const double limit=r*(k+1./co-1.);
    for (double rv:{limit-.001,limit+.001}) {
        const DraftShellCase c{0,30,22,12,r,rv,0.,a,.8,0,2,4,true,false,0,2};
        const auto prism=makePrism(Frame3(),{{0,0},{30,0},{30,17},{25,22},{0,22}}, {},c.h);
        const auto src=roundAt(roundAt(prism,{{30,0,6}},rv),{{30,8,0}},r);
        auto volume=[&](double t) {
            auto triangle=[&](double z) {
                const double delta=z*k+t/co;
                const double cut=z<r+(r-t)*s ? r*k+r/co-std::sqrt((r-t)*(r-t)-(z-r)*(z-r)) : delta;
                const double leg=5.+(std::sqrt(2.)-2.)*delta-(cut-delta);
                return .5*leg*leg;
            };
            const double meet=r+(r-t)*s;
            return draftShellSections(c,t)-draftIntegral(t,meet,triangle)-draftIntegral(meet,c.h-t,triangle);
        };
        for (auto pose:{Transform3(),draftPose}) {
            const auto blank=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
            const auto z=pose.applyToVector(draftZ);
            const auto body=draftFaces(blank,draftSideFaces(blank,z),pose.applyToPoint({}),z,a);
            int lenses=0;
            for (auto id:body.faces()) if (body.face(id).surface->type()==SurfaceType::Cone) {
                const auto fins=body.loopFins(body.face(id).loops.front());
                FK_CHECK(fins.size()==2);
                for (auto fin:fins) if (body.face(body.finFace(body.otherFin(fin))).surface->type()==SurfaceType::Plane)
                    checkDraftTangency(body,fin);
                ++lenses;
            }
            FK_CHECK(lenses==(rv>limit?1:0));
            checkDraftVolume(body,volume(0.));
            checkDraftVolume(shellBody(body,{},c.t),volume(0.)-volume(c.t));
        }
    }
}

// Prove delle giunzioni a tre raccordi
namespace {
// Volume mancante fra le due generatrici e la pezza, da un flusso
// in coordinate polari sulla sfera, senza leggere la rete di controllo.
// Il campo (x-b(z),0,0) ha divergenza 1. Sull'apertura il limite b
// è il minimo fra il cilindro esterno e il piano della cavità.
double triangularCut(double R,double r,double a,double dz,double t,bool opening) {
    const double s=std::sin(a), c=std::cos(a), k=std::tan(.5*(kHalfPi-a));
    const double g0=(R+dz*s-r*c)/(c*c), d0=2.*k*g0*s/c;
    const double beta=d0>0. ? d0/(R-g0) : -d0/g0;
    const double radius=opening ? R : R-t;
    return draftIntegral(0.,1.,[&](double v) {
        const double f=1.+beta*v,g=g0+d0*v/f,d=d0/(f*f),dd=-2.*beta*d/f;
        const double q=radius-g;
        if(q<=0.)return 0.;
        const double theta=a+2.*std::atan(k*v),dt=2.*k/(1.+k*k*v*v),ddt=-k*v*dt*dt;
        const double x=std::cos(theta),z=std::sin(theta);
        const Vec3 A(x,0,z),B(0,x,z),radial(x,x,z),lateral(-z,-z,x);
        const auto velocity=d*radial+g*dt*lateral;
        const auto accel=(dd-g*dt*dt)*radial+(2.*d*dt+g*ddt)*lateral;
        const auto axis=normalized(velocity);
        const double m=d/norm(velocity),l=std::sqrt(1.-m*m);
        const auto U=(A-m*axis)/l,V=cross(axis,U);
        const double half=.5*std::atan2(dot(B,V),dot(B,U));
        auto normal=[&](double u){return m*axis+l*(std::cos(u)*U+std::sin(u)*V);};
        auto limit=[&](Vec3 n) {
            const double h=g*z+q*n.z();
            const double b=std::sqrt(std::max(0.,radius*radius-h*h));
            return opening ? std::min(b,(R-t-s*h)/c) : b;
        };
        double start=0.;
        if(opening && t>0.) {
            auto outside=[&](double u){const auto n=normal(u);return g*x+q*n.x()>(R-t-s*(g*z+q*n.z()))/c;};
            if(outside(half))return 0.;
            if(outside(0.)){
                double hi=half;
                for(int i=0;i<50;++i) {
                    const double mid=.5*(start+hi);
                    (outside(mid)?start:hi)=mid;
                }
            }
        }
        // Somma dei due semiarchi per simmetria x,y.
        return draftIntegral(start,half,[&](double u){
            const auto n=normal(u);
            const double speed=(dot(velocity,velocity)-d*d+q*(dd-dot(n,accel)))/norm(velocity);
            return q*speed*((limit(n)-g*x)*(n.x()+n.y())-q*(n.x()*n.x()+n.y()*n.y()));
        });
    });
}

struct RollingCase {
    DraftShellCase shape;
    int axialAfter,topSmall,bottomSmall,triangles;
};

double rollingVolume(const RollingCase &data,double t) {
    const auto &c=data.shape;
    const double s=std::sin(c.a),co=std::cos(c.a),k=std::tan(c.a);
    const double end=c.h-(c.open ? 0. : t);
    std::vector<double> cuts{t,end};
    auto split=[&](double z){if(t<z && z<end)cuts.push_back(z);};
    if(k!=0.)split(c.z0+(c.rv-t/co)/k);
    double loss=0.;
    for(bool upper:{false,true}){
        const int major=upper?c.top:c.bottom, minor=upper?data.topSmall:data.bottomSmall;
        const bool open=upper && c.open;
        for(auto R:{c.r,c.rv}) {
            const double r=R-(open ? 0. : t);
            if(r<=0.)continue;
            split((upper?c.h-R:R)+r*s);
            if(open && t<R)split(c.h-R+R*std::sin(c.a+std::acos(1.-t/R)));
        }
        const double a=upper?c.a:-c.a, dz=upper?c.h-c.r-c.z0:c.z0-c.r;
        for(int i=0;i<4;++i)if(data.axialAfter&(1<<i)){
            const int pair=(1<<(i/2))|(1<<(2+i%2));
            if((major&pair)==pair)loss+=triangularCut(c.r,c.rv,a,dz,t,open);
            else if((major&pair)&&(minor&pair)&&t==0.)loss+=channelCut(c.r,c.rv,a,dz);
        }
    }
    auto area=[&](double z){
        const double flat=(z-c.z0)*k+t/co;
        const bool upper=z>c.h/2.;
        const int major=upper?c.top:c.bottom,minor=upper?data.topSmall:data.bottomSmall;
        auto at=[&](int side){
            const double R=major&(1<<side)?c.r:minor&(1<<side)?c.rv:0.;
            const double r=R-(upper && c.open?0.:t),center=upper?c.h-R:R;
            if(r<=0. || (upper ? z<=center+r*s : z>=center+r*s))return flat;
            return std::max(flat,(center-c.z0)*k+R/co-std::sqrt(std::max(0.,r*r-(z-center)*(z-center))));
        };
        double area=(c.x-at(0)-at(1))*(c.y-at(2)-at(3));
        const double rho=c.rv-flat;
        if(rho<=0.)return area;
        for(int i=0;i<4;++i)if(data.axialAfter&(1<<i)){
            const int l=i/2,r=2+i%2,pair=(1<<l)|(1<<r);
            const double inset=std::max(at(l),at(r));
            if(inset==flat)area-=(1.-kPi/4.)*rho*rho;
            else if((major&pair)==pair || ((major&pair)&&(minor&pair)))continue;
            else if((minor&pair)==pair){
                // Alla base del 342 c'è anche la calotta di tre raggi uguali.
                const double w=std::cos(.5*(kHalfPi+c.a)),h=c.rv*(1.+s);
                double lo=0.,hi=1.;
                for(int j=0;j<52;++j) {
                    const double v=.5*(lo+hi),u=1.-v;
                    (h*u*u>z*(u*u+2.*w*u*v+v*v)?lo:hi)=v;
                }
                const double u=1.-hi,m=c.rv+c.z0*k;
                const double radius=((m-h*k)*u*u+2.*w*u*hi*m)/(u*u+2.*w*u*hi+hi*hi);
                area-=(1.-kPi/4.)*radius*radius;
            }else{
                const double u=std::clamp(c.rv-inset,0.,rho);
                area-=rho*u-.5*(u*std::sqrt(std::max(0.,rho*rho-u*u))+rho*rho*std::asin(u/rho));
            }
        }
        return area;
    };
    std::sort(cuts.begin(),cuts.end());
    double volume=0.;
    for(size_t i=1;i<cuts.size();++i)volume+=draftIntegral(cuts[i-1],cuts[i],area);
    return volume-loss;
}
}

FK_TEST(DraftRollingTriangles) {
    const RollingCase cases[]={
        {{75,32.182686044834554,20.499077485874295,14.167059360537678,
          2.4316820883192123,0.50956724553834642,0,-0.095357603283314135,2.3730846017599108,
          5,0,3,false,true,5,0},3,8,0,1},
        {{342,29.187802439555526,31.951808147132397,22.441815646830946,
          2.2917795920278876,0.8992607721593231,0,-0.0412631751974449,1.8926175884902479,
          3,10,6,false,true,3,10},15,12,5,1},
        {{403,31.598274572752416,34.39745323266834,27.070043733809143,
          1.7332453610608356,0.48473425875417886,0,-0.12161849231411608,1.6039271567482503,
          0,10,12,false,true,0,10},12,0,4,1},
        {{912,23.108453755266964,22.952860686928034,21.662626812234521,
          2.8642334467498585,0.61625097461510459,0,0.030068930744357771,1.1250188586767764,
          7,8,14,false,true,7,8},14,8,3,1},
        {{2098,21.122442870400846,27.903427518904209,21.747677629347891,
          2.7829312926856802,1.3819329397520053,0,-0.023657002971543446,2.1988749890588224,
          14,2,12,false,true,14,2},12,0,12,2},
        {{2192,35.294916895218194,31.807151222601533,17.500059540383518,
          2.4394887781469152,0.87533438564278199,20.546584517392535,0.059873229365026967,1.9672066286206247,
          7,0,4,false,true,7,0},4,0,0,1},
        {{2205,25.115144904702902,38.976815701462328,26.282101556658745,
          2.1430484610144052,0.82371930652298042,0,0.03350628727872132,0.60010576648637648,
          8,15,1,false,true,8,15},1,0,0,1},
    };
    for(const auto &data:cases) {
        const auto &c=data.shape;
        const double outside=rollingVolume(data,0.),inside=rollingVolume(data,c.t);
        const auto src=roundedBlank(c);
        for(auto pose:{Transform3(),draftPose}) {
            const auto body=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
            const auto up=pose.applyToVector(draftZ);
            const auto solid=draftFaces(body,draftSideFaces(body,up),pose.applyToPoint(c.z0*draftZ),up,c.a);
            checkDraftVolume(solid,outside);
            std::vector<FaceId> removed;
            for(auto id:solid.faces()){
                const auto &f=solid.face(id);
                if(f.surface->type()==SurfaceType::Plane && dot(up,f.surface->normal(0,0))*(f.sense?1.:-1.)>.999)
                    removed.push_back(id);
            }
            FK_CHECK(removed.size()==1);
            const auto shell=readBodyBinary(writeBodyBinary(shellBody(solid,removed,c.t)));
            checkDraftVolume(shell,outside-inside);
            for(const auto *part:{&solid,&shell}) {
                int triangles=0;
                for(auto id:part->faces()){
                    const auto &f=part->face(id);
                    const auto *patch=dynamic_cast<const BSplineSurface*>(f.surface.get());
                    if(!patch || patch->vDegree()!=15)continue;
                    ++triangles;
                    int rails=0;
                    for(auto fin:part->loopFins(f.loops.front())){
                        const auto type=part->face(part->finFace(part->otherFin(fin))).surface->type();
                        if(type==SurfaceType::Cylinder || type==SurfaceType::Cone){
                            checkDraftTangency(*part,fin);
                            ++rails;
                        }
                    }
                    FK_CHECK(rails==3);
                }
                FK_CHECK(triangles==data.triangles+(part==&shell && c.t<c.rv?1:0));
            }
        }
    }
}

FK_TEST(DraftTriangleOnPentagonalPrism) {
    ProfileLoop polygon;
    const Vec2 p[]={{0,0},{30,0},{30,18},{23,25},{0,25},{0,0}};
    for (int i=0;i<5;++i) {
        const auto d=p[i+1]-p[i];
        polygon.segments.push_back({std::make_shared<Line<2>>(p[i],d),{0.,norm(d)},i+1});
    }
    const auto prism=makeExtrusion(Frame3(),{polygon,{}},20.);
    const auto blank=roundAt(roundAt(prism,{{15,0,0},{0,12.5,0}},2.),{{0,0,10}},1.);
    const double a=.035;
    const RollingCase data{{0,30,25,20,2.,1.,0.,a,.2,0,5,1,false,false,0,5},1,0,0,1};
    const auto volume=[&](double t) {
        const double slope=(2.-std::sqrt(2.))*std::tan(a);
        const double leg=7.-(2.-std::sqrt(2.))*t/std::cos(a);
        const double x=leg-slope*t,y=leg-slope*(20.-t);
        return rollingVolume(data,t)-(20.-2.*t)*(x*x+x*y+y*y)/6.;
    };
    const double g=(2.+2.*std::sin(a)-std::cos(a))/std::pow(std::cos(a),2);
    const double q0=2.-g, q1=2.-g/(1.+2.*std::tan(.5*(kHalfPi+a))*std::tan(a));
    const auto outside=volume(0.);
    for(auto pose:{Transform3(),draftPose,capMirror}) {
        const auto body=readBodyBinary(writeBodyBinary(transformBody(blank,pose)));
        const auto up=pose.applyToVector(draftZ);
        const auto solid=draftFaces(body,draftSideFaces(body,up),pose.applyToPoint({}),up,a);
        checkDraftVolume(solid,outside);
        for(double t:{.2,q0-.001,q0+.001,q1-.001,q1+.001}){
            const bool partial=t>q0 && t<q1;
            const auto shell=readBodyBinary(writeBodyBinary(shellBody(solid,{},t)));
            checkDraftVolume(shell,outside-volume(t));
            int triangles=0,lenses=0,contacts=0;
            for(auto id:shell.faces()){
                const auto &face=shell.face(id);
                if(face.surface->type()!=SurfaceType::BSpline)continue;
                FK_CHECK(face.loops.size()==1);
                int cylinders=0,cones=0;
                for(auto fin:shell.loopFins(face.loops.front())){
                    checkDraftTangency(shell,fin);
                    const auto type=shell.face(shell.finFace(shell.otherFin(fin))).surface->type();
                    cylinders+=type==SurfaceType::Cylinder;
                    cones+=type==SurfaceType::Cone;
                    ++contacts;
                }
                FK_CHECK(cylinders==2);
                FK_CHECK(cones==0 || cones==1);
                if(cones)++triangles;
                else {
                    ++lenses;
                    // I due poli sono distinti e ogni parallelo estremo
                    // si riduce a un punto. Nessun piede sul cono.
                    const auto &s=*face.surface;
                    for(double v:{0.,1.})
                        FK_CHECK(distance(s.point(0.,v),s.point(1.,v))<=linearResolution());
                    FK_CHECK(distance(s.point(0.,0.),s.point(0.,1.))>linearResolution());
                }
            }
            FK_CHECK(triangles==(t<q0?2:1));
            FK_CHECK(lenses==(partial?1:0));
            FK_CHECK(contacts==(t<q0?6:partial?5:3));
        }
    }
}

namespace {
void checkPolarJoins(const Body &part, int expected, bool open=false) {
    int count=0;
    for (auto id:part.faces()) {
        const auto &face=part.face(id);
        const auto *patch=dynamic_cast<const BSplineSurface *>(face.surface.get());
        if (!patch || patch->vDegree()!=16) continue;
        ++count;
        int contacts=0;
        for (auto f:part.loopFins(face.loops.front())) {
            // Il bordo dell'apertura è un taglio sulla pelle esterna.
            if (open && part.face(part.finFace(part.otherFin(f))).sense!=face.sense) continue;
            checkDraftTangency(part,f);
            ++contacts;
        }
        FK_CHECK(contacts>=3);
    }
    FK_CHECK(count==expected);
}
}

FK_TEST(DraftPolarChannels) {
    // Sezioni rettangolari corrette con i segmenti circolari e il
    // flusso sulle sfere, in angoli fisici (docs/sformo-verifiche.md).
    struct Case { DraftShellCase shape; double solid,shell; int outer,inner; };
    const Case cases[]={
        {{23,32.116664010100067,28.218260901048779,15.49571325071156,
          1.6868091281969102,1.664270911202766,0,0.022989771358986038,1.1013334803748875,
          6,2,10,false,false,6,2},13610.5607144676,3539.3976711763,2,2},
        {{398,34.096315503120422,36.302987583912909,16.325151528697461,
          2.8807812623446809,1.4296772580826655,0,-0.10158723636288626,1.829359531030059,
          8,0,10,false,false,8,0},22019.2196904169,8089.4187715937,2,2},
        {{2042,37.219544891268015,25.834847781807184,16.113723711576313,
          2.8662167473230511,2.4898806706303729,0,-0.028409038881167272,1.1482797848526389,
          8,12,8,false,false,8,12},15658.7697505922,4025.0195175773,1,1},
        {{2196,35.744806989096105,32.493235943838954,24.065358316525817,
          2.6642554741585629,2.5691966996295377,3.3330228595112752,0.076207915867555528,1.2103706758003683,
          1,4,9,false,true,1,4},25605.7256675851,4746.4658559502,1,0},
        {{2315,24.624340515583754,24.200644204393029,21.695610095281154,
          1.755941163073294,1.7003889510640875,0,0.043982798911165077,1.8644330565817655,
          6,2,11,false,false,6,2},11838.0196503889,4844.5406962352,3,0},
    };
    for (const auto &test:cases) {
        const auto &c=test.shape;
        const auto src=roundedBlank(c);
        // La posa a diversi metri porta in evidenza il condizionamento
        // delle corde e della proiezione sui cilindri.
        const auto farPose=Transform3::rotation({-2800,3200,1800},{1.,.2,.7},1.42);
        for (auto pose:{Transform3(),draftPose,farPose}) {
            const auto body=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
            const auto up=pose.applyToVector(draftZ);
            const auto solid=readBodyBinary(writeBodyBinary(
                draftFaces(body,draftSideFaces(body,up),pose.applyToPoint(c.z0*draftZ),up,c.a)));
            checkDraftVolume(solid,test.solid);
            checkPolarJoins(solid,test.outer);
            std::vector<FaceId> removed;
            if (c.open) for (auto id:solid.faces()) {
                const auto &face=solid.face(id);
                if (face.surface->type()==SurfaceType::Plane &&
                    dot(up,face.surface->normal(0,0))*(face.sense?1.:-1.)>.999) removed.push_back(id);
            }
            FK_CHECK(removed.size()==(c.open?1u:0u));
            BodyHistory history;
            const auto shell=readBodyBinary(writeBodyBinary(shellBody(solid,removed,c.t,&history)));
            checkDraftVolume(shell,test.shell);
            checkPolarJoins(shell,test.outer+test.inner,c.open);
            for (auto id:shell.faces()) FK_CHECK(!history.origins(EntityKind::Face,id.index).empty());
        }
    }
}

FK_TEST(DraftPolarChannelOnPentagonalPrism) {
    ProfileLoop polygon;
    const Vec2 p[]={{0,0},{30,0},{30,18},{23,25},{0,25},{0,0}};
    for (int i=0;i<5;++i) {
        const auto d=p[i+1]-p[i];
        polygon.segments.push_back({std::make_shared<Line<2>>(p[i],d),{0.,norm(d)},i+1});
    }
    const auto prism=makeExtrusion(Frame3(),{polygon,{}},20.);
    const auto src=roundAt(roundAt(prism,{{15,0,20}},2.),{{0,0,10}},1.95);
    const double a=.04, c=std::cos(a), q0=2.-(2.+18.*std::sin(a)-1.95*c)/(c*c);
    auto wedge=[&](double t) {
        const double slope=(2.-std::sqrt(2.))*std::tan(a);
        const double leg=7.-(2.-std::sqrt(2.))*t/c;
        const double x=leg-slope*t,y=leg-slope*(20.-t);
        return (20.-2.*t)*(x*x+x*y+y*y)/6.;
    };
    for (auto pose:{Transform3(),draftPose,capMirror}) {
        const auto part=readBodyBinary(writeBodyBinary(transformBody(src,pose)));
        const auto up=pose.applyToVector(draftZ);
        const auto solid=readBodyBinary(writeBodyBinary(
            draftFaces(part,draftSideFaces(part,up),pose.applyToPoint({}),up,a)));
        checkDraftVolume(solid,14086.9949758677-wedge(0.));
        checkPolarJoins(solid,1);
        for (auto [t,v]:{std::pair{.2,688.1825182368},std::pair{q0-.001,3885.0760212529},
                         std::pair{q0+.001,3890.7758680424},std::pair{1.949,5816.0885288747},
                         std::pair{1.951,5821.0814666439}}) {
            const auto shell=readBodyBinary(writeBodyBinary(shellBody(solid,{},t)));
            checkDraftVolume(shell,v-wedge(0.)+wedge(t));
            checkPolarJoins(shell,t<1.95?2:1);
        }
    }
}

namespace {
Body freeLid(int mode, std::vector<FaceId> &sides) {
    auto part = makeBox(Frame3(), 30., 25., 20.);
    for (auto id : part.faces()) {
        auto &f = part.face(id);
        const auto n = f.surface->normal(0, 0) * (f.sense ? 1. : -1.);
        if (n.z() < -.5) continue;
        if (n.z() < .5) {
            sides.push_back(id);
            continue;
        }
        auto knots = [&](double l) {
            std::vector<double> k(4, 0.);
            if (mode == 1)
                for (int i = 0; i < 5; ++i)
                    k.push_back(.5 * l + (i - 2) * 4.);
            k.resize(k.size() + 4, l);
            return k;
        };
        auto ku = knots(30.), kv = knots(25.);
        const int size = int(ku.size()) - 4;
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int i = 0; i < size; ++i)
            for (int j = 0; j < size; ++j) {
                double x = (ku[i + 1] + ku[i + 2] + ku[i + 3]) / 3., y = (kv[j + 1] + kv[j + 2] + kv[j + 3]) / 3.;
                bool bump = mode == 1 ? (i == 4 && j == 4) : (i && j && i < 3 && j < 3);
                const double phase = 21. + 13.*i + 23.*j;
                const double h = mode == 3 ? 4.*std::sin(phase) : 3.;
                poles.push_back({x, y, 20. + (bump ? h : 0.)});
                if (mode == 2) weights.push_back(bump ? 1.5 : 1.);
                if (mode == 3) weights.push_back(bump ? 1. + .22*std::cos(phase) : 1.);
            }
        f.surface = std::make_shared<BSplineSurface>(3, 3, ku, kv, size, size, poles, weights);
        f.sense = true;
        for (auto fin : part.loopFins(f.loops.front()))
            part.fin(fin).pcurve.reset();
    }
    computePCurves(part);
    return part;
}

void verifyFreeParallel(const Body &shell, double t, int expected = 1) {
    int count = 0;
    for (auto id : shell.faces()) {
        const auto *patch = dynamic_cast<const CapOffsetSurface *>(shell.face(id).surface.get());
        if (!patch || patch->kind() != CapOffsetSurface::Kind::Freeform) continue;
        ++count;
        const auto &s = *patch->basis();
        FK_CHECK_NEAR(std::abs(patch->offset()), t, linearResolution());
        for (double a : {.07, .3, .5, .75, .93})
            for (double b : {.1, .4, .5, .78, .9}) {
                const double u = s.uDomain().lo + a * s.uDomain().length();
                const double v = s.vDomain().lo + b * s.vDomain().length();
                const auto n = s.normal(u, v);
                FK_CHECK_NEAR(distance(patch->point(u, v), s.point(u, v) + patch->offset() * n), 0., linearResolution());
                FK_CHECK_NEAR(distance(patch->normal(u, v), n), 0., linearResolution());
            }
    }
    FK_CHECK(count == expected);
}
} // namespace

FK_TEST(DraftFreeformParallel) {
    // Il coperchio è rispettivamente una bicubica, una spline C2 a
    // 36 campate e una NURBS razionale. I riferimenti sono integrali
    // indipendenti in coordinate fisiche (docs/sformo-verifiche.md).
    struct Case {
        int mode;
        double t, solid, closed, open;
    };
    for (const auto &test :
         {Case{0, .7, 14908.8405174804, 2385.3584253017, 1913.6763499289}, Case{1, .7, 14397.6, 2371.7999037775, 1900.1178284047},
          Case{2, .7, 14995.9537329229, 2388.5998249559, 1916.9177495831},
          Case{3, .68, 14715.2557191758, 2360.8176741182, 1900.6188602681},
          Case{1, 3.999, 14397.6, 10147.445376947, 8670.7010028902}}) {
        std::vector<FaceId> sides;
        const auto src = freeLid(test.mode, sides);
        FK_CHECK(checkBody(src, {true, true, true}).empty());
        for (auto pose : {Transform3(), draftPose, capMirror}) {
            const auto part = readBodyBinary(writeBodyBinary(transformBody(src, pose)));
            const auto up = pose.applyToVector(draftZ);
            BodyHistory history;
            const auto solid =
                readBodyBinary(writeBodyBinary(draftFaces(part, sides, pose.applyToPoint({}), up, std::atan(test.mode == 3 ? .008 : .03), &history)));
            checkDraftVolume(solid, test.solid);
            for (bool open : {false, true}) {
                std::vector<FaceId> removed;
                if (open)
                    for (auto id : solid.faces()) {
                        auto &face = solid.face(id);
                        if (face.surface->type() == SurfaceType::Plane &&
                            dot(face.surface->normal(0, 0), up) * (face.sense ? 1. : -1.) < -.99)
                            removed.push_back(id);
                    }
                FK_CHECK(removed.size() == (open ? 1u : 0u));
                const auto shell = readBodyBinary(writeBodyBinary(shellBody(solid, removed, test.t, &history)));
                checkDraftVolume(shell, open ? test.open : test.closed);
                verifyFreeParallel(shell, test.t);
                for (auto id : shell.faces())
                    FK_CHECK(!history.origins(EntityKind::Face, id.index).empty());
                if (test.t > 3.) FK_CHECK_THROWS(shellBody(solid, removed, 4.001));
            }
        }
    }
    // Due supporti biquadratici trasversali. Il tiro obliquo conserva
    // il piano di simmetria x=z che separa i due integrali di volume.
    auto box = makeBox(Frame3(), 20., 25., 20.);
    std::vector<FaceId> sides;
    for (auto id : box.faces()) {
        auto &f = box.face(id);
        const auto n = f.surface->normal(0, 0) * (f.sense ? 1. : -1.);
        if (std::abs(n.y()) > .5) {
            sides.push_back(id);
            continue;
        }
        if (n.z() > .5 || n.x() > .5) continue;
        const bool front = n.x() < -.5;
        std::vector<double> ku{0, 0, 0, 20, 20, 20}, kv{0, 0, 0, 25, 25, 25};
        std::vector<Vec3> poles;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) {
                const double x = i * 10., y = j * 12.5, z = (i == 1 && j == 1) ? -6. : 0.;
                poles.push_back(front ? Vec3(z, y, x) : Vec3(x, y, z));
            }
        f.surface = std::make_shared<BSplineSurface>(2, 2, ku, kv, 3, 3, poles);
        f.sense = front;
        for (auto fin : box.loopFins(f.loops.front()))
            box.fin(fin).pcurve.reset();
    }
    computePCurves(box);
    FK_CHECK(checkBody(box, {true, true, true}).empty());
    for (auto pose : {Transform3(), draftPose, capMirror}) {
        const auto part = readBodyBinary(writeBodyBinary(transformBody(box, pose)));
        const auto pull = pose.applyToVector(normalized(Vec3(1., 0., 1.)));
        const auto solid = readBodyBinary(writeBodyBinary(
            draftFaces(part, sides, pose.applyToPoint({}), pull, std::atan(.06 * std::sqrt(2.)))));
        checkDraftVolume(solid, 9703.9890720435);
        const auto shell = readBodyBinary(writeBodyBinary(shellBody(solid, {}, .7)));
        checkDraftVolume(shell, 1727.5746699861);
        verifyFreeParallel(shell, .7, 2);
    }
}

FK_TEST(DraftPythagoreanWall) {
    // C' = 12(1-u²,2u). Lunghezza 16. L'arco sostituisce un angolo
    // retto e agli altri tre vertici l'offset si interseca a spigolo vivo.
    ProfileLoop p{{draftLine({0, 0}, {12, 0}), draftSpline({{12, 0}, {16, 0}, {20, 4}, {20, 12}}, false),
                   draftLine({20, 12}, {20, 25}), draftLine({20, 25}, {0, 25}), draftLine({0, 25}, {0, 0})}};
    auto src = makeExtrusion(Frame3(), {p, {}}, 12.);
    for (double rate : {.03, -.05})
        for (auto pose : {Transform3(), draftPose, capMirror}) {
            auto volume = [&](double t) {
                const double d = t * std::hypot(1., rate);
                auto primitive = [&](double z) {
                    return 480.8 * z - 86. * (d * z + .5 * rate * z * z) +
                           (3. + kPi / 4.) * (d * d * z + d * rate * z * z + rate * rate * z * z * z / 3.);
                };
                return primitive(12. - t) - primitive(t);
            };
            auto part = readBodyBinary(writeBodyBinary(transformBody(src, pose)));
            const auto up = pose.applyToVector(draftZ);
            auto solid = readBodyBinary(
                writeBodyBinary(draftFaces(part, draftSideFaces(part, up), pose.applyToPoint({}), up, std::atan(rate))));
            checkDraftVolume(solid, volume(0.));
            int walls = 0;
            for (auto id : solid.faces()) {
                auto &face = solid.face(id);
                const auto *s = dynamic_cast<const BSplineSurface *>(face.surface.get());
                if (!s) continue;
                FK_CHECK(s->uDegree() == 5 && s->vDegree() == 1 && s->isRational());
                ++walls;
            }
            FK_CHECK(walls == 1);
            auto shell = readBodyBinary(writeBodyBinary(shellBody(solid, {}, .7)));
            verifyFreeParallel(shell, .7);
            checkDraftVolume(shell, volume(0.) - volume(.7));
            int contacts = 0;
            for (auto id : shell.faces()) {
                const auto &f = shell.face(id);
                if (f.surface->type() == SurfaceType::Plane) continue;
                for (auto fin : shell.loopFins(f.loops.front())) {
                    const auto &adj = shell.face(shell.finFace(shell.otherFin(fin)));
                    if (std::abs(dot(adj.surface->normal(0, 0), up)) > .9) continue;
                    checkDraftTangency(shell, fin);
                    ++contacts;
                }
            }
            FK_CHECK(contacts == 4);
        }
}

namespace {
Body roundedSkewPrism(double shift) {
    ProfileLoop p;
    std::vector<Vec2> q{{0, 0}, {30, 0}, {30, 25}, {shift, 25}};
    for (int i = 0; i < 4; i++) {
        auto a = q[i], d = q[(i + 1) % 4] - a;
        p.segments.push_back({std::make_shared<Line<2>>(a, d), {0., norm(d)}});
    }
    auto box = makeExtrusion(Frame3(), {p, {}}, 20.);
    std::vector<EdgeId> rails;
    for (auto e : box.edgeIds())
        for (auto v : {box.edgeStart(e), box.edgeEnd(e)})
            if (distance(box.vertex(v).point, {0, 0, 20}) < linearResolution())
                rails.push_back(e);
    return blendEdges(box, rails, 2., false);
}

// Le quote si riferiscono alla normale unitaria di ciascun fianco.
// La correzione di flusso sostituisce la sezione circolare ausiliaria
// con la vera parallela della pezza, a parità di contorno.
double skewVolume(double shift, double a, double t) {
    const double m = shift / 25., L = std::hypot(1., m), gamma = kHalfPi + std::atan(m);
    const double r = 2. - t, s = std::sin(a), c = std::cos(a), drift = 2. - 18. * std::tan(a) - 2. / c;
    const auto inset = [&](double z) { return z * std::tan(a) + t / c; };
    const auto area = [&](double z, double h, double radius) {
        const double b = inset(z);
        return (30. - b - h * L) * (25. - b - h) - .5 * m * ((25. - b) * (25. - b) - h * h) -
               (std::tan(gamma / 2.) - gamma / 2.) * radius * radius;
    };
    const double lower = draftIntegral(t, 18. + r * s, [&](double z) { return area(z, inset(z), 2. - inset(z)); });
    const double cap = draftIntegral(a, kHalfPi, [&](double q) {
        const double cs = std::cos(q), sn = std::sin(q);
        const double h = 2. - drift - r * cs;
        const double rho = r * cs + drift * (std::cos(q - a) - s) / (1. - s);
        return r * cs * area(18. + r * sn, h, rho);
    });
    if (t == 0.)
        return lower + cap;
    const double half = gamma / 2., d = drift / (1. - s);
    const double flux = draftIntegral(a, kHalfPi, [&](double q) {
        const double sn = std::sin(q), cs = std::cos(q);
        const double center = d * (1. - std::cos(q - a)), speed = d * std::sin(q - a);
        return draftIntegral(-half, half, [&](double phi) {
            const double n = std::cos(phi) / std::cos(half), m = -std::sin(phi) / std::cos(half);
            const double x = 2. * cs, y = 2. * sn - speed * (n - 1.), length = std::hypot(x, y);
            const double dq = 2. * (2. - d * (n - 1.) * c) / (length * length), dp = -x * speed * m / (length * length);
            const double b = x + drift - center - t * x / length, z = 2. * sn - t * y / length;
            const double bp = t * y / length * dp, bq = -2. * sn - speed + t * y / length * dq;
            return z * (bp * speed * m - b * (bq + speed * n)) - r * sn * (r * cs + drift - center) * (r * sn - speed * (n - 1.));
        });
    });
    return lower + cap + flux;
}

double skewLimit(double shift, double a) {
    const double d = (2. - 18. * std::tan(a) - 2. / std::cos(a)) / (1. - std::sin(a));
    const double A = 1. / (2. + d * std::cos(a)), C = .5;
    const double h = .5 * d * std::cos(a) * std::tan((kHalfPi + std::atan(shift / 25.)) / 2.);
    return 2. / (A * (1. + h * h) + C + std::hypot(A * (1. - h * h) - C, 2. * A * h));
}
} // namespace

FK_TEST(DraftObliqueThreeSupports) {
    auto check = [](const Body &b, double volume, int count) {
        checkDraftVolume(b, volume);
        int caps = 0;
        for (auto id : b.faces()) {
            const auto &face = b.face(id);
            if (face.surface->type() != SurfaceType::BSpline && face.surface->type() != SurfaceType::CapOffset)
                continue;
            for (auto fin : b.loopFins(face.loops.front()))
                checkDraftTangency(b, fin);
            ++caps;
        }
        FK_CHECK(caps == count);
    };
    for (double shift : {-8., 6., 12.})
        for (double angle : {2., -3.}) {
            const double a = angle * kPi / 180., full = skewVolume(shift, a, 0.);
            const auto src = roundedSkewPrism(shift);
            for (auto pose : {Transform3(), draftPose, capMirror}) {
                auto blank = readBodyBinary(writeBodyBinary(transformBody(src, pose)));
                const auto z = pose.applyToVector(draftZ);
                auto solid = readBodyBinary(writeBodyBinary(draftFaces(blank, draftSideFaces(blank, z), pose.applyToPoint({}), z, a)));
                check(solid, full, 1);
                auto cavity = [&](double t) {
                    auto result = readBodyBinary(writeBodyBinary(shellBody(solid, {}, t)));
                    check(result, full - skewVolume(shift, a, t), 2);
                };
                cavity(.5);
                if (a > 0.) {
                    // In queste sezioni il primo ripiegamento si trova al limite
                    // del meridiano estremo, dove t raggiunge 1/k_max.
                    const double limit = skewLimit(shift, a);
                    cavity(limit - .001);
                    FK_CHECK_THROWS(shellBody(solid, {}, limit + .001));
                }
            }
        }
}

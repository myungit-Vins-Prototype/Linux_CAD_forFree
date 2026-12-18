#include "fk_blend.h"
#include "fk_blend_crossing.h"
#include "fk_sheet.h"
#include "fk_sew.h"
#include "fk_blend_model.h"
#include <set>
#include "fk_body_check.h"
#include "fk_body_io.h"
#include "fk_cancel.h"
#include "fk_curve_algo.h"
#include "fk_boolean.h"
#include "fk_bspline.h"
#include "fk_bspline_surface.h"
#include "fk_curve_surface.h"
#include "fk_extrude.h"
#include <map>
#include "fk_history.h"
#include "fk_mass.h"
#include "fk_loft.h"
#include "fk_pcurve.h"
#include "fk_primitives.h"
#include "fk_revolve.h"
#include "fk_surface_algo.h"
#include "fk_tessellate.h"
#include "fk_test.h"
#include "fk_transform.h"
#include <algorithm>

using namespace ForgeCad::Kernel;

namespace {
Body pyramid(int n, double aspect = 1., bool star = false) {
    std::vector<Vec3> points{{0,0,20}};
    if (star && n==4) points[0] = {0,-6,20};
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::vector<Body::BuildFin> base;
    for (int i=0; i<n; ++i) {
        const double a = kTwoPi*i/n;
        const double radius = star && n==4 ? (i==1 ? -2. : 12.) : (star && (i%2) ? 5. : 12.);
        points.emplace_back(radius*std::cos(a),radius*aspect*std::sin(a),0);
        edges.push_back({0,i+1,{},{}});
    }
    for (int i=0; i<n; ++i) {
        const int j = (i+1)%n;
        edges.push_back({i+1,j+1,{},{}});
        faces.push_back({{},true,{{{i,true,{}},{i+n,true,{}},{j,false,{}}}}});
        base.push_back({2*n-i-1,false,{}});
    }
    faces.push_back({{},true,{base}});
    auto body=Body::build(points,edges,faces);
    assignPolyhedralGeometry(body);
    computePCurves(body);
    return body;
}
}
namespace {
using Kind = EntityKind;
void checkRounded(const Body &out, const BodyHistory &history, double radius, bool oblique=false) {
    FK_CHECK(!out.isSheet() && out.shells().size()==1 && shellGenus(out,out.shells().front())==0);
    FK_CHECK(checkBody(out,{true,true}).empty());
    for (int k=0; k<3; ++k)
        for (int i=0; i<history.resultSize(Kind(k)); ++i)
            FK_CHECK(history.isDeclared(Kind(k),i) && !history.origins(Kind(k),i).empty());
    for (auto f : out.faces()) {
        const auto &s = *out.face(f).surface;
        if (s.type()==SurfaceType::Sphere) FK_CHECK_NEAR(static_cast<const SphericalSurface &>(s).radius(),radius,1.e-12);
        else if (s.type()==SurfaceType::Cylinder) FK_CHECK_NEAR(static_cast<const CylindricalSurface &>(s).radius(),radius,1.e-12);
        else FK_CHECK(s.type()==SurfaceType::Plane);
    }
    for (auto e : out.edges()) {
        const auto &edge = out.edge(e);
        const auto normal = [&](FinId fin, Vec3 point) {
            const auto &face = out.face(out.finFace(fin));
            const auto uv = projectPoint(*face.surface,point);
            FK_CHECK(uv.distance<=linearResolution());
            return (face.sense ? 1. : -1.)*face.surface->normal(uv.u,uv.v);
        };
        FK_CHECK(out.fin(edge.forward).pcurve && out.fin(edge.backward).pcurve);
        if (oblique && (edge.curve->type()==CurveType::Ellipse ||
            (out.face(out.finFace(edge.forward)).surface->type()==SurfaceType::Plane &&
             out.face(out.finFace(edge.backward)).surface->type()==SurfaceType::Plane))) continue;
        for (double t : {.1,.5,.9}) {
            const Vec3 p = edge.curve->point(edge.range.lo+t*edge.range.length());
            FK_CHECK(distance(normal(edge.forward,p),normal(edge.backward,p))<1.e-8);
        }
    }
    const auto restored = readBodyBinary(writeBodyBinary(out));
    FK_CHECK(checkBody(restored,{true,true}).empty());
    FK_CHECK_NEAR(massProperties(restored).volume,massProperties(out).volume,1.e-7);
    TessellationOptions options;
    options.threads = 2;
    options.deflection = .03;
    const auto mesh = tessellate(restored,options);
    FK_CHECK(mesh.failedFaces==0 && mesh.faces.size()==out.faces().size());
}
}

FK_TEST(BlendSheetHexagonJunction) {
    LoftSection base, tip;
    tip.point = Vec3(0,0,3.24);
    const auto point = [](int j) {
        const double a = j*kTwoPi/6;
        return (20./std::sqrt(3.))*Vec2(std::cos(a),std::sin(a));
    };
    for (int i=0; i<6; ++i) {
        const auto a = point(i), b = point((i+1)%6);
        base.loop.segments.push_back({std::make_shared<Line<2>>(a,b-a),{0,distance(a,b)}});
    }
    const auto sheet = loftSheet({base,tip});
    std::vector<EdgeId> picked;
    for (auto e : sheet.edges()) if (!sheet.isLaminar(e)) picked.push_back(e);
    FK_CHECK(picked.size()==6);
    BlendProfileSpec zero;
    zero.saddleRunout=true;
    const auto sharp=blendProfileEdges(sheet,picked,1.,zero,true);
    FK_CHECK(sharp.isSheet() && sharp.faces().size()==12 && checkBody(sharp,{true,true}).empty());
    bool retained=false;
    for(auto v:sharp.vertices()) retained |= distance(sharp.vertex(v).point,*tip.point)<=linearResolution();
    FK_CHECK(retained);
    for (double r : {1.,5.}) {
        BodyHistory history;
        const auto out = blendEdges(sheet,picked,r,false,&history);
        FK_CHECK(out.isSheet() && out.faces().size()==13 && out.shells().size()==1);
        FK_CHECK(checkBody(out,{true,true}).empty());
        int free = 0, caps = 0;
        for (auto e : out.edges()) if (out.isLaminar(e)) ++free;
        for (auto f : out.faces()) if (out.face(f).surface->type()==SurfaceType::Sphere) {
            ++caps;
            FK_CHECK_NEAR(static_cast<const SphericalSurface &>(*out.face(f).surface).radius(),r,1.e-10);
        }
        FK_CHECK(free==12 && caps==1);
        FK_CHECK(tessellate(readBodyBinary(writeBodyBinary(out)),{}).failedFaces==0);
    }
}

FK_TEST(BlendConvexHexagonLoft) {
    LoftSection base, tip;
    const auto point = [](int j) { return 40.*Vec2(std::cos(j*kTwoPi/6),std::sin(j*kTwoPi/6)); };
    for (int i=0; i<6; ++i) {
        const auto a = point(i), b = point((i+1)%6);
        base.loop.segments.push_back({std::make_shared<Line<2>>(a,b-a),{0,distance(a,b)}});
    }
    for (double offset : {0.,4.}) for (bool ruled : {false,true}) {
        tip.point = Vec3(offset,0,10);
        LoftOptions options;
        options.ruled = ruled;
        const auto body = loftSolid({base,tip},options);
        for (bool all : {false,true}) {
            std::vector<EdgeId> picked;
            for (auto e : body.edges())
                if (all || body.vertex(body.edgeStart(e)).point.z()>5. || body.vertex(body.edgeEnd(e)).point.z()>5.)
                    picked.push_back(e);
            FK_CHECK(picked.size()==(all ? 12 : 6));
            BodyHistory history;
            for (double radius : {2.,20.}) {
                if (all && radius>10.) {
                    FK_CHECK_THROWS(blendEdges(body,picked,radius,false,&history));
                    FK_CHECK(history.operandCount()==0);
                    continue;
                }
                auto out = blendEdges(body,picked,radius,false,&history);
                checkRounded(out,history,radius,!all);
                FK_CHECK(int(out.faces().size())==(all ? 26 : 14)+(offset>0. ? 4 : 0));
                FK_CHECK(massProperties(out).volume<massProperties(body).volume);
            }
        }
    }
}

FK_TEST(BlendConvexPyramid) {
    for (int n : {3,4,5,8,12,24}) for (double aspect : {1.,.75}) for (bool all : {false,true}) {
        auto body = pyramid(n,aspect);
        const auto before = writeBodyBinary(body);
        auto edges = body.edges();
        if (!all) edges.resize(n);
        BodyHistory history;
        auto out = blendEdges(body,edges,1.,false,&history,all);
        checkRounded(out,history,1.,!all);
        FK_CHECK(writeBodyBinary(body)==before);
        for (auto e : edges) FK_CHECK(history.generated(Kind::Face,Kind::Edge,0,e.index).size()==1);
        if (aspect==1.) {
            FK_CHECK(int(out.faces().size())==(all ? 4*n+2 : 2*n+2));
            FK_CHECK(history.generated(Kind::Face,Kind::Vertex,0,0).size()==1);
        } else if (n>=5) {
            FK_CHECK(int(out.faces().size())>(all ? 4*n+2 : 2*n+2));
        }
        if (!all) {
            int ellipses = 0;
            for (auto e : out.edges()) ellipses += out.edge(e).curve->type()==CurveType::Ellipse;
            FK_CHECK(ellipses==n);
            for (int i=n; i<2*n; ++i) FK_CHECK(history.descendants(Kind::Edge,0,i).size()==1);
        }
        FK_CHECK(massProperties(out).volume<massProperties(body).volume);
        std::reverse(edges.begin(),edges.end());
        FK_CHECK(writeBodyBinary(blendEdges(body,edges,1.,false,nullptr,!all))==writeBodyBinary(out));
    }
}

FK_TEST(BlendConvexLimitVolume) {
    // Formula di Steiner per il parallelepipedo interno. Vale anche
    // se una, due o tre dimensioni si annullano simultaneamente.
    for (double a : {4.,10.}) for (double b : {4.,8.}) for (double scale : {.5,2.}) {
        const auto frame = Frame3({11.,-2.,7.},{1.,2.,3.},{1.,0.,0.});
        const auto base = makeBox(frame,scale*a,scale*b,4*scale);
        const auto before = writeBodyBinary(base);
        BodyHistory history;
        for (double r : {1.,1.999,2.}) {
            const double x=a-2*r, y=b-2*r, z=4-2*r;
            const double v=x*y*z+2*r*(x*y+y*z+z*x)+kPi*r*r*(x+y+z)+4*kPi*r*r*r/3;
            const auto out = blendEdges(base,base.edges(),r*scale,false,&history);
            checkRounded(out,history,r*scale);
            FK_CHECK_NEAR(massProperties(out).volume,scale*scale*scale*v,1.e-8*v*scale*scale*scale);
            if (r==2.) FK_CHECK(out.faces().size()==(x*y>0 ? 10u : x+y>0 ? 3u : 1u));
        }
        FK_CHECK_THROWS(blendEdges(base,base.edges(),2.00001*scale,false,&history));
        FK_CHECK(history.operandCount()==0 && writeBodyBinary(base)==before);
    }
}

FK_TEST(BlendConvexTrimAndPose) {
    // Il piccolo smusso scompare. Due pareti prima disgiunte diventano adiacenti.
    const auto base = makePrism(Frame3(),{{0,0},{9.5,0},{10,.5},{10,8},{0,8}},{},6);
    const auto box = makeBox(Frame3(),10,8,6);
    const double r = 1.5;
    const auto reference = blendEdges(box,box.edges(),r,false);
    for (double scale : {.25,2.5}) {
        auto body = transformBody(base,Transform3::translation({3,-9,21})*
                                  Transform3::rotation({},{1,2,3},.42)*Transform3::scaling({},scale));
        body = mirrorBody(body,{},{1,1,0});
        body.reverseEdge(body.edges().front());
        BodyHistory history;
        const auto out = blendEdges(body,body.edges(),r*scale,false,&history);
        checkRounded(out,history,r*scale);
        FK_CHECK(out.faces().size()==reference.faces().size());
        FK_CHECK_NEAR(massProperties(out).volume,massProperties(reference).volume*scale*scale*scale,1.e-5);
        int deleted = 0;
        for (auto f : body.faces()) deleted += history.deleted(Kind::Face,0,f.index);
        FK_CHECK(deleted==1);
    }
}

FK_TEST(BlendConvexUniformLawsAndFailure) {
    const auto body = pyramid(8,.75);
    const auto before = writeBodyBinary(body);
    auto edges = body.edges();
    edges.resize(8);
    BlendProfileSpec profile;
    for (auto e : edges) profile.paths.push_back({{e},{.75,.75,.75},true,false});
    BodyHistory history;
    const auto out = blendProfileEdges(body,edges,3.,profile,false,&history);
    checkRounded(out,history,.75,true);
    FK_CHECK(writeBodyBinary(out)==writeBodyBinary(blendEdges(body,edges,.75,false)));
    profile.paths.front().radii.front() = -1.;
    FK_CHECK_THROWS(blendProfileEdges(body,edges,3.,profile,false,&history));
    FK_CHECK(history.operandCount()==0);
    FK_CHECK_THROWS(blendEdges(body,{},1.,false));
    FK_CHECK_THROWS(blendEdges(body,edges,std::numeric_limits<double>::infinity(),false));
    FK_CHECK_THROWS(blendEdges(body,edges,std::numeric_limits<double>::quiet_NaN(),false));
    CancellationScope cancelled(std::make_shared<std::atomic<bool>>(true));
    bool stopped = false;
    try { (void)blendEdges(body,edges,.75,false,&history); }
    catch (const OperationCancelled &) { stopped = true; }
    FK_CHECK(stopped && history.operandCount()==0);
    FK_CHECK(writeBodyBinary(body)==before);
}

FK_TEST(BlendConvexPolygonLimits) {
    for (int n : {3,5,6,9,16}) {
        std::vector<Vec2> polygon;
        for (int i=0; i<n; ++i) polygon.emplace_back(10*std::cos(kTwoPi*i/n),10*std::sin(kTwoPi*i/n));
        const double inner = 10*std::cos(kPi/n);
        for (int dimension : {0,1,2}) {
            const double r = dimension==2 ? 1. : inner;
            const double h = dimension==1 ? 2*inner+5 : 2*r;
            const auto body = makePrism(Frame3({3.,-7.,2.},{1.,2.,3.},{1.,0.,0.}),polygon,{},h);
            BodyHistory history;
            const auto out = blendEdges(body,body.edges(),r,false,&history);
            checkRounded(out,history,r);
            const double length = h-2*r, apothem = inner-r;
            const double perimeter = 2*n*apothem*std::tan(kPi/n);
            const double volume = kPi*r*r*(length+4*r/3)+perimeter*r*(apothem+.5*kPi*r);
            FK_CHECK_NEAR(massProperties(out).volume,volume,1.e-8*volume);
            FK_CHECK_THROWS(blendEdges(body,body.edges(),r+1.e-5,false));
        }
    }
}

namespace {
Body cornerFixture(bool curved, bool withBlock, BooleanOperation operation = BooleanOperation::Subtract) {
    Body tool = makeBox(Frame3(),20,20,20);
    if (curved) {
        const std::vector<ProfileSegment> loop{
            {std::make_shared<Line<2>>(Vec2(0,0),Vec2(1,0)),{0,16}},
            {std::make_shared<Circle<2>>(makeCircle({0,0},16)),{0,kHalfPi}},
            {std::make_shared<Line<2>>(Vec2(0,16),Vec2(0,-1)),{0,16}}
        };
        tool = makeExtrusion(Frame3(),buildProfile(loop,1.e-8).regions.at(0),20);
    }
    if (!withBlock) return tool;
    const auto block = makeBox(Frame3({-5,-5,-5},{0,0,1},{1,0,0}),30,30,20);
    return booleanOperation(block,tool,operation);
}

std::vector<EdgeId> starAt(const Body &b, Vec3 point, VertexId &vertex) {
    for (auto v : b.vertices()) if (distance(b.vertex(v).point,point)<linearResolution()) vertex = v;
    FK_CHECK(vertex.valid());
    std::vector<EdgeId> edges;
    for (auto e : b.edges()) if (b.edgeStart(e)==vertex || b.edgeEnd(e)==vertex) edges.push_back(e);
    FK_CHECK(edges.size()==3);
    return edges;
}

void checkBall(const Body &out, const BodyHistory &history, VertexId vertex, int sides, double radius, bool convex) {
    const auto generated = history.generated(Kind::Face,Kind::Vertex,0,vertex.index);
    FK_CHECK(generated.size()==1);
    const auto &face = out.face(FaceId(generated.at(0)));
    FK_CHECK(face.surface->type()==SurfaceType::Sphere && face.sense==convex);
    const auto &sphere = dynamic_cast<const SphericalSurface &>(*face.surface);
    FK_CHECK_NEAR(sphere.radius(),radius,1.e-12);
    const auto fins = out.loopFins(face.loops.at(0));
    FK_CHECK(int(fins.size())==sides);
    for (auto fin : fins) {
        const auto &edge = out.edge(out.fin(fin).edge);
        FK_CHECK(edge.tolerance<=linearResolution());
        const auto other = out.otherFin(fin);
        const auto &patch = out.face(out.finFace(other));
        FK_CHECK(out.fin(fin).pcurve && out.fin(other).pcurve);
        for (double f : {0.,.1,.5,.9,1.}) {
            const double t = edge.range.lo+f*edge.range.length();
            const Vec3 point = edge.curve->point(t);
            const auto uv = out.fin(other).pcurve->point(t);
            const Vec3 radial = point-sphere.frame().origin();
            FK_CHECK_NEAR(norm(radial),radius,linearResolution());
            const Vec3 normal = (patch.sense ? 1. : -1.) * patch.surface->normal(uv.x(),uv.y());
            FK_CHECK(distance(normal,(convex ? 1. : -1.)*normalized(radial))<1.e-7);
        }
    }
}

void checkJunctionBody(const Body &out) {
    FK_CHECK(!out.isSheet() && out.shells().size()==1 && shellGenus(out,out.shells().front())==0);
    FK_CHECK(checkBody(out,{true,true}).empty());
    const auto restored = readBodyBinary(writeBodyBinary(out));
    FK_CHECK(checkBody(restored,{true,true}).empty());
    TessellationOptions options;
    options.threads = 2;
    options.deflection = .03;
    const auto mesh = tessellate(restored,options);
    FK_CHECK(mesh.failedFaces==0 && mesh.faces.size()==out.faces().size());
}

double sectionRadius(const Surface &s, double t) {
    const auto a = s.point(t,0.), b = s.point(t,.5), c = s.point(t,1.);
    return distance(a,b)*distance(b,c)*distance(a,c)/(2.*norm(cross(a-b,c-b)));
}
}

FK_TEST(BlendJunctionCorner) {
    for (bool curved : {false,true}) for (bool pocket : {false,true}) {
        const auto body = cornerFixture(curved,pocket);
        VertexId v;
        auto edges = starAt(body,{curved ? 16. : 0.,0,0},v);
        const auto original = writeBodyBinary(body);
        const double before = massProperties(body).volume;
        for (double r : {2.,1.}) for (double s : {r,.6}) {
            BlendProfileSpec profile;
            profile.paths = {{{edges[0]},{2.,2.}},{{edges[1]},{r,r}},{{edges[2]},{s,s}}};
            BodyHistory history;
            auto out = s==2. ? blendEdges(body,edges,2.,false,&history)
                             : blendProfileEdges(body,edges,2.,profile,false,&history);
            checkJunctionBody(out);
            checkBall(out,history,v,3,s,!pocket);
            const double volume = massProperties(out).volume;
            FK_CHECK(pocket ? volume>before : volume<before);
            if (!curved && s==2.) {
                const double change = (1.-kPi/4.)*4.*((pocket ? 55. : 60.)-6.)+8.*(1.-kPi/6.);
                FK_CHECK_NEAR(std::abs(volume-before),change,1.e-6);
            }
            if (s!=2.) {
                for (const auto &law : profile.paths) {
                    const auto e = law.edges[0];
                    const auto patch = history.generated(Kind::Face,Kind::Edge,0,e.index);
                    FK_CHECK(patch.size()==1);
                    const auto range = body.edge(e).range;
                    FK_CHECK_NEAR(sectionRadius(*out.face(FaceId(patch.at(0))).surface,.5*(range.lo+range.hi)),law.radii[0],1.e-8);
                }
                std::reverse(profile.paths.begin(),profile.paths.end());
                auto permuted = edges;
                std::reverse(permuted.begin(),permuted.end());
                FK_CHECK(writeBodyBinary(blendProfileEdges(body,permuted,2.,profile,true))==writeBodyBinary(out));
            }
        }
        FK_CHECK(writeBodyBinary(body)==original);
    }
}

FK_TEST(BlendJunctionMixed) {
    for (bool curved : {false,true}) for (auto op : {BooleanOperation::Subtract,BooleanOperation::Unite}) {
        const auto body = cornerFixture(curved,true,op);
        VertexId v;
        const auto edges = starAt(body,{curved ? 16. : 0.,0,15},v);
        for (double r : {.8,1.8}) for (int mode : {0,1,2}) {
            BlendProfileSpec profile;
            int horizontal = 0;
            for (auto e : edges) {
                const auto a = body.vertex(body.edgeStart(e)).point, b = body.vertex(body.edgeEnd(e)).point;
                const double value = a.z()!=b.z() ? 1. : (horizontal++==0 ? r : .5);
                if (mode==2) profile.paths.push_back({{e},{value,value+.15,value+.2},true,horizontal==1});
                else profile.paths.push_back({{e},{value,value}});
            }
            BodyHistory history;
            auto out = mode==0 ? blendEdges(body,edges,r,false,&history)
                             : blendProfileEdges(body,edges,2.,profile,false,&history);
            checkJunctionBody(out);
            const auto patches = history.generated(Kind::Face,Kind::Vertex,0,v.index);
            FK_CHECK(patches.size()==1);
            for (auto e : edges) FK_CHECK(history.generated(Kind::Face,Kind::Edge,0,e.index).size()==1);
            const auto &patch = out.face(FaceId(patches.at(0)));
            for (auto fin : out.loopFins(patch.loops.at(0))) {
                const auto mate = out.otherFin(fin);
                const auto &other = out.face(out.finFace(mate));
                const auto range = out.edge(out.fin(fin).edge).range;
                for (double f : {.1,.5,.9}) {
                    const auto t = range.lo+f*range.length();
                    const auto uv = out.fin(fin).pcurve->point(t), xy = out.fin(mate).pcurve->point(t);
                    const Vec3 a = patch.surface->normal(uv.x(),uv.y()), b = other.surface->normal(xy.x(),xy.y());
                    FK_CHECK(distance(a,patch.sense==other.sense ? b : -b)<1.e-7);
                }
            }
        }
    }
}

FK_TEST(BlendJunctionNetworks) {
    // Lente con due fianchi cilindrici oppure un fianco B-spline.
    // Una stessa pezza collega due calotte, con leggi anche invertite.
    for (bool spline : {false,true}) for (bool pocket : {false,true}) {
        const double alpha = std::asin(.6);
        std::vector<ProfileSegment> loop;
        if (spline)
            loop.push_back({std::make_shared<BSplineCurve<2>>(2,std::vector<double>{0,0,0,1,1,1},
                            std::vector<Vec2>{{-8,0},{0,-9},{8,0}}),{0,1}});
        else loop.push_back({std::make_shared<Circle<2>>(makeCircle({0,6},10)),{kPi+alpha,kTwoPi-alpha}});
        loop.push_back({std::make_shared<Circle<2>>(makeCircle({0,-6},10)),{alpha,kPi-alpha}});
        auto body = makeExtrusion(Frame3(),buildProfile(loop,1.e-8).regions.at(0),16);
        if (pocket) {
            const auto block = makeBox(Frame3({-14,-14,-5},{0,0,1},{1,0,0}),28,28,18);
            body = booleanOperation(block,body,BooleanOperation::Subtract);
        }
        BlendProfileSpec profile;
        std::vector<EdgeId> edges;
        std::map<int,std::vector<double>> radii;
        for (auto e : body.edges()) {
            auto a = body.edgeStart(e), b = body.edgeEnd(e);
            if (pocket && std::min(body.vertex(a).point.z(),body.vertex(b).point.z())!=0.) continue;
            const double r = .6+.35*(edges.size()%3);
            const bool reverse = edges.size()%2==0;
            edges.push_back(e);
            profile.paths.push_back({{e},{r,.9,1.9-r},true,reverse});
            radii[a.index].push_back(reverse ? 1.9-r : r);
            radii[b.index].push_back(reverse ? r : 1.9-r);
        }
        for (bool variable : {false,true}) {
            BodyHistory history;
            auto out = variable ? blendProfileEdges(body,edges,2.,profile,false,&history)
                                : blendEdges(body,edges,1.,false,&history);
            checkJunctionBody(out);
            int caps = 0;
            for (const auto &[id, values] : radii) if (values.size()==3) {
                ++caps;
                checkBall(out,history,VertexId(id),3,variable ? *std::min_element(values.begin(),values.end()) : 1.,!pocket);
            }
            FK_CHECK(caps==(pocket ? 2 : 4));
            if (variable) for (auto e : edges) {
                const auto patch = history.generated(Kind::Face,Kind::Edge,0,e.index);
                const auto path = blendPaths(body,{e}).at(0);
                const auto mid = blendPathPoint(body,path,.5);
                FK_CHECK_NEAR(sectionRadius(*out.face(FaceId(patch.at(0))).surface,mid.parameter),.9,1.e-8);
            }
        }
    }
}

FK_TEST(BlendJunctionValenceAndLimits) {
    for (int n : {4,6,9}) {
        const auto body = pyramid(n);
        BlendProfileSpec profile;
        for (auto e : body.edges()) {
            const double r = .6+.1*(e.index%3);
            profile.paths.push_back({{e},{r,r}});
        }
        BodyHistory history;
        auto out = blendProfileEdges(body,body.edges(),1.,profile,false,&history);
        checkBall(out,history,VertexId(0),n,.6,true);
        checkJunctionBody(out);
    }
    const auto body = cornerFixture(true,true);
    const auto original = writeBodyBinary(body);
    VertexId v;
    const auto edges = starAt(body,{16,0,0},v);
    BodyHistory history;
    (void)blendEdges(body,edges,1.,false,&history);
    FK_CHECK_THROWS(blendEdges(body,edges,17.,false,&history));
    FK_CHECK(history.operandCount()==0);

    // Nessuno dei due tagli, considerato isolatamente, supera lo spigolo
    // verticale. La loro combinazione ne invertirebbe il verso.
    const auto thin = makeBox(Frame3(),20,20,2);
    std::vector<EdgeId> picked;
    BlendProfileSpec profile;
    for (auto e : thin.edges()) {
        const auto atAxis = [](Vec3 p) { return p.x()==0. && p.y()==0.; };
        if (!atAxis(thin.vertex(thin.edgeStart(e)).point) && !atAxis(thin.vertex(thin.edgeEnd(e)).point)) continue;
        picked.push_back(e);
        const double r = 1.1+.1*picked.size();
        profile.paths.push_back({{e},{r,r}});
    }
    FK_CHECK(picked.size()==5);
    FK_CHECK_THROWS(blendProfileEdges(thin,picked,2.,profile,false,&history));
    FK_CHECK(history.operandCount()==0);
    CancellationScope cancelled(std::make_shared<std::atomic<bool>>(true));
    bool stopped = false;
    try { (void)blendEdges(body,edges,1.,false,&history); }
    catch (const OperationCancelled &) { stopped = true; }
    FK_CHECK(stopped && history.operandCount()==0);
    FK_CHECK(writeBodyBinary(body)==original);
}

FK_TEST(BlendJunctionPocketRimAndFloor) {
    // I vertici superiori sono misti. Quelli inferiori, tutti concavi,
    // condividono le generatrici e devono restare nello stesso passaggio.
    for (bool curved : {false,true}) for (bool floor : {false,true}) {
        const auto body = cornerFixture(curved,true);
        const auto before = writeBodyBinary(body);
        std::vector<EdgeId> edges;
        std::map<int,int> counts;
        BlendProfileSpec profile;
        for (auto e : body.edges()) {
            const auto v = body.edgeStart(e), w = body.edgeEnd(e);
            const auto a = body.vertex(v).point, b = body.vertex(w).point;
            if (std::min(a.z(),b.z())<0. || a.x()<0. || a.x()>20. || a.y()<0. || a.y()>20.) continue;
            if (!floor && std::max(a.z(),b.z())==0.) continue;
            edges.push_back(e);
            ++counts[v.index];
            ++counts[w.index];
            const double r = .6+.2*(e.index%4);
            profile.paths.push_back({{e},{r,r}});
        }
        const int n = curved ? 3 : 4;
        FK_CHECK(int(edges.size())==n*(floor ? 3 : 2));
        for (bool different : {false,true}) {
            BodyHistory history;
            auto out = different ? blendProfileEdges(body,edges,1.2,profile,false,&history)
                                 : blendEdges(body,edges,1.,false,&history);
            checkJunctionBody(out);
            FK_CHECK(int(out.faces().size()-body.faces().size())==n*(floor ? 5 : 3));
            for (auto e : edges) FK_CHECK(history.generated(Kind::Face,Kind::Edge,0,e.index).size()==1);
            for (const auto &[id,count] : counts) if (count==3) {
                const auto generated = history.generated(Kind::Face,Kind::Vertex,0,id);
                FK_CHECK(generated.size()==1);
                const bool bottom = body.vertex(VertexId(id)).point.z()==0.;
                FK_CHECK((out.face(FaceId(generated.at(0))).surface->type()==SurfaceType::Sphere)==bottom);
            }
        }
        FK_CHECK(writeBodyBinary(body)==before);
    }
}

FK_TEST(BlendJunctionThreeSpheres) {
    // Solo appoggi curvi. I tre archi uniscono gli stessi due vertici.
    const auto sphere = [](Vec3 center) { return makeSphere(Frame3(center,{0,0,1},{1,0,0}),15); };
    auto lens = booleanOperation(sphere({6,0,0}),sphere({-3,5,0}),BooleanOperation::Intersect);
    lens = booleanOperation(lens,sphere({-3,-5,0}),BooleanOperation::Intersect);
    const auto box = makeBox(Frame3({-20,-20,-20},{0,0,1},{1,0,0}),40,40,40);
    const auto hollow = booleanOperation(box,lens,BooleanOperation::Subtract);
    for (bool different : {false,true}) {
        double combined = 0.;
        for (bool pocket : {false,true}) {
            const auto &body = pocket ? hollow : lens;
            std::vector<EdgeId> edges;
            BlendProfileSpec profile;
            for (auto e : body.edges()) {
                const auto &edge = body.edge(e);
                const auto &support = *body.face(body.finFace(edge.forward)).surface;
                if (support.type()!=SurfaceType::Sphere) continue;
                // Stessa legge sui due corpi anche con indici riordinati.
                const auto p = edge.curve->point(.5*(edge.range.lo+edge.range.hi));
                const double r = p.x()>0. ? 1. : (p.y()>0. ? .8 : .6);
                edges.push_back(e);
                profile.paths.push_back({{e},{r,r}});
            }
            FK_CHECK(edges.size()==3);
            BodyHistory history;
            auto out = different ? blendProfileEdges(body,edges,1.,profile,false,&history)
                                 : blendEdges(body,edges,1.,false,&history);
            FK_CHECK(out.faces().size()==body.faces().size()+5);
            FK_CHECK(checkBody(out,{true,true}).empty());
            FK_CHECK(out.shells().size()==body.shells().size());
            for (auto v : {body.edgeStart(edges.front()),body.edgeEnd(edges.front())})
                checkBall(out,history,v,3,different ? .6 : 1.,!pocket);
            TessellationOptions options;
            options.threads = 2;
            options.deflection = .03;
            FK_CHECK(tessellate(out,options).failedFaces==0);
            combined += massProperties(out).volume;
        }
        FK_CHECK_NEAR(combined,64000.,1.e-6);
    }
}

FK_TEST(BlendJunctionSaddle) {
    for (int n : {4,6,8,10}) {
        auto body = pyramid(n,1.,true);
        auto edges = body.edges();
        edges.resize(n);
        BlendProfileSpec profile;
        for (auto e : edges) {
            double r = .22+.03*(e.index%3);
            profile.paths.push_back({{e},{r,.4,r+.1}});
        }
        BodyHistory history;
        for (bool variable : {false,true}) {
            auto positive = variable ? blendProfileEdges(body,edges,.5,profile,false,&history)
                                     : blendEdges(body,edges,.3,false,&history);
            checkJunctionBody(positive);
            const auto caps = history.generated(Kind::Face,Kind::Vertex,0,0);
            FK_CHECK(caps.size()==2*edges.size());
            for (auto id : caps) {
                const auto &face = positive.face(FaceId(id));
                for (auto fin : positive.loopFins(face.loops.front())) {
                    const auto mate = positive.otherFin(fin);
                    const auto &other = positive.face(positive.finFace(mate));
                    for (double t : {.1,.5,.9}) {
                        const auto uv = positive.fin(fin).pcurve->point(t), xy = positive.fin(mate).pcurve->point(t);
                        const Vec3 a = face.surface->normal(uv.x(),uv.y()), b = other.surface->normal(xy.x(),xy.y());
                        FK_CHECK(distance(a,face.sense==other.sense ? b : -b)<1.e-7);
                    }
                }
            }
            for (auto e : edges) {
                const auto f = history.generated(Kind::Face,Kind::Edge,0,e.index);
                const auto &surface = *positive.face(FaceId(f.at(0))).surface;
                const auto range = body.edge(e).range;
                FK_CHECK_NEAR(sectionRadius(surface,.5*(range.lo+range.hi)),variable ? .4 : .3,1.e-7);
            }
        }
        FK_CHECK_THROWS(blendEdges(body,edges,30.,false,&history));
        FK_CHECK(history.operandCount()==0);
        BlendProfileSpec constant;
        constant.saddleRunout = true;
        checkJunctionBody(blendProfileEdges(body,edges,.3,constant,true));
        profile.saddleRunout = true;
        auto out = blendProfileEdges(body, edges, .5, profile, false, &history);
        checkJunctionBody(out);
        FK_CHECK(out.faces().size()==body.faces().size()+edges.size());
        FK_CHECK(history.descendants(Kind::Vertex,0,0).size()==1);
        for (auto e : edges) {
            auto f = history.generated(Kind::Face,Kind::Edge,0,e.index);
            FK_CHECK(f.size()==1);
            const auto &s = *out.face(FaceId(f.at(0))).surface;
            const auto t = body.edge(e).range;
            FK_CHECK_NEAR(sectionRadius(s,.5*(t.lo+t.hi)),.4,1.e-7);
        }
    }
}

FK_TEST(BlendJunctionInterference) {
    for (double x : {.29,2.}) for (bool round : {false,true}) {
        const auto tool = round ? makeSphere(Frame3({x,x,8},{0,0,1},{1,0,0}),.15)
                                : makeBox(Frame3({x-.05,x-.05,8},{0,0,1},{1,0,0}),.1,.1,1.);
        const auto body = booleanOperation(makeBox(Frame3(),20,20,20),tool,BooleanOperation::Subtract);
        VertexId v;
        auto edges = starAt(body,{0,0,0},v);
        BodyHistory h;
        const auto bytes = writeBodyBinary(body);
        if (x<1.) {
            FK_CHECK_THROWS(blendEdges(body,edges,1.,false,&h));
            FK_CHECK(h.operandCount()==0);
            FK_CHECK(writeBodyBinary(body)==bytes);
        } else {
            auto out = blendEdges(body,edges,1.,false,&h);
            FK_CHECK(checkBody(out,{true,true}).empty());
        }
    }
}

namespace {
Body openCorner(bool curved) {
    auto b = cornerFixture(curved, true);
    VertexId v;
    auto es = starAt(b, {curved ? 16. : 0., 0, 15}, v);
    std::set<int> ids;
    for (auto e : es)
        for (auto fin : {b.edge(e).forward, b.edge(e).backward}) ids.insert(b.finFace(fin).index);
    detail::BlendModel model(b);
    model.sheet = true;
    const auto faces = model.faces;
    model.faces.clear();
    for (int id : ids) model.faces.push_back(faces.at(model.faceIndex.at(id)));
    return model.build();
}
Body inflectionLoft(bool solid, bool twice, double shift = 0.) {
    const auto section = [](double z, double lift) {
        LoftSection s;
        s.frame = Frame3({0, 0, z}, {0, 0, 1}, {1, 0, 0});
        std::vector<Vec2> p{{0, 0}, {5, lift}, {5, 6}, {-5, 6}, {-5, 0}, {0, 0}};
        for (int i = 0; i < 5; ++i) {
            auto a = p[i], b = p[i + 1];
            s.loop.segments.push_back({std::make_shared<Line<2>>(a, b - a), {0, distance(a, b)}});
        }
        return s;
    };
    std::vector<LoftSection> sections{section(0, -2. + shift), section(10, twice ? 2. : shift),
                                      section(20, twice ? -2. + shift : 2. + shift)};
    return solid ? loftSolid(sections) : loftSheet(sections);
}

Body starLoft(int n, bool curved, bool solid = false, double twist = 0., bool crossed = false) {
    LoftSection tip;
    tip.point = Vec3(0, 0, 20);
    const auto section = [n](double z, double scale, double angle = 0.) {
        LoftSection s;
        s.frame = Frame3({0, 0, z}, {0, 0, 1}, {1, 0, 0});
        const auto pt = [=](int i) {
            double a = kTwoPi * i / n + angle;
            return scale * (i % 2 ? 5. : 12.) * Vec2(std::cos(a), std::sin(a));
        };
        for (int i = 0; i < n; ++i) {
            auto a = pt(i), b = pt((i + 1) % n);
            s.loop.segments.push_back({std::make_shared<Line<2>>(a, b - a), {0, distance(a, b)}});
        }
        return s;
    };
    LoftOptions opts;
    opts.ruled = !curved;
    if (twist != 0.) {
        const std::vector<LoftSection> sections{section(0, 1.), section(6, .74, -twist), section(13, .39, twist), tip};
        if (crossed) {
            // Riproduce esplicitamente la vecchia cucitura punta-gola.
            // La corrispondenza manuale non va corretta a insaputa dell'utente.
            const double a = twist - kTwoPi / n;
            opts.correspondencePoints = {{{12, 0, 0}},
                                         {{12 * .74 * std::cos(twist), -12 * .74 * std::sin(twist), 6}},
                                         {{5 * .39 * std::cos(a), 5 * .39 * std::sin(a), 13}},
                                         {{0, 0, 20}}};
        }
        return solid ? loftSolid(sections, opts) : loftSheet(sections, opts);
    }
    if (curved) {
        const std::vector<LoftSection> sections{section(0, 1.), section(10, .54), tip};
        return solid ? loftSolid(sections, opts) : loftSheet(sections, opts);
    }
    return loftSheet({section(0, 1.), tip}, opts);
}
} // namespace

FK_TEST(BlendInflectionLoft) {
    for (bool solid : {false, true})
        for (bool twice : {false, true}) {
            const auto body = inflectionLoft(solid, twice, .5);
            const auto original = writeBodyBinary(body);
            std::vector<EdgeId> picked;
            for (auto id : body.edges()) {
                const auto a = body.vertex(body.edgeStart(id)).point, b = body.vertex(body.edgeEnd(id)).point;
                if (std::hypot(a.x(), a.y()) <= linearResolution() && std::hypot(b.x(), b.y()) <= linearResolution())
                    picked.push_back(id);
            }
            FK_CHECK(picked.size() == 1);
            const EdgeId id = picked.at(0);
            const auto &edge = body.edge(id);
            for (bool variable : {false, true}) {
                BodyHistory history;
                BlendProfileSpec profile;
                profile.radii = {.2, .3};
                profile.smooth = false;
                auto out = variable ? blendProfileEdges(body, picked, .3, profile, false, &history)
                                    : blendEdges(body, picked, .3, false, &history);
                auto generated = history.generated(Kind::Face, Kind::Edge, 0, id.index);
                FK_CHECK(generated.size() == (twice ? 3u : 2u));
                FK_CHECK(out.isSheet() == !solid);
                FK_CHECK(checkBody(out, {true, true}).empty());
                FK_CHECK(tessellate(readBodyBinary(writeBodyBinary(out)), {}).failedFaces == 0);
                std::vector<double> tips;
                for (int index : generated) {
                    const auto &s = *out.face(FaceId(index)).surface;
                    const auto range = s.uDomain();
                    const double t = .5 * (range.lo + range.hi);
                    const double fraction = arcLength(*edge.curve, {edge.range.lo, t}) / arcLength(*edge.curve, edge.range);
                    FK_CHECK_NEAR(sectionRadius(s, t), variable ? .2 + .1 * fraction : .3, 1.e-7);
                    for (double u : {range.lo, range.hi})
                        if (u > edge.range.lo && u < edge.range.hi) {
                            FK_CHECK(distance(s.point(u, 0.), edge.curve->point(u)) <= linearResolution());
                            FK_CHECK(distance(s.point(u, 1.), edge.curve->point(u)) <= linearResolution());
                            tips.push_back(u);
                        }
                }
                std::sort(tips.begin(), tips.end());
                FK_CHECK(tips.size() == (twice ? 4u : 2u));
                for (std::size_t k = 1; k < tips.size(); k += 2) FK_CHECK(tips[k] == tips[k - 1]);
                FK_CHECK(writeBodyBinary(body) == original);
            }
        }
}

FK_TEST(BlendOpposedCusp) {
    const std::vector<ProfileSegment> loop{{std::make_shared<Line<2>>(Vec2(0, 0), Vec2(1, 0)), {0, 5}},
                                           {std::make_shared<Line<2>>(Vec2(5, 0), Vec2(0, 1)), {0, 5}},
                                           {std::make_shared<Circle<2>>(makeCircle({0, 5}, 5)), {3 * kHalfPi, kTwoPi}}};
    const auto tip = makeExtrusion(Frame3(), buildProfile(loop, 1.e-8).regions.at(0), 10);
    for (bool pocket : {false, true}) {
        const auto body = pocket ? booleanOperation(makeBox(Frame3({-2, -2, -2}, {0, 0, 1}, {1, 0, 0}), 10, 10, 14), tip,
                                                    BooleanOperation::Subtract)
                                 : tip;
        const auto original = writeBodyBinary(body);
        std::vector<EdgeId> picked;
        for (auto id : body.edges()) {
            const auto &edge = body.edge(id);
            if (distance(edge.curve->point(.5 * (edge.range.lo + edge.range.hi)), Vec3{0, 0, 5}) < linearResolution())
                picked.push_back(id);
        }
        FK_CHECK(picked.size() == 1);
        for (bool variable : {false, true}) {
            BodyHistory history;
            BlendProfileSpec profile;
            profile.radii = {.5, .35};
            auto out = variable ? blendProfileEdges(body, picked, .5, profile, false, &history)
                                : blendEdges(body, picked, .5, false, &history);
            auto generated = history.generated(Kind::Face, Kind::Edge, 0, picked.at(0).index);
            FK_CHECK(generated.size() == 1);
            const auto &s = *out.face(FaceId(generated.at(0))).surface;
            const auto d = s.uDomain();
            const auto t = .5 * (d.lo + d.hi);
            const double r = variable ? .425 : .5;
            FK_CHECK_NEAR(sectionRadius(s, t), r, 1.e-7);
            // Il centro dista R dal piano e 5+R dall’asse del cilindro.
            const auto a = s.point(t, 0.), b = s.point(t, 1.);
            const auto flat = std::abs(a.y()) < std::abs(b.y()) ? a : b;
            FK_CHECK_NEAR(flat.y(), 0., linearResolution());
            FK_CHECK_NEAR(flat.x(), std::sqrt(20. * r), linearResolution());
            FK_CHECK(checkBody(out, {true, true}).empty());
            FK_CHECK(tessellate(readBodyBinary(writeBodyBinary(out)), {}).failedFaces == 0);
        }
        BodyHistory history;
        FK_CHECK_THROWS(blendEdges(body, picked, 2., false, &history));
        FK_CHECK(history.operandCount() == 0);
        FK_CHECK(writeBodyBinary(body) == original);
    }
}

FK_TEST(BlendTwistedTerminalTrim) {
    for (bool solid : {false, true}) {
        const auto body = inflectionLoft(solid, true);
        std::vector<EdgeId> picked;
        for (auto id : body.edges()) {
            const auto a = body.vertex(body.edgeStart(id)).point, b = body.vertex(body.edgeEnd(id)).point;
            if (std::hypot(a.x(), a.y()) <= linearResolution() && std::hypot(b.x(), b.y()) <= linearResolution())
                picked.push_back(id);
        }
        FK_CHECK(picked.size() == 1);
        for (double r : {.4, .5}) {
            auto out = blendEdges(body, picked, r, false);
            FK_CHECK(out.faces().size() == body.faces().size() + 3);
            FK_CHECK(checkBody(out, {true, true}).empty());
            FK_CHECK(tessellate(out, {}).failedFaces == 0);
            for (auto v : out.vertices()) {
                const double z = out.vertex(v).point.z();
                FK_CHECK(z >= -linearResolution() && z <= 20. + linearResolution());
            }
        }
    }
}

FK_TEST(BlendTwistedStarSolid) {
    // Il cambio di segno della torsione supera metà del passo angolare.
    for (double twist : {-.2, .2}) {
        const auto body = starLoft(8, true, true, twist);
        std::vector<EdgeId> picked;
        for (auto e : body.edges())
            if (body.vertex(body.edgeStart(e)).point.z() > 19. || body.vertex(body.edgeEnd(e)).point.z() > 19.) picked.push_back(e);
        FK_CHECK(picked.size() == 8);
        const auto bytes = writeBodyBinary(body);
        BodyHistory history;
        auto out = blendEdges(body, picked, .3, false, &history);
        FK_CHECK(!out.isSheet() && out.faces().size() == 33);
        FK_CHECK(checkBody(out, {true, true}).empty());
        FK_CHECK(tessellate(readBodyBinary(writeBodyBinary(out)), {}).failedFaces == 0);
        FK_CHECK(writeBodyBinary(body) == bytes);
    }
}

FK_TEST(BlendTwelveBranchProjection) {
    const auto body = starLoft(12, true, false, .24);
    std::vector<EdgeId> picked;
    for (auto e : body.edges())
        if (!body.isLaminar(e)) picked.push_back(e);
    FK_CHECK(picked.size() == 12);
    auto out = blendEdges(body, picked, .3, false);
    FK_CHECK(out.isSheet() && out.faces().size() == 48);
    FK_CHECK(checkBody(out, {true, true}).empty());
    FK_CHECK(tessellate(readBodyBinary(writeBodyBinary(out)), {}).failedFaces == 0);
}

FK_TEST(BlendOppositeNormals) {
    const auto body = starLoft(8, true, false, .2, true);
    const auto original = writeBodyBinary(body);
    std::vector<EdgeId> picked;
    for (auto e : body.edges())
        if (!body.isLaminar(e)) picked.push_back(e);
    FK_CHECK(picked.size() == 8);
    BodyHistory history;
    bool folded = false;
    try {
        blendEdges(body, picked, .3, false, &history);
    } catch (const std::domain_error &error) {
        folded = std::string(error.what()).find("normali contrapposte") != std::string::npos;
    }
    FK_CHECK(folded);
    FK_CHECK(history.operandCount() == 0);
    FK_CHECK(writeBodyBinary(body) == original);
}

FK_TEST(BlendJunctionOpenMixed) {
    for (int n : {3, 6, 8})
        for (int shape : {0, 1, 2}) {
            if (shape == 2 && n == 3) continue;
            const bool curved = shape != 0;
            const auto sheet = n == 3 ? openCorner(curved) : starLoft(n, curved, false, shape == 2 ? .2 : 0.);
            const auto original = writeBodyBinary(sheet);
            std::vector<EdgeId> picked;
            for (auto e : sheet.edges())
                if (!sheet.isLaminar(e)) picked.push_back(e);
            FK_CHECK(int(picked.size()) == n);
            FK_CHECK(hasBlendZeroVertex(sheet, picked) == (n >= 4));
            for (int mode : {0, 1, 2}) {
                if (n == 3 && mode == 1) continue;
                BlendProfileSpec profile;
                profile.saddleRunout = mode == 1;
                if (mode == 2)
                    for (auto e : picked) profile.paths.push_back({{e}, {.2, .3, .25}});
                BodyHistory history;
                auto out = mode ? blendProfileEdges(sheet, picked, .3, profile, false, &history)
                                : blendEdges(sheet, picked, .3, false, &history);
                FK_CHECK(out.isSheet() && out.shells().size() == 1);
                FK_CHECK(int(out.faces().size()) == (n == 3 ? 7 : n * (mode == 1 ? 2 : 4)));
                FK_CHECK(checkBody(out, {true, true}).empty());
                FK_CHECK(tessellate(readBodyBinary(writeBodyBinary(out)), {}).failedFaces == 0);
                for (auto e : out.edges())
                    if (!out.isLaminar(e)) {
                        const auto &edge = out.edge(e);
                        for (double f : {.05, .25, .5, .75, .95}) {
                            const double t = edge.range.lo + f * edge.range.length();
                            const auto normal = [&](FinId fin) {
                                auto &face = out.face(out.finFace(fin));
                                const auto uv = out.fin(fin).pcurve->point(t);
                                FK_CHECK(distance(edge.curve->point(t), face.surface->point(uv.x(), uv.y())) <= linearResolution());
                                return (face.sense ? 1. : -1.) * face.surface->normal(uv.x(), uv.y());
                            };
                            FK_CHECK(distance(normal(edge.forward), normal(edge.backward)) < 1.e-7);
                        }
                    }
            }
            FK_CHECK(writeBodyBinary(sheet) == original);
        }
}

FK_TEST(BlendJunctionUniformZero) {
    const auto solid = pyramid(6);
    auto edges = solid.edges();
    edges.resize(6);
    FK_CHECK(hasBlendZeroVertex(solid, edges));
    auto partial = edges;
    partial.pop_back();
    FK_CHECK(!hasBlendZeroVertex(solid, partial));
    for (bool table : {false, true}) {
        BlendProfileSpec spec;
        spec.saddleRunout = true;
        if (table)
            for (auto e : edges) spec.paths.push_back({{e}, {1., 1.}});
        BodyHistory history;
        auto out = blendProfileEdges(solid, edges, 1., spec, true, &history);
        checkJunctionBody(out);
        FK_CHECK(out.faces().size() == 13);
        const auto apex = history.descendants(Kind::Vertex, 0, 0);
        FK_CHECK(apex.size() == 1);
        FK_CHECK(distance(out.vertex(VertexId(apex.at(0))).point, solid.vertex(VertexId(0)).point) <= linearResolution());
    }
}

FK_TEST(BlendJunctionTrimmedCavity) {
    // Calotta R1 centrata in (1,1,1). Il piano x=.51 taglia la
    // cavità R.1 lontano dalla zona di contatto, senza tagliare R1.
    for (double d : {.899, .900, .901}) {
        const double x = 1. - d / std::sqrt(3.);
        const auto sphere = makeSphere(Frame3({x, x, x}, {0, 0, 1}, {1, 0, 0}), .1);
        const auto tool = booleanOperation(sphere, makeBox(Frame3(), .51, 20, 20), BooleanOperation::Intersect);
        const auto body = booleanOperation(makeBox(Frame3(), 20, 20, 20), tool, BooleanOperation::Subtract);
        const auto original = writeBodyBinary(body);
        VertexId v;
        const auto edges = starAt(body, {0, 0, 0}, v);
        BodyHistory history;
        if (d >= .9) {
            FK_CHECK_THROWS(blendEdges(body, edges, 1., false, &history));
            FK_CHECK(history.operandCount() == 0);
        } else {
            const auto out = blendEdges(body, edges, 1., false, &history);
            FK_CHECK(out.shells().size() == 2 && checkBody(out, {true, true}).empty());
        }
        FK_CHECK(writeBodyBinary(body) == original);
    }
}

FK_TEST(BlendJunctionBuriedCavities) {
    for (double x : {.1, .29, .36})
        for (bool torus : {false, true}) {
            const Frame3 frame({x, x, 8}, {0, 0, 1}, {1, 0, 0});
            const auto tool = torus ? makeTorus(frame, .072, .012) : makeSphere(frame, .03);
            const auto body = booleanOperation(makeBox(Frame3(), 20, 20, 20), tool, BooleanOperation::Subtract);
            VertexId v;
            const auto edges = starAt(body, {0, 0, 0}, v);
            BodyHistory history;
            const auto original = writeBodyBinary(body);
            if (x < .3) {
                FK_CHECK_THROWS(blendEdges(body, edges, 1., false, &history));
                FK_CHECK(history.operandCount() == 0);
            } else {
                const auto out = blendEdges(body, edges, 1., false, &history);
                FK_CHECK(out.shells().size() == 2 && checkBody(out, {true, true}).empty());
            }
            FK_CHECK(writeBodyBinary(body) == original);
        }
}

FK_TEST(BlendJunctionHollowStar) {
    for (bool mixed : {false, true}) {
        auto tool = mixed ? starLoft(6, true, true) : pyramid(6);
        auto body =
            booleanOperation(makeBox(Frame3({-20, -20, -5}, {0, 0, 1}, {1, 0, 0}), 40, 40, 30), tool, BooleanOperation::Subtract);
        std::vector<EdgeId> picked;
        for (auto e : body.edges())
            for (auto v : {body.edgeStart(e), body.edgeEnd(e)})
                if (distance(body.vertex(v).point, {0, 0, 20}) <= linearResolution()) picked.push_back(e);
        FK_CHECK(picked.size() == 6 && hasBlendZeroVertex(body, picked));
        for (bool zero : {false, true}) {
            BlendProfileSpec profile;
            profile.saddleRunout = zero;
            auto out = blendProfileEdges(body, picked, .3, profile, true);
            FK_CHECK(int(out.faces().size()) == (zero ? 19 : (mixed ? 31 : 20)));
            FK_CHECK(out.shells().size() == 2 && checkBody(out, {true, true}).empty());
            FK_CHECK(tessellate(out, {}).failedFaces == 0);
        }
    }
}


FK_TEST(BlendCrossingSheets) {
    auto a = makePlaneSheet(Frame3(), 10), b = makePlaneSheet(Frame3({0, 0, 0}, {0, -1, 0}, {1, 0, 0}), 10);
    const auto src = sewSheets({&a, &b}, linearResolution(), false).body;
    auto x = src.faces()[0], y = src.faces()[1];
    BodyHistory h;
    for (double i : {-5., 5.})
        for (double j : {-5., 5.}) {
            auto r = blendCrossingSheets(src, x, {0, i, 0}, y, {0, 0, j}, 1., &h);
            FK_CHECK(r.faces().size() == 3 && r.shells().size() == 1);
            FK_CHECK(checkBody(r, {true, true}).empty() && tessellate(r, {}).failedFaces == 0);
            for (auto v : r.vertices()) {
                auto p = r.vertex(v).point;
                FK_CHECK(i * p.y() >= -linearResolution() && j * p.z() >= -linearResolution());
            }
            int generated = 0;
            for (auto f : r.faces())
                if (h.origins(EntityKind::Face, f.index).size() == 2) ++generated;
            FK_CHECK(generated == 1);
        }
    FK_CHECK_THROWS(blendCrossingSheets(src, x, {0, 0, 0}, y, {0, 0, 5}, 1., &h));
    FK_CHECK(h.operandCount() == 0);
    FK_CHECK_THROWS(blendCrossingSheets(src, x, {0, 5, 0}, y, {0, 0, 5}, 20.));
    FK_CHECK_THROWS(blendCrossingSheets(src, x, {0, 5, 0}, y, {0, 0, 5}, 0.));
}

FK_TEST(BlendCrossingSpline) {
    ProfileLoop chain;
    chain.segments = {{std::make_shared<BSplineCurve<2>>(2, std::vector<double>{0, 0, 0, 1, 1, 1},
                                                         std::vector<Vec2>{{-10., 0.}, {0., 4.}, {10., 0.}}),
                       {0, 1}}};
    auto a = makeSheetExtrusion(Frame3({0, 0, -10}, {0, 0, 1}, {1, 0, 0}), {chain}, 20);
    auto b = makePlaneSheet(Frame3({0, 0, 0}, {1, 0, 0}, {0, 1, 0}), 10);
    auto c = makePlaneSheet(Frame3({0, 0, 30}, {0, 0, 1}, {1, 0, 0}), 10);
    auto src = Body::collect({&a, &b, &c});
    for (double i : {-5., 5.})
        for (double j : {-5., 5.}) {
            BodyHistory h;
            auto r = blendCrossingSheets(src, src.faces()[0], {i, 1.5, 0}, src.faces()[1], {0, j, 0}, 1., &h);
            FK_CHECK(r.faces().size() == 4 && r.shells().size() == 2);
            FK_CHECK(!h.deleted(EntityKind::Face, 0, src.faces()[2].index));
            FK_CHECK(checkBody(r, {true, true}).empty() && tessellate(r, {}).failedFaces == 0);
        }
    FK_CHECK_THROWS(blendCrossingSheets(src, src.faces()[0], {5, 1.5, 0}, src.faces()[2], {0, 0, 30}, 1.));
}

FK_TEST(BlendCrossingThreeCuts) {
    ProfileLoop wave;
    wave.segments = {{std::make_shared<BSplineCurve<2>>(3, std::vector<double>{0, 0, 0, 0, 1, 1, 1, 1},
                                                        std::vector<Vec2>{{-10., -3.}, {-3., 8.}, {3., -8.}, {10., 3.}}),
                      {0, 1}}};
    const auto a = makeSheetExtrusion(Frame3({0, 0, -10}, {0, 0, 1}, {1, 0, 0}), {wave}, 20);
    const auto b = makePlaneSheet(Frame3({0, 0, 0}, {0, 1, 0}, {1, 0, 0}), 10);
    const auto src = Body::collect({&a, &b});
    const auto x = src.faces()[0], y = src.faces()[1];
    for (double sign : {-1., 1.}) {
        const auto pick = projectPoint(*src.face(x).surface, {3 * sign, -sign, 0}).point;
        const auto result = blendCrossingSheets(src, x, pick, y, {3 * sign, 0, 0}, .15);
        FK_CHECK(result.faces().size() == 4 && result.shells().size() == 1);
        FK_CHECK(checkBody(result, {true, true}).empty() && tessellate(result, {}).failedFaces == 0);
        for (auto v : result.vertices()) FK_CHECK(sign * result.vertex(v).point.x() > 0);
        FK_CHECK_THROWS(blendCrossingSheets(src, x, pick, y, {-8 * sign, 0, 0}, .15));
    }
}

FK_TEST(BlendCrossingFoldedSheet) {
    for (bool curved : {false, true})
        for (bool tee : {false, true}) {
            ProfileLoop chain;
            auto add = [&](Vec2 a, Vec2 b) {
                chain.segments.push_back({std::make_shared<Line<2>>(a, b - a), {0, distance(a, b)}});
            };
            if (curved)
                chain.segments.push_back({std::make_shared<BSplineCurve<2>>(2, std::vector<double>{0, 0, 0, 1, 1, 1},
                                                                            std::vector<Vec2>{{-10., 0.}, {0., 4.}, {10., 0.}}),
                                          {0, 1}});
            else
                add({-10, 0}, {10, 0});
            add({10, 0}, {10, 10});
            add({10, 10}, {0, 10});
            add({0, 10}, {0, tee ? (curved ? 2. : 0.) : -10.});
            const auto s = makeSheetExtrusion(Frame3(), {chain}, 20);
            const auto original = writeBodyBinary(s);
            const auto a = s.faces()[0], b = s.faces()[3];
            FK_CHECK(s.shells().size() == 1);
            BodyHistory h;
            auto r = blendCrossingSheets(s, a, {5, curved ? 1.5 : 0., 10}, b, {0, 5, 10}, 1., &h);
            FK_CHECK(r.faces().size() == 5 && r.shells().size() == 1);
            FK_CHECK(checkBody(r, {true, true}).empty() && tessellate(r, {}).failedFaces == 0);
            for (auto f : s.faces()) FK_CHECK(!h.deleted(EntityKind::Face, 0, f.index));
            int shared = 0;
            for (auto edge : r.edges())
                if (!r.isLaminar(edge)) ++shared;
            FK_CHECK(shared == 5);
            FK_CHECK_THROWS(blendCrossingSheets(s, a, {-5, curved ? 1.5 : 0., 10}, b, {0, 5, 10}, 1., &h));
            FK_CHECK(h.operandCount() == 0);
            FK_CHECK(writeBodyBinary(s) == original);
        }
}

FK_TEST(BlendCrossingTee) {
    const auto a = makePlaneSheet(Frame3(), 10), b = makePlaneSheet(Frame3({0, 0, 10}, {0, -1, 0}, {1, 0, 0}), 10);
    const auto src = sewSheets({&a, &b}, linearResolution(), false).body;
    for (double i : {-5., 5.})
        for (bool rev : {false, true}) {
            auto x = src.faces()[0], y = src.faces()[1];
            Vec3 q{0, i, 0}, p{0, 0, 5};
            if (rev) {
                std::swap(x, y);
                std::swap(p, q);
            }
            auto r = blendCrossingSheets(src, x, q, y, p, 1.);
            FK_CHECK(r.faces().size() == 3 && r.shells().size() == 1);
            FK_CHECK(checkBody(r, {true, true}).empty() && tessellate(r, {}).failedFaces == 0);
            for (auto v : r.vertices()) {
                auto point = r.vertex(v).point;
                FK_CHECK(i * point.y() >= -linearResolution() && point.z() >= -linearResolution());
            }
        }
    FK_CHECK_THROWS(blendCrossingSheets(src, src.faces()[0], {0, 0, 0}, src.faces()[1], {0, 5, 0}, 1.));
}

FK_TEST(BlendCrossingSingleFace) {
    for (bool refine : {false, true}) {
        BSplineCurve<2> arc(3, {0, 0, 0, 0, 1, 1, 1, 1}, {{12, -12}, {-4, 52. / 3}, {-4, -52. / 3}, {12, 12}});
        if (refine) arc = arc.insertKnot(.34).insertKnot(.65);
        ProfileLoop chain;
        chain.segments = {{std::make_shared<BSplineCurve<2>>(arc), {0, 1}}};
        const auto src = makeSheetExtrusion(Frame3(), {chain}, 20);
        auto f = src.faces()[0];
        const auto pick = [&](double t) {
            const auto p = arc.point(t);
            return Vec3(p.x(), p.y(), 10);
        };
        BodyHistory h;
        auto out = blendCrossingSheets(src, f, pick(refine ? .9 : .1), f, pick(refine ? .1 : .9), 1., &h);
        FK_CHECK(out.faces().size() == 3 && out.shells().size() == 1);
        FK_CHECK(checkBody(out, {true, true}).empty() && tessellate(out, {}).failedFaces == 0);
        for (auto v : out.vertices()) FK_CHECK(out.vertex(v).point.x() >= 3. - linearResolution());
        for (auto face : out.faces()) FK_CHECK(!h.origins(EntityKind::Face, face.index).empty());
        for (double t : {.1, .25, .5, .75}) FK_CHECK_THROWS(blendCrossingSheets(src, f, pick(.1), f, pick(t), 1., &h));
        FK_CHECK(h.operandCount() == 0);
    }
}

FK_TEST(BlendCrossingRebuiltStrips) {
    auto line = [](Vec2 a, Vec2 b) { return ProfileSegment{std::make_shared<Line<2>>(a, b - a), {0, distance(a, b)}}; };
    auto make = [&](Vec2 a, Vec2 b) {
        ProfileLoop l;
        l.segments = {line(a, b)};
        return makeSheetExtrusion(Frame3(), {l}, 20);
    };
    auto a = make({-10, 0}, {2, 0}), c = make({-4, 0}, {12, 0}), b = make({0, 12}, {0, -10});
    const auto overlap = sewSheets({&a, &b, &c}, linearResolution(), false).body;
    ProfileLoop chain;
    chain.segments = {line({-10, 0}, {1, 0}), line({1, 0}, {12, 0}), line({12, 0}, {12, 12}), line({12, 12}, {0, 12}),
                      line({0, 12}, {0, -10})};
    const auto folded = makeSheetExtrusion(Frame3(), {chain}, 20);
    for (bool fold : {false, true}) {
        const Body &src = fold ? folded : overlap;
        const auto original = writeBodyBinary(src);
        FaceId x = src.faces()[0], y = src.faces()[fold ? 4 : 1];
        Vec3 px{.5, 0, 10}, py{0, 6, 10};
        for (int order = 0; order < 2; ++order) {
            BodyHistory h;
            auto out = blendCrossingSheets(src, x, px, y, py, 3., &h);
            FK_CHECK(out.faces().size() == (fold ? 5 : 3) && out.shells().size() == 1);
            FK_CHECK(checkBody(out, {true, true}).empty() && tessellate(out, {}).failedFaces == 0);
            for (auto f : src.faces()) FK_CHECK(!h.deleted(EntityKind::Face, 0, f.index));
            bool end = false;
            for (auto v : out.vertices())
                if (std::abs(out.vertex(v).point.x() - 12) < linearResolution()) end = true;
            FK_CHECK(end);
            FK_CHECK_THROWS(blendCrossingSheets(src, x, px, y, py, 30., &h));
            FK_CHECK(h.operandCount() == 0);
            std::swap(x, y);
            std::swap(px, py);
        }
        FK_CHECK(writeBodyBinary(src) == original);
    }
}

namespace {
std::shared_ptr<BSplineCurve<2>> loopsCurve(int n) {
    std::vector<Vec2> poles{{0, -12}};
    std::vector<double> knots(4, 0.);
    for (int i = 0; i < n; ++i) {
        double dx = i % 2 ? 16. : -16., dy = i * 24.;
        poles.insert(poles.end(), {{dx, dy + 52. / 3}, {dx, dy - 52. / 3}, {0, dy + 12}});
        knots.insert(knots.end(), 3, i + 1.);
    }
    knots.push_back(n);
    return std::make_shared<BSplineCurve<2>>(3, knots, poles);
}
Body splineRectangle(const SurfacePtr &surface, Interval u, Interval v) {
    std::vector<Vec3> vertices{surface->point(u.lo, v.lo), surface->point(u.hi, v.lo), surface->point(u.hi, v.hi),
                               surface->point(u.lo, v.hi)};
    std::vector<Body::BuildEdge> edges{{0, 1, surface->vIso(v.lo), u},
                                       {1, 2, surface->uIso(u.hi), v},
                                       {3, 2, surface->vIso(v.hi), u},
                                       {0, 3, surface->uIso(u.lo), v}};
    auto horizontal = [](double t) { return std::make_shared<Line<2>>(Vec2(0, t), Vec2(1, 0)); };
    auto vertical = [](double t) { return std::make_shared<Line<2>>(Vec2(t, 0), Vec2(0, 1)); };
    return Body::buildSheet(
        vertices, edges,
        {{surface,
          true,
          {{{0, true, horizontal(v.lo)}, {1, true, vertical(u.hi)}, {2, false, horizontal(v.hi)}, {3, false, vertical(u.lo)}}}}});
}
SurfacePtr curvedSupport(double rise) {
    std::vector<Vec3> poles;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 5; j++) poles.push_back({10. * (i - 1), (i == 1 ? 3. : 0.) + (j == 2 ? rise : 0.), 5. * (j - 2)});
    return std::make_shared<BSplineSurface>(2, 4, std::vector<double>{0, 0, 0, 1, 1, 1},
                                            std::vector<double>{0, 0, 0, 0, 0, 1, 1, 1, 1, 1}, 3, 5, poles);
}
}
FK_TEST(BlendCrossingMultipleLoops) {
    for (int n : {2, 8}) {
        auto c = loopsCurve(n);
        ProfileLoop chain;
        chain.segments = {{c, c->domain()}};
        auto s = makeSheetExtrusion(Frame3(), {chain}, 20);
        auto f = s.faces().front();
        auto pick = [&](double t) {
            auto p = c->point(t);
            return Vec3(p.x(), p.y(), 10);
        };
        BodyHistory h;
        auto original = writeBodyBinary(s);
        const auto mesh = tessellate(s, {});
        FK_CHECK(mesh.failedFaces == 0 && mesh.faces.size() == 1);
        for (int i = 0; i < n; ++i) {
            const auto peak = pick(i + .5);
            bool visible = false;
            for (const auto &point : mesh.faces.front().points)
                if (std::abs(point.x() - peak.x()) < .02 && std::abs(point.y() - peak.y()) < .1) visible = true;
            FK_CHECK(visible);
        }
        auto b = blendCrossingSheets(s, f, pick(n - .1), f, pick(.1), 1., &h);
        FK_CHECK(b.faces().size() == size_t(2 * n + 1) && b.shells().size() == 1);
        FK_CHECK(checkBody(b, {true, true}).empty() && tessellate(b, {}).failedFaces == 0);
        for (auto r : b.faces()) FK_CHECK(!h.origins(EntityKind::Face, r.index).empty());
        FK_CHECK_THROWS(blendCrossingSheets(s, f, pick(.1), f, pick(1.1), 1., &h));
        FK_CHECK(h.operandCount() == 0);
        FK_CHECK(writeBodyBinary(s) == original);
    }
}
FK_TEST(BlendCrossingCurvedStrips) {
    for (int mode : {1, 2, 3}) {
        auto surf = curvedSupport(1.5);
        auto a = splineRectangle(surf, {0, .55}, {0, 1}), c = splineRectangle(surf, {mode == 1 ? .25 : .55, 1}, {0, 1}),
             b = makePlaneSheet(Frame3({0, 0, 0}, {1, 0, 0}, {0, 1, 0}), 10);
        if (mode == 3) {
            auto halves = splitPatch(static_cast<const BSplineSurface &>(*surf), true);
            a = splineRectangle(std::make_shared<BSplineSurface>(halves.first), halves.first.uDomain(), {0, 1});
            c = splineRectangle(std::make_shared<BSplineSurface>(halves.second), halves.second.uDomain(), {0, 1});
            b = makePlaneSheet(Frame3({-1, 0, 0}, {1, 0, 0}, {0, 1, 0}), 10);
        }
        auto src = sewSheets({&a, &b, &c}, linearResolution(), false).body;
        auto original = writeBodyBinary(src);
        BodyHistory history;
        auto out = blendCrossingSheets(src, src.faces()[0], surf->point(mode == 3 ? .475 : .525, .5), src.faces()[1],
                                       {mode == 3 ? -1. : 0., 7, 0}, 2., &history);
        FK_CHECK(out.faces().size() == 3 && out.shells().size() == 1);
        FK_CHECK(checkBody(out, {true, true}).empty() && tessellate(out, {}).failedFaces == 0);
        for (auto f : src.faces()) FK_CHECK(!history.deleted(EntityKind::Face, 0, f.index));
        FK_CHECK(writeBodyBinary(src) == original);
    }
}

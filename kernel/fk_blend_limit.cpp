#include "fk_blend_convex.h"
#include "fk_body_check.h"
#include "fk_cancel.h"
#include "fk_pcurve.h"
#include "fk_revolve.h"
#include <algorithm>
#include <set>

namespace ForgeCad::Kernel::detail {
namespace {
using Links = std::vector<HistoryLink>;
using Planes = std::map<int,HalfSpace>;

Links contacts(const Planes &planes, Vec3 point, double tol) {
    Links result;
    for (const auto &[id,h] : planes)
        if (std::abs(dot(h.normal,point)-h.offset)<=tol)
            result.push_back({0,EntityKind::Face,id,HistoryRelation::Generated});
    return result;
}

// Un nucleo puntiforme non deve avere direzioni ammissibili. Per un
// segmento si esegue la stessa prova nella sezione normale all'asse.
// Basta escludere i raggi estremi del cono dei vincoli attivi.
void checkCollapse(const Planes &planes, const Links &active, const Vec3 *axis) {
    const auto test = [&](Vec3 ray) {
        if (norm(ray)<=angularResolution()) return;
        const auto d = normalized(ray);
        bool plus = true, minus = true;
        for (const auto &link : active) {
            const double rate = dot(d,planes.at(link.index).normal);
            if (rate>angularResolution()) plus = false;
            if (rate< -angularResolution()) minus = false;
        }
        if (plus || minus) throw std::domain_error("raccordo: collasso del nucleo non risolto");
    };
    if (active.size()<(axis ? 3u : 4u)) throw std::domain_error("raccordo: appoggi insufficienti al limite");
    for (const auto &a : active) {
        cancellationPoint();
        const auto n = planes.at(a.index).normal;
        if (axis) test(cross(n,*axis));
        else for (const auto &b : active)
            if (a.index<b.index) test(cross(n,planes.at(b.index).normal));
    }
}

Body capsule(Vec3 a, Vec3 b, double radius, std::vector<Links> &parents, const Planes &planes, Vec3 origin, double tol) {
    const Vec3 d = normalized(b-a);
    const double length = distance(a,b);
    const auto middle = contacts(planes,.5*(a+b),tol);
    checkCollapse(planes,middle,&d);
    const Frame3 frame(origin+a,d,std::abs(d.x())<.8 ? Vec3{1,0,0} : Vec3{0,1,0});
    ProfileRegion profile;
    profile.outer.segments = {
        {std::make_shared<Circle<2>>(makeCircle({0,0},radius)),{-kHalfPi,0},0},
        {std::make_shared<Line<2>>(Vec2{radius,0},Vec2{0,1}),{0,length},1},
        {std::make_shared<Circle<2>>(makeCircle({0,length},radius)),{0,kHalfPi},2},
        {std::make_shared<Line<2>>(Vec2{0,length+radius},Vec2{0,-1}),{0,length+2*radius},3}
    };
    RevolutionProvenance provenance;
    auto out = makeRevolution(frame,profile,kTwoPi,&provenance);
    parents.resize(out.faces().size());
    for (const auto &link : provenance.faces)
        parents.at(link.face.index) = link.source==1 ? middle : contacts(planes,link.source==0 ? a : b,tol);
    return out;
}

// Somma di un poligono convesso piano e una sfera: due facce piane,
// un semicilindro per lato e un fuso sferico per vertice.
Body roundedPlate(std::vector<Vec3> &points, double radius, std::vector<Links> &parents,
                  const Planes &planes, Vec3 origin, double tol) {
    Vec3 center;
    for (auto p : points) center += p;
    const int n = int(points.size());
    center /= double(n);
    const auto bases = contacts(planes,center,tol);
    if (bases.size()!=2) throw std::domain_error("raccordo: nucleo non planare");
    const auto z = planes.at(bases[0].index).normal;
    if (norm(z+planes.at(bases[1].index).normal)>angularResolution())
        throw std::domain_error("raccordo: piani limite non opposti");
    const auto x = normalized(points[0]-center), y = cross(z,x);
    const auto angle = [&](Vec3 p) { return std::atan2(dot(p-center,y),dot(p-center,x)); };
    std::sort(points.begin(),points.end(),[&](Vec3 a, Vec3 b) { return angle(a)<angle(b); });
    std::vector<Vec3> vertices;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::vector<Body::BuildFin> top, bottom;
    for (int i=0; i<n; ++i) {
        cancellationPoint();
        const int j = (i+1)%n, k = (i+n-1)%n;
        const Vec3 p = origin+points[i], delta = points[j]-points[i];
        const Vec3 d = normalized(delta), side = cross(d,z);
        const Vec3 previous = cross(normalized(points[i]-points[k]),z);
        if (std::abs(dot(z,points[i]-center))>tol || dot(cross(previous,side),z)<=angularResolution())
            throw std::domain_error("raccordo: poligono limite degenere");
        vertices.push_back(p+radius*z);
        vertices.push_back(p-radius*z);
        for (int s : {0,1})
            edges.push_back({2*i+s,2*j+s,std::make_shared<Line<3>>(vertices[2*i+s],d),{0,norm(delta)}});
        edges.push_back({2*i,2*i+1,std::make_shared<Circle<3>>(p,z,side,radius),{0,kPi}});
        edges.push_back({2*j,2*j+1,std::make_shared<Circle<3>>(origin+points[j],z,side,radius),{0,kPi}});
        top.push_back({4*i,true,{}});
        bottom.push_back({4*i+1,false,{}});
        faces.push_back({std::make_shared<CylindricalSurface>(Frame3(p,d,z),radius),true,
                         {{{4*i+2,true,{}},{4*i+1,true,{}},{4*i+3,false,{}},{4*i,false,{}}}}});
        parents.push_back(contacts(planes,.5*(points[i]+points[j]),tol));
        const auto bisector = normalized(previous+side);
        faces.push_back({std::make_shared<SphericalSurface>(Frame3(p,cross(z,bisector),bisector),radius),true,
                         {{{4*k+3,true,{}},{4*i+2,false,{}}}}});
        parents.push_back(contacts(planes,points[i],tol));
    }
    std::reverse(bottom.begin(),bottom.end());
    for (int s : {0,1}) {
        const auto normal = s ? -z : z;
        faces.push_back({std::make_shared<Plane>(Frame3(origin+center+radius*normal,normal,x)),true,{s ? bottom : top}});
        parents.push_back({{0,EntityKind::Face,bases[s].index,HistoryRelation::Modified}});
    }
    return Body::build(vertices,edges,faces);
}
} // namespace

Body blendLimit(const Body &body, const Planes &planes, Vec3 origin, double radius, BodyHistory *history) {
    double scale = radius;
    for (const auto &[id,h] : planes) scale = std::max(scale,std::abs(h.offset));
    const double tol = std::min(linearResolution(),128.*kMachineEpsilon*scale);
    auto points = halfSpaceExtrema(planes,tol);
    if (points.empty()) throw std::domain_error("raccordo: raggio superiore a quello della sfera inscritta");
    Body out;
    std::vector<Links> parents;
    if (points.size()==1) {
        parents.push_back(contacts(planes,points.front(),tol));
        checkCollapse(planes,parents.front(),nullptr);
        out = makeSphere(Frame3(origin+points.front(),{0,0,1},{1,0,0}),radius);
    } else if (points.size()==2) {
        out = capsule(points[0],points[1],radius,parents,planes,origin,tol);
    } else {
        out = roundedPlate(points,radius,parents,planes,origin,tol);
    }
    if (computePCurves(out)!=0 || out.shells().size()!=1 || !checkBody(out,{true,true}).empty())
        throw std::domain_error("raccordo: geometria limite non valida");
    if (history) {
        auto result = makeHistory({&body},out);
        std::map<int,std::set<int>> vertices, edges;
        for (auto f : out.faces()) {
            const auto &links = parents.at(f.index);
            if (links.empty()) throw std::domain_error("raccordo: origine al limite non risolta");
            result.declareOrigins(EntityKind::Face,f.index,links);
            for (auto loop : out.face(f).loops) {
                const auto pole = out.loop(loop).isolatedVertex;
                if (pole.valid()) for (auto link : links) vertices[pole.index].insert(link.index);
                for (auto fin : out.loopFins(loop)) for (auto link : links) {
                    vertices[out.finStart(fin).index].insert(link.index);
                    edges[out.fin(fin).edge.index].insert(link.index);
                }
            }
        }
        for (auto kind : {EntityKind::Edge,EntityKind::Vertex})
            for (const auto &[index,ids] : kind==EntityKind::Edge ? edges : vertices) {
                Links links;
                for (int id : ids) links.push_back({0,EntityKind::Face,id,HistoryRelation::Generated});
                result.declareOrigins(kind,index,std::move(links));
            }
        *history = std::move(result);
    }
    return out;
}
}

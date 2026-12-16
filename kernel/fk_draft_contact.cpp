#include "fk_draft_profile.h"
#include "fk_body_check.h"
#include "fk_boolean.h"
#include "fk_draft.h"
#include "fk_primitives.h"
#include "fk_revolve.h"
#include "fk_extrude.h"
#include "fk_history_tools.h"
#include "fk_intersect.h"
#include "fk_mass.h"
#include "fk_precision.h"
#include "fk_sheet.h"
#include "fk_pcurve.h"
#include <map>
#include "fk_solid_trim.h"
#include <algorithm>
#include <stdexcept>

namespace ForgeCad::Kernel::detail {
namespace {
// I contorni di una base estrusa individuano un solido esterno e
// utensili passanti. Per un foro si invertono i loop e le normali dei
// fianchi, mantenendo invece le normali delle due basi.
struct ContourSolid {
    Body body;
    BodyHistory history;
};

std::optional<ContourSolid> contourSolid(const Body &source,FaceId bottom,FaceId top,LoopId loop,
                                         const std::set<int> &chosen,Vec3 origin,Vec3 pull,double angle) {
    const bool hole=loop!=source.face(bottom).loops.front();
    std::set<int> walls;
    for (auto fin : source.loopFins(loop))
        walls.insert(source.finFace(source.otherFin(fin)).index);
    const auto belongs=[&](FinId fin){return walls.count(source.finFace(source.otherFin(fin)).index)!=0;};
    LoopId end;
    for (auto candidate : source.face(top).loops) {
        const auto fins=source.loopFins(candidate);
        if (std::none_of(fins.begin(),fins.end(),belongs)) continue;
        if (end.valid() || !std::all_of(fins.begin(),fins.end(),belongs)) return {};
        end=candidate;
    }
    if (!end.valid() || hole!=(end!=source.face(top).loops.front())) return {};
    std::map<int,int> vertices,edgeIds;
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::vector<int> parents;
    const auto vertex=[&](VertexId v) {
        const auto inserted=vertices.emplace(v.index,int(points.size()));
        if (inserted.second) points.push_back(source.vertex(v).point);
        return inserted.first->second;
    };
    for (auto id : source.faces()) {
        const bool cap=id==bottom || id==top;
        if (!cap && !walls.count(id.index)) continue;
        const auto &face=source.face(id);
        Body::BuildFace copy{face.surface,face.sense!=(!cap && hole),{}};
        for (auto l : face.loops) {
            if (cap && l!=loop && l!=end) continue;
            auto &path=copy.loops.emplace_back();
            for (auto f : source.loopFins(l)) {
                const auto &fin=source.fin(f);
                const auto other=source.finFace(source.otherFin(f));
                if (other!=bottom && other!=top && !walls.count(other.index)) return {};
                const auto key=edgeIds.emplace(fin.edge.index,int(edges.size()));
                if (key.second) {
                    const auto &e=source.edge(fin.edge);
                    edges.push_back({vertex(source.edgeStart(fin.edge)),vertex(source.edgeEnd(fin.edge)),
                                     e.curve,e.range,e.tolerance});
                }
                path.push_back({key.first->second,fin.sense!=hole,fin.pcurve,fin.pcurveTolerance});
            }
            if (hole) std::reverse(path.begin(),path.end());
        }
        faces.push_back(std::move(copy));
        parents.push_back(id.index);
    }
    auto part=Body::build(points,edges,faces);
    auto links=makeHistory({&source},part);
    const auto declare=[&](EntityKind kind,int index,int parent) {
        links.declareOrigins(kind,index,{{0,kind,parent,HistoryRelation::Modified}});
    };
    for (auto item : vertices) {
        part.vertex(VertexId(item.second)).tolerance=source.vertex(VertexId(item.first)).tolerance;
        declare(EntityKind::Vertex,item.second,item.first);
    }
    for (auto item : edgeIds) declare(EntityKind::Edge,item.second,item.first);
    std::vector<FaceId> selected;
    for (auto id : part.faces()) {
        const int parent=parents.at(id.index);
        declare(EntityKind::Face,id.index,parent);
        if (chosen.count(parent)) selected.push_back(id);
    }
    if (!selected.empty()) {
        BodyHistory stage;
        part=draftFaces(part,selected,origin,pull,hole ? -angle : angle,&stage);
        links=transportHistory(stage,{&links});
    }
    return ContourSolid{std::move(part),std::move(links)};
}

// Ricondurre tutti i bordi al piano originale: dopo la divisione di
// un collo possono esserci piu' regioni e riferimenti UV diversi.
std::optional<Body> nestedContact(const Body &source,const std::set<int> &chosen,Vec3 origin,
                                  Vec3 pull,double angle,BodyHistory *history) {
    FaceId bottom,top;
    bool curved=false;
    for (auto f : source.faces()) {
        const auto &face=source.face(f);
        const auto &s=*face.surface;
        if (s.type()==SurfaceType::Extrusion) {
            if (norm(cross(static_cast<const ExtrusionSurface &>(s).direction(),pull))>angularResolution()) return {};
            curved=true;
        } else if (s.type()==SurfaceType::Cylinder) {
            if (norm(cross(static_cast<const CylindricalSurface &>(s).frame().zDir(),pull))>angularResolution()) return {};
        } else if (s.type()==SurfaceType::Plane) {
            const auto normal=s.normal(0.,0.)*(face.sense ? 1. : -1.);
            if (std::abs(dot(normal,pull))<=angularResolution()) continue;
            if (chosen.count(f.index) || norm(cross(normal,pull))>angularResolution()) return {};
            auto &cap=dot(normal,pull)>0. ? top : bottom;
            if (cap.valid()) return {};
            cap=f;
        } else return {};
    }
    if (!curved || !top.valid() || !bottom.valid()) return {};
    const auto &loops=source.face(bottom).loops;
    if (loops.size()<2 || loops.size()!=source.face(top).loops.size()) return {};
    std::vector<ContourSolid> solids;
    for (auto loop : loops) {
        auto part=contourSolid(source,bottom,top,loop,chosen,origin,pull,angle);
        if (!part) return {};
        solids.push_back(std::move(*part));
    }
    bool contact=false;
    for (auto cap : {bottom,top}) {
        const auto &plane=*source.face(cap).surface;
        std::vector<ProfileLoop> paths;
        std::size_t exterior=0;
        for (auto &part : solids) {
            const auto ids=part.history.descendants(EntityKind::Face,0,cap.index);
            if (ids.empty()) return {};
            for (int id : ids) for (auto l : part.body.face(FaceId(id)).loops) {
                ProfileLoop path;
                for (auto f : part.body.loopFins(l)) {
                    const auto &fin=part.body.fin(f);
                    const auto &e=part.body.edge(fin.edge);
                    auto pc=exactPCurve(plane,e.curve,e.range);
                    if (!pc) return {};
                    ProfileSegment segment{pc,e.range};
                    path.segments.push_back(fin.sense ? segment : reversed(segment));
                }
                if (&part!=&solids.front()) {
                    int inside=0;
                    for (std::size_t k=0;k<paths.size() && !contact;++k) {
                        for (const auto &a : paths[k].segments) for (const auto &b : path.segments) {
                            auto hits=intersectCurves(*a.curve,a.range,*b.curve,b.range,linearResolution());
                            if (hits.overlap || !hits.points.empty()) contact=true;
                        }
                        if (contact) break;
                        const bool contained=windingNumber(paths[k],path.segments.front().start())!=0;
                        if (k<exterior) inside+=contained;
                        else if (contained || windingNumber(path,paths[k].segments.front().start())!=0) contact=true;
                    }
                    if (inside!=1) contact=true;
                } else ++exterior;
                paths.push_back(std::move(path));
            }
        }
        if (contact) break;
    }
    if (!contact) return {};
    auto &out=solids.front();
    for (std::size_t i=1;i<solids.size();++i) {
        BodyHistory stage;
        out.body=booleanOperation(out.body,solids[i].body,BooleanOperation::Subtract,{},&stage);
        out.history=transportHistory(stage,{&out.history,&solids[i].history});
    }
    if (out.body.faces().empty() || out.body.isSheet() || !checkBody(out.body,{true,true}).empty() ||
        out.history.deleted(EntityKind::Face,0,bottom.index) || out.history.deleted(EntityKind::Face,0,top.index))
        throw std::domain_error("sformo: il taglio dei fori elimina una base o genera un solido non valido");
    if (history) *history=std::move(out.history);
    return std::move(out.body);
}

// Un piano che sostiene l'intero profilo puo' avanzare nel materiale
// anche oltre il primo contatto con una parete curva non adiacente.
struct Cut { FaceId face; Vec3 normal, point; };

bool outside(const Edge &edge,Vec3 normal,Vec3 point) {
    auto roots=planeRoots(*edge.curve,edge.range,normal,dot(point,normal),linearResolution());
    auto &ts=roots.parameters;
    ts.push_back(edge.range.lo);
    ts.push_back(edge.range.hi);
    for (auto r : roots.coincident) { ts.push_back(r.lo); ts.push_back(r.hi); }
    std::sort(ts.begin(),ts.end());
    for (std::size_t i=1;i<ts.size();++i)
        if (dot(normal,edge.curve->point(.5*(ts[i-1]+ts[i]))-point)>linearResolution()) return true;
    return false;
}

// Un foro circolare passante selezionato diventa un cono. Se incontra
// il contorno, costruisci prima il prisma senza fori circolari e sottrai
// i volumi esatti, evitando una doppia parete sul vecchio cilindro.
std::optional<Body> roundContact(const Body &body,const std::set<int> &chosen,const Vec3 &origin,
                                 const Vec3 &pull,double angle,BodyHistory *history) {
    const double tol=linearResolution(),slope=std::tan(angle);
    FaceId lower,upper;
    double low=0.,high=0.;
    std::vector<FaceId> holes;
    std::vector<FaceId> planes;
    for (auto id : body.faces()) {
        const auto &face=body.face(id);
        const auto &s=*face.surface;
        if (s.type()==SurfaceType::Cylinder) {
            if (face.sense || face.loops.size()!=2 ||
                norm(cross(static_cast<const CylindricalSurface &>(s).frame().zDir(),pull))>angularResolution()) return {};
            for (auto loop : face.loops) if (body.loopFins(loop).size()!=1) return {};
            holes.push_back(id);
            continue;
        }
        if (s.type()!=SurfaceType::Plane) return {};
        const auto &frame=static_cast<const Plane &>(s).frame();
        const Vec3 n=frame.zDir()*(face.sense ? 1. : -1.);
        if (norm(cross(n,pull))<=angularResolution()) {
            if (chosen.count(id.index)) return {};
            const double h=dot(frame.origin()-origin,pull);
            if (dot(n,pull)>0.) { if (upper.valid()) return {}; upper=id; high=h; }
            else { if (lower.valid()) return {}; lower=id; low=h; }
        } else if (std::abs(dot(n,pull))>angularResolution() || face.loops.size()!=1) return {};
        else planes.push_back(id);
    }
    if (!lower.valid() || !upper.valid() || high-low<=tol || holes.empty()) return {};
    struct Bore { int face; Vec3 center; double radius,rate; };
    std::vector<Bore> bores;
    bool contact=false;
    for (auto id : holes) {
        const auto &s=static_cast<const CylindricalSurface &>(*body.face(id).surface);
        Vec3 center=s.frame().origin();
        center-=dot(center-origin,pull)*pull;
        const double rate=chosen.count(id.index) ? slope : 0.;
        for (double h : {low,high}) {
            const double radius=s.radius()+h*rate;
            if (radius<=tol) throw std::domain_error("sformo: il foro si chiude prima della base");
            for (auto f : planes) {
                const auto &face=body.face(f);
                const auto &plane=static_cast<const Plane &>(*face.surface).frame();
                const Vec3 n=plane.zDir()*(face.sense ? 1. : -1.);
                const double gap=dot(n,plane.origin()-center);
                if (gap>=s.radius()-tol && gap-h*(chosen.count(f.index) ? slope : 0.)<radius-tol)
                    contact=true;
            }
            for (auto b : bores)
                if (distance(b.center,center)<radius+b.radius+h*b.rate-tol) contact=true;
        }
        bores.push_back({id.index,center,s.radius(),rate});
    }
    if (!contact) return {};
    const auto &plane=static_cast<const Plane &>(*body.face(upper).surface);
    const Frame3 frame(plane.frame().origin()-(high-low)*pull,pull,plane.frame().xDir());
    ProfileRegion profile;
    for (auto loop : body.face(upper).loops) {
        const auto fins=body.loopFins(loop);
        if (fins.size()==1) {
            const auto other=body.finFace(body.otherFin(fins.front()));
            if (std::find(holes.begin(),holes.end(),other)==holes.end()) return {};
            continue;
        }
        if (fins.size()<3) return {};
        double area=0.;
        ProfileLoop path;
        for (auto fin : fins) {
            const auto a=frame.toLocal(body.vertex(body.finStart(fin)).point);
            const auto b=frame.toLocal(body.vertex(body.finEnd(fin)).point);
            const Vec2 p{a.x(),a.y()}, q{b.x(),b.y()};
            area+=p.x()*q.y()-p.y()*q.x();
            path.segments.push_back({std::make_shared<Line<2>>(p,q-p),{0.,distance(p,q)},
                                     body.finFace(body.otherFin(fin)).index});
        }
        if (area<0.) profile.holes.push_back(std::move(path));
        else if (profile.outer.segments.empty()) profile.outer=std::move(path);
        else return {};
    }
    if (profile.outer.segments.empty()) return {};
    ExtrusionProvenance provenance;
    auto out=makeExtrusion(frame,profile,high-low,&provenance);
    auto current=makeHistory({&body},out);
    std::vector<FaceId> walls;
    for (const auto &f : provenance.faces) {
        const int parent=f.role==ExtrusionFaceRole::Start ? lower.index :
                         f.role==ExtrusionFaceRole::End ? upper.index : f.source;
        current.declareOrigins(EntityKind::Face,f.face.index,{{0,EntityKind::Face,parent,HistoryRelation::Modified}});
        if (chosen.count(parent)) walls.push_back(f.face);
    }
    if (!walls.empty()) {
        BodyHistory stage;
        out=draftFaces(out,walls,origin,pull,angle,&stage);
        current=transportHistory(stage,{&current});
    }
    for (const auto &b : bores) {
        const double margin=std::min(high-low,.25*std::min(b.radius+low*b.rate,b.radius+high*b.rate)/(1.+std::abs(b.rate)));
        const double a=low-margin, z=high+margin;
        const Frame3 axis(b.center+a*pull,pull,frame.xDir());
        const Body tool=b.rate==0. ? makeCylinder(axis,b.radius,z-a) :
              makeCone(axis,b.radius+a*b.rate,b.radius+z*b.rate,z-a);
        BodyHistory stage;
        out=booleanOperation(out,tool,BooleanOperation::Subtract,{},&stage);
        auto boreHistory=generatedFaces(body,tool,{{0,EntityKind::Face,b.face,HistoryRelation::Modified}});
        current=transportHistory(stage,{&current,&boreHistory});
    }
    if (out.faces().empty() || out.isSheet() || !checkBody(out,{true,true}).empty() ||
        current.deleted(EntityKind::Face,0,lower.index) || current.deleted(EntityKind::Face,0,upper.index))
        throw std::domain_error("sformo: i fori eliminano una base o lasciano un corpo non valido");
    if (history) *history=std::move(current);
    return out;
}
}

std::optional<Body> draftContact(const Body &body,const std::set<int> &chosen,const Vec3 &origin,
                                 const Vec3 &pull,double angle,BodyHistory *history) {
    const double tol=linearResolution();
    if (auto split=nestedContact(body,chosen,origin,pull,angle,history)) return split;
    for (int id : chosen) if (body.face(FaceId(id)).surface->type()==SurfaceType::Cylinder)
        return roundContact(body,chosen,origin,pull,angle,history);
    Box bounds;
    std::vector<FaceId> caps;
    for (auto id : body.faces()) {
        const auto &s=*body.face(id).surface;
        if (s.type()==SurfaceType::Plane) {
            const auto &frame=static_cast<const Plane &>(s).frame();
            if (norm(cross(frame.zDir(),pull))<=angularResolution()) {
                if (chosen.count(id.index) || dot(frame.origin()-origin,pull)*std::tan(angle)< -tol) return {};
                caps.push_back(id);
            } else if (std::abs(dot(frame.zDir(),pull))>angularResolution()) return {};
        } else {
            if (chosen.count(id.index)) return {};
            if (s.type()==SurfaceType::Cylinder) {
                if (norm(cross(static_cast<const CylindricalSurface &>(s).frame().zDir(),pull))>angularResolution()) return {};
            } else if (s.type()==SurfaceType::Extrusion) {
                if (norm(cross(static_cast<const ExtrusionSurface &>(s).direction(),pull))>angularResolution()) return {};
            } else return {};
        }
    }
    if (caps.size()!=2) return {};
    for (auto id : body.edges()) {
        const auto &e=body.edge(id);
        if (!e.curve) return {};
        bounds.add(curveBox(*e.curve,e.range));
    }
    bool contact=false;
    std::vector<Cut> cuts;
    for (int index : chosen) {
        const FaceId id(index);
        const auto &face=body.face(id);
        const auto &frame=static_cast<const Plane &>(*face.surface).frame();
        const Vec3 n=(face.sense ? 1. : -1.)*frame.zDir();
        const Vec3 normal=normalized(n+std::tan(angle)*pull);
        const Vec3 neutral=frame.origin()-dot(frame.origin()-origin,pull)*pull;
        std::set<int> neighbors;
        for (auto loop : face.loops) for (auto fin : body.loopFins(loop)) {
            const auto other=body.otherFin(fin);
            if (!other.valid()) return {};
            const auto adjacent=body.finFace(other);
            // Conserva la propagazione G1 dei profili con raccordi.
            if (body.face(adjacent).surface->type()!=SurfaceType::Plane) return {};
            neighbors.insert(adjacent.index);
        }
        for (auto edge : body.edges()) {
            const auto &e=body.edge(edge);
            if (outside(e,n,frame.origin())) return {};
            if (e.curve->type()!=CurveType::Line && outside(e,normal,neutral)) contact=true;
        }
        for (auto f : body.faces()) {
            if (f==id || neighbors.count(f.index)) continue;
            const auto &s=*body.face(f).surface;
            if (s.type()!=SurfaceType::Plane) continue;
            const auto &other=static_cast<const Plane &>(s).frame();
            if (norm(cross(other.zDir(),n))<=angularResolution() &&
                std::abs(dot(n,other.origin()-frame.origin()))<=tol) return {};
        }
        cuts.push_back({id,normal,neutral});
    }
    if (!contact) return {};
    Body out=body;
    BodyHistory current=indexHistory(body,body,HistoryRelation::Same);
    const Vec3 center=.5*(bounds.lo+bounds.hi);
    const double extent=bounds.diagonal()+16*tol;
    for (const auto &cut : cuts) {
        const Vec3 z=cut.normal, x=normalized(cross(pull,z));
        const Vec3 top=center-dot(center-cut.point,z)*z;
        const auto plane=makePlaneSheet(Frame3(top,z,x),extent);
        BodyHistory stage;
        out=clipSolidByFace(out,plane,false,{},&stage);
        auto tool=generatedFaces(body,plane,{{0,EntityKind::Face,cut.face.index,HistoryRelation::Modified}});
        current=transportHistory(stage,{&current,&tool});
    }
    if (out.faces().empty() || out.isSheet() || !checkBody(out,{true,true}).empty() ||
        !(massProperties(out).volume>tol*tol*tol))
        throw std::domain_error("sformo: contatto curvo non valido");
    for (auto cap : caps) if (current.deleted(EntityKind::Face,0,cap.index))
        throw std::domain_error("sformo: il contatto elimina una base");
    if (history) *history=std::move(current);
    return out;
}
}

#include "fk_bore_closure.h"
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
                                         const std::set<int> &chosen,Vec3 origin,Vec3 pull,double angle,bool pocket=false,bool reverse=false) {
    // Per una tasca si inverte anche il fondo. Nel collo cavo si
    // inverte l'intero contorno interno, comprese entrambe le basi.
    const bool hole=pocket || loop!=source.face(bottom).loops.front();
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
    if (!end.valid() || (hole && !reverse)!=(end!=source.face(top).loops.front())) return {};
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
        Body::BuildFace copy{face.surface,face.sense!=(hole && (!cap || reverse || (pocket && id==bottom))),{}};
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

// Se la sottrazione sfiora un bordo, il foro e il contorno hanno un
// punto comune. Dividi i due spigoli e percorri il foro da quel vertice
// prima di riprendere il contorno, senza creare un ponte di lunghezza zero.
bool joinTouch(ContourSolid &solid) {
    auto &body=solid.body;
    const double tol=linearResolution();
    for (auto f : body.faces()) {
        auto &loops=body.face(f).loops;
        if (loops.size()<2 || body.face(f).surface->type()!=SurfaceType::Plane) continue;
        for (std::size_t i=1;i<loops.size();++i) for (std::size_t j=0;j<i;++j) {
            FinId first,second;
            double s=0.,t=0.;
            for (auto a : body.loopFins(loops[j])) for (auto b : body.loopFins(loops[i])) {
                const auto &fa=body.fin(a),&fb=body.fin(b);
                const auto &ea=body.edge(fa.edge),&eb=body.edge(fb.edge);
                if (!fa.pcurve || !fb.pcurve) return false;
                const auto hits=intersectCurves(*fa.pcurve,ea.range,*fb.pcurve,eb.range,tol);
                if (hits.overlap) return false;
                for (auto hit : hits.points) {
                    const auto normal=body.face(f).surface->normal(0,0);
                    if (!refineDraftTouch(ea,eb,normal,hit.s,hit.t)) return false;
                    if (first.valid()) {
                        if (distance(ea.curve->point(hit.s),body.edge(body.fin(first).edge).curve->point(s))>tol) return false;
                        continue;
                    }
                    first=a; second=b; s=hit.s; t=hit.t;
                }
            }
            if (!first.valid()) continue;
            const auto a=body.fin(first).edge,b=body.fin(second).edge;
            const auto p=body.edge(a).curve->point(s);
            // I contorni della faccia devono percorrere la tangente in versi opposti.
            const auto tangent=[&](FinId fin,double u) {
                const auto &use=body.fin(fin);
                return (use.sense ? 1. : -1.)*normalized(body.edge(use.edge).curve->derivative(u));
            };
            if (dot(tangent(first,s),tangent(second,t))>=0.) return false;
            const Body before=body;
            const auto split=[&](EdgeId edge,double u) {
                // Il punto iniziale di una conica chiusa è arbitrario.
                // Allinealo al contatto se non delimita altri spigoli.
                auto &e=body.edge(edge);
                const auto start=body.edgeStart(edge);
                const auto isolated=[&]() {
                    for (auto fin : body.fins())
                        if (body.finStart(fin)==start && body.fin(fin).edge!=edge) return false;
                    return true;
                };
                if (start==body.edgeEnd(edge) && e.curve->isPeriodic() && isolated() &&
                    std::abs(e.range.length()-e.curve->period())<=angularResolution() &&
                    body.fin(e.forward).next==e.forward && body.fin(e.backward).next==e.backward) {
                    e.range={u,u+e.curve->period()};
                    body.vertex(start).point=p;
                    for (auto fin : {e.forward,e.backward}) {
                        auto &use=body.fin(fin);
                        use.pcurve.reset();
                        use.pcurveTolerance=0.;
                    }
                    return Body::SemvResult{start,{}};
                }
                for (auto v : {body.edgeStart(edge),body.edgeEnd(edge)})
                    if (distance(p,body.vertex(v).point)<=tol) return Body::SemvResult{v,{}};
                return body.semv(edge,p,u);
            };
            const auto x=split(a,s),y=split(b,t);
            if (x.vertex==y.vertex || computePCurves(body)!=0) return false;
            const auto left=body.findFin(loops[j],x.vertex),right=body.findFin(loops[i],y.vertex);
            for (auto id : body.fins()) if (body.finStart(id)==y.vertex) body.fin(id).vertex=x.vertex;
            body.vertex(y.vertex).alive=false;
            for (auto id : body.loopFins(loops[i])) body.fin(id).loop=loops[j];
            std::swap(body.fin(left).previous,body.fin(right).previous);
            body.fin(body.fin(left).previous).next=left;
            body.fin(body.fin(right).previous).next=right;
            body.loop(loops[i]).alive=false;
            loops.erase(loops.begin()+i);

            auto stage=makeHistory({&before},body);
            const auto preserve=[&](EntityKind kind,int id,int parent) {
                stage.declareOrigins(kind,id,{{0,kind,parent,HistoryRelation::Modified}});
            };
            for (auto id : body.faces()) preserve(EntityKind::Face,id.index,id.index);
            for (auto id : body.edges()) {
                const auto parent=id==x.edge ? a : id==y.edge ? b : id;
                preserve(EntityKind::Edge,id.index,parent.index);
            }
            for (auto id : body.vertices()) if (id!=x.vertex)
                preserve(EntityKind::Vertex,id.index,id.index);
            std::vector<HistoryLink> origins;
            for (auto v : {x.vertex,y.vertex}) if (before.contains(v))
                origins.push_back({0,EntityKind::Vertex,v.index,HistoryRelation::Modified});
            for (auto e : {a,b}) origins.push_back({0,EntityKind::Edge,e.index,HistoryRelation::Generated});
            stage.declareOrigins(EntityKind::Vertex,x.vertex.index,std::move(origins));
            solid.history=transportHistory(stage,{&solid.history});
            return true;
        }
    }
    return false;
}

// Ricondurre tutti i bordi al piano originale: dopo la divisione di
// un collo possono esserci piu' regioni e riferimenti UV diversi.
std::optional<Body> nestedContact(const Body &source,const std::set<int> &chosen,Vec3 origin,
                                  Vec3 pull,double angle,BodyHistory *history) {
    FaceId bottom,top;
    for (auto f : source.faces()) {
        const auto &face=source.face(f);
        const auto &s=*face.surface;
        if (s.type()==SurfaceType::Extrusion) {
            if (norm(cross(static_cast<const ExtrusionSurface &>(s).direction(),pull))>angularResolution()) return {};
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
    if (!top.valid() || !bottom.valid()) return {};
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
    auto issues=checkBody(out.body,{true,true});
    while (!issues.empty() && std::all_of(issues.begin(),issues.end(),[](const auto &issue) {
        return issue.code==CheckCode::LoopsCross;
    }) && joinTouch(out)) issues=checkBody(out.body,{true,true});
    if (out.body.faces().empty() || out.body.isSheet() || !issues.empty() ||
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

Body clipPlanes(const Body &body,Body out,BodyHistory current,const std::vector<Cut> &cuts,
                const std::vector<FaceId> &caps,Vec3 pull,const Box &bounds,BodyHistory *history) {
    const double tol=linearResolution();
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

// Un piano di appoggio estraneo alla catena tangente può raggiungere il
// cono prima della base finale. Sforma prima il raccordo completo e poi
// taglia il solido con i piani inclinati, conservando la curva di sezione.
std::optional<Body> cutRounds(const Body &body,const std::set<int> &chosen,Vec3 origin,
                              Vec3 pull,double angle,BodyHistory *history) {
    const double tol=linearResolution(),slope=std::tan(angle);
    std::vector<FaceId> caps,rounds;
    std::set<int> chain=chosen;
    double advance=0.;
    for (auto f : body.faces()) {
        const auto &face=body.face(f);
        const auto &s=*face.surface;
        if (face.loops.size()!=1) return {};
        if (s.type()==SurfaceType::Cylinder) {
            if (norm(cross(static_cast<const CylindricalSurface &>(s).frame().zDir(),pull))>angularResolution()) return {};
            if (!face.sense) return {};
            rounds.push_back(f);
        } else if (s.type()==SurfaceType::Plane) {
            if (std::abs(dot(s.normal(0,0),pull))<=angularResolution()) continue;
            const double inset=dot(s.point(0,0)-origin,pull)*slope;
            if (norm(cross(s.normal(0,0),pull))>angularResolution() || chosen.count(f.index) || inset< -tol) return {};
            advance=std::max(advance,inset);
            caps.push_back(f);
        } else return {};
    }
    if (caps.size()!=2 || rounds.empty()) return {};
    std::vector<Cut> cuts;
    for (int id : chosen) {
        const auto &face=body.face(FaceId(id));
        if (face.surface->type()!=SurfaceType::Plane) continue;
        const auto n=face.surface->normal(0,0)*(face.sense ? 1. : -1.);
        const auto p=face.surface->point(0,0);
        bool support=true,reached=false;
        for (auto e : body.edges()) if (outside(body.edge(e),n,p)) {support=false;break;}
        if (!support) continue;
        for (auto r : rounds) {
            const auto &wall=body.face(r);
            const auto &frame=static_cast<const CylindricalSurface &>(*wall.surface).frame();
            bool moving=chosen.count(r.index);
            for (auto fin : body.loopFins(wall.loops.front())) {
                const auto neighbor=body.finFace(body.otherFin(fin));
                if (neighbor.index==id) {support=false;break;}
                if (chosen.count(neighbor.index)) {
                    const auto &adjacent=body.face(neighbor);
                    if (adjacent.surface->type()!=SurfaceType::Plane) continue;
                    const auto v=body.vertex(body.finStart(fin)).point-frame.origin();
                    const auto radial=normalized(v-dot(v,pull)*pull);
                    const auto normal=adjacent.surface->normal(0,0)*(adjacent.sense ? 1. : -1.);
                    if (distance(radial,normal)<=angularResolution()) moving=true;
                }
            }
            if (!support) break;
            if (!moving) continue;
            for (auto fin : body.loopFins(wall.loops.front())) {
                const auto q=body.vertex(body.finStart(fin)).point;
                const auto v=q-frame.origin();
                const auto radial=normalized(v-dot(v,pull)*pull);
                if (dot(n,q-p)+advance*(1.-dot(n,radial))>tol) reached=true;
            }
        }
        if (!support || !reached) continue;
        cuts.push_back({FaceId(id),normalized(n+slope*pull),p-dot(p-origin,pull)*pull});
        chain.erase(id);
    }
    if (cuts.empty() || chain.empty()) return {};
    BodyHistory current;
    auto out=roundedStock(body,chain,origin,pull,angle,current);
    if (!out) return {};
    Box bounds;
    for (auto e : out->edges()) bounds.add(curveBox(*out->edge(e).curve,out->edge(e).range));
    return clipPlanes(body,std::move(*out),std::move(current),cuts,caps,pull,bounds,history);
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
            if (radius<=tol) throw detail::boreClosure(body,id,s.radius(),rate);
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

namespace {
// Una tasca aperta con raccordi verticali ha tre quote di chiusura.
// Sformare i due contorni con segni opposti consente al raccordo interno
// di terminare all'apice prima del bordo dell'apertura.
std::optional<Body> pocketContact(const Body &body,const std::set<int> &chosen,Vec3 origin,
                                  Vec3 pull,double angle,BodyHistory *history) {
    FaceId base, floor, rim, ceiling, neck, outer, inner;
    bool apex=false;
    for (auto id : body.faces()) {
        const auto &face=body.face(id);
        const auto &s=*face.surface;
        if (s.type()==SurfaceType::Cylinder) {
            const auto &c=static_cast<const CylindricalSurface &>(s);
            if (norm(cross(c.frame().zDir(),pull))>angularResolution()) return {};
            if (face.loops.size()==2) {
                auto &wall=face.sense ? outer : inner;
                if (wall.valid()) return {};
                wall=id;
                continue;
            }
            if (face.loops.size()!=1) return {};
            if (chosen.count(id.index)) for (auto fin : body.loopFins(face.loops.front())) {
                const double h=dot(body.vertex(body.finStart(fin)).point-origin,pull);
                if (c.radius()-(face.sense ? h : -h)*std::tan(angle)<=linearResolution()) apex=true;
            }
        } else if (s.type()==SurfaceType::Plane) {
            const auto n=(face.sense ? 1. : -1.)*s.normal(0.,0.);
            if (std::abs(dot(n,pull))<=angularResolution()) continue;
            if (chosen.count(id.index) || norm(cross(n,pull))>angularResolution()) return {};
            auto &cap=dot(n,pull)<0. ? (face.loops.size()==2 ? ceiling : base) :
                      face.loops.size()==2 ? (rim.valid() ? neck : rim) : floor;
            if (cap.valid() || face.loops.size()>2) return {};
            cap=id;
        } else return {};
    }
    if (!apex || !base.valid() || !floor.valid() || !rim.valid() || body.face(base).loops.size()!=1) return {};
    const double tol=linearResolution();
    const auto height=[&](FaceId id){return dot(body.face(id).surface->point(0,0)-origin,pull);};
    if (height(base)<-tol || height(floor)<=height(base)+tol) return {};
    const bool boss=neck.valid();
    if (boss!=ceiling.valid() || boss!=inner.valid() || boss!=outer.valid()) return {};
    if (boss && angle>=0.) return {};
    if (boss && height(neck)<height(rim)) std::swap(neck,rim);
    if (height(rim)<=height(floor)+tol) return {};
    auto shell=contourSolid(body,base,rim,body.face(base).loops.front(),chosen,origin,pull,angle);
    auto tool=contourSolid(body,floor,boss ? ceiling : rim,body.face(floor).loops.front(),chosen,origin,pull,angle,true,boss);
    // Nel collo cavo ogni parete cilindrica termina sull'anello di apertura.
    if (boss) {
        if (height(ceiling)<=height(floor)+tol || height(ceiling)>=height(rim)-tol ||
            height(neck)<=height(rim)+tol || !shell || !tool) return {};
        const auto extend=[&](ContourSolid &part,FaceId wall,FaceId cap,FaceId low,double sign) {
            for (auto loop : {body.face(cap).loops.back(),body.face(neck).loops[sign>0 ? 0 : 1]}) {
                const auto fins=body.loopFins(loop);
                if (fins.size()!=1 || body.finFace(body.otherFin(fins.front()))!=wall) return false;
            }
            const auto &c=static_cast<const CylindricalSurface &>(*body.face(wall).surface);
            const double rate=chosen.count(wall.index) ? -sign*std::tan(angle) : 0.;
            const double h=height(cap), z=height(neck), lo=h-.25*(h-height(low));
            const Vec3 p=c.frame().origin();
            const Frame3 axis(p+(lo-dot(p-origin,pull))*pull,pull,c.frame().xDir());
            if (std::min(c.radius()+lo*rate,c.radius()+z*rate)<=tol) return false;
            const auto cone=rate==0. ? makeCylinder(axis,c.radius(),z-lo)
                                     : makeCone(axis,c.radius()+lo*rate,c.radius()+z*rate,z-lo);
            BodyHistory merge;
            part.body=booleanOperation(part.body,cone,BooleanOperation::Unite,{},&merge);
            auto links=makeHistory({&body},cone);
            for (auto f : cone.faces()) {
                const auto id=cone.face(f).surface->type()==SurfaceType::Plane ? neck : wall;
                links.declareOrigins(EntityKind::Face,f.index,{{0,EntityKind::Face,id.index,HistoryRelation::Modified}});
            }
            part.history=transportHistory(merge,{&part.history,&links});
            return true;
        };
        if (!extend(*shell,outer,rim,base,1.) || !extend(*tool,inner,ceiling,floor,-1.)) return {};
    }
    if (!shell || !tool || shell->body.faces().empty() || tool->body.faces().empty()) return {};
    BodyHistory stage;
    auto out=booleanOperation(shell->body,tool->body,BooleanOperation::Subtract,{},&stage);
    if (out.shells().size()!=1 || out.isSheet() || !checkBody(out,{true,true,true}).empty()) return {};
    auto links=transportHistory(stage,{&shell->history,&tool->history});
    for (auto f : body.faces())
        if (body.face(f).surface->type()==SurfaceType::Plane && links.deleted(EntityKind::Face,0,f.index)) return {};
    // La sottrazione non deve eliminare il bordo di apertura.
    const auto ids=links.descendants(EntityKind::Face,0,(boss ? neck : rim).index);
    if (ids.size()!=1 || out.face(FaceId(ids.front())).loops.size()!=2) return {};
    if (history) *history=std::move(links);
    return out;
}

// Un foro cieco o una borchia interrompe la sezione estrusa. Quando un
// raccordo esterno termina all'apice del cono, sformare prima il contorno
// esterno e poi rifare l'operazione assiale alla quota del fondo originale.
std::optional<Body> steppedContact(const Body &body, const std::set<int> &chosen, Vec3 origin,
                                   Vec3 pull, double angle, BodyHistory *history) {
    const double tol = linearResolution(), slope = std::tan(angle);
    FaceId bottom, top, end, wall;
    bool disappearing = false;
    for (auto id : body.faces()) {
        const auto &face = body.face(id);
        const auto &surface = *face.surface;
        if (surface.type() == SurfaceType::Cylinder) {
            const auto &c = static_cast<const CylindricalSurface &>(surface);
            if (norm(cross(c.frame().zDir(),pull)) > angularResolution()) return {};
            if (face.loops.size() == 2) {
                if (wall.valid()) return {};
                wall = id;
            } else if (chosen.count(id.index)) {
                for (auto fin : body.loopFins(face.loops.front())) {
                    const auto h = dot(body.vertex(body.finStart(fin)).point-origin,pull);
                    if (c.radius() - (face.sense ? h : -h)*slope <= tol) disappearing = true;
                }
            }
        } else if (surface.type() == SurfaceType::Plane) {
            const auto n = surface.normal(0,0)*(face.sense ? 1. : -1.);
            if (std::abs(dot(n,pull)) <= angularResolution()) continue;
            if (norm(cross(n,pull)) > angularResolution() || chosen.count(id.index)) return {};
            auto &cap = dot(n,pull)<0. ? bottom : face.loops.size()==2 ? top : end;
            if (cap.valid()) return {};
            cap = id;
        } else return {};
    }
    if (!disappearing || !wall.valid() || !bottom.valid() || !top.valid() || !end.valid() ||
        body.face(bottom).loops.size()!=1 || body.face(end).loops.size()!=1) return {};
    for (auto loop : {body.face(top).loops.back(),body.face(end).loops.front()}) {
        const auto fins = body.loopFins(loop);
        if (fins.size()!=1 || body.finFace(body.otherFin(fins.front()))!=wall) return {};
    }
    const auto &side = body.face(wall);
    const auto &c = static_cast<const CylindricalSurface &>(*side.surface);
    const auto height = [&](FaceId id) { return dot(body.face(id).surface->point(0,0)-origin,pull); };
    const double h = height(top), z = height(end);
    if ((side.sense ? z-h : h-z) <= tol || std::min(z,h)<=height(bottom)+tol) return {};
    const double rate = chosen.count(wall.index) ? (side.sense ? -slope : slope) : 0.;
    const double margin = std::min((h-height(bottom))*.25, .25*(c.radius()+h*rate)/(1.+std::abs(rate)));
    const double lo = side.sense ? h-margin : z, hi = side.sense ? z : h+margin;
    if (margin<=tol || c.radius()+lo*rate<=tol || c.radius()+hi*rate<=tol) return {};
    auto part = contourSolid(body,bottom,top,body.face(bottom).loops.front(),chosen,origin,pull,angle);
    if (!part) return {};
    const auto centre = c.frame().origin();
    const Frame3 axis(centre+(lo-dot(centre-origin,pull))*pull,pull,c.frame().xDir());
    const Body tool = rate==0. ? makeCylinder(axis,c.radius(),hi-lo) :
                      makeCone(axis,c.radius()+lo*rate,c.radius()+hi*rate,hi-lo);
    BodyHistory stage;
    auto out = booleanOperation(part->body,tool,side.sense ? BooleanOperation::Unite : BooleanOperation::Subtract,{},&stage);
    auto links = makeHistory({&body},tool);
    for (auto id : tool.faces()) {
        const auto parent = tool.face(id).surface->type()==SurfaceType::Plane ? end : wall;
        links.declareOrigins(EntityKind::Face,id.index,{{0,EntityKind::Face,parent.index,HistoryRelation::Modified}});
    }
    auto result = transportHistory(stage,{&part->history,&links});
    for (auto id : {bottom,top,end,wall}) if (result.deleted(EntityKind::Face,0,id.index)) return {};
    if (out.shells().size()!=1 || out.isSheet() || !checkBody(out,{true,true,true}).empty()) return {};
    if (history) *history = std::move(result);
    return out;
}

} // namespace

std::optional<Body> draftContact(const Body &body,const std::set<int> &chosen,const Vec3 &origin,
                                 const Vec3 &pull,double angle,BodyHistory *history,bool tangentBoundary) {
    const double tol=linearResolution();
    if (auto pocket=pocketContact(body,chosen,origin,pull,angle,history)) return pocket;
    if (auto stepped=steppedContact(body,chosen,origin,pull,angle,history)) return stepped;
    if (auto split=nestedContact(body,chosen,origin,pull,angle,history)) return split;
    if (auto clipped=cutRounds(body,chosen,origin,pull,angle,history)) return clipped;
    // Solo il percorso per contorni separati propaga la tangenza
    // prima del taglio. Una clip isolata interromperebbe la catena.
    if (tangentBoundary) return {};
    for (int id : chosen) if (body.face(FaceId(id)).surface->type()==SurfaceType::Cylinder)
        return roundContact(body,chosen,origin,pull,angle,history);
    bool external=true;
    Box bounds;
    std::vector<FaceId> caps;
    for (auto id : body.faces()) {
        const auto &s=*body.face(id).surface;
        if (s.type()==SurfaceType::Plane) {
            const auto &frame=static_cast<const Plane &>(s).frame();
            if (norm(cross(frame.zDir(),pull))<=angularResolution()) {
                const double inset=dot(frame.origin()-origin,pull)*std::tan(angle);
                if (chosen.count(id.index) || inset< -tol) return {};
                if (inset<=tol) external=false;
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
        bool curvedNeighbor=false;
        for (auto loop : face.loops) for (auto fin : body.loopFins(loop)) {
            const auto other=body.otherFin(fin);
            if (!other.valid()) return {};
            const auto adjacent=body.finFace(other);
            // Conserva la propagazione G1 dei profili con raccordi.
            const auto &wall=body.face(adjacent);
            if (wall.surface->type()!=SurfaceType::Plane) {
                const auto &use=body.fin(other);
                if (!use.pcurve) return {};
                const auto range=body.edge(use.edge).range;
                const auto uv=use.pcurve->point(range.lo+.5*range.length());
                const auto outward=wall.surface->normal(uv.x(),uv.y())*(wall.sense ? 1. : -1.);
                if (distance(n,outward)<=angularResolution()) return {};
                curvedNeighbor=true;
            }
            neighbors.insert(adjacent.index);
        }
        // Un bordo curvo adiacente viene normalmente accorciato dal
        // giunto. Se entrambe le basi arretrano o il piano raggiunge
        // il vertice successivo, rifilare sul supporto originale.
        if (curvedNeighbor) {
            if (external) contact=true;
            for (auto v : body.vertices()) {
                const auto p=body.vertex(v).point;
                if (dot(n,p-frame.origin())< -tol && dot(normal,p-neutral)>=-tol) contact=true;
            }
        }
        for (auto edge : body.edges()) {
            const auto &e=body.edge(edge);
            if (outside(e,n,frame.origin())) return {};
            if (!curvedNeighbor && e.curve->type()!=CurveType::Line && outside(e,normal,neutral)) contact=true;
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
    return clipPlanes(body,std::move(out),std::move(current),cuts,caps,pull,bounds,history);
}
}

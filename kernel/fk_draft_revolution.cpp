#include "fk_draft_profile.h"
#include "fk_body_check.h"
#include "fk_classify.h"
#include "fk_history_tools.h"
#include "fk_mass.h"
#include "fk_pcurve.h"
#include "fk_precision.h"
#include <algorithm>
#include <map>
#include <stdexcept>

namespace ForgeCad::Kernel::detail {
namespace {
struct Parallel {
    double radius,rate;
    bool outward;
};
struct AxialBands {
    FaceId face;
    Vec3 center;
    std::vector<FinId> ends;
    std::vector<Parallel> parallels;
};

// I coni consecutivi r_i(h) = r_i(0) + rate_i*h devono incontrarsi
// dalla parte della traccia occupata dal meridiano. La nuova circonferenza
// e' condivisa e non altera l'identita' dei bordi alle due estremita'.
Body splitBands(const Body &source,const Body &shape,const std::vector<AxialBands> &bands,
                Vec3 pull,BodyHistory *history) {
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::map<int,int> vertices,edgeIds;
    std::vector<int> owners;
    for (auto v : shape.vertices()) {
        vertices.emplace(v.index,int(points.size()));
        points.push_back(shape.vertex(v).point);
    }
    for (auto key : shape.edges()) {
        const auto &e=shape.edge(key);
        edgeIds.emplace(key.index,int(edges.size()));
        edges.push_back({vertices.at(shape.edgeStart(key).index),vertices.at(shape.edgeEnd(key).index),
                         e.curve,e.range,e.tolerance});
    }
    std::vector<HistoryLink> newEdges,newVertices;
    std::map<int,std::vector<int>> segments;
    const auto modified=[](int edge){return HistoryLink{0,EntityKind::Edge,edge,HistoryRelation::Modified};};
    for (auto id : shape.faces()) {
        const auto &face=shape.face(id);
        const auto it=std::find_if(bands.begin(),bands.end(),[&](const auto &b){return b.face==id;});
        if (it==bands.end()) {
            Body::BuildFace copy{face.surface,face.sense,{}};
            for (auto loop : face.loops) {
                auto &path=copy.loops.emplace_back();
                for (auto key : shape.loopFins(loop)) {
                    const auto &fin=shape.fin(key);
                    path.push_back({edgeIds.at(fin.edge.index),fin.sense,fin.pcurve,fin.pcurveTolerance});
                }
            }
            faces.push_back(std::move(copy));
            owners.push_back(id.index);
            continue;
        }
        const auto &first=shape.fin(it->ends.front()),&last=shape.fin(it->ends.back());
        const auto &circle=static_cast<const Circle<3> &>(*shape.edge(first.edge).curve);
        const auto &end=static_cast<const Circle<3> &>(*shape.edge(last.edge).curve);
        const bool sector=face.loops.size()==1;
        const auto arc=shape.edge(first.edge).range;
        int start=edgeIds.at(first.edge.index);
        double h0=dot(circle.center()-it->center,pull);
        for (std::size_t k=0;k<it->parallels.size();++k) {
            const auto &branch=it->parallels[k];
            const bool final=k+1==it->parallels.size();
            int finish=edgeIds.at(last.edge.index);
            double h1=dot(end.center()-it->center,pull);
            if (!final) {
                const auto &next=it->parallels[k+1];
                if (branch.rate==next.rate) throw std::domain_error("sformo: paralleli neutri senza cresta");
                h1=(next.radius-branch.radius)/(branch.rate-next.rate);
                const double r=branch.radius+h1*branch.rate;
                if (r<=linearResolution()) throw std::domain_error("sformo: cresta oltre l'asse");
                auto ridge=std::make_shared<Circle<3>>(it->center+h1*pull,circle.xAxis(),circle.yAxis(),r);
                const int v=int(points.size());
                points.push_back(ridge->point(arc.lo));
                const HistoryLink generated{0,EntityKind::Face,id.index,HistoryRelation::Generated};
                if (sector) {
                    points.push_back(ridge->point(arc.hi));
                    for (auto f : {first.sense ? first.previous : first.next,first.sense ? first.next : first.previous})
                        newVertices.push_back({0,EntityKind::Edge,shape.fin(f).edge.index,HistoryRelation::Generated});
                } else newVertices.push_back(generated);
                finish=int(edges.size());
                edges.push_back({v,sector ? v+1 : v,ridge,arc});
                newEdges.push_back(generated);
            }
            if (std::abs(h1-h0)<=linearResolution() ||
                (h0*h1>0. && std::min(std::abs(h0),std::abs(h1))>linearResolution()))
                throw std::domain_error("sformo: invertire il segno per congiungere le fasce di rivoluzione");
            const double semi=std::atan(branch.rate);
            const auto cone=std::make_shared<ConicalSurface>(Frame3(it->center,pull,circle.xAxis()),semi,branch.radius);
            const bool forward=first.sense==(dot(cross(circle.xAxis(),circle.yAxis()),pull)>0.);
            if ((forward==(h1>h0))!=branch.outward)
                throw std::domain_error("sformo: invertire il segno per orientare la fascia di rivoluzione");
            const bool finishSense=final ? last.sense : !first.sense;
            const Body::BuildFin lower{start,first.sense,{}},upper{finish,finishSense,{}};
            if (sector) {
                const auto rail=[&](FinId key,int from,int to) {
                    const auto &fin=shape.fin(key);
                    if (!fin.sense) std::swap(from,to);
                    const auto d=points[to]-points[from];
                    if (norm(d)<=linearResolution()) throw std::domain_error("sformo: bordo laterale degenere");
                    Body::BuildEdge piece{from,to,std::make_shared<Line<3>>(points[from],d),{0.,norm(d)}};
                    const int old=edgeIds.at(fin.edge.index);
                    auto &pieces=segments[old];
                    int index=old;
                    if (pieces.empty()) edges[old]=piece;
                    else {
                        index=int(edges.size());
                        edges.push_back(piece);
                        newEdges.push_back(modified(fin.edge.index));
                    }
                    const bool ascending=key==first.next ? fin.sense : !fin.sense;
                    if (ascending) pieces.push_back(index);
                    else pieces.insert(pieces.begin(),index);
                    return Body::BuildFin{index,fin.sense,{}};
                };
                const auto a=edges[start],b=edges[finish];
                const auto right=rail(first.next,first.sense ? a.end : a.start,finishSense ? b.start : b.end);
                const auto left=rail(first.previous,finishSense ? b.end : b.start,first.sense ? a.start : a.end);
                faces.push_back({cone,forward==(h1>h0),{{lower,right,upper,left}}});
            } else faces.push_back({cone,forward==(h1>h0),{{lower},{upper}}});
            owners.push_back(id.index);
            start=finish;
            h0=h1;
        }
    }
    // I piani di chiusura del settore usano gli stessi bordi divisi,
    // nel verso della fin originale. Il piano puo' precedere il fianco.
    for (auto &face : faces) if (face.surface->type()==SurfaceType::Plane)
        for (auto &path : face.loops) {
            std::vector<Body::BuildFin> split;
            for (const auto &fin : path) {
                auto it=segments.find(fin.edge);
                if (it==segments.end()) split.push_back(fin);
                else {
                    const auto &ids=it->second;
                    for (std::size_t i=0;i<ids.size();++i)
                        split.push_back({ids[fin.sense ? i : ids.size()-1-i],fin.sense,{}});
                }
            }
            path=std::move(split);
        }
    Body out=shape.isSheet() ? Body::buildSheet(points,edges,faces) : Body::build(points,edges,faces);
    for (auto v : shape.vertices()) out.vertex(VertexId(vertices.at(v.index))).tolerance=shape.vertex(v).tolerance;
    if (history) {
        auto links=makeHistory({&source},out);
        for (auto f : out.faces()) links.declareOrigins(EntityKind::Face,f.index,{{0,EntityKind::Face,owners.at(f.index),HistoryRelation::Modified}});
        for (auto e : edgeIds) links.declareOrigins(EntityKind::Edge,e.second,{{0,EntityKind::Edge,e.first,HistoryRelation::Modified}});
        for (auto v : vertices) links.declareOrigins(EntityKind::Vertex,v.second,{{0,EntityKind::Vertex,v.first,HistoryRelation::Modified}});
        for (std::size_t i=0;i<newEdges.size();++i)
            links.declareOrigins(EntityKind::Edge,int(edgeIds.size()+i),{newEdges[i]});
        for (std::size_t i=0;i<newVertices.size();++i)
            links.declareOrigins(EntityKind::Vertex,int(vertices.size()+i),{newVertices[i]});
        *history=std::move(links);
    }
    return out;
}

} // namespace

// Un fianco di rivoluzione tra due paralleli ha una sezione neutra
// circolare. Il verso radiale della normale distingue un foro dal mantello,
// anche se la parametrizzazione del meridiano e' invertita.
std::optional<Body> axialDraft(const Body &source,const std::set<int> &chosen,Vec3 origin,
                              Vec3 pull,double angle,BodyHistory *history) {
    bool revolved=false;
    for (int i : chosen) {
        if (!source.face(FaceId(i)).surface) return {};
        const auto type=source.face(FaceId(i)).surface->type();
        if (type==SurfaceType::Revolution || type==SurfaceType::Sphere || type==SurfaceType::Torus)
            revolved=true;
        else if (type!=SurfaceType::Cone && type!=SurfaceType::Cylinder) return {};
    }
    if (!revolved && !source.isSheet()) return {};
    std::set<int> moved,rails,arcs;
    std::vector<AxialBands> bands;
    Body out=source;
    const auto tol=linearResolution();
    for (int index : chosen) {
        const FaceId id(index);
        const auto &face=source.face(id);
        const auto &s=*face.surface;
        const bool sector=face.loops.size()==1;
        if (!sector && face.loops.size()!=2) return {};
        Vec3 axis,base;
        const auto setAxis=[&](const Frame3 &f){axis=f.zDir();base=f.origin();};
        switch (s.type()) {
        case SurfaceType::Revolution: {
            const auto &rev=static_cast<const RevolutionSurface &>(s);
            axis=rev.axisDirection(); base=rev.axisPoint();
            break;
        }
        case SurfaceType::Sphere: setAxis(static_cast<const SphericalSurface &>(s).frame());break;
        case SurfaceType::Torus: setAxis(static_cast<const ToroidalSurface &>(s).frame());break;
        case SurfaceType::Cylinder: setAxis(static_cast<const CylindricalSurface &>(s).frame());break;
        case SurfaceType::Cone: setAxis(static_cast<const ConicalSurface &>(s).frame());break;
        default: return {};
        }
        if (norm(cross(axis,pull))>angularResolution()) return {};
        const auto center=base+dot(origin-base,pull)*pull;
        std::vector<FinId> ends;
        for (auto loop : face.loops) {
            const auto fins=source.loopFins(loop);
            if (fins.size()!=(sector ? 4u : 1u)) return {};
            for (auto fin : fins) {
                const auto key=source.fin(fin).edge;
                const auto &edge=source.edge(key);
                const auto *c=dynamic_cast<const Circle<3> *>(edge.curve.get());
                const bool parallel=c && norm(cross(cross(c->xAxis(),c->yAxis()),pull))<=angularResolution()
                                  && norm(cross(c->center()-center,pull))<=tol;
                const auto other=source.otherFin(fin);
                if (other.valid()) {
                    const auto &cap=*source.face(source.finFace(other)).surface;
                    if (cap.type()!=SurfaceType::Plane) return {};
                    const auto &frame=static_cast<const Plane &>(cap).frame();
                    if (parallel) {
                        if (norm(cross(frame.zDir(),pull))>angularResolution()) return {};
                    } else if (std::abs(dot(frame.zDir(),pull))>angularResolution() ||
                               std::abs(dot(frame.zDir(),center-frame.origin()))>tol) return {};
                }
                if (parallel) {
                    if (!sector && std::abs(edge.range.length()-kTwoPi)>angularResolution()) return {};
                    ends.push_back(fin);
                } else if (sector) rails.insert(key.index);
                else return {};
            }
        }
        if (ends.size()!=2) return {};
        const auto &rim=source.edge(source.fin(ends.front()).edge);
        const auto &circle=static_cast<const Circle<3> &>(*rim.curve);
        const auto radialDirection=normalized(circle.point(rim.range.lo+.5*rim.range.length())-circle.center());
        std::vector<Parallel> parallels;
        double radius=0.;
        bool outward=face.sense;
        if (s.type()==SurfaceType::Cylinder) radius=static_cast<const CylindricalSurface &>(s).radius();
        else if (s.type()==SurfaceType::Cone) {
            const auto &cone=static_cast<const ConicalSurface &>(s);
            radius=cone.referenceRadius()+dot(center-base,axis)*std::tan(cone.semiAngle());
        } else {
            const auto meridian=s.uIso(0.);
            if (!meridian || !s.vDomain().isFinite()) return {};
            const auto roots=planeRoots(*meridian,s.vDomain(),pull,dot(origin,pull),tol);
            if (!roots.coincident.empty()) return {};
            for (double t : roots.parameters) {
                const auto p=meridian->point(t);
                const auto sample=center+norm(p-center)*radialDirection;
                if (classifyPointOnFace(source,id,sample,tol)==PointLocation::Outside) continue;
                const auto delta=p-center;
                if (norm(delta)<=tol) return {};
                if (std::any_of(parallels.begin(),parallels.end(),[&](const auto &branch){
                    return std::abs(norm(delta)-branch.radius)<=tol;
                })) continue;
                const auto radial=dot(s.normal(0.,t),normalized(delta))*(face.sense ? 1. : -1.);
                radius=norm(delta);
                const auto add=[&](bool outer) {
                    parallels.push_back({radius,std::tan(outer ? -angle : angle),outer});
                };
                if (std::abs(radial)<=angularResolution()) {
                    // In una radice doppia il parallelo e' gia' la cresta.
                    // La curvatura assiale distingue le due normali laterali.
                    if (dot(s.normal(0.,t),pull)*angle*(face.sense ? 1. : -1.)<=0.)
                        throw std::domain_error("sformo: invertire il segno per conservare i lati del parallelo tangente");
                    Vec3 jet[3];
                    meridian->evaluate(t,2,jet);
                    const double bend=dot(jet[2],axis)*(face.sense ? 1. : -1.);
                    if (std::abs(bend)<=angularResolution()*norm(jet[2]) ||
                        t<=s.vDomain().lo || t>=s.vDomain().hi) return {};
                    add(bend<0.);
                    add(bend>0.);
                } else {
                    outward=radial>0.;
                    add(outward);
                }
            }
        }
        if (radius<=tol) throw std::domain_error("sformo: manca un parallelo neutro regolare sul fianco");
        if (parallels.empty()) parallels.push_back({radius,std::tan(outward ? -angle : angle),outward});
        if (parallels.size()>1) {
            if (s.type()!=SurfaceType::Revolution || s.isVPeriodic()) return {};
            const auto &first=source.edge(source.fin(ends.front()).edge);
            const auto &c=static_cast<const Circle<3> &>(*first.curve);
            const auto p=s.point(0.,s.vDomain().lo);
            if (std::abs(norm(p-c.center())-c.radius())>tol || std::abs(dot(p-c.center(),pull))>tol)
                std::reverse(ends.begin(),ends.end());
            bands.push_back({id,center,ends,parallels});
        }
        const double semi=outward ? -angle : angle;
        for (auto fin : ends) {
            const auto key=source.fin(fin).edge;
            auto &edge=out.edge(key);
            const auto &c=static_cast<const Circle<3> &>(*source.edge(key).curve);
            const auto &branch=fin==ends.front() ? parallels.front() : parallels.back();
            const double r=branch.radius+dot(c.center()-center,pull)*branch.rate;
            if (r<=tol) throw std::domain_error("sformo: il fianco raggiunge l'asse di rivoluzione");
            edge.curve=std::make_shared<Circle<3>>(c.center(),c.xAxis(),c.yAxis(),r);
            arcs.insert(key.index);
            moved.insert(out.edgeStart(key).index);
            moved.insert(out.edgeEnd(key).index);
            out.vertex(out.edgeStart(key)).point=edge.curve->point(edge.range.lo);
            out.vertex(out.edgeEnd(key)).point=edge.curve->point(edge.range.hi);
            for (auto f : {fin,source.otherFin(fin)}) if (f.valid()) {
                out.fin(f).pcurve.reset();
                out.fin(f).pcurveTolerance=0.;
            }
        }
        out.face(id).surface=std::make_shared<ConicalSurface>(Frame3(center,pull,circle.xAxis()),semi,radius);
        out.face(id).sense=outward;
    }
    // I due meridiani del settore diventano generatrici. Aggiornare le
    // chiusure radiali solo dopo aver mosso anche l'eventuale foro.
    for (auto key : out.edges()) {
        const auto a=out.edgeStart(key),b=out.edgeEnd(key);
        if (arcs.count(key.index) || (!moved.count(a.index) && !moved.count(b.index))) continue;
        auto &edge=out.edge(key);
        const auto p=out.vertex(a).point,d=out.vertex(b).point-p;
        if (!rails.count(key.index)) {
            if (edge.curve->type()!=CurveType::Line) return {};
            if (dot(d,edge.curve->derivative(edge.range.lo))<=tol)
                throw std::domain_error("sformo: bordo radiale invertito");
        }
        if (norm(d)<=tol) throw std::domain_error("sformo: generatrice degenere");
        edge.curve=std::make_shared<Line<3>>(p,d);
        edge.range={0.,norm(d)};
        for (auto f : {edge.forward,edge.backward}) if (f.valid()) {
            out.fin(f).pcurve.reset();
            out.fin(f).pcurveTolerance=0.;
        }
    }
    // Su una base anulare i cerchi possono scambiarsi di posto senza
    // incrociarsi sulla base finale. Verificare anche l'ordine iniziale.
    for (auto f : source.faces()) {
        const auto &face=source.face(f);
        if (face.surface->type()!=SurfaceType::Plane || face.loops.size()<2) continue;
        std::vector<EdgeId> rims;
        for (auto loop : face.loops) {
            const auto fins=source.loopFins(loop);
            if (fins.size()!=1) continue;
            const auto key=source.fin(fins.front()).edge;
            const auto *c=dynamic_cast<const Circle<3> *>(source.edge(key).curve.get());
            if (!c) continue;
            for (auto old : rims) {
                if (!arcs.count(key.index) && !arcs.count(old.index)) continue;
                const auto &d=static_cast<const Circle<3> &>(*source.edge(old).curve);
                const double gap=distance(c->center(),d.center());
                const double r=static_cast<const Circle<3> &>(*out.edge(key).curve).radius();
                const double q=static_cast<const Circle<3> &>(*out.edge(old).curve).radius();
                const bool nested=gap<std::abs(c->radius()-d.radius());
                const double free=nested ? (c->radius()>d.radius() ? r-q : q-r)-gap : gap-r-q;
                if (free<=tol) throw std::domain_error("sformo: i paralleli della base si sovrappongono");
            }
            rims.push_back(key);
        }
    }
    BodyHistory changes;
    if (!bands.empty()) out=splitBands(source,out,bands,pull,history ? &changes : nullptr);
    if (computePCurves(out)!=0 || !checkBody(out,{true,true}).empty() ||
        (!out.isSheet() && !(massProperties(out).volume>tol*tol*tol)))
        throw std::domain_error("sformo: profilo di rivoluzione non valido");
    if (history) *history=bands.empty() ? detail::indexHistory(source,out) : std::move(changes);
    return out;
}
}

#include "fk_draft_profile.h"
#include "fk_draft_convex.h"
#include "fk_body_check.h"
#include "fk_intersect.h"
#include "fk_curve_ops.h"
#include "fk_profile.h"
#include "fk_offset.h"
#include "fk_pcurve.h"
#include "fk_precision.h"
#include <algorithm>
#include <array>
#include <map>
#include <stdexcept>

namespace ForgeCad::Kernel::detail {
namespace {
void require(bool ok,const char *reason) {
    if (!ok) throw std::domain_error(reason);
}

struct ContactSide {
    FinId cap;
    const Surface &wall;
    double start,end;  // parametri del bordo 3D ordinati lungo il contatto
};

// Le superfici hanno la stessa coordinata di quota. Su una sola base
// si fissa la media dei due avanzamenti normalizzati: una delle ascisse
// puo' tornare indietro. Tra basi opposte si fissa invece la quota.
struct Intersection {
    const Surface &a,&b;
    Vec3 pull;
    Vec3 first,last;
    bool through;
    std::map<double,Vec3> cache;

    Vec3 solve(double t) {
        auto found=cache.find(t);
        if (found!=cache.end()) return found->second;
        const Vec3 guess=first+t*(last-first);
        double u=guess.x(),v=guess.y(),h=guess.z();
        for (int step=0;step<32;++step) {
            Vec3 x[4],y[4];
            a.evaluate(u,h,1,x);
            b.evaluate(v,h,1,y);
            const Vec3 gap=y[0]-x[0];
            if (norm(cross(gap,pull))<=.0001*linearResolution() && norm(gap)<=.1*linearResolution()) {
                require(a.vDomain().contains(h,linearResolution()) && b.vDomain().contains(h,linearResolution())
                        && b.uDomain().contains(v),"sformo: il contatto esce dai due fianchi");
                return cache.emplace(t,Vec3{u,v,h}).first->second;
            }
            const double ratio=through ? 0. : (last.x()-first.x())/(last.y()-first.y());
            const Vec3 dv=-y[2]-ratio*x[2], dh=through ? x[2] : x[1]-y[1];
            const double det=dot(pull,cross(dv,dh));
            require(std::abs(det)>angularResolution()*norm(dv)*norm(dh),
                    "sformo: il contatto tra i fianchi e' tangente");
            const double deltaV=dot(pull,cross(gap,dh))/det;
            const double deltaH=dot(pull,cross(dv,gap))/det;
            bool improved=false;
            for (double k=1.;k>=1./4096.;k*=.5) {
                const double nv=v+k*deltaV, nh=through ? h : h+k*deltaH, nu=through ? u+k*deltaH : u-k*ratio*deltaV;
                if (!a.uDomain().contains(nu)) continue;
                if (!b.uDomain().contains(nv) || !a.vDomain().contains(nh,linearResolution())) continue;
                if (distance(a.point(nu,nh),b.point(nv,nh))>=norm(gap)) continue;
                u=nu; v=nv; h=nh; improved=true;
                break;
            }
            require(improved,"sformo: contatto fuori dal dominio delle pareti");
        }
        throw std::domain_error("sformo: intersezione dei fianchi non convergente");
    }
};

void removeEndpoints(const Body &shape,FinId i,FinId j,CurveCurveIntersection &hits) {
    const auto &a=shape.fin(i),&b=shape.fin(j);
    const auto &ea=shape.edge(a.edge);
    // Apici comuni dei tratti gia' tagliati: non sono nuovi contatti.
    auto &points=hits.points;
    points.erase(std::remove_if(points.begin(),points.end(),[&](const auto &hit) {
        // Su un apice tangente lo scarto lungo la tangente puo' superare
        // la risoluzione. Verifica la separazione trasversale del tratto.
        const auto &eb=shape.edge(b.edge);
        const auto same=[&](bool endA) {
            const double s=endA==a.sense ? ea.range.hi : ea.range.lo;
            const double t=endA==b.sense ? eb.range.lo : eb.range.hi;
            for (double k : {.25,.5,.75,1.})
                if (distance(ea.curve->point(s+k*(hit.s-s)),eb.curve->point(t+k*(hit.t-t)))>linearResolution())
                    return false;
            return true;
        };
        return (a.next==j && same(true)) || (b.next==i && same(false));
    }),points.end());
}

Body trimPair(const Body &shape,FaceId cap,std::array<ContactSide,2> pair,
              Vec3 pull,std::map<int,int> &owners) {
    // Quando lo stesso collo e' gia' chiuso sull'altra base, i due
    // estremi proseguono separatamente lungo la quota fino a quella base.
    std::vector<ContactSide> cuts{pair[0],pair[1]};
    const bool touch=pair[0].start==pair[0].end;
    const auto wallId=[&](FinId id){return shape.finFace(shape.otherFin(id));};
    const auto uv=[&](FinId id,double t){return shape.fin(shape.otherFin(id)).pcurve->point(t);};
    FaceId opposite;
    if (!touch) for (auto other : shape.faces()) {
        const auto &face=shape.face(other);
        if (other==cap || face.surface->type()!=SurfaceType::Plane || face.loops.empty() ||
            norm(cross(face.surface->normal(0,0),pull))>angularResolution()) continue;
        FinId ids[2];
        for (auto id : shape.loopFins(face.loops.front()))
            for (int i : {0,1}) if (wallId(id)==wallId(pair[i].cap)) ids[i]=id;
        if (!ids[0].valid() || !ids[1].valid()) continue;
        const auto &a=shape.fin(ids[0]),&b=shape.fin(ids[1]);
        auto hits=intersectCurves(*a.pcurve,shape.edge(a.edge).range,*b.pcurve,shape.edge(b.edge).range,linearResolution());
        removeEndpoints(shape,ids[0],ids[1],hits);
        const auto first=uv(pair[0].cap,pair[0].start);
        if (std::abs(uv(ids[0],shape.edge(a.edge).range.lo).y()-first.y())<=linearResolution()) continue;
        if (hits.points.empty()) continue;
        require(!hits.overlap && hits.points.size()%2==0,"sformo: contatti non abbinabili tra le basi");
        // I colli non si chiudono necessariamente alla stessa quota.
        // Abbina solo intervalli sovrapposti su entrambi i fianchi.
        std::sort(hits.points.begin(),hits.points.end(),[](const auto &p,const auto &q){return p.s<q.s;});
        const auto overlaps=[&](int side,double s,double t) {
            const auto &c=pair[side];
            const double p=uv(c.cap,c.start).x(),q=uv(c.cap,c.end).x();
            const double l=uv(ids[side],s).x(),r=uv(ids[side],t).x();
            return std::max(std::min(p,q),std::min(l,r))<std::min(std::max(p,q),std::max(l,r));
        };
        int match=-1;
        for (int i=0;i<int(hits.points.size());i+=2) {
            const auto &x=hits.points[i],&y=hits.points[i+1];
            if (!overlaps(0,x.s,y.s) || !overlaps(1,x.t,y.t)) continue;
            require(match<0,"sformo: piu' creste confluiscono nello stesso intervallo");
            match=i;
        }
        if (match<0) continue;
        auto x=hits.points[match],y=hits.points[match+1];
        const auto ordered=[&](FinId id,double s,double t){return uv(id,s).x()<uv(id,t).x();};
        if (ordered(ids[0],x.s,y.s)!=ordered(pair[0].cap,pair[0].start,pair[0].end)) std::swap(x,y);
        require(ordered(ids[1],x.t,y.t)==ordered(pair[1].cap,pair[1].start,pair[1].end),
                "sformo: creste incrociate tra le basi");
        cuts.push_back({ids[0],pair[0].wall,x.s,y.s});
        cuts.push_back({ids[1],pair[1].wall,x.t,y.t});
        opposite=other;
        break;
    }
    const bool through=opposite.valid();
    const auto coords=[&](int level,int endpoint) {
        const auto &a=cuts[2*level],&b=cuts[2*level+1];
        const auto p=uv(a.cap,endpoint ? a.end : a.start);
        return Vec3{p.x(),uv(b.cap,endpoint ? b.end : b.start).x(),p.y()};
    };
    const Interval range{0.,1.};
    const double tol=linearResolution();
    std::vector<Vec3> points(touch ? 1 : through ? 4 : 2);
    std::vector<Body::BuildEdge> edges;
    CurvePtr<2> paths[2][2];
    double deviations[2][2]{};
    if (touch) {
        const auto p=coords(0,0);
        points[0]=pair[0].wall.point(p.x(),p.z());
    } else for (int k=0;k<(through ? 2 : 1);++k) {
        Intersection path{pair[0].wall,pair[1].wall,pull,coords(0,k),through ? coords(1,k) : coords(0,1),through,{}};
        const auto spatial=[&](double t) {
            const auto p=path.solve(t);
            return path.a.point(p.x(),p.z());
        };
        require(through || std::abs(path.last.y()-path.first.y())>kMachineEpsilon*path.b.uDomain().length(),
                "sformo: estremi della cresta indistinguibili");
        const int end=through ? k+2 : 1;
        points[k]=spatial(0.);
        points[end]=spatial(1.);
        auto seam=fitCurve(spatial,range,{},tol*.1);
        edges.push_back({k,end,seam,range});
        for (int side : {0,1}) {
            const auto params=fitCurve([&](double t) {
                const auto p=path.solve(t);
                return Vec3{p[side],p.z(),0.};
            },range,{},tol*.005);
            std::vector<Vec2> poles;
            for (auto p : params->poles()) poles.push_back({p.x(),p.y()});
            paths[k][side]=std::make_shared<BSplineCurve<2>>(params->degree(),params->knots(),std::move(poles));
            deviations[k][side]=pcurveDeviation(pair[side].wall,*seam,*paths[k][side],range);
            require(deviations[k][side]<=tol,"sformo: curva di contatto fuori tolleranza");
        }
    }
    std::vector<Body::BuildFace> faces;
    std::vector<int> parents;
    std::map<int,int> vertices,edgeIds;
    for (auto v : shape.vertices()) {
        vertices[v.index]=int(points.size());
        points.push_back(shape.vertex(v).point);
    }
    const auto index=[&](FinId fin) {
        for (int i=0;i<int(cuts.size());++i) if (shape.fin(fin).edge==shape.fin(cuts[i].cap).edge) return i;
        return -1;
    };
    std::array<std::array<int,2>,4> pieces{};
    for (auto id : shape.edges()) {
        const auto &edge=shape.edge(id);
        const int start=vertices.at(shape.edgeStart(id).index),end=vertices.at(shape.edgeEnd(id).index);
        const int i=index(edge.forward);
        if (i<0) {
            edgeIds[id.index]=int(edges.size());
            edges.push_back({start,end,edge.curve,edge.range,edge.tolerance});
            continue;
        }
        const int lo=touch || cuts[i].start<cuts[i].end ? 0 : 1;
        const double t0=std::min(cuts[i].start,cuts[i].end),t1=std::max(cuts[i].start,cuts[i].end);
        require(t0>edge.range.lo && t1<edge.range.hi,"sformo: contatto al vertice del profilo");
        pieces[i][0]=int(edges.size());
        edges.push_back({start,2*(i/2)+lo,edge.curve,{edge.range.lo,t0},edge.tolerance});
        pieces[i][1]=int(edges.size());
        edges.push_back({touch ? 0 : 2*(i/2)+1-lo,end,edge.curve,{t1,edge.range.hi},edge.tolerance});
    }
    using Loop=std::vector<Body::BuildFin>;
    for (auto f : shape.faces()) {
        const auto &face=shape.face(f);
        Body::BuildFace copy{face.surface,face.sense,{}};
        const bool base=f==cap || f==opposite;
        const bool wall=through && (f==wallId(pair[0].cap) || f==wallId(pair[1].cap));
        const auto firstHalf=faces.size();
        for (auto loop : face.loops) {
            const bool split=(base || wall) && loop==face.loops.front();
            Loop current;
            int region=0;
            Loop halves[2];
            for (auto finId : shape.loopFins(loop)) {
                const auto &fin=shape.fin(finId);
                const int side=index(finId);
                const auto append=[&](int edge) {
                    (split ? halves[region] : current).push_back({edge,fin.sense,fin.pcurve,fin.pcurveTolerance});
                };
                if (side<0) append(edgeIds.at(fin.edge.index));
                else {
                    append(pieces[side][fin.sense ? 0 : 1]);
                    const bool forward=fin.sense==(cuts[side].start<cuts[side].end);
                    if (wall) {
                        const int k=forward ? 0 : 1;
                        halves[region].push_back({k,side<2,paths[k][side%2],deviations[k][side%2]});
                    } else if (!base && !touch)
                        current.push_back({0,forward,paths[0][side],deviations[0][side]});
                    if (split) region=1-region;
                    append(pieces[side][fin.sense ? 1 : 0]);
                }
            }
            if (split) {
                for (auto &half : halves) {
                    require(half.size()>=2,"sformo: sezione divisa degenere");
                    faces.push_back({face.surface,face.sense,{std::move(half)}});
                    parents.push_back(owners.at(f.index));
                }
            } else if (base) {
                // Il foro resta intero soltanto se non interseca alcuna
                // delle nuove frontiere e appartiene a una sola regione.
                const auto &probe=current.front();
                const auto q=probe.pcurve->point(edges[probe.edge].range.lo);
                int owner=-1;
                for (int i=0;i<2;++i) {
                    ProfileLoop outer;
                    for (const auto &fin : faces[firstHalf+i].loops.front()) {
                        const auto r=edges[fin.edge].range;
                        for (const auto &hole : current) {
                            auto hits=intersectCurves(*fin.pcurve,r,*hole.pcurve,edges[hole.edge].range,tol);
                            require(hits.points.empty() && !hits.overlap,"sformo: la cresta attraversa un foro");
                        }
                        outer.segments.push_back({fin.sense ? fin.pcurve : reversedCurve(fin.pcurve),
                                                  fin.sense ? r : Interval{-r.hi,-r.lo}});
                    }
                    if (windingNumber(outer,q)!=0) {
                        require(owner<0,"sformo: foro tra due regioni curve");
                        owner=i;
                    }
                }
                require(owner>=0,"sformo: foro fuori dalla base divisa");
                faces[firstHalf+owner].loops.push_back(std::move(current));
            } else copy.loops.push_back(std::move(current));
        }
        if (!base && !wall) { faces.push_back(std::move(copy)); parents.push_back(owners.at(f.index)); }
    }
    Body result=Body::build(points,edges,faces);
    owners.clear();
    for (auto f : result.faces()) owners.emplace(f.index,parents.at(f.index));
    return result;
}

std::optional<Body> nextContact(const Body &shape,const std::set<int> &moving,
                                Vec3 pull,std::map<int,int> &owners) {
    for (auto cap : shape.faces()) {
        const auto &face=shape.face(cap);
        if (face.surface->type()!=SurfaceType::Plane || face.loops.empty() ||
            norm(cross(face.surface->normal(0,0),pull))>angularResolution()) continue;
        std::vector<FinId> fins;
        for (auto id : shape.loopFins(face.loops.front())) {
            const auto other=shape.finFace(shape.otherFin(id));
            if (moving.count(owners.at(other.index)) && shape.face(other).surface->type()==SurfaceType::BSpline) fins.push_back(id);
        }
        for (std::size_t i=0;i<fins.size();++i) for (std::size_t j=i+1;j<fins.size();++j) {
            const auto &a=shape.fin(fins[i]),&b=shape.fin(fins[j]);

            const auto &ea=shape.edge(a.edge), &eb=shape.edge(b.edge);
            if (!curveBox(*ea.curve,ea.range).padded(linearResolution()).overlaps(curveBox(*eb.curve,eb.range))) continue;
            auto hits=intersectCurves(*a.pcurve,ea.range,*b.pcurve,eb.range,linearResolution());
            removeEndpoints(shape,fins[i],fins[j],hits);
            auto &points=hits.points;
            require(!hits.overlap,"sformo: fianchi sovrapposti sulla base");
            if (hits.points.empty()) continue;
            std::sort(hits.points.begin(),hits.points.end(),[](const auto &p,const auto &q){ return p.s<q.s; });
            auto x=hits.points.front();
            {
                // Al primo contatto il bordo comune si riduce a un vertice.
                // Verificare tangenza e coincidenza prima di dividere le due
                // curve senza introdurre un bordo di lunghezza nulla.
                for (auto hit : points) {
                    const auto seed=hit;
                    if (norm(cross(normalized(ea.curve->derivative(hit.s)),
                                   normalized(eb.curve->derivative(hit.t))))>.01) continue;
                    Vec3 p[3],q[3];
                    for (int k=0;k<12;++k) {
                        ea.curve->evaluate(hit.s,2,p);
                        eb.curve->evaluate(hit.t,2,q);
                        const auto dir=normalized(p[1]);
                        const double f=dot(p[0]-q[0],dir),g=dot(pull,cross(p[1],q[1]));
                        if (std::abs(g)<=angularResolution()*norm(p[1])*norm(q[1]) &&
                            std::abs(f)<=linearResolution()*.01) break;
                        const double a1=norm(p[1]),a2=-dot(q[1],dir);
                        const double b1=dot(pull,cross(p[2],q[1])),b2=dot(pull,cross(p[1],q[2]));
                        const double det=a1*b2-a2*b1;
                        if (std::abs(det)<=kMachineEpsilon*(std::abs(a1*b2)+std::abs(a2*b1))) break;
                        const double s=hit.s+(a2*g-b2*f)/det,t=hit.t+(b1*f-a1*g)/det;
                        if (!ea.range.contains(s) || !eb.range.contains(t)) break;
                        hit.s=s; hit.t=t;
                    }
                    ea.curve->evaluate(hit.s,1,p);
                    eb.curve->evaluate(hit.t,1,q);
                    if (distance(ea.curve->point(.5*(seed.s+hit.s)),eb.curve->point(.5*(seed.t+hit.t)))>linearResolution() ||
                        distance(p[0],q[0])>linearResolution() ||
                        norm(cross(normalized(p[1]),normalized(q[1])))>angularResolution()) continue;
                    const auto wall=[&](FinId id)->const Surface & {return *shape.face(shape.finFace(shape.otherFin(id))).surface;};
                    return trimPair(shape,cap,{{{fins[i],wall(fins[i]),hit.s,hit.s},
                                               {fins[j],wall(fins[j]),hit.t,hit.t}}},pull,owners);
                }
                require(points.size()%2==0,"sformo: intersezione incompleta sulla base");
            }
            auto y=hits.points[1];
            // Le pcurve sul piano sono approssimate. Riporta i due estremi
            // sulle curve 3D prima di seguire il contatto verso l'interno.
            for (auto *hit : {&x,&y}) {
                for (int step=0;step<12;++step) {
                    const auto gap=eb.curve->point(hit->t)-ea.curve->point(hit->s);
                    const auto du=ea.curve->derivative(hit->s),dv=-eb.curve->derivative(hit->t);
                    const double det=dot(pull,cross(du,dv));
                    require(std::abs(det)>angularResolution()*norm(du)*norm(dv),
                            "sformo: contatto tangente sulla base");
                    if (norm(gap)<=.00001*linearResolution()) break;
                    hit->s+=dot(pull,cross(gap,dv))/det;
                    hit->t+=dot(pull,cross(du,gap))/det;
                    require(ea.range.contains(hit->s) && eb.range.contains(hit->t),
                            "sformo: intersezione oltre il bordo della base");
                }
            }
            if ((x.s<y.s)!=a.sense) std::swap(x,y);
            require((x.t<y.t)!=b.sense,"sformo: contorni incrociati nello stesso verso");
            const auto wall=[&](FinId id)->const Surface & {return *shape.face(shape.finFace(shape.otherFin(id))).surface;};
            return trimPair(shape,cap,{{{fins[i],wall(fins[i]),x.s,y.s},
                                             {fins[j],wall(fins[j]),x.t,y.t}}},pull,owners);
        }
    }
    return {};
}
}

std::optional<Body> draftWallContact(const Body &source,Body &shape,const std::set<int> &moving,
                                    Vec3 pull,BodyHistory &history) {
    if (shape.isSheet() || moving.size()<2 || computePCurves(shape)!=0) return {};
    std::map<int,int> owners;
    for (auto f : shape.faces()) owners.emplace(f.index,f.index);
    auto result=nextContact(shape,moving,pull,owners);
    if (!result) return {};
    // Ogni taglio elimina un intervallo da entrambi i bordi. Soltanto
    // dopo l'ultimo taglio le basi sono prive di auto-intersezioni.
    while (auto next=nextContact(*result,moving,pull,owners)) result=std::move(next);
    const auto issues=checkBody(*result,{true,true});
    if (!issues.empty()) throw std::domain_error("sformo: contatto non valido: "+issues.front().message);
    std::vector<int> parents;
    for (auto f : result->faces()) parents.push_back(owners.at(f.index));
    history=draftIncidenceHistory(source,*result,parents);
    return result;
}
}

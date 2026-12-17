#include "fk_bernstein.h"
#include "fk_nurbs.h"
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
// Una radice doppia può apparire come due intersezioni vicine.
// Risolvi insieme coincidenza lungo la tangente e parallelismo,
// poi verifica le distanze senza ampliare la tolleranza lineare.
bool refineDraftTouch(const Edge &ea,const Edge &eb,Vec3 normal,double &u,double &v) {
    const auto accepts=[](const Edge &edge,double value) {
        return edge.range.contains(value) || (edge.curve->isPeriodic() &&
               std::abs(edge.range.length()-edge.curve->period())<=angularResolution());
    };
    const double start=u,end=v;
    if (norm(cross(normalized(ea.curve->derivative(u)),
                   normalized(eb.curve->derivative(v))))>.01) return false;
    Vec3 p[3],q[3];
    for (int k=0;k<12;++k) {
        ea.curve->evaluate(u,2,p);
        eb.curve->evaluate(v,2,q);
        const auto dir=normalized(p[1]);
        const double f=dot(p[0]-q[0],dir),g=dot(normal,cross(p[1],q[1]));
        if (std::abs(g)<=angularResolution()*norm(p[1])*norm(q[1]) &&
            std::abs(f)<=linearResolution()*.01) break;
        const double a1=norm(p[1]),a2=-dot(q[1],dir);
        const double b1=dot(normal,cross(p[2],q[1])),b2=dot(normal,cross(p[1],q[2]));
        const double det=a1*b2-a2*b1;
        if (std::abs(det)<=kMachineEpsilon*(std::abs(a1*b2)+std::abs(a2*b1))) break;
        const double s=u+(a2*g-b2*f)/det,t=v+(b1*f-a1*g)/det;
        if (!accepts(ea,s) || !accepts(eb,t)) break;
        u=s; v=t;
    }
    ea.curve->evaluate(u,1,p);
    eb.curve->evaluate(v,1,q);
    if (distance(ea.curve->point(.5*(start+u)),eb.curve->point(.5*(end+v)))>linearResolution() ||
        distance(p[0],q[0])>linearResolution() ||
        norm(cross(normalized(p[1]),normalized(q[1])))>angularResolution()) return false;
    const auto wrap=[](const Edge &edge,double &value) {
        if (value<edge.range.lo) value+=edge.curve->period();
        if (value>edge.range.hi) value-=edge.curve->period();
        return edge.range.contains(value);
    };
    return wrap(ea,u) && wrap(eb,v);
}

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

// Un collo di ordine elevato può saturare la suddivisione del calcolo
// 2D. Accetta un solo contatto se una retta di appoggio separa davvero
// le due curve. Si verificano gli estremi delle quote omogenee di ogni campata.
CurveCurveIntersection capIntersections(const Body &shape,const Fin &a,const Fin &b,Vec3 pull) {
    const auto &ea=shape.edge(a.edge),&eb=shape.edge(b.edge);
    const double tol=linearResolution();
    try {
        auto found=intersectCurves(*a.pcurve,ea.range,*b.pcurve,eb.range,tol);
        if (!found.overlap) return found;
        throw std::domain_error("sformo: fianchi sovrapposti sulla base");
    } catch (const std::domain_error &) {
        if (ea.curve->type()!=CurveType::BSpline || eb.curve->type()!=CurveType::BSpline) throw;
        const auto side=[&](const Edge &edge,Vec3 p,Vec3 normal) {
            double peak=0.;
            for (const auto &piece : rationalBezierPieces(*edge.curve,edge.range)) {
                std::vector<double> heights;
                double minWeight=piece.weight(0);
                for (int i=0;i<piece.poleCount();++i) {
                    const double h=dot(piece.poles()[i]-p,normal);
                    minWeight=std::min(minWeight,piece.weight(i));
                    heights.push_back(piece.weight(i)*h);
                }
                const BernsteinPolynomial h(heights);
                auto extrema=h.derivative().roots();
                extrema.push_back(0.);
                extrema.push_back(1.);
                double local=0.;
                for (double t : extrema) {
                    const double value=h.evaluate(t)/minWeight;
                    if (value< -tol) return false;
                    local=std::max(local,std::abs(value));
                }
                if (local<=kMachineEpsilon) return false;
                peak=std::max(peak,local);
            }
            return peak>tol;
        };
        // Dopo la divisione il vertice è già condiviso. Non cercare
        // una seconda radice sullo stesso tratto quasi tangente.
        for (auto v : {shape.edgeStart(a.edge),shape.edgeEnd(a.edge)}) {
            if (v!=shape.edgeStart(b.edge) && v!=shape.edgeEnd(b.edge)) continue;
            const auto p=shape.vertex(v).point;
            const double t=v==shape.edgeStart(a.edge) ? ea.range.lo : ea.range.hi;
            const auto n=normalized(cross(pull,ea.curve->derivative(t)));
            for (auto normal : {n,-n}) if (side(ea,p,normal) && side(eb,p,-normal)) return {};
        }
        auto seeds=ea.curve->breakpoints(ea.range);
        const auto count=seeds.size();
        for (std::size_t k=1;k<count;++k) for (double f : {.25,.5,.75})
            seeds.push_back(seeds[k-1]+f*(seeds[k]-seeds[k-1]));
        seeds.insert(seeds.begin(),{ea.range.lo,ea.range.hi,ea.range.lo+.5*ea.range.length()});
        std::optional<CurveCurvePoint> best;
        double error=tol;
        for (double s : seeds) {
            const auto dir=normalized(ea.curve->derivative(s));
            const auto p=ea.curve->point(s);
            const auto roots=planeRoots(*eb.curve,eb.range,dir,dot(p,dir),tol*.001);
            for (auto t : roots.parameters) {
                double u=s;
                if (!refineDraftTouch(ea,eb,pull,u,t)) continue;
                const auto q=ea.curve->point(u);
                const auto n=normalized(cross(pull,ea.curve->derivative(u)));
                const double gap=distance(q,eb.curve->point(t));
                // A parità numerica privilegia il nodo del profilo.
                if (best && gap+tol*.0001>=error) continue;
                for (auto normal : {n,-n}) if (side(ea,q,normal) && side(eb,q,-normal)) {
                    error=gap;
                    best=CurveCurvePoint{u,t,a.pcurve->point(u)};
                }
            }
        }
        if (best) return {{*best},false};
        throw;
    }
}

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

Vec3 traceRidge(Intersection &path,int k,int end,std::vector<Body::BuildEdge> &edges,
                std::array<CurvePtr<2>,2> &paths,std::array<double,2> &deviations) {
    const Interval range{0.,1.};
    const double tol=linearResolution();
    const auto spatial=[&](double t) {
        const auto p=path.solve(t);
        return path.a.point(p.x(),p.z());
    };
    require(path.through || std::abs(path.last.y()-path.first.y())>kMachineEpsilon*path.b.uDomain().length(),
            "sformo: estremi della cresta indistinguibili");
    const auto start=spatial(0.);
    std::vector<double> breaks{0.,1.};
    for (int side : {0,1}) {
        const auto &wall=side ? path.b : path.a;
        const auto v=wall.vDomain();
        const auto curve=wall.vIso(v.lo+.5*v.length());
        const auto u=wall.uDomain();
        for (double knot : wall.uBreakpoints(u)) {
            if ((path.first[side]-knot)*(path.last[side]-knot)>=0.) continue;
            Vec3 l[2],r[2];
            curve->evaluateLeft(knot,1,l);
            curve->evaluate(knot,1,r);
            if (distance(normalized(l[1]),normalized(r[1]))<=angularResolution()) continue;
            double lo=0.,hi=1.;
            for (int i=0;i<48;++i) {
                const double t=.5*(lo+hi);
                if ((path.solve(t)[side]<knot)==(path.first[side]<knot)) lo=t;
                else hi=t;
            }
            breaks.push_back(.5*(lo+hi));
        }
    }
    std::sort(breaks.begin(),breaks.end());
    breaks.erase(std::unique(breaks.begin(),breaks.end(),[](double a,double b) {
        return b-a<1.e-12;
    }),breaks.end());
    auto seam=fitCurve(spatial,range,breaks,tol*.1);
    edges.push_back({k,end,seam,range});
    for (int side : {0,1}) {
        const auto params=fitCurve([&](double t) {
            const auto p=path.solve(t);
            return Vec3{p[side],p.z(),0.};
        },range,breaks,tol*.005);
        std::vector<Vec2> poles;
        for (auto p : params->poles()) poles.push_back({p.x(),p.y()});
        paths[side]=std::make_shared<BSplineCurve<2>>(params->degree(),params->knots(),std::move(poles));
        deviations[side]=pcurveDeviation((side ? path.b : path.a),*seam,*paths[side],range);
        require(deviations[side]<=tol,"sformo: curva di contatto fuori tolleranza");
    }
    return start;
}

void assignHole(std::vector<Body::BuildFin> current,const std::vector<Body::BuildEdge> &edges,
                std::vector<Body::BuildFace> &faces,std::size_t first) {
    const double tol=linearResolution();
    // Il foro resta intero soltanto se non interseca alcuna
    // delle nuove frontiere e appartiene a una sola regione.
    const auto &probe=current.front();
    const auto q=probe.pcurve->point(edges[probe.edge].range.lo);
    auto owner=faces.size();
    for (auto i=first;i<faces.size();++i) {
        ProfileLoop outer;
        for (const auto &fin : faces[i].loops.front()) {
            const auto r=edges[fin.edge].range;
            for (const auto &hole : current) {
                auto hits=intersectCurves(*fin.pcurve,r,*hole.pcurve,edges[hole.edge].range,tol);
                require(hits.points.empty() && !hits.overlap,"sformo: la cresta attraversa un foro");
            }
            outer.segments.push_back({fin.sense ? fin.pcurve : reversedCurve(fin.pcurve),
                                      fin.sense ? r : Interval{-r.hi,-r.lo}});
        }
        if (windingNumber(outer,q)!=0) {
            require(owner==faces.size(),"sformo: foro tra due regioni curve");
            owner=i;
        }
    }
    require(owner!=faces.size(),"sformo: foro fuori dalla base divisa");
    faces[owner].loops.push_back(std::move(current));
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
    std::vector<Vec3> points(touch ? 1 : through ? 4 : 2);
    std::vector<Body::BuildEdge> edges;
    std::array<CurvePtr<2>,2> paths[2];
    std::array<double,2> deviations[2]{};
    if (touch) {
        const auto p=coords(0,0);
        points[0]=pair[0].wall.point(p.x(),p.z());
    } else for (int k=0;k<(through ? 2 : 1);++k) {
        Intersection path{pair[0].wall,pair[1].wall,pull,coords(0,k),through ? coords(1,k) : coords(0,1),through,{}};
        const int end=through ? k+2 : 1;
        points[k]=traceRidge(path,k,end,edges,paths[k],deviations[k]);
        const auto tip=path.solve(1.);
        points[end]=path.a.point(tip.x(),tip.z());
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
                assignHole(std::move(current),edges,faces,firstHalf);
            } else copy.loops.push_back(std::move(current));
        }
        if (!base && !wall) { faces.push_back(std::move(copy)); parents.push_back(owners.at(f.index)); }
    }
    Body result=Body::build(points,edges,faces);
    owners.clear();
    for (auto f : result.faces()) owners.emplace(f.index,parents.at(f.index));
    return result;
}

// Ogni parete della rete taglia le due vicine. Le intersezioni
// interne sulla base sono oltre la fine del materiale. Le creste
// si incontrano in uno o piu' vertici fra le basi.
std::optional<Body> junctionContact(const Body &shape,FaceId cap,const std::vector<FinId> &fins,
                                  Vec3 pull,std::map<int,int> &owners) {
    const int count=int(fins.size());
    if (count<3) return {};
    const auto use=[&](int i)->const Fin & {return shape.fin(fins[i]);};
    const auto edge=[&](int i)->const Edge & {return shape.edge(use(i).edge);};
    const auto wall=[&](int i)->const Surface & {return *shape.face(shape.finFace(shape.otherFin(fins[i]))).surface;};
    const auto uv=[&](int i,double t){return shape.fin(shape.otherFin(fins[i])).pcurve->point(t);};
    const double tol=linearResolution();
    std::vector<double> first(count),last(count),inside(count),outside(count),u(count);
    for (int i=0;i<count;++i) {
        const int j=(i+1)%count;
        if (!curveBox(*edge(i).curve,edge(i).range).padded(tol).overlaps(curveBox(*edge(j).curve,edge(j).range))) return {};
        auto hits=capIntersections(shape,use(i),use(j),pull);
        removeEndpoints(shape,fins[i],fins[j],hits);
        if (hits.overlap || hits.points.size()!=2) return {};
        auto a=hits.points[0],b=hits.points[1];
        if ((a.s<b.s)!=use(i).sense) std::swap(a,b);
        if ((a.t>b.t)!=use(j).sense) return {};
        last[i]=b.s;
        first[j]=b.t;
        inside[i]=a.s;
        outside[j]=a.t;
    }
    const auto before=[&](int i,double a,double b){return use(i).sense ? a<b : a>b;};
    for (int i=0;i<count;++i) {
        if (!before(i,first[i],inside[i]) || (!before(i,inside[i],outside[i]) &&
            distance(edge(i).curve->point(inside[i]),edge(i).curve->point(outside[i]))>tol) ||
            !before(i,outside[i],last[i])) return {};
        u[i]=.5*(uv(i,inside[i]).x()+uv(i,outside[i]).x());
    }
    // Ogni lato del ciclo attivo rappresenta una cresta ancora aperta.
    // Una confluenza tripla chiude due creste e ne apre una tra le
    // pareti superstiti. Se convergono tutte, chiude l'intero ciclo.
    struct Node { Vec3 point; double h; std::vector<double> params; };
    const double level=uv(0,first[0]).y();
    const auto solve=[&](const std::vector<int> &ids)->std::optional<Node> {
        Node node{{},level,u};
        std::vector<std::array<Vec3,4>> jet(ids.size());
        for (int step=0;step<24;++step) {
            Vec3 n[3];
            for (std::size_t k=0;k<ids.size();++k) {
                const int i=ids[k];
                if (!wall(i).uDomain().contains(node.params[i]) || !wall(i).vDomain().contains(node.h,tol)) return {};
                wall(i).evaluate(node.params[i],node.h,1,jet[k].data());
                if (k<3) n[k]=normalized(cross(jet[k][1],jet[k][2]));
            }
            const Vec3 origin=jet[0][0];
            if (std::all_of(jet.begin(),jet.end(),[&](const auto &j){return distance(origin,j[0])<tol*.0001;})) {
                node.point=origin;
                for (int i : ids) if ((node.params[i]-uv(i,first[i]).x())*(node.params[i]-uv(i,last[i]).x())>=0.) return {};
                return node;
            }
            const double det=dot(n[0],cross(n[1],n[2]));
            if (std::abs(det)<=angularResolution()) return {};
            const auto delta=(dot(n[1],jet[1][0]-origin)*cross(n[2],n[0])+
                              dot(n[2],jet[2][0]-origin)*cross(n[0],n[1]))/det;
            const double dh=dot(delta,pull);
            for (std::size_t k=0;k<ids.size();++k) {
                const auto &du=jet[k][2];
                if (norm(du)<=kMachineEpsilon) return {};
                node.params[ids[k]]+=dot(origin-jet[k][0]+delta-dh*jet[k][1],du)/dot(du,du);
            }
            node.h+=dh;
        }
        return {};
    };
    std::vector<Vec3> points(count);
    std::vector<Body::BuildEdge> edges;
    std::vector<std::vector<Body::BuildFin>> forward(count),backward(count);
    std::vector<int> cycle,from(count);
    std::vector<Vec3> params(count);
    for (int i=0;i<count;++i) {
        const int j=(i+1)%count;
        const auto a=uv(i,last[i]),b=uv(j,first[j]);
        cycle.push_back(i);
        from[i]=i;
        params[i]={a.x(),b.x(),a.y()};
    }
    // Eventi simultanei possono condividere il nodo anche dopo la
    // riduzione di una sola parte del ciclo. Evita creste di lunghezza zero.
    const auto vertex=[&](Vec3 p) {
        for (int i=count;i<int(points.size());++i)
            if (distance(points[i],p)<=tol) return i;
        points.push_back(p);
        return int(points.size())-1;
    };
    const auto connect=[&](int i,int j,const Node &node,int end) {
        if (from[i]==end) return;
        const int key=int(edges.size());
        Intersection path{wall(i),wall(j),pull,params[i],{node.params[i],node.params[j],node.h},false,{}};
        std::array<CurvePtr<2>,2> paths;
        std::array<double,2> deviations;
        const auto p=traceRidge(path,from[i],end,edges,paths,deviations);
        if (from[i]<count) {
            points[i]=p;
            require(distance(p,edge(i).curve->point(last[i]))<=tol &&
                    distance(p,edge(j).curve->point(first[j]))<=tol,"sformo: estremi della confluenza incoerenti");
        } else require(distance(points[from[i]],p)<=tol,"sformo: cresta interna discontinua");
        forward[i].push_back({key,true,paths[0],deviations[0]});
        backward[j].push_back({key,false,paths[1],deviations[1]});
    };
    for (;;) {
        const int size=int(cycle.size());
        if (auto node=solve(cycle)) {
            const int end=vertex(node->point);
            for (int k=0;k<size;++k) connect(cycle[k],cycle[(k+1)%size],*node,end);
            break;
        }
        if (size==3) return {};
        int best=-1;
        std::optional<Node> next;
        for (int k=0;k<size;++k) {
            const int a=cycle[(k+size-1)%size],b=cycle[k],c=cycle[(k+1)%size];
            auto node=solve({a,b,c});
            if (!node) continue;
            // La parete che termina per prima dista di piu' dalla
            // base gia' tagliata. Le altre proseguono verso il nodo.
            if (!next || std::abs(node->h-level)>std::abs(next->h-level)) {
                best=k;
                next=std::move(node);
            }
        }
        if (!next) return {};
        const int a=cycle[(best+size-1)%size],b=cycle[best],c=cycle[(best+1)%size];
        const int end=vertex(next->point);
        connect(a,b,*next,end);
        connect(b,c,*next,end);
        from[a]=end;
        params[a]={next->params[a],next->params[c],next->h};
        cycle.erase(cycle.begin()+best);
    }
    std::map<int,int> vertices,edgeIds,cut;
    for (auto v : shape.vertices()) {
        vertices[v.index]=int(points.size());
        points.push_back(shape.vertex(v).point);
    }
    for (int i=0;i<count;++i) cut[use(i).edge.index]=i;
    std::vector<std::array<int,2>> pieces(count);
    for (auto id : shape.edges()) {
        const auto &e=shape.edge(id);
        const int start=vertices.at(shape.edgeStart(id).index),end=vertices.at(shape.edgeEnd(id).index);
        const int k=int(edges.size());
        if (!cut.count(id.index)) {
            edgeIds[id.index]=k;
            edges.push_back({start,end,e.curve,e.range,e.tolerance});
            continue;
        }
        const int i=cut.at(id.index),prev=(i+count-1)%count;
        const double a=std::min(first[i],last[i]),b=std::max(first[i],last[i]);
        require(a>e.range.lo && b<e.range.hi,"sformo: confluenza sul bordo laterale");
        pieces[i][0]=k; pieces[i][1]=k+1;
        edges.push_back({start,use(i).sense ? prev : i,e.curve,{e.range.lo,a},e.tolerance});
        edges.push_back({use(i).sense ? i : prev,end,e.curve,{b,e.range.hi},e.tolerance});
    }
    std::vector<Body::BuildFace> faces;
    std::vector<int> parents;
    using Loop=std::vector<Body::BuildFin>;
    for (auto f : shape.faces()) {
        const auto &face=shape.face(f);
        Body::BuildFace copy{face.surface,face.sense,{}};
        const auto firstRegion=faces.size();
        for (auto loop : face.loops) {
            const bool split=f==cap && loop==face.loops.front();
            Loop current;
            std::vector<Loop> regions(split ? count : 0);
            int region=count-1;
            for (auto id : shape.loopFins(loop)) {
                const auto &fin=shape.fin(id);
                const auto append=[&](int key) {
                    (split ? regions[region] : current).push_back({key,fin.sense,fin.pcurve,fin.pcurveTolerance});
                };
                if (!cut.count(fin.edge.index)) {append(edgeIds.at(fin.edge.index)); continue;}
                const int i=cut.at(fin.edge.index);
                append(pieces[i][fin.sense ? 0 : 1]);
                if (split) region=i;
                else {
                    current.insert(current.end(),forward[i].begin(),forward[i].end());
                    current.insert(current.end(),backward[i].rbegin(),backward[i].rend());
                }
                append(pieces[i][fin.sense ? 1 : 0]);
            }
            if (split) for (auto &part : regions) {
                faces.push_back({face.surface,face.sense,{std::move(part)}});
                parents.push_back(owners.at(f.index));
            } else if (f==cap) assignHole(std::move(current),edges,faces,firstRegion);
            else copy.loops.push_back(std::move(current));
        }
        if (f!=cap) {faces.push_back(std::move(copy));parents.push_back(owners.at(f.index));}
    }
    auto out=Body::build(points,edges,faces);
    owners.clear();
    for (auto f : out.faces()) owners.emplace(f.index,parents.at(f.index));
    return out;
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
        if (auto junction=junctionContact(shape,cap,fins,pull,owners)) return junction;
        for (std::size_t i=0;i<fins.size();++i) for (std::size_t j=i+1;j<fins.size();++j) {
            const auto &a=shape.fin(fins[i]),&b=shape.fin(fins[j]);

            const auto &ea=shape.edge(a.edge), &eb=shape.edge(b.edge);
            if (!curveBox(*ea.curve,ea.range).padded(linearResolution()).overlaps(curveBox(*eb.curve,eb.range))) continue;
            auto hits=capIntersections(shape,a,b,pull);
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
                    if (!refineDraftTouch(ea,eb,pull,hit.s,hit.t)) continue;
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

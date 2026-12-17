#include "fk_draft_convex.h"
#include "fk_body_check.h"
#include "fk_cancel.h"
#include "fk_history.h"
#include "fk_mass.h"
#include "fk_pcurve.h"
#include "fk_precision.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace ForgeCad::Kernel::detail {
namespace {
void require(bool ok,const char *reason) {
    if (!ok) throw std::domain_error(reason);
}

struct Side {
    int face;
    Vec3 normal;
    double slope;
};
struct Corner {
    Vec3 p;       // proiezione sul piano neutro
    int side;     // tratto uscente
    bool apex=false;
};
using Ring=std::vector<Corner>;
struct Link { int start,end,side; };

// Ogni vertice e' l'intersezione di due rette che traslano linearmente
// con la quota. Tra eventi successivi la traiettoria e' una retta esatta.
struct Front {
    Vec3 pull;
    double tol;
    std::vector<Side> sides;
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::vector<int> parents;
    std::map<std::pair<int,int>,int> edgeIds;
    bool changed=false;

    int vertex(Vec3 p) {
        for (std::size_t i=0;i<points.size();++i)
            if (distance(points[i],p)<=tol) return int(i);
        points.push_back(p);
        return int(points.size()-1);
    }
    void polygon(std::vector<int> ids,Vec3 normal,int parent) {
        ids.erase(std::unique(ids.begin(),ids.end()),ids.end());
        if (!ids.empty() && ids.front()==ids.back()) ids.pop_back();
        require(ids.size()>=3,"sformo: contorno collassato");
        const auto origin=points[ids[0]];
        const auto frame=Frame3(origin,normal,points[ids[1]]-origin);
        std::vector<Body::BuildFin> loop;
        for (std::size_t i=0;i<ids.size();++i) {
            int a=ids[i], b=ids[(i+1)%ids.size()];
            const auto key=std::minmax(a,b);
            auto it=edgeIds.emplace(key,int(edges.size()));
            if (it.second) {
                Vec3 delta=points[b]-points[a];
                edges.push_back({a,b,std::make_shared<Line<3>>(points[a],delta),{0.,norm(delta)}});
            }
            const int index=it.first->second;
            loop.push_back({index,edges[index].start==a,{}});
        }
        faces.push_back({std::make_shared<Plane>(frame),true,{std::move(loop)}});
        parents.push_back(parent);
    }
    Vec3 velocity(const Side &a,const Side &b) const {
        const double det=dot(pull,cross(a.normal,b.normal));
        if (std::abs(det)<=angularResolution()) {
            require(dot(a.normal,b.normal)>0. && a.slope==b.slope,"sformo: conflitto tra pareti parallele");
            return -a.slope*a.normal;
        }
        return (a.slope*cross(pull,b.normal)-b.slope*cross(pull,a.normal))/det;
    }

    // Il primo contatto e' una lunghezza che si annulla oppure un
    // vertice che raggiunge un tratto non adiacente (anche al suo interno).
    double step(const Ring &ring,const std::vector<int> &successor,const std::vector<Vec3> &speed,double limit) const {
        double first=limit;
        const int n=int(ring.size());
        for (int j=0;j<n;++j) {
            cancellationPoint();
            const int k=successor[j];
            const auto &s=sides[ring[j].side];
            const Vec3 tangent=cross(pull,s.normal);
            const double length=dot(tangent,ring[k].p-ring[j].p);
            const double rate=dot(tangent,speed[k]-speed[j]);
            require(length>tol || (length==0. && rate>0. && ring[j].apex),"sformo: tratto di lunghezza nulla");
            if (rate<0.) first=std::min(first,-length/rate);
            for (int i=0;i<n;++i) {
                if (i==j || i==k) continue;
                Vec3 gap=ring[i].p-ring[j].p, relative=speed[i]-speed[j];
                const double change=dot(relative,s.normal);
                if (std::abs(change)<=angularResolution()) continue;
                const double time=-dot(gap,s.normal)/change;
                if (time<=tol || time>first) continue;
                const double along=dot(gap+time*relative,tangent);
                if (along>=-tol && along<=length+time*rate+tol) first=time;
            }
        }
        return first;
    }

    // Suddivide anche il tratto colpito. Le coppie con verso opposto
    // chiudono il collo che scompare e non proseguono alla quota seguente.
    std::vector<Ring> reconnect(const std::vector<Link> &links,double height) const {
        std::map<std::pair<int,int>,Link> active;
        for (const auto &link : links) {
            if (active.erase({link.end,link.start})) continue;
            require(active.emplace(std::make_pair(link.start,link.end),link).second,
                    "sformo: sovrapposizione di pareti concordi");
        }
        std::vector<Ring> result;
        while (!active.empty()) {
            Ring ring;
            auto current=active.begin();
            const int first=current->second.start;
            for (;;) {
                const auto link=current->second;
                active.erase(current);
                ring.push_back({points[link.start]-height*pull,link.side});
                if (link.end==first) break;
                // Svolta piu' a sinistra: mantiene il materiale sul lato
                // interno quando un vertice riflesso divide il contorno.
                const Vec3 dir=normalized(points[link.end]-points[link.start]);
                double best=-4.;
                current=active.end();
                for (auto it=active.lower_bound({link.end,-1});it!=active.end() && it->first.first==link.end;++it) {
                    const Vec3 next=normalized(points[it->second.end]-points[link.end]);
                    const double turn=std::atan2(dot(pull,cross(dir,next)),dot(dir,next));
                    if (turn>best) { best=turn; current=it; }
                }
                require(current!=active.end(),"sformo: fronte aperto dopo il contatto");
            }
            require(ring.size()>=3,"sformo: componente senza area dopo il contatto");
            result.push_back(std::move(ring));
        }
        require(!result.empty(),"sformo: scompare l'intera sezione");
        return result;
    }

    // Una base puo' avere piu' regioni disgiunte. Ogni anello negativo
    // appartiene al contorno positivo che racchiude il suo primo vertice.
    void cap(const std::vector<Ring> &rings,double h,int id,int sign) {
        std::map<int,int> outer;
        std::vector<int> holes;
        const auto emit=[&](const Ring &ring) {
            std::vector<int> ids;
            for (const auto &p : ring) ids.push_back(vertex(p.p+h*pull));
            if (sign<0) std::reverse(ids.begin(),ids.end());
            polygon(std::move(ids),sign*pull,id);
        };
        for (int i=0;i<int(rings.size());++i) {
            const auto &ring=rings[i];
            double area=0.;
            for (std::size_t k=1;k+1<ring.size();++k)
                area+=dot(pull,cross(ring[k].p-ring.front().p,ring[k+1].p-ring.front().p));
            require(std::abs(area)>tol*tol,"sformo: anello senza area");
            if (area<0.) holes.push_back(i);
            else { outer[i]=int(faces.size()); emit(ring); }
        }
        for (int hole : holes) {
            int owner=-1;
            const Vec3 p=rings[hole].front().p;
            for (const auto &item : outer) {
                const auto &loop=rings[item.first];
                double winding=0.;
                Vec3 a=loop.back().p-p;
                for (auto corner : loop) {
                    const Vec3 b=corner.p-p;
                    winding+=std::atan2(dot(pull,cross(a,b)),dot(a,b));
                    a=b;
                }
                if (winding>kPi) {
                    require(owner<0,"sformo: foro tra due regioni");
                    owner=item.second;
                }
            }
            require(owner>=0,"sformo: foro esterno alla base");
            emit(rings[hole]);
            faces[owner].loops.push_back(std::move(faces.back().loops.front()));
            faces.pop_back();
            parents.pop_back();
        }
    }

    std::vector<Ring> sweep(const std::vector<Ring> &rings,double h,double finish,int capId) {
        const int sign=finish>h ? 1 : -1;
        Ring ring;
        std::vector<Vec3> speed;
        std::vector<int> successor;
        for (const auto &loop : rings) {
            const int start=int(ring.size()), size=int(loop.size());
            for (int i=0;i<size;++i) {
                ring.push_back(loop[i]);
                successor.push_back(start+(i+1)%size);
                speed.push_back(sign*velocity(sides[loop[(i+size-1)%size].side],sides[loop[i].side]));
            }
        }
        const int n=int(ring.size());
        const double limit=std::abs(finish-h);
        const double distanceToEvent=step(ring,successor,speed,limit);
        require(distanceToEvent>tol,"sformo: eventi di contatto indistinguibili");
        const bool event=distanceToEvent<limit-tol;
        const double next=event ? h+sign*distanceToEvent : finish;
        std::vector<int> from,to;
        Ring end=ring;
        for (int i=0;i<n;++i) {
            from.push_back(vertex(ring[i].p+h*pull));
            end[i].p+=std::abs(next-h)*speed[i];
            to.push_back(vertex(end[i].p+next*pull));
        }
        std::vector<Link> links;
        bool collapsed=false;
        for (int i=0;i<n;++i) {
            const int j=successor[i];
            const int side=ring[i].side;
            const auto &s=sides[side];
            std::vector<int> cuts{to[i]};
            if (to[i]==to[j]) collapsed=true;
            else {
                const Vec3 a=points[to[i]], d=points[to[j]]-a;
                const auto parameter=[&](int k) {return dot(points[k]-a,d)/dot(d,d);};
                for (int k : to) {
                    const double t=parameter(k);
                    if (t>0. && t<1. && distance(a+t*d,points[k])<=tol) cuts.push_back(k);
                }
                cuts.push_back(to[j]);
                std::sort(cuts.begin(),cuts.end(),[&](int a,int b){return parameter(a)<parameter(b);});
                cuts.erase(std::unique(cuts.begin(),cuts.end()),cuts.end());
                for (std::size_t k=1;k<cuts.size();++k) links.push_back({cuts[k-1],cuts[k],side});
            }
            std::vector<int> patch{from[i],from[j]};
            patch.insert(patch.end(),cuts.rbegin(),cuts.rend());
            if (sign<0) std::reverse(patch.begin(),patch.end());
            polygon(std::move(patch),normalized(s.normal+s.slope*pull),s.face);
        }
        if (!event) {
            // Anche sulla base esatta un lato di lunghezza zero deve
            // sparire prima della chiusura o del successivo avanzamento.
            if (collapsed) {
                changed=true;
                auto remaining=reconnect(links,next);
                if (capId>=0) cap(remaining,finish,capId,sign);
                return remaining;
            }
            auto finalRings=rings;
            int k=0;
            for (auto &loop : finalRings) for (auto &corner : loop) corner=end[k++];
            if (capId>=0) cap(finalRings,finish,capId,sign);
            return finalRings;
        }
        changed=true;
        return sweep(reconnect(links,next),next,finish,capId);
    }
};
}

Body draftTipFront(const Body &body,const std::vector<RoundTip> &tips,const std::set<int> &chosen,
                   Vec3 origin,Vec3 pull,double slope,BodyHistory &history) {
    Front front{};
    front.pull=pull;
    front.tol=linearResolution();
    FaceId base,opposite;
    double height=0.;
    for (auto id : body.faces()) {
        const auto &s=*body.face(id).surface;
        if (s.type()!=SurfaceType::Plane) continue;
        const double a=std::abs(dot(s.normal(0,0),pull));
        if (a<=angularResolution()) continue;
        require(norm(cross(s.normal(0,0),pull))<=angularResolution(),"sformo: base inclinata alla punta");
        const double h=dot(s.point(0,0)-origin,pull);
        auto &cap=std::abs(h)<=front.tol ? base : opposite;
        require(!cap.valid(),"sformo: più basi alla punta");
        cap=id;
        if (cap==opposite) height=h;
    }
    require(base.valid() && opposite.valid(),"sformo: base neutra mancante alla punta");
    const int sign=height>0. ? 1 : -1;
    std::vector<Ring> rings;
    std::set<int> visited;
    for (auto loop : body.face(base).loops) {
        auto fins=body.loopFins(loop);
        if (sign>0) std::reverse(fins.begin(),fins.end());
        auto &ring=rings.emplace_back();
        for (auto f : fins) {
            const auto side=body.finFace(body.otherFin(f));
            const Vec3 p=body.vertex(sign>0 ? body.finEnd(f) : body.finStart(f)).point;
            const auto &face=body.face(side);
            require(face.surface->type()==SurfaceType::Plane && visited.insert(side.index).second,
                    "sformo: fianco non prismatico alla punta");
            const auto n=face.surface->normal(0,0)*(face.sense ? 1. : -1.);
            // La corda nasce solo nel verso divergente. I due estremi
            // coincidono sulla base e seguono poi le velocità dei fianchi.
            for (const auto &tip : tips) if (distance(tip.point,p)<=front.tol) {
                require((side==tip.sideA || side==tip.sideB) && visited.insert(tip.face.index).second,
                        "sformo: punta ambigua");
                if (height*slope<0.) {
                    const auto axis=normalized(tip.n+tip.m);
                    ring.push_back({p,int(front.sides.size()),true});
                    front.sides.push_back({tip.face.index,axis,slope*dot(axis,tip.n)});
                }
            }
            ring.push_back({p,int(front.sides.size())});
            front.sides.push_back({side.index,n,chosen.count(side.index) ? slope : 0.});
        }
    }
    require(visited.size()+2==body.faces().size(),"sformo: fianchi mancanti alla punta");
    front.cap(rings,0.,base.index,-sign);
    front.sweep(rings,0.,height,opposite.index);
    auto out=Body::build(front.points,front.edges,front.faces);
    history=draftIncidenceHistory(body,out,front.parents);
    return out;
}

std::optional<Body> draftConcave(const Body &body,const std::set<int> &chosen,const Vec3 &origin,
                                 const Vec3 &pull,double angle,BodyHistory *history,
                                 const std::map<int,double> &rates) {
    const double tol=linearResolution();
    FaceId lower,upper;
    double low=0.,high=0.;
    for (auto id : body.faces()) {
        const auto &face=body.face(id);
        if (face.surface->type()!=SurfaceType::Plane || face.loops.empty()) return {};
        const auto &frame=static_cast<const Plane &>(*face.surface).frame();
        const Vec3 normal=frame.zDir()*(face.sense ? 1. : -1.);
        if (norm(cross(normal,pull))<=angularResolution()) {
            if (chosen.count(id.index)) return {};
            const double height=dot(frame.origin()-origin,pull);
            if (dot(normal,pull)>0.) { if (upper.valid()) return {}; upper=id; high=height; }
            else { if (lower.valid()) return {}; lower=id; low=height; }
        } else if (face.loops.size()!=1 || std::abs(dot(normal,pull))>angularResolution()) return {};
    }
    if (!lower.valid() || !upper.valid() || high-low<=tol) return {};
    if (std::abs(low)<=tol) low=0.;
    if (std::abs(high)<=tol) high=0.;
    Front front{};
    front.pull=pull;
    front.tol=tol;
    std::vector<Ring> rings;
    std::set<int> visited;
    for (auto loop : body.face(upper).loops) {
        auto &ring=rings.emplace_back();
        for (auto fin : body.loopFins(loop)) {
            const auto id=body.finFace(body.otherFin(fin));
            if (!visited.insert(id.index).second) return {};
            const Vec3 p=body.vertex(body.finStart(fin)).point-high*pull;
            const Vec3 d=body.vertex(body.finEnd(fin)).point-high*pull-p;
            if (norm(d)<=tol) return {};
            ring.push_back({p,int(front.sides.size())});
            const auto rate=rates.find(id.index);
            const double slope=rate!=rates.end() ? rate->second : (chosen.count(id.index) ? std::tan(angle) : 0.);
            front.sides.push_back({id.index,normalized(cross(d,pull)),slope});
        }
        if (ring.size()<3) return {};
    }
    if (visited.size()+2!=body.faces().size()) return {};
    // Se il piano neutro e' esterno al pezzo, segui gli eventi fino
    // alla prima base senza conservare le facce esterne al volume utile.
    if (low>0. || high<0.) {
        Front approach=front;
        const double start=low>0. ? low : high;
        rings=approach.sweep(rings,0.,start,-1);
        front.changed=approach.changed;
        front.cap(rings,start,low>0. ? lower.index : upper.index,low>0. ? -1 : 1);
        front.sweep(rings,start,low>0. ? high : low,low>0. ? upper.index : lower.index);
    } else {
        if (low==0.) front.cap(rings,low,lower.index,-1);
        else front.sweep(rings,0.,low,lower.index);
        if (high==0.) front.cap(rings,high,upper.index,1);
        else front.sweep(rings,0.,high,upper.index);
    }
    if (!front.changed) return {};
    Body out=Body::build(front.points,front.edges,front.faces);
    require(computePCurves(out)==0 && checkBody(out,{true,true}).empty()
            && massProperties(out).volume>tol*tol*tol,"sformo: solido concavo non valido");
    if (history) *history=draftIncidenceHistory(body,out,front.parents);
    return out;
}
}

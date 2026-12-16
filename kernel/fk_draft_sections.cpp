#include "fk_draft_profile.h"
#include "fk_body_check.h"
#include "fk_bspline_surface.h"
#include "fk_curve_ops.h"
#include "fk_intersect.h"
#include "fk_nurbs.h"
#include "fk_offset.h"
#include "fk_mapping_fit.h"
#include "fk_pcurve.h"
#include "fk_precision.h"
#include <algorithm>
#include <map>
#include <stdexcept>

namespace ForgeCad::Kernel::detail {
namespace {
void require(bool ok, const char *why) {
    if (!ok) throw std::domain_error(why);
}

// I due bordi di testa delimitano l'intervallo longitudinale. I fianchi
// possono essere obliqui o curvi, purche' ogni trasversale li tagli una volta.
struct Band {
    Interval span,across;
    FinId sides[2][2];
    CurvePtr<2> paths[2];
    Interval domains[2];
    int axis=0;

    double boundary(int side,double t) const {
        const auto &path=*paths[side];
        double a=domains[side].lo,b=domains[side].hi;
        if (path.point(a)[1-axis]>path.point(b)[1-axis]) std::swap(a,b);
        for (int k=0;k<60;++k) {
            const double mid=a+.5*(b-a);
            if (path.point(mid)[1-axis]<t) a=mid;
            else b=mid;
        }
        return path.point(a+.5*(b-a))[axis];
    }
};

std::optional<Band> sectionBand(const Body &body, FaceId id,int axis) {
    const auto &face=body.face(id);
    if (face.loops.size()!=1) return {};
    const auto fins=body.loopFins(face.loops.front());
    if (fins.size()!=4) return {};
    Box box;
    std::map<int,Box> bounds;
    for (auto fin : fins) {
        const auto &f=body.fin(fin);
        if (!f.pcurve) return {};
        auto b=curveBox(*embedCurve(f.pcurve,Frame3()),body.edge(f.edge).range);
        box.add(b);
        bounds[fin.index]=b;
    }
    const int along=1-axis;
    Band result{};
    result.axis=axis;
    result.span={box.lo[along],box.hi[along]};
    result.across={box.lo[axis],box.hi[axis]};
    const double eps=128*kMachineEpsilon*std::max({1.,std::abs(result.span.lo),std::abs(result.span.hi)});
    std::vector<std::pair<double,FinId>> paths;
    for (auto fin : fins) {
        const auto &b=bounds.at(fin.index);
        if (b.hi[along]-b.lo[along]<=eps) {
            const int side=std::abs(b.lo[along]-result.span.lo)<=eps ? 0 : 1;
            if (result.sides[along][side].valid()) return {};
            result.sides[along][side]=fin;
            continue;
        }
        const auto &f=body.fin(fin);
        const auto range=body.edge(f.edge).range;
        Vec2 p=f.pcurve->point(range.lo),q=f.pcurve->point(range.hi);
        const double sign=q[along]>p[along] ? 1. : -1.;
        if (std::abs(std::min(p[along],q[along])-result.span.lo)>eps ||
            std::abs(std::max(p[along],q[along])-result.span.hi)>eps) return {};
        for (const auto &piece : rationalBezierPieces(*embedCurve(f.pcurve,Frame3()),range)) {
            const auto &poles=piece.poles();
            for (std::size_t k=1;k<poles.size();++k)
                if (sign*(poles[k][along]-poles[k-1][along])< -eps) return {};
            if (std::abs(poles.back()[along]-poles.front()[along])<=eps) return {};
        }
        paths.emplace_back((sign>0 ? p : q)[axis],fin);
    }
    if (paths.size()!=2 || !result.sides[along][0].valid() || !result.sides[along][1].valid()) return {};
    if (paths[1].first<paths[0].first) std::swap(paths[0],paths[1]);
    for (int side : {0,1}) {
        const auto fin=paths[side].second;
        result.sides[axis][side]=fin;
        result.paths[side]=body.fin(fin).pcurve;
        result.domains[side]=body.edge(body.fin(fin).edge).range;
    }
    return result;
}

struct Branch { Vec3 point, direction; double start=0., end=0.; };
using Row = std::vector<Branch>;
struct Sections {
    const Surface &s;
    Vec3 origin,pull;
    double slope,sense;
    bool acrossU;
    const Band &band;
    std::map<double,Row> rows;
    std::vector<bool> visible;

    const Row &at(double t) {
        auto found=rows.find(t);
        if (found!=rows.end()) return found->second;
        auto curve=acrossU ? s.vIso(t) : s.uIso(t);
        require(bool(curve),"sformo: sezione degenere");
        auto roots=planeRoots(*curve,band.across,pull,dot(origin,pull),linearResolution());
        require(roots.coincident.empty(),"sformo: tratto coincidente con il piano neutro");
        std::sort(roots.parameters.begin(),roots.parameters.end());
        Row row;
        for (double r : roots.parameters) {
            Vec3 n = sense*(acrossU ? s.normal(r,t) : s.normal(t,r));
            n -= dot(n,pull)*pull;
            require(norm(n)>angularResolution(),"sformo: contatto tangente con il piano neutro");
            row.push_back({curve->point(r),pull-slope*normalized(n)});
        }
        require(row.size()>=2,"sformo: ramo neutro mancante");
        require(rows.empty() || row.size()==rows.begin()->second.size(),"sformo: rami neutri che si uniscono o si dividono sul supporto");
        const auto height=[&](double r) { return dot(curve->point(r)-origin,pull); };
        // Si seguono le tracce sul supporto esteso, poi si rifilano
        // alle quote effettive. Una traccia puo' entrare o uscire dal bordo.
        const double lo=band.boundary(0,t),hi=band.boundary(1,t);
        require(lo<roots.parameters[1] && hi>roots.parameters[row.size()-2] && lo<hi,
                "sformo: il rifilo oltrepassa una cresta interna");
        row.front().start=height(lo);
        row.back().end=height(hi);
        if (visible.empty()) visible.resize(row.size());
        for (std::size_t i=0;i<row.size();++i)
            if (roots.parameters[i]>=lo && roots.parameters[i]<=hi) visible[i]=true;
        // I rami consecutivi si incontrano alla medesima quota sulle due
        // generatrici. Una coppia sghemba non definisce una cresta comune.
        for (std::size_t i=1;i<row.size();++i) {
            auto &a=row[i-1], &b=row[i];
            const Vec3 delta=a.direction-b.direction;
            require(norm(delta)>angularResolution(),"sformo: generatrici parallele fra due sezioni");
            const double h=dot(b.point-a.point,delta)/dot(delta,delta);
            const double between=height(.5*(roots.parameters[i-1]+roots.parameters[i]));
            require(h*between>0. && std::abs(h)>linearResolution(),
                    "sformo: inverti il segno dell'angolo per unire le sezioni neutre");
            require(distance(a.point+h*a.direction,b.point+h*b.direction)<=linearResolution()*.25,
                    "sformo: generatrici sghembe tra sezioni neutre");
            a.end=b.start=h;
        }
        for (std::size_t i=0;i<row.size();++i) {
            const double rate=dot(curve->derivative(roots.parameters[i]),pull);
            const double delta=row[i].end-row[i].start;
            require(delta*rate>0. && std::abs(delta)>linearResolution(),"sformo: ramo neutro invertito");
            if (i==0 && lo>roots.parameters[i])
                require(height(lo)*rate>0. && dot(curve->derivative(lo),pull)*rate>0.,"sformo: rifilo oltre la cresta");
            if (i+1==row.size() && hi<roots.parameters[i])
                require(height(hi)*rate<0. && dot(curve->derivative(hi),pull)*rate>0.,"sformo: rifilo oltre la cresta");
        }
        return rows.emplace(t,std::move(row)).first->second;
    }
};

struct TraceLine {
    Vec3 point,inward;
    double distanceTo(Vec3 p) const {return dot(inward,p-point);}
};
using Polygon=std::vector<Vec3>;
template<class Distance>
Polygon clipped(const Polygon &poly,Distance distanceTo) {
    Polygon output;
    for (std::size_t t=0;t<poly.size();++t) {
        const auto p=poly[t],q=poly[(t+1)%poly.size()];
        const double dp=distanceTo(p),dq=distanceTo(q);
        if (dp>=0.) output.push_back(p);
        if (dp*dq<0.) output.push_back(p+(q-p)*(dp/(dp-dq)));
    }
    return output;
}

std::vector<double> verificationNodes(const std::vector<double> &knots,int degree) {
    std::vector<double> values;
    for (std::size_t i=1;i<knots.size();++i) for (int j=0;j<degree;++j)
        values.push_back(knots[i-1]+.5*(knots[i]-knots[i-1])*(1.-std::cos(kPi*j/degree)));
    values.push_back(knots.back());
    return values;
}

// Su un paraboloide di rivoluzione la sezione neutra puo' essere
// interamente interna al rifilo. Dal jet centrale ricaviamo la legge
// h = a*|p-centro|² + h0, poi verifichiamo il residuo in ogni campata.
std::optional<Body> circularSection(const Body &source,const BSplineSurface &s,Vec3 origin,
                                    Vec3 pull,double angle) {
    const auto id=source.faces().front();
    const auto u=s.uDomain(),v=s.vDomain();
    const double tol=linearResolution();
    const auto flat=[&](Vec3 d){return d-dot(d,pull)*pull;};
    Vec3 d[9];
    s.evaluate(u.lo+.5*u.length(),v.lo+.5*v.length(),2,d);
    const auto x=flat(d[3]),y=flat(d[1]);
    const double det=dot(pull,cross(x,y));
    if (std::abs(det)<=angularResolution()*norm(x)*norm(y)) return {};
    const auto gradient=(dot(d[3],pull)*cross(y,pull)+dot(d[1],pull)*cross(pull,x))/det;
    const double a=dot(d[6],pull-gradient)/(2.*squaredNorm(x));
    if (!std::isfinite(a) || a==0.) return {};
    const Vec3 center=origin+flat(d[0]-origin)-gradient/(2.*a);
    const double h0=dot(d[0]-origin,pull)-squaredNorm(gradient)/(4.*a);
    if (!std::isfinite(h0) || -h0/a<=tol*tol) return {};
    const double radius=std::sqrt(-h0/a);
    double low=s.weight(0,0),high=low;
    for (int i=0;i<s.uPoleCount();++i) for (int j=0;j<s.vPoleCount();++j) {
        low=std::min(low,s.weight(i,j));
        high=std::max(high,s.weight(i,j));
    }
    const int du=2*s.uDegree(),dv=2*s.vDegree();
    const auto U=verificationNodes(s.uBreakpoints(u),du),V=verificationNodes(s.vBreakpoints(v),dv);
    const double budget=tol*(low/high)*(low/high)/((du+1.)*(dv+1.));
    bool above=false,below=false;
    for (double t : U) for (double r : V) {
        Vec3 jet[4];
        s.evaluate(t,r,1,jet);
        const auto p=jet[0]-center;
        const double h=dot(p,pull);
        const double error=h-(a*squaredNorm(flat(p))+h0);
        if (!std::isfinite(error) || std::abs(error)>budget ||
            dot(pull,cross(jet[2],jet[1]))*det<=0.) return {};
        above|=h>tol;
        below|=h< -tol;
    }
    if (!above || !below) return {};
    Body out=source;
    auto &face=out.face(id);
    require(det*(face.sense ? angle : -angle)>0.,"sformo: invertire il segno per la sezione circolare");
    const double semi=std::copysign(std::abs(angle),a);
    auto cone=std::make_shared<ConicalSurface>(Frame3(center,pull,x),semi,radius);
    face.surface=cone;
    face.sense=semi*angle<0.;
    const auto map=[&](Vec3 p) {
        auto q=flat(p-center);
        return center+q+((norm(q)-radius)/std::tan(semi))*pull;
    };
    for (auto vertex : out.vertices()) out.vertex(vertex).point=map(source.vertex(vertex).point);
    for (auto l : face.loops) for (auto f : out.loopFins(l)) {
        auto &fin=out.fin(f);
        const auto &old=source.edge(fin.edge);
        auto &e=out.edge(fin.edge);
        e.curve=fitCurve([&](double t){return map(old.curve->point(t));},e.range,
                         old.curve->breakpoints(e.range),tol*.1);
        fin.pcurve=fitPCurve(*cone,e.curve,e.range,tol*.25,&fin.pcurveTolerance);
        require(fin.pcurve && fin.pcurveTolerance<=tol,"sformo: rifilo conico fuori tolleranza");
    }
    require(checkBody(out,{true,true}).empty(),"sformo: rifilo della sezione circolare non valido");
    return out;
}

// Sul bordo la normale proiettata individua la retta neutra. Una
// seconda verifica distingue le rette dai rami curvi con gli stessi
// estremi. Per n rette, h = k*d1*...*dn moltiplicata per il denominatore
// alla potenza n ha grado al piu' (np,nq) su ogni campata razionale.
struct Crossing { std::vector<TraceLine> lines; double scale; };
std::optional<Crossing> oblique(const BSplineSurface &s,Interval u,Interval v,Vec3 origin,Vec3 pull) {
    std::vector<TraceLine> ends;
    const double tol=linearResolution();
    const auto boundary=[&](bool fixedU,double t,Interval r) {
        auto curve=fixedU ? s.uIso(t) : s.vIso(t);
        const auto roots=planeRoots(*curve,r,pull,dot(origin,pull),tol*.001);
        if (!roots.coincident.empty()) return false;
        for (auto z : roots.parameters) {
            const auto p=curve->point(z);
            if (std::any_of(ends.begin(),ends.end(),[&](const auto &e){return distance(p,e.point)<=tol;})) continue;
            const auto normal=fixedU ? s.normal(t,z) : s.normal(z,t);
            const auto n=normal-dot(normal,pull)*pull;
            if (norm(n)<=angularResolution()) return false;
            ends.push_back({p,normalized(n)});
        }
        return true;
    };
    if (!boundary(true,u.lo,v) || !boundary(true,u.hi,v) ||
        !boundary(false,v.lo,u) || !boundary(false,v.hi,u) || ends.size()<4 || ends.size()%2) return {};
    Crossing result{};
    while (!ends.empty()) {
        auto end=ends.back();
        ends.pop_back();
        auto other=ends.end();
        for (auto it=ends.begin();it!=ends.end();++it) {
            if (std::abs(end.distanceTo(it->point))>tol || std::abs(it->distanceTo(end.point))>tol) continue;
            if (other!=ends.end()) return {};
            other=it;
        }
        if (other==ends.end()) return {};
        result.lines.push_back({end.point,normalized(cross(pull,other->point-end.point))});
        ends.erase(other);
    }
    const int count=int(result.lines.size());
    double low=s.weight(0,0),high=low;
    for (int i=0;i<s.uPoleCount();++i) for (int j=0;j<s.vPoleCount();++j) {
        low=std::min(low,s.weight(i,j));
        high=std::max(high,s.weight(i,j));
    }
    const int du=count*s.uDegree(),dv=count*s.vDegree();
    const auto U=verificationNodes(s.uBreakpoints(u),du),V=verificationNodes(s.vBreakpoints(v),dv);
    Vec3 pivot{};
    double peak=0.;
    const auto height=[&](Vec3 p){return dot(p-origin,pull);};
    for (double t : U) for (double r : V) {
        auto p=s.point(t,r);
        if (std::abs(height(p))>peak) {pivot=p; peak=std::abs(height(p));}
    }
    if (peak<=tol) return {};
    // Normalizzare ciascuna distanza al punto di massima quota per
    // evitare potenze della dimensione del modello.
    std::vector<double> factors;
    result.scale=height(pivot);
    for (const auto &line : result.lines) {
        const double d=line.distanceTo(pivot);
        if (std::abs(d)<=tol) return {};
        if (d<0.) result.scale=-result.scale;
        factors.push_back(d);
    }
    const double budget=tol*std::pow(low/high,count)/((du+1.)*(dv+1.));
    for (double t : U) for (double r : V) {
        const auto p=s.point(t,r);
        double h=height(pivot);
        for (std::size_t i=0;i<factors.size();++i) h*=result.lines[i].distanceTo(p)/factors[i];
        if (!std::isfinite(h) || std::abs(height(p)-h)>budget) return {};
    }
    return result;
}

// La matrice delle quote omogenee di rango uno separa l'equazione
// neutra in F(u) G(v) = 0. Si possono quindi isolare anche radici
// multiple senza campionare in prossimita' dei punti di diramazione.
std::optional<Body> neutralGrid(const Body &body,const BSplineSurface &s,Vec3 origin,Vec3 pull,
                                double angle,BodyHistory &history) {
    const auto id=body.faces().front();
    auto band=sectionBand(body,id,0);
    if (!band || !sectionBand(body,id,1)) return {};
    const double tol=linearResolution();
    const auto height=[&](Vec3 p){ return dot(p-origin,pull); };
    const auto flat=[&](Vec3 p){ return p-height(p)*pull; };
    const auto H=[&](int i,int j){return height(s.pole(i,j))*s.weight(i,j);};
    int a=0,b=0;
    for (int i=0;i<s.uPoleCount();++i) for (int j=0;j<s.vPoleCount();++j)
        if (std::abs(H(i,j))>std::abs(H(a,b))) {a=i; b=j;}
    const double pivot=H(a,b);
    if (pivot==0.) return {};
    bool separable=true;
    for (int i=0;i<s.uPoleCount();++i) for (int j=0;j<s.vPoleCount();++j)
        if (std::abs(H(i,j)-H(i,b)*(H(a,j)/pivot))>tol*.01*s.weight(i,j)) separable=false;

    const Interval u=band->across,v=band->span;
    std::optional<Crossing> crossing;
    if (!separable) {
        crossing=oblique(s,u,v,origin,pull);
        if (!crossing) return {};
    }
    const auto factor=[&](bool alongU) {
        // Una coordinata monotona distingue radici alla stessa quota.
        std::vector<Vec3> poles;
        for (int i=0;i<(alongU ? s.uPoleCount() : s.vPoleCount());++i)
            poles.push_back({double(i),0.,(alongU ? H(i,b) : H(a,i))/pivot});
        BSplineCurve<3> c(alongU ? s.uDegree() : s.vDegree(),alongU ? s.uKnots() : s.vKnots(),poles);
        return planeRoots(c,alongU ? u : v,Vec3{0,0,1},0.,128*kMachineEpsilon);
    };
    auto x=separable ? factor(true) : PlaneRoots<3>{},y=separable ? factor(false) : PlaneRoots<3>{};
    if (!x.coincident.empty() || !y.coincident.empty()) return {};
    if (separable && x.parameters.empty() && y.parameters.empty()) return {};
    // I casi gia' trasversali con piu' rami paralleli mantengono le
    // quote di taglio originali tramite Sections.
    if ((x.parameters.empty() || y.parameters.empty()) && x.parameters.size()+y.parameters.size()>1) {
        const auto &roots=x.parameters.empty() ? y.parameters : x.parameters;
        auto curve=x.parameters.empty() ? s.uIso(u.lo) : s.vIso(v.lo);
        if (std::none_of(roots.begin(),roots.end(),[&](double t) {
            const auto d=curve->derivative(t);
            return std::abs(dot(d,pull))<=angularResolution()*norm(d);
        })) return {};
    }
    const auto levels=[](Interval range,const std::vector<double> &roots) {
        std::vector<double> values{range.lo};
        for (double t : roots) if (t>range.lo && t<range.hi) values.push_back(t);
        values.push_back(range.hi);
        return values;
    };
    const auto U=levels(u,x.parameters),V=levels(v,y.parameters);
    const auto neutralU=[&](double t){return std::binary_search(x.parameters.begin(),x.parameters.end(),t);};
    const auto neutralV=[&](double t){return std::binary_search(y.parameters.begin(),y.parameters.end(),t);};
    // I bordi e le tracce devono proiettarsi in segmenti ordinati:
    // controllare anche i poli intermedi, non solo i nodi della rete.
    const auto straight=[&](const CurvePtr<3> &curve,Interval r,bool neutral) {
        const auto start=flat(curve->point(r.lo)),delta=flat(curve->point(r.hi))-start;
        if (norm(delta)<=tol) return false;
        const auto dir=normalized(delta);
        double prev=-tol;
        for (const auto &piece : rationalBezierPieces(*curve,r)) for (auto p : piece.poles()) {
            const auto d=flat(p)-start;
            if (norm(cross(dir,d))>tol || (neutral && std::abs(height(p))>tol) ||
                dot(d,dir)<prev-tol) return false;
            prev=dot(d,dir);
        }
        return true;
    };
    for (double t : U) if (!straight(s.uIso(t),v,neutralU(t))) return {};
    for (double t : V) if (!straight(s.vIso(t),u,neutralV(t))) return {};
    const bool sense=body.face(id).sense;
    const auto point=[&](double t,double r){return flat(s.point(t,r));};
    const Vec3 corners[]={point(u.lo,v.lo),point(u.hi,v.lo),point(u.hi,v.hi),point(u.lo,v.hi)};
    const double orientation=dot(pull,cross(corners[1]-corners[0],corners[3]-corners[0]));
    require(orientation*(sense ? angle : -angle)>0.,"sformo: invertire il segno per la rete neutra");
    const double sign=orientation>0. ? 1. : -1.;
    const HistoryLink generated{0,EntityKind::Face,id.index,HistoryRelation::Generated};
    const auto owner=[&](Vec3 p,Vec3 q,bool vertex) {
        if (vertex) for (auto key : body.vertices())
            if (distance(flat(body.vertex(key).point),p)<=tol)
                return HistoryLink{0,EntityKind::Vertex,key.index,HistoryRelation::Modified};
        for (int i=0;i<4;++i) {
            const auto d=normalized(corners[(i+1)%4]-corners[i]);
            if (norm(cross(d,p-corners[i]))>tol || norm(cross(d,q-corners[i]))>tol) continue;
            const auto edge=body.fin(band->sides[(i+1)%2][i==1 || i==2]).edge;
            return HistoryLink{0,EntityKind::Edge,edge.index,vertex ? HistoryRelation::Generated : HistoryRelation::Modified};
        }
        return generated;
    };
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::vector<HistoryLink> vertexLinks,edgeLinks;
    std::map<std::pair<int,int>,int> indices;
    const auto vertex=[&](Vec3 p) {
        for (int i=0;i<int(points.size());++i) if (distance(points[i],p)<=tol) return i;
        vertexLinks.push_back(owner(flat(p),flat(p),true));
        points.push_back(p);
        return int(points.size()-1);
    };
    const auto cell=[&](const Polygon &base,const std::vector<TraceLine> &lines,double h) {
        const double rise=std::copysign(1./std::abs(std::tan(angle)),h);
        for (const auto &line : lines) {
            Polygon poly=base;
            for (const auto &other : lines) if (&other!=&line)
                poly=clipped(poly,[&](Vec3 p){return other.distanceTo(p)-line.distanceTo(p);});
            if (poly.size()<3) continue;
            double area=0.;
            for (std::size_t i=2;i<poly.size();++i)
                area+=norm(cross(poly[i-1]-poly.front(),poly[i]-poly.front()));
            if (area<=tol*tol) continue;
            std::vector<int> ring;
            for (auto p : poly) {
                const int key=vertex(p+rise*line.distanceTo(p)*pull);
                if (ring.empty() || ring.back()!=key) ring.push_back(key);
            }
            if (ring.size()>1 && ring.back()==ring.front()) ring.pop_back();
            require(ring.size()>=3,"sformo: settore neutro degenere");
            if (!sense) std::reverse(ring.begin(),ring.end());
            const Vec3 normal=std::sin(angle)*(pull-rise*line.inward);
            Body::BuildFace patch{std::make_shared<Plane>(Frame3(line.point,normal,cross(line.inward,pull))),true,{{}}};
            for (std::size_t t=0;t<ring.size();++t) {
                const int from=ring[t],to=ring[(t+1)%ring.size()];
                const auto entry=indices.emplace(std::minmax(from,to),int(edges.size()));
                if (entry.second) {
                    const auto d=points[to]-points[from];
                    edges.push_back({from,to,std::make_shared<Line<3>>(points[from],d),{0.,norm(d)}});
                    edgeLinks.push_back(owner(flat(points[from]),flat(points[to]),false));
                }
                patch.loops.front().push_back({entry.first->second,entry.second,{}});
            }
            faces.push_back(std::move(patch));
        }
    };
    if (crossing) {
        // Mantieni solo le celle effettivamente tagliate. Non enumerare
        // tutte le combinazioni di segni, molte delle quali sono vuote.
        struct Cell { Polygon poly; std::vector<TraceLine> lines; double h; };
        std::vector<Cell> cells{{Polygon(corners,corners+4),{},crossing->scale}};
        for (const auto &line : crossing->lines) {
            std::vector<Cell> next;
            for (const auto &item : cells) for (double side : {1.,-1.}) {
                const TraceLine oriented{line.point,side*line.inward};
                auto dist=[&](Vec3 p){return oriented.distanceTo(p);};
                if (std::none_of(item.poly.begin(),item.poly.end(),[&](Vec3 p){return dist(p)>tol;})) continue;
                auto part=clipped(item.poly,dist);
                if (part.size()<3) continue;
                next.push_back({std::move(part),item.lines,item.h*side});
                next.back().lines.push_back(oriented);
            }
            cells=std::move(next);
        }
        for (const auto &item : cells) cell(item.poly,item.lines,item.h);
    } else for (std::size_t i=1;i<U.size();++i) for (std::size_t j=1;j<V.size();++j) {
        const double l=U[i-1],r=U[i],bottom=V[j-1],top=V[j];
        const Vec3 base[]={point(l,bottom),point(r,bottom),point(r,top),point(l,top)};
        const bool active[]={neutralV(bottom),neutralU(r),neutralV(top),neutralU(l)};
        std::vector<TraceLine> lines;
        for (int k=0;k<4;++k) {
            const auto d=base[(k+1)%4]-base[k];
            require(norm(d)>tol,"sformo: tracce neutre indistinguibili sul bordo");
            const Vec3 n=sign*normalized(cross(pull,d));
            require(dot(n,base[(k+2)%4]-base[k])>tol,"sformo: rete neutra ripiegata");
            if (active[k]) lines.push_back({base[k],n});
        }
        const double h=height(s.point(.5*(l+r),.5*(bottom+top)));
        require(std::abs(h)>tol,"sformo: quota della cella neutra indistinguibile da zero");
        cell(Polygon(base,base+4),lines,h);
    }
    auto out=Body::buildSheet(points,edges,faces);
    require(!computePCurves(out) && checkBody(out,{true,true}).empty(),"sformo: rete neutra non valida");
    history=makeHistory({&body},out);
    for (auto f : out.faces()) history.declareOrigins(EntityKind::Face,f.index,{{0,EntityKind::Face,id.index,HistoryRelation::Modified}});
    for (auto e : out.edges()) history.declareOrigins(EntityKind::Edge,e.index,{edgeLinks.at(e.index)});
    for (auto vtx : out.vertices()) history.declareOrigins(EntityKind::Vertex,vtx.index,{vertexLinks.at(vtx.index)});
    return out;
}

CurvePtr<2> uvLine(Interval r, Vec2 p, Vec2 q) {
    return std::make_shared<BSplineCurve<2>>(1,std::vector<double>{r.lo,r.lo,r.hi,r.hi},std::vector<Vec2>{p,q});
}
}

std::optional<Body> draftSections(const Body &body, const Vec3 &origin, const Vec3 &pull,
                                  double angle, BodyHistory &history) {
    if (!body.isSheet() || body.faces().size()!=1) return {};
    const auto id=body.faces().front();
    const auto &face=body.face(id);
    const auto &s=*face.surface;
    if (s.isUPeriodic() || s.isVPeriodic()) return {};
    if (s.type()!=SurfaceType::BSpline && s.type()!=SurfaceType::Extrusion) return {};
    if (s.type()==SurfaceType::BSpline) {
        if (auto result=circularSection(body,static_cast<const BSplineSurface &>(s),origin,pull,angle))
            return result;
        if (auto result=neutralGrid(body,static_cast<const BSplineSurface &>(s),origin,pull,angle,history))
            return result;
    } else if (auto band=sectionBand(body,id,0)) {
        const auto curve=s.vIso(band->span.lo);
        const auto roots=planeRoots(*curve,band->across,pull,dot(origin,pull),linearResolution());
        if (roots.coincident.empty() && std::any_of(roots.parameters.begin(),roots.parameters.end(),[&](double t) {
            const auto d=curve->derivative(t);
            return std::abs(dot(d,pull))<=angularResolution()*norm(d);
        })) {
            const auto spline=toBSplineSurface(s,band->across,band->span);
            if (auto result=neutralGrid(body,spline,origin,pull,angle,history)) return result;
        }
    }
    for (bool acrossU : {true,false}) {
        if (s.type()==SurfaceType::Extrusion && !acrossU) continue;
        const int axis=acrossU ? 0 : 1;
        auto band=sectionBand(body,id,axis);
        if (!band) continue;
        const Interval span=band->span;
        Sections grid{s,origin,pull,std::tan(angle),face.sense ? 1. : -1.,acrossU,
                      *band,{},{}};
        auto midCurve=acrossU ? s.vIso(span.lo+.5*span.length()) : s.uIso(span.lo+.5*span.length());
        if (!midCurve || planeRoots(*midCurve,band->across,pull,dot(origin,pull),linearResolution()).parameters.size()<2)
            continue;
        const int count=int(grid.at(span.lo+.5*span.length()).size());
        const auto knots=acrossU ? s.vBreakpoints(span) : s.uBreakpoints(span);
        std::vector<Vec3> points;
        std::vector<Body::BuildEdge> edges;
        std::vector<Body::BuildFace> faces;
        std::vector<HistoryLink> edgeLinks,vertexLinks;
        const auto link=[&](int dim,int side) {
            if (side<0) return HistoryLink{0,EntityKind::Face,id.index,HistoryRelation::Generated};
            return HistoryLink{0,EntityKind::Edge,body.fin(band->sides[dim][side]).edge.index,HistoryRelation::Modified};
        };
        int previous=-1;
        for (int i=0;i<count;++i) {
            const auto mapped=[&](double t,double v) {
                const auto &b=grid.at(t).at(i);
                return b.point+((1.-v)*b.start+v*b.end)*b.direction;
            };
            double error=0.;
            auto surface=fitMappingSurface(knots,{0.,1.},mapped,{},linearResolution()*.1,error,.005,5);
            const bool sense=face.sense!=acrossU;
            // Il verso della normale trasversale non puo' invertirsi
            // all'estremita' di una generatrice (collasso della parete).
            for (const auto &entry : grid.rows) {
                const auto &branch=entry.second.at(i);
                const auto n=(pull-branch.direction)/grid.slope;
                for (double v : {0.,1.}) {
                    const auto normal=surface->normal(entry.first,v)*(sense ? 1. : -1.);
                    require(dot(n,normal)>angularResolution(),"sformo: inversione della parete fra sezioni neutre");
                }
            }
            Body::BuildFace patch{surface,sense,{{}}};
            auto &loop=patch.loops.front();
            const auto rail=[&](int level,double v) {
                const int start=int(points.size());
                const auto curve=surface->vIso(v);
                for (int side : {0,1}) {
                    points.push_back(curve->point(side ? span.hi : span.lo));
                    auto owner=link(1-axis,side);
                    owner.relation=HistoryRelation::Generated;
                    if (level==0 || level==count) {
                        auto fin=band->sides[axis][level==0 ? 0 : 1];
                        const auto other=body.fin(band->sides[1-axis][side]).edge;
                        auto vertex=body.finStart(fin);
                        if (vertex!=body.edgeStart(other) && vertex!=body.edgeEnd(other)) vertex=body.finEnd(fin);
                        owner={0,EntityKind::Vertex,vertex.index,HistoryRelation::Modified};
                    }
                    vertexLinks.push_back(owner);
                }
                edges.push_back({start,start+1,curve,span});
                edgeLinks.push_back(link(axis,level==0 ? 0 : level==count ? 1 : -1));
                return int(edges.size()-1);
            };
            if (previous<0) previous=rail(0,0.);
            const int next=rail(i+1,1.);
            const auto endEdge=[&](int side) {
                edges.push_back({2*i+side,2*i+2+side,surface->uIso(side ? span.hi : span.lo),{0.,1.}});
                edgeLinks.push_back(link(1-axis,side));
                return int(edges.size()-1);
            };
            const auto use=[&](int edge,bool forward,Vec2 a,Vec2 b) {
                const auto &e=edges[edge];
                auto uv=uvLine(e.range,a,b);
                const double dev=pcurveDeviation(*surface,*e.curve,*uv,e.range);
                require(dev<=linearResolution(),"sformo: cresta fuori tolleranza");
                loop.push_back({edge,forward==sense,uv,dev});
            };
            use(previous,true,{span.lo,0},{span.hi,0});
            use(endEdge(1),true,{span.hi,0},{span.hi,1});
            use(next,false,{span.lo,1},{span.hi,1});
            use(endEdge(0),false,{span.lo,0},{span.lo,1});
            if (!sense) std::reverse(loop.begin(),loop.end());
            faces.push_back(std::move(patch));
            previous=next;
        }
        require(std::all_of(grid.visible.begin(),grid.visible.end(),[](bool v){return v;}),
                "sformo: traccia neutra esterna al rifilo");
        Body out=Body::buildSheet(points,edges,faces);
        require(out.shells().size()==1 && checkBody(out,{true,true}).empty(),"sformo: sezioni multiple non valide");
        history=makeHistory({&body},out);
        for (auto f : out.faces()) history.declareOrigins(EntityKind::Face,f.index,{{0,EntityKind::Face,id.index,HistoryRelation::Modified}});
        for (auto e : out.edges()) history.declareOrigins(EntityKind::Edge,e.index,{edgeLinks.at(e.index)});
        for (auto v : out.vertices()) history.declareOrigins(EntityKind::Vertex,v.index,{vertexLinks.at(v.index)});
        return out;
    }
    return {};
}
}

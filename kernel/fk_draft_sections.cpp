#include "fk_classify.h"
#include "fk_sheet.h"
#include "fk_history_tools.h"
#include "fk_solid_trim.h"
#include "fk_bernstein.h"
#include "fk_bspline_basis.h"
#include "fk_draft_convex.h"
#include "fk_sew.h"
#include "fk_mass.h"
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
#include <array>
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
    bool touch=false;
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

Body finishRings(const Body &body,const std::vector<Vec3> &points,const std::vector<Body::BuildEdge> &edges,
                 const std::vector<Body::BuildFace> &faces,const std::vector<HistoryLink> &vLinks,
                 const std::vector<HistoryLink> &eLinks,BodyHistory &history) {
    const auto id=body.faces().front();
    auto out=Body::buildSheet(points,edges,faces);
    require(!computePCurves(out) && checkBody(out,{true,true}).empty(),"sformo: cresta anulare non valida");
    history=makeHistory({&body},out);
    for (auto f : out.faces()) history.declareOrigins(EntityKind::Face,f.index,{{0,EntityKind::Face,id.index,HistoryRelation::Modified}});
    for (auto e : out.edges()) history.declareOrigins(EntityKind::Edge,e.index,{eLinks.at(e.index)});
    for (auto vtx : out.vertices()) history.declareOrigins(EntityKind::Vertex,vtx.index,{vLinks.at(vtx.index)});
    return out;
}

// Tracce circolari concentriche interne a una pezza. La derivata della
// quota lungo le circonferenze deve annullarsi su ogni campata. Tra due
// tracce il cambio della più vicina produce una cresta a metà distanza.
std::optional<Body> radialSections(const Body &body,const BSplineSurface &s,Vec3 origin,
                                   Vec3 pull,double angle,BodyHistory &history) {
    const auto id=body.faces().front();
    const auto &face=body.face(id);
    if (face.loops.size()!=1 || s.uDegree()<2 || s.vDegree()<2) return {};
    auto band=sectionBand(body,id,0);
    if (!band || !sectionBand(body,id,1)) return {};
    const auto u=band->across,v=band->span;
    const auto flat=[&](Vec3 p){return p-dot(p,pull)*pull;};
    const auto height=[&](Vec3 p){return dot(p-origin,pull);};
    const double tol=linearResolution();
    const auto du=flat(s.point(u.hi,v.lo)-s.point(u.lo,v.lo))/u.length();
    const auto dv=flat(s.point(u.lo,v.hi)-s.point(u.lo,v.lo))/v.length();
    const double det=dot(pull,cross(du,dv));
    if (std::abs(det)<=angularResolution()*norm(du)*norm(dv)) return {};
    // I gradienti proiettati sono radiali. Scegli la coppia meno
    // parallela per non vincolare il centro al mezzo del dominio UV.
    struct Axis {Vec3 p,n;};
    std::vector<Axis> axes;
    Vec3 center{};
    double best=angularResolution();
    for (double t : {u.lo,u.hi}) for (double r : {v.lo,v.hi}) {
        Vec3 jet[4];
        s.evaluate(t,r,1,jet);
        const auto n=flat(cross(jet[2],jet[1]));
        if (norm(n)<=kMachineEpsilon) continue;
        const auto dir=normalized(n),p=jet[0]-height(jet[0])*pull;
        for (auto axis : axes) {
            const double denom=dot(pull,cross(dir,axis.n));
            if (std::abs(denom)<=best) continue;
            best=std::abs(denom);
            center=p+dir*(dot(pull,cross(axis.p-p,axis.n))/denom);
        }
        axes.push_back({p,dir});
    }
    if (best<=angularResolution()) return {};
    const auto a=flat(s.point(u.lo,v.lo)-center);
    const double u0=u.lo-dot(pull,cross(a,dv))/det,v0=v.lo-dot(pull,cross(du,a))/det;
    if (!u.contains(u0) || !v.contains(v0)) return {};
    const auto x=normalized(du),y=cross(pull,x);
    const auto ray=s.vIso(v0);
    const auto roots=planeRoots(*ray,{u0,u.hi},pull,dot(origin,pull),tol*.001);
    if (roots.parameters.empty() || !roots.coincident.empty()) return {};
    std::vector<double> radii;
    for (double t : roots.parameters) {
        const double r=norm(flat(ray->point(t)-center));
        if (r<=(radii.empty() ? 0. : radii.back())+4*tol) return {};
        radii.push_back(r);
    }
    // Con proiezione affine ciascun raggio incontra il bordo una volta.
    // Il numeratore della derivata angolare ha grado al più 3p,3q.
    const auto U=verificationNodes(s.uBreakpoints(u),3*s.uDegree());
    const auto V=verificationNodes(s.vBreakpoints(v),3*s.vDegree());
    for (double t : U) for (double r : V) {
        Vec3 jet[4];
        s.evaluate(t,r,1,jet);
        const auto p=flat(jet[0]-center);
        if (distance(p,a+(t-u.lo)*du+(r-v.lo)*dv)>tol*.01) return {};
        const auto n=cross(jet[2],jet[1]);
        if (dot(n,pull)*det<=0. || std::abs(dot(n,cross(pull,p)))>tol*.01*std::abs(dot(n,pull))) return {};
    }
    for (auto e : body.edges()) {
        const auto &edge=body.edge(e);
        const auto hits=planeRoots(*edge.curve,edge.range,pull,dot(origin,pull),tol);
        if (!hits.coincident.empty() || !hits.parameters.empty()) return {};
        const auto p=flat(body.vertex(body.edgeStart(e)).point-center);
        const auto d=flat(body.vertex(body.edgeEnd(e)).point-center)-p;
        if (norm(cross(p,d))<=(radii.back()+tol)*norm(d)) return {};
    }
    require(det*(face.sense ? angle : -angle)>0.,"sformo: invertire il segno per gli anelli neutri");
    std::vector<double> breaks,signs;
    const auto add=[&](double radius,double sign) {
        if (!signs.empty() && signs.back()==sign) return;
        if (!signs.empty()) breaks.push_back(radius);
        signs.push_back(sign);
    };
    double prev=0.;

    for (std::size_t i=0;i<radii.size();++i) {
        const double r=radii[i];
        const double h=height(ray->point(u0+.5*(prev+r)/norm(du)));
        if (std::abs(h)<=tol) return {};
        const double sign=std::copysign(1.,h);
        if (i) add(prev,sign);
        add(.5*(prev+r),-sign);
        prev=r;
    }
    add(prev,std::copysign(1.,height(ray->point(u.hi))));
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::map<int,int> vertices;
    std::vector<HistoryLink> vLinks,eLinks;
    const HistoryLink generated{0,EntityKind::Face,id.index,HistoryRelation::Generated};
    double base=radii.front();
    for (std::size_t i=0;i<signs.size();++i) {
        const auto semi=signs[i]*std::abs(angle);
        auto cone=std::make_shared<ConicalSurface>(Frame3(center,pull,x),semi,base);
        Body::BuildFace patch{cone,semi*angle<0.,{{}}};
        if (i<breaks.size()) {
            const double r=breaks[i],h=(r-base)/std::tan(semi);
            const auto o=center+h*pull;
            const int key=int(points.size());
            points.push_back(o+r*x);
            vLinks.push_back(generated);
            edges.push_back({key,key,std::make_shared<Circle<3>>(o,x,y,r),{0.,kTwoPi}});
            eLinks.push_back(generated);
            patch.loops.front().push_back({int(i),angle>0.,{}});
            base=2.*r-base;
        } else {
            const auto map=[&](Vec3 p) {
                const auto d=flat(p-center);
                return center+d+((norm(d)-base)/std::tan(semi))*pull;
            };
            for (auto vtx : body.vertices()) {
                vertices.emplace(vtx.index,int(points.size()));
                points.push_back(map(body.vertex(vtx).point));
                vLinks.push_back({0,EntityKind::Vertex,vtx.index,HistoryRelation::Modified});
            }
            for (auto fin : body.loopFins(face.loops.front())) {
                const auto key=body.fin(fin).edge;
                const auto &e=body.edge(key);
                auto curve=fitCurve([&](double t){return map(e.curve->point(t));},e.range,e.curve->breakpoints(e.range),tol*.1);
                patch.loops.front().push_back({int(edges.size()),body.fin(fin).sense,{}});
                edges.push_back({vertices.at(body.edgeStart(key).index),vertices.at(body.edgeEnd(key).index),curve,e.range});
                eLinks.push_back({0,EntityKind::Edge,key.index,HistoryRelation::Modified});
            }
        }
        if (i) patch.loops.push_back({{int(i-1),angle<0.,{}}});
        faces.push_back(std::move(patch));
    }
    return finishRings(body,points,edges,faces,vLinks,eLinks,history);
}

template<class Product>
double verifiedFactor(const BSplineSurface &s,Interval u,Interval v,Vec3 origin,Vec3 z,
                      double tol,int n,const Product &product) {
    const auto flat=[&](Vec3 p){return p-dot(p,z)*z;};
    const auto a=s.point(u.lo,v.lo);
    const auto x=flat(s.point(u.hi,v.lo)-a),y=flat(s.point(u.lo,v.hi)-a);
    // La curvatura può cambiare oltre la cucitura. Accetta
    // un fattore biquadratico per campata se i suoi coefficienti di
    // Bernstein hanno segno costante e il prodotto riproduce la quota.
    double sign=0.;
    const auto U=s.uBreakpoints(u),V=s.vBreakpoints(v);
    for (std::size_t i=1;i<U.size();++i) for (std::size_t j=1;j<V.size();++j) {
        const Interval I{U[i-1],U[i]},J{V[j-1],V[j]};
        double factors[3][3];
        // Non dividere per una quota nulla quando un nodo di
        // interpolazione cade proprio su una traccia.
        bool valid=false;
        for (double width : {.5,.4,.3,.2}) {
            // Sfalsare le due griglie evita di campionare sempre la diagonale.
            const double offset=.37*(1.-2*width),other=.21*(1.-2*width);
            valid=true;
            for (int l=0;l<3 && valid;++l) for (int m=0;m<3;++m) {
                const auto p=s.point(I.lo+(offset+l*width)*I.length(),J.lo+(other+m*width)*J.length());
                const double level=dot(p-origin,z),den=product(p);
                if (std::abs(level)<=tol || den==0.) {
                    valid=false;
                    break;
                }
                factors[l][m]=level/den;
            }
            if (!valid) continue;
            const auto coefficients=[&](double &first,double &middle,double &last,double offset) {
                const double second=(last-2*middle+first)/(2*width*width);
                const double slope=(middle-first)/width-second*width;
                first+=offset*(second*offset-slope);
                middle=first+.5*slope-offset*second;
                last=first+slope+(1-2*offset)*second;
            };
            for (auto &row : factors) coefficients(row[0],row[1],row[2],other);
            for (int k=0;k<3;++k) coefficients(factors[0][k],factors[1][k],factors[2][k],offset);
            break;
        }
        if (!valid) return {};
        if (!sign) sign=std::copysign(1.,factors[0][0]);
        for (auto &row : factors) for (double c : row)
            if (!std::isfinite(c) || c*sign<=0.) return {};
        const auto us=verificationNodes({I.lo,I.hi},s.uDegree()+n+2);
        const auto vs=verificationNodes({J.lo,J.hi},s.vDegree()+n+2);
        const auto quadratic=[](double t,double a0,double a1,double a2) {
            return (1-t)*(1-t)*a0+2*t*(1-t)*a1+t*t*a2;
        };
        for (double t : us) for (double r : vs) {
            const auto p=s.point(t,r);
            const auto row=[&](int k) {
                return quadratic((r-J.lo)/J.length(),factors[k][0],factors[k][1],factors[k][2]);
            };
            const double scale=quadratic((t-I.lo)/I.length(),row(0),row(1),row(2));
            if (distance(flat(p-a),((t-u.lo)/u.length())*x+((r-v.lo)/v.length())*y)>tol*.01 ||
                std::abs(dot(p-origin,z)-scale*product(p))>tol*.1) return {};
        }
    }
    return sign;
}

// La curvatura delle sezioni a quota zero individua cerchi candidati.
// Si accetta la rete soltanto dopo aver verificato l'identità polinomiale
// su tutte le campate e la proiezione affine sul piano neutro.
struct Ring { Vec3 c; double r; int parent=-1; };

std::vector<Ring> findRings(const BSplineSurface &s,Interval u,Interval v,Vec3 origin,Vec3 z,
                            double tol=linearResolution()) {
    // Conserva la precisione delle derivate di ordine elevato. Per una
    // pezza posizionata, porta il piano nel riferimento dei poli nativi
    // e applica la posa solo ai centri e raggi ormai verificati.
    if (s.basis()) {
        const auto &pose=s.placement();
        const auto inverse=pose.inverted();
        const auto direction=inverse.applyToVector(z);
        const double ratio=norm(direction);
        auto rings=findRings(*s.basis(),u,v,inverse.applyToPoint(origin),direction/ratio,tol*ratio);
        for (auto &ring : rings) {
            ring.c=pose.applyToPoint(ring.c);
            ring.r/=ratio;
        }
        return rings;
    }
    const auto flat=[&](Vec3 p){return p-dot(p,z)*z;};
    const auto a=s.point(u.lo,v.lo);
    const auto x=flat(s.point(u.hi,v.lo)-a),y=flat(s.point(u.lo,v.hi)-a);
    if (std::abs(dot(z,cross(x,y)))<=angularResolution()*norm(x)*norm(y)) return {};
    std::vector<Ring> rings;
    const int degree=std::min(s.uDegree(),s.vDegree());
    if (degree<4) return {};
    for (double t : {u.lo,u.hi}) for (double r : {v.lo,v.hi})
        if (dot(s.point(t,r)-origin,z)*dot(a-origin,z)<=tol*tol) return {};
    // Vicino a una secante la quota ha gradiente quasi nullo.
    // Preferisci i centri ricavati dalle sezioni meglio condizionate.
    std::vector<std::pair<double,Ring>> candidates;
    for (bool along : {false,true}) for (int k=1;k<24;++k) {
        const auto across=along ? u : v;
        const double t=across.lo+across.length()*k/24.;
        auto cut=along ? s.uIso(t) : s.vIso(t);
        if (!cut) return {};
        const auto hits=planeRoots(*cut,along ? v : u,z,dot(origin,z),tol*.001);
        if (!hits.coincident.empty()) return {};
        for (double q : hits.parameters) {
            Vec3 d[9];
            s.evaluate(along ? t : q,along ? q : t,2,d);
            const auto du=flat(d[3]),dv=flat(d[1]);
            const double det=dot(z,cross(du,dv));
            if (std::abs(det)<=angularResolution()*norm(du)*norm(dv)) return {};
            const double b=dot(z,d[3]),c=dot(z,d[1]);
            const auto grad=(b*cross(dv,z)+c*cross(z,du))/det;
            const double h=dot(z-grad,c*c*d[6]-2*b*c*d[4]+b*b*d[2]);
            if (h==0.) continue;
            const auto delta=(squaredNorm(c*du-b*dv)/h)*grad;
            const Ring ring{origin+flat(d[0]-origin)-delta,norm(delta)};
            if (!(ring.r>tol && ring.r<norm(x)+norm(y))) continue;
            candidates.emplace_back(norm(grad),ring);
        }
    }
    std::stable_sort(candidates.begin(),candidates.end(),[](const auto &l,const auto &r){
        return l.first>r.first;
    });
    for (const auto &item : candidates) {
        const auto &ring=item.second;
        if (std::none_of(rings.begin(),rings.end(),[&](const Ring &p){
            return distance(ring.c,p.c)+std::abs(ring.r-p.r)<tol;
        })) rings.push_back(ring);
        if (int(rings.size())==degree/2) break;
    }
    // Una traccia molto piccola può stare fra due sezioni esplorative.
    // Divisi i cerchi noti, un ultimo fattore circolare è quadratico.
    // Ricavalo dalle differenze sul bordo e sottoponilo alla stessa
    // verifica d'identità che vale per le tracce trovate per curvatura.
    if (!rings.empty() && 2*int(rings.size()+1)<=degree) {
        const auto residual=[&](Vec3 p) {
            double h=dot(p-origin,z);
            for (const auto &ring : rings) h/=squaredNorm(flat(p-ring.c))-ring.r*ring.r;
            return h;
        };
        const double h=residual(a);
        const double hx=residual(s.point(u.hi,v.lo)),hy=residual(s.point(u.lo,v.hi));
        const double k=2*(h+hx-2*residual(s.point(u.lo+.5*u.length(),v.lo)))/squaredNorm(x);
        const double l=2*(h+hy-2*residual(s.point(u.lo,v.lo+.5*v.length())))/squaredNorm(y);
        if (std::isfinite(k) && k!=0. && std::abs(k-l)<=angularResolution()*std::abs(k)) {
            const double b=.5*(squaredNorm(x)+(h-hx)/k),c=.5*(squaredNorm(y)+(h-hy)/k);
            const auto delta=(b*cross(y,z)+c*cross(z,x))/dot(z,cross(x,y));
            const double r2=squaredNorm(delta)-h/k;
            if (r2>tol*tol && r2<squaredNorm(x)+squaredNorm(y))
                rings.push_back({origin+flat(a-origin)+delta,std::sqrt(r2)});
        }
    }
    if (rings.size()<2) return {};
    std::sort(rings.begin(),rings.end(),[](auto &l,auto &r){return l.r<r.r;});
    for (const auto &outer : rings) {
        const auto offset=flat(outer.c-a);
        for (auto side : {x,y}) {
            const double h=dot(z,cross(normalized(side),offset));
            const double w=dot(z,cross(normalized(side),x+y));
            if (h*w<=0. || std::abs(h)<=outer.r+tol || std::abs(w)-std::abs(h)<=outer.r+tol) return {};
        }
    }
    const auto product=[&](Vec3 p){
        double value=1.;
        for (const auto &circle : rings) value*=squaredNorm(flat(p-circle.c))-circle.r*circle.r;
        return value;
    };
    // Per prodotti di grado elevato la divisione presso uno zero
    // multiplo amplifica il rumore. Prova prima il fattore costante
    // stimato nel vertice con la quota di modulo maggiore.
    double peak=0.,scale=0.;
    for (double t : {u.lo,u.hi}) for (double r : {v.lo,v.hi}) {
        const auto p=s.point(t,r);
        const double h=dot(p-origin,z);
        if (std::abs(h)>peak) {peak=std::abs(h);scale=h/product(p);}
    }
    const auto constant=[&](){
        if (!std::isfinite(scale) || scale==0.) return false;
        const auto us=verificationNodes(s.uBreakpoints(u),s.uDegree()+2*int(rings.size()));
        const auto vs=verificationNodes(s.vBreakpoints(v),s.vDegree()+2*int(rings.size()));
        for (double t : us) for (double r : vs) {
            const auto p=s.point(t,r);
            if (distance(flat(p-a),((t-u.lo)/u.length())*x+((r-v.lo)/v.length())*y)>tol*.01 ||
                std::abs(dot(p-origin,z)-scale*product(p))>tol*.1) return false;
        }
        return true;
    };
    if (!constant() && !verifiedFactor(s,u,v,origin,z,tol,2*int(rings.size()),product)) return {};
    return rings;
}

// Due tracce esterne: la differenza delle distanze separa i due
// domini. Se sono secanti, la somma delle distanze delimita anche
// una lente. Allo zero di questa lente non occorre un arco degenere.
std::optional<Body> pairSections(const Body &body,const std::vector<Ring> &rings,
                                 Vec3 z,double angle,double sign,BodyHistory &history) {
    const auto id=body.faces().front();
    const auto &face=body.face(id);
    const double tol=linearResolution();
    const auto mid=.5*(rings[0].c+rings[1].c);
    const auto x=normalized(rings[1].c-rings[0].c),y=cross(z,x);
    const double c=.5*distance(rings[0].c,rings[1].c);
    const double a=.5*(rings[0].r-rings[1].r),r=.5*(rings[0].r+rings[1].r);
    if (c<=std::abs(a)+tol) return {};
    const double b=std::sqrt((c-a)*(c+a)),semi=std::copysign(std::abs(angle),sign);
    const double slope=1./std::tan(semi);
    const auto flat=[&](Vec3 p){return p-dot(p-mid,z)*z;};
    const auto side=[&](Vec3 p){return dot(p-mid,x)-a*std::hypot(1.,dot(p-mid,y)/b);};
    const auto lift=[&](Vec3 p,int i){return p+slope*(distance(p,rings[i].c)-rings[i].r)*z;};
    const bool lens=r>c+tol;
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::vector<HistoryLink> vLinks,eLinks;
    const HistoryLink generated{0,EntityKind::Face,id.index,HistoryRelation::Generated};
    for (int i=0;i<(lens ? 4 : 2);++i) {
        const auto &circle=rings[i<2 ? i : 3-i];
        const double tilt=i<2 ? semi : -semi;
        faces.push_back({std::make_shared<ConicalSurface>(Frame3(circle.c,z,x),tilt,circle.r),
                         tilt*angle<0.,{{}}});
    }
    const auto add=[&](CurvePtr<3> curve,Interval range,int left,int right,HistoryLink link) {
        const auto vertex=[&](Vec3 p){
            for (int i=0;i<int(points.size());++i) if (distance(points[i],p)<=tol) return i;
            points.push_back(p);
            vLinks.push_back(link.kind==EntityKind::Edge ?
                HistoryLink{0,EntityKind::Edge,link.index,HistoryRelation::Generated} : generated);
            return int(points.size())-1;
        };
        const int from=vertex(curve->point(range.lo)),to=vertex(curve->point(range.hi));
        const int key=int(edges.size());
        edges.push_back({from,to,curve,range});
        eLinks.push_back(link);
        faces[left].loops.front().push_back({key,angle>0.,{}});
        if (right>=0) faces[right].loops.front().push_back({key,angle<0.,{}});
    };
    std::vector<double> ends;
    for (auto fin : body.loopFins(face.loops.front())) {
        const auto key=body.fin(fin).edge;
        const auto start=body.finStart(fin),stop=body.finEnd(fin);
        auto p=flat(body.vertex(start).point),q=flat(body.vertex(stop).point);
        if (angle<0.) std::swap(p,q);
        const auto at=[&](double t){return p+t*(q-p);};
        // La bisettrice è un ramo d'iperbole (una retta a raggi uguali).
        // Evita la radice doppia artificiale del quadrato della
        // differenza quando i raggi sono quasi uguali.
        std::vector<double> cuts{0.,1.},spans{0.,1.};
        const double dx=dot(q-p,x),dy=dot(q-p,y);
        if (std::abs(dx*b)<std::abs(a*dy)) {
            const double k=dx*b/(a*dy);
            const double t=(b*k/std::sqrt(1-k*k)-dot(p-mid,y))/dy;
            if (t>0. && t<1.) spans.insert(spans.begin()+1,t);
        }
        for (std::size_t k=1;k<spans.size();++k) {
            double lo=spans[k-1],hi=spans[k];
            const double initial=side(at(lo));
            if (initial*side(at(hi))>=0.) continue;
            for (int step=0;step<60;++step) {
                const double t=.5*(lo+hi);
                if (initial*side(at(t))>0.) lo=t;
                else hi=t;
            }
            if (distance(at(lo),p)>tol && distance(at(lo),q)>tol) cuts.push_back(lo);
        }
        std::sort(cuts.begin(),cuts.end());
        for (std::size_t k=1;k<cuts.size();++k) {
            const Interval span{cuts[k-1],cuts[k]};
            const int which=side(at(.5*(span.lo+span.hi)))>0. ? 1 : 0;
            if (std::abs(side(at(span.lo)))<=tol) ends.push_back(dot(at(span.lo)-mid,y));
            auto curve=fitCurve([&](double t){return lift(at(t),which);},span,{span.lo,span.hi},tol*.1);
            add(curve,span,which,-1,{0,EntityKind::Edge,key.index,HistoryRelation::Modified});
            if (k==1) vLinks[edges.back().start]={0,EntityKind::Vertex,(angle>0. ? start : stop).index,HistoryRelation::Modified};
        }
    }
    if (ends.size()!=2) return {};
    std::sort(ends.begin(),ends.end());
    const auto seam=[&](double low,double high,bool inner) {
        // Parametrizzazione razionale dell'iperbole tramite la
        // tangente iperbolica del semiangolo.
        const double l=low/(b+std::hypot(b,low)),h=high/(b+std::hypot(b,high));
        const double k=inner ? -slope : slope;
        std::vector<Vec3> poles;
        std::vector<double> weights;
        for (int j=0;j<3;++j) {
            const double p=j==0 ? l : h,q=j==2 ? h : l;
            const double w=(1+p*q)/(1-p*q);
            poles.push_back(mid+a*w*x+b*(p+q)/(1-p*q)*y+k*(c*w-r)*z);
            weights.push_back(1-p*q);
        }
        auto curve=std::make_shared<BSplineCurve<3>>(2,std::vector<double>{0,0,0,1,1,1},poles,weights);
        add(curve,{0.,1.},inner ? 2 : 0,inner ? 3 : 1,generated);
    };
    if (lens) {
        const double minor=std::sqrt((r-c)*(r+c)),beta=std::acos(a/c);
        const double height=minor*std::sin(beta);
        if (ends[0]>=-height || ends[1]<=height) return {};
        seam(ends[0],-height,false);
        seam(-height,height,true);
        seam(height,ends[1],false);
        for (int i=0;i<2;++i) {
            const double k=i==0 ? slope : -slope;
            const auto major=r*x+k*c*z;
            auto curve=std::make_shared<Ellipse<3>>(mid-k*a*z,normalized(major),y,norm(major),minor);
            add(curve,i==0 ? Interval{beta,kTwoPi-beta} : Interval{-beta,beta},i+2,i,generated);
        }
    } else seam(ends.front(),ends.back(),false);
    for (auto &patch : faces) {
        auto &loop=patch.loops.front();
        for (std::size_t i=1;i<loop.size();++i) {
            const auto last=loop[i-1];
            const int tip=last.sense ? edges[last.edge].end : edges[last.edge].start;
            auto it=std::find_if(loop.begin()+i,loop.end(),[&](const auto &f){
                return (f.sense ? edges[f.edge].start : edges[f.edge].end)==tip;
            });
            if (it==loop.end()) return {};
            std::iter_swap(loop.begin()+i,it);
        }
    }
    return finishRings(body,points,edges,faces,vLinks,eLinks,history);
}

// Dal centro del figlio, il reciproco della distanza dalla bisettrice
// è A+B cos(t)+C sin(t). Il massimo seleziona il primo incontro con
// un fratello o con il genitore. I cambi di massimo sono i nodi tripli.
struct Limit {
    int other;
    double a,b,c;
    double value(double t) const {return a+b*std::cos(t)+c*std::sin(t);}
};

// Diagramma della distanza dalle circonferenze. In coordinate polari
// centrate in i le due bisettrici |di|=|dj| hanno inverso del raggio
// affine in cos(t),sin(t). Anche gli eventi tripli sono quindi lineari
// nelle stesse coordinate. Il segno degli altri fattori sceglie la falda.
std::optional<Body> intersectingRings(const Body &body,const std::vector<Ring> &rings,
                                      Vec3 z,Vec3 x,double angle,double sign,BodyHistory &history) {
    const auto id=body.faces().front();
    const int n=int(rings.size());
    const auto y=cross(z,x);
    const double tol=linearResolution(),semi=std::copysign(std::abs(angle),sign);
    const auto flat=[&](Vec3 p){return p-dot(p-rings.front().c,z)*z;};
    struct Side { Vec3 p,d,normal; int edge,vertex; std::vector<double> cuts; };
    std::vector<Side> sides;
    for (auto fin : body.loopFins(body.face(id).loops.front())) {
        auto a=body.finStart(fin),b=body.finEnd(fin);
        if (angle<0.) std::swap(a,b);
        const auto p=flat(body.vertex(a).point),d=flat(body.vertex(b).point)-p;
        sides.push_back({p,d,normalized(cross(z,d)),body.fin(fin).edge.index,a.index,{0.,1.}});
    }
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::vector<HistoryLink> vLinks,eLinks;
    const HistoryLink generated{0,EntityKind::Face,id.index,HistoryRelation::Generated};
    const auto vertex=[&](Vec3 p){
        for (int i=0;i<int(points.size());++i) if (distance(points[i],p)<=tol) return i;
        points.push_back(p);
        vLinks.push_back(generated);
        return int(points.size())-1;
    };
    // Ogni arco neutro fra due incroci genera una cella. Un arco
    // chiuso può avere più contorni, per esempio intorno a una lente.
    std::vector<std::vector<double>> sectors(n);
    for (int i=0;i<n;++i) for (int j=0;j<n;++j) if (i!=j) {
        const auto d=rings[j].c-rings[i].c;
        const double r=rings[i].r,s=rings[j].r,h=norm(d);
        if (h<=std::abs(r-s)+tol || h>=r+s-tol) continue;
        const double a=std::atan2(dot(d,y),dot(d,x)),b=std::acos(std::clamp((h*h+r*r-s*s)/(2*r*h),-1.,1.));
        for (double t : {a-b,a+b}) sectors[i].push_back(std::fmod(t+kTwoPi,kTwoPi));
    }
    for (auto &v : sectors) std::sort(v.begin(),v.end());
    using Cell=std::pair<int,int>;
    std::map<Cell,std::vector<Body::BuildFin>> paths;
    const auto cell=[&](int i,int parity,Vec3 q){
        const auto d=q-rings[i].c;
        const auto &v=sectors[i];
        const double t=std::fmod(std::atan2(dot(d,y),dot(d,x))+kTwoPi,kTwoPi);
        const auto it=std::upper_bound(v.begin(),v.end(),t);
        return Cell{parity*(i+1),it==v.end() ? 0 : int(it-v.begin())};
    };
    const auto add=[&](CurvePtr<3> curve,Interval span,HistoryLink link){
        const int from=vertex(curve->point(span.lo)),to=vertex(curve->point(span.hi));
        if (from==to) return -1;
        edges.push_back({from,to,curve,span});
        eLinks.push_back(link);
        return int(edges.size())-1;
    };
    const auto level=[&](Vec3 p,int i){return distance(p,rings[i].c)-rings[i].r;};
    for (int i=0;i<n;++i) {
        const auto &p=rings[i];
        std::vector<Limit> limits;
        for (int j=0;j<n;++j) if (i!=j) for (int branch : {1,-1}) {
            const auto d=rings[j].c-p.c;
            const double sum=p.r-branch*rings[j].r;
            if (std::abs(std::abs(sum)-norm(d))<=tol) continue;
            const double k=2./(sum*sum-squaredNorm(d));
            limits.push_back({branch*(j+1),k*sum,-k*dot(d,x),-k*dot(d,y)});
        }
        for (const auto &l : limits) {
            const int j=std::abs(l.other)-1,branch=l.other>0 ? 1 : -1;
            if (j<=i) continue;
            std::vector<double> cuts{0.,kTwoPi};
            const auto roots=[&](double a,double b,double c){
                const double r=std::hypot(b,c);
                if (r==0. || std::abs(a)>(1.+4096*kMachineEpsilon)*r) return;
                // Il discriminante di un contatto doppio può cambiare
                // segno per arrotondamento dei centri ricostruiti.
                const double alpha=r-std::abs(a)<=4096*kMachineEpsilon*r ?
                    (a<0. ? 0. : kPi) : std::acos(-a/r);
                for (double t : {alpha,-alpha})
                    cuts.push_back(std::fmod(std::atan2(c,b)+t+kTwoPi,kTwoPi));
            };
            roots(l.a,l.b,l.c);
            // Gli estremi del denominatore separano archi monotoni.
            // Il peso intermedio resta positivo anche vicino a una tangenza.
            roots(0.,l.c,-l.b);
            roots(l.a-1./p.r,l.b,l.c);
            for (const auto &m : limits) if (std::abs(m.other)!=j+1)
                roots(l.a-m.a,l.b-m.b,l.c-m.c);
            for (const auto &s : sides) {
                const double h=dot(s.normal,p.c-s.p);
                roots(h*l.a,h*l.b+dot(s.normal,x),h*l.c+dot(s.normal,y));
            }
            std::sort(cuts.begin(),cuts.end());
            for (std::size_t k=1;k<cuts.size();++k) {
                const double lo=cuts[k-1],hi=cuts[k],mid=.5*(lo+hi);
                if (hi-lo<=angularResolution() || l.value(mid)<=0.) continue;
                const auto q=p.c+(std::cos(mid)*x+std::sin(mid)*y)/l.value(mid);
                const double di=level(q,i);
                if (std::abs(level(q,j)-branch*di)>tol ||
                    std::any_of(sides.begin(),sides.end(),[&](const Side &s){return dot(q-s.p,s.normal)<0.;})) continue;
                int parity=branch*(di<0. ? -1 : 1);
                for (int m=0;m<n;++m) if (m!=i && m!=j) {
                    const double dm=level(q,m);
                    if (std::abs(dm)<std::abs(di)) {parity=0;break;}
                    if (dm<0.) parity=-parity;
                }
                if (!parity) continue;
                const int parts=1+int((hi-lo)/(kPi/4));
                for (int h=0;h<parts;++h) {
                    const double start=lo+(hi-lo)*h/parts,step=.5*(hi-lo)/parts;
                    std::vector<Vec3> poles;
                    std::vector<double> weights;
                    for (int m=0;m<3;++m) {
                        const double b=std::cos(start+m*step),c=std::sin(start+m*step),w=m==1 ? std::cos(step) : 1.;
                        const double den=l.a*w+l.b*b+l.c*c;
                        if (!(den>0.)) return {};
                        weights.push_back(den);
                        poles.push_back(p.c+(b*x+c*y)/den+parity*((w/den-p.r)/std::tan(semi))*z);
                    }
                    const int e=add(std::make_shared<BSplineCurve<3>>(2,std::vector<double>{0,0,0,1,1,1},poles,weights),{0,1},generated);
                    if (e<0) continue;
                    paths[cell(i,parity,q)].push_back({e,di*angle>0.,{}});
                    paths[cell(j,branch*parity,q)].push_back({e,di*angle<0.,{}});
                    for (int v : {edges[e].start,edges[e].end}) for (auto &s : sides) {
                        const auto d=points[v]-s.p;
                        const double t=dot(d,s.d)/squaredNorm(s.d);
                        if (t>0. && t<1. && std::abs(dot(d,s.normal))<=tol) s.cuts.push_back(t);
                    }
                }
            }
        }
    }
    for (auto &s : sides) {
        std::sort(s.cuts.begin(),s.cuts.end());
        double lo=0.;
        for (double hi : s.cuts) {
            if ((hi-lo)*norm(s.d)<=tol) continue;
            const auto q=s.p+.5*(lo+hi)*s.d;
            int owner=0;
            for (int i=1;i<n;++i) if (level(q,i)<level(q,owner)) owner=i;
            const auto lift=[&](double t){
                const auto p=s.p+t*s.d;
                return p+(level(p,owner)/std::tan(semi))*z;
            };
            const int e=add(fitCurve(lift,{lo,hi},{lo,hi},tol*.1),{lo,hi},{0,EntityKind::Edge,s.edge,HistoryRelation::Modified});
            if (e<0) return {};
            paths[cell(owner,1,q)].push_back({e,angle>0.,{}});
            vLinks[edges[e].start]=lo==0. ? HistoryLink{0,EntityKind::Vertex,s.vertex,HistoryRelation::Modified}
                                           : HistoryLink{0,EntityKind::Edge,s.edge,HistoryRelation::Generated};
            lo=hi;
        }
    }
    for (auto &[key,path] : paths) {
        const auto &p=rings[std::abs(key.first)-1];
        const double tilt=key.first>0 ? semi : -semi;
        const auto from=[&](Body::BuildFin f){return f.sense ? edges[f.edge].start : edges[f.edge].end;};
        const auto to=[&](Body::BuildFin f){return f.sense ? edges[f.edge].end : edges[f.edge].start;};
        faces.push_back({std::make_shared<ConicalSurface>(Frame3(p.c,z,x),tilt,p.r),tilt*angle<0.,{}});
        while (!path.empty()) {
            auto &loop=faces.back().loops.emplace_back();
            loop.push_back(path.back());
            path.pop_back();
            while (to(loop.back())!=from(loop.front())) {
                auto it=std::find_if(path.begin(),path.end(),[&](auto f){return from(f)==to(loop.back());});
                if (it==path.end()) return {};
                loop.push_back(*it);
                path.erase(it);
            }
        }
    }
    return finishRings(body,points,edges,faces,vLinks,eLinks,history);
}

// Recupera P da P(g(t)) su una direzione della rete. La proiezione
// di un bordo fornisce g. Le potenze di g hanno i primi k coefficienti
// nulli, quindi il sistema è triangolare. Verifica anche tutti i poli
// non usati nella soluzione prima di sostituire la carta.
std::optional<BSplineSurface> unwrapChart(const BSplineSurface &s,Vec3 z,bool along) {
    const int n=along ? s.uDegree() : s.vDegree(),count=along ? s.vPoleCount() : s.uPoleCount();
    if (n<4) return {};
    const auto pole=[&](int i,int j){return along ? s.pole(i,j) : s.pole(j,i);};
    const Vec3 delta=pole(n,0)-pole(0,0),x=delta-dot(delta,z)*z;
    const double tol=linearResolution()*.001;
    if (norm(x)<=linearResolution()) return {};
    const BernsteinPolynomial unit({0.,1.});
    BernsteinPolynomial g({0.}),power({1.});
    int m=0;
    for (int k=1;k<=n/2;++k) {
        power=power*unit;
        const double a=dot(pole(k,0)-pole(0,0),x)/squaredNorm(x);
        g=g+power*((a-g.elevated(n).coefficients()[k])/power.elevated(n).coefficients()[k]);
        const auto test=g.elevated(n);
        bool match=true;
        for (int i=0;i<=n;++i)
            if (std::abs(dot(pole(i,0)-pole(0,0),x)/norm(x)-test.coefficients()[i]*norm(x))>tol) match=false;
        if (match) {m=k;break;}
    }
    if (m<2) return {};
    auto coeff=g.coefficients();
    coeff.back()=1.;
    g=BernsteinPolynomial(coeff);
    const auto velocity=g.derivative();
    for (double d : velocity.coefficients()) if (!(d>angularResolution())) return {};
    const int degree=n/m;
    std::vector<Vec3> poles((degree+1)*count);
    std::vector<BernsteinPolynomial> source,target;
    BernsteinPolynomial a({1.}),b({1.});
    for (int k=1;k<=degree;++k) {
        a=a*g;
        b=b*unit;
        source.push_back(a.elevated(n));
        target.push_back(b.elevated(degree));
    }
    for (int j=0;j<count;++j) {
        std::vector<Vec3> row(degree+1,pole(0,j)),residual;
        for (int i=0;i<=n;++i) residual.push_back(pole(i,j)-pole(0,j));
        for (int k=1;k<=degree;++k) {
            const auto &basis=source[k-1].coefficients();
            const Vec3 factor=residual[k]/basis[k];
            for (int i=k;i<=n;++i) residual[i]-=basis[i]*factor;
            for (int i=k;i<=degree;++i) row[i]+=target[k-1].coefficients()[i]*factor;
        }
        for (auto r : residual) if (!(norm(r)<=tol)) return {};
        for (int i=0;i<=degree;++i) poles[along ? i*count+j : j*(degree+1)+i]=row[i];
    }
    const auto range=along ? s.uDomain() : s.vDomain();
    std::vector<double> knots(degree+1,range.lo);
    knots.insert(knots.end(),degree+1,range.hi);
    return BSplineSurface(along ? degree : s.uDegree(),along ? s.vDegree() : degree,
                          along ? knots : s.uKnots(),along ? s.vKnots() : knots,
                          along ? degree+1 : count,along ? count : degree+1,poles);
}

// Proiezione rettangolare con parametri accoppiati. Sui lati iniziali
// X(0,v)=Y(u,0)=0. Il coefficiente (i,j) di X^i Y^j è quindi il
// primo non nullo nella base delle potenze e si può risolvere per gradi.
std::optional<BSplineSurface> coupledChart(const BSplineSurface &s,Vec3 z) {
    const int n=s.uDegree(),m=s.vDegree();
    if (n<2 || m<2) return {};
    const auto flat=[&](Vec3 p){return p-dot(p,z)*z;};
    const auto p=s.pole(0,0),x=flat(s.pole(n,0)-p),y=flat(s.pole(0,m)-p);
    const double tol=linearResolution()*.001;
    if (norm(x)<=linearResolution() || norm(y)<=linearResolution() ||
        std::abs(dot(x,y))>angularResolution()*norm(x)*norm(y)) return {};
    const auto uv=[&](int i,int j){
        const auto d=s.pole(i,j)-p;
        return Vec2{dot(d,x)/squaredNorm(x),dot(d,y)/squaredNorm(y)};
    };
    double xu=1.,yv=1.,xv=0.,yu=0.;
    for (int i=0;i<=n;++i) for (int j=0;j<=m;++j) {
        const auto a=uv(i,j);
        if (((!i || i==n) && std::abs(a.x()-double(i)/n)*norm(x)>tol) ||
            ((!j || j==m) && std::abs(a.y()-double(j)/m)*norm(y)>tol)) return {};
        if (i) {
            const auto d=n*(a-uv(i-1,j));
            xu=std::min(xu,d.x());
            yu=std::max(yu,std::abs(d.y()));
        }
        if (j) {
            const auto d=m*(a-uv(i,j-1));
            yv=std::min(yv,d.y());
            xv=std::max(xv,std::abs(d.x()));
        }
    }
    // Limiti di Bernstein delle quattro derivate del Jacobiano.
    if (!(xu>0. && yv>0. && xu*yv>xv*yu+angularResolution()) ||
        std::max(xv*norm(x),yu*norm(y))<=tol) return {};
    constexpr int limit=6;
    using Jet=std::array<std::array<double,limit+1>,limit+1>;
    const auto choose=[](int n,int k){
        double r=1.;
        for (int i=1;i<=k;++i) r*=double(n-i+1)/i;
        return r;
    };
    const int N=std::min(n,limit),M=std::min(m,limit);
    Jet X{},Y{},H{};
    for (int i=0;i<=N;++i) for (int j=0;j<=M;++j) {
        for (int l=0;l<=i;++l) for (int k=0;k<=j;++k) {
            const double c=((i+j-l-k)%2 ? -1. : 1.)*choose(i,l)*choose(j,k)*choose(n,i)*choose(m,j);
            if (i) X[i][j]+=c*uv(l,k).x();
            if (j) Y[i][j]+=c*uv(l,k).y();
            H[i][j]+=c*dot(s.pole(l,k)-p,z);
        }
    }
    const auto multiply=[&](const Jet &a,const Jet &b){
        Jet result{};
        for (int i=0;i<=N;++i) for (int j=0;j<=M;++j) if (a[i][j]!=0.)
            for (int k=0;k<=N-i;++k) for (int l=0;l<=M-j;++l) result[i+k][j+l]+=a[i][j]*b[k][l];
        return result;
    };
    Jet column{},height{};
    column[0][0]=1.;
    int nu=2,nv=2;
    for (int i=0;i<=N;++i) {
        Jet term=column;
        for (int j=0;j<=M;++j) {
            const double c=H[i][j]/term[i][j];
            if (!std::isfinite(c)) return {};
            if (std::abs(c)>linearResolution()) {
                height[i][j]=c;
                nu=std::max(nu,i);
                nv=std::max(nv,j);
            }
            for (int k=i;k<=N;++k) for (int l=j;l<=M;++l) H[k][l]-=c*term[k][l];
            term=multiply(term,Y);
        }
        column=multiply(column,X);
    }
    // Il residuo è un polinomio di grado al più n*(nu+nv) in U
    // e m*(nu+nv) in V. Verifica anche i termini oltre il getto.
    const auto u=s.uDomain(),v=s.vDomain();
    const auto U=verificationNodes({u.lo,u.hi},n*(nu+nv)),V=verificationNodes({v.lo,v.hi},m*(nu+nv));
    for (double t : U) for (double r : V) {
        const auto d=s.point(t,r)-p;
        double h=0.;
        for (int i=nu;i>=0;--i) {
            double a=0.;
            for (int j=nv;j>=0;--j) a=a*dot(d,y)/squaredNorm(y)+height[i][j];
            h=h*dot(d,x)/squaredNorm(x)+a;
        }
        if (!(std::abs(h-dot(d,z))<=tol)) return {};
    }
    const auto knots=[](int degree,Interval r){
        std::vector<double> k(degree+1,r.lo);
        k.insert(k.end(),degree+1,r.hi);
        return k;
    };
    std::vector<Vec3> poles;
    for (int i=0;i<=nu;++i) for (int j=0;j<=nv;++j) {
        double h=0.;
        for (int l=0;l<=i;++l) for (int k=0;k<=j;++k)
            h+=height[l][k]*choose(i,l)*choose(j,k)/(choose(nu,l)*choose(nv,k));
        poles.push_back(p+(double(i)/nu)*x+(double(j)/nv)*y+h*z);
    }
    return BSplineSurface(nu,nv,knots(nu,u),knots(nv,v),nu+1,nv+1,poles);
}

// I pesi geometrici di una Bézier razionale cambiano il parametro
// con una trasformazione di Möbius, senza cambiare l'immagine.
std::optional<BSplineSurface> polynomialChart(const BSplineSurface &s,Interval u,Interval v,Vec3 z) {
    if (s.uPoleCount()!=s.uDegree()+1 || s.vPoleCount()!=s.vDegree()+1 ||
        u.lo!=s.uDomain().lo || u.hi!=s.uDomain().hi || v.lo!=s.vDomain().lo || v.hi!=s.vDomain().hi) return {};
    if (!s.isRational()) {
        if (auto chart=coupledChart(s,z)) return chart;
        auto first=unwrapChart(s,z,true);
        if (auto second=unwrapChart(first ? *first : s,z,false)) return second;
        return first;
    }
    const double w=s.weight(0,0),a=s.weight(1,0)/w,b=s.weight(0,1)/w;
    std::vector<Vec3> poles;
    for (int i=0;i<s.uPoleCount();++i) for (int j=0;j<s.vPoleCount();++j) {
        const double expected=w*std::pow(a,i)*std::pow(b,j);
        if (!std::isfinite(expected) || std::abs(expected-s.weight(i,j))>128*kMachineEpsilon*expected) return {};
        poles.push_back(s.pole(i,j));
    }
    BSplineSurface plain(s.uDegree(),s.vDegree(),s.uKnots(),s.vKnots(),s.uPoleCount(),s.vPoleCount(),poles);
    if (auto chart=polynomialChart(plain,u,v,z)) return chart;
    return plain;
}

// Ovale Y²=F(X). Se -2<F''<0 la proiezione X+F'/2 delle normali
// sull'asse è monotona e le due metà hanno la stessa cresta.
struct PolynomialOval {
    Vec3 center,x,y;
    double a,b,sign;
    BernsteinPolynomial shape,halfSlope,denominator;
};
std::optional<PolynomialOval> polynomialOval(const BSplineSurface &s,Interval u,Interval v,Vec3 origin,Vec3 z,bool swap) {
    if (s.isRational() || s.uPoleCount()!=s.uDegree()+1 || s.vPoleCount()!=s.vDegree()+1 ||
        u.lo!=s.uDomain().lo || u.hi!=s.uDomain().hi || v.lo!=s.vDomain().lo || v.hi!=s.vDomain().hi) return {};
    const int n=swap ? s.vDegree() : s.uDegree();
    const int m=swap ? s.uDegree() : s.vDegree();
    if (n<2 || m<2) return {};
    const auto pole=[&](int i,int j){return swap ? s.pole(j,i) : s.pole(i,j);};
    const auto flat=[&](Vec3 p){return p-dot(p,z)*z;};
    const auto p0=pole(0,0),X=flat(pole(n,0)-p0),Y=flat(pole(0,m)-p0);
    const double tol=linearResolution(),width=norm(X),height=norm(Y);
    if (width<=tol || height<=tol || std::abs(dot(X,Y))>angularResolution()*width*height) return {};
    const auto h=[&](int i,int j){return dot(pole(i,j)-origin,z);};
    // Recupera la quadratica trasversale anche dopo elevazione
    // del grado. Il controllo sui poli distingue i termini superiori.
    const auto linear=[&](int i){return m*(h(i,1)-h(i,0));};
    const auto quadratic=[&](int i){return h(i,m)-h(i,0)-linear(i);};
    const double A=quadratic(0);
    if (std::abs(A)<=tol) return {};
    const double cy=-.5*linear(0)/A;
    if (!(cy>0. && cy<1.)) return {};
    std::vector<double> ordinates,weights;
    bool variable=false;
    for (int i=0;i<=n;++i) {
        const double w=quadratic(i)/A;
        if (!(w>0.)) return {};
        variable|=std::abs(quadratic(i)-A)>tol*.01;
        for (int j=0;j<=m;++j) {
            const double t=double(j)/m;
            const double dy=quadratic(i)*t*((j-1.)/(m-1.)-2*cy);
            if (norm(flat(pole(i,j)-p0)-(double(i)/n)*X-t*Y)>tol*.01 ||
                std::abs(h(i,j)-h(i,0)-dy)>tol*.01) return {};
        }
        weights.push_back(w);
        ordinates.push_back(height*height*(w*cy*cy-h(i,0)/A));
    }
    if (n==2 && !variable) return {}; // Lascia le coniche al percorso analitico.
    const BernsteinPolynomial F(ordinates);
    const auto roots=F.roots();
    if (roots.size()!=2 || roots.front()<=0. || roots.back()>=1.) return {};
    const double lo=roots[0],hi=roots[1],diameter=(hi-lo)*width;
    if (diameter<=tol) return {};
    BernsteinPolynomial before,inside,after,left;
    F.split(hi,before,after);
    before.split(lo/hi,left,inside);
    // Y²=F/W. W è positivo per costruzione. Controlla i due
    // limiti di curvatura sui numeratori con denominatore comune.
    BernsteinPolynomial W;
    BernsteinPolynomial(weights).split(hi,before,after);
    before.split(lo/hi,left,W);
    const auto slope=(inside.derivative()*W-inside*W.derivative())*(.5/diameter);
    const auto curvature=(slope.derivative()*W-slope*W.derivative()*2.)*(1./diameter);
    const auto lower=curvature+W*W*W;
    for (double c : curvature.coefficients()) if (!(c<0.)) return {};
    for (double c : lower.coefficients()) if (!(c>0.)) return {};
    const auto peaks=slope.roots();
    if (peaks.size()!=1) return {};
    const double b=std::sqrt(inside.evaluate(peaks.front())/W.evaluate(peaks.front()));
    if (!(b>tol && b+tol<height*std::min(cy,1.-cy))) return {};
    // F(s)=4s(1-s)G(s). Evita la radice mal condizionata ai poli.
    std::vector<double> g;
    for (int i=1;i<n;++i)
        g.push_back(inside.coefficients()[i]*n*(n-1)/(4.*i*(n-i)));
    const auto x=X/width;
    return PolynomialOval{origin+flat(p0-origin)+.5*(lo+hi)*X+cy*Y,x,cross(z,x),
                          .5*diameter,b,std::copysign(1.,A),BernsteinPolynomial(g),slope,W};
}

std::optional<Body> ringNetwork(const Body &body,const BSplineSurface &s,Vec3 origin,
                                Vec3 pull,double angle,BodyHistory &history) {
    const auto id=body.faces().front();
    const auto &face=body.face(id);
    if (s.uDegree()<4 || s.vDegree()<4 || face.loops.size()!=1) return {};
    auto band=sectionBand(body,id,0);
    if (!band || !sectionBand(body,id,1)) return {};
    const auto u=band->across,v=band->span;
    const auto polynomial=polynomialChart(s,u,v,pull);
    auto rings=findRings(polynomial ? *polynomial : s,u,v,origin,pull);
    if (rings.empty()) return {};
    const double tol=linearResolution();
    const auto flat=[&](Vec3 p){return p-dot(p,pull)*pull;};
    const auto a=s.point(u.lo,v.lo);
    const auto x=normalized(flat(s.point(u.hi,v.lo)-a)),y=cross(pull,x);
    require(dot(y,s.point(u.lo,v.hi)-a)*(face.sense ? angle : -angle)>0.,
            "sformo: invertire il segno per la rete di cerchi");
    // La costruzione per inclusione resta più semplice quando
    // ogni traccia ha un solo padre e i fratelli non si attraversano.
    const int root=int(rings.size())-1;
    bool tree=true;
    for (int i=0;i<root && tree;++i) {
        auto &p=rings[i];
        for (int j=i+1;j<=root;++j) {
            const auto &q=rings[j];
            const double d=distance(p.c,q.c);
            if (q.r-p.r>tol && d+p.r<=q.r+tol) {
                if (p.parent<0) p.parent=j;
            } else if (d<p.r+q.r-tol) {tree=false;break;}
        }
        if (p.parent<0) tree=false;
    }
    if (!tree) {
        if (root==1) return pairSections(body,rings,pull,angle,dot(a-origin,pull),history);
        return intersectingRings(body,rings,pull,x,angle,dot(a-origin,pull),history);
    }
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::vector<std::vector<Body::BuildFin>> paths(rings.size());
    std::vector<HistoryLink> vLinks,eLinks;
    const HistoryLink generated{0,EntityKind::Face,id.index,HistoryRelation::Generated};
    const auto vertex=[&](Vec3 p){
        for (int i=0;i<int(points.size());++i) if (distance(points[i],p)<tol) return i;
        vLinks.push_back(generated);
        points.push_back(p);
        return int(points.size())-1;
    };
    for (int i=0;i<=root;++i) {
        const auto &p=rings[i];
        double semi=std::copysign(std::abs(angle),dot(a-origin,pull));
        for (int k=i;k!=root;k=rings[k].parent) semi=-semi;
        faces.push_back({std::make_shared<ConicalSurface>(Frame3(p.c,pull,x),semi,p.r),semi*angle<0.,{}});
        if (i==root) {
            const auto map=[&](Vec3 point) {
                const auto d=flat(point-p.c);
                return p.c+d+((norm(d)-p.r)/std::tan(semi))*pull;
            };
            std::map<int,int> vertices;
            for (auto vtx : body.vertices()) {
                vertices.emplace(vtx.index,int(points.size()));
                points.push_back(map(body.vertex(vtx).point));
                vLinks.push_back({0,EntityKind::Vertex,vtx.index,HistoryRelation::Modified});
            }
            auto &loop=faces.back().loops.emplace_back();
            for (auto fin : body.loopFins(face.loops.front())) {
                const auto key=body.fin(fin).edge;
                const auto &e=body.edge(key);
                auto curve=fitCurve([&](double t){return map(e.curve->point(t));},e.range,e.curve->breakpoints(e.range),tol*.1);
                loop.push_back({int(edges.size()),body.fin(fin).sense,{}});
                edges.push_back({vertices.at(body.edgeStart(key).index),vertices.at(body.edgeEnd(key).index),curve,e.range});
                eLinks.push_back({0,EntityKind::Edge,key.index,HistoryRelation::Modified});
            }
            continue;
        }
        std::vector<Limit> limits;
        for (int j=0;j<=root;++j) if (j==p.parent || (i!=j && rings[j].parent==p.parent)) {
            const auto d=rings[j].c-p.c;
            const double sum=p.r+(j==p.parent ? rings[j].r : -rings[j].r);
            const double k=2./(sum*sum-squaredNorm(d));
            limits.push_back({j,k*sum,-k*dot(d,x),-k*dot(d,y)});
        }
        std::vector<double> cuts{0.,kTwoPi};
        for (auto l : limits) for (auto m : limits) if (l.other<m.other) {
            const double b=l.b-m.b,c=l.c-m.c,r=std::hypot(b,c);
            if (r<=std::abs(l.a-m.a)) continue;
            const double t=std::acos((m.a-l.a)/r);
            for (double q : {t,-t}) cuts.push_back(std::fmod(std::atan2(c,b)+q+kTwoPi,kTwoPi));
        }
        std::sort(cuts.begin(),cuts.end());
        // Un incrocio fra due limiti inattivi non spezza la cresta.
        // In un nodo multiplo più eventi possono cadere sullo stesso
        // vertice entro la risoluzione del modello.
        std::vector<std::pair<Interval,Limit>> active;
        for (std::size_t k=1;k<cuts.size();++k) {
            const double lo=cuts[k-1],hi=cuts[k],mid=.5*(lo+hi);
            if (hi-lo<=angularResolution()) continue;
            const auto l=*std::max_element(limits.begin(),limits.end(),[&](auto lhs,auto rhs){
                return lhs.value(mid)<rhs.value(mid);
            });
            if (!active.empty() && active.back().second.other==l.other)
                active.back().first.hi=hi;
            else active.push_back({{lo,hi},l});
        }
        for (const auto &[arc,l] : active) {
            if (l.other<i) continue;
            const double lo=arc.lo,hi=arc.hi;
            // Archi conici razionali con peso centrale positivo.
            const int count=1+int((hi-lo)/(kTwoPi/8));
            for (int part=0;part<count;++part) {
                const double t=lo+(hi-lo)*part/count,h=.5*(hi-lo)/count;
                std::vector<Vec3> poles;
                std::vector<double> weights;
                for (int j=0;j<3;++j) {
                    const double b=std::cos(t+j*h),c=std::sin(t+j*h),w=j==1 ? std::cos(h) : 1.;
                    const double den=l.a*w+l.b*b+l.c*c;
                    if (!(den>0.)) return {};
                    weights.push_back(den);
                    poles.push_back(p.c+(b*x+c*y)/den+((w/den-p.r)/std::tan(semi))*pull);
                }
                if (distance(poles.front(),poles.back())<=tol && distance(poles.front(),poles[1])<=tol)
                    continue;
                const int start=vertex(poles.front()),end=vertex(poles.back());
                if (start==end) return {};
                const int key=int(edges.size());
                edges.push_back({start,end,std::make_shared<BSplineCurve<3>>(2,std::vector<double>{0,0,0,1,1,1},poles,weights),{0.,1.}});
                eLinks.push_back(generated);
                paths[i].push_back({key,angle>0.,{}});
                paths[l.other].push_back({key,angle<0.,{}});
            }
        }
    }
    for (int i=0;i<=root;++i) {
        auto &path=paths[i];
        const auto from=[&](Body::BuildFin f){return f.sense ? edges[f.edge].start : edges[f.edge].end;};
        const auto to=[&](Body::BuildFin f){return f.sense ? edges[f.edge].end : edges[f.edge].start;};
        while (!path.empty()) {
            auto &loop=faces[i].loops.emplace_back();
            loop.push_back(path.back());
            path.pop_back();
            while (to(loop.back())!=from(loop.front())) {
                auto it=std::find_if(path.begin(),path.end(),[&](auto f){return from(f)==to(loop.back());});
                if (it==path.end()) return {};
                loop.push_back(*it);
                path.erase(it);
            }
        }
    }
    return finishRings(body,points,edges,faces,vLinks,eLinks,history);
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

// Su una pezza con proiezione affine una corda UV è una retta
// proiettata. Ai contatti doppi la normale non identifica la direzione:
// si isolano anche gli estremi della quota sui quattro lati.
std::optional<Crossing> chordNetwork(const BSplineSurface &s,Interval u,Interval v,Vec3 origin,Vec3 z) {
    const auto tol=linearResolution();
    const auto flat=[&](Vec3 p){return p-dot(p-origin,z)*z;};
    const auto a=flat(s.point(u.lo,v.lo)),x=flat(s.point(u.hi,v.lo))-a,y=flat(s.point(u.lo,v.hi))-a;
    const auto det=dot(z,cross(x,y));
    if (std::abs(det)<=angularResolution()*norm(x)*norm(y)) return {};
    std::vector<Vec2> ends;
    for (bool fixedU : {false,true}) for (bool upper : {false,true}) {
        const auto side=fixedU ? u : v;
        const double t=upper ? side.hi : side.lo;
        const auto curve=fixedU ? s.uIso(t) : s.vIso(t);
        const auto span=fixedU ? v : u;
        for (const auto &piece : rationalBezierPieces(*curve,span)) {
            std::vector<double> h;
            double peak=0.;
            for (int i=0;i<piece.poleCount();++i) {
                h.push_back(piece.weight(i)*dot(piece.poles()[i]-origin,z));
                peak=std::max(peak,std::abs(h.back()));
            }
            if (peak==0.) return {};
            for (double &p : h) p/=peak;
            const BernsteinPolynomial f(h);
            auto roots=f.roots();
            const auto critical=f.derivative().roots();
            for (double r : critical) if (std::abs(f.evaluate(r))<=512*kMachineEpsilon) {
                roots.erase(std::remove_if(roots.begin(),roots.end(),[&](double p){
                    return std::none_of(critical.begin(),critical.end(),[&](double q){
                        return q>std::min(p,r) && q<std::max(p,r) && std::abs(f.evaluate(q))>512*kMachineEpsilon;
                    });
                }),roots.end());
                roots.push_back(r);
            }
            for (double r : roots) {
                const double b=piece.domain().lo+r*piece.domain().length();
                const Vec2 uv=fixedU ? Vec2{t,b} : Vec2{b,t};
                if (std::none_of(ends.begin(),ends.end(),[&](Vec2 p){
                    return distance(s.point(p.x(),p.y()),curve->point(b))<=tol;
                })) ends.push_back(uv);
            }
        }
    }
    if (ends.size()<2) return {};
    Crossing result{};
    for (auto p : ends) for (auto q : ends) {
        const auto d=q-p;
        if (d.x()<0. || (d.x()==0. && d.y()<=0.)) continue;
        const auto dir=(d.x()/u.length())*x+(d.y()/v.length())*y;
        if (norm(dir)<=tol) continue;
        const auto n=normalized(cross(z,dir));
        const double du=u.length()*dot(z,cross(n,y))/det,dv=v.length()*dot(z,cross(x,n))/det;
        bool neutral=true,touch=true;
        for (double t : verificationNodes({0.,1.},s.uDegree()+s.vDegree())) {
            const auto uv=p+t*d;
            Vec3 jet[4];
            s.evaluate(uv.x(),uv.y(),1,jet);
            if (std::abs(dot(jet[0]-origin,z))>tol*.01) {neutral=false;break;}
            if (std::abs(dot(du*jet[2]+dv*jet[1],z))*norm(dir)>tol*.01) touch=false;
        }
        if (neutral) result.lines.push_back({flat(s.point(p.x(),p.y())),n,touch});
    }
    if (result.lines.empty()) return {};
    int count=0;
    for (const auto &line : result.lines) count+=line.touch ? 2 : 1;
    const auto product=[&](Vec3 p){
        double value=1.;
        for (const auto &line : result.lines) {
            const double b=line.distanceTo(p);
            value*=line.touch ? b*b : b;
        }
        return value;
    };
    result.scale=verifiedFactor(s,u,v,origin,z,tol,count,product);
    if (!result.scale) return {};
    return result;
}

// La quota può avere un fattore variabile di segno costante, ad esempio
// u²v(1+uv/2). Verifica il segno del numeratore omogeneo sulle singole
// celle in base Bernstein, dopo il taglio lungo le tracce candidate.
bool signedCell(const BSplineSurface &s,Interval u,Interval v,Vec3 origin,Vec3 pull,double sign) {
    std::vector<std::vector<Vec3>> rows;
    for (int j=0;j<s.vPoleCount();++j) {
        std::vector<Vec3> column;
        for (int i=0;i<s.uPoleCount();++i) {
            const double w=s.weight(i,j);
            column.push_back({double(i),w,w*dot(s.pole(i,j)-origin,pull)});
        }
        const BSplineCurve<3> curve(s.uDegree(),s.uKnots(),column);
        std::size_t k=0;
        for (const auto &piece : rationalBezierPieces(curve,u)) for (auto p : piece.poles()) {
            if (k==rows.size()) rows.emplace_back();
            rows[k++].push_back({double(j),p.y(),p.z()});
        }
    }
    for (const auto &row : rows) {
        const BSplineCurve<3> curve(s.vDegree(),s.vKnots(),row);
        for (const auto &piece : rationalBezierPieces(curve,v)) for (auto p : piece.poles())
            if ((sign>0. ? p.z() : -p.z())< -linearResolution()*.01*p.y()) return false;
    }
    return true;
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
    if (!separable) crossing=oblique(s,u,v,origin,pull);
    if (!separable && !crossing) crossing=chordNetwork(s,u,v,origin,pull);
    const auto factor=[&](bool alongU) {
        // Una coordinata monotona distingue radici alla stessa quota.
        std::vector<Vec3> poles;
        for (int i=0;i<(alongU ? s.uPoleCount() : s.vPoleCount());++i)
            poles.push_back({double(i),0.,(alongU ? H(i,b) : H(a,i))/pivot});
        BSplineCurve<3> c(alongU ? s.uDegree() : s.vDegree(),alongU ? s.uKnots() : s.vKnots(),poles);
        const auto range=alongU ? u : v;
        auto roots=planeRoots(c,range,Vec3{0,0,1},0.,128*kMachineEpsilon);
        // Una traslazione può spezzare una radice doppia in due zeri
        // numerici. Mantieni l'estremo se l'intero intervallo fra gli
        // zeri è indistinguibile da zero nelle coordinate omogenee.
        const double eps=512*kMachineEpsilon;
        for (const auto &piece : rationalBezierPieces(c,range)) {
            const auto span=piece.domain();
            std::vector<double> h;
            for (auto p : piece.poles()) h.push_back(p.z());
            const BernsteinPolynomial polynomial(h);
            const auto critical=polynomial.derivative().roots();
            for (double t : critical) {
                const double level=span.lo+t*span.length();
                if (std::abs(polynomial.evaluate(t))>eps) continue;
                auto &params=roots.parameters;
                params.erase(std::remove_if(params.begin(),params.end(),[&](double value) {
                    if (value==level) return true;
                    if (!span.contains(value)) return false;
                    const double q=(value-span.lo)/span.length();
                    if (std::abs(polynomial.evaluate(q))>eps) return false;
                    return std::none_of(critical.begin(),critical.end(),[&](double z) {
                        return z>std::min(q,t) && z<std::max(q,t) && std::abs(polynomial.evaluate(z))>eps;
                    });
                }),params.end());
                params.insert(std::lower_bound(params.begin(),params.end(),level),level);
            }
        }
        return roots;
    };
    auto x=!crossing ? factor(true) : PlaneRoots<3>{},y=!crossing ? factor(false) : PlaneRoots<3>{};
    if (!x.coincident.empty() || !y.coincident.empty()) return {};
    if (!crossing && x.parameters.empty() && y.parameters.empty()) return {};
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
                next.push_back({std::move(part),item.lines,line.touch ? item.h : item.h*side});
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
        if (!separable && !signedCell(s,{l,r},{bottom,top},origin,pull,h)) return {};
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

// Ellissi congruenti secanti con centro comune. Le bisettrici
// degli assi separano i quattro settori del diagramma di distanza.
std::optional<Body> crossingOvals(const Body &body,const BSplineSurface &s,Interval u,Interval v,
                                  Vec3 origin,Vec3 z,double angle,BodyHistory &history) {
    if (s.uDegree()<4 || s.vDegree()<4) return {};
    const auto id=body.faces().front();
    const auto &face=body.face(id);
    const double tol=linearResolution();
    const auto flat=[&](Vec3 p){return p-dot(p,z)*z;};
    const auto p0=s.point(u.lo,v.lo);
    const auto U=flat(s.point(u.hi,v.lo)-p0),V=flat(s.point(u.lo,v.hi)-p0);
    if (norm(U)<=tol || norm(V)<=tol || std::abs(dot(U,V))>angularResolution()*norm(U)*norm(V)) return {};
    const auto ex=normalized(U),ey=normalized(V);
    const auto level=[&](double i,double j){
        return dot(s.point(u.lo+i*u.length(),v.lo+j*v.length())-origin,z);
    };
    // In generale il termine X³Y accoppia le due traslazioni.
    // Ricava la matrice della parte omogenea prima di invertire.
    const auto coeff=[](const auto &f){
        const double a=f(1.),b=f(.75),c=f(.5),d=f(.25),e=f(0.);
        return Vec2{(2./3)*(a+e-4*(b+d)+6*c),(2./3)*(a-e-2*(b-d))};
    };
    const double L=.5*norm(U),H=.5*norm(V);
    const auto rowCoeff=[&](double j){return coeff([&](double i){return level(i,j);});};
    const auto cu=rowCoeff(.5),cv=coeff([&](double j){return level(.5,j);});
    const double P=cu.x()/std::pow(L,4),D=(rowCoeff(1.).y()-rowCoeff(0.).y())/(2*H*L*L*L);
    // I termini cubici di una quartica a simmetria centrale danno
    // il centro anche quando le due direzioni principali sono oblique.
    const auto column=[&](double i){return coeff([&](double j){return level(i,j);});};
    const double Q=cv.x()/std::pow(H,4),E=(column(1.).y()-column(0.).y())/(2*L*H*H*H);
    const double den=16*P*Q-D*E;
    if (den==0.) return {};
    const double q=-cu.y()/std::pow(L,3),r=-cv.y()/std::pow(H,3);
    const double dx=(4*Q*q-D*r)/den,dy=(4*P*r-E*q)/den;
    if (!(std::abs(dx)<L && std::abs(dy)<H)) return {};
    const auto center=origin+flat(p0-origin)+(dx+L)*ex+(dy+H)*ey;
    const auto eval=[&](double a,double b){return level(.5+.5*(dx+a)/L,.5+.5*(dy+b)/H);};
    const double scale=eval(0.,0.);
    if (std::abs(scale)<tol) return {};
    const double R=.8*std::min(L-std::abs(dx),H-std::abs(dy));
    // Nel riferimento delle bisettrici il prodotto ha forma
    // (A X² + B Y² - 1)² - (2 C X Y)².
    const auto quadratic=[&](double t){
        const double a=R*std::cos(t),b=R*std::sin(t);
        return (15*scale-16*eval(a*.5,b*.5)+eval(a,b))/(6*scale*R*R);
    };
    const double h=quadratic(0.),k=quadratic(.5*kPi),m=quadratic(.25*kPi)-.5*(h+k);
    if (!(h+k>0.)) return {};
    const double theta=std::hypot(h-k,2*m)>angularResolution()*(h+k) ?
        .5*std::atan2(-2*m,k-h) :
        .25*std::atan2(-D/(4*scale),(eval(R/std::sqrt(2.),R/std::sqrt(2.))-eval(R,0.))/(2*scale*std::pow(R,4)))+.25*kPi;
    const auto x=std::cos(theta)*ex+std::sin(theta)*ey,y=std::cos(theta)*ey-std::sin(theta)*ex;
    const double A=quadratic(theta),B=quadratic(theta+.5*kPi);
    const double w=theta+.25*kPi;
    const double square=std::pow(.5*(A+B)*R*R-1.,2)-eval(R*std::cos(w),R*std::sin(w))/scale;
    if (!(square>0.)) return {};
    const double C=std::sqrt(square)/(R*R),delta=std::hypot(A-B,2*C);
    if (!(A+B>delta && C>angularResolution()*(A+B))) return {};
    const double a=std::sqrt(2./(A+B-delta)),b=std::sqrt(2./(A+B+delta));
    if (!(a>b+tol && b>tol && a<2*b-tol)) return {};
    const double size=norm(U)+norm(V);
    const double sign=verifiedFactor(s,u,v,origin,z,tol,4,[&](Vec3 p){
        const double i=dot(p-center,x),j=dot(p-center,y);
        return std::pow(A*i*i+B*j*j-1.,2)-std::pow(2*C*i*j,2);
    });
    if (!sign) return {};
    require(dot(z,cross(x,y))*(face.sense ? angle : -angle)>0.,"sformo: invertire il segno delle ellissi secanti");
    const double rise=std::copysign(1./std::abs(std::tan(angle)),sign);
    const double end=.5*kPi;
    struct Section {Vec2 p,n;double gap;};
    const auto spoke=[&](double t,double c){
        const double u=std::cos(t),v=std::sin(t);
        const auto p=Vec2{u,v}/std::sqrt(A*u*u+B*v*v+2*c*u*v);
        return Section{p,normalized(Vec2{A*u+c*v,B*v+c*u}),0.};
    };
    std::map<double,std::array<Section,2>> rows;
    const auto row=[&](double t,int lens)->const Section& {
        auto [it,inserted]=rows.try_emplace(t);
        auto &pair=it->second;
        if (inserted) {
            auto &outer=pair[0],&inner=pair[1];
            outer=spoke(t,-C);
            double l=0.,r=end;
            for (int k=0;k<55;++k) {
                const double m=.5*(l+r);
                inner=spoke(m,C);
                const auto n=outer.n+inner.n,d=outer.p-inner.p;
                if (n.x()*d.y()>n.y()*d.x()) l=m;
                else r=m;
            }
            const auto sum=outer.n+inner.n;
            const double gap=dot(outer.p-inner.p,sum)/squaredNorm(sum);
            require(norm(outer.p-inner.p-gap*sum)<=tol*.01,"sformo: bisettrice delle ellissi ambigua");
            outer.gap=-gap;
            inner.gap=gap;
        }
        return pair[lens];
    };
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::vector<HistoryLink> vLinks,eLinks;
    const HistoryLink generated{0,EntityKind::Face,id.index,HistoryRelation::Generated};
    std::map<std::pair<int,int>,int> indices;
    // Tutti i quadranti condividono la stessa suddivisione. Anche
    // il taglio di un solo angolo deve spezzare la cresta opposta.
    struct Side {Vec3 p,n;int id;};
    std::vector<Side> sides;
    std::vector<double> events{0.,end};
    const auto isolate=[&](const auto &f){
        double lo=0.,hi=end;
        if (f(lo)<=tol || f(hi)>=-tol) return;
        for (int k=0;k<55;++k) {
            const double t=.5*(lo+hi);
            if (f(t)>0.) lo=t;
            else hi=t;
        }
        events.push_back(.5*(lo+hi));
    };
    isolate([&](double t){
        const auto &q=row(t,1);
        return q.p.x()*q.n.y()-q.p.y()*q.n.x();
    });
    for (auto fin : body.loopFins(face.loops.front())) {
        const auto p=flat(body.vertex(body.finStart(fin)).point-center);
        const auto q=flat(body.vertex(body.finEnd(fin)).point-center);
        auto n=normalized(cross(z,q-p));
        if (dot(n,p)<0.) n=-n;
        const double h=dot(n,p),u=dot(n,x),v=dot(n,y);
        if (h<=std::sqrt((B*u*u+A*v*v+2*C*std::abs(u*v))/(A*B-C*C))+tol) return {};
        sides.push_back({p,n,body.fin(fin).edge.index});
    }
    const auto corner=[&](double u,double v){
        isolate([&](double t){
            const auto q=spoke(t,-C);
            return q.n.x()*(v-q.p.y())-q.n.y()*(u-q.p.x());
        });
    };
    for (const auto &s : sides) corner(std::abs(dot(s.p,x)),std::abs(dot(s.p,y)));
    for (auto axis : {x,-x,y,-y}) {
        double reach=size;
        for (const auto &s : sides) if (dot(s.n,axis)>0.)
            reach=std::min(reach,dot(s.n,s.p)/dot(s.n,axis));
        corner(reach*std::abs(dot(axis,x)),reach*std::abs(dot(axis,y)));
    }
    std::sort(events.begin(),events.end());
    events.erase(std::unique(events.begin(),events.end(),[](double l,double r){return r-l<=angularResolution();}),events.end());
    for (int i : {-1,1}) for (int j : {-1,1}) {
        const auto X=i*x,Y=j*y;
        const bool sense=dot(z,cross(X,Y))*angle<0.;
        for (int lens : {0,1}) for (std::size_t part=1;part<events.size();++part) {
            const Interval range{events[part-1],events[part]};
            const double mid=.5*(range.lo+range.hi);
            const auto wall=[&](const Section &q,const Side &s){
                return dot(s.n,s.p-q.p.x()*X-q.p.y()*Y)/dot(s.n,q.n.x()*X+q.n.y()*Y);
            };
            const auto &sample=row(mid,lens);
            const bool cutX=lens ? sample.p.x()*sample.n.y()<sample.p.y()*sample.n.x() : sample.n.x()<0.;
            const auto limit=[&](const Section &q){
                return cutX ? -q.p.x()/q.n.x() : -q.p.y()/q.n.y();
            };
            const Side *hit=nullptr;
            if (!lens) {
                double best=sample.n.x()<0. || sample.n.y()<0. ? limit(sample) : size;
                for (const auto &s : sides) if (dot(s.n,sample.n.x()*X+sample.n.y()*Y)>0. && wall(sample,s)<best) {
                    hit=&s;
                    best=wall(sample,s);
                }
            }
            const int owner=hit ? hit->id : -1;
            const auto bounds=[&](double t,bool upper){
                const auto &q=row(t,lens);
                return lens ? (upper ? q.gap : limit(q)) : (upper ? (hit ? wall(q,*hit) : limit(q)) : q.gap);
            };
            const auto map=[&](double t,double w){
                const auto &q=row(t,lens);
                const auto p=q.p+w*q.n;
                return center+p.x()*X+p.y()*Y+(lens ? -rise : rise)*w*z;
            };
            double error=0.;
            const auto surface=fitMappingSurface({range.lo,range.hi},{-b,2*size},map,{},tol*.1,error,.005,5);
            faces.push_back({surface,sense,{{}}});
            auto &loop=faces.back().loops.front();
            const auto vertex=[&](double t,bool upper){
                const auto p=map(t,bounds(t,upper));
                for (int k=0;k<int(points.size());++k) if (distance(points[k],p)<=tol) return k;
                auto link=generated;
                if (hit && upper) {
                    link={0,EntityKind::Edge,owner,HistoryRelation::Generated};
                    for (auto v : body.vertices()) if (norm(flat(body.vertex(v).point-p))<=tol)
                        link={0,EntityKind::Vertex,v.index,HistoryRelation::Modified};
                }
                points.push_back(p);
                vLinks.push_back(link);
                return int(points.size())-1;
            };
            const auto use=[&](int from,int to,bool forward,bool vertical,bool upper){
                if (from==to) return;
                const double t=forward ? range.hi : range.lo;
                const auto span=vertical ? Interval{bounds(t,false),bounds(t,true)} : range;
                const auto uv=[&](double r){return vertical ? Vec2{t,r} : Vec2{r,bounds(r,upper)};};
                const auto space=[&](double r){const auto p=uv(r);return map(p.x(),p.y());};
                auto [it,fresh]=indices.emplace(std::make_pair(from,to),int(edges.size()));
                if (fresh) {
                    edges.push_back({from,to,fitCurve(space,span,{span.lo,span.hi},tol*.05),span});
                    eLinks.push_back(hit && !vertical && upper ?
                        HistoryLink{0,EntityKind::Edge,owner,HistoryRelation::Modified} : generated);
                }
                const auto chart=fitCurve([&](double r){
                    const auto p=uv(r);
                    return Vec3{p.x(),p.y(),0.};
                },span,{span.lo,span.hi},tol*.05/(1.+std::abs(rise)));
                std::vector<Vec2> poles;
                for (auto p : chart->poles()) poles.push_back({p.x(),p.y()});
                auto path=std::make_shared<BSplineCurve<2>>(chart->degree(),chart->knots(),poles,chart->weights());
                const int key=it->second;
                const double dev=pcurveDeviation(*surface,*edges[key].curve,*path,span);
                require(dev<=tol,"sformo: bordo delle ellissi fuori tolleranza");
                loop.push_back({key,forward==sense,path,dev});
            };
            const int l=vertex(range.lo,false),r=vertex(range.hi,false);
            const int p=vertex(range.lo,true),q=vertex(range.hi,true);
            use(l,r,true,false,false);
            use(r,q,true,true,false);
            use(p,q,false,false,true);
            use(l,p,false,true,false);
            if (!sense) std::reverse(loop.begin(),loop.end());
        }
    }
    return finishRings(body,points,edges,faces,vLinks,eLinks,history);
}

// Paraboloide a proiezione affine. Nel piano neutro le normali
// dell'ellisse si incontrano sull'asse maggiore. La prima confluenza
// di due normali simmetriche è a x=(a²-b²)cos(t)/a.
std::optional<Body> ellipseSections(const Body &body,const BSplineSurface &s,Vec3 origin,
                                    Vec3 z,double angle,BodyHistory &history,
                                    double floorZ=0.,std::vector<int> *floorRegions=nullptr) {
    const auto id=body.faces().front();
    const auto band=sectionBand(body,id,0);
    if (!band || !sectionBand(body,id,1)) return {};
    const auto u=band->across,v=band->span;
    if (auto chart=polynomialChart(s,u,v,z))
        return ellipseSections(body,*chart,origin,z,angle,history,floorZ,floorRegions);
    if (auto pair=crossingOvals(body,s,u,v,origin,z,angle,history)) return pair;
    auto freeOval=polynomialOval(s,u,v,origin,z,false);
    if (!freeOval) freeOval=polynomialOval(s,u,v,origin,z,true);
    const auto tol=linearResolution();
    const auto flat=[&](Vec3 d){return d-dot(d,z)*z;};
    Vec3 d[9];
    const double t0=.5*(u.lo+u.hi),r0=.5*(v.lo+v.hi);
    s.evaluate(t0,r0,2,d);
    const auto du=flat(d[3]),dv=flat(d[1]);
    const double det=dot(z,cross(du,dv));
    if (std::abs(det)<=angularResolution()*norm(du)*norm(dv)) return {};
    const auto U=cross(dv,z)/det,V=cross(z,du)/det;
    if (s.uDegree()<2 || s.vDegree()<2) return {};
    struct Chord { double v,sum,product; };
    std::vector<std::vector<Chord>> sections;
    if (!freeOval && (s.uDegree()>2 || s.vDegree()>2)) {
        for (int k=1;k<16;++k) {
            const double level=v.lo+v.length()*k/16.;
            const auto curve=s.vIso(level);
            if (!curve) return {};
            const auto hits=planeRoots(*curve,u,z,dot(origin,z),tol*.001);
            if (!hits.coincident.empty()) return {};
            const auto &roots=hits.parameters;
            if (roots.size()%2) continue;
            const auto count=roots.size()/2;
            if (count>sections.size()) sections.resize(count);
            // Ordinamento per inclusione. Ogni coppia di estremi
            // appartiene allo stesso ovale anche se cambia il numero
            // delle tracce attraversate dalla sezione esplorativa.
            for (std::size_t j=0;j<count;++j) {
                const double l=roots[j]-t0,r=roots[roots.size()-1-j]-t0;
                if (std::abs(r-l)*norm(du)<=std::sqrt(tol*norm(du)*u.length())) continue;
                sections[j].push_back({level-r0,l+r,l*r});
            }
        }
        while (!sections.empty() && sections.back().size()<3) sections.pop_back();
    }
    if (sections.empty()) sections.emplace_back();
    struct Oval {Vec3 center; double a,b; Vec3 x,y;};
    std::vector<Oval> ovals;
    Vec3 x,y;
    if (freeOval) {
        x=freeOval->x;
        y=freeOval->y;
        ovals.push_back({freeOval->center,freeOval->a,freeOval->b,x,y});
    } else for (const auto &chords : sections) {
        double h0=dot(z,d[0]-origin),hu=dot(z,d[3]),hv=dot(z,d[1]);
        double huu=dot(z,d[6]),hvv=dot(z,d[2]),huv=dot(z,d[4]);
        if (chords.size()>=3) {
            const auto l=chords.front(),m=chords[chords.size()/2],r=chords.back();
            const double first=(m.product-l.product)/(m.v-l.v);
            const double last=(r.product-m.product)/(r.v-m.v);
            huu=2.;
            huv=(l.sum-r.sum)/(r.v-l.v);
            hu=-l.sum-huv*l.v;
            hvv=2*(last-first)/(r.v-l.v);
            hv=first-.5*hvv*(l.v+m.v);
            h0=l.product-l.v*(hv+.5*hvv*l.v);
        }
        const auto grad=hu*U+hv*V;
        const auto Q=[&](Vec3 p,Vec3 q){
            return .5*(huu*dot(p,U)*dot(q,U)+hvv*dot(p,V)*dot(q,V)+
                       huv*(dot(p,U)*dot(q,V)+dot(p,V)*dot(q,U)));
        };
        const auto e=normalized(du),f=cross(z,e);
        const double t=.5*std::atan2(2*Q(e,f),Q(e,e)-Q(f,f));
        auto major=std::cos(t)*e+std::sin(t)*f;
        if (std::abs(Q(major,major))>std::abs(Q(cross(z,major),cross(z,major)))) major=cross(z,major);
        const auto minor=cross(z,major);
        const double A=Q(major,major),B=Q(minor,minor);
        if (!(A*B>0.)) return {};
        const auto delta=-.5*(dot(grad,major)/A*major+dot(grad,minor)/B*minor);
        const auto center=origin+flat(d[0]-origin)+delta;
        const double h=h0-Q(delta,delta);
        if (!(h*A<0.)) return {};
        const double a=std::sqrt(-h/A),b=std::sqrt(-h/B);
        if (!(a>=b && b>tol)) return {};
        if (ovals.empty()) {x=major;y=minor;}
        else {
            const auto &prev=ovals.back();
            // Limite superiore del raggio interno nel riferimento
            // normalizzato dell'ovale esterno, tramite valore singolare.
            const auto local=[](const Oval &o,Vec3 v){
                return Vec2{dot(v,o.x)/o.a,dot(v,o.y)/o.b};
            };
            const auto u=local(prev,a*major),v=local(prev,b*minor);
            const double lambda=.5*(squaredNorm(u)+squaredNorm(v)+
                std::hypot(squaredNorm(u)-squaredNorm(v),2*dot(u,v)));
            if (std::sqrt(lambda)+norm(local(prev,center-prev.center))>=1.-tol/prev.b) return {};
            // Le due falde devono incontrarsi prima che le normali
            // dell'ovale esterno raggiungano il suo asse mediale.
            const double length=prev.a-prev.b*prev.b/prev.a;
            for (double t : {-length,length})
                if (norm(local({center,a,b,major,minor},prev.center+t*prev.x-center))>=1.-tol/b) return {};
        }
        ovals.push_back({center,a,b,major,minor});
    }
    if (ovals.back().a-ovals.back().b<=tol) return {};
    const auto &outer=ovals.front();
    const auto center=outer.center;
    const double a=outer.a,b=outer.b;
    const int layers=int(ovals.size());
    const double sign=freeOval ? freeOval->sign : verifiedFactor(s,u,v,origin,z,tol,2*layers,[&](Vec3 p){
        double value=1.;
        for (const auto &o : ovals) {
            const double u=dot(p-o.center,o.x)/o.a,v=dot(p-o.center,o.y)/o.b;
            value*=u*u+v*v-1.;
        }
        return value;
    });
    if (!sign) return {};
    const double rise=std::copysign(1./std::abs(std::tan(angle)),sign);
    const double depth=-floorZ/rise;
    const bool cut=layers==1 && floorRegions && depth>0. && depth<b;
    std::vector<double> levels{0.,kPi};
    // Sul piano opposto la distanza normale dalla traccia è costante.
    // Isola i punti di transizione fra cresta e contorno del foro.
    struct Spoke {Vec3 p,n;double inner,outer;};
    const auto spoke=[&](const Oval &o,double t){
        const double c=std::cos(t),s=std::sin(t);
        if (freeOval) {
            const double r=.5*(1.+c),w=freeOval->denominator.evaluate(r);
            const double h=s*std::sqrt(freeOval->shape.evaluate(r)/w);
            const auto n=-freeOval->halfSlope.evaluate(r)/(w*w)*o.x+h*o.y;
            return Spoke{o.center+o.a*c*o.x+h*o.y,normalized(n),-norm(n),0.};
        }
        const auto n=o.b*c*o.x+o.a*s*o.y;
        return Spoke{o.center+o.a*c*o.x+o.b*s*o.y,normalized(n),-o.b/o.a*norm(n),0.};
    };
    if (cut) {
        // La distanza al quadrato F + (F′/2)² è monotona ai due
        // lati del massimo di F perché 1 + F″/2 è positivo.
        const double peak=freeOval ? std::acos(2.*freeOval->halfSlope.roots().front()-1.) : .5*kPi;
        for (double end : {0.,kPi}) {
            if (-spoke(outer,end).inner>=depth) continue;
            double lo=end,hi=peak;
            for (int k=0;k<55;++k) {
                const double t=.5*(lo+hi);
                if (-spoke(outer,t).inner<depth) lo=t;
                else hi=t;
            }
            levels.push_back(.5*(lo+hi));
            levels.push_back(peak); // Due archi distinti fra gli stessi estremi del foro.
        }
    }
    // Per le normali esterne N,M la cresta soddisfa P-Q=d(N+M).
    // Isola la normale corrispondente in un giro centrato su N.
    const auto match=[&](const Spoke &known,const Oval &o){
        double lo=-kPi,hi=kPi;
        const auto tangent=cross(z,known.n);
        double t=0.;
        for (int step=0;step<55;++step) {
            const double m=.5*(lo+hi);
            const auto n=std::cos(m)*known.n+std::sin(m)*tangent;
            t=std::atan2(o.b*dot(n,o.y),o.a*dot(n,o.x));
            const auto other=spoke(o,t);
            if (dot(z,cross(n+known.n,other.p-known.p))<0.) lo=m;
            else hi=m;
        }
        return t;
    };
    std::vector<TraceLine> sides;
    std::vector<int> owners;
    const auto &face=body.face(id);
    for (auto fin : body.loopFins(face.loops.front())) {
        const auto p=flat(body.vertex(body.finStart(fin)).point-center);
        const auto q=flat(body.vertex(body.finEnd(fin)).point-center);
        auto n=normalized(cross(z,q-p));
        if (angle<0.) n=-n;
        if (-dot(n,p)<=std::hypot(a*dot(n,x),b*dot(n,y))+tol) return {};
        sides.push_back({p,n});
        owners.push_back(body.fin(fin).edge.index);
        // Il cambio di lato del rifilo è un nodo del fit, su entrambe le falde.
        if (layers==1 && std::abs(dot(p,y))<=tol) continue;
        double l=0.,r=kPi;
        for (int step=0;step<60;++step) {
            const double m=.5*(l+r);
            const auto row=spoke(outer,m);
            const auto corner=center+dot(p,x)*x+std::abs(dot(p,y))*y;
            if (dot(z,cross(row.n,corner-row.p))>0.) l=m;
            else r=m;
        }
        double t=std::copysign(.5*(l+r),dot(p,y));
        for (int j=1;j<layers;++j) t=match(spoke(ovals[j-1],t),ovals[j]);
        levels.push_back(std::abs(t));
    }
    // Parti dalla cresta più interna: i suoi estremi separano
    // le due falde anche con assi ruotati e centri eccentrici.
    const auto normals=[&](double q,int side){
        std::vector<Spoke> rows(layers);
        rows.back()=spoke(ovals.back(),side*q);
        for (int j=layers-1;j>0;--j) {
            auto &inner=rows[j],&prev=rows[j-1];
            prev=spoke(ovals[j-1],match(inner,ovals[j-1]));
            const auto sum=prev.n+inner.n;
            inner.outer=dot(prev.p-inner.p,sum)/squaredNorm(sum);
            require(inner.outer>0. && inner.outer<-prev.inner &&
                    norm(prev.p-inner.p-inner.outer*sum)<tol*.1,"sformo: confluenza ellittica ambigua");
            prev.inner=-inner.outer;
        }
        return rows;
    };
    // Una gola completamente passante separa due regioni del fondo.
    // Verifica entrambe le semiellissi. Se una gola è passante solo
    // in parte il taglio generale resta responsabile di tutti i contorni.
    std::vector<bool> through(layers,false);
    if (layers>1 && floorRegions && depth>0. && depth<b) {
        bool partial=false;
        for (int j=0;j<layers;j+=2) {
            if (j+1==layers) {
                const auto &last=ovals.back();
                if (depth<last.b*last.b/last.a-tol) through[j]=true;
                else if (depth<=last.b+tol) partial=true;
                continue;
            }
            if (2*depth>ovals[j].a-ovals[j+1].b+distance(ovals[j].center,ovals[j+1].center)) continue;
            for (int side : {-1,1}) {
                const auto ridge=[&](double q) {
                    const auto row=normals(q,side)[j];
                    return row.p+row.inner*(row.n+rise*z);
                };
                const auto curve=fitCurve(ridge,{0.,kPi},{0.,.5*kPi,kPi},tol*.1);
                const auto hits=planeRoots(*curve,{0.,kPi},z,dot(origin,z)+floorZ,tol);
                const auto &h=hits.parameters;
                if (!h.empty() || !hits.coincident.empty()) partial=true;
                for (std::size_t k=1;k<h.size();++k) levels.push_back(.5*(h[k-1]+h[k]));
                const bool below=-normals(.5*kPi,side)[j].inner>depth;
                if (side>0 && through[j]!=below) partial=true;
                through[j]=below;
            }
        }
        if (partial) std::fill(through.begin(),through.end(),false);
    }
    const bool separated=std::find(through.begin(),through.end(),true)!=through.end();
    std::vector<int> regions;
    std::sort(levels.begin(),levels.end());
    levels.erase(std::unique(levels.begin(),levels.end(),[](double l,double r){
        return r-l<=angularResolution();
    }),levels.end());
    require(det*(face.sense ? angle : -angle)>0.,"sformo: invertire il segno per la traccia ellittica");
    require(layers>1 || !floorRegions || std::abs((depth-b)*rise)>tol,
            "sformo: spessore nullo fra cresta ellittica e base, modificare l'angolo");
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::vector<HistoryLink> vLinks,eLinks;
    const HistoryLink generated{0,EntityKind::Face,id.index,HistoryRelation::Generated};
    std::map<std::pair<int,int>,int> indices,vertices;
    for (int side : {1,-1}) for (int i=1;i<int(levels.size());++i) {
        const double lo=levels[i-1],hi=levels[i],mid=.5*(lo+hi);
        const auto distanceToSide=[&](const Spoke &s,const TraceLine &line){
            return line.distanceTo(s.p-center)/-dot(line.inward,s.n);
        };
        const auto middle=normals(mid,side).front();
        int border=-1;
        double best=0.;
        for (int j=0;j<int(sides.size());++j) if (dot(sides[j].inward,middle.n)<0.) {
            const double k=distanceToSide(middle,sides[j]);
            if (border<0 || k<best) {border=j;best=k;}
        }
        if (border<0) return {};
        const bool onFloor=cut && -middle.inner>depth;
        std::map<double,std::vector<Spoke>> cache;
        const auto spokes=[&](double q)->const std::vector<Spoke>& {
            auto &rows=cache[q];
            if (rows.empty()) {
                rows=normals(q,side);
                rows.front().outer=distanceToSide(rows.front(),sides[border]);
            }
            return rows;
        };
        int region=0;
        for (int layer=0;layer<layers;++layer) {
            const bool island=layer>0 && through[layer-1];
            if (island) ++region;
            if (cut || separated) regions.push_back(region);
            const auto map=[&](double q,double w) {
                const auto &row=spokes(q)[layer];
                const double h=(1-w)*(onFloor || through[layer] ? -depth : row.inner)+
                               w*(island ? depth : row.outer);
                return row.p+h*row.n+(layer%2 ? -rise : rise)*h*z;
            };
            double error=0.;
            auto surface=fitMappingSurface({lo,hi},{0.,1.},map,{},tol*.1,error,.005,5);
            const bool sense=side*angle<0.;
            auto &patch=faces.emplace_back(Body::BuildFace{surface,sense,{{}}});
            const auto vertex=[&](int level,int w){
                const bool end=level==0 || level+1==int(levels.size());
                const bool split=cut && -spoke(outer,levels[level]).inner>depth+tol;
                const int boundary=layer+1-w;
                const bool separate=boundary>0 && through[boundary-1];
                // Riserva un indice distinto ai due bordi di ogni
                // gola aperta. Sull’asse mediale le falde si riuniscono.
                const int track=boundary==layers && !separate ? (split && !end ? side-2 : 0)
                    : 5*boundary+(separate && w ? 2 : 0)+(end || side>0 ? 1 : 2);
                const auto key=std::make_pair(level,track);
                auto it=vertices.emplace(key,int(points.size()));
                if (it.second) {
                    const auto p=map(levels[level],w);
                    points.push_back(p);
                    auto link=generated;
                    if (w && !layer) {
                        link={0,EntityKind::Edge,owners[border],HistoryRelation::Generated};
                        const auto edge=EdgeId(owners[border]);
                        for (auto vtx : {body.edgeStart(edge),body.edgeEnd(edge)})
                            if (norm(flat(body.vertex(vtx).point-p))<=tol)
                                link={0,EntityKind::Vertex,vtx.index,HistoryRelation::Modified};
                    }
                    vLinks.push_back(link);
                }
                return it.first->second;
            };
            const auto use=[&](int from,int to,CurvePtr<3> curve,Interval span,Vec2 p,Vec2 q,bool forward,bool outer) {
                auto it=indices.emplace(std::make_pair(from,to),int(edges.size()));
                if (it.second) {
                    edges.push_back({from,to,curve,span});
                    eLinks.push_back(outer ? HistoryLink{0,EntityKind::Edge,owners[border],HistoryRelation::Modified} : generated);
                }
                const auto key=it.first->second;
                auto path=uvLine(span,p,q);
                const double dev=pcurveDeviation(*surface,*edges[key].curve,*path,span);
                require(dev<=tol,"sformo: cresta ellittica fuori tolleranza");
                patch.loops.front().push_back({key,forward==sense,path,dev});
            };
            const int l=vertex(i-1,0),r=vertex(i,0),p=vertex(i-1,1),q=vertex(i,1);
            use(l,r,surface->vIso(0.),{lo,hi},{lo,0.},{hi,0.},true,false);
            use(r,q,surface->uIso(hi),{0.,1.},{hi,0.},{hi,1.},true,false);
            use(p,q,surface->vIso(1.),{lo,hi},{lo,1.},{hi,1.},false,layer==0);
            use(l,p,surface->uIso(lo),{0.,1.},{lo,0.},{lo,1.},false,false);
            if (!sense) std::reverse(patch.loops.front().begin(),patch.loops.front().end());
        }
    }
    if (floorRegions) *floorRegions=std::move(regions);
    return finishRings(body,points,edges,faces,vLinks,eLinks,history);
}


}

namespace {
// Cerca anche pieghe senza inversioni sui bordi. Sulle isoparametriche
// interne il segno del Jacobiano proiettato è il segno del determinante
// omogeneo [P, P_u, P_v], a meno dell'orientamento della sezione.
std::vector<double> interiorFolds(const BSplineSurface &s,Vec3 axis,bool along) {
    const int degree=along ? s.uDegree() : s.vDegree(),p=along ? s.vDegree() : s.uDegree();
    if (degree<2 || p<2) return {};
    const auto &knots=along ? s.uKnots() : s.vKnots();
    const auto &across=along ? s.vKnots() : s.uKnots();
    const int n=along ? s.uPoleCount() : s.vPoleCount(),count=along ? s.vPoleCount() : s.uPoleCount();
    const auto frame=Frame3(s.pole(0,0),axis,std::abs(axis.x())<.8 ? Vec3{1,0,0} : Vec3{0,1,0});
    std::vector<double> cuts,ders(2*(p+1));
    // Le inversioni strette possono cadere fra le sezioni regolari.
    // Cerca anche gli estremi della distanza orientata fra due file
    // successive. Sono solo candidati, decide il Jacobiano effettivo.
    const auto chord=along ? s.pole(n-1,0)-s.pole(0,0) : s.pole(0,n-1)-s.pole(0,0);
    const auto direction=chord-dot(chord,axis)*axis;
    const auto transverse=[&](int i){
        std::vector<Vec3> data;
        for (int j=0;j<count;++j) {
            const int u=along ? i : j,v=along ? j : i;
            const double h=dot(s.pole(u,v)-s.pole(0,0),direction);
            data.push_back(s.weight(u,v)*Vec3{h,1.,0.});
        }
        return BSplineCurve<3>(p,across,data).bezierSegments();
    };
    std::vector<double> levels;
    auto previous=transverse(0);
    for (int i=1;i<n;++i) {
        auto current=transverse(i);
        for (std::size_t k=0;k<current.size();++k) {
            const auto coefficients=[](const auto &piece,bool weight){
                std::vector<double> data;
                for (auto v : piece.poles()) data.push_back(weight ? v.y() : v.x());
                return BernsteinPolynomial(data);
            };
            const auto a=coefficients(previous[k],true),b=coefficients(current[k],true);
            const auto gap=coefficients(current[k],false)*a-coefficients(previous[k],false)*b;
            const auto &h=gap.coefficients();
            if (*std::min_element(h.begin(),h.end())>=0.) continue;
            const auto w=a*b;
            const auto derivative=gap.derivative()*w-gap*w.derivative();
            for (double t : derivative.roots()) if (t>angularResolution() && t<1.-angularResolution() && gap.evaluate(t)<0.)
                levels.push_back(current[k].domain().lo+t*current[k].domain().length());
        }
        previous=std::move(current);
    }
    for (int span=p;span<count;++span) if (across[span]<across[span+1])
        for (double fraction : {.25,.5,.75})
            levels.push_back(across[span]+fraction*(across[span+1]-across[span]));
    std::sort(levels.begin(),levels.end());
    const double eps=angularResolution()*(across[count]-across[p]);
    levels.erase(std::unique(levels.begin(),levels.end(),[&](double l,double r){return r-l<=eps;}),levels.end());
    for (double t : levels) {
        const int span=findSpan(across,p,count,t);
        basisFunctionDerivatives(across,span,t,p,1,ders.data());
        std::vector<Vec3> positions(n),velocities(n);
        for (int i=0;i<n;++i) for (int j=0;j<=p;++j) {
            const int k=span-p+j,u=along ? i : k,v=along ? k : i;
            const auto d=s.pole(u,v)-s.pole(0,0);
            const auto h=s.weight(u,v)*Vec3{dot(d,frame.xDir()),dot(d,frame.yDir()),1.};
            positions[i]+=ders[j]*h;
            velocities[i]+=ders[p+1+j]*h;
        }
        const auto P=BSplineCurve<3>(degree,knots,positions).bezierSegments();
        const auto D=BSplineCurve<3>(degree,knots,velocities).bezierSegments();
        for (std::size_t k=0;k<P.size();++k) {
            const auto coordinate=[](const auto &piece,int j){
                std::vector<double> data;
                for (auto v : piece.poles()) data.push_back(j==0 ? v.x() : j==1 ? v.y() : v.z());
                return BernsteinPolynomial(data);
            };
            const auto x=coordinate(P[k],0),y=coordinate(P[k],1),w=coordinate(P[k],2);
            const auto a=coordinate(D[k],0),b=coordinate(D[k],1),c=coordinate(D[k],2);
            const auto jac=x.derivative()*(b*w-c*y)+y.derivative()*(c*x-a*w)+w.derivative()*(a*y-b*x);
            const auto &values=jac.coefficients();
            const auto bounds=std::minmax_element(values.begin(),values.end());
            if (*bounds.first>=0. || *bounds.second<=0.) continue;
            for (double r : jac.roots()) if (r>angularResolution() && r<1.-angularResolution())
                cuts.push_back(P[k].domain().lo+r*P[k].domain().length());
        }
    }
    return cuts;
}

// Le inversioni della proiezione dei bordi nelle due direzioni UV
// separano i rami che possono sovrapporsi lungo il tiro. Inserire nodi
// in tali parametri conserva sia il supporto sia le coordinate UV.
BSplineSurface splitFoldDirection(const BSplineSurface &s,Vec3 axis,bool along,std::vector<double> cuts) {
    const int count=along ? s.vPoleCount() : s.uPoleCount();
    if ((along ? s.uDegree() : s.vDegree())<2) return s;
    const auto normal=cross(axis,(along ? s.pole(0,count-1) : s.pole(count-1,0))-s.pole(0,0));
    if (norm(normal)<=linearResolution()) return s;
    const auto rail=[&](int side) {
        std::vector<Vec3> poles;
        std::vector<double> weights;
        const int count=along ? s.uPoleCount() : s.vPoleCount();
        for (int i=0;i<count;++i) {
            poles.push_back(along ? s.pole(i,side) : s.pole(side,i));
            if (s.isRational()) weights.push_back(along ? s.weight(i,side) : s.weight(side,i));
        }
        return BSplineCurve<3>(along ? s.uDegree() : s.vDegree(),along ? s.uKnots() : s.vKnots(),poles,weights);
    };
    std::vector<BSplineCurve<3>> rails;
    for (int j=0;j<count;++j) rails.push_back(rail(j));
    for (int j : {0,count-1}) for (const auto &piece : rails[j].bezierSegments()) {
        std::vector<double> h,w;
        for (int i=0;i<piece.poleCount();++i) {
            w.push_back(piece.weight(i));
            h.push_back(w.back()*dot(normal,piece.poles()[i]-piece.poles().front()));
        }
        const BernsteinPolynomial H(h),W(w);
        const auto numerator=s.isRational() ? H.derivative()*W-H*W.derivative() : H.derivative();
        for (double t : numerator.roots())
            if (t>angularResolution() && t<1.-angularResolution())
                cuts.push_back(piece.domain().lo+t*piece.domain().length());
    }
    if (cuts.empty()) return s;
    std::sort(cuts.begin(),cuts.end());
    const double eps=angularResolution()*rails.front().domain().length();
    cuts.erase(std::unique(cuts.begin(),cuts.end(),[&](double a,double b){return b-a<=eps;}),cuts.end());
    for (auto &row : rails) for (double t : cuts) row=row.insertKnot(t);
    const auto &a=rails.front();
    std::vector<Vec3> poles;
    std::vector<double> weights;
    const int nu=along ? a.poleCount() : count,nv=along ? count : a.poleCount();
    for (int i=0;i<nu;++i) for (int j=0;j<nv;++j) {
        const auto &row=rails[along ? j : i];
        poles.push_back(row.poles()[along ? i : j]);
        if (s.isRational()) weights.push_back(row.weight(along ? i : j));
    }
    return BSplineSurface(s.uDegree(),s.vDegree(),along ? a.knots() : s.uKnots(),along ? s.vKnots() : a.knots(),
                          nu,nv,poles,weights);
}

// Costruisci un unico utensile oltre il perimetro dei fianchi. Le
// strisce separate di un'estensione generica non delimitano il solido.
Body baseTool(const Body &source,FaceId base,Vec3 axis) {
    const auto &face=source.face(base);
    auto surface=face.surface;
    if (surface->type()==SurfaceType::Plane) {
        const auto &frame=static_cast<const Plane &>(*surface).frame();
        const auto p=source.vertex(source.finStart(source.loopFins(face.loops.front()).front())).point;
        return makePlaneSheet(Frame3(p,face.sense ? frame.zDir() : -frame.zDir(),frame.xDir()),
                              2*faceBox(source,base).diagonal());
    }
    // I due estremi di uno stesso vertice possono usare rami diversi
    // del parametro periodico. Trasla l'intera curva UV di periodi
    // interi prima di accumularne i limiti, anche per rifili obliqui.
    Box window;
    Vec2 last{};
    bool first=true;
    for (auto key : source.loopFins(face.loops.front())) {
        const auto &fin=source.fin(key);
        require(bool(fin.pcurve),"sformo: contorno parametrico assente sulla base");
        const auto range=source.edge(fin.edge).range;
        const auto start=fin.pcurve->point(fin.sense ? range.lo : range.hi);
        Vec2 shift{};
        const auto unwrap=[](double diff,double period){return period*std::round(diff/period);};
        if (!first && surface->isUPeriodic()) shift[0]=unwrap(last.x()-start.x(),surface->uPeriod());
        if (!first && surface->isVPeriodic()) shift[1]=unwrap(last.y()-start.y(),surface->vPeriod());
        const auto bounds=curveBox(*embedCurve(fin.pcurve,Frame3()),range);
        const Vec3 delta{shift.x(),shift.y(),0.};
        window.add(bounds.lo+delta);
        window.add(bounds.hi+delta);
        last=fin.pcurve->point(fin.sense ? range.hi : range.lo)+shift;
        first=false;
    }
    const auto grow=[](Interval a){return Interval{a.lo-.01*a.length(),a.hi+.01*a.length()};};
    auto u=grow({window.lo.x(),window.hi.x()}),v=grow({window.lo.y(),window.hi.y()});
    if (surface->type()==SurfaceType::BSpline) {
        const auto &s=static_cast<const BSplineSurface &>(*surface);
        const auto cover=[](Interval a,Interval b){return Interval{std::min(a.lo,b.lo),std::max(a.hi,b.hi)};};
        surface=std::make_shared<BSplineSurface>(extendBSplineSurface(splitFoldDirection(
            splitFoldDirection(s,axis,true,interiorFolds(s,axis,true)),axis,false,interiorFolds(s,axis,false)),cover(u,s.uDomain()),cover(v,s.vDomain())));
    }
    require((!surface->isUPeriodic() || u.length()<surface->uPeriod()) &&
            (!surface->isVPeriodic() || v.length()<surface->vPeriod()),
            "sformo: la base prolungata si sovrappone");
    // La proiezione su un cilindro intero può scegliere il lato
    // opposto. Mantieni solo l’arco necessario in forma razionale.
    if (surface->isUPeriodic() || surface->isVPeriodic()) {
        surface=std::make_shared<BSplineSurface>(toBSplineSurface(*surface,u,v));
        u=surface->uDomain();
        v=surface->vDomain();
    }
    std::vector<Vec3> vertices{surface->point(u.lo,v.lo),surface->point(u.hi,v.lo),
                               surface->point(u.hi,v.hi),surface->point(u.lo,v.hi)};
    std::vector<Body::BuildEdge> edges{{0,1,surface->vIso(v.lo),u},{1,2,surface->uIso(u.hi),v},
                                       {3,2,surface->vIso(v.hi),u},{0,3,surface->uIso(u.lo),v}};
    const bool sense=face.sense;
    require(dot(surface->normal(u.lo,v.lo),axis)*(sense ? 1. : -1.)<0.,
            "sformo: la base si ripiega rispetto al tiro");
    std::vector<Body::BuildFin> path{{0,true,{}},{1,true,{}},{2,false,{}},{3,false,{}}};
    if (!sense) {
        std::reverse(path.begin(),path.end());
        for (auto &fin : path) fin.sense=!fin.sense;
    }
    auto tool=Body::buildSheet(vertices,edges,{{surface,sense,{path}}});
    require(!computePCurves(tool),"sformo: contorno della base non prolungabile");
    return tool;
}

}

// Una calotta spline fra fianchi paralleli al tiro può avere creste
// chiuse senza alcun estremo sul contorno. Conserva la base opposta
// e ricuci ogni lato al bordo, anche se la rete lo ha suddiviso.
std::optional<Body> draftCap(const Body &source,FaceId cap,Vec3 origin,Vec3 pull,
                             double angle,BodyHistory *history) {
    const auto &roof=source.face(cap);
    if (roof.surface->type()!=SurfaceType::BSpline || roof.loops.size()!=1) return {};
    const auto &s=static_cast<const BSplineSurface &>(*roof.surface);
    if (s.isUPeriodic() || s.isVPeriodic()) return {};
    const double tol=linearResolution();
    FaceId base;
    for (auto f : source.faces()) {
        if (f==cap) continue;
        const auto &face=source.face(f);
        if (face.loops.size()!=1) return {};
        if (face.surface->type()==SurfaceType::Plane &&
            std::abs(dot(face.surface->normal(0,0),pull))<=angularResolution()) continue;
        if (base.valid()) return {};
        base=f;
    }
    if (!base.valid()) return {};
    const auto &floor=source.face(base);
    const auto rim=source.loopFins(floor.loops.front());
    if (rim.size()<3 || rim.size()+2!=source.faces().size() || rim.size()!=source.loopFins(roof.loops.front()).size()) return {};
    const bool curved=floor.surface->type()!=SurfaceType::Plane ||
                      norm(cross(floor.surface->normal(0,0),pull))>angularResolution();
    const auto firstCorner=source.vertex(source.finStart(rim.front())).point;
    const auto across=source.vertex(source.finEnd(rim.front())).point-firstCorner;
    const auto inward=floor.surface->type()==SurfaceType::Plane ?
        floor.surface->normal(0,0)*(floor.sense ? -1. : 1.) :
        cross(source.vertex(source.finStart(rim.back())).point-firstCorner,across);
    const Vec3 axis=curved ? std::copysign(1.,dot(inward,pull))*pull : inward;
    const Vec3 foot=curved ? firstCorner : floor.surface->point(0,0);
    const auto height=[&](Vec3 p){return dot(p-foot,axis);};
    const auto project=[&](Vec3 p){return p-height(p)*axis;};
    if (height(origin)<=tol) return {};
    for (auto fin : rim) {
        const auto &e=source.edge(source.fin(fin).edge);
        if (!curved && e.curve->type()!=CurveType::Line) return {};
        const auto other=source.otherFin(fin);
        const auto &side=source.face(source.finFace(other));
        if (side.surface->type()!=SurfaceType::Plane || source.loopFins(side.loops.front()).size()!=4) return {};
        const auto &rail=source.edge(source.fin(source.fin(other).next).edge);
        if (rail.curve->type()!=CurveType::Line ||
            norm(cross(rail.curve->derivative(rail.range.lo),axis))>angularResolution()) return {};
    }
    const auto sheet=facesAsSheet(source,{cap});
    BodyHistory local;
    auto skin=circularSection(sheet,s,origin,pull,angle);
    std::vector<int> floorRegions;
    if (!skin) skin=ellipseSections(sheet,s,origin,pull,angle,local,dot(foot-origin,pull),curved ? nullptr : &floorRegions);
    if (!skin) skin=radialSections(sheet,s,origin,pull,angle,local);
    if (!skin) skin=ringNetwork(sheet,s,origin,pull,angle,local);
    if (!skin) skin=neutralGrid(sheet,s,origin,pull,angle,local);
    if (!skin) return {};
    std::vector<Vec3> points;
    std::vector<Body::BuildEdge> edges;
    std::vector<Body::BuildFace> faces;
    std::vector<int> parents;
    std::map<int,int> vertices,edgeIds;
    std::map<int,FinId> boundary;
    // Per una base ripiegata non esiste necessariamente una quota
    // univoca. Se l'intera calotta supera l'inviluppo dei poli della
    // base, conserva i rifili originali senza proiettare sulla base.
    const bool retain=curved && floor.surface->type()==SurfaceType::BSpline;
    double limit=0.;
    if (retain) {
        const auto &bottom=static_cast<const BSplineSurface &>(*floor.surface);
        for (int i=0;i<bottom.uPoleCount();++i) for (int j=0;j<bottom.vPoleCount();++j)
            limit=std::max(limit,height(bottom.pole(i,j)));
    }
    bool trim=curved && !retain;
    double reach=curved ? faceBox(source,base).diagonal() : height(origin);
    for (auto v : skin->vertices()) {
        const auto p=skin->vertex(v).point;
        trim|=height(p)<=limit+tol;
        vertices.emplace(v.index,int(points.size()));
        points.push_back(p);
    }
    for (auto id : skin->edges()) {
        const auto &e=skin->edge(id);
        const auto roots=planeRoots(*e.curve,e.range,axis,dot(foot,axis)+limit,tol);
        trim|=!roots.parameters.empty() || !roots.coincident.empty();
        const auto bounds=curveBox(*e.curve,e.range);
        reach=std::max(reach,norm(bounds.lo-foot)+bounds.diagonal());
        edgeIds.emplace(id.index,int(edges.size()));
        edges.push_back({vertices.at(skin->edgeStart(id).index),vertices.at(skin->edgeEnd(id).index),
                         e.curve,e.range,e.tolerance});
    }
    for (auto f : skin->faces()) {
        const auto &face=skin->face(f);
        if (face.surface->type()==SurfaceType::Cone && face.loops.size()==1) {
            const auto apex=static_cast<const ConicalSurface &>(*face.surface).apex();
            trim|=height(apex)<=limit+tol;
            reach=std::max(reach,distance(apex,foot));
        }
        auto &copy=faces.emplace_back(Body::BuildFace{face.surface,face.sense,{}});
        parents.push_back(cap.index);
        for (auto loop : face.loops) {
            auto &path=copy.loops.emplace_back();
            for (auto key : skin->loopFins(loop)) {
                const auto &fin=skin->fin(key);
                path.push_back({edgeIds.at(fin.edge.index),fin.sense,fin.pcurve,fin.pcurveTolerance});
                if (!skin->otherFin(key).valid())
                    require(boundary.emplace(vertices.at(skin->finEnd(key).index),key).second,
                            "sformo: contorno ramificato sulla calotta");
            }
        }
    }
    // Se una valle attraversa la base, chiudi prima i fianchi oltre
    // l’intera calotta. Il taglio sul piano originale può produrre
    // più regioni, anche senza intersezioni lungo il perimetro.
    if (!floorRegions.empty()) trim=false;
    const Vec3 shift=trim ? -2*reach*axis : Vec3{};
    std::vector<int> top,rails;
    const int first=int(points.size());
    for (auto fin : rim) {
        const auto corner=project(source.vertex(source.finStart(fin)).point);
        const auto p=retain && !trim ? source.vertex(source.finStart(fin)).point : corner+shift;
        int index=-1;
        for (const auto &item : boundary) if (distance(project(points[item.first]),corner)<=tol) {
            if (index>=0) return {};
            index=item.first;
        }
        if (index<0) return {};
        top.push_back(index);
        rails.push_back(int(edges.size()));
        const auto d=points[index]-p;
        edges.push_back({int(points.size()),index,std::make_shared<Line<3>>(p,d),{0.,norm(d)}});
        points.push_back(p);
    }
    Body::BuildFace bottom{floor.surface,floor.sense,{{}}};
    const auto frame=curved ? Frame3(foot,floor.sense ? -axis : axis,across) : static_cast<const Plane &>(*floor.surface).frame();
    if (trim) bottom.surface=std::make_shared<Plane>(Frame3(foot+shift,frame.zDir(),frame.xDir()));
    for (int i=0,n=int(rim.size());i<n;++i) {
        const int j=(i+1)%n;
        const auto side=source.finFace(source.otherFin(rim[i]));
        const auto &wall=source.face(side);
        const auto p=points[first+i],d=points[first+j]-p;
        const int key=int(edges.size());
        if (retain && !trim) {
            const auto &fin=source.fin(rim[i]);
            const auto &edge=source.edge(fin.edge);
            edges.push_back({fin.sense ? first+i : first+j,fin.sense ? first+j : first+i,
                             edge.curve,edge.range,edge.tolerance});
        } else edges.push_back({first+i,first+j,std::make_shared<Line<3>>(p,d),{0.,norm(d)}});
        const bool same=trim || !retain || source.fin(rim[i]).sense;
        bottom.loops.front().push_back({key,same,retain && !trim ? source.fin(rim[i]).pcurve : nullptr});
        Body::BuildFace patch{wall.surface,wall.sense,{{{key,!same,{}},{rails[i],true,{}}}}};
        for (int k=top[i];k!=top[j];) {
            auto it=boundary.find(k);
            if (it==boundary.end()) return {};
            const auto &fin=skin->fin(it->second);
            patch.loops.front().push_back({edgeIds.at(fin.edge.index),!fin.sense,{}});
            const int next=vertices.at(skin->finStart(it->second).index);
            if (dot(points[next]-points[k],d)<=0.) return {};
            boundary.erase(it);
            k=next;
        }
        patch.loops.front().push_back({rails[j],false,{}});
        faces.push_back(std::move(patch));
        parents.push_back(side.index);
    }
    if (!floorRegions.empty()) {
        if (boundary.empty()) return {};
        std::map<int,Body::BuildFace> islands;
        while (!boundary.empty()) {
            const int start=boundary.begin()->first;
            const int region=floorRegions.at(skin->finFace(boundary.begin()->second).index);
            if (region) islands.try_emplace(region,Body::BuildFace{floor.surface,floor.sense,{}});
            auto &owner=region ? islands.at(region) : bottom;
            auto &hole=owner.loops.emplace_back();
            int k=start;
            do {
                auto it=boundary.find(k);
                if (it==boundary.end() || std::abs(height(points[k]))>tol) return {};
                const auto &fin=skin->fin(it->second);
                if (floorRegions.at(skin->finFace(it->second).index)!=region) return {};
                hole.push_back({edgeIds.at(fin.edge.index),!fin.sense,{}});
                k=vertices.at(skin->finStart(it->second).index);
                boundary.erase(it);
            } while (k!=start);
        }
        for (auto &entry : islands) {
            faces.push_back(std::move(entry.second));
            parents.push_back(base.index);
        }
    }
    if (!boundary.empty()) return {};
    faces.push_back(std::move(bottom));
    parents.push_back(base.index);
    auto out=Body::build(points,edges,faces);
    require(!computePCurves(out) && checkBody(out,{true,true}).empty() && massProperties(out).volume>tol*tol*tol,
            "sformo: calotta non valida");
    if (trim) {
        auto initial=draftIncidenceHistory(source,out,parents);
        const auto toolSheet=curved ? baseTool(source,base,axis) : makePlaneSheet(Frame3(foot,axis,frame.xDir()),2*reach);
        BodyHistory stage;
        out=clipSolidByFace(out,toolSheet,!curved,{},&stage);
        require(!out.faces().empty() && !out.isSheet() && checkBody(out,{true,true}).empty() &&
                massProperties(out).volume>tol*tol*tol,"sformo: taglio della calotta non valido");
        if (history) {
            auto tool=generatedFaces(source,toolSheet,{{0,EntityKind::Face,base.index,HistoryRelation::Modified}});
            *history=transportHistory(stage,{&initial,&tool});
        }
    } else if (history) *history=draftIncidenceHistory(source,out,parents);
    return out;
}

std::optional<Body> draftSections(const Body &body, const Vec3 &origin, const Vec3 &pull,
                                  double angle, BodyHistory &history, bool networksOnly) {
    if (!body.isSheet() || body.faces().size()!=1) return {};
    const auto id=body.faces().front();
    const auto &face=body.face(id);
    const auto &s=*face.surface;
    if (s.isUPeriodic() || s.isVPeriodic()) return {};
    if (s.type()!=SurfaceType::BSpline && s.type()!=SurfaceType::Extrusion) return {};
    if (s.type()==SurfaceType::BSpline) {
        if (auto result=circularSection(body,static_cast<const BSplineSurface &>(s),origin,pull,angle))
            return result;
        if (auto result=ellipseSections(body,static_cast<const BSplineSurface &>(s),origin,pull,angle,history))
            return result;
        if (auto result=radialSections(body,static_cast<const BSplineSurface &>(s),origin,pull,angle,history))
            return result;
        if (auto result=ringNetwork(body,static_cast<const BSplineSurface &>(s),origin,pull,angle,history))
            return result;
        if (auto result=neutralGrid(body,static_cast<const BSplineSurface &>(s),origin,pull,angle,history))
            return result;
        if (networksOnly) return {};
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

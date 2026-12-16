#include "fk_draft_profile.h"
#include "fk_draft_convex.h"
#include "fk_history_tools.h"
#include "fk_body_check.h"
#include "fk_curve_ops.h"
#include "fk_intersect.h"
#include "fk_offset.h"
#include "fk_mapping_fit.h"
#include "fk_nurbs.h"
#include "fk_pcurve.h"
#include "fk_precision.h"
#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <stdexcept>

namespace ForgeCad::Kernel::detail {
namespace {
void require(bool ok, const char *why) {
    if (!ok) throw std::domain_error(why);
}

void validate(Body &body) {
    require(computePCurves(body) == 0, "sformo: impossibile ricostruire i contorni parametrici");
    const auto issues = checkBody(body, {true,true});
    if (!issues.empty()) throw std::domain_error("sformo non valido: " + issues.front().message);
}

// Su una lamina piana isolata lo sformo e' una mappa affine. Agire sui
// poli omogenei conserva anche archi, fori, spline e bordi razionali.
Body planarSheet(const Body &body, FaceId id, const Vec3 &origin, const Vec3 &pull, double slope) {
    const auto &face = body.face(id);
    const auto &frame = static_cast<const Plane &>(*face.surface).frame();
    const Vec3 n = frame.zDir() * (face.sense ? 1. : -1.);
    const Vec3 transverse = n - dot(n,pull)*pull;
    require(norm(transverse)>angularResolution(), "sformo: faccia parallela al piano neutro");
    const Vec3 axis = normalized(transverse);
    const Vec3 shear = (dot(n,pull)/norm(transverse)-slope)*axis;
    const auto map = [&](Vec3 p) { return p + dot(p-origin,pull)*shear; };
    Body out = body;
    out.face(id).surface = std::make_shared<Plane>(Frame3(map(frame.origin()),axis + slope*pull,cross(axis,pull)));
    out.face(id).sense = true;
    for (auto v : out.vertices()) out.vertex(v).point = map(body.vertex(v).point);
    for (auto e : out.edges()) {
        auto &edge = out.edge(e);
        const auto spline = joinBezierPieces(standardBezierPieces(*edge.curve, edge.range));
        auto poles = spline.poles();
        for (auto &p : poles) p = map(p);
        edge.curve = std::make_shared<BSplineCurve<3>>(spline.degree(),spline.knots(),std::move(poles),spline.weights());
        edge.range = edge.curve->domain();
    }
    for (auto f : out.fins()) {
        out.fin(f).pcurve.reset();
        out.fin(f).pcurveTolerance = 0.;
    }
    validate(out);
    return out;
}

struct Wall {
    FaceId face;
    FinId lower, upper;
    std::array<FinId,2> rails{};
    CurvePtr<3> curve;
    Interval range;
    double sign = 1., slope = 0.;
    bool flipTop = false;
    std::vector<double> knots;
};

struct Section { Vec3 point, tangent; };

// C(u,h) = C0(u) + h (Z - tan(a) N(u)). Il piano neutro non
// si muove e la normale orientata ha componente assiale sin(a).
Section section(const Wall &wall, double t, double h, const Vec3 &pull, double low) {
    Vec3 d[3];
    if (t == wall.range.hi) wall.curve->evaluateLeft(t,2,d);
    else wall.curve->evaluate(t,2,d);
    const double speed = norm(d[1]);
    require(speed>0. && isFinite(d[2]), "sformo: tangente singolare nel profilo");
    const Vec3 unit = d[1]/speed;
    const Vec3 normal = wall.sign*normalized(cross(unit,pull));
    const double advance = speed + h*wall.slope*dot(normal,d[2])/speed;
    require(advance>0. && std::isfinite(advance), "sformo: angolo eccessivo, collasso locale del profilo");
    return {d[0] + (h-low)*pull - (h*wall.slope)*normal, advance*unit};
}

struct End { Wall *wall; int side; };
double parameter(End end) { return end.side ? end.wall->range.hi : end.wall->range.lo; }

// Intersezione delle due sezioni alla stessa quota. Un solo calcolo per
// entrambi i fianchi evita di mediare i punti di due offset indipendenti.
std::array<double,2> corner(End a, End b, double h, const Vec3 &pull, double low) {
    double u = parameter(a), v = parameter(b);
    for (int step=0; step<24; ++step) {
        const auto x = section(*a.wall,u,h,pull,low);
        const auto y = section(*b.wall,v,h,pull,low);
        const Vec3 gap = y.point - x.point;
        if (norm(gap) <= linearResolution()*.01) return {u,v};
        const double det = dot(pull,cross(x.tangent,y.tangent));
        require(std::abs(det)>angularResolution()*norm(x.tangent)*norm(y.tangent),
                "sformo: giunzione singolare tra fianchi");
        const double du = dot(pull,cross(gap,y.tangent))/det;
        const double dv = dot(pull,cross(gap,x.tangent))/det;
        require(std::isfinite(du) && std::isfinite(dv), "sformo: giunzione del profilo non finita");
        // Su un estremo molto curvo il passo intero puo' scavalcare
        // l'intersezione ed entrare nella zona singolare dell'estensione.
        bool accepted = false;
        for (double scale=1.; scale>=1./4096.; scale*=.5) {
            const double nextU=u+scale*du, nextV=v+scale*dv;
            try {
                const auto p=section(*a.wall,nextU,h,pull,low);
                const auto q=section(*b.wall,nextV,h,pull,low);
                if (distance(p.point,q.point)>=norm(gap)) continue;
                u=nextU;
                v=nextV;
                accepted=true;
                break;
            } catch (const std::domain_error &) {
                // Il punto di prova puo' essere esterno al ramo regolare.
            }
        }
        require(accepted,"sformo: nessuna giunzione regolare fra le pareti");
    }
    throw std::domain_error("sformo: le sezioni adiacenti non si incontrano");
}

struct Joint {
    std::vector<End> ends;
    std::map<double,std::array<double,2>> cache;
    double trim(const Wall &wall, int side, double h, const Vec3 &pull, double low) {
        if (ends.size()==1) return parameter(ends.front());
        require(ends.size()==2, "sformo: giunzione non manifold");
        auto it = cache.find(h);
        if (it==cache.end()) it = cache.emplace(h,corner(ends[0],ends[1],h,pull,low)).first;
        return it->second[ends[0].wall==&wall && ends[0].side==side ? 0 : 1];
    }
};

SurfacePtr fitWall(const Wall &w, Joint &first, Joint &last, const Vec3 &pull, double low, double high) {
    const auto &cuts = w.knots;
    const auto point = [&](double u, double h) {
        // Mantieni i nodi interni nella stessa campata del fit anche se
        // l'intersezione con la parete vicina varia con la quota.
        double t = u;
        if (u<=cuts[1]) {
            const double a = first.trim(w,0,h,pull,low);
            require(a<cuts[1], "sformo: prima campata del profilo esaurita");
            t += (a-cuts.front())*((cuts[1]-u)/(cuts[1]-cuts.front()));
        }
        if (u>=cuts[cuts.size()-2]) {
            const double b = last.trim(w,1,h,pull,low);
            const double prev = cuts[cuts.size()-2];
            require(b>prev, "sformo: ultima campata del profilo esaurita");
            t += (b-cuts.back())*((u-prev)/(cuts.back()-prev));
            if (cuts.size()==2)
                require(b>first.trim(w,0,h,pull,low), "sformo: il tratto si inverte");
        }
        return section(w,t,h,pull,low).point;
    };
    std::vector<double> levels{low,high};
    // Su un pezzo ruotato la proiezione della base neutra puo' essere
    // appena negativa. Un nodo ulteriore a zero in quella fascia genera
    // derivate instabili e rende impossibile integrare il volume.
    if (low< -linearResolution() && high>linearResolution()) levels.insert(levels.begin()+1,0.);
    double deviation = 0.;
    return fitMappingSurface(cuts,levels,point,{},linearResolution()*.1,deviation,.005,5);
}

// Anche una pezza NURBS non traslazionale puo' fornire la sezione
// neutra. Richiedi quote ordinate dei poli, bordi di testa isoparametrici
// e l'intera isocurva sul piano, non solo i suoi estremi.
bool neutralIso(Wall &wall, const BSplineSurface &s, const Edge &top,
                const Vec3 &origin, const Vec3 &pull, double low, double high) {
    const double tol = linearResolution();
    if (low>tol || high< -tol || wall.slope==0.) return false;
    const auto z = [&](Vec3 p) { return dot(p-origin,pull); };
    for (bool alongU : {true,false}) {
        const int rows = alongU ? s.vPoleCount() : s.uPoleCount();
        const int columns = alongU ? s.uPoleCount() : s.vPoleCount();
        const auto pole = [&](int row,int column) {
            return alongU ? s.pole(column,row) : s.pole(row,column);
        };
        const bool backwards = z(pole(0,0))>z(pole(rows-1,0));
        bool ordered = true;
        double previous = low;
        for (int j=0; j<rows && ordered; ++j) {
            double maximum = low;
            for (int i=0; i<columns; ++i) {
                const double h = z(pole(backwards ? rows-1-j : j,i));
                if (h<previous-tol || (j==0 && std::abs(h-low)>tol)
                        || (j==rows-1 && std::abs(h-high)>tol)) ordered = false;
                maximum = std::max(maximum,h);
            }
            previous = maximum;
        }
        if (!ordered) continue;
        const auto domain = alongU ? s.vDomain() : s.uDomain();
        double a = backwards ? domain.hi : domain.lo, b = backwards ? domain.lo : domain.hi;
        const auto iso = [&](double t) { return alongU ? s.vIsoCurve(t) : s.uIsoCurve(t); };
        const auto bottom = iso(a), upper = iso(b);
        const auto range = bottom.domain();
        const auto matches = [&](bool reverse) {
            for (int i=0; i<=16; ++i) {
                const double f = i/16.;
                const double t = range.lo+(reverse ? 1.-f : f)*range.length();
                if (distance(bottom.point(t),wall.curve->point(wall.range.lo+f*wall.range.length()))>tol
                    || distance(upper.point(t),top.curve->point(top.range.lo+
                              (wall.flipTop ? 1.-f : f)*top.range.length()))>tol) return false;
            }
            return true;
        };
        const bool reverse = !matches(false);
        if (reverse && !matches(true)) continue;
        for (int i=0; i<64; ++i) {
            const double mid = a+(b-a)*.5;
            if (z(alongU ? s.point(range.lo,mid) : s.point(mid,range.lo))<0.) a=mid;
            else b=mid;
        }
        auto trace = iso(a+(b-a)*.5);
        for (const auto &point : trace.poles()) if (std::abs(z(point))>tol) return false;
        CurvePtr<3> curve = std::make_shared<BSplineCurve<3>>(std::move(trace));
        wall.curve = translatedCurve(reverse ? reversedCurve(curve) : curve,low*pull);
        wall.range = wall.curve->domain();
        wall.knots = wall.curve->breakpoints(wall.range);
        return true;
    }
    return false;
}

SurfacePtr periodicWall(const BSplineSurface &s) {
    std::vector<Vec3> poles;
    for (int i=0; i<s.uPoleCount(); ++i)
        for (int j=0; j<s.vPoleCount(); ++j) poles.push_back(s.pole(i,j));
    return std::make_shared<BSplineSurface>(s.uDegree(),s.vDegree(),s.uKnots(),s.vKnots(),
        s.uPoleCount(),s.vPoleCount(),std::move(poles),std::vector<double>{},true,false);
}
// Una lamina rifilata conserva il dominio UV, inclusi i fori. Si cerca
// la sezione sul supporto intero, indipendentemente dai bordi di taglio.
std::optional<Body> trimmedSheet(const Body &source, FaceId id, const Vec3 &origin,
                                 const Vec3 &pull, double slope) {
    Body out = source;
    auto &face = out.face(id);
    const auto &s = *source.face(id).surface;
    const bool extrusion = s.type()==SurfaceType::Extrusion;
    if (!extrusion && s.type()!=SurfaceType::BSpline) return {};
    if (face.loops.empty()) return {};
    if (s.isUPeriodic() || s.isVPeriodic() || computePCurves(out)!=0) return {};
    const auto height = [&](Vec3 p) { return dot(p-origin,pull); };
    Interval u = s.uDomain(), v = s.vDomain();
    bool alongV = true, ruled = false;
    if (extrusion) {
        if (norm(cross(static_cast<const ExtrusionSurface &>(s).direction(),pull))>angularResolution()) return {};
        Box bounds;
        for (auto fin : out.fins()) {
            const auto &f = out.fin(fin);
            const auto &edge = out.edge(f.edge);
            bounds.add(curveBox(*embedCurve(f.pcurve,Frame3()),edge.range));
        }
        u = {bounds.lo.x(),bounds.hi.x()};
        v = {bounds.lo.y(),bounds.hi.y()};
    } else {
        const auto &patch = static_cast<const BSplineSurface &>(s);
        // Richiedi una sola intersezione per linea di parametro. Le bande
        // ordinate di poli con pesi positivi evitano di confondere due rami.
        const auto crosses = [&](bool vertical) {
            const int rows = vertical ? patch.vPoleCount() : patch.uPoleCount();
            const int cols = vertical ? patch.uPoleCount() : patch.vPoleCount();
            const auto last = vertical ? patch.pole(0,rows-1) : patch.pole(rows-1,0);
            const double sign = height(patch.pole(0,0))>height(last) ? -1. : 1.;
            double prev = -std::numeric_limits<double>::infinity();
            for (int j=0; j<rows; ++j) {
                double hi = prev;
                for (int i=0; i<cols; ++i) {
                    const double h = sign*height(vertical ? patch.pole(i,j) : patch.pole(j,i));
                    if (h<prev-linearResolution() || (j==0 && h>linearResolution())
                        || (j==rows-1 && h< -linearResolution())) return false;
                    hi = std::max(hi,h);
                }
                prev = hi;
            }
            return true;
        };
        alongV = crosses(true);
        if (!alongV && !crosses(false)) {
            // Una traccia che torna su se stessa in una coordinata puo'
            // continuare sulle generatrici rettilinee dell'altra famiglia.
            // Le quote estreme devono dare una direzione univoca anche
            // prolungando la generatrice oltre il contorno della lamina.
            const auto straight=[&](bool vertical) {
                if ((vertical ? patch.vPoleCount() : patch.uPoleCount())!=2) return false;
                const int count=vertical ? patch.uPoleCount() : patch.vPoleCount();
                double lo[2]={INFINITY,INFINITY},hi[2]={-INFINITY,-INFINITY};
                for (int i=0;i<count;++i) for (int j : {0,1}) {
                    const double h=height(vertical ? patch.pole(i,j) : patch.pole(j,i));
                    lo[j]=std::min(lo[j],h);
                    hi[j]=std::max(hi[j],h);
                }
                return (lo[1]>hi[0]+linearResolution() || lo[0]>hi[1]+linearResolution()) &&
                       std::min(lo[0],lo[1])<0. && std::max(hi[0],hi[1])>0.;
            };
            alongV=straight(true);
            if (!alongV && !straight(false)) return {};
            ruled=true;
        }
    }
    const Interval axis = alongV ? v : u;
    struct Trace { Vec3 point, normal; double sign; };
    std::map<double,Trace> trace;
    const auto mapped = [&](double x,double y) {
        const double t = alongV ? x : y;
        auto it = trace.find(t);
        if (it==trace.end()) {
            const auto at = [&](double r) { return alongV ? s.point(t,r) : s.point(r,t); };
            double a=axis.lo, b=axis.hi;
            const double sign = height(at(b))>height(at(a)) ? 1. : -1.;
            Vec3 p,n;
            if (ruled) {
                Vec3 l[4],r[4];
                s.evaluate(alongV ? t : a,alongV ? a : t,1,l);
                s.evaluate(alongV ? t : b,alongV ? b : t,1,r);
                const auto d=r[0]-l[0];
                const double k=-height(l[0])/dot(d,pull);
                p=l[0]+k*d;
                const int dir=alongV ? 2 : 1;
                const auto tangent=l[dir]+k*(r[dir]-l[dir]);
                n=normalized(alongV ? cross(tangent,d) : cross(d,tangent));
            } else {
                if (extrusion) {
                    const double neutral = a-sign*height(at(a));
                    a = b = neutral;
                }
                else for (int k=0; k<60; ++k) {
                    const double r = a+.5*(b-a);
                    if (sign*height(at(r))<0.) a=r;
                    else b=r;
                }
                const double r = a+.5*(b-a);
                p = at(r);
                n = alongV ? s.normal(t,r) : s.normal(r,t);
            }
            if (!face.sense) n=-n;
            require(std::abs(height(p))<=linearResolution() && norm(cross(n,pull))>angularResolution(),
                    "sformo: sezione neutra singolare");
            it = trace.emplace(t,Trace{p,normalized(n-dot(n,pull)*pull),sign}).first;
        }
        const auto &q = it->second;
        Vec3 jet[4];
        s.evaluate(x,y,1,jet);
        const double rate = q.sign*dot(jet[alongV ? 1 : 2],pull);
        require(rate>angularResolution()*norm(jet[alongV ? 1 : 2]),"sformo: inversione della quota sul supporto");
        return q.point+height(jet[0])*(pull-slope*q.normal);
    };
    double error=0.;
    auto surface = fitMappingSurface(s.uBreakpoints(u),s.vBreakpoints(v),mapped,{},linearResolution()*.1,error,.005,5);
    // La normale trasversale non deve invertirsi rispetto alla traccia.
    for (const auto &entry : trace) for (double r : {axis.lo,axis.hi}) {
        const double t = entry.first;
        const Vec3 normal = alongV ? surface->normal(t,r) : surface->normal(r,t);
        require(dot(normal,entry.second.normal)*(face.sense ? 1. : -1.)>0.,"sformo: collasso della lamina");
    }
    face.surface = surface;
    for (auto fin : out.fins()) {
        auto &f = out.fin(fin);
        auto &e = out.edge(f.edge);
        const auto onFace = [&](double t) {
            const auto uv = f.pcurve->point(t);
            return surface->point(uv.x(),uv.y());
        };
        e.curve = fitCurve(onFace,e.range,f.pcurve->breakpoints(e.range),linearResolution()*.1);
        f.pcurveTolerance = pcurveDeviation(*surface,*e.curve,*f.pcurve,e.range);
        require(f.pcurveTolerance<=linearResolution(),"sformo: rifilo fuori tolleranza");
        out.vertex(out.edgeStart(f.edge)).point = onFace(e.range.lo);
        out.vertex(out.edgeEnd(f.edge)).point = onFace(e.range.hi);
    }
    validate(out);
    return out;
}

// Se una parete piana si esaurisce, determina le nuove adiacenze sui
// semispazi. Le corde chiudono temporaneamente i lati curvi. Sono ammesse
// solo quando il poligono delle corde e' convesso e ciascun lato curvo
// conserva tutti i vicini. I bordi effettivi vengono dal fit della parete.
Body profileHull(const Body &body, const std::vector<Wall> &walls, Vec3 origin,
                 Vec3 pull, double low, BodyHistory &history) {
    std::map<int,DraftPlane> planes;
    for (auto f : body.faces()) {
        const auto &face = body.face(f);
        if (face.surface->type()!=SurfaceType::Plane) continue;
        const auto &frame = static_cast<const Plane &>(*face.surface).frame();
        const Vec3 n = frame.zDir()*(face.sense ? 1. : -1.);
        if (norm(cross(n,pull))<=angularResolution())
            planes[f.index] = {n,dot(n,frame.origin()-origin)};
    }
    for (const auto &w : walls) {
        const Vec3 p = w.curve->point(w.range.lo), q = w.curve->point(w.range.hi);
        require(distance(p,q)>linearResolution(),"sformo: contorno chiuso incompatibile con il cambio di topologia");
        const Vec3 n = w.sign*normalized(cross(q-p,pull));
        for (auto v : body.vertices())
            require(dot(n,body.vertex(v).point-p)<=linearResolution(),"sformo: il poligono delle corde non e' convesso");
        const Vec3 normal = normalized(n+w.slope*pull);
        planes[w.face.index] = {normal,dot(normal,p-low*pull-origin)};
    }
    Body hull = rebuildDraftHull(body,planes,origin,pull,linearResolution(),&history);
    for (auto id : hull.fins()) {
        hull.fin(id).pcurve.reset();
        hull.fin(id).pcurveTolerance = 0.;
    }
    return hull;
}

// Per una sezione concava usa le corde per determinare gli eventi fra i
// lati piani. Ogni porzione curva deve conservare entrambe le generatrici
// laterali originali. Se un contatto le attraversa, la corda non e' valida.
std::optional<Body> splitProfile(const Body &source, std::vector<Wall> &walls, std::map<int,Joint> &joints,
                                 Vec3 origin, Vec3 pull, double angle, double low, double high,
                                 BodyHistory &history) {
    if (source.isSheet()) return {};
    std::set<int> selected;
    Body proxy=source;
    bool concave=false;
    const double tol=linearResolution();
    for (const auto &w : walls) {
        if (w.slope!=0.) selected.insert(w.face.index);
        const auto lower=source.fin(w.lower).edge;
        const Vec3 p=source.vertex(source.edgeStart(lower)).point;
        const Vec3 d=source.vertex(source.edgeEnd(lower)).point-p;
        if (norm(d)<=tol) return {};
        const Vec3 n=w.sign*normalized(cross(d,pull));
        for (auto v : source.vertices()) if (dot(n,source.vertex(v).point-p)>tol) concave=true;
        if (source.face(w.face).surface->type()==SurfaceType::Plane) continue;
        for (auto rail : w.rails) {
            const Vec3 a=source.vertex(source.finStart(rail)).point, b=source.vertex(source.finEnd(rail)).point;
            if (norm(cross(a-b,pull))>tol) return {};
        }
        proxy.face(w.face).surface=std::make_shared<Plane>(Frame3(p,n,d));
        proxy.face(w.face).sense=true;
    }
    if (!concave) return {};
    auto result=draftConcave(proxy,selected,origin,pull,angle,&history);
    if (!result) return {};
    Body &out=*result;
    std::set<int> assigned;
    for (auto id : out.fins()) {
        out.fin(id).pcurve.reset();
        out.fin(id).pcurveTolerance=0.;
    }
    const auto height=[&](VertexId v) { return dot(out.vertex(v).point-origin,pull); };
    for (auto &w : walls) {
        if (source.face(w.face).surface->type()==SurfaceType::Plane) continue;
        const auto lower=source.fin(w.lower).edge;
        auto &a=joints.at(source.edgeStart(lower).index), &b=joints.at(source.edgeEnd(lower).index);
        const auto surface=fitWall(w,a,b,pull,low,high);
        const auto ids=history.descendants(EntityKind::Face,0,w.face.index);
        require(!ids.empty(),"sformo: scompare un fianco curvo");
        double coverage=0.;
        for (int id : ids) {
            auto &face=out.face(FaceId(id));
            const auto fins=out.loopFins(face.loops.front());
            require(fins.size()==4,"sformo: un contatto attraversa la parete curva");
            face.surface=surface;
            face.sense=w.sign>0.;
            double bottom=high,top=low;
            for (auto fin : fins) {
                const double h=height(out.finStart(fin));
                bottom=std::min(bottom,h);
                top=std::max(top,h);
            }
            coverage+=top-bottom;
            for (auto finId : fins) {
                auto &fin=out.fin(finId);
                const auto edgeId=fin.edge;
                auto &edge=out.edge(edgeId);
                double h0=height(out.edgeStart(edgeId)),h1=height(out.edgeEnd(edgeId));
                Vec2 p,q;
                CurvePtr<3> curve;
                Interval range;
                bool flip;
                if (std::abs(h0-h1)<=tol) {
                    const bool lowerSide=std::abs(h0-bottom)<=tol;
                    flip=fin.sense!=(lowerSide==face.sense);
                    const double h=std::clamp(h0,low,high);
                    curve=surface->vIso(h);
                    range=w.range;
                    p={range.lo,h}; q={range.hi,h};
                } else {
                    const auto &links=history.origins(EntityKind::Edge,edgeId.index);
                    const bool right=(fin.sense==(h1>h0))==face.sense;
                    require(links.size()==1 && links.front().kind==EntityKind::Edge &&
                            links.front().index==source.fin(w.rails[right ? 1 : 0]).edge.index,
                            "sformo: il contatto modifica i vicini del fianco curvo");
                    const double u=right ? w.range.hi : w.range.lo;
                    flip=h1<h0;
                    curve=surface->uIso(u);
                    range={std::max(low,bottom),std::min(high,top)};
                    p={u,range.lo}; q={u,range.hi};
                }
                if (flip) {
                    curve=reversedCurve(curve);
                    range={-range.hi,-range.lo};
                    std::swap(p,q);
                }
                if (assigned.insert(edgeId.index).second) {
                    edge.curve=curve;
                    edge.range=range;
                    out.vertex(out.edgeStart(edgeId)).point=curve->point(range.lo);
                    out.vertex(out.edgeEnd(edgeId)).point=curve->point(range.hi);
                }
                const auto r=edge.range;
                fin.pcurve=std::make_shared<BSplineCurve<2>>(1,std::vector<double>{r.lo,r.lo,r.hi,r.hi},
                                                            std::vector<Vec2>{p,q});
                fin.pcurveTolerance=pcurveDeviation(*surface,*edge.curve,*fin.pcurve,r);
                require(fin.pcurveTolerance<=tol,"sformo: bordo comune fuori tolleranza");
            }
        }
        require(std::abs(coverage-(high-low))<=tol,"sformo: copertura del fianco curvo incompleta");
    }
    for (auto id : out.edges()) if (!assigned.count(id.index)) {
        const Vec3 a=out.vertex(out.edgeStart(id)).point, b=out.vertex(out.edgeEnd(id)).point;
        auto &edge=out.edge(id);
        require(dot(edge.curve->derivative(edge.range.lo),b-a)>tol,"sformo: bordo invertito dopo la divisione");
        edge.curve=std::make_shared<Line<3>>(a,b-a);
        edge.range={0.,distance(a,b)};
    }
    validate(out);
    return result;
}

std::optional<Body> profileWalls(const Body &body, const std::set<int> &chosen,
                                 const Vec3 &origin, const Vec3 &pull, double angle, BodyHistory &changed) {
    const double slope = std::tan(angle), tol = linearResolution();
    const auto faces = body.faces();
    if (body.isSheet() && faces.size()==1 && body.face(faces.front()).surface->type()==SurfaceType::Plane)
        return planarSheet(body,faces.front(),origin,pull,slope);

    double low = std::numeric_limits<double>::infinity(), high = -low;
    const auto height = [&](VertexId v) { return dot(body.vertex(v).point-origin,pull); };
    for (auto v : body.vertices()) {
        low = std::min(low,height(v));
        high = std::max(high,height(v));
    }
    if (!(high-low>tol)) return {};
    std::vector<Wall> walls;
    walls.reserve(faces.size());
    std::map<int,Joint> joints;
    for (auto f : faces) {
        const auto &face = body.face(f);
        const auto &s = *face.surface;
        if (s.type()==SurfaceType::Plane &&
                norm(cross(static_cast<const Plane &>(s).frame().zDir(),pull))<angularResolution()) {
            require(!chosen.count(f.index), "sformo: non selezionare le basi parallele al piano neutro");
            continue;
        }
        if (s.type()!=SurfaceType::Plane && s.type()!=SurfaceType::Cylinder
                && s.type()!=SurfaceType::Extrusion && s.type()!=SurfaceType::BSpline) return {};
        if (s.type()==SurfaceType::Plane &&
            std::abs(dot(static_cast<const Plane &>(s).frame().zDir(),pull))>angularResolution()) return {};
        Wall &w = walls.emplace_back();
        w.face = f;
        w.slope = chosen.count(f.index) ? slope : 0.;
        std::vector<FinId> rails;
        for (auto l : face.loops) for (auto fin : body.loopFins(l)) {
            const auto v = body.finStart(fin), u = body.finEnd(fin);
            if (std::abs(height(v)-height(u))>tol) {
                if (s.type()!=SurfaceType::BSpline && norm(cross(body.vertex(v).point-body.vertex(u).point,pull))>tol) return {};
                rails.push_back(fin);
            } else {
                const bool bottom = std::abs(height(v)-low)<=tol;
                if (!bottom && std::abs(height(v)-high)>tol) return {};
                auto &slot = bottom ? w.lower : w.upper;
                if (slot.valid()) return {};
                slot = fin;
            }
        }
        if (!w.lower.valid() || !w.upper.valid()) return {};
        const auto lower = body.fin(w.lower).edge, upper = body.fin(w.upper).edge;
        const auto &base = body.edge(lower), &top = body.edge(upper);
        w.sign = body.fin(w.lower).sense ? 1. : -1.;
        w.flipTop = body.fin(w.upper).sense == body.fin(w.lower).sense;
        w.curve = base.curve;
        w.range = base.range;
        w.knots = w.curve->breakpoints(w.range);
        if (w.knots.size()<2) return {};
        // Non scambiare un loft o una superficie bombata per un prisma
        // solo perche' i vertici estremi si trovano alle due quote.
        bool translated = true;
        for (std::size_t k=1; k<w.knots.size(); ++k) {
            for (int i=0; i<=8; ++i) {
                const double t = w.knots[k-1]+(w.knots[k]-w.knots[k-1])*i/8.;
                const double u = (t-w.range.lo)/w.range.length();
                const Vec3 p = w.curve->point(t);
                if (std::abs(dot(p-origin,pull)-low)>tol ||
                    distance(top.curve->point(top.range.lo+(w.flipTop?1.-u:u)*top.range.length()),
                             p+(high-low)*pull)>tol) translated = false;
            }
        }
        if (s.type()==SurfaceType::Extrusion &&
            norm(cross(static_cast<const ExtrusionSurface &>(s).direction(),pull))>angularResolution()) return {};
        if (s.type()==SurfaceType::Cylinder &&
            norm(cross(static_cast<const CylindricalSurface &>(s).frame().zDir(),pull))>angularResolution()) return {};
        // Un bordo rifilato curvo puo' avere gli estremi allineati.
        // Non sostituirlo con una generatrice se attraversa la pezza.
        for (auto rail : rails) {
            const auto &edge = body.edge(body.fin(rail).edge);
            if (edge.curve->type()==CurveType::Line) continue;
            const auto knots = edge.curve->breakpoints(edge.range);
            for (std::size_t k=1; k<knots.size(); ++k) {
                for (int i=0; i<=8; ++i) {
                    const auto p = edge.curve->point(knots[k-1]+(knots[k]-knots[k-1])*i/8.);
                    if (s.type()==SurfaceType::BSpline) {
                        const auto &patch = static_cast<const BSplineSurface &>(s);
                        if (!body.fin(rail).pcurve) return {};
                        const auto uv = body.fin(rail).pcurve->point(knots[k-1]+(knots[k]-knots[k-1])*i/8.);
                        const auto u = patch.uDomain(), v = patch.vDomain();
                        if (std::min({distance(p,patch.point(u.lo,uv.y())),distance(p,patch.point(u.hi,uv.y())),
                                      distance(p,patch.point(uv.x(),v.lo)),distance(p,patch.point(uv.x(),v.hi))})>tol) return {};
                    } else if (norm(cross(p-edge.curve->point(edge.range.lo),pull))>tol) return {};
                }
            }
        }
        if (s.type()==SurfaceType::BSpline) {
            const auto &patch = static_cast<const BSplineSurface &>(s);
            const auto parallel = [&](bool rows) {
                for (int i=0; i<patch.uPoleCount(); ++i)
                    for (int j=0; j<patch.vPoleCount(); ++j) {
                        if (norm(cross(patch.pole(i,j)-patch.pole(rows?i:0,rows?0:j),pull))>tol) return false;
                        // Pesi non separabili deformano la sezione anche con poli allineati.
                        const double a = patch.weight(i,j)*patch.weight(0,0);
                        const double b = patch.weight(i,0)*patch.weight(0,j);
                        if (std::abs(a-b)>32*std::numeric_limits<double>::epsilon()*std::max(a,b)) return false;
                    }
                return true;
            };
            if ((!translated || (!parallel(true) && !parallel(false)))
                    && !neutralIso(w,patch,top,origin,pull,low,high)) return {};
        } else if (!translated) return {};
        const VertexId start = body.edgeStart(lower), finish = body.edgeEnd(lower);
        if ((start==finish && !rails.empty()) || (start!=finish && rails.size()!=2)) return {};
        for (auto rail : rails) {
            const auto a = body.finStart(rail), b = body.finEnd(rail);
            const auto foot = height(a)<height(b) ? a : b;
            if (foot!=start && foot!=finish) return {};
            w.rails[foot==start ? 0 : 1] = rail;
        }
        if (start!=finish && (!w.rails[0].valid() || !w.rails[1].valid())) return {};
        joints[start.index].ends.push_back({&w,0});
        joints[finish.index].ends.push_back({&w,1});
    }
    if (walls.empty()) return {};
    for (const auto &w : walls)
        if (body.face(w.face).surface->type()==SurfaceType::Plane && w.curve->type()!=CurveType::Line)
            return {};
    // Propaga solo lungo giunzioni G1 con la stessa normale orientata.
    // Una catena puo' attraversare piu' pareti e richiudersi su se stessa.
    std::map<Wall *,std::vector<Wall *>> adjacent;
    for (const auto &entry : joints) {
        const auto &ends = entry.second.ends;
        if (ends.size()!=2) continue;
        const auto normal = [&](End end) {
            const Vec3 tangent = section(*end.wall,parameter(end),0.,pull,low).tangent;
            return end.wall->sign*normalized(cross(tangent,pull));
        };
        if (distance(normal(ends[0]),normal(ends[1]))>angularResolution()) continue;
        adjacent[ends[0].wall].push_back(ends[1].wall);
        adjacent[ends[1].wall].push_back(ends[0].wall);
    }
    std::vector<Wall *> pending;
    for (auto &wall : walls) if (wall.slope!=0.) pending.push_back(&wall);
    while (!pending.empty()) {
        auto *wall = pending.back();
        pending.pop_back();
        for (auto *next : adjacent[wall]) if (next->slope==0.) {
            next->slope = slope;
            pending.push_back(next);
        }
    }
    if (auto split=splitProfile(body,walls,joints,origin,pull,angle,low,high,changed)) return split;
    bool rebuild = false;
    if (!body.isSheet()) for (auto &w : walls) {
        if (body.face(w.face).surface->type()!=SurfaceType::Plane) continue;
        const auto base = body.fin(w.lower).edge;
        auto &a = joints.at(body.edgeStart(base).index), &b = joints.at(body.edgeEnd(base).index);
        for (double h : {low,high}) {
            const double start = a.trim(w,0,h,pull,low), end = b.trim(w,1,h,pull,low);
            if ((end-start)*norm(w.curve->derivative(start))<=tol) rebuild = true;
        }
    }
    Body out = rebuild ? profileHull(body,walls,origin,pull,low,changed) : body;
    const auto descendant = [&](EntityKind kind,int index) {
        if (!rebuild) return index;
        auto ids = changed.descendants(kind,0,index);
        require(ids.size()==1,"sformo: il cambio di topologia coinvolge un fianco curvo");
        return ids.front();
    };
    std::set<int> assigned;
    for (auto &w : walls) {
        const auto base = body.fin(w.lower).edge;
        auto &a = joints.at(body.edgeStart(base).index), &b = joints.at(body.edgeEnd(base).index);
        const auto moving = [](const Joint &joint) {
            return std::any_of(joint.ends.begin(),joint.ends.end(),[](End e){return e.wall->slope!=0.;});
        };
        if (rebuild && body.face(w.face).surface->type()==SurfaceType::Plane) continue;
        if (!rebuild && !moving(a) && !moving(b)) continue;
        auto surface = fitWall(w,a,b,pull,low,high);
        const bool closed = body.edgeStart(base)==body.edgeEnd(base);
        if (closed) surface = periodicWall(static_cast<const BSplineSurface &>(*surface));
        const FaceId target(descendant(EntityKind::Face,w.face.index));
        auto &face = out.face(target);
        if (rebuild) require(face.loops.size()==1 && out.loopFins(face.loops.front()).size()==4,
                              "sformo: il fianco curvo ha cambiato contorno");
        face.surface = surface;
        face.sense = w.sign>0.;
        const auto attach = [&](FinId id, CurvePtr<3> curve, bool flip, Vec2 p, Vec2 q) {
            if (rebuild) {
                const auto &old = body.fin(id);
                const EdgeId edge(descendant(EntityKind::Edge,old.edge.index));
                const auto use = [&](const Edge &e) { return old.sense ? e.forward : e.backward; };
                if (out.finFace(use(out.edge(edge)))!=target) out.reverseEdge(edge);
                id = use(out.edge(edge));
                require(out.finFace(id)==target,"sformo: bordo curvo senza faccia di origine");
            }
            auto &fin = out.fin(id);
            if (flip) {
                curve = reversedCurve(curve);
                std::swap(p,q);
            }
            auto &edge = out.edge(fin.edge);
            if (assigned.insert(fin.edge.index).second) {
                edge.curve = curve;
                edge.range = curve->domain();
                out.vertex(out.edgeStart(fin.edge)).point = curve->point(edge.range.lo);
                out.vertex(out.edgeEnd(fin.edge)).point = curve->point(edge.range.hi);
                const auto other = out.otherFin(id);
                if (other.valid()) {
                    out.fin(other).pcurve.reset();
                    out.fin(other).pcurveTolerance = 0.;
                }
            }
            const auto r = edge.range;
            fin.pcurve = std::make_shared<BSplineCurve<2>>(1,std::vector<double>{r.lo,r.lo,r.hi,r.hi},
                                                        std::vector<Vec2>{p,q});
            fin.pcurveTolerance = pcurveDeviation(*surface,*edge.curve,*fin.pcurve,r);
            require(fin.pcurveTolerance<=tol, "sformo: giunzione fuori tolleranza");
        };
        attach(w.lower,surface->vIso(low),false,{w.range.lo,low},{w.range.hi,low});
        attach(w.upper,surface->vIso(high),w.flipTop,{w.range.lo,high},{w.range.hi,high});
        if (!closed) for (int i : {0,1}) {
            const auto id = w.rails[i];
            const double u = i ? w.range.hi : w.range.lo;
            const bool flip = height(body.edgeStart(body.fin(id).edge))>low+tol;
            attach(id,surface->uIso(u),flip,{u,low},{u,high});
        }
        // Un segmento genera ancora un piano: deve restare selezionabile
        // come supporto di schizzi e piano neutro per le funzioni successive.
        if (body.face(w.face).surface->type()==SurfaceType::Plane) {
            const double mid = w.range.lo + .5*w.range.length();
            const Vec3 tangent = w.curve->derivative(mid);
            const Vec3 n = w.sign*normalized(cross(tangent,pull)) + w.slope*pull;
            face.surface = std::make_shared<Plane>(Frame3(w.curve->point(mid)-low*pull,n,tangent));
            face.sense = true;
            for (auto loop : face.loops) for (auto id : out.loopFins(loop)) {
                out.fin(id).pcurve.reset();
                out.fin(id).pcurveTolerance = 0.;
            }
        }
    }
    if (rebuild) for (auto id : out.edges()) {
        if (assigned.count(id.index)) continue;
        const auto a = out.vertex(out.edgeStart(id)).point, b = out.vertex(out.edgeEnd(id)).point;
        auto &edge = out.edge(id);
        require(dot(edge.curve->derivative(edge.range.lo),b-a)>tol,"sformo: bordo piano invertito");
        edge.curve = std::make_shared<Line<3>>(a,b-a);
        edge.range = {0.,distance(a,b)};
    }
    if (!rebuild && !body.isSheet()) {
        std::set<int> curved;
        for (const auto &w : walls)
            if (w.slope!=0. && body.face(w.face).surface->type()!=SurfaceType::Plane)
                curved.insert(w.face.index);
        if (auto trimmed=draftWallContact(body,out,curved,pull,changed)) return trimmed;
    }
    validate(out);
    return out;
}
} // namespace

std::optional<Body> draftProfile(const Body &body, const std::set<int> &chosen,
                                 const Vec3 &origin, const Vec3 &pull, double angle, BodyHistory *history) {
    BodyHistory changed;
    auto result = profileWalls(body,chosen,origin,pull,angle,changed);
    if (!result && body.isSheet() && body.faces().size()==1)
        result = trimmedSheet(body,body.faces().front(),origin,pull,std::tan(angle));
    if (!result && body.isSheet() && body.faces().size()==1)
        result = draftSections(body,origin,pull,angle,changed);
    if (result && history) *history = changed.operandCount() ? std::move(changed) : indexHistory(body,*result);
    return result;
}
}

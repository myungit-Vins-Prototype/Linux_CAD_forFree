#include "fk_unify.h"
#include "fk_draft_profile.h"
#include "fk_draft.h"
#include "fk_extrude.h"
#include "fk_draft_convex.h"
#include "fk_history_tools.h"
#include "fk_body_check.h"
#include "fk_curve_ops.h"
#include "fk_bernstein.h"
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
    // Termine di quinto grado solo oltre l'estremo del profilo.
    std::array<double,2> extension{};
    std::array<bool,2> trimmed{};
    // Avanzamenti normali (mm) di chiusura e primo contatto interno.
    double apex=0.,fold=0.,weight=0.,chordRate=0.,last=.5;
    bool flipTop = false;
    Vec3 origin{}, extraction{};
    bool tilted = false;
    std::vector<double> knots;
    std::function<void(double,Vec3 *)> neutralJet;
};

struct Section { Vec3 point, tangent; };

// C(u,h) = C0(u) + h (Z - tan(a) N(u)). Il piano neutro non
// si muove e la normale orientata ha componente assiale sin(a).
Section section(const Wall &wall, double t, double h, const Vec3 &pull, double low) {
    Vec3 d[3];
    if (wall.neutralJet) wall.neutralJet(t,d);
    else if (t == wall.range.hi) wall.curve->evaluateLeft(t,2,d);
    else wall.curve->evaluate(t,2,d);
    if (t<wall.range.lo || t>wall.range.hi) {
        const int side=t>wall.range.hi;
        const double rate=wall.extension[side];
        if (rate>0.) {
            const double u=side ? wall.range.hi : wall.range.lo;
            const auto v=wall.curve->derivative(u);
            const double x=t-u, q=rate*x;
            d[0]+=v*(x*q*q*q*q/5.);
            d[1]+=v*(q*q*q*q);
            d[2]+=v*(4.*rate*q*q*q);
        }
    }
    const double speed = norm(d[1]);
    require(speed>0. && isFinite(d[2]), "sformo: tangente singolare nel profilo");
    const Vec3 unit = d[1]/speed;
    const Vec3 normal = wall.sign*normalized(cross(unit,pull));
    if (wall.tilted && wall.slope!=0.) {
        // h misura la quota sull'asse del prisma. La quota neutra cambia
        // lungo la base. Deriviamo anche la generatrice per rifilare i giunti.
        const auto e=wall.extraction;
        const double cosine=dot(e,pull);
        const double neutral=low-dot(d[0]-wall.origin,e)/cosine;
        const Vec3 transverse=normal-dot(normal,e)*e;
        require(norm(transverse)>angularResolution(),"sformo: sezione tangente al fianco");
        const Vec3 m=normalized(transverse);
        const Vec3 direction=e-wall.slope*m;
        const double rate=dot(direction,pull);
        require(rate>angularResolution(),"sformo: generatrice invertita rispetto alle basi");
        const Vec3 g=direction/rate;
        const Vec3 dn=wall.sign*cross((d[2]-dot(unit,d[2])*unit)/speed,pull);
        const Vec3 dm=(dn-dot(dn,e)*e-dot(dn,m)*m)/norm(transverse);
        const Vec3 dg=(-wall.slope/rate)*(dm-dot(dm,pull)*g);
        const Vec3 tangent=d[1]+(dot(d[1],e)/cosine)*(g-pull)+(h-neutral)*dg;
        require(dot(tangent,unit)>0.,"sformo: collasso della sezione obliqua");
        return {d[0]+(neutral-low)*pull+(h-neutral)*g,tangent};
    }
    const double advance = speed + h*wall.slope*dot(normal,d[2])/speed;
    // Alla quota del primo contatto l'offset si annulla solo sul bordo.
    const double eps=64.*std::numeric_limits<double>::epsilon()*wall.range.length();
    const bool contact=(wall.trimmed[0] && std::abs(t-wall.range.lo)<=eps) ||
                       (wall.trimmed[1] && std::abs(t-wall.range.hi)<=eps);
    require((advance>0. || (contact && advance>=-1.e-12*speed)) && std::isfinite(advance), "sformo: angolo eccessivo, collasso locale del profilo");
    return {d[0] + (h-low)*pull - (h*wall.slope)*normal, advance*unit};
}

struct End { Wall *wall; int side; };
double parameter(End end) { return end.side ? end.wall->range.hi : end.wall->range.lo; }

// Intersezione delle due sezioni alla stessa quota. Un solo calcolo per
// entrambi i fianchi evita di mediare i punti di due offset indipendenti.
std::array<double,2> corner(End a, End b, double h, const Vec3 &pull, double low, double tolerance) {
    double u = parameter(a), v = parameter(b);
    for (int step=0; step<24; ++step) {
        const auto x = section(*a.wall,u,h,pull,low);
        const auto y = section(*b.wall,v,h,pull,low);
        const Vec3 gap = y.point - x.point;
        const double rounding=8.*std::numeric_limits<double>::epsilon()*std::max(norm(x.point),norm(y.point));
        if (norm(gap)<=std::max(tolerance,rounding)) return {u,v};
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

// Dopo il primo collasso all'estremo di una conica convessa il piano
// tangente incontra ancora il ramo regolare. Si elimina il tratto ripiegato.
// Risolvi freccia/(1-coseno) = avanzamento: cancellare il fattore s²
// prima della divisione evita di ritrovare sempre la radice doppia s=0.
struct ConicTrim {
    int arc;
    Vec3 a,b;
    double x,y,z,depth,limit;

    double distanceToPlane(double s) const {
        const double r=1.-s;
        const Vec3 d=x*y*r*r*a+x*z*s*r*b+y*z*s*s*(b-a);
        const double speed=norm(d);
        const double weight=x*r*r+2.*y*s*r+z*s*s;
        const double k=x*r+y*s;
        return speed*(speed+dot(d,normalized(a)))/(weight*z*k*k*depth);
    }

    std::array<double,2> solve(const std::vector<End> &ends,double h,Vec3 pull,double low) const {
        const auto e=ends[arc],line=ends[1-arc];
        const double offset=h*e.wall->slope;
        std::array<double,2> params{parameter(ends[0]),parameter(ends[1])};
        if (offset<=limit) return params;
        double l=0.,r=e.side ? 1.-e.wall->last : e.wall->last;
        require(distanceToPlane(r)>offset,"sformo: sezione conica esaurita");
        for (int i=0;i<52;++i) {
            const double s=.5*(l+r);
            if (distanceToPlane(s)<offset) l=s;
            else r=s;
        }
        params[arc]+=(e.side ? -r : r)*e.wall->range.length();
        const auto p=section(*e.wall,params[arc],h,pull,low);
        const auto q=section(*line.wall,parameter(line),h,pull,low);
        params[1-arc]+=dot(p.point-q.point,q.tangent)/dot(q.tangent,q.tangent);
        return params;
    }
};

// Parametro proiettivo centrato sul minimo del raggio di curvatura.
// Rispetto alla tangente nel vertice: X=A*r/(1+C*r²), Y=B*r²/(1+C*r²).
// Due punti speculari hanno lo stesso offset quando d²=d0²+K*X².
struct UnequalFold {
    double pivot,scale,shift,quad,factor,transition;
    int shortSide;
    ConicTrim plane;

    double cut(int side,double d,double first) const {
        const double x=std::sqrt(std::max(0.,(d-first)*(d+first)/factor));
        const double r=(side ? 2. : -2.)*x/(scale+std::sqrt(std::max(0.,scale*scale-4.*quad*x*x)));
        return pivot+r/(1.-shift*r);
    }
};

std::optional<UnequalFold> unequalFold(const BSplineCurve<3> &c,Wall &w,Vec3 pull,double offset) {
    const auto &p=c.poles();
    const double x=c.weight(0),y=c.weight(1),z=c.weight(2);
    const auto a=x*y*(p[1]-p[0]),b=x*z*(p[2]-p[0]),f=y*z*(p[2]-p[1]);
    const auto station=[&](double t) {
        const double r=1.-t;
        const Vec3 v=r*r*a+r*t*b+t*t*f,dv=-2.*r*a+(r-t)*b+2.*t*f;
        return dot(dv,v)*(x*r*r+2.*y*t*r+z*t*t)-2.*dot(v,v)*((y-x)*r+(z-y)*t);
    };
    const auto plane=[&](int side) {
        const int i=side*2,j=2-i;
        const Vec3 normal=w.sign*normalized(cross(c.derivative(side ? w.range.hi : w.range.lo),pull));
        return ConicTrim{side,p[1]-p[i],p[j]-p[i],c.weight(i),y,c.weight(j),dot(p[i]-p[j],normal),0.};
    };
    const auto left=plane(0),right=plane(1);
    const double tol=linearResolution();
    if (!(station(0.)<0. && station(1.)>0.)) {
        // La porzione superstite si restringe tra i due piani. Il suo
        // ultimo parametro puo' essere interno oppure un estremo.
        double l=0.,r=1.;
        for (int i=0;i<54;++i) {
            const double t=.5*(l+r);
            if (left.distanceToPlane(t)<right.distanceToPlane(1.-t)) l=t;
            else r=t;
        }
        const double t=.5*(l+r);
        const double limit=std::min(left.distanceToPlane(t),right.distanceToPlane(1.-t));
        if (offset+tol<std::min(left.distanceToPlane(0.),right.distanceToPlane(0.))) return {};
        w.last=t;
        w.apex=limit;
        return {};
    }
    double l=0.,r=1.;
    for (int i=0;i<54;++i) {
        const double t=.5*(l+r);
        if (station(t)<0.) l=t;
        else r=t;
    }
    const double t=.5*(l+r),s=1.-t,weight=x*s*s+2.*y*s*t+z*t*t;
    const double k=((y-x)*s+(z-y)*t)/weight,C=(x-2.*y+z)/weight-k*k;
    Vec3 d[3];
    c.evaluate(w.range.lo+t*w.range.length(),2,d);
    const double speed=norm(d[1]),A=speed*w.range.length();
    const double first=speed*speed*speed/norm(cross(d[1],d[2]));
    const double K=1.-4.*C*first*first/(A*A);
    if (offset+tol<first || !(K>angularResolution())) return {};
    const auto tangent=normalized(d[1]);
    const double x0=dot(d[0]-p[0],tangent),x1=dot(p[2]-d[0],tangent);
    if (std::min(x0,x1)<=tol) return {};
    const bool shortRight=x1<x0;
    const auto clip=shortRight ? right : left;
    const double transition=std::sqrt(first*first+K*std::min(x0*x0,x1*x1));
    w.apex=clip.distanceToPlane(1.);
    w.fold=first;
    return UnequalFold{t,A,k,C,K,transition,int(shortRight),clip};
}

// Costruisce i due fianchi fino alla fine del ramo corto. Da quella
// quota il ramo lungo viene rifilato contro il piano rimasto libero.
FaceId restoreUnequal(Body &out,FaceId target,const Wall &w,const UnequalFold &fold,
                      Vec3 pull,double low,double high,EdgeId base,EdgeId far,
                      std::array<EdgeId,2> rails,std::set<int> &assigned) {
    const double tol=linearResolution();
    const double h0=w.slope>0. ? low : high;
    const double last=far.valid() ? (w.slope>0. ? high : low) : w.apex/w.slope;
    const double first=w.fold/w.slope;
    const bool separate=last*w.slope>fold.transition+tol;
    const double change=separate ? fold.transition/w.slope : last;
    const auto loop=out.face(target).loops.front();
    const auto split=[&](EdgeId key) {
        const auto &e=out.edge(key);
        const double t=e.range.lo+.5*e.range.length();
        const auto p=e.curve->point(t);
        return out.semv(key,p,t).vertex;
    };
    VertexId start[2],end[2];
    for (int i : {0,1}) {
        start[i]=out.edgeStart(rails[i]);
        end[i]=out.edgeEnd(rails[i]);
        if (dot(out.vertex(end[i]).point-out.vertex(start[i]).point,pull)*w.slope<0.) std::swap(start[i],end[i]);
    }
    const auto middle=split(base);
    const auto stop=separate ? split(rails[fold.shortSide]) : (far.valid() ? split(far) : end[0]);
    const auto cut=out.mef(out.findFin(loop,middle),out.findFin(loop,stop));
    const bool left=out.findFin(out.face(target).loops.front(),start[0]).valid();
    const FaceId faces[2]={left ? target : cut.face,left ? cut.face : target};
    for (int side : {0,1}) {
        const bool shorter=side==fold.shortSide;
        const double finish=shorter ? change : last;
        const auto value=[&](double u,double v) {
            double h=v,inner=fold.pivot;
            if ((v-first)*w.slope>0.) {
                if ((v-change)*w.slope<=0.) {
                    const double ratio=(v-first)/(change-first);
                    h=first+ratio*ratio*(change-first);
                    inner=fold.cut(side,h*w.slope,w.fold);
                    if (shorter && separate && v==change) inner=side;
                } else {
                    double l=0.,r=1.;
                    for (int k=0;k<52;++k) {
                        const double m=.5*(l+r);
                        if (fold.plane.distanceToPlane(m)<h*w.slope) l=m;
                        else r=m;
                    }
                    inner=side ? r : 1.-r;
                }
            }
            const double param=side ? inner+(1.-inner)*u : inner*u;
            const double t=w.range.lo+w.range.length()*param;
            if (v==first && param==fold.pivot) {
                const auto p=section(w,t,0.,pull,low);
                return p.point+h*(pull-w.slope*w.sign*normalized(cross(p.tangent,pull)));
            }
            return section(w,t,h,pull,low).point;
        };
        std::vector<double> levels{h0,finish};
        if (std::abs(finish-first)>tol) levels.push_back(first);
        if (!shorter && separate) levels.push_back(change);
        std::sort(levels.begin(),levels.end());
        double deviation=0.;
        auto support=fitMappingSurface({0.,1.},levels,value,{},tol*.05,deviation,.005,5);
        auto &face=out.face(faces[side]);
        face.surface=support;
        face.sense=w.sign>0.;
        const double outer=side,inner=1-side;
        std::map<int,Vec2> uv{{start[side].index,{outer,h0}},{middle.index,{inner,h0}},
                              {stop.index,{inner,change}}};
        const bool apex=(shorter && separate) || !far.valid();
        if (!apex) uv[end[side].index]={outer,finish};
        if (separate && !shorter) {
            uv[end[1-side].index]={inner,finish};
            if (far.valid()) uv[end[side].index]={outer,finish};
        }
        const auto tip=shorter ? stop : end[side];
        for (auto id : out.loopFins(face.loops.front())) {
            auto &fin=out.fin(id);
            const auto key=fin.edge;
            const auto a=out.edgeStart(key),b=out.edgeEnd(key);
            auto p=uv.at(a.index),q=uv.at(b.index);
            if (apex && a==tip) p[0]=q.x();
            if (apex && b==tip) q[0]=p.x();
            const bool vertical=p.x()==q.x();
            const double t=vertical ? p.y() : p.x(),u=vertical ? q.y() : q.x();
            auto &edge=out.edge(key);
            if (assigned.insert(key.index).second) {
                const auto curve=vertical ? support->uIso(p.x()) : support->vIso(p.y());
                edge.curve=t<u ? curve : reversedCurve(curve);
                edge.range=t<u ? Interval{t,u} : Interval{-t,-u};
                out.vertex(a).point=edge.curve->point(edge.range.lo);
                out.vertex(b).point=edge.curve->point(edge.range.hi);
            }
            const auto r=edge.range;
            fin.pcurve=std::make_shared<BSplineCurve<2>>(1,std::vector<double>{r.lo,r.lo,r.hi,r.hi},std::vector<Vec2>{p,q});
            fin.pcurveTolerance=pcurveDeviation(*support,*edge.curve,*fin.pcurve,r);
            require(fin.pcurveTolerance<=tol,"sformo: bordo asimmetrico fuori tolleranza");
        }
    }
    if (std::abs(change-first)>tol) {
        const auto &e=out.edge(cut.edge);
        const double t=change>h0 ? first : -first;
        const auto p=e.curve->point(t);
        assigned.insert(out.semv(cut.edge,p,t).edge.index);
    }
    return cut.face;
}

struct Joint {
    std::optional<ConicTrim> conic;
    std::vector<End> ends;
    double tolerance=linearResolution()*.01;
    std::map<double,std::array<double,2>> cache;
    void prepare(Vec3 pull,double low,double high) {
        if (ends.size()!=2 || conic) return;
        const auto a=ends[0],b=ends[1];
        if (!a.wall->slope || a.wall->slope!=b.wall->slope || a.wall->tilted || b.wall->tilted ||
            a.wall->neutralJet || b.wall->neutralJet ||
            a.wall->curve->type()!=CurveType::BSpline || b.wall->curve->type()!=CurveType::BSpline) return;
        try {
            for (double h : {low,high}) trim(*a.wall,a.side,h,pull,low);
        } catch (const std::domain_error &) {
            cache.clear();
            bool changed=false;
            for (auto e : ends) {
                Vec3 d[3];
                if (e.side) e.wall->curve->evaluateLeft(parameter(e),2,d);
                else e.wall->curve->evaluate(parameter(e),2,d);
                const double rate=(e.side ? -1. : 1.)*dot(d[1],d[2])/dot(d[1],d[1]);
                // Se la velocita' diminuisce verso l'esterno, contrasta
                // il ripiegamento lungo la tangente. Il termine aggiunto
                // raggiunge la velocita' iniziale a un terzo della distanza
                // di arresto stimata linearmente. Restano invariate le
                // prime quattro derivate al bordo e tutto il tratto interno.
                if (!(rate>0.) || !std::isfinite(rate)) continue;
                e.wall->extension[e.side]=3.*rate;
                changed=true;
            }
            if (!changed) throw;
            for (double h : {low,high}) trim(*a.wall,a.side,h,pull,low);
        }
    }
    double trim(const Wall &wall, int side, double h, const Vec3 &pull, double low) {
        if (ends.size()==1) return parameter(ends.front());
        require(ends.size()==2, "sformo: giunzione non manifold");
        auto it = cache.find(h);
        if (it==cache.end()) {
            const auto params=conic ? conic->solve(ends,h,pull,low) : corner(ends[0],ends[1],h,pull,low,tolerance);
            it=cache.emplace(h,params).first;
        }
        return it->second[ends[0].wall==&wall && ends[0].side==side ? 0 : 1];
    }
};

// Sulle tracce con odografo pitagorico la normale è razionale.
// Risolvere il quadrato in Bernstein dal primo coefficiente e
// ricontrollare TUTTI i coefficienti, anche quelli non usati nel solve.
std::optional<BernsteinPolynomial> speedFactor(const BernsteinPolynomial &square) {
    const auto &c = square.coefficients();
    if (!(c.front() > 0.)) return {};
    const int n = square.degree() / 2;
    auto choose = [](int n, int k) {
        double value = 1.;
        for (int i = 1; i <= k; ++i)
            value = value * (n - i + 1) / i;
        return value;
    };
    std::vector<double> a(n + 1);
    a[0] = std::sqrt(c.front());
    for (int k = 1; k <= n; ++k) {
        double value = choose(2 * n, k) * c[k];
        for (int j = 1; j < k; ++j)
            value -= choose(n, j) * choose(n, k - j) * a[j] * a[k - j];
        a[k] = value / (2. * choose(n, k) * a[0]);
        if (!(a[k] > 0.)) return {};
    }
    const BernsteinPolynomial speed(a);
    const auto check = speed * speed;
    for (int j = 0; j <= 2 * n; ++j)
        if (!(std::abs(check.coefficients()[j] - c[j]) <= angularResolution() * check.coefficients()[j])) return {};
    return speed;
}

SurfacePtr rationalWall(const Wall &w, Joint &first, Joint &last, const Vec3 &pull, double low, double high) {
    const auto *curve = dynamic_cast<const BSplineCurve<3> *>(w.curve.get());
    if (!curve || w.slope == 0. || w.apex || w.tilted || w.neutralJet || w.knots.size() != 2 || first.conic || last.conic ||
        curve->degree() < 3 || curve->degree() > 8)
        return {};
    const auto pieces = curve->cachedBezierSegments();
    if (pieces->size() != 1) return {};
    const auto &c = pieces->front();
    if (c.domain().lo != w.range.lo || c.domain().hi != w.range.hi) return {};
    // Con sezioni affini in h basta controllare i due estremi
    // per escludere lo scorrimento dei giunti lungo la traccia.
    for (auto *joint : {&first, &last})
        for (auto end : joint->ends)
            if (end.wall->tilted || end.wall->fold || end.wall->apex) return {};
    using P = BernsteinPolynomial;
    const auto origin = c.poles().front();
    const P weight(c.isRational() ? c.weights() : std::vector<double>{1.});
    std::array<P, 3> path, tangent, normal;
    for (int k = 0; k < 3; ++k) {
        std::vector<double> values;
        for (int i = 0; i <= c.degree(); ++i)
            values.push_back((c.poles()[i][k] - origin[k]) * c.weight(i));
        path[k] = P(values);
        tangent[k] = path[k].derivative() * weight;
        if (c.isRational()) tangent[k] = tangent[k] - path[k] * weight.derivative();
    }
    for (int k = 0; k < 3; ++k) {
        const int i = (k + 1) % 3, j = (k + 2) % 3;
        normal[k] = tangent[i] * pull[j] - tangent[j] * pull[i];
    }
    auto speed = speedFactor(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
    if (!speed) return {};
    for (double h : {low, high})
        if (first.trim(w, 0, h, pull, low) != w.range.lo || last.trim(w, 1, h, pull, low) != w.range.hi) return {};
    const int degree = c.degree() + speed->degree();
    const auto den = (weight * (*speed)).elevated(degree);
    std::vector<Vec3> poles(2 * (degree + 1));
    std::vector<double> weights(poles.size());
    for (int j : {0, 1}) {
        const double h = j ? high : low;
        P advance({0.});
        for (int k = 0; k < 3; ++k) {
            const auto num =
                path[k] * (*speed) + den * ((h - low) * pull[k]) - (normal[k] * weight).elevated(degree) * (h * w.sign * w.slope);
            advance = advance + (num.derivative() * den - num * den.derivative()) * tangent[k];
            for (int i = 0; i <= degree; ++i) {
                const double a = den.coefficients()[i];
                weights[2 * i + j] = a;
                poles[2 * i + j][k] = origin[k] + num.coefficients()[i] / a;
            }
        }
        // Segno della proiezione della derivata lungo la tangente
        // originaria. Una mancata prova rinvia ai controlli del profilo.
        for (double a : advance.coefficients())
            if (!(a > 0.)) return {};
    }
    std::vector<double> knots(degree + 1, w.range.lo);
    knots.resize(2 * degree + 2, w.range.hi);
    return std::make_shared<BSplineSurface>(degree, 1, knots, std::vector<double>{low, low, high, high}, degree + 1, 2, poles,
                                            weights);
}

SurfacePtr fitWall(const Wall &w, Joint &first, Joint &last, const Vec3 &pull, double low, double high) {
    // low resta la quota della curva di riferimento anche se il
    // raccordo finisce prima della base dal lato negativo.
    const double bottom=w.apex && w.slope<0. ? std::max(low,w.apex/w.slope) : low;
    if (w.fold>0.) {
        const double start=w.fold/w.slope;
        const double finish=w.slope>0. ? high : bottom;
        const double middle=w.range.lo+.5*w.range.length();
        // x e' la distanza normalizzata dall'asse del profilo.
        // All'intersezione con la copia speculare x²=(d²-d0²)/(d1²-d0²).
        // Parametrizzare in radice della quota evita la derivata infinita.
        const auto value=[&](double u,double v) {
            double h=v,t=u;
            if ((v-start)*w.slope>0.) {
                const double r=(v-start)/(finish-start);
                h=start+(finish-start)*r*r;
                const double x=r*std::sqrt((finish*w.slope-w.fold)*(h*w.slope+w.fold)/
                                             ((w.apex-w.fold)*(w.apex+w.fold)));
                const double q=x*(1.+w.weight)/(1.+std::sqrt(1.-(1.-w.weight*w.weight)*x*x));
                t=u+q*((u<middle ? w.range.lo : w.range.hi)-u);
            }
            if (v==start && u==middle) {
                const auto p=section(w,u,0.,pull,low);
                return p.point+h*(pull-w.slope*w.sign*normalized(cross(p.tangent,pull)));
            }
            return section(w,t,h,pull,low).point;
        };
        std::vector<double> levels{bottom,high};
        if (start>bottom+linearResolution() && start<high-linearResolution()) levels.insert(levels.begin()+1,start);
        double deviation=0.;
        return fitMappingSurface({w.range.lo,middle,w.range.hi},levels,value,{},linearResolution()*.1,deviation,.005,5);
    }
    if (auto wall=rationalWall(w,first,last,pull,low,high)) return wall;
    const auto &cuts = w.knots;
    // Una spline può contenere spigoli anche se forma un solo bordo chiuso.
    // Prolunga separatamente le due Bézier ai lati di ciascuno spigolo:
    // valutare oltre il nodo sulla spline intera userebbe la campata sbagliata.
    std::map<std::size_t,Wall> spans;
    std::map<std::size_t,Joint> joints;
    if (!w.neutralJet && w.slope!=0. && w.curve->type()==CurveType::BSpline && cuts.size()>2) {
        const auto &spline=static_cast<const BSplineCurve<3> &>(*w.curve);
        const auto span=[&](std::size_t i)->Wall & {
            auto [it,inserted]=spans.try_emplace(i);
            if (inserted) {
                auto &part=it->second;
                part.range={cuts[i],cuts[i+1]};
                if (i==0) part.extension[0]=w.extension[0];
                if (i+2==cuts.size()) part.extension[1]=w.extension[1];
                part.sign=w.sign;
                part.slope=w.slope;
                part.origin=w.origin;
                part.extraction=w.extraction;
                part.tilted=w.tilted;
                const auto pieces=spline.cachedBezierSegments();
                auto piece=std::lower_bound(pieces->begin(),pieces->end(),cuts[i],
                    [](const auto &curve,double t){return curve.domain().hi<=t;});
                require(piece!=pieces->end() && piece->domain().hi>=cuts[i+1],
                        "sformo: campata della spline non individuata");
                part.curve=CurvePtr<3>(pieces,&*piece);
            }
            return it->second;
        };
        for (std::size_t i=1;i+1<cuts.size();++i) {
            Vec3 left[2],right[2];
            spline.evaluateLeft(cuts[i],1,left);
            spline.evaluate(cuts[i],1,right);
            if (distance(normalized(left[1]),normalized(right[1]))<=angularResolution()) continue;
            // Il fit differenzia il punto comune sui due lati del nodo.
            // Anche una piccola fessura viene amplificata dal passo di derivazione.
            auto &joint=joints[i];
            joint.tolerance=linearResolution()*.00001;
            joint.ends={{&span(i-1),1},{&span(i),0}};
            joint.prepare(pull,low,high);
        }
    }
    const auto point = [&](double u, double h) {
        if (w.apex && h==w.apex/w.slope)
            return section(w,w.range.lo+w.last*w.range.length(),h,pull,low).point;
        const auto end=std::upper_bound(cuts.begin(),cuts.end()-1,u);
        const auto i=std::size_t(end-cuts.begin()-1);
        const auto part=spans.find(i);
        const Wall &wall=part==spans.end() ? w : part->second;
        double a=cuts[i], b=cuts[i+1];
        if (i==0) a=first.trim(w,0,h,pull,low);
        else if (auto j=joints.find(i);j!=joints.end()) a=j->second.trim(wall,0,h,pull,low);
        if (i+2==cuts.size()) b=last.trim(w,1,h,pull,low);
        else if (auto j=joints.find(i+1);j!=joints.end()) b=j->second.trim(wall,1,h,pull,low);
        require(b>a,"sformo: campata del profilo esaurita");
        const double t=u==cuts[i+1] ? b : a+(b-a)*((u-cuts[i])/(cuts[i+1]-cuts[i]));
        return section(wall,t,h,pull,low).point;
    };
    std::vector<double> levels{bottom,high};
    // Su un pezzo ruotato la proiezione della base neutra puo' essere
    // appena negativa. Un nodo ulteriore a zero in quella fascia genera
    // derivate instabili e rende impossibile integrare il volume.
    if (bottom< -linearResolution() && high>linearResolution()) levels.insert(levels.begin()+1,0.);
    for (auto *joint : {&first,&last}) if (joint->conic) {
        const double h=joint->conic->limit/w.slope;
        if (h>bottom && h<high && std::none_of(levels.begin(),levels.end(),[&](double v){return std::abs(v-h)<linearResolution();}))
            levels.insert(std::lower_bound(levels.begin(),levels.end(),h),h);
    }
    double deviation = 0.;
    // Sui colli piatti la posizione lungo la tangente è mal condizionata.
    // Una radice multipla della derivata seconda del profilo si ritrova
    // come radice semplice di una derivata successiva. Vincola il fit
    // anche lì, riportando il parametro sulla campata già rifilata.
    std::vector<double> samples=cuts;
    if (cuts.size()==2 && !w.neutralJet && w.slope!=0.) {
        const auto *curve=dynamic_cast<const BSplineCurve<3> *>(w.curve.get());
        if (curve && !curve->isRational() && curve->degree()>=4 &&
            curve->poleCount()==curve->degree()+1 && curve->domain().lo==cuts.front() &&
            curve->domain().hi==cuts.back()) {
            const auto &p=curve->poles();
            auto diff=p;
            for (int k=1;k<curve->degree();++k) {
                for (std::size_t j=1;j<diff.size();++j) diff[j-1]=diff[j]-diff[j-1];
                diff.pop_back();
            }
            const auto d=diff[1]-diff[0];
            if (norm(d)>linearResolution()) {
                const double r=-dot(diff[0],d)/squaredNorm(d);
                const double t=cuts.front()+r*w.range.length();
                if (r>0. && r<1.) {
                    Vec3 jet[3];
                    curve->evaluate(t,2,jet);
                    if (norm(jet[2])*w.range.length()*w.range.length()<linearResolution()) {
                        const double h=w.slope>0. ? high : bottom;
                        const double a=first.trim(w,0,h,pull,low),b=last.trim(w,1,h,pull,low);
                        // Il punto medio è già incluso dal fit adattivo.
                        if (t>a && t<b && std::abs(t-.5*(a+b))>angularResolution()*(b-a))
                            samples.insert(samples.begin()+1,cuts.front()+(t-a)*w.range.length()/(b-a));
                    }
                }
            }
        }
    }
    return fitMappingSurface(samples,levels,point,{},linearResolution()*.1,deviation,.005,5);
}

// Il minimo di un polinomio di Bernstein può essere positivo anche
// se alcuni coefficienti sono negativi. Suddividi solo le zone incerte.
bool nonnegative(const BernsteinPolynomial &p,int depth=0) {
    const auto &c=p.coefficients();
    if (std::all_of(c.begin(),c.end(),[](double x){return std::isfinite(x) && x>=0.;})) return true;
    if (depth>=12 || !(c.front()>=0. && c.back()>=0.)) return false;
    BernsteinPolynomial a,b;
    p.split(.5,a,b);
    return nonnegative(a,depth+1) && nonnegative(b,depth+1);
}

// Confronta le quote delle file di controllo alla stessa ascissa,
// non il massimo di una fila col minimo dell'altra. I pesi delle
// NURBS sono positivi: il prodotto incrociato conserva il segno.
bool orderedHeight(const BSplineSurface &s,bool vertical,Vec3 origin,Vec3 pull,bool crossing) {
    const auto u=s.uDomain(),v=s.vDomain();
    const auto start=s.point(u.lo,v.lo);
    if (dot((vertical ? s.point(u.lo,v.hi) : s.point(u.hi,v.lo))-start,pull)<0.) pull=-pull;
    const auto pieces=s.cachedBezierPatches();
    const auto domain=vertical ? v : u;
    for (const auto &piece : *pieces) {
        const int rows=vertical ? piece.vPoleCount() : piece.uPoleCount();
        const int cols=vertical ? piece.uPoleCount() : piece.vPoleCount();
        const auto range=vertical ? piece.vDomain() : piece.uDomain();
        BernsteinPolynomial prevZ,prevW;
        for (int j=0;j<rows;++j) {
            std::vector<double> z(cols),w(cols);
            for (int i=0;i<cols;++i) {
                const int a=vertical ? i : j,b=vertical ? j : i;
                w[i]=piece.weight(a,b);
                z[i]=w[i]*dot(piece.pole(a,b)-origin,pull);
            }
            BernsteinPolynomial Z(std::move(z)),W(std::move(w));
            if (j>0 && !nonnegative(Z*prevW-prevZ*W-(W*prevW)*linearResolution())) return false;
            if (crossing && j==0 && range.lo==domain.lo && !nonnegative(W*linearResolution()-Z)) return false;
            if (crossing && j==rows-1 && range.hi==domain.hi && !nonnegative(Z+W*linearResolution())) return false;
            prevZ=std::move(Z);
            prevW=std::move(W);
        }
    }
    return true;
}

// Le basi devono essere isoparametriche. La traccia intermedia può
// invece cambiare parametro da una generatrice alla successiva.
bool neutralProfile(Wall &wall, const BSplineSurface &s, const Edge &top,
                const Vec3 &origin, const Vec3 &pull, const Vec3 &extraction, double low, double high) {
    const bool tilted=norm(cross(pull,extraction))>angularResolution();
    const double tol = linearResolution();
    if ((!tilted && (low>tol || high< -tol)) || wall.slope==0.) return false;
    const auto z = [&](Vec3 p) { return dot(p-origin,pull); };
    for (bool alongU : {true,false}) {
        const int rows = alongU ? s.vPoleCount() : s.uPoleCount();
        const int columns = alongU ? s.uPoleCount() : s.vPoleCount();
        const auto pole = [&](int row,int column) {
            return alongU ? s.pole(column,row) : s.pole(row,column);
        };
        const bool backwards = z(pole(0,0))>z(pole(rows-1,0));
        bool ordered = true, caps = true;
        double previous = low;
        for (int j=0; j<rows && ordered; ++j) {
            double maximum = low;
            for (int i=0; i<columns; ++i) {
                const double h = z(pole(backwards ? rows-1-j : j,i));
                if (h<previous-tol) ordered=false;
                if ((j==0 && std::abs(h-low)>tol) || (j==rows-1 && std::abs(h-high)>tol)) caps=false;
                maximum = std::max(maximum,h);
            }
            previous = maximum;
        }
        if (!caps || ((!ordered || tilted) && !orderedHeight(s,alongU,origin,extraction,true))) continue;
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
        CurvePtr<3> curve;
        if (!tilted && std::all_of(trace.poles().begin(),trace.poles().end(),[&](Vec3 p){return std::abs(z(p))<=tol;})) {
            curve=std::make_shared<BSplineCurve<3>>(std::move(trace));
        } else {
            // Una sola radice su ciascuna isoparametrica. Inserisci nel
            // fit anche i nodi attraversati dalla traccia nella seconda direzione.
            auto cuts=bottom.breakpoints(range);
            for (double t : (alongU ? s.vBreakpoints(domain) : s.uBreakpoints(domain))) {
                if (t==domain.lo || t==domain.hi) continue;
                const auto roots=planeRoots(iso(t),range,extraction,dot(origin,extraction),tol*.001);
                cuts.insert(cuts.end(),roots.parameters.begin(),roots.parameters.end());
            }
            // Non introdurre i nodi artificiali di una curva approssimata:
            // la rifilatura potrebbe esaurirne la prima campata. Deriva la
            // sezione implicita z(S(t,r(t)))=0 direttamente sul supporto.
            wall.neutralJet=[&s,alongU,backwards,domain,reverse,range,origin,pull,extraction,low,tol](double t,Vec3 *d) {
                if (reverse) t=range.lo+(range.hi-t);
                double lo=backwards ? domain.hi : domain.lo,hi=backwards ? domain.lo : domain.hi;
                const auto at=[&](double r){return alongU ? s.point(t,r) : s.point(r,t);};
                for (int step=0;step<56;++step) {
                    const double mid=lo+.5*(hi-lo);
                    if (dot(at(mid)-origin,extraction)<0.) lo=mid;
                    else hi=mid;
                }
                const double r=lo+.5*(hi-lo);
                Vec3 jet[9];
                s.evaluate(alongU ? t:r,alongU ? r:t,2,jet);
                const auto &dt=jet[alongU ? 3:1], &dr=jet[alongU ? 1:3];
                const double rate=dot(dr,extraction), residual=dot(jet[0]-origin,extraction);
                require(std::abs(residual)<=tol && std::abs(rate)>angularResolution()*norm(dr),
                        "sformo: sezione della parete non trasversale");
                const double m=-dot(dt,extraction)/rate;
                const Vec3 acc=jet[alongU ? 6:2]+2.*m*jet[4]+m*m*jet[alongU ? 2:6];
                // section() lavora nelle sezioni parallele alle basi.
                const auto transverse=[&](Vec3 v){return v-dot(v,pull)*pull;};
                d[0]=jet[0]+(low-dot(jet[0]-origin,pull))*pull;
                d[1]=(reverse ? -1. : 1.)*transverse(dt+m*dr);
                d[2]=transverse(acc-(dot(acc,extraction)/rate)*dr);
            };
            for (auto &t : cuts) if (reverse) t=range.lo+(range.hi-t);
            std::sort(cuts.begin(),cuts.end());
            cuts.erase(std::unique(cuts.begin(),cuts.end()),cuts.end());
            wall.range=range;
            wall.knots=std::move(cuts);
            return true;
        }
        wall.curve = translatedCurve(reverse ? reversedCurve(curve) : curve,low*pull);
        wall.range = wall.curve->domain();
        wall.knots = wall.curve->breakpoints(wall.range);
        return true;
    }
    return false;
}

} // namespace

// Nei solidi con pareti NURBS usa le due basi piane adiacenti ai bordi
// curvi solo se sono distinte e parallele e la direzione è univoca.
std::optional<Vec3> splineCapAxis(const Body &body,FaceId wall) {
    if (body.isSheet()) return {};
    std::set<int> planes;
    for (auto loop : body.face(wall).loops) for (auto fin : body.loopFins(loop)) {
        const auto other=body.otherFin(fin);
        const auto &edge=body.edge(body.fin(fin).edge);
        if (!other.valid() || !edge.curve || edge.curve->type()==CurveType::Line) continue;
        const auto id=body.finFace(other);
        const auto &surface=body.face(id).surface;
        if (surface && surface->type()==SurfaceType::Plane) planes.insert(id.index);
    }
    if (planes.size()!=2) return {};
    const auto frame=[&](int i){return static_cast<const Plane &>(*body.face(FaceId(i)).surface).frame();};
    const auto a=frame(*planes.begin()),b=frame(*planes.rbegin());
    if (norm(cross(a.zDir(),b.zDir()))>angularResolution() ||
        std::abs(dot(b.origin()-a.origin(),a.zDir()))<=linearResolution()) return {};
    return a.zDir();
}

SurfacePtr periodicWall(const BSplineSurface &s,bool alongU) {
    std::vector<Vec3> poles;
    for (int i=0; i<s.uPoleCount(); ++i)
        for (int j=0; j<s.vPoleCount(); ++j) poles.push_back(s.pole(i,j));
    return std::make_shared<BSplineSurface>(s.uDegree(),s.vDegree(),s.uKnots(),s.vKnots(),
        s.uPoleCount(),s.vPoleCount(),std::move(poles),std::vector<double>{},alongU,!alongU);
}

namespace {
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
    if ((s.isUPeriodic() && s.isVPeriodic()) || computePCurves(out)!=0) return {};
    const auto height = [&](Vec3 p) { return dot(p-origin,pull); };
    Interval u = s.uDomain(), v = s.vDomain();
    bool alongV = true, ruled = false;
    if (extrusion) {
        if (std::abs(dot(static_cast<const ExtrusionSurface &>(s).direction(),pull))<=angularResolution()) return {};
        Box bounds;
        for (auto fin : out.fins()) {
            const auto &f = out.fin(fin);
            const auto &edge = out.edge(f.edge);
            bounds.add(curveBox(*embedCurve(f.pcurve,Frame3()),edge.range));
        }
        if (!s.isUPeriodic()) u = {bounds.lo.x(),bounds.hi.x()};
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
            alongV=orderedHeight(patch,true,origin,pull,true);
            if (!alongV && !orderedHeight(patch,false,origin,pull,true)) {
                // Per le rigate si può prolungare la generatrice oltre il
                // rifilo, anche con piano esterno, se il verso è univoco.
                const auto straight=[&](bool vertical) {
                    return (vertical ? patch.vPoleCount() : patch.uPoleCount())==2 &&
                           orderedHeight(patch,vertical,origin,pull,false);
                };
                alongV=straight(true);
                if (!alongV && !straight(false)) return {};
                ruled=true;
            }
        }
    }
    // La direzione periodica deve seguire la traccia, mai la quota.
    if (alongV ? s.isVPeriodic() : s.isUPeriodic()) return {};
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
                require(std::abs(dot(d,pull))>angularResolution()*norm(d),
                        "sformo: generatrice parallela al piano neutro");
                const double k=-height(l[0])/dot(d,pull);
                p=l[0]+k*d;
                const int dir=alongV ? 2 : 1;
                const auto tangent=l[dir]+k*(r[dir]-l[dir]);
                n=normalized(alongV ? cross(tangent,d) : cross(d,tangent));
            } else {
                if (extrusion) {
                    const double neutral = a-height(at(a))/dot(static_cast<const ExtrusionSurface &>(s).direction(),pull);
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
    if (s.isUPeriodic() || s.isVPeriodic()) {
        const auto across=alongV ? u : v;
        for (double r : {axis.lo,axis.hi}) {
            const auto seam=[&](double t){return alongV ? surface->point(t,r) : surface->point(r,t);};
            require(distance(seam(across.lo),seam(across.hi))<=linearResolution(),
                    "sformo: la cucitura della lamina si apre");
        }
        surface=periodicWall(static_cast<const BSplineSurface &>(*surface),alongV);
    }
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

// Rimette gli archi sulle corde del solido ricostruito. Una fascia
// che termina al vertice ha un solo arco. Oltre il vertice i due
// piani tangenti condividono direttamente lo spigolo.
void restoreCone(Body &out,FaceId source,Vec3 center,Vec3 xAxis,double radius,double angle,double slope,
                 Vec3 pull,const BodyHistory &changed,std::set<int> &assigned, bool convex=true) {
    const double tol=linearResolution();
    for (int id : changed.descendants(EntityKind::Face,0,source.index)) {
        auto &face=out.face(FaceId(id));
        face.surface=std::make_shared<ConicalSurface>(Frame3(center,pull,xAxis),-std::atan(slope),radius);
        face.sense=convex;
        for (auto fin : out.loopFins(face.loops.front())) {
            const auto key=out.fin(fin).edge;
            if (assigned.count(key.index)) continue;
            const auto p=out.vertex(out.edgeStart(key)).point,q=out.vertex(out.edgeEnd(key)).point;
            const auto h=dot(p-center,pull);
            if (std::abs(dot(q-p,pull))>tol) continue;
            const double r=radius-h*slope;
            const Vec3 o=center+h*pull;
            require(r>tol && std::abs(distance(p,o)-r)<=tol && std::abs(distance(q,o)-r)<=tol,
                    "sformo: il taglio attraversa il raccordo");
            const auto x=normalized(p-o);
            auto y=cross(pull,x);
            if (dot(q-o,y)<0.) y=-y;
            auto &edge=out.edge(key);
            edge.curve=std::make_shared<Circle<3>>(o,x,y,r);
            edge.range={0.,angle};
            assigned.insert(key.index);
        }
    }
}

// Se una parete piana si esaurisce, determina le nuove adiacenze sui
// semispazi. Le corde chiudono temporaneamente i lati curvi. Sono ammesse
// solo quando il poligono delle corde e' convesso e ciascun lato curvo
// conserva tutti i vicini. I bordi effettivi vengono dal fit della parete.
Body profileHull(const Body &body, const std::vector<Wall> &walls, Vec3 origin,
                 Vec3 pull, double low, const std::set<int> &rounds, BodyHistory &history) {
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
        Vec3 normal=n+w.slope*pull,neutral=p-low*pull;
        if (rounds.count(w.face.index)) {
            // Le due generatrici tangenti stanno sul piano della corda.
            // La distanza della corda dal centro scala come il raggio.
            const auto &c=static_cast<const Circle<3> &>(*w.curve);
            normal=n+(w.slope*std::abs(dot(p-c.center(),n))/c.radius())*pull;
        } else if (w.apex) {
            normal=n+(w.slope*w.chordRate)*pull;
        } else if (w.tilted && w.slope!=0.) {
            const auto e=w.extraction;
            normal=normalized(n-dot(n,e)*e)+w.slope*e;
            neutral=p-pull*(dot(p-origin,e)/dot(pull,e));
        }
        normal=normalized(normal);
        planes[w.face.index] = {normal,dot(normal,neutral-origin)};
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
                                 const std::set<int> &rounds, BodyHistory &history) {
    if (source.isSheet()) return {};
    std::set<int> selected;
    std::map<int,double> rates;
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
        if (rounds.count(w.face.index)) {
            const auto &c=static_cast<const Circle<3> &>(*w.curve);
            rates[w.face.index]=w.slope*std::abs(dot(p-c.center(),n))/c.radius();
        }
        proxy.face(w.face).surface=std::make_shared<Plane>(Frame3(p,n,d));
        proxy.face(w.face).sense=true;
    }
    if (!concave) return {};
    auto result=draftConcave(proxy,selected,origin,pull,angle,&history,rates);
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
        if (rounds.count(w.face.index)) {
            const auto &c=static_cast<const Circle<3> &>(*w.curve);
            restoreCone(out,w.face,c.center()-low*pull,c.xAxis(),c.radius(),w.range.length(),
                        source.face(w.face).sense ? w.slope : -w.slope,pull,history,assigned,source.face(w.face).sense);
            continue;
        }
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

// Un raccordo a raggio variabile fra due piani non ha generatrici
// parallele. Per lo sformo conta la sua sezione sul piano neutro.
// Verifica il cerchio sulla curva razionale, prima di sostituire
// temporaneamente il raccordo con il cilindro della sezione.
bool circularTrace(const Curve<3> &curve,Vec3 center,Vec3 axis,double radius) {
    const double tol=linearResolution();
    for (const auto &piece : rationalBezierPieces(curve,curve.domain())) {
        std::vector<double> x,y,z,w;
        for (int i=0;i<piece.poleCount();++i) {
            const auto v=piece.poles()[i]-center;
            if (std::abs(dot(v,axis))>tol) return false;
            const double weight=piece.weight(i);
            x.push_back(v.x()*weight);
            y.push_back(v.y()*weight);
            z.push_back(v.z()*weight);
            w.push_back(weight);
        }
        const BernsteinPolynomial X(x),Y(y),Z(z),W(w);
        const auto square=X*X+Y*Y+Z*Z;
        const double lo=radius-tol,hi=radius+tol;
        if (!nonnegative(square-W*W*(lo*lo)) || !nonnegative(W*W*(hi*hi)-square)) return false;
    }
    return true;
}

// Nel prisma temporaneo la sezione neutra ha larghezza positiva.
// Se una base era ridotta a un punto, apri il vertice fra le due
// guide e inserisci la fin opposta sul contorno della base.
EdgeId openRoundTip(Body &out,FinId before,Vec3 pull) {
    const auto pole=out.finStart(before);
    const auto along=out.fin(out.otherFin(before)).next;
    const auto incoming=out.otherFin(along);
    const auto next=out.fin(incoming).next;
    const auto &cap=out.face(out.finFace(next));
    require(cap.surface->type()==SurfaceType::Plane &&
            norm(cross(cap.surface->normal(0,0),pull))<=angularResolution() &&
            out.fin(out.otherFin(next)).next==out.otherFin(out.fin(before).previous),
            "sformo: apice del raccordo non isolato sulla base");
    const auto pos=out.vertex(pole).point;
    const auto split=out.mev(before,pos);
    const auto &edge=out.edge(split.edge);
    const auto link=[&](FinId a,FinId b){out.fin(a).next=b;out.fin(b).previous=a;};
    link(edge.forward,before);
    out.fin(before).vertex=out.fin(along).vertex=split.vertex;
    out.fin(edge.backward).loop=out.fin(next).loop;
    link(incoming,edge.backward);
    link(edge.backward,next);
    return split.edge;
}

// La traccia neutra puntiforme vincola solo l'apice. Il fianco nasce
// come cono nel verso divergente e si esaurisce nel verso convergente.
Body draftTips(const Body &source,const std::vector<RoundTip> &tips,std::set<int> selected,
               Vec3 origin,Vec3 pull,double slope,BodyHistory &history) {
    const double tol=linearResolution();
    std::map<int,DraftPlane> planes;
    bool convex=true;
    std::size_t previous;
    do {
        previous=selected.size();
        for (const auto &t : tips)
            if (selected.count(t.face.index) || selected.count(t.sideA.index) || selected.count(t.sideB.index))
                selected.insert({t.face.index,t.sideA.index,t.sideB.index});
    } while (previous!=selected.size());
    for (const auto &t : tips) {
        require(selected.count(t.face.index),"sformo: raccordo a punta esterno alla catena");
        const auto axis=normalized(t.n+t.m);
        const auto normal=normalized(axis+slope*dot(axis,t.n)*pull);
        planes[t.face.index]={normal,dot(normal,t.point-origin)};
    }
    for (auto f : source.faces()) {
        if (planes.count(f.index)) continue;
        const auto &face=source.face(f);
        require(face.surface->type()==SurfaceType::Plane,
                "sformo: apice neutro su contorno non piano");
        auto n=face.surface->normal(0,0)*(face.sense ? 1. : -1.);
        const auto p=face.surface->point(0,0);
        if (face.loops.size()!=1) convex=false;
        if (convex) for (auto v : source.vertices())
            if (dot(n,source.vertex(v).point-p)>tol) { convex=false; break; }
        const double a=dot(n,pull);
        if (selected.count(f.index)) {
            require(std::abs(a)<=angularResolution(),"sformo: piano non parallelo al tiro");
            n=normalized(n+slope*pull);
        }
        const Vec3 q=selected.count(f.index) ? p-pull*dot(p-origin,pull) : p;
        planes[f.index]={n,dot(n,q-origin)};
    }
    auto out=convex ? rebuildDraftHull(source,planes,origin,pull,tol,&history)
                    : draftTipFront(source,tips,selected,origin,pull,slope,history);
    for (auto id : out.fins()) {
        out.fin(id).pcurve.reset();
        out.fin(id).pcurveTolerance=0.;
    }
    std::set<int> assigned;
    for (const auto &t : tips) {
        const auto angle=std::atan2(norm(cross(t.n,t.m)),dot(t.n,t.m));
        restoreCone(out,t.face,t.point,t.n,0.,angle,slope,pull,history,assigned);
    }
    validate(out);
    return out;
}

std::optional<Body> neutralRounds(const Body &source,Vec3 origin,Vec3 pull,std::set<int> &converted,
                                  std::vector<RoundTip> &tips) {
    if (source.isSheet()) return {};
    const double tol=linearResolution();
    std::optional<Body> proxy;
    std::set<int> moved,arcs,rails;
    for (auto id : source.faces()) {
        const auto &face=source.face(id);
        const auto *patch=dynamic_cast<const BSplineSurface *>(face.surface.get());
        if (!patch || face.loops.size()!=1) continue;
        const auto fins=source.loopFins(face.loops.front());
        if (fins.size()<2 || fins.size()>4) continue;
        std::vector<EdgeId> caps;
        std::map<int,Vec3> radial;
        std::vector<EdgeId> paths;
        std::map<int,Vec3> guides;
        for (auto f : fins) {
            const auto other=source.otherFin(f);
            if (!other.valid()) continue;
            const auto neighbor=source.finFace(other);
            const auto &side=source.face(neighbor);
            if (side.surface->type()!=SurfaceType::Plane) continue;
            const auto n=side.surface->normal(0,0)*(side.sense ? 1. : -1.);
            const auto key=source.fin(f).edge;
            if (norm(cross(n,pull))<=angularResolution()) caps.push_back(key);
            else if (std::abs(dot(n,pull))<=angularResolution()) {
                // Non estendere la selezione attraverso uno spigolo netto.
                const auto &use=source.fin(f);
                if (!use.pcurve) continue;
                const auto range=source.edge(key).range;
                // Il raccordo interpolato puo' avere rumore nelle derivate.
                // Limita lo scarto trasversale sulla lunghezza della guida.
                const auto length=distance(source.vertex(source.edgeStart(key)).point,
                                           source.vertex(source.edgeEnd(key)).point);
                const double limit=std::max(angularResolution(),tol/std::max(1.,length));
                bool tangent=true;
                for (double fraction : {.125,.5,.875}) {
                    const auto uv=use.pcurve->point(range.lo+fraction*range.length());
                    const auto normal=patch->normal(uv.x(),uv.y())*(face.sense ? 1. : -1.);
                    if (distance(normal,n)>limit) tangent=false;
                }
                if (!tangent) continue;
                radial[source.edgeStart(key).index]=radial[source.edgeEnd(key).index]=n;
                guides.emplace(f.index,n);
                paths.push_back(key);
            }
        }
        if (guides.size()!=2 || caps.size()+2!=fins.size()) continue;
        const auto firstGuide=FinId(guides.begin()->first),lastGuide=FinId(guides.rbegin()->first);
        const auto a=source.finStart(firstGuide),b=source.finStart(lastGuide);
        const auto n=guides.begin()->second,m=guides.rbegin()->second;
        if (norm(cross(n,m))<=angularResolution()) continue;
        const bool alongV=orderedHeight(*patch,true,origin,pull,true);
        if (!alongV && !orderedHeight(*patch,false,origin,pull,true)) continue;
        const auto path=alongV ? patch->uIso(patch->uDomain().lo) : patch->vIso(patch->vDomain().lo);
        // La monotonia e' gia' verificata. Una base ruotata puo'
        // risultare appena esterna all'intervallo per arrotondamento.
        const auto level=[&](double u) {return dot(path->point(u)-origin,pull);};
        auto interval=path->domain();
        const double first=level(interval.lo),last=level(interval.hi);
        double t;
        if (std::abs(first)<=tol*.01) t=interval.lo;
        else if (std::abs(last)<=tol*.01) t=interval.hi;
        else {
            if (first*last>=0.) continue;
            for (int step=0;step<60;++step) {
                t=interval.lo+.5*interval.length();
                const double h=level(t);
                if (std::abs(h)<=tol*.0001) break;
                if ((h<0.)==(first<0.)) interval.lo=t;
                else interval.hi=t;
            }
        }
        const auto trace=alongV ? patch->vIso(t) : patch->uIso(t);
        const auto span=trace->domain();
        auto p=trace->point(span.lo),q=trace->point(span.hi);
        const bool flip=std::abs(dot(p-source.vertex(a).point,n))>tol;
        if (flip) std::swap(p,q);
        if (std::abs(dot(p-source.vertex(a).point,n))>tol ||
            std::abs(dot(q-source.vertex(b).point,m))>tol) continue;
        const double r=dot(p-q,n-m)/dot(n-m,n-m);
        const auto center=p-r*n;
        if (r<=tol) {
            if (distance(p,q)<=tol) for (auto f : fins) {
                if (!guides.count(f.index) || !guides.count(source.fin(f).previous.index)) continue;
                const Vec3 tip=source.vertex(source.finStart(f)).point;
                if (distance(tip,p)<=tol)
                    tips.push_back({id,source.finFace(source.otherFin(firstGuide)),
                                    source.finFace(source.otherFin(lastGuide)),tip,n,m});
            }
            continue;
        }
        const auto prepare=[&]() -> Body & {
            if (!proxy) proxy=source;
            for (auto f : fins) {
                const auto prev=source.fin(f).previous;
                if (!guides.count(f.index) || !guides.count(prev.index)) continue;
                const auto key=openRoundTip(*proxy,f,pull);
                radial[proxy->edgeStart(key).index]=guides.at(prev.index);
                radial[proxy->edgeEnd(key).index]=guides.at(f.index);
                caps.push_back(key);
            }
            converted.insert(id.index);
            return *proxy;
        };
        if (distance(center+r*m,q)>tol || !circularTrace(*trace,center,pull,r)) {
            // Una conica non circolare conserva la curva razionale esatta.
            // Non e' lecito sostituirla con il cerchio dei due estremi.
            const auto *spline=dynamic_cast<const BSplineCurve<3> *>(trace.get());
            if (!spline) continue;
            if (std::any_of(spline->poles().begin(),spline->poles().end(),[&](Vec3 pole) {
                    return std::abs(dot(pole-origin,pull))>tol;
                })) continue;
            const auto normal=normalized(cross(trace->derivative(span.lo),pull));
            const auto lastNormal=normalized(cross(trace->derivative(span.hi),pull));
            const double sign=dot(normal,flip ? m : n)>0. ? 1. : -1.;
            if (distance(sign*normal,flip ? m : n)>angularResolution() ||
                distance(sign*lastNormal,flip ? n : m)>angularResolution()) continue;
            auto &out=prepare();
            out.face(id).surface=std::make_shared<ExtrusionSurface>(trace,pull);
            out.face(id).sense=sign>0.;
            for (auto key : caps) {
                const auto start=out.edgeStart(key),end=out.edgeEnd(key);
                const auto shift=pull*dot(out.vertex(start).point-origin,pull);
                const auto projected=translatedCurve(trace,shift);
                auto &e=out.edge(key);
                const bool reverse=(dot(radial.at(start.index),n-m)>0.)==flip;
                e.curve=reverse ? reversedCurve(projected) : projected;
                e.range=e.curve->domain();
                arcs.insert(key.index);
                out.vertex(start).point=e.curve->point(e.range.lo);
                out.vertex(end).point=e.curve->point(e.range.hi);
                moved.insert(start.index);
                moved.insert(end.index);
            }
            for (auto key : paths) rails.insert(key.index);
            continue;
        }
        // I due estremi individuano anche un arco maggiore. Solo l'arco
        // minore e' il raccordo convesso interno ai due semispazi.
        if (dot(trace->point(span.lo+.5*span.length())-center,n+m)<=0.) continue;
        auto &out=prepare();
        out.face(id).surface=std::make_shared<CylindricalSurface>(Frame3(center,pull,n),r);
        out.face(id).sense=true;
        const double angle=std::atan2(norm(cross(n,m)),dot(n,m));
        for (auto key : caps) {
            const auto start=out.edgeStart(key),end=out.edgeEnd(key);
            const auto x=radial.at(start.index),last=radial.at(end.index);
            const auto y=normalized(last-dot(last,x)*x);
            const auto o=center+pull*dot(out.vertex(start).point-center,pull);
            out.edge(key).curve=std::make_shared<Circle<3>>(o,x,y,r);
            out.edge(key).range={0.,angle};
            arcs.insert(key.index);
            for (auto v : {start,end}) {
                out.vertex(v).point=o+r*radial.at(v.index);
                moved.insert(v.index);
            }
        }
        for (auto key : paths) rails.insert(key.index);
    }
    if (!proxy) return {};
    auto &out=*proxy;
    for (auto id : out.edges()) {
        const auto a=out.edgeStart(id),b=out.edgeEnd(id);
        if (!moved.count(a.index) && !moved.count(b.index)) continue;
        auto &edge=out.edge(id);
        if (!arcs.count(id.index)) {
            if (!rails.count(id.index) && edge.curve->type()!=CurveType::Line) return {};
            const auto p=out.vertex(a).point,d=out.vertex(b).point-p;
            const auto old=source.vertex(source.edgeEnd(id)).point-source.vertex(source.edgeStart(id)).point;
            if (norm(d)<=tol || dot(d,old)<=0.) return {};
            edge.curve=std::make_shared<Line<3>>(p,d);
            edge.range={0.,norm(d)};
        }
        for (auto fin : {edge.forward,edge.backward}) {
            out.fin(fin).pcurve.reset();
            out.fin(fin).pcurveTolerance=0.;
        }
    }
    validate(out);
    return proxy;
}

// Recupera lo spigolo della catena dopo il taglio. La generatrice
// termina sulla cresta mobile oppure sull'altra base del prisma.
std::optional<FaceId> splitRail(Body &out,FaceId face,double u,std::optional<double> apex={},std::optional<double> crease={}) {
    const auto support=out.face(face).surface;
    const auto loop=out.face(face).loops.front();
    const double tol=linearResolution();
    require(out.face(face).loops.size()==1,"sformo: generatrice su faccia con fori");
    std::vector<std::pair<FinId,double>> crossings;
    for (auto f : out.loopFins(loop)) {
        const auto key=out.fin(f).edge;
        const auto pc=out.fin(f).pcurve;
        require(bool(pc),"sformo: contorno parametrico assente sulla catena");
        const auto range=out.edge(key).range;
        const auto roots=planeRoots(*embedCurve(pc,Frame3()),range,{1,0,0},u,tol*.001);
        if (!roots.coincident.empty()) return {};
        require(roots.parameters.size()<=1,"sformo: bordo ripiegato sulla generatrice");
        for (double t : roots.parameters) crossings.emplace_back(f,t);
    }
    if (crossings.size()+(apex ? 1 : 0)<2) return {};
    std::map<int,double> hits;
    if (apex) {
        const auto tip=support->point(u,*apex);
        for (auto f : out.loopFins(loop)) {
            const auto v=out.finStart(f);
            if (distance(tip,out.vertex(v).point)<=tol) hits.emplace(v.index,*apex);
        }
    }
    for (auto [f,t] : crossings) {
        const auto key=out.fin(f).edge;
        const auto p=out.edge(key).curve->point(t);
        const double h=out.fin(f).pcurve->point(t).y();
        auto v=out.edgeStart(key);
        if (distance(p,out.vertex(v).point)>tol) {
            v=out.edgeEnd(key);
            if (distance(p,out.vertex(v).point)>tol) v=out.semv(key,p,t).vertex;
        }
        hits.emplace(v.index,h);
    }
    if (hits.size()<2) return {};
    require(hits.size()==2,"sformo: intersezioni ambigue sulla generatrice");
    const auto a=*hits.begin(),b=*hits.rbegin();
    const auto low=a.second<b.second ? a : b,high=a.second<b.second ? b : a;
    const auto cut=out.mef(out.findFin(loop,VertexId(low.first)),out.findFin(loop,VertexId(high.first)));
    out.face(cut.face).surface=support;
    out.face(cut.face).sense=out.face(face).sense;
    auto &rail=out.edge(cut.edge);
    rail.curve=support->uIso(u);
    rail.range={low.second,high.second};
    for (auto fin : {rail.forward,rail.backward})
        out.fin(fin).pcurve=std::make_shared<Line<2>>(Vec2{u,0},Vec2{0,1});
    if (crease && *crease>low.second && *crease<high.second)
        out.semv(cut.edge,rail.curve->point(*crease),*crease);
    return cut.face;
}

// Una cresta puo' iniziare su un tratto e terminare sul successivo.
// In tal caso la parita' delle intersezioni vale sull'intera catena,
// non su ciascun bordo. Riunire le campate esatte prima di rifilare.
std::optional<Body> joinedContact(const Body &source,const std::vector<Wall> &walls,
                                  Vec3 origin,Vec3 pull,double angle,double height,BodyHistory &history) {
    if (source.isSheet() || walls.empty()) return {};
    std::map<int,const Wall *> sides;
    FaceId top,bottom;
    for (const auto &w : walls) {
        const auto type=source.face(w.face).surface->type();
        if (type==SurfaceType::BSpline || w.tilted) return {};
        const auto a=source.finFace(source.otherFin(w.lower)),b=source.finFace(source.otherFin(w.upper));
        if (top.valid() && (bottom!=a || top!=b)) return {};
        bottom=a; top=b;
        sides.emplace(w.face.index,&w);
    }
    const auto &cap=source.face(top);
    if (cap.loops.empty() || source.face(bottom).loops.size()!=cap.loops.size()) return {};
    auto fins=source.loopFins(cap.loops.front());
    const auto side=[&](FinId f)->const Wall & {return *sides.at(source.finFace(source.otherFin(f)).index);};
    const auto merge=[&](FinId i,FinId j,bool smooth) {
        const auto &a=side(i),&b=side(j);
        if (!a.slope || a.slope!=b.slope || a.face==b.face) return false;
        const auto tangent=[&](FinId f,bool end) {
            const auto &use=source.fin(f);
            const auto &edge=source.edge(use.edge);
            return (use.sense ? 1. : -1.)*normalized(edge.curve->derivative(end==use.sense ? edge.range.hi : edge.range.lo));
        };
        return source.face(a.face).surface->type()!=SurfaceType::Plane &&
               source.face(b.face).surface->type()!=SurfaceType::Plane &&
               (smooth ? distance(tangent(i,true),tangent(j,false))<=angularResolution()
                       : norm(tangent(i,true)+tangent(j,false))>angularResolution());
    };
    // Su un contorno tutto curvo evitare di fondere l'intero anello.
    bool smoothOnly=false;
    const auto boundary=[&](FinId f){return !merge(source.fin(f).previous,f,smoothOnly);};
    auto start=std::find_if(fins.begin(),fins.end(),boundary);
    if (start==fins.end()) {
        smoothOnly=true;
        start=std::find_if(fins.begin(),fins.end(),boundary);
    }
    if (start==fins.end()) return {};
    std::rotate(fins.begin(),start,fins.end());
    std::vector<std::vector<FinId>> groups;
    for (auto f : fins) {
        if (groups.empty() || !merge(groups.back().back(),f,smoothOnly)) groups.emplace_back();
        groups.back().push_back(f);
    }
    if (groups.size()==fins.size()) return {};
    ProfileRegion region;
    std::vector<std::size_t> loopIds(groups.size(),0);
    for (std::size_t i=1;i<cap.loops.size();++i) {
        region.holes.emplace_back();
        for (auto f : source.loopFins(cap.loops[i])) {
            groups.push_back({f});
            loopIds.push_back(i);
        }
    }
    bool sharp=false;
    std::vector<std::vector<double>> boundaries(groups.size());
    const auto &plane=static_cast<const Plane &>(*cap.surface);
    for (std::size_t index=0;index<groups.size();++index) {
        const auto &group=groups[index];
        auto &loop=loopIds[index] ? region.holes[loopIds[index]-1] : region.outer;
        const auto &use=source.fin(group.front());
        const auto &edge=source.edge(use.edge);
        CurvePtr<3> path=edge.curve;
        auto range=edge.range;
        if (group.size()>1) {
            std::vector<BSplineCurve<3>> pieces;
            int degree=1;
            for (auto f : group) {
                const auto &e=source.edge(source.fin(f).edge);
                for (const auto &span : rationalBezierPieces(*e.curve,e.range)) degree=std::max(degree,span.degree());
            }
            for (auto f : group) {
                const auto &fin=source.fin(f);
                const auto &e=source.edge(fin.edge);
                const auto curve=fin.sense ? e.curve : reversedCurve(e.curve);
                const auto r=fin.sense ? e.range : Interval{-e.range.hi,-e.range.lo};
                if (!pieces.empty()) {
                    boundaries[index].push_back(double(pieces.size()));
                    if (!merge(fin.previous,f,true)) sharp=true;
                }
                const auto spans=standardBezierPieces(*curve,r,degree);
                pieces.insert(pieces.end(),spans.begin(),spans.end());
            }
            path=std::make_shared<BSplineCurve<3>>(joinBezierPieces(pieces));
            range=path->domain();
        }
        auto pc=exactPCurve(plane,path,range);
        if (!pc) return {};
        ProfileSegment segment{pc,range,int(index)};
        loop.segments.push_back(group.size()==1 && !use.sense ? reversed(segment) : segment);
    }
    ExtrusionProvenance provenance;
    auto proxy=makeExtrusion(plane.frame(),region,cap.sense ? -height : height,&provenance);
    std::vector<FaceId> selected;
    std::vector<int> parents;
    for (auto f : proxy.faces()) if (f.index>=int(parents.size())) parents.resize(f.index+1,-1);
    for (const auto &p : provenance.faces) {
        if (p.role!=ExtrusionFaceRole::Side) {
            parents.at(p.face.index)=p.role==ExtrusionFaceRole::Start ? top.index : bottom.index;
            continue;
        }
        const auto &w=side(groups.at(p.source).front());
        parents.at(p.face.index)=w.face.index;
        if (w.slope) selected.push_back(p.face);
    }
    auto links=draftIncidenceHistory(source,proxy,parents);
    for (const auto &p : provenance.faces) if (p.role==ExtrusionFaceRole::Side) {
        const auto &group=groups.at(p.source);
        if (group.size()==1) continue;
        for (std::size_t k=1;k<group.size();++k)
            links.addOrigin(EntityKind::Face,p.face.index,{0,EntityKind::Face,side(group[k]).face.index,HistoryRelation::Modified});
        for (auto f : proxy.loopFins(proxy.face(p.face).loops.front())) {
            const int parent=parents.at(proxy.finFace(proxy.otherFin(f)).index);
            if (parent!=top.index && parent!=bottom.index) continue;
            std::vector<HistoryLink> origins;
            for (auto piece : group) {
                const auto &w=side(piece);
                const auto key=source.fin(parent==top.index ? w.upper : w.lower).edge;
                origins.push_back({0,EntityKind::Edge,key.index,HistoryRelation::Modified});
            }
            links.declareOrigins(EntityKind::Edge,proxy.fin(f).edge.index,std::move(origins));
        }
    }
    // Gli estremi esterni della catena e le rispettive generatrici
    // restano gli stessi anche quando cambia il numero di facce.
    std::multimap<double,VertexId> positions;
    const auto key=[](Vec3 p) {return (p.x()+p.y()+p.z())*.5;};
    for (auto v : source.vertices()) positions.emplace(key(source.vertex(v).point),v);
    std::map<int,int> vertices;
    for (auto v : proxy.vertices()) {
        const double k=key(proxy.vertex(v).point);
        for (auto it=positions.lower_bound(k-linearResolution());it!=positions.end() && it->first<=k+linearResolution();++it) {
            const auto original=it->second;
            if (distance(proxy.vertex(v).point,source.vertex(original).point)>linearResolution()) continue;
            if (!vertices.emplace(v.index,original.index).second) return {};
            links.declareOrigins(EntityKind::Vertex,v.index,{{0,EntityKind::Vertex,original.index,HistoryRelation::Modified}});
        }
    }
    std::map<std::pair<int,int>,int> rails;
    for (auto old : source.edges()) {
        const int i=source.edgeStart(old).index,j=source.edgeEnd(old).index;
        rails.emplace(std::minmax(i,j),old.index);
    }
    for (auto e : proxy.edges()) {
        const auto a=proxy.edgeStart(e),b=proxy.edgeEnd(e);
        if (!vertices.count(a.index) || !vertices.count(b.index)) return {};
        if (std::abs(dot(proxy.vertex(b).point-proxy.vertex(a).point,pull))<.5*height) continue;
        const int u=vertices.at(a.index),v=vertices.at(b.index);
        auto rail=rails.find(std::minmax(u,v));
        if (rail==rails.end()) return {};
        links.declareOrigins(EntityKind::Edge,e.index,{{0,EntityKind::Edge,rail->second,HistoryRelation::Modified}});
    }
    BodyHistory stage;
    auto result=draftFaces(proxy,selected,origin,pull,angle,&stage);
    history=transportHistory(stage,{&links});
    if (!sharp) return result;
    std::vector<int> owners;
    const auto own=[&](FaceId face,int parent) {
        if (face.index>=int(owners.size())) owners.resize(face.index+1,-1);
        owners[face.index]=parent;
    };
    for (auto f : result.faces()) {
        const auto &origins=history.origins(EntityKind::Face,f.index);
        if (origins.empty()) return {};
        own(f,origins.front().index);
    }
    for (const auto &p : provenance.faces) {
        if (p.role!=ExtrusionFaceRole::Side || groups.at(p.source).size()==1) continue;
        const auto &group=groups.at(p.source);
        auto cuts=boundaries.at(p.source);
        // Il verso dell'edge sulla base puo' essere invertito dall'estrusione.
        bool reverse=false;
        for (auto f : proxy.loopFins(proxy.face(p.face).loops.front())) {
            if (parents.at(proxy.finFace(proxy.otherFin(f)).index)!=bottom.index) continue;
            const auto e=proxy.fin(f).edge;
            const auto start=source.vertex(source.finStart(group.front())).point-height*pull;
            reverse=distance(proxy.vertex(proxy.edgeStart(e)).point,start)>linearResolution();
            const auto range=proxy.edge(e).range;
            for (auto &u : cuts) u=reverse ? range.hi-u : range.lo+u;
        }
        if (reverse) std::reverse(cuts.begin(),cuts.end());
        auto ids=stage.descendants(EntityKind::Face,0,p.face.index);
        for (double u : cuts) {
            const auto size=ids.size();
            for (std::size_t i=0;i<size;++i)
                if (auto part=splitRail(result,FaceId(ids[i]),u)) ids.push_back(part->index);
        }
        for (int id : ids) {
            const auto loop=result.face(FaceId(id)).loops.front();
            double lo=INFINITY,hi=-INFINITY;
            for (auto f : result.loopFins(loop)) {
                const auto &use=result.fin(f);
                const auto range=result.edge(use.edge).range;
                for (double t : {range.lo,range.hi}) {
                    const double u=use.pcurve->point(t).x();
                    lo=std::min(lo,u);
                    hi=std::max(hi,u);
                }
            }
            const auto k=std::upper_bound(cuts.begin(),cuts.end(),.5*(lo+hi))-cuts.begin();
            own(FaceId(id),side(group.at(reverse ? group.size()-1-k : k)).face.index);
        }
    }
    validate(result);
    history=draftIncidenceHistory(source,result,owners);
    return result;
}

// Un raccordo cilindrico di un prisma convesso può avere archi rifilati
// con parametri leggermente diversi sulle due basi. Al passaggio per
// l'apice la corda esatta è determinata dai due piani tangenti, senza
// dedurre l'angolo del settore dai parametri dei bordi.
std::optional<Body> tangentHull(const Body &body,const std::set<int> &chosen,Vec3 origin,
                                Vec3 pull,double slope,BodyHistory &history) {
    if (body.isSheet() || body.shells().size()!=1) return {};
    const double tol=linearResolution();
    std::map<int,DraftPlane> planes;
    FaceId fillet;
    double top=0.,bottom=0.;
    int caps=0;
    for (auto id : body.faces()) {
        const auto &face=body.face(id);
        if (face.loops.size()!=1) return {};
        if (face.surface->type()==SurfaceType::Cylinder && face.sense && chosen.count(id.index)) {
            if (fillet.valid()) return {};
            fillet=id;
            continue;
        }
        if (face.surface->type()!=SurfaceType::Plane) return {};
        const auto &plane=static_cast<const Plane &>(*face.surface).frame();
        auto n=(face.sense ? 1. : -1.)*plane.zDir();
        const auto p=plane.origin()-origin;
        for (auto v : body.vertices())
            if (dot(n,body.vertex(v).point-plane.origin())>tol) return {};
        if (chosen.count(id.index)) {
            if (std::abs(dot(n,pull))>angularResolution()) return {};
            n=normalized(n+slope*pull);
            planes[id.index]={n,dot(n,p-dot(p,pull)*pull)};
        } else {
            if (norm(cross(n,pull))>angularResolution()) return {};
            (dot(n,pull)>0. ? top : bottom)=dot(p,pull);
            planes[id.index]={n,dot(n,p)};
            ++caps;
        }
    }
    if (caps!=2 || !fillet.valid() || top<=bottom+tol) return {};
    const auto &face=body.face(fillet);
    const auto &c=static_cast<const CylindricalSurface &>(*face.surface);
    if (norm(cross(c.frame().zDir(),pull))>angularResolution() ||
        c.radius()-std::max(bottom*slope,top*slope)>tol) return {};
    const auto center=c.frame().origin()-dot(c.frame().origin()-origin,pull)*pull;
    std::vector<Vec3> normals;
    int arcs=0;
    for (auto fin : body.loopFins(face.loops.front())) {
        const auto other=body.finFace(body.otherFin(fin));
        const auto &edge=body.edge(body.fin(fin).edge);
        if (!chosen.count(other.index)) {
            if (edge.curve->type()!=CurveType::Circle || edge.range.length()>=kPi) return {};
            ++arcs;
            continue;
        }
        if (edge.curve->type()!=CurveType::Line) return {};
        const auto &side=body.face(other);
        const auto &plane=static_cast<const Plane &>(*side.surface).frame();
        const auto n=(side.sense ? 1. : -1.)*plane.zDir();
        const double roundoff=16.*std::numeric_limits<double>::epsilon()*
                              (norm(plane.origin())+norm(center)+c.radius());
        if (std::abs(dot(n,plane.origin()-center)-c.radius())>std::min(tol,roundoff)) return {};
        normals.push_back(n);
    }
    if (arcs!=2 || normals.size()!=2 || norm(cross(normals[0],normals[1]))<=angularResolution()) return {};
    const auto bisector=normalized(normals[0]+normals[1]);
    const double cosine=dot(normals[0],bisector);
    const auto chord=normalized(bisector+cosine*slope*pull);
    planes[fillet.index]={chord,dot(chord,center-origin+c.radius()*cosine*bisector)};
    auto out=rebuildDraftHull(body,planes,origin,pull,tol,&history);
    for (auto id : out.fins()) {
        out.fin(id).pcurve.reset();
        out.fin(id).pcurveTolerance=0.;
    }
    std::set<int> assigned;
    const auto angle=std::atan2(norm(cross(normals[0],normals[1])),dot(normals[0],normals[1]));
    restoreCone(out,fillet,center,normals[0],c.radius(),angle,slope,pull,history,assigned);
    validate(out);
    return out;
}

// Su un prisma raccordato il punto di tangenza è il piede dell'asse
// sul piano. Una doppia radice numerica può lasciare sulle due basi
// parametri diversi. Ricava la generatrice dai supporti analitici.
static std::optional<Body> tangentRails(const Body &source, const Vec3 &pull) {
    std::optional<Body> copy;
    for (auto id : source.edges()) {
        const auto &edge=source.edge(id);
        if (!edge.forward.valid() || !edge.backward.valid() || !edge.curve) continue;
        auto arc=source.finFace(edge.forward), side=source.finFace(edge.backward);
        if (source.face(side).surface->type()==SurfaceType::Cylinder) std::swap(arc,side);
        const auto *c=dynamic_cast<const CylindricalSurface *>(source.face(arc).surface.get());
        const auto *p=dynamic_cast<const Plane *>(source.face(side).surface.get());
        if (!c || !p || norm(cross(c->frame().zDir(),pull))>angularResolution()) continue;
        const auto n=p->frame().zDir(), center=c->frame().origin();
        const double r=dot(p->frame().origin()-center,n);
        const double roundoff=16*kMachineEpsilon*(norm(p->frame().origin())+norm(center)+c->radius());
        if (std::abs(dot(n,pull))>angularResolution() ||
            std::abs(std::abs(r)-c->radius())>std::min(roundoff,linearResolution())) continue;
        auto a=source.edgeStart(id), b=source.edgeEnd(id);
        const auto point=[&](VertexId v) {
            return center+r*n+dot(source.vertex(v).point-center,pull)*pull;
        };
        const auto ta=std::max(edge.tolerance,source.vertex(a).tolerance);
        const auto tb=std::max(edge.tolerance,source.vertex(b).tolerance);
        if (std::max(ta,tb)<=linearResolution()) continue;
        const Vec3 u=point(a),v=point(b);
        if (distance(u,v)<=linearResolution() ||
            distance(u,source.vertex(a).point)>std::max(ta,linearResolution()) ||
            distance(v,source.vertex(b).point)>std::max(tb,linearResolution())) continue;
        // La curva esistente deve già appartenere alla generatrice
        // entro la sua precisione. Una curva di rifilo libera resta intatta.
        if (edge.curve->type()!=CurveType::Line && edge.curve->type()!=CurveType::BSpline) continue;
        const auto along=[&](const Vec3 &q) {
            return norm(cross(q-u,pull))<=std::max(edge.tolerance,linearResolution());
        };
        if (const auto *s=dynamic_cast<const BSplineCurve<3> *>(edge.curve.get())) {
            if (!std::all_of(s->poles().begin(),s->poles().end(),along)) continue;
        }
        if (!copy) copy=source;
        auto &body=*copy;
        body.vertex(a).point=u;
        body.vertex(b).point=v;
        auto &rail=body.edge(id);
        rail.curve=std::make_shared<Line<3>>(u,v-u);
        rail.range={0.,distance(u,v)};
        for (auto f : {arc,side}) for (auto l : body.face(f).loops) for (auto fin : body.loopFins(l)) {
            const auto key=body.fin(fin).edge;
            if (key==id) continue;
            auto &e=body.edge(key);
            for (bool end : {false,true}) {
                const auto vertex=end ? body.edgeEnd(key) : body.edgeStart(key);
                if (vertex!=a && vertex!=b) continue;
                auto &t=end ? e.range.hi : e.range.lo;
                const double previous=t;
                const auto pt=body.vertex(vertex).point;
                if (const auto *circle=dynamic_cast<const Circle<3> *>(e.curve.get())) {
                    const auto q=pt-circle->center();
                    double angle=std::atan2(dot(q,circle->yAxis()),dot(q,circle->xAxis()));
                    t=angle+kTwoPi*std::round((t-angle)/kTwoPi);
                } else if (e.curve->type()==CurveType::Line)
                    t+=dot(pt-e.curve->point(t),e.curve->derivative(t));
                else return {};
                if (distance(e.curve->point(previous),pt)>std::max({linearResolution(),e.tolerance,body.vertex(vertex).tolerance})) return {};
                if (distance(e.curve->point(t),pt)>linearResolution() || e.range.length()<=0.) return {};
            }
        }
    }
    return copy;
}

std::optional<Body> profileWalls(const Body &source, const std::set<int> &chosen,
                                 const Vec3 &origin, const Vec3 &extraction, double angle, BodyHistory &changed,
                                 const std::set<int> &converted,bool analytic=false) {
    auto corrected=source.isSheet() ? std::optional<Body>{} : tangentRails(source,extraction);
    const auto &body=corrected ? *corrected : source;
    Vec3 pull=extraction;
    const double slope = std::tan(angle), tol = linearResolution();
    const auto faces = body.faces();
    if (body.isSheet() && faces.size()==1 && body.face(faces.front()).surface->type()==SurfaceType::Plane)
        return planarSheet(body,faces.front(),origin,pull,slope);

    bool tilted=false;
    for (auto f : faces) {
        const auto &s=*body.face(f).surface;
        Vec3 axis;
        if (s.type()==SurfaceType::Extrusion) axis=static_cast<const ExtrusionSurface &>(s).direction();
        else if (s.type()==SurfaceType::Cylinder) axis=static_cast<const CylindricalSurface &>(s).frame().zDir();
        else if (s.type()==SurfaceType::BSpline) {
            const auto hint=splineCapAxis(body,f);
            if (!hint) continue;
            axis=*hint;
        } else continue;
        const double cosine=dot(axis,extraction);
        if (std::abs(cosine)>angularResolution() && norm(cross(axis,extraction))>angularResolution()) {
            tilted=true;
            pull=cosine>0. ? axis : -axis;
        }
        break;
    }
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
                    && !neutralProfile(w,patch,top,origin,pull,extraction,low,high)) return {};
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
        // Su piccoli cerchi lontani dall'origine, sottrarre centro e
        // vertice prima di normalizzare amplifica l'errore di posa.
        // Il piede ortogonale del centro sul piano individua il contatto
        // senza dividere per il raggio. Verificare anche il verso.
        const auto tangentArc=[&](End arc,End side) {
            const auto *c=dynamic_cast<const Circle<3> *>(arc.wall->curve.get());
            const auto &face=body.face(side.wall->face);
            if (!c || face.surface->type()!=SurfaceType::Plane ||
                body.face(arc.wall->face).surface->type()!=SurfaceType::Cylinder ||
                norm(cross(cross(c->xAxis(),c->yAxis()),pull))>angularResolution()) return false;
            const auto &plane=static_cast<const Plane &>(*face.surface);
            const auto n=(face.sense ? 1. : -1.)*plane.frame().zDir();
            const auto p=c->point(parameter(arc));
            const double r=body.face(arc.wall->face).sense ? c->radius() : -c->radius();
            const double roundoff=std::min(tol,16.*std::numeric_limits<double>::epsilon()*
                (norm(c->center())+norm(plane.frame().origin())+c->radius()));
            if (dot(normal(arc),n)<=0. || dot(normal(side),n)<=0. ||
                std::abs(dot(plane.frame().origin()-c->center(),n)-r)>roundoff ||
                distance(p,c->center()+r*n)>tol) return false;
            const auto v=(r>0. ? 1. : -1.)*n;
            const double a=std::atan2(dot(v,c->yAxis()),dot(v,c->xAxis()));
            const double t=a+2*kPi*std::round((parameter(arc)-a)/(2*kPi));
            auto &w=*arc.wall;
            const double rate=(r>0. ? 1. : -1.)*w.slope;
            if (c->radius()-std::max(low*rate,high*rate)>tol || w.knots.size()<2 ||
                (arc.side ? t<=w.knots[w.knots.size()-2] : t>=w.knots[1])) return false;
            // Solo al collasso del raccordo. Correggi il parametro e
            // verifica nuovamente la normale con la precisione ordinaria.
            const auto corrected=w.sign*normalized(cross(c->derivative(t),pull));
            if (distance(corrected,normal(side))>angularResolution()) return false;
            if (arc.side) w.range.hi=w.knots.back()=t;
            else w.range.lo=w.knots.front()=t;
            return true;
        };
        if (distance(normal(ends[0]),normal(ends[1]))>angularResolution() &&
            !tangentArc(ends[0],ends[1]) && !tangentArc(ends[1],ends[0])) continue;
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
    // Il raccordo da sformare puo' essere raggiunto dopo piu' giunti
    // tangenti. Il cilindro provvisorio non deve mai sostituire una
    // faccia che resta fuori dalla selezione propagata.
    for (const auto &w : walls)
        if (converted.count(w.face.index) && w.slope==0.) return {};
    if (tilted) for (auto &wall : walls) {
        wall.tilted=true;
        wall.extraction=extraction;
        wall.origin=origin;
    }
    const auto conic=[&](Wall &w)->const BSplineCurve<3> * {
        if (!w.slope || w.neutralJet || adjacent[&w].size()!=2) return nullptr;
        const auto *c=dynamic_cast<const BSplineCurve<3> *>(w.curve.get());
        if (!c || c->degree()!=2 || c->poleCount()!=3 ||
            c->domain().lo!=w.range.lo || c->domain().hi!=w.range.hi) return nullptr;
        for (auto *side : adjacent[&w])
            if (side->slope!=w.slope || side->curve->type()!=CurveType::Line ||
                body.face(side->face).surface->type()!=SurfaceType::Plane) return nullptr;
        const auto n=w.sign*normalized(cross(c->derivative(w.range.lo),pull));
        return dot(c->poles()[0]-c->poles()[2],n)>tol ? c : nullptr;
    };
    if (!tilted) for (auto &[id,joint] : joints) {
        if (joint.ends.size()!=2) continue;
        for (int i : {0,1}) {
            const auto e=joint.ends[i];
            auto &w=*e.wall;
            const auto *c=conic(w);
            if (!c) continue;
            const int start=e.side ? 2 : 0,end=2-start;
            const auto &p=c->poles();
            const Vec3 a=p[1]-p[start],b=p[end]-p[start];
            const auto n=w.sign*normalized(cross(c->derivative(parameter(e)),pull));
            const double depth=-dot(b,n);
            if (depth<=tol) continue;
            ConicTrim trim{i,a,b,c->weight(start),c->weight(1),c->weight(end),depth,0.};
            trim.limit=trim.distanceToPlane(0.);
            if (std::max(low*w.slope,high*w.slope)<trim.limit) continue;
            w.trimmed[e.side]=true;
            joint.conic=trim;
        }
    }
    std::set<int> rounds;
    if (!tilted && !body.isSheet()) for (auto &w : walls) {
        const auto *c=dynamic_cast<const Circle<3> *>(w.curve.get());
        if (!c || w.slope==0. || w.range.length()>=kPi || adjacent[&w].size()!=2 ||
            body.face(w.face).surface->type()!=SurfaceType::Cylinder) continue;
        const auto mid=w.range.lo+.5*w.range.length();
        if (dot(w.sign*cross(c->derivative(mid),pull),c->point(mid)-c->center())<=0. &&
            c->radius()+std::min(low*w.slope,high*w.slope)>tol) continue;
        if (std::all_of(adjacent[&w].begin(),adjacent[&w].end(),[&](const Wall *neighbor) {
            return neighbor->slope==w.slope && body.face(neighbor->face).surface->type()==SurfaceType::Plane;
        })) rounds.insert(w.face.index);
    }
    // Per le sezioni simmetriche basta il peso centrale. Altrimenti
    // trova il vertice di curvatura nel parametro della curva originale.
    std::map<int,UnequalFold> folds;
    if (analytic && rounds.empty()) return {};
    bool rebuild=analytic;
    if (!tilted && !body.isSheet()) for (auto &w : walls) {
        const auto *c=conic(w);
        if (!c) continue;
        const auto &p=c->poles();
        const auto axis=p[1]-.5*(p[0]+p[2]);
        const double e=.5*distance(p[0],p[2]),b=norm(axis);
        if (e<=tol || b<=tol) continue;
        if (std::abs(dot(axis,p[2]-p[0]))>tol*e ||
            std::abs(c->weight(0)-c->weight(2))>angularResolution()*c->weight(0)) {
            const double offset=std::max(low*w.slope,high*w.slope);
            if (auto fold=unequalFold(*c,w,pull,offset)) folds.emplace(w.face.index,*fold);
            if (!w.apex) continue;
            const auto n=w.sign*normalized(cross(p[2]-p[0],pull));
            const Vec3 n0=w.sign*normalized(cross(c->derivative(w.range.lo),pull));
            const Vec3 n1=w.sign*normalized(cross(c->derivative(w.range.hi),pull));
            const Vec3 tip=p[1]-w.apex*(n0+n1)/(1.+dot(n0,n1));
            w.chordRate=dot(n,p[0]-tip)/w.apex;
            rebuild=true;
            continue;
        }
        const double weight=c->weight(1)/c->weight(0);
        const double cosine=e/std::hypot(b,e);
        const double first=e*e/(b*weight),end=e*e/(b*cosine);
        const double limit=first<end ? end : b/((1.+weight)*(1./cosine-1.));
        const double offset=std::max(low*w.slope,high*w.slope);
        if (offset+tol<std::min(first,limit) || std::abs(first-end)<=tol) continue;
        w.apex=limit;
        w.chordRate=1./cosine-b/limit;
        if (first<end) {
            w.fold=first;
            w.weight=weight;
        }
        rebuild=true;
    }
    for (const auto &w : walls) if (rounds.count(w.face.index)) {
        const auto &circle=static_cast<const Circle<3> &>(*w.curve);
        if (circle.radius()-std::max(low*w.slope,high*w.slope)<=tol) rebuild=true;
    }
    if (!tilted) {
        try {
            if (auto split=splitProfile(body,walls,joints,origin,pull,angle,low,high,rounds,changed)) return split;
        } catch (const std::domain_error &) {
            if (auto joined=joinedContact(body,walls,origin,pull,angle,high-low,changed)) return joined;
            throw;
        }
    }
    for (auto &[id,joint] : joints) joint.prepare(pull,low,high);
    if (!rebuild && !body.isSheet()) for (auto &w : walls) {
        if (body.face(w.face).surface->type()!=SurfaceType::Plane) continue;
        const auto base = body.fin(w.lower).edge;
        auto &a = joints.at(body.edgeStart(base).index), &b = joints.at(body.edgeEnd(base).index);
        for (double h : {low,high}) {
            const double start = a.trim(w,0,h,pull,low), end = b.trim(w,1,h,pull,low);
            if ((end-start)*norm(w.curve->derivative(start))<=tol) rebuild = true;
        }
    }
    // Un anello intero non delimita un semispazio con la sua corda.
    // Se la selezione è già completa, il rifilo dei supporti analitici
    // può terminare i raccordi all'apice conservando gli anelli e la
    // loro storia. Non perdere una propagazione G1 calcolata qui.
    if (rebuild && !analytic && !tilted && converted.empty() &&
        std::all_of(walls.begin(),walls.end(),[&](const Wall &w) {
            const auto type=body.face(w.face).surface->type();
            return (type==SurfaceType::Plane || type==SurfaceType::Cylinder) &&
                   (!w.slope || chosen.count(w.face.index));
        }) && std::any_of(walls.begin(),walls.end(),[&](const Wall &w) {
            const auto edge=body.fin(w.lower).edge;
            return w.curve->type()==CurveType::Circle && body.edgeStart(edge)==body.edgeEnd(edge);
        })) return {};
    Body out = rebuild ? profileHull(body,walls,origin,pull,low,rounds,changed) : body;
    const auto descendant = [&](EntityKind kind,int index) {
        if (!rebuild) return index;
        auto ids = changed.descendants(kind,0,index);
        require(ids.size()==1,"sformo: il cambio di topologia coinvolge un fianco curvo");
        return ids.front();
    };
    std::map<int,int> additions;
    std::set<int> assigned;
    for (auto &w : walls) {
        const auto base = body.fin(w.lower).edge;
        auto &a = joints.at(body.edgeStart(base).index), &b = joints.at(body.edgeEnd(base).index);
        const auto moving = [](const Joint &joint) {
            return std::any_of(joint.ends.begin(),joint.ends.end(),[](End e){return e.wall->slope!=0.;});
        };
        if (rebuild && body.face(w.face).surface->type()==SurfaceType::Plane) continue;
        if (rebuild && rounds.count(w.face.index)) {
            const auto &c=static_cast<const Circle<3> &>(*w.curve);
            restoreCone(out,w.face,c.center()-low*pull,c.xAxis(),c.radius(),w.range.length(),w.slope,pull,changed,assigned);
            continue;
        }
        if (!rebuild && !moving(a) && !moving(b)) continue;
        const bool closedTop=w.apex && w.slope>0. && high*w.slope>=w.apex-tol;
        const bool closedBase=w.apex && w.slope<0. && low*w.slope>=w.apex-tol;
        const double lo=closedBase ? w.apex/w.slope : low,hi=closedTop ? w.apex/w.slope : high;
        if (folds.count(w.face.index)) {
            const auto mapEdge=[&](FinId fin){return EdgeId(descendant(EntityKind::Edge,body.fin(fin).edge.index));};
            const auto start=mapEdge(w.slope>0. ? w.lower : w.upper);
            const auto finish=closedTop || closedBase ? EdgeId{} : mapEdge(w.slope>0. ? w.upper : w.lower);
            const auto child=restoreUnequal(out,FaceId(descendant(EntityKind::Face,w.face.index)),w,
                folds.at(w.face.index),pull,low,high,start,finish,{mapEdge(w.rails[0]),mapEdge(w.rails[1])},assigned);
            additions[child.index]=w.face.index;
            continue;
        }
        auto surface = fitWall(w,a,b,pull,low,hi);
        const bool closed = body.edgeStart(base)==body.edgeEnd(base);
        if (closed) surface = periodicWall(static_cast<const BSplineSurface &>(*surface));
        const FaceId target(descendant(EntityKind::Face,w.face.index));
        auto &face = out.face(target);
        if (rebuild) require(face.loops.size()==1 && out.loopFins(face.loops.front()).size()==(closedTop || closedBase ? 3 : 4),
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
        if (!closedBase) attach(w.lower,surface->vIso(lo),false,{w.range.lo,lo},{w.range.hi,lo});
        if (!closedTop) attach(w.upper,surface->vIso(hi),w.flipTop,{w.range.lo,hi},{w.range.hi,hi});
        if (!closed) for (int i : {0,1}) {
            const auto id = w.rails[i];
            const double u = i ? w.range.hi : w.range.lo;
            const bool flip = height(body.edgeStart(body.fin(id).edge))>low+tol;
            attach(id,surface->uIso(u),flip,{u,lo},{u,hi});
        }
        // Un segmento genera ancora un piano: deve restare selezionabile
        // come supporto di schizzi e piano neutro per le funzioni successive.
        if (body.face(w.face).surface->type()==SurfaceType::Plane) {
            const double mid = w.range.lo + .5*w.range.length();
            const Vec3 tangent = w.curve->derivative(mid);
            Vec3 n = w.sign*normalized(cross(tangent,pull));
            Vec3 p=w.curve->point(mid)-low*pull, x=tangent;
            if (tilted && w.slope!=0.) {
                n=normalized(n-dot(n,extraction)*extraction);
                p-=pull*(dot(p-origin,extraction)/dot(pull,extraction));
                x=cross(extraction,n);
            }
            face.surface = std::make_shared<Plane>(Frame3(p,n+w.slope*extraction,x));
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
    if (rebuild && std::any_of(walls.begin(),walls.end(),[](const Wall &w){return w.fold>0.;})) {
        std::vector<int> parents;
        for (auto face : out.faces()) {
            parents.resize(std::max(parents.size(),std::size_t(face.index+1)),-1);
            parents[face.index]=additions.count(face.index) ? additions.at(face.index) : changed.origins(EntityKind::Face,face.index).at(0).index;
        }
        for (const auto &w : walls) if (w.fold && !folds.count(w.face.index)) {
            const FaceId id(descendant(EntityKind::Face,w.face.index));
            std::optional<double> apex;
            if (std::max(low*w.slope,high*w.slope)>=w.apex-tol) apex=w.apex/w.slope;
            auto split=splitRail(out,id,w.range.lo+.5*w.range.length(),apex,w.fold/w.slope);
            require(bool(split),"sformo: cresta interna non risolta");
            parents.resize(std::max(parents.size(),std::size_t(split->index+1)),-1);
            parents[split->index]=w.face.index;
        }
        changed=draftIncidenceHistory(body,out,parents);
    }
    if (!rebuild && !body.isSheet()) {
        std::set<int> curved;
        for (const auto &w : walls)
            if (w.slope!=0. && body.face(w.face).surface->type()!=SurfaceType::Plane)
                curved.insert(w.face.index);
        try {
            if (auto trimmed=draftWallContact(body,out,curved,pull,changed)) return trimmed;
        } catch (const std::domain_error &) {
            if (auto joined=joinedContact(body,walls,origin,pull,angle,high-low,changed)) return joined;
            throw;
        }
    }
    validate(out);
    return out;
}
} // namespace

std::optional<Body> roundedStock(const Body &body,const std::set<int> &chosen,Vec3 origin,
                                 Vec3 pull,double angle,BodyHistory &history) {
    return profileWalls(body,chosen,origin,pull,angle,history,{},true);
}

std::optional<Body> draftProfile(const Body &body, const std::set<int> &chosen,
                                 const Vec3 &origin, const Vec3 &pull, double angle, BodyHistory *history) {
    BodyHistory changed;
    // Le carte G1 sono selezionabili separatamente. La cucitura si può
    // eliminare solo se l'intero supporto risultante è stato selezionato.
    if (chosen.size()>1 && (!body.isSheet() || chosen.size()==body.faces().size()) &&
        std::all_of(chosen.begin(),chosen.end(),[&](int i){
            return body.face(FaceId(i)).surface->type()==SurfaceType::BSpline;
        })) {
        BodyHistory joined;
        auto atlas=unifyTangentNurbsSupports(body,&joined);
        const bool positionOnly=!atlas || atlas->faces().size()+chosen.size()!=body.faces().size()+1;
        if (positionOnly) atlas=draftPositionAtlas(body,&joined);
        if (atlas) {
            const auto group=joined.descendants(EntityKind::Face,0,*chosen.begin());
            if (group.size()==1 && atlas->faces().size()+chosen.size()==body.faces().size()+1 &&
                std::all_of(chosen.begin(),chosen.end(),[&](int i){
                    return joined.descendants(EntityKind::Face,0,i)==group;
                })) {
                BodyHistory stage;
                // Una giunzione angolosa non autorizza il fit tangente.
                // Usa solo sezioni che riconoscono la rete su tutte le campate.
                std::optional<Body> result;
                if (!positionOnly) result=draftProfile(*atlas,{group.front()},origin,pull,angle,&stage);
                else if (body.isSheet()) result=draftSections(*atlas,origin,pull,angle,stage,true);
                else result=draftCap(*atlas,FaceId(group.front()),origin,pull,angle,&stage);
                if (result) {
                    if (history) *history=transportHistory(stage.operandCount() ? stage : indexHistory(*atlas,*result),{&joined});
                    return result;
                }
            }
        }
    }
    if (!body.isSheet() && chosen.size()==1)
        if (auto result=draftCap(body,FaceId(*chosen.begin()),origin,pull,angle,history)) return result;
    std::set<int> converted;
    std::vector<RoundTip> tips;
    const auto proxy=neutralRounds(body,origin,pull,converted,tips);
    if (!tips.empty()) {
        auto result=draftTips(body,tips,chosen,origin,pull,std::tan(angle),changed);
        if (history) *history=std::move(changed);
        return result;
    }
    std::optional<Body> result;
    if (proxy && !converted.empty() && std::all_of(converted.begin(),converted.end(),[&](int i) {
        return chosen.count(i) && proxy->face(FaceId(i)).surface->type()==SurfaceType::Cylinder;
    })) result=draftContact(*proxy,chosen,origin,pull,angle,&changed,true);
    if (!result) result=profileWalls(proxy ? *proxy : body,chosen,origin,pull,angle,changed,converted);
    if (!result && !proxy) result=tangentHull(body,chosen,origin,pull,std::tan(angle),changed);
    if (result && history && proxy && proxy->edges().size()!=body.edges().size()) {
        // Aprire una punta conserva tutti gli indici esistenti. Il nuovo
        // vertice e il bordo di base derivano dall'apice originale.
        auto links=makeHistory({&body},*proxy);
        for (auto kind : {EntityKind::Face,EntityKind::Edge,EntityKind::Vertex})
            for (int i=0;i<links.operandSize(0,kind);++i)
                links.declareOrigins(kind,i,{{0,kind,i,HistoryRelation::Modified}});
        for (auto key : proxy->edges()) if (key.index>=links.operandSize(0,EntityKind::Edge)) {
            const int tip=proxy->edgeStart(key).index;
            links.declareOrigins(EntityKind::Edge,key.index,{{0,EntityKind::Vertex,tip,HistoryRelation::Generated}});
            links.declareOrigins(EntityKind::Vertex,proxy->edgeEnd(key).index,
                                 {{0,EntityKind::Vertex,tip,HistoryRelation::Modified}});
        }
        *history=changed.operandCount() ? transportHistory(changed,{&links}) : std::move(links);
        return result;
    }
    if (!result && proxy) {
        changed={};
        result=profileWalls(body,chosen,origin,pull,angle,changed,{});
    }
    if (!result && body.isSheet() && body.faces().size()==1)
        result = trimmedSheet(body,body.faces().front(),origin,pull,std::tan(angle));
    if (!result && body.isSheet() && body.faces().size()==1)
        result = draftSections(body,origin,pull,angle,changed);
    if (result && history) *history = changed.operandCount() ? std::move(changed) : indexHistory(body,*result);
    return result;
}
}

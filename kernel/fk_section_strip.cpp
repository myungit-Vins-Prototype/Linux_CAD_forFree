#include "fk_section_strip.h"
#include "fk_cancel.h"
#include "fk_classify_uv.h"
#include "fk_section_comb.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace ForgeCad::Kernel::detail {
namespace {
// F = n · S. Il vettore w=(Fv,-Fu) segue il livello di F in UV.
// T=dS(w), N=Su × Sv, A=d²S(w,w). Per Meusnier k=(N · A)/|T|³.
// Le derivate di w entrano nella derivata di k anche su una NURBS razionale.
struct Field {
    double k,energy;
};

Field curvatureGradient(const BSplineSurface &s,Vec3 n,double u,double v) {
    Vec3 d[16];
    s.evaluate(u,v,3,d);
    const auto &du=d[4],&dv=d[1],&duu=d[8],&duv=d[5],&dvv=d[2];
    const Vec3 N=cross(du,dv);
    const double area=norm(N);
    const double a=dot(n,dv),b=-dot(n,du);
    const Vec3 T=du*a+dv*b,A=duu*(a*a)+duv*(2*a*b)+dvv*(b*b);
    const double speed=norm(T);
    if (!(area>1e-12*norm(du)*norm(dv) && speed>1e-8*area))
        throw std::domain_error("Fascia con sezione tangente o parametrizzazione singolare.");
    const double cube=speed*speed*speed,k=dot(N,A)/cube;
    const auto derivative=[&](int i) {
        const double da=dot(n,d[1+i]),db=-dot(n,d[4+i]);
        const auto dN=cross(d[4+i],dv)+cross(du,d[1+i]);
        const auto dT=du*da+dv*db+d[4+i]*a+d[1+i]*b;
        const auto dA=d[8+i]*(a*a)+d[5+i]*(2*a*b)+d[2+i]*(b*b)
                     +duu*(2*a*da)+duv*(2*(a*db+b*da))+dvv*(2*b*db);
        return (dot(dN,A)+dot(N,dA))/cube-3*k*dot(T,dT)/(speed*speed);
    };
    // Norma intrinseca del gradiente per unità di area parametrica.
    const double energy=squaredNorm(dv*derivative(4)-du*derivative(1))/area;
    if (!std::isfinite(k) || !std::isfinite(energy))
        throw std::domain_error("Variazione di curvatura non valutabile nella fascia.");
    return {k,energy};
}

// Proiezione omogenea della pezza di Bézier sulla normale. Suddividere
// anche i pesi permette di escludere una cella per inviluppo convesso.
struct Cell {
    Interval u,v;
    int nu,nv;
    std::vector<Vec2> net;

    std::pair<Cell,Cell> split(bool alongU) const {
        Cell left=*this,right=*this;
        if (alongU) left.u.hi=right.u.lo=.5*(u.lo+u.hi);
        else left.v.hi=right.v.lo=.5*(v.lo+v.hi);
        const int lines=alongU?nv:nu, count=alongU?nu:nv;
        std::vector<Vec2> work(count);
        for (int line=0;line<lines;++line) {
            const auto idx=[&](int i){return alongU ? i*nv+line : line*nv+i;};
            for (int j=0;j<count;++j) work[j]=net[idx(j)];
            for (int r=1;r<count;++r) {
                for (int j=0;j<count-r;++j) work[j]=.5*(work[j]+work[j+1]);
                left.net[idx(r)]=work[0];
                right.net[idx(count-r-1)]=work[count-r-1];
            }
        }
        return {std::move(left),std::move(right)};
    }
};

struct Integrator {
    const BSplineSurface &s;
    Vec3 normal;
    Interval range;
    StripMetric result{};
    Vec2 station{};
    double best=0;
    int remaining=1000000,hits=0;

    // Peso liscio e positivo fra i due livelli, nullo sui bordi già
    // controllati dai pettini. Evita salti nella quadratura sulle celle tagliate.
    template<size_t N>
    double quadrature(const Cell &c,const double (&points)[N],const double (&weights)[N]) {
        double sum=0;
        for (size_t i=0;i<N;++i) for (size_t j=0;j<N;++j) {
            if (--remaining<0) throw std::domain_error("Fascia troppo complessa. Ridurre la distanza fra i piani.");
            const double u=c.u.lo+c.u.length()*(1+points[i])*.5;
            const double v=c.v.lo+c.v.length()*(1+points[j])*.5;
            const double t=(dot(s.point(u,v),normal)-range.lo)/range.length();
            if (!(t>0 && t<1)) continue;
            ++hits;
            const auto f=curvatureGradient(s,normal,u,v);
            result.peak=std::max(result.peak,std::abs(f.k));
            const double w=4*t*(1-t);
            if (w>best) {best=w;station=Vec2{u,v};}
            sum+=weights[i]*weights[j]*w*w*f.energy;
        }
        return .25*c.u.length()*c.v.length()*sum;
    }

    void visit(const Cell &c,int depth,int steps=0) {
        cancellationPoint();
        double lo=1e300,hi=-1e300,du=0,dv=0;
        const auto value=[](Vec2 x){return x.x()/x.y();};
        for (int i=0;i<c.nu;++i) for (int j=0;j<c.nv;++j) {
            const int k=i*c.nv+j;
            const double h=value(c.net[k]);
            lo=std::min(lo,h);
            hi=std::max(hi,h);
            if (i) du=std::max(du,std::abs(h-value(c.net[k-c.nv]))*(c.nu-1));
            if (j) dv=std::max(dv,std::abs(h-value(c.net[k-1]))*(c.nv-1));
        }
        if (hi<=range.lo || lo>=range.hi) return;
        const auto refine=[&](bool alongU,int nextSteps=0) {
            auto children=c.split(alongU);
            visit(children.first,depth+1,nextSteps);
            visit(children.second,depth+1,nextSteps);
        };
        // Isola anche una fascia stretta che non contiene nessun nodo
        // della quadratura iniziale.
        if (hi-lo>range.length()) {
            if (depth>=20) throw std::domain_error("Fascia troppo stretta per la quadratura.");
            refine(du>=dv);
            return;
        }
        constexpr double x3[]={-.7745966692414834,0,.7745966692414834};
        constexpr double w3[]={5./9,8./9,5./9};
        constexpr double x5[]={-.906179845938664,-.5384693101056831,0,.5384693101056831,.906179845938664};
        constexpr double w5[]={.2369268850561891,.4786286704993665,.5688888888888889,.4786286704993665,.2369268850561891};
        hits=0;
        const double coarse=quadrature(c,x3,w3),fine=quadrature(c,x5,w5);
        if (!hits) {
            // L'inviluppo può toccare la fascia solo in un angolo.
            // Non registrare celle senza stazioni come energia nulla.
            if (depth<10) refine(du>=dv);
            return;
        }
        // Il ritaglio di una fascia stretta non esaurisce i passi per
        // integrare la curvatura nella direzione lungo le sezioni.
        if (steps<7 && std::abs(fine-coarse)>.005*std::max(fine,coarse)) {
            const bool cut=lo<range.lo || hi>range.hi;
            refine(cut ? du>=dv : steps%2==0,steps+1);
            return;
        }
        result.energy+=fine;
        ++result.cells;
    }
};
} // namespace

SectionStrip::SectionStrip(const Body &sheet,const BSplineSurface &s,const std::vector<bool> &fixed,
                           FairingPlane first,FairingPlane last,double tolerance)
    : SectionStrip(movableSpans(sheet,s,fixed,tolerance),first,last) {}

SectionStrip::SectionStrip(const std::vector<SectionSpan> &spans,FairingPlane first,FairingPlane last)
    : normal(sectionNormal(first)),range{std::min(first.coordinate,last.coordinate),std::max(first.coordinate,last.coordinate)},
      active(spans) {
    if (!first.parallel(last) || !last.valid() || !(range.length()>linearResolution()))
        throw std::domain_error("Scegliere due piani paralleli distinti per la fascia.");
}

std::vector<SectionSpan> movableSpans(const Body &sheet,const BSplineSurface &s,
                                       const std::vector<bool> &fixed,double tolerance) {
    std::vector<SectionSpan> active;
    const auto &u=s.uKnots(),&v=s.vKnots();
    FaceParameterClassifier inside(sheet,sheet.faces().front(),tolerance);
    size_t index=0;
    // protectTrims ha già congelato i supporti attraversati da un rifilo.
    // Una campata ancora mobile non può attraversare un foro.
    for (int i=s.uDegree();i<s.uPoleCount();++i) if (u[i]<u[i+1]) {
        cancellationPoint();
        for (int j=s.vDegree();j<s.vPoleCount();++j) if (v[j]<v[j+1]) {
            bool free=false;
            for (int k=i-s.uDegree();k<=i && !free;++k)
                for (int l=j-s.vDegree();l<=j;++l)
                    if (!fixed[k*s.vPoleCount()+l]) {free=true;break;}
            if (free && inside.classify({.5*(u[i]+u[i+1]),.5*(v[j]+v[j+1])})==PointLocation::Inside)
                active.push_back({i,j,index});
            ++index;
        }
    }
    return active;
}

StripMetric SectionStrip::measure(const BSplineSurface &s,std::vector<Vec2> *stations) const {
    if (active.empty()) return {};
    const auto patches=s.cachedBezierPatches();
    Integrator integral{s,normal,range};
    for (auto index:active) {
        cancellationPoint();
        const auto &patch=patches->at(index.patch);
        Cell cell{patch.uDomain(),patch.vDomain(),patch.uPoleCount(),patch.vPoleCount(),{}};
        cell.net.reserve(cell.nu*cell.nv);
        for (int i=0;i<cell.nu;++i) for (int j=0;j<cell.nv;++j) {
            const double w=patch.weight(i,j);
            cell.net.push_back({dot(patch.pole(i,j),normal)*w,w});
        }
        integral.best=0;
        integral.visit(cell,0);
        if (stations && integral.best>0) stations->push_back(integral.station);
    }
    if (!std::isfinite(integral.result.energy))
        throw std::domain_error("Integrale di curvatura non finito.");
    return integral.result;
}
} // namespace ForgeCad::Kernel::detail

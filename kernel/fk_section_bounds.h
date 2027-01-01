#pragma once
#include "fk_section_peak.h"
#include "fk_cancel.h"
#include "fk_surface_bound_math.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace ForgeCad::Kernel::detail::section_bounds {
using surface_bounds::I;
using surface_bounds::outward;
using surface_bounds::whole;
using Point=std::array<I,3>;
using H=std::array<I,4>;
struct Unresolved {};

// Un piano può coincidere esattamente con una linea di nodo o di
// bisezione. Conservare le operazioni esatte consente di provare
// l'intersezione anche quando nessun vertice è dall'altro lato.
inline I difference(I a,I b) {
    if (a.lo==a.hi && b.lo==b.hi) return surface_bounds::pointSum(a.lo,-b.lo);
    return a-b;
}
inline I halfSum(I a,I b) {
    if (a.lo==a.hi && b.lo==b.hi) {
        const double x=.5*a.lo,y=.5*b.lo;
        if (x+x==a.lo && y+y==b.lo) return surface_bounds::pointSum(x,y);
    }
    return I(.5)*(a+b);
}
inline double magnitude(I x) { return std::max(std::abs(x.lo),std::abs(x.hi)); }
inline bool zeroIn(I x) { return x.lo<=0 && x.hi>=0; }
inline double minimum(I x) { return zeroIn(x)?0:std::min(std::abs(x.lo),std::abs(x.hi)); }
inline I square(I x) {
    auto t=x*x;
    if (zeroIn(x)) t.lo=0;
    return t;
}
inline I length(Point a) {
    const auto q=square(a[0])+square(a[1])+square(a[2]);
    if (!finite(q) || q.lo<=0) return whole();
    return outward(std::sqrt(q.lo),std::sqrt(q.hi));
}
inline I inner(Point a,Point b) {
    return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
}
inline Point wedge(Point a,Point b) {
    return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};
}
inline Point add(Point a,Point b) {
    for (int i=0;i<3;++i) a[i]=a[i]+b[i];
    return a;
}
inline Point mul(Point a,I b) {
    for (auto &x:a) x=x*b;
    return a;
}
inline Point point(Vec3 x) { return {I(x.x()),I(x.y()),I(x.z())}; }
inline Point control(const BSplineSurface &s,int i,int j,int depth=0) {
    if (depth>32) throw Unresolved{};
    if (!s.basis()) return point(s.pole(i,j));
    const auto p=control(*s.basis(),i,j,depth+1);
    const auto &m=s.placement();
    Point result=point(m.translationPart());
    for (int a=0;a<3;++a) for (int b=0;b<3;++b)
        result[a]=result[a]+I(m.matrix(a,b))*p[b];
    return result;
}

// Coordinate omogenee riferite a un polo locale. Le differenze si
// calcolano una sola volta, prima delle suddivisioni, per non amplificare
// gli arrotondamenti dividendo per la larghezza di una microcella.
// Le differenze di una rampa affine possono essere esatte. Tenerle
// puntuali conserva anche gli zeri imposti dalle file bloccate.
inline I scaledDifference(int degree,I a,I b) {
    I d=difference(a,b);
    if (d.lo==d.hi) {
        const double t=degree*d.lo;
        if (std::isfinite(t) && std::fma(double(degree),d.lo,-t)==0) return I(t);
    }
    return I(degree)*d;
}

struct Net {
    int rows=0,cols=0;
    std::vector<H> p;
    Net()=default;
    Net(int m,int n):rows(m),cols(n),p(m*n) {}
    H &at(int i,int j) { return p[i*cols+j]; }
    const H &at(int i,int j) const { return p[i*cols+j]; }
    H hull() const {
        H r=p.front();
        for (const auto &h:p) for (int k=0;k<4;++k) {
            r[k].lo=std::min(r[k].lo,h[k].lo);
            r[k].hi=std::max(r[k].hi,h[k].hi);
        }
        return r;
    }
    Net derivative(bool u) const {
        int degree=(u?rows:cols)-1;
        if (!degree) return Net(1,1);
        Net r(rows-u,cols-!u);
        for (int i=0;i<r.rows;++i) for (int j=0;j<r.cols;++j) {
            for (int k=0;k<4;++k) r.at(i,j)[k]=scaledDifference(degree,at(i+u,j+!u)[k],at(i,j)[k]);
        }
        return r;
    }
    void halve(bool u,Net &left,Net &right) const {
        left=right=*this;
        const int n=u?rows:cols, count=u?cols:rows;
        for (int i=0;i<count;++i) {
            auto idx=[&](int j){return u?j*cols+i:i*cols+j;};
            for (int r=1;r<n;++r) {
                for (int j=0;j<n-r;++j) {
                    auto &a=right.p[idx(j)];
                    const auto &b=right.p[idx(j+1)];
                    for (int k=0;k<4;++k) a[k]=halfSum(a[k],b[k]);
                }
                left.p[idx(r)]=right.p[idx(0)];
            }
        }
    }

    // Forma polare di de Boor ai due nodi. La conversione usuale in
    // Bézier, già arrotondata, non basta per racchiudere il massimo.
    void extract(bool u,const std::vector<double> &knots,int span) {
        const int degree=(u?rows:cols)-1;
        const double a=knots[span],b=knots[span+1];
        if (knots[span-degree+1]==a && knots[span+degree]==b) return;
        std::vector<H> work(degree+1);
        for (int i=0;i<(u?cols:rows);++i) {
            auto idx=[&](int j){return u?j*cols+i:i*cols+j;};
            for (int j=0;j<=degree;++j) work[j]=p[idx(j)];
            // Ogni polo usa la stessa riga iniziale.
            const auto initial=work;
            for (int pole=0;pole<=degree;++pole) {
                work=initial;
                for (int r=1;r<=degree;++r) {
                    const double t=r<=degree-pole?a:b;
                    for (int j=degree;j>=r;--j) {
                        const double lo=knots[span-degree+j],hi=knots[span+j-r+1];
                        if (t==hi) continue;
                        if (t==lo) {work[j]=work[j-1];continue;}
                        if (surface_bounds::exact(halfSum(I(lo),I(hi)),t)) {
                            for (int k=0;k<4;++k) work[j][k]=halfSum(work[j-1][k],work[j][k]);
                            continue;
                        }
                        const auto alpha=(I(t)-I(lo))/(I(hi)-I(lo));
                        for (int k=0;k<4;++k) work[j][k]=(I(1)-alpha)*work[j-1][k]+alpha*work[j][k];
                    }
                }
                p[idx(pole)]=work.back();
            }
        }
    }
};

enum {P,U,V,UU,UV,VV,UUU,UUV,UVV,VVV,Count};
struct Cell {
    std::array<Net,Count> net;
    double width=1,height=1;
    unsigned sides=15;
    void derive() {
        net[U]=net[P].derivative(true);
        net[V]=net[P].derivative(false);
        net[UU]=net[U].derivative(true);
        net[UV]=net[U].derivative(false);
        net[VV]=net[V].derivative(false);
        net[UUU]=net[UU].derivative(true);
        net[UUV]=net[UU].derivative(false);
        net[UVV]=net[UV].derivative(false);
        net[VVV]=net[VV].derivative(false);
    }
    void split(bool u,Cell &left,Cell &right) const {
        left.width=right.width=u?.5*width:width;
        left.height=right.height=u?height:.5*height;
        left.sides=sides & ~(u?2u:8u);
        right.sides=sides & ~(u?1u:4u);
        for (int i=0;i<Count;++i) net[i].halve(u,left.net[i],right.net[i]);
    }
};

struct Values {
    I k=whole(),ku=whole(),kv=whole(),f{},fu{},fv{};
};

// S = X/W. Derivazione del prodotto X = S W fino al terzo ordine.
// Tutti gli intervalli si riferiscono alla singola campata normalizzata.
inline Values evaluate(const Cell &c,const Point &n,int corner=-1) {
    std::array<I,Count> w;
    std::array<Point,Count> d;
    const int count=corner<0?Count:UUU;
    for (int i=0;i<count;++i) {
        const auto &net=c.net[i];
        const auto x=corner<0?net.hull():net.at(corner&1?net.rows-1:0,corner&2?net.cols-1:0);
        w[i]=x[3];
        d[i]={x[0],x[1],x[2]};
    }
    const auto inv=I(1)/w[P];
    for (int i=P;i<count;++i) {
        const auto subtract=[&](int a,int b,int times=1) {
            d[i]=add(d[i],mul(d[a],I(-times)*w[b]));
        };
        if (i) subtract(P,i);
        switch (i) {
        case UU: subtract(U,U,2);break;
        case UV: subtract(U,V);subtract(V,U);break;
        case VV: subtract(V,V,2);break;
        case UUU: subtract(U,UU,3);subtract(UU,U,3);break;
        case UUV: subtract(U,UV,2);subtract(V,UU);subtract(UU,V);subtract(UV,U,2);break;
        case UVV: subtract(V,UV,2);subtract(U,VV);subtract(VV,U);subtract(UV,V,2);break;
        case VVV: subtract(V,VV,3);subtract(VV,V,3);break;
        }
        d[i]=mul(d[i],inv);
    }
    Values r;
    r.f=inner(n,d[P]);r.fu=inner(n,d[U]);r.fv=inner(n,d[V]);
    const auto N=wedge(d[U],d[V]);
    const I a=r.fv,b=I(0)-r.fu;
    const auto T=add(mul(d[U],a),mul(d[V],b));
    const I speed=length(T),scale=length(n)/(speed*speed*speed);
    if (!finite(scale)) return r;
    const auto A=add(add(mul(d[UU],square(a)),mul(d[UV],I(2)*a*b)),mul(d[VV],square(b)));
    r.k=inner(N,A)*scale;
    if (corner>=0) return r;
    // Stessa formula di curvatureGradient, con velocità separata da zero.
    const auto derivative=[&](int u,int v,int uu,int uv,int vv) {
        const auto da=inner(n,d[v]),db=I(0)-inner(n,d[u]);
        const auto dn=add(wedge(d[u],d[V]),wedge(d[U],d[v]));
        const auto dt=add(add(mul(d[U],da),mul(d[V],db)),add(mul(d[u],a),mul(d[v],b)));
        auto g=add(add(mul(d[uu],square(a)),mul(d[uv],I(2)*a*b)),mul(d[vv],square(b)));
        g=add(g,add(add(mul(d[UU],I(2)*a*da),mul(d[UV],I(2)*(da*b+a*db))),mul(d[VV],I(2)*b*db)));
        return (inner(dn,A)+inner(N,g))*scale-I(3)*r.k*inner(T,dt)/square(speed);
    };
    r.ku=derivative(UU,UV,UUU,UUV,UVV);
    r.kv=derivative(UV,VV,UUV,UVV,VVV);
    return r;
}

inline I intersect(I a,I b) {
    return {std::max(a.lo,b.lo),std::min(a.hi,b.hi)};
}
inline bool disjoint(I a,I b) {return a.hi<b.lo || b.hi<a.lo;}

inline bool samePole(Vec3 a,Vec3 b) {
    return a.x()==b.x() && a.y()==b.y() && a.z()==b.z();
}

// Estrazione comune ai massimi e agli zeri. Traslazione locale del
// piano e dei poli identica per i due controlli.
inline bool loadSpan(const BSplineSurface &s,SectionSpan span,const Point &n,Interval range,
                     Cell &cell,I &low,I &high,unsigned &shared,const BSplineSurface *original=nullptr) {
    const int p=s.uDegree(),q=s.vDegree();
    const int a=span.u-p,b=span.v-q;
    if (a<0 || b<0 || span.u>=s.uPoleCount() || span.v>=s.vPoleCount()) throw Unresolved{};
    const auto o=point(s.pole(a,b));
    low=difference(I(range.lo),inner(n,o));
    high=difference(I(range.hi),inner(n,o));

    Net &h=cell.net[P];
    h=Net(p+1,q+1);
    bool below=true,above=true;
    shared=15;
    for (int i=0;i<=p;++i) for (int j=0;j<=q;++j) {
        const auto pole=control(s,a+i,b+j);
        const auto w=I(s.weight(a+i,b+j));
        if (!finite(w) || w.lo<=0) throw Unresolved{};
        const Point r{difference(pole[0],o[0]),difference(pole[1],o[1]),difference(pole[2],o[2])};
        const auto f=inner(r,n);
        below=below && f.hi<low.lo;
        above=above && f.lo>high.hi;
        h.at(i,j)={r[0]*w,r[1]*w,r[2]*w,w};
        if (original && (original->basis() || s.basis() ||
            original->weight(a+i,b+j)!=w.lo || !samePole(s.pole(a+i,b+j),original->pole(a+i,b+j)))) {
            if (i<3) shared&=~1u;
            if (i>p-3) shared&=~2u;
            if (j<3) shared&=~4u;
            if (j>q-3) shared&=~8u;
        }
    }
    if (below || above) return false;
    const auto &u=s.uKnots(),&v=s.vKnots();
    // Un lato con molteplicità piena e prime tre file
    // invariate ha lo stesso 2-jet, quindi lo stesso |k|.
    if (u[a+1]!=u[span.u]) shared&=~1u;
    if (u[span.u+p]!=u[span.u+1]) shared&=~2u;
    if (v[b+1]!=v[span.v]) shared&=~4u;
    if (v[span.v+q]!=v[span.v+1]) shared&=~8u;
    if (!original) shared=0;
    h.extract(true,u,span.u);
    h.extract(false,v,span.v);
    if (!s.isRational()) for (auto &x:h.p) x[3]=I(1);
    cell.derive();
    return true;
}
} // namespace ForgeCad::Kernel::detail::section_bounds

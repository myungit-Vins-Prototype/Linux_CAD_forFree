#include "fk_section_peak.h"
#include "fk_cancel.h"
#include "fk_surface_bound_math.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace ForgeCad::Kernel::detail {
namespace {
using surface_bounds::I;
using surface_bounds::outward;
using surface_bounds::whole;
using Point=std::array<I,3>;
using H=std::array<I,4>;
struct Unresolved {};

// Un piano può coincidere esattamente con una linea di nodo o di
// bisezione. Conservare le operazioni esatte consente di provare
// l'intersezione anche quando nessun vertice è dall'altro lato.
I difference(I a,I b) {
    if (a.lo==a.hi && b.lo==b.hi) return surface_bounds::pointSum(a.lo,-b.lo);
    return a-b;
}
I halfSum(I a,I b) {
    if (a.lo==a.hi && b.lo==b.hi) {
        const double x=.5*a.lo,y=.5*b.lo;
        if (x+x==a.lo && y+y==b.lo) return surface_bounds::pointSum(x,y);
    }
    return I(.5)*(a+b);
}
double magnitude(I x) { return std::max(std::abs(x.lo),std::abs(x.hi)); }
bool zeroIn(I x) { return x.lo<=0 && x.hi>=0; }
double minimum(I x) { return zeroIn(x)?0:std::min(std::abs(x.lo),std::abs(x.hi)); }
I square(I x) {
    auto t=x*x;
    if (zeroIn(x)) t.lo=0;
    return t;
}
I length(Point a) {
    const auto q=square(a[0])+square(a[1])+square(a[2]);
    if (!finite(q) || q.lo<=0) return whole();
    return outward(std::sqrt(q.lo),std::sqrt(q.hi));
}
I inner(Point a,Point b) {
    return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
}
Point wedge(Point a,Point b) {
    return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};
}
Point add(Point a,Point b) {
    for (int i=0;i<3;++i) a[i]=a[i]+b[i];
    return a;
}
Point mul(Point a,I b) {
    for (auto &x:a) x=x*b;
    return a;
}
Point point(Vec3 x) { return {I(x.x()),I(x.y()),I(x.z())}; }
Point control(const BSplineSurface &s,int i,int j,int depth=0) {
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
            for (int k=0;k<4;++k) r.at(i,j)[k]=I(degree)*(at(i+u,j+!u)[k]-at(i,j)[k]);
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
Values evaluate(const Cell &c,const Point &n,int corner=-1) {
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

I intersect(I a,I b) {
    return {std::max(a.lo,b.lo),std::min(a.hi,b.hi)};
}
bool disjoint(I a,I b) {return a.hi<b.lo || b.hi<a.lo;}

bool samePole(Vec3 a,Vec3 b) {
    return a.x()==b.x() && a.y()==b.y() && a.z()==b.z();
}
struct Search {
    Point n;
    I range,low,high;
    double threshold;
    PeakBounds result{};
    unsigned shared=0;
    int budget=24000;
    bool witnessed=false;

    // Teorema del valor medio applicato a k - lambda F. Il termine
    // lambda (F - F0) è vincolato dal taglio, anche su celle inclinate.
    I enclosure(const Values &r,const Values &origin,I u,I v,I level) const {
        I value=intersect(r.k,origin.k+r.ku*u+r.kv*v);
        const auto tighten=[&](I dk,I df) {
            if (zeroIn(df)) return;
            const double lambda=(dk.lo+dk.hi)/(df.lo+df.hi);
            if (!std::isfinite(lambda)) return;
            const I l(lambda);
            value=intersect(value,origin.k+(r.ku-l*r.fu)*u+(r.kv-l*r.fv)*v+l*(level-origin.f));
        };
        tighten(r.ku,r.fu);
        tighten(r.kv,r.fv);
        return value;
    }
    void witness(I k) {
        if (!finite(k)) return;
        witnessed=true;
        result.lower=std::max(result.lower,minimum(k));
    }
    void visit(const Cell &c,int depth) {
        cancellationPoint();
        if (--budget<0 || depth>48) throw Unresolved{};
        // La proiezione della pezza razionale è compresa fra le
        // proiezioni dei poli. Applicare questo filtro anche ai figli
        // evita la perdita di correlazione fra numeratore e peso.
        I projection{surface_bounds::infinity,-surface_bounds::infinity};
        for (const auto &h:c.net[P].p) {
            const I f=inner(n,{h[0],h[1],h[2]})/h[3];
            projection.lo=std::min(projection.lo,f.lo);
            projection.hi=std::max(projection.hi,f.hi);
        }
        if (disjoint(projection,range)) return;
        auto r=evaluate(c,n);
        r.f=intersect(r.f,projection);
        if (disjoint(r.f,range)) return;
        const auto clip=intersect(r.f,range);
        bool across=c.width>=c.height;
        if (finite(r.k) && finite(r.ku) && finite(r.kv)) {
            if (witnessed && magnitude(r.k)<=result.lower && (!result.nonIncreasing || magnitude(r.k)<=threshold)) return;
            // Solo i lati della campata originaria possono essere
            // frontiere. All'interno un massimo richiede grad k=0
            // oppure derivata nulla lungo un livello estremo di F.
            const bool cut=r.f.lo<=low.hi || r.f.hi>=high.lo;
            const bool critical=(zeroIn(r.ku) && zeroIn(r.kv)) ||
                (cut && zeroIn(r.ku*r.fv-r.kv*r.fu));
            const bool movable=critical || (c.sides & ~shared);
            if (!critical && !c.sides) return;
            I k=r.k;
            std::array<Values,4> corners;
            for (int i=0;i<4;++i) {
                auto &q=corners[i];
                q=evaluate(c,n,i);
                if (q.f.lo>=low.hi && q.f.hi<=high.lo) witness(q.k);
                const I u=i&1?I(-c.width,0):I(0,c.width);
                const I v=i&2?I(-c.height,0):I(0,c.height);
                k=intersect(k,enclosure(r,q,u,v,clip));
                // Se due vertici racchiudono una quota, il lato la
                // attraversa. Il minorante non usa punti proiettati.
                for (int axis:{1,2}) if (i&axis) {
                    const auto f=corners[i-axis].f;
                    const I bracket{std::min(f.hi,q.f.hi),std::max(f.lo,q.f.lo)};
                    if (!finite(bracket) || disjoint(bracket,range)) continue;
                    for (auto h:{low,high})
                        if (bracket.lo<=h.lo && bracket.hi>=h.hi)
                            witness(enclosure(r,q,axis==1?u:I(0),axis==2?v:I(0),h));
                }
            }
            if (k.lo>k.hi) return; // il livello non interseca la cella
            if (!finite(k)) throw Unresolved{};
            const double upper=magnitude(k);
            // La risoluzione limita il costo della misura. Non entra
            // nel confronto fra minorante vecchio e maggiorante nuovo.
            // Se i due intervalli si sovrappongono, distinguere anche
            // il caso di un massimo fissato sul bordo dal vincolo G3.
            const bool undecided=result.nonIncreasing && movable && upper>threshold;
            if ((!undecided || depth>=39) && upper<=result.lower+std::max(1.e-10,result.lower*1.e-5)) {
                result.upper=std::max(result.upper,upper);
                if (movable && upper>threshold) result.nonIncreasing=false;
                return;
            }
            const double u=magnitude(r.ku)*c.width,v=magnitude(r.kv)*c.height;
            if (u+v>0) across=u>=v;
            if (cut && !witnessed) across=magnitude(r.fu)*c.width>=magnitude(r.fv)*c.height;
            // Su una pezza razionale le dipendenze fra coordinate
            // possono gonfiare la derivata in una sola direzione.
            if (cut && c.height>8*c.width && magnitude(r.fv)*c.height>magnitude(r.fu)*c.width) across=false;
            if (cut && c.width>8*c.height && magnitude(r.fu)*c.width>magnitude(r.fv)*c.height) across=true;
        }
        Cell left,right;
        c.split(across,left,right);
        visit(left,depth+1);
        visit(right,depth+1);
    }
};
} // namespace

std::vector<SectionSpan> supportSpans(const BSplineSurface &s) {
    std::vector<SectionSpan> spans;
    const auto &u=s.uKnots(),&v=s.vKnots();
    for (int i=s.uDegree();i<s.uPoleCount();++i) if (u[i]<u[i+1]) {
        cancellationPoint();
        for (int j=s.vDegree();j<s.vPoleCount();++j) if (v[j]<v[j+1]) {
            if (spans.size()>=500000) return {};
            spans.push_back({i,j,spans.size()});
        }
    }
    return spans;
}

PeakBounds sectionPeak(const BSplineSurface &s,const std::vector<SectionSpan> &spans,
                       Vec3 normal,Interval range,const BSplineSurface *original,double previousLower) {
    const int p=s.uDegree(),q=s.vDegree();
    if (p>32 || q>32 || !range.isFinite() || range.lo>range.hi || !isFinite(normal)) return {};
    if (original && (original->uDegree()!=p || original->vDegree()!=q ||
        original->uKnots()!=s.uKnots() || original->vKnots()!=s.vKnots())) return {};
    Search search{point(normal),{},{},{},previousLower};
    search.result.nonIncreasing=original!=nullptr;
    try {
        for (const auto &span:spans) {
            cancellationPoint();
            const int a=span.u-p,b=span.v-q;
            if (a<0 || b<0 || span.u>=s.uPoleCount() || span.v>=s.vPoleCount()) return {};
            const auto o=point(s.pole(a,b));
            search.low=difference(I(range.lo),inner(search.n,o));
            search.high=difference(I(range.hi),inner(search.n,o));
            search.range={search.low.lo,search.high.hi};
            Cell cell;
            Net &h=cell.net[P];
            h=Net(p+1,q+1);
            bool below=true,above=true;
            unsigned shared=15;
            for (int i=0;i<=p;++i) for (int j=0;j<=q;++j) {
                const auto pole=control(s,a+i,b+j);
                const auto w=I(s.weight(a+i,b+j));
                if (!finite(w) || w.lo<=0) throw Unresolved{};
                const Point r{difference(pole[0],o[0]),difference(pole[1],o[1]),difference(pole[2],o[2])};
                const auto f=inner(r,search.n);
                below=below && f.hi<search.range.lo;
                above=above && f.lo>search.range.hi;
                h.at(i,j)={r[0]*w,r[1]*w,r[2]*w,w};
                if (original && (original->basis() || s.basis() ||
                    original->weight(a+i,b+j)!=w.lo || !samePole(s.pole(a+i,b+j),original->pole(a+i,b+j)))) {
                    if (i<3) shared&=~1u;
                    if (i>p-3) shared&=~2u;
                    if (j<3) shared&=~4u;
                    if (j>q-3) shared&=~8u;
                }
            }
            if (below || above) continue;
            const auto &u=s.uKnots(),&v=s.vKnots();
            // Un lato con molteplicità piena e prime tre file
            // invariate ha lo stesso 2-jet, quindi lo stesso |k|.
            if (u[a+1]!=u[span.u]) shared&=~1u;
            if (u[span.u+p]!=u[span.u+1]) shared&=~2u;
            if (v[b+1]!=v[span.v]) shared&=~4u;
            if (v[span.v+q]!=v[span.v+1]) shared&=~8u;
            search.shared=original?shared:0;
            h.extract(true,u,span.u);
            h.extract(false,v,span.v);
            if (!s.isRational()) for (auto &x:h.p) x[3]=I(1);
            cell.derive();
            search.visit(cell,0);
        }
    } catch (const Unresolved &) {return {};}
    auto &result=search.result;
    result.upper=std::max(result.upper,result.lower);
    result.complete=search.witnessed;
    if (!result.complete) result.nonIncreasing=false;
    return result;
}
} // namespace ForgeCad::Kernel::detail

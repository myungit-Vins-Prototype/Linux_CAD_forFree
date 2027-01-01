#include "fk_section_bounds.h"

namespace ForgeCad::Kernel::detail {
namespace {
using namespace section_bounds;
struct Rect {
    I u{0,1},v{0,1};
};
double mid(I x) {return .5*x.lo+.5*x.hi;}
double size(I x) {return x.hi-x.lo;}
bool inside(I x,I y) {return y.lo<x.lo && x.hi<y.hi;}
bool contains(Rect box,Rect x) {return inside(x.u,box.u) && inside(x.v,box.v);}
bool apart(Rect a,Rect b) {return disjoint(a.u,b.u) || disjoint(a.v,b.v);}
I quotient(I x,I y) {
    return y.hi<0 ? (I(0)-x)/I(-y.hi,-y.lo) : x/y;
}

// Restrizione della rete originale a una finestra intorno al possibile
// zero. La finestra puo' attraversare i lati artificiali della bisezione.
void restrictNet(Net &a,bool u,I range) {
    if (range.lo==0 && range.hi==1) return;
    const int m=u?a.rows:a.cols,n=u?a.cols:a.rows;
    if (m==1) return;
    std::vector<H> row(m);
    for (int i=0;i<n;++i) {
        auto at=[&](int j)->H &{return u?a.at(j,i):a.at(i,j);};
        const auto cut=[&](I t,bool left) {
            for (int j=0;j<m;++j) row[j]=at(j);
            for (int r=1;r<m;++r) {
                for (int j=0;j<m-r;++j)
                    for (int k=0;k<4;++k) row[j][k]=(I(1)-t)*row[j][k]+t*row[j+1][k];
                if (left) at(r)=row[0];
                else at(m-1-r)=row[m-1-r];
            }
        };
        if (range.hi<1) cut(I(range.hi),true);
        if (range.lo>0) cut(I(range.lo)/I(range.hi),false);
    }
}
Cell restrictCell(Cell c,Rect box) {
    for (auto &net:c.net) {
        restrictNet(net,true,box.u);
        restrictNet(net,false,box.v);
    }
    return c;
}

// Newton per intervalli sulle due equazioni F=d e k=0. Si usano le
// derivate rispetto alla campata originaria. Il determinante non nullo
// prova la trasversalita', ossia un cambio di segno lungo il taglio.
Rect newton(const Values &r,const Values &origin,I level,Rect box) {
    const auto det=r.fu*r.kv-r.fv*r.ku;
    if (zeroIn(det) || !finite(det)) return {whole(),whole()};
    const auto delta=level-origin.f;
    return {I(box.u.lo)+quotient(delta*r.kv+r.fv*origin.k,det),
            I(box.v.lo)-quotient(delta*r.ku+r.fu*origin.k,det)};
}
struct Root {
    Rect domain,enclosure;
};

// Sul bordo di una superficie polinomiale le seconde derivate possono
// annullarsi tutte per le file protette. Se contengono lo stesso fattore
// t (o 1-t), questo è positivo all'interno. Dividiamo in base Bernstein
// solo per escludere zeri interni, mai sui lati artificiali o condivisi.
bool fixedEdgeSign(const Cell &cell,const Point &n,unsigned sides) {
    if (!sides || !surface_bounds::exact(cell.net[P].hull()[3],1)) return false;
    for (unsigned side:{1u,2u,4u,8u}) if (sides & side) {
        const bool u=side<=2,high=side==2 || side==8;
        auto at=[&](Net &g,int i,int j)->H & {
            if (high) i=(u?g.rows:g.cols)-1-i;
            return u?g.at(i,j):g.at(j,i);
        };
        Cell c=cell;
        bool divided=false;
        for (;;) {
            bool all=true;
            for (int d:{UU,UV,VV}) {
                auto &g=c.net[d];
                for (int j=0;j<(u?g.cols:g.rows);++j)
                    for (auto v:at(g,0,j)) if (!surface_bounds::exact(v,0)) all=false;
            }
            if (!all) break;
            bool changed=false;
            for (int d:{UU,UV,VV}) {
                auto &g=c.net[d];
                const int m=(u?g.rows:g.cols)-1;
                if (!m) continue;
                Net reduced(g.rows-u,g.cols-!u);
                for (int i=1;i<=m;++i) for (int j=0;j<(u?g.cols:g.rows);++j) {
                    auto &h=at(reduced,i-1,j);
                    h=at(g,i,j);
                    for (auto &x:h) x=x*I(m)/I(i);
                }
                g=std::move(reduced);
                changed=true;
            }
            if (!changed) break;
            divided=true;
        }
        if (divided && !zeroIn(evaluate(c,n).k)) return true;
    }
    return false;
}

// Salta le ripetizioni del nodo. Un bordo è interno alla selezione
// solo se anche la campata adiacente partecipa alla misura.
unsigned outside(const BSplineSurface &s,SectionSpan span,const std::vector<SectionSpan> &spans) {
    const auto has=[&](int a,int b) {
        return std::binary_search(spans.begin(),spans.end(),SectionSpan{a,b,0},
            [](SectionSpan x,SectionSpan y){return x.u==y.u?x.v<y.v:x.u<y.u;});
    };
    unsigned mask=0;
    for (int axis=0;axis<2;++axis) {
        auto &knots=axis?s.vKnots():s.uKnots();
        const int pos=axis?span.v:span.u;
        for (int dir:{-1,1}) {
            int j=pos+dir;
            while (j>=0 && j+1<int(knots.size()) && knots[j]==knots[j+1]) j+=dir;
            if (!has(axis?span.u:j,axis?j:span.v)) mask|=1u<<(2*axis+(dir>0));
        }
    }
    return mask;
}

// Se il taglio segue una direzione parametrica e la derivata seconda
// ha una sola componente, il segno dipende da uno scalare di Bernstein.
// Un controllo congiunto delle due metà evita di contare come flesso un
// contatto allo zero sul lato di bisezione. Vale a proiezione regolare.
bool oneSign(const Cell &c,const Values &r,unsigned external) {
    if (!finite(r.k) || !surface_bounds::exact(c.net[P].hull()[3],1)) return false;
    const bool u=surface_bounds::exact(r.fu,0);
    if (!u && !surface_bounds::exact(r.fv,0)) return false;
    const unsigned ends=u?3u:12u;
    if ((external & ends)!=ends) return false;
    const auto &g=c.net[u?UU:VV];
    const auto h=g.hull(),a=c.net[U].hull(),b=c.net[V].hull();
    const auto N=wedge({a[0],a[1],a[2]},{b[0],b[1],b[2]});
    for (int i=0;i<3;++i) {
        if (zeroIn(N[i]) || !surface_bounds::exact(h[(i+1)%3],0) ||
            !surface_bounds::exact(h[(i+2)%3],0)) continue;
        Net left,right;
        g.halve(u,left,right);
        const auto x=left.hull()[i],y=right.hull()[i];
        if ((x.lo>=0 && y.lo>=0) || (x.hi<=0 && y.hi<=0)) return true;
    }
    return false;
}

struct Isolator {
    Point n;
    I level;
    int budget=48000;
    const Cell *initial=nullptr;
    std::vector<Root> roots;
    unsigned external=0;
    int iso=-1;
    double fixedValue=0;

    Values values(const Cell &c,Rect box,int corner=-1) const {
        auto r=evaluate(c,n,corner);
        // Taglio coincidente con un lato di nodo. Il parametro fisso è
        // sostituito da una coordinata ausiliaria con zero a metà.
        if (iso>=0) {
            I x=iso?box.v:box.u;
            r.f=level+(corner<0?x:I(x.lo))-I(.5);
            r.fu=I(iso==0);r.fv=I(iso==1);
            if (iso==0) r.ku=I(0);
            else r.kv=I(0);
        }
        return r;
    }
    bool certify(Rect candidate) {
        Rect box=candidate;
        auto pad=[](I x) {
            const double half=std::max(2.*size(x),1.e-7);
            return I{std::max(0.,mid(x)-half),std::min(1.,mid(x)+half)};
        };
        box={pad(box.u),pad(box.v)};
        if (!contains(box,candidate)) return false;
        Rect unique=box;
        for (int i=0;i<12;++i) {
            const auto c=restrictCell(*initial,box);
            const auto r=values(c,box),q=values(c,box,0);
            auto root=newton(r,q,level,box);
            if (!contains(box,root)) return false;
            if (std::max(size(root.u),size(root.v))<1.e-8) {
                for (const auto &other:roots) {
                    if (contains(other.domain,root) || contains(unique,other.enclosure)) return true;
                    if (!apart(other.enclosure,root)) return false;
                }
                roots.push_back({unique,root});
                return true;
            }
            box={pad(root.u),pad(root.v)};
        }
        return false;
    }

    void visit(const Cell &c,Rect box,int depth) {
        cancellationPoint();
        if (--budget<0 || depth>56) throw Unresolved{};
        const auto r=values(c,box);
        if (disjoint(r.f,level) || !zeroIn(r.k)) return;
        if (surface_bounds::exact(r.k,0)) return;
        if (!depth && iso<0 && oneSign(c,r,external)) return;
        if (depth>=4 && zeroIn(r.k) && fixedEdgeSign(c,n,c.sides & external)) return;
        bool alongU=c.width>=c.height;
        if (finite(r.k) && finite(r.ku) && finite(r.kv)) {
            const auto q=values(c,box,0);
            const auto image=newton(r,q,level,box);
            if (apart(image,box)) return;
            Rect possible{intersect(image.u,box.u),intersect(image.v,box.v)};
            for (const auto &other:roots) if (contains(other.domain,possible)) return;
            if (std::max(size(possible.u),size(possible.v))<.025 && certify(possible)) return;
            const I u{0,c.width},v{0,c.height};
            if (!zeroIn(q.k+r.ku*u+r.kv*v)) return;
            if (iso>=0) alongU=iso!=0;
        }
        Cell left,right;
        c.split(alongU,left,right);
        Rect a=box,b=box;
        if (alongU) a.u.hi=b.u.lo=mid(box.u);
        else a.v.hi=b.v.lo=mid(box.v);
        visit(left,a,depth+1);
        visit(right,b,depth+1);
    }
    void align(Cell &c) {
        iso=-1;
        if (level.lo!=level.hi) return;
        auto r=evaluate(c,n);
        for (int a=0;a<2;++a) {
            if (zeroIn(a?r.fv:r.fu)) continue;
            const auto &h=c.net[P];
            for (int side=0;side<2;++side) {
                bool exact=true;
                for (int j=0;j<(a?h.rows:h.cols);++j) {
                    const auto &x=a?h.at(j,side*(h.cols-1)):h.at(side*(h.rows-1),j);
                    if (!surface_bounds::exact(inner(n,{x[0],x[1],x[2]})/x[3],level.lo)) { exact=false;break; }
                }
                if (!exact) continue;
                iso=a;fixedValue=side;
                for (auto &g:c.net) {
                    Net line(a?g.rows:1,a?1:g.cols);
                    for (int j=0;j<(a?g.rows:g.cols);++j)
                        line.p[j]=a?g.at(j,side*(g.cols-1)):g.at(side*(g.rows-1),j);
                    g=std::move(line);
                }
                return;
            }
        }
    }
};
} // namespace

SectionInflections sectionInflections(const BSplineSurface &s,const std::vector<SectionSpan> &spans,
                                      Vec3 normal,double coordinate) {
    if (s.uDegree()>32 || s.vDegree()>32 || spans.empty() || !std::isfinite(coordinate) ||
        !isFinite(normal) || !(norm(normal)>0)) return {};
    Isolator search{};
    search.n=point(normal);
    SectionInflections result;
    try {
        for (auto span:spans) {
            cancellationPoint();
            Cell cell;
            I high;
            unsigned shared;
            if (!loadSpan(s,span,search.n,{coordinate,coordinate},cell,search.level,high,shared)) continue;
            search.external=outside(s,span,spans);
            search.align(cell);
            if (search.iso>=0 && search.fixedValue==1 && !(search.external & (search.iso?8u:2u))) continue;
            search.initial=&cell;
            search.roots.clear();
            search.visit(cell,{},0);
            for (const auto &r:search.roots) {
                const auto parameter=[&](const std::vector<double> &knots,int i,int axis,I value) {
                    if (search.iso==axis) return knots[i+int(search.fixedValue)];
                    return knots[i]+(knots[i+1]-knots[i])*mid(value);
                };
                const auto u=parameter(s.uKnots(),span.u,0,r.enclosure.u);
                const auto v=parameter(s.vKnots(),span.v,1,r.enclosure.v);
                result.roots.emplace_back(u,v);
            }
        }
        result.complete=true;
        std::sort(result.roots.begin(),result.roots.end(),[](Vec2 a,Vec2 b) {
            return a.x()==b.x()?a.y()<b.y():a.x()<b.x();
        });
    } catch (const Unresolved &) {return {};}
    return result;
}
} // namespace ForgeCad::Kernel::detail

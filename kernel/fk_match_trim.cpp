#include "fk_match_trim.h"
#include "fk_bspline_basis.h"
#include "fk_cancel.h"
#include "fk_classify_uv.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <stdexcept>

namespace ForgeCad::Kernel::detail {
namespace {
void require(bool ok,const char *reason) {
    if (!ok) throw std::domain_error(reason);
}

double parameter(const MatchTrace &trace,double t) {
    return t==1 ? trace.range.hi : trace.range.lo+t*trace.range.length();
}
Vec2 uv(const MatchTrace &trace,double t) {
    const Vec2 p=trace.pc->point(parameter(trace,t));
    require(isFinite(p) && trace.s.uDomain().contains(p.x()) && trace.s.vDomain().contains(p.y()),
            "Rifilo esterno al dominio NURBS.");
    return p;
}

// Ripartisce la parametrizzazione del bordo in corrispondenza delle
// rotture della traccia e delle campate attraversate sul supporto.
void partition(const MatchTrace &d, bool reverse, std::vector<double> &cuts) {
    const auto nodes=d.pc->breakpoints(d.range);
    const auto add=[&](double value) {
        const double t=(value-d.range.lo)/d.range.length();
        if (t>0 && t<1) cuts.push_back(reverse?1-t:t);
        require(cuts.size()<=32768,"Rifilo troppo articolato per Match Surface.");
    };
    const auto split=[&](auto &self,double a,double b,int depth)->void {
        cancellationPoint();
        const auto box=conservativePCurveBox(d.pc,{a,b});
        const auto crosses=[&](int axis,const std::vector<double> &knots) {
            const auto it=std::upper_bound(knots.begin(),knots.end(),box->lo[axis]);
            return it!=knots.end() && *it<box->hi[axis];
        };
        const double mid=a+(b-a)*.5;
        if (depth>=30 || mid<=a || mid>=b) { add(mid); return; }
        if (box ? crosses(0,d.s.uKnots()) || crosses(1,d.s.vKnots()) : depth<3) {
            if (!box) add(mid);
            self(self,a,mid,depth+1);
            self(self,mid,b,depth+1);
        }
    };
    for (size_t j=1;j<nodes.size();++j) {
        add(nodes[j-1]);
        split(split,nodes[j-1],nodes[j],0);
    }
}

using Coefficients=std::array<double,4>;
struct Term {
    int index;
    Coefficients c;
};
struct Contact {
    std::vector<Term> terms;
    Vec3 point,normal;
    Vec3 guide[16];
    Coefficients scale{};
    Vec3 gap;
    Vec3 d21,d31,d32;
    Coefficients rhs{};
};

// Base razionale e sue derivate direzionali lungo una retta trasversale
// alla SP-curve. I pesi restano fissi, quindi le equazioni sono lineari
// nelle coordinate dei poli, anche per basi e gradi differenti.
Contact contact(const MatchTrace &a,const MatchTrace &b,double t,bool reverse,int order,std::map<int,int> &active) {
    Contact row;
    const auto x=uv(a,t),y=uv(b,reverse?1.-t:t);
    const auto &s=a.s;
    const auto tangent=order ? a.pc->derivative(parameter(a,t)) : Vec2{1,0};
    const auto dir=normalized(Vec2{-tangent.y(),tangent.x()});
    const int p=s.uDegree(),q=s.vDegree();
    const int u=findSpan(s.uKnots(),p,s.uPoleCount(),x.x()),v=findSpan(s.vKnots(),q,s.vPoleCount(),x.y());
    std::vector<double> du(4*(p+1)),dv(4*(q+1));
    basisFunctionDerivatives(s.uKnots(),u,x.x(),p,std::min(p,order),du.data());
    basisFunctionDerivatives(s.vKnots(),v,x.y(),q,std::min(q,order),dv.data());
    Coefficients w{};
    for (int i=0;i<=p;++i) for (int j=0;j<=q;++j) {
        const int iu=u-p+i,iv=v-q+j;
        const double weight=s.weight(iu,iv);
        Coefficients c{};
        bool used=false;
        for (int k=0;k<=order;++k) {
            for (int r=0;r<=k;++r)
                c[k]+=binomial(k,r)*std::pow(dir.x(),r)*std::pow(dir.y(),k-r)*du[r*(p+1)+i]*dv[(k-r)*(q+1)+j];
            c[k]*=weight;
            w[k]+=c[k];
            used|=c[k]!=0;
        }
        if (used) {
            const int index=active.emplace(iu*s.vPoleCount()+iv,int(active.size())).first->second;
            row.terms.push_back({index,c});
        }
    }
    require(w[0]>0,"Rifilo NURBS degenere.");
    for (auto &term:row.terms) for (int k=0;k<=order;++k) {
        for (int j=1;j<=k;++j) term.c[k]-=binomial(k,j)*w[j]*term.c[k-j];
        term.c[k]/=w[0];
        row.scale[k]=std::hypot(row.scale[k],term.c[k]);
    }
    for (int k=0;k<=order;++k) if (row.scale[k]>0) row.scale[k]=1./row.scale[k];
    b.s.evaluate(y.x(),y.y(),3,row.guide);
    row.point=row.guide[0];
    if (order) row.normal=normalized(cross(row.guide[4],row.guide[1]));
    return row;
}

// Riparametrizzazione locale della guida. I parametri del primo e del
// secondo ordine assorbono le componenti tangenziali libere. La terza
// equazione contiene il termine misto 3 D²B(w,w') della regola della catena.
void update(Contact &row,const std::vector<Vec3> &xyz,int order) {
    const auto &b=row.guide;
    Vec3 a[4]{};
    for (const auto &term:row.terms) for (int k=0;k<=order;++k)
        a[k]+=(xyz[term.index]-row.point)*term.c[k];
    row.gap=-a[0]*row.scale[0];
    if (!order) return;
    const auto n=row.normal;
    row.rhs[1]=-dot(n,a[1])*row.scale[1];
    if (order<2) return;
    const auto det=dot(n,cross(b[4],b[1]));
    const auto u=cross(b[1],n)/det,v=cross(n,b[4])/det;
    const double x=dot(a[1],u),y=dot(a[1],v);
    const auto second=a[2]-x*x*b[8]-2*x*y*b[5]-y*y*b[2];
    row.rhs[2]=-dot(n,second)*row.scale[2];
    // Jacobiano delle due condizioni geometriche. Le componenti
    // tangenziali di S' e S'' cambiano anche la curvatura richiesta.
    const auto normalBend=[&](double r,double s) {
        return dot(n,r*b[8]+s*b[5])*u+dot(n,r*b[5]+s*b[2])*v;
    };
    row.d21=-2*normalBend(x,y);
    if (order<3) return;
    const double dx=dot(second,u),dy=dot(second,v);
    const auto third=a[3]-x*x*x*b[12]-3*x*x*y*b[9]-3*x*y*y*b[6]-y*y*y*b[3]
                    -3*(x*dx*b[8]+(x*dy+y*dx)*b[5]+y*dy*b[2]);
    row.rhs[3]=-dot(n,third)*row.scale[3];
    row.d32=-3*normalBend(x,y);
    const auto gradient=[&](const Vec3 &c,const Vec3 &d,const Vec3 &e) {
        return x*x*c+2*x*y*d+y*y*e;
    };
    row.d31=-3*(dot(n,gradient(b[12],b[9],b[6]))*u+dot(n,gradient(b[9],b[6],b[3]))*v+normalBend(dx,dy))
            -2*(dot(row.d32,x*b[8]+y*b[5])*u+dot(row.d32,x*b[5]+y*b[2])*v);
}

Vec3 jacobian(const Contact &row,const Coefficients &c,int k) {
    auto v=row.normal*c[k];
    if (k==2) v+=row.d21*c[1];
    if (k==3) v+=row.d31*c[1]+row.d32*c[2];
    return v*row.scale[k];
}

// Minimi quadrati sparsi con gradiente coniugato. Partendo da zero si
// modifica solo lo spazio generato dalle righe, senza formare AᵀA.
void solve(std::vector<Contact> &rows,std::vector<Vec3> &xyz,int order) {
    std::vector<Vec3> gradient(xyz.size()),direction(xyz.size());
    const auto transpose=[&]() {
        std::fill(gradient.begin(),gradient.end(),Vec3{});
        for (const auto &r:rows) for (auto &term:r.terms) {
            auto g=r.gap*(term.c[0]*r.scale[0]);
            for (int k=1;k<=order;++k) g+=jacobian(r,term.c,k)*r.rhs[k];
            gradient[term.index]+=g;
        }
        double norm2=0;
        for (auto g:gradient) norm2+=squaredNorm(g);
        return norm2;
    };
    struct Product { Vec3 point; Coefficients normal{}; };
    std::vector<Product> product(rows.size());
    // Limita il costo interattivo sui rifili lunghi. Gli stessi controlli
    // indipendenti scartano una soluzione che non sia convergente.
    const int steps=order<2 ? 1 : rows.size()>1000 ? 2 : 6;
    const int iterations=rows.size()>1000 ? 100 : 600;
    for (int step=0;step<steps;++step) {
        for (auto &r:rows) update(r,xyz,order);
        double value=transpose();
        if (value<=1.e-32) break;
        direction=gradient;
        const double stop=std::max(1.e-32,value*1.e-30);
        for (int iter=0;iter<iterations && value>stop;++iter) {
            cancellationPoint();
            double norm2=0;
            for (size_t i=0;i<rows.size();++i) {
                const auto &r=rows[i];
                auto &y=product[i];
                y={};
                for (auto &term:r.terms) {
                    const auto d=direction[term.index];
                    y.point+=d*(term.c[0]*r.scale[0]);
                    for (int k=1;k<=order;++k) y.normal[k]+=dot(jacobian(r,term.c,k),d);
                }
                norm2+=squaredNorm(y.point);
                for (int k=1;k<=order;++k) norm2+=y.normal[k]*y.normal[k];
            }
            if (!(norm2>0)) break;
            const double factor=value/norm2;
            for (size_t j=0;j<xyz.size();++j) xyz[j]+=direction[j]*factor;
            for (size_t i=0;i<rows.size();++i) {
                rows[i].gap-=product[i].point*factor;
                for (int k=1;k<=order;++k) rows[i].rhs[k]-=product[i].normal[k]*factor;
            }
            const double next=transpose();
            for (size_t j=0;j<xyz.size();++j) direction[j]=gradient[j]+direction[j]*(next/value);
            value=next;
        }
    }
}
} // namespace

BSplineSurfacePtr matchTrim(const Body &source,FaceId face,const MatchTrace &a,const MatchTrace &b,
                            const MatchOptions &o,MatchReport &report) {
    const auto &s=a.s;
    require(!s.isUPeriodic() && !s.isVPeriodic(),"Match su un rifilo periodico non univoco.");
    std::vector<double> cuts{0,1};
    partition(a,false,cuts);
    partition(b,o.reverse,cuts);
    std::sort(cuts.begin(),cuts.end());
    cuts.erase(std::unique(cuts.begin(),cuts.end()),cuts.end());
    const int density=2*std::max({8,s.uDegree()+s.vDegree()+1,b.s.uDegree()+b.s.vDegree()+1});
    const int count=cuts.size()>500 ? 2 : density;
    std::map<int,int> active;
    std::vector<Contact> rows;
    size_t entries=0;
    for (size_t i=1;i<cuts.size();++i) for (int j=0;j<count;++j) {
        cancellationPoint();
        const double t=cuts[i-1]+(cuts[i]-cuts[i-1])*j/count;
        rows.push_back(contact(a,b,t,o.reverse,o.order,active));
        entries+=rows.back().terms.size();
        require(entries<500000,"Troppi vincoli sul rifilo per Match Surface.");
    }
    rows.push_back(contact(a,b,1,o.reverse,o.order,active));
    const int nu=s.uPoleCount(),nv=s.vPoleCount();
    std::vector<Vec3> xyz(active.size());
    for (auto [k,id]:active) xyz[id]=s.pole(k/nv,k%nv);
    if (o.order || std::any_of(rows.begin(),rows.end(),[&](Contact &row) {
            update(row,xyz,0);
            return norm(row.gap)>o.tolerance*row.scale[0];
        }))
        solve(rows,xyz,o.order);
    std::vector<Vec3> poles;
    std::vector<double> weights;
    for (int i=0;i<nu;++i) for (int j=0;j<nv;++j) {
        poles.push_back(s.pole(i,j));
        if (s.isRational()) weights.push_back(s.weight(i,j));
    }
    for (auto [k,id]:active) {
        require(isFinite(xyz[id]),"Soluzione del rifilo non finita.");
        report.maxPoleShift=std::max(report.maxPoleShift,distance(xyz[id],poles[k]));
        poles[k]=xyz[id];
    }
    require(report.maxPoleShift<=o.maxPoleShift,"Match sul rifilo supera lo spostamento massimo dei poli.");
    BSplineSurfacePtr support=std::make_shared<BSplineSurface>(s.uDegree(),s.vDegree(),s.uKnots(),s.vKnots(),
                                                               nu,nv,std::move(poles),std::move(weights));
    if (o.regularize) {
        support=regularizeSurface(source,face,support,{},o.maxPoleShift,report.fair,-1,false,o.sectionFairing,o.planes,o.tolerance);
        report.maxPoleShift=report.fair.shift;
        for (auto [k,id]:active)
            report.maxPoleShift=std::max(report.maxPoleShift,distance(s.pole(k/nv,k%nv),support->pole(k/nv,k%nv)));
        require(report.maxPoleShift<=o.maxPoleShift,"Regolarizzazione del rifilo oltre il limite dei poli.");
    }
    for (int i=0;i<=24;++i) for (int j=0;j<=24;++j) {
        const double u=s.uDomain().lo+s.uDomain().length()*i/24;
        const double v=s.vDomain().lo+s.vDomain().length()*j/24;
        Vec3 old[4],now[4];
        s.evaluate(u,v,1,old);
        support->evaluate(u,v,1,now);
        require(dot(cross(old[2],old[1]),cross(now[2],now[1]))>0,"Inversione locale nel Match del rifilo.");
    }
    // Controllo indipendente su entrambi i lati di ciascuna campata,
    // anche quando il numero dei vincoli di costruzione è ridotto.
    const int checks=std::max(4*count,density);
    for (size_t i=1;i<cuts.size();++i) for (int j=0;j<=checks;++j) {
        cancellationPoint();
        double t=cuts[i-1]+(cuts[i]-cuts[i-1])*j/checks;
        if (j==checks) t=cuts[i]==1 ? 1 : std::nextafter(cuts[i],cuts[i-1]);
        const auto x=uv(a,t),y=uv(b,o.reverse?1.-t:t);
        checkMatchSample(*support,x,b.s,y,a.pc->derivative(parameter(a,t)),o,report);
    }
    checkMatchLimits(o,report);
    return support;
}
} // namespace ForgeCad::Kernel::detail

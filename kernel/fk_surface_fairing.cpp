#include "fk_surface_fairing.h"
#include "fk_section_fairing.h"
#include "fk_plane_fairing.h"
#include "fk_bspline_basis.h"
#include "fk_cancel.h"
#include "fk_classify_uv.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace ForgeCad::Kernel {
namespace {
struct Direction {
    int p, n;
    const std::vector<double> &knots;

    // Blocca tutte le funzioni che hanno valore o derivate non nulli
    // sul passaggio, da entrambi i lati. Vale anche per basi non clamped.
    std::vector<bool> fixed() const {
        std::vector<bool> mask(n);
        for (int i=p; i<=n;) {
            const int j=int(std::upper_bound(knots.begin()+i,knots.end(),knots[i])-knots.begin());
            if (i==p || i==n || j-i>=p-1) {
                for (int k=std::max(0,i-4);k<std::min(n,j-p+3);++k) mask[k]=true;
                if (i==p) std::fill_n(mask.begin(),knots.front()==knots[p]?std::min(n,4):p+1,true);
                if (i==n) std::fill_n(mask.rbegin(),knots.back()==knots[n]?std::min(n,4):p+1,true);
            }
            i=j;
        }
        return mask;
    }

    // Coefficienti della derivata terza della rete cartesiana (pesi fissi).
    // Normalizzare la riga evita che una microcampata domini tutte le altre.
    std::vector<std::array<double,4>> differences() const {
        std::vector<std::array<double,4>> rows;
        if (p<3) return rows;
        for (int i=0;i+3<n;++i) {
            std::array<double,4> c{1,0,0,0};
            bool valid=true;
            for (int r=3;r>0;--r) {
                for (int k=3-r;k>=0;--k) {
                    const double width=knots[i+k+p+1]-knots[i+k+r];
                    if (!(width>0)) valid=false;
                    const double factor=width>0 ? c[k]/width : 0.;
                    c[k]=-factor;
                    c[k+1]+=factor;
                }
            }
            double length=0;
            for (double v:c) length=std::hypot(length,v);
            if (valid && length>0 && std::isfinite(length)) for (double &v:c) v/=length;
            else c={};
            rows.push_back(c);
        }
        return rows;
    }
};

void protectTrims(const Body &body, FaceId face, const Direction &u, const Direction &v,
                  std::vector<bool> &fixed) {
    for (auto id:body.edges()) {
        const auto &edge=body.edge(id);
        for (auto fin:{edge.forward,edge.backward}) {
            if (!fin.valid() || body.finFace(fin)!=face) continue;
            const auto &pc=body.fin(fin).pcurve;
            if (!pc) throw std::domain_error("Regolarizzazione senza rifilo UV.");
            // Inviluppi conservativi, non campioni. Escludere un polo solo
            // se il suo supporto è disgiunto dall'intero tratto di rifilo.
            for (int k=0;k<32;++k) {
                const auto t=[&](int i){return i==32 ? edge.range.hi : edge.range.lo+edge.range.length()*i/32.;};
                const auto box=conservativePCurveBox(pc,{t(k),t(k+1)});
                if (!box) throw std::domain_error("Impossibile proteggere il rifilo durante la regolarizzazione.");
                const auto range=[&](const Direction &d,int axis) {
                    const double lo=box->lo[axis],hi=box->hi[axis];
                    // Il jet del bordo naturale è già bloccato.
                    if (lo==hi && (lo==d.knots[d.p] || lo==d.knots[d.n])) return std::pair<int,int>{0,0};
                    return std::pair<int,int>{detail::findSpanLeft(d.knots,d.p,d.n,lo)-d.p,
                                              detail::findSpan(d.knots,d.p,d.n,hi)+1};
                };
                const auto x=range(u,0),y=range(v,1);
                for (int i=x.first;i<x.second;++i) for (int j=y.first;j<y.second;++j) fixed[i*v.n+j]=true;
            }
        }
    }
}

bool sameOrientation(const BSplineSurface &a,const BSplineSurface &b) {
    const auto u=detail::knotBreakpoints(a.uKnots(),a.uDomain());
    const auto v=detail::knotBreakpoints(a.vKnots(),a.vDomain());
    for (size_t i=1;i<u.size();++i) {
        cancellationPoint();
        for (size_t j=1;j<v.size();++j) {
            const double x=(u[i-1]+u[i])*.5,y=(v[j-1]+v[j])*.5;
            Vec3 l[4],r[4];
            a.evaluate(x,y,1,l);
            b.evaluate(x,y,1,r);
            if (!(dot(cross(l[2],l[1]),cross(r[2],r[1]))>0)) return false;
        }
    }
    return true;
}
} // namespace

BSplineSurfacePtr regularizeSurface(const Body &body, FaceId face, const BSplineSurfacePtr &input,
                                    const std::vector<SurfacePoleChange> &locked, double limit, FairingReport &report,
                                    int matchAxis,bool high,bool sections,const FairingPlanes &planes,double tolerance) {
    if (!input || !body.contains(face) || !std::isfinite(limit) || limit<=0)
        throw std::domain_error("Parametri di regolarizzazione non validi.");
    const auto &s=*input;
    const Direction u{s.uDegree(),s.uPoleCount(),s.uKnots()},v{s.vDegree(),s.vPoleCount(),s.vKnots()};
    const auto fu=u.fixed(),fv=v.fixed();
    const int count=u.n*v.n;
    std::vector<bool> fixed(count);
    std::vector<Vec3> initial(count);
    std::vector<double> weights;
    for (int i=0;i<u.n;++i) for (int j=0;j<v.n;++j) {
        fixed[i*v.n+j]=fu[i] || fv[j];
        // Dopo un Match basta la fascia di una campata. Evita di
        // introdurre ondulazioni sulla parte estranea al giunto.
        if (matchAxis>=0) {
            const auto &axis=matchAxis?v:u;
            const int pos=matchAxis?j:i;
            if ((high ? axis.n-1-pos : pos)>=axis.p) fixed[i*v.n+j]=true;
            if (sections) {
                // Il supporto di un polo condiviso oltrepasserebbe il nodo:
                // non correggere la campata intatta dall'altro lato.
                if (high ? axis.knots[pos]<axis.knots[axis.n-1]
                         : axis.knots[pos+axis.p+1]>axis.knots[axis.p+1]) fixed[i*v.n+j]=true;
            }
        }
        initial[i*v.n+j]=s.pole(i,j);
        if (s.isRational()) weights.push_back(s.weight(i,j));
    }
    protectTrims(body,face,u,v,fixed);
    for (auto &p:locked) {
        if (p.u<0 || p.v<0 || p.u>=u.n || p.v>=v.n) throw std::domain_error("Polo da mantenere fuori griglia.");
        fixed[p.u*v.n+p.v]=true;
    }
    report={};
    std::unique_ptr<detail::PlaneControl> guide;
    if (!planes.empty()) {
        if (!sections) throw std::domain_error("Attivare la regolarizzazione per sezioni per usare i piani.");
        guide=std::make_unique<detail::PlaneControl>(body,face,input,planes,report,tolerance,fixed);
    }
    if (std::all_of(fixed.begin(),fixed.end(),[](bool locked){return locked;})) return input;
    // Su campate molto brevi anche uno spostamento piccolo rispetto
    // al pezzo può superare la distanza tra poli adiacenti.
    std::vector<double> radius(count,limit);
    for (int i=0;i<count;++i) if (!fixed[i]) {
        for (int offset:{-v.n,-1,1,v.n})
            radius[i]=std::min(radius[i],.15*distance(initial[i],initial[i+offset]));
    }
    if (sections) {
        auto result=detail::fairSections(input,fixed,radius,initial,weights,matchAxis,report,guide.get());
        if (result!=input && !sameOrientation(s,*result))
            throw std::domain_error("Regolarizzazione per sezioni con inversione locale.");
        return result;
    }
    const auto du=u.differences(),dv=v.differences();
    auto xyz=initial;
    std::vector<Vec3> gradient(count);
    std::vector<double> diag(count);
    const auto energy=[&](bool solve) {
        double value=0;
        if (solve) std::fill(gradient.begin(),gradient.end(),Vec3{});
        const auto add=[&](const std::array<double,4> &c,int a,int step) {
            Vec3 residual{};
            for (int k=1;k<=3;++k) residual+=(xyz[a+k*step]-xyz[a])*c[k];
            value+=squaredNorm(residual);
            if (solve) for (int k=0;k<=3;++k) {
                int id=a+k*step;
                gradient[id]+=residual*c[k];
                diag[id]+=c[k]*c[k];
            }
        };
        for (int i=0;i<u.n;++i) {
            cancellationPoint();
            for (int j=0;j<v.n;++j) {
                if (i<int(du.size())) add(du[i],i*v.n+j,v.n);
                if (j<int(dv.size())) add(dv[j],i*v.n+j,1);
            }
        }
        return value;
    };
    // Discesa proiettata sulla sfera ammessa per ogni polo. Ogni riga
    // contiene quattro termini, quindi 4*diag maggiora la forma quadratica.
    for (int iter=0;iter<(matchAxis<0?16:4);++iter) {
        std::fill(diag.begin(),diag.end(),0.);
        const auto value=energy(true);
        if (iter==0) report.before=report.after=value;
        for (int i=0;i<count;++i) if (!fixed[i] && diag[i]>0) {
            auto delta=xyz[i]-initial[i]-gradient[i]*(.25/diag[i]);
            const double length=norm(delta);
            if (length>radius[i]) delta*=radius[i]/length;
            xyz[i]=initial[i]+delta;
        }
    }
    for (int trial=0;trial<10;++trial) {
        const auto value=energy(false);
        if (!(value<report.before)) return input;
        report.shift=0; report.moved=0;
        for (int i=0;i<count;++i) {
            const double shift=distance(xyz[i],initial[i]);
            if (shift>0) ++report.moved;
            report.shift=std::max(report.shift,shift);
        }
        if (report.shift<1.e-12) { report.shift=0; report.moved=0; return input; }
        auto output=std::make_shared<BSplineSurface>(u.p,v.p,u.knots,v.knots,u.n,v.n,xyz,
                                                    weights,s.isUPeriodic(),s.isVPeriodic());
        if (!sameOrientation(s,*output)) {
            for (int i=0;i<count;++i) xyz[i]=initial[i]+(xyz[i]-initial[i])*.5;
            continue;
        }
        report.after=value;
        return output;
    }
    throw std::domain_error("Regolarizzazione con inversione locale.");
}
} // namespace ForgeCad::Kernel

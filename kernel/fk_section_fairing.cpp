#include "fk_section_fairing.h"
#include "fk_plane_fairing.h"
#include "fk_bspline_basis.h"
#include "fk_cancel.h"
#include "fk_precision.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace ForgeCad::Kernel::detail {
namespace {
struct Axis {
    int p,n,stride;
    const std::vector<double> &knots;
    double station(double f) const { return (1-f)*knots[p]+f*knots[n]; }
    double greville(int i) const {
        double g=0.;
        for (int k=1;k<=p;++k) g+=knots[i+k]-knots[p];
        return g/(p*(knots[n]-knots[p]));
    }
};

struct Trace {
    Axis along,across;
    bool reverse;
    std::vector<int> spans;
    std::vector<bool> freeRow;

    Trace(const Axis &a,const Axis &b,bool rev,const std::vector<bool> &fixed)
        : along(a),across(b),reverse(rev),freeRow(a.n) {
        for (int i=0;i<a.n;++i)
            for (int j=0;j<b.n;++j) if (!fixed[i*a.stride+j*b.stride]) {
                freeRow[i]=true;
                break;
            }
        for (int i=a.p;i<a.n;++i)
            if (a.knots[i+1]>a.knots[i] && std::find(freeRow.begin()+i-a.p,freeRow.begin()+i+1,true)!=freeRow.begin()+i+1)
                spans.push_back(i);
    }

    // Curvatura firmata della sezione normale nella direzione di lavoro.
    // La normale è sempre quella naturale della superficie, anche in V.
    bool tooth(const BSplineSurface &s,double t,double q, Vec3 &point,Vec3 &normal,
               double &curvature,double &speed2) const {
        Vec3 d[9];
        s.evaluate(reverse?q:t,reverse?t:q,2,d);
        point=d[0];
        normal=cross(d[3],d[1]);
        const double size=norm(normal);
        if (!(size>1e-12*norm(d[3])*norm(d[1]))) return false;
        normal/=size;
        speed2=squaredNorm(d[reverse?1:3]);
        curvature=dot(normal,d[reverse?2:6])/speed2;
        return isFinite(point) && std::isfinite(curvature);
    }
};

// Proposta locale di minimi quadrati. A parametro trasversale fisso,
// collassa i pesi per ottenere la base razionale della linea di stazioni.
// Congela il riferimento locale e linearizza la curvatura rispetto ad
// uno spostamento normale. Il controllo finale ricalcola tutte le derivate.
std::vector<Vec3> correction(const BSplineSurface &s,const Trace &path,int span,double q) {
    const auto &a=path.along, &b=path.across;
    const int m=a.p+1,n=2*m,base=span-a.p;
    const int side=findSpan(b.knots,b.p,b.n,q);
    std::vector<Vec3> result(m);
    std::vector<double> B(b.p+1),weight(m),der(3*m),last(m),row(m),rhs(m),matrix(m*m);
    basisFunctionDerivatives(b.knots,side,q,b.p,0,B.data());
    for (int i=0;i<m;++i) for (int j=0;j<=b.p;++j) {
        const int k=side-b.p+j;
        weight[i]+=B[j]*(path.reverse?s.weight(k,base+i):s.weight(base+i,k));
    }
    Vec3 previous,dir;
    double old=0;
    for (int step=0;step<=n;++step) {
        const double lo=a.knots[span],hi=a.knots[span+1];
        const double t=step==n?std::nextafter(hi,lo):lo+(hi-lo)*(double(step)/n);
        Vec3 point,normal;
        double k,speed2;
        if (!path.tooth(s,t,q,point,normal,k,speed2)) return result;
        if (step==n/2) dir=normal;
        basisFunctionDerivatives(a.knots,span,t,a.p,2,der.data());
        double w=0,dw=0,ddw=0;
        for (int i=0;i<m;++i) {
            w+=weight[i]*der[i];
            dw+=weight[i]*der[m+i];
            ddw+=weight[i]*der[2*m+i];
        }
        if (!(w>0)) return result;
        for (int i=0;i<m;++i) if (path.freeRow[base+i]) {
            const double r=weight[i]*der[i]/w;
            const double dr=(weight[i]*der[m+i]-r*dw)/w;
            const double ddr=(weight[i]*der[2*m+i]-2*dr*dw-r*ddw)/w;
            row[i]=ddr/speed2-last[i];
            last[i]=ddr/speed2;
        }
        if (step) {
            const double ds=distance(point,previous);
            if (!(ds>0)) return result;
            for (int i=0;i<m;++i) {
                rhs[i]-=row[i]*(k-old)/ds;
                for (int j=0;j<m;++j) matrix[i*m+j]+=row[i]*row[j]/ds;
            }
        }
        previous=point;
        old=k;
    }
    double scale=0.;
    for (int i=0;i<m;++i) scale=std::max(scale,matrix[i*m+i]);
    if (!(scale>0) || !std::isfinite(scale)) return result;
    // Regolarizzazione relativa al sistema locale, indipendente dalle
    // unità. Fattorizzazione di Cholesky di un blocco di ordine p+1.
    for (int i=0;i<m;++i) {
        matrix[i*m+i]+=scale;
        for (int j=0;j<=i;++j) {
            double &c=matrix[i*m+j];
            for (int k=0;k<j;++k) c-=matrix[i*m+k]*matrix[j*m+k];
            if (i==j) {
                if (!(c>0)) return result;
                c=std::sqrt(c);
            } else c/=matrix[j*m+j];
        }
        for (int j=0;j<i;++j) rhs[i]-=matrix[i*m+j]*rhs[j];
        rhs[i]/=matrix[i*m+i];
    }
    for (int i=m-1;i>=0;--i) {
        for (int j=i+1;j<m;++j) rhs[i]-=matrix[j*m+i]*rhs[j];
        rhs[i]/=matrix[i*m+i];
        if (std::isfinite(rhs[i])) result[i]=dir*rhs[i];
    }
    return result;
}


// Coefficienti di una B-spline larga nella base originale. I nodi sono
// scelti fra quelli esistenti: invece di campionare una campana ai punti
// di Greville, si calcola la forma polare con i p nodi interni di ogni polo.
std::vector<double> window(const Axis &b,int start,int end) {
    const auto &t=b.knots;
    const int p=b.p;
    std::vector<double> weights(end-start+1),knots;
    const double lo=t[start],hi=t[end+p+1];
    knots.push_back(lo);
    for (int k=1;k<=p;++k) {
        const double target=lo+(hi-lo)*k/(p+1);
        auto it=std::lower_bound(t.begin()+start,t.begin()+end+p+1,target);
        if (it!=t.begin()+start && target-it[-1]<*it-target) --it;
        if (*it>knots.back() && *it<hi) knots.push_back(*it);
    }
    if (int(knots.size())!=p+1) {
        if (end-start+1>2*p) return weights;
        for (int j=start;j<=end;++j) {
            const double x=std::sin(kPi*(j-start+1)/(end-start+2));
            weights[j-start]=x*x;
        }
        return weights;
    }
    knots.push_back(hi);
    std::vector<double> work(p+1);
    double peak=0.;
    for (int j=start;j<=end;++j) {
        // Blossom di N_0,p come combinazione delle funzioni di grado
        // inferiore, sulla campata che contiene il primo argomento.
        std::fill(work.begin(),work.end(),0.);
        int span=int(std::upper_bound(knots.begin(),knots.end()-1,t[j+1])-knots.begin())-1;
        work[span]=1.;
        for (int r=1;r<=p;++r) {
            const double x=t[j+p+1-r];
            for (int i=0;i<=p-r;++i)
                work[i]=work[i]*((x-knots[i])/(knots[i+r]-knots[i]))+
                        work[i+1]*((knots[i+r+1]-x)/(knots[i+r+1]-knots[i+1]));
        }
        weights[j-start]=std::clamp(work[0],0.,1.);
        peak=std::max(peak,weights[j-start]);
    }
    if (peak>0) for (double &x:weights) x/=peak;
    return weights;
}

void propose(const BSplineSurface &s,const Trace &path,const std::vector<bool> &fixed,
             std::vector<Vec3> &delta,const std::vector<double> &radius,
             const PlaneControl *guide,int focus) {
    const auto &a=path.along,&b=path.across;
    const int n=std::clamp(b.n/2,8,64);
    std::vector<int> hits(a.n);
    for (int span:path.spans) for (int i=span-a.p;i<=span;++i) ++hits[i];
    for (int span:path.spans) {
        cancellationPoint();
        std::vector<std::vector<Vec3>> samples;
        for (int k=0;k<=n;++k) samples.push_back(correction(s,path,span,b.station(double(k)/n)));
        // Applica la correzione con la stessa attenuazione lungo l'intera
        // finestra trasversale. Il taglio per singolo polo introdurrebbe
        // oscillazioni nelle campate più fitte.
        for (int i=span-a.p;i<=span;++i) {
            const auto idx=[&](int j){return i*a.stride+j*b.stride;};
            for (int start=0;start<b.n;) {
                if (fixed[idx(start)]) {++start; continue;}
                int end=start;
                while (end+1<b.n && !fixed[idx(end+1)]) ++end;
                const auto weights=window(b,start,end);
                double center=.5*(b.greville(start)+b.greville(end));
                if (guide) {
                    double q;
                    if (!guide->target(path.reverse,{a.knots[span],a.knots[span+1]},
                                       {b.knots[start],b.knots[end+b.p+1]},q,focus)) {
                        start=end+1;
                        continue;
                    }
                    center=(q-b.knots[b.p])/(b.knots[b.n]-b.knots[b.p]);
                }
                const int m=std::clamp(int(center*n),0,n-1);
                const double f=center*n-m;
                const Vec3 move=(1-f)*samples[m][i-span+a.p]+f*samples[m+1][i-span+a.p];
                const double size=norm(move);
                double scale=1.;
                if (size>0) for (int j=start;j<=end;++j) {
                    const double weight=weights[j-start];
                    if (weight>0) scale=std::min(scale,radius[idx(j)]/(weight*size));
                }
                for (int j=start;j<=end;++j)
                    delta[idx(j)]+=move*(weights[j-start]*scale/hits[i]);
                start=end+1;
            }
        }
    }
}

struct Measure {
    double energy=0,peak=0;
    int turns=0,flips=0,sections=0;
};
bool measure(const BSplineSurface &s,const Trace &path,int first,int last,Interval domain,int n,Measure &r) {
    const auto &a=path.along;
    const int steps=3*a.p+5;
    std::vector<double> values(steps+1);
    for (int l=first;l<last;++l) {
        const int span=path.spans[l];
        cancellationPoint();
        for (int j=0;j<n;++j) {
            double q=domain.lo+domain.length()*(j+.5)/n;
            const double lo=a.knots[span],hi=a.knots[span+1];
            Vec3 previous;
            double length=0,peak=0,energy=0;
            for (int k=0;k<=steps;++k) {
                const double t=k==steps?std::nextafter(hi,lo):lo+(hi-lo)*(.5-.5*std::cos(kPi*k/steps));
                Vec3 point,normal;
                double speed2;
                if (!path.tooth(s,t,q,point,normal,values[k],speed2)) return false;
                peak=std::max(peak,std::abs(values[k]));
                if (k) {
                    const double ds=distance(point,previous);
                    if (!(ds>0)) return false;
                    const double change=values[k]-values[k-1];
                    energy+=change*change/ds;
                    length+=ds;
                }
                previous=point;
            }
            // Stessa isteresi dei pettini per distinguere flessi ed estremi.
            // Le misure di energia e picco non vengono filtrate.
            const double band=std::max(8*linearResolution()/(length*length),peak*1e-5);
            int sign=0,trend=0;
            double low=values[0],high=low;
            for (double v:values) {
                if (std::abs(v)>band) {
                    const int next=v>0?1:-1;
                    if (sign && next!=sign) ++r.flips;
                    sign=next;
                }
                high=std::max(high,v);
                low=std::min(low,v);
                if (trend>=0 && high-v>band) {
                    if (trend>0) ++r.turns;
                    trend=-1;low=v;
                } else if (trend<=0 && v-low>band) {
                    if (trend<0) ++r.turns;
                    trend=1;high=v;
                }
            }
            r.energy+=energy;
            r.peak=std::max(r.peak,peak);
            ++r.sections;
        }
    }
    return std::isfinite(r.energy);
}
// Se i supporti trasversali di due gruppi di poli liberi non si
// sovrappongono, ciascun gruppo può accettare o ridurre il proprio passo.
struct Band {
    int first,last;
    Measure primary,secondary;
    bool accepted=false;
};

Interval extent(const Trace &path,int first,int last) {
    return {path.along.knots[path.spans[first]],path.along.knots[path.spans[last-1]+1]};
}

constexpr int mainLines=17, guardLines=11;
bool profiles(const BSplineSurface &s,const Trace &path,const Trace &other,Band &band) {
    return measure(s,path,0,int(path.spans.size()),extent(other,band.first,band.last),mainLines,band.primary) &&
           measure(s,other,band.first,band.last,extent(path,0,int(path.spans.size())),guardLines,band.secondary);
}

bool acceptable(const Band &base,const Band &trial) {
    const auto regular=[](const Measure &a,const Measure &b) {
        return b.turns<=a.turns && b.flips<=a.flips && b.peak<=a.peak;
    };
    return regular(base.primary,trial.primary) && regular(base.secondary,trial.secondary) &&
           trial.primary.energy<base.primary.energy &&
           trial.primary.energy/mainLines+trial.secondary.energy/guardLines<base.primary.energy/mainLines+base.secondary.energy/guardLines;
}

} // namespace

BSplineSurfacePtr fairSections(const BSplineSurfacePtr &input, const std::vector<bool> &fixed,
                               const std::vector<double> &radius, const std::vector<Vec3> &initial,
                               const std::vector<double> &weights, int matchAxis, FairingReport &report,
                               PlaneControl *guide) {
    const auto &s=*input;
    const Axis u{s.uDegree(),s.uPoleCount(),s.vPoleCount(),s.uKnots()};
    const Axis v{s.vDegree(),s.vPoleCount(),1,s.vKnots()};
    // La memoria e il tempo del sistema locale crescono con il grado.
    if (u.p>64 || v.p>64) throw std::domain_error("Grado oltre 64 nella regolarizzazione per sezioni.");
    if (u.p<2 || v.p<2) return input;
    const Trace x(u,v,false,fixed),y(v,u,true,fixed);
    if (x.spans.empty() || y.spans.empty()) return input;
    // In Match la direzione è trasversale al giunto. Nell'editor dei poli
    // preferire la direzione con meno campate, più estesa per ogni passo.
    const bool reverse=matchAxis<0?x.spans.size()>y.spans.size():matchAxis==1;
    const Trace &path=reverse?y:x,&other=reverse?x:y;
    const auto &b=other.along;
    std::vector<Band> bands;
    for (int j=0;j<int(other.spans.size());++j) {
        const int span=other.spans[j];
        int i=span-b.p;
        while (i<span && !other.freeRow[i]) ++i;
        if (!j || i>other.spans[j-1]) bands.push_back({j,j+1,{},{}});
        else bands.back().last=j+1;
    }
    std::vector<Vec3> delta;
    const auto build=[&](const std::vector<Vec3> &xyz) {
        return std::make_shared<BSplineSurface>(u.p,v.p,u.knots,v.knots,u.n,v.n,xyz,
                                                weights,s.isUPeriodic(),s.isVPeriodic());
    };
    for (auto &band:bands) {
        if (!profiles(s,path,other,band)) throw std::domain_error("Sezione singolare nella fascia da regolarizzare.");
        report.before+=band.primary.energy;
        report.turnsBefore+=band.primary.turns;
        report.flipsBefore+=band.primary.flips;
        report.sections+=band.primary.sections;
    }
    report.after=report.before;
    report.turnsAfter=report.turnsBefore;
    report.flipsAfter=report.flipsBefore;
    auto xyz=initial;
    auto result=initial;
    // Senza tagli espliciti le fasce indipendenti tengono il primo passo
    // valido. Un piano può attraversarne diverse: confrontare la superficie
    // composta con tutti i tagli, prima di accettarla nel suo insieme.
    const auto baseline=report;
    std::vector<Vec3> best;
    const auto attempt=[&](int focus) {
        delta.assign(initial.size(),Vec3{});
        propose(s,path,fixed,delta,radius,guide,focus);
        for (double step:{1.,.5,.25,.125,.0625}) {
            if (focus<0 && (step==.25 || step==.0625)) continue;
            if (guide) result=initial;
            auto metrics=guide?baseline:report;
            for (size_t i=0;i<xyz.size();++i) if (!fixed[i]) xyz[i]=initial[i]+delta[i]*step;
            const auto candidate=build(xyz);
            bool done=true;
            for (auto &base:bands) if (!base.accepted) {
                Band trial{base.first,base.last,{},{}};
                if (!profiles(*candidate,path,other,trial) || !acceptable(base,trial)) {
                    done=false;
                    continue;
                }
                base.accepted=!guide;
                metrics.turnsAfter-=base.primary.turns-trial.primary.turns;
                metrics.flipsAfter-=base.primary.flips-trial.primary.flips;
                metrics.after-=base.primary.energy-trial.primary.energy;
                for (int j=other.spans[base.first]-b.p;j<=other.spans[base.last-1];++j)
                    for (int i=0;i<path.along.n;++i) {
                        const int id=i*path.along.stride+j*b.stride;
                        result[id]=xyz[id];
                    }
            }
            if (guide) {
                if (metrics.after<baseline.before && guide->improves(build(result),metrics)) {
                    report=metrics;
                    best=std::move(result);
                }
            } else {
                report=metrics;
                if (done) break;
            }
        }
    };
    attempt(-1);
    // Se la media dei tagli non dà un passo utile, prova le direzioni
    // dei singoli piani, sempre con la verifica congiunta di tutti i tagli.
    if (guide && best.empty() && baseline.planes.size()>1)
        for (int i=0;i<int(baseline.planes.size());++i) attempt(i);
    if (guide && best.empty()) return input;
    if (guide) result=std::move(best);
    for (size_t i=0;i<result.size();++i) {
        const double shift=distance(result[i],initial[i]);
        if (shift>0) ++report.moved;
        report.shift=std::max(report.shift,shift);
    }
    if (!(report.shift>linearResolution() && report.after<report.before)) {
        report=baseline;
        return input;
    }
    return build(result);
}
} // namespace ForgeCad::Kernel::detail

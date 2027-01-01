#include "fk_section_bounds.h"

namespace ForgeCad::Kernel::detail {
using namespace section_bounds;
namespace {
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
            Cell cell;
            if (!loadSpan(s,span,search.n,range,cell,search.low,search.high,search.shared,original)) continue;
            search.range={search.low.lo,search.high.hi};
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

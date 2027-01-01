#include "fk_match_trim.h"
#include "fk_bspline_basis.h"
#include "fk_cancel.h"
#include "fk_loft_profiles.h"
#include "fk_nurbs.h"
#include "fk_classify_uv.h"
#include "fk_surface_tools.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace ForgeCad::Kernel {
namespace {
// Una microcampata in V amplifica gli errori se l'origine del blocco
// è lontana in U (e viceversa). Solo per la misura G3 su un estremo
// alto razionale, valuta il blocco attivo partendo dal lato del giunto.
// La riflessione t -> -t è esatta e conserva le differenze fra i nodi.
// Il valutatore di produzione e le altre lavorazioni restano invariati.
void sectionJet(const Surface &s,Vec2 uv,Vec3 *d) {
    auto *b=dynamic_cast<const BSplineSurface *>(&s);
    if (!b || !b->isRational() || b->isUPeriodic() || b->isVPeriodic() ||
        (uv.x()!=b->uDomain().hi && uv.y()!=b->vDomain().hi)) {
        s.evaluate(uv.x(),uv.y(),3,d);
        return;
    }
    const bool ru=uv.x()==b->uDomain().hi,rv=uv.y()==b->vDomain().hi;
    const int p=b->uDegree(),q=b->vDegree();
    const int u=detail::findSpan(b->uKnots(),p,b->uPoleCount(),uv.x());
    const int v=detail::findSpan(b->vKnots(),q,b->vPoleCount(),uv.y());
    const auto block=[](const std::vector<double> &knots,int span,int degree,bool reverse) {
        std::vector<double> local(knots.begin()+span-degree,knots.begin()+span+degree+2);
        if (reverse) {
            std::reverse(local.begin(),local.end());
            for (double &x:local) x=-x;
        }
        return local;
    };
    std::vector<Vec3> xyz;
    std::vector<double> weights;
    xyz.reserve((p+1)*(q+1));
    weights.reserve(xyz.capacity());
    for (int i=0;i<=p;++i) for (int j=0;j<=q;++j) {
        const int iu=ru?u-i:u-p+i,iv=rv?v-j:v-q+j;
        xyz.push_back(b->pole(iu,iv));
        weights.push_back(b->weight(iu,iv));
    }
    BSplineSurface local(p,q,block(b->uKnots(),u,p,ru),block(b->vKnots(),v,q,rv),
                         p+1,q+1,std::move(xyz),std::move(weights));
    local.evaluate(ru?-uv.x():uv.x(),rv?-uv.y():uv.y(),3,d);
    for (int i=0;i<=3;++i) for (int j=0;j+i<=3;++j)
        if (((ru?i:0)+(rv?j:0))%2) d[4*i+j]=-d[4*i+j];
}
} // namespace

// Sezione normale perpendicolare alla tangente comune. A velocità
// unitaria l'accelerazione al contatto è normale. Si compensano quindi
// le componenti tangenziali di S'' prima di proiettare la derivata terza.
// Il confronto non dipende dalla velocità delle coordinate UV.
double transverseRate(const Surface &s, Vec2 uv, Vec3 normal, const Vec3 &edgeTangent) {
    Vec3 d[16];
    sectionJet(s,uv,d);
    const Vec3 u=d[4], v=d[1];
    const Vec3 direction = normalized(cross(normal,edgeTangent));
    const double area = dot(cross(u,v),normal);
    const Vec3 dualU = cross(v,normal)/area, dualV = cross(normal,u)/area;
    const double a = dot(dualU,direction), b = dot(dualV,direction);
    const Vec3 second = a*a*d[8] + 2*a*b*d[5] + b*b*d[2];
    const double da = -dot(dualU,second), db = -dot(dualV,second);
    const Vec3 third = a*a*a*d[12] + 3*a*a*b*d[9] + 3*a*b*b*d[6] + b*b*b*d[3]
                     + 3*(a*da*d[8] + (a*db+b*da)*d[5] + b*db*d[2]);
    return dot(normal,third);
}

namespace {
void require(bool ok, const char *why) {
    if (!ok) throw std::domain_error(why);
}

// Coordinate locali: prima la direzione verso l'interno, poi quella del bordo.
// L'indice lungo il bordo è indipendente dal verso topologico del fin.
struct Side {
    const BSplineSurface &s;
    int axis;
    bool high;
    int count() const { return axis ? s.uPoleCount() : s.vPoleCount(); }
    int rows() const { return axis ? s.vPoleCount() : s.uPoleCount(); }
    int degree() const { return axis ? s.vDegree() : s.uDegree(); }
    int alongDegree() const { return axis ? s.uDegree() : s.vDegree(); }
    Interval along() const { return axis ? s.uDomain() : s.vDomain(); }
    Interval across() const { return axis ? s.vDomain() : s.uDomain(); }
    const std::vector<double> &knots() const { return axis ? s.vKnots() : s.uKnots(); }
    const std::vector<double> &alongKnots() const { return axis ? s.uKnots() : s.vKnots(); }
    double end() const { return high ? across().hi : across().lo; }
    int index(int row, int i) const {
        const int j = high ? rows()-1-row : row;
        return axis ? i*s.vPoleCount()+j : j*s.vPoleCount()+i;
    }
    Vec2 uv(double t) const {
        const double y=along().lo+along().length()*t;
        return axis ? Vec2{y,end()} : Vec2{end(),y};
    }
    void evaluate(double t, double inset, Vec3 *d) const {
        const auto x = end() + (high ? -inset : inset);
        const auto y = along().lo + along().length()*t;
        s.evaluate(axis ? y : x, axis ? x : y, 2, d);
    }
    std::array<std::array<double,4>,4> coefficients() const {
        const int p = degree(), span = high ? rows()-1 : p;
        for (int i=0; i<=p; ++i)
            require(knots()[high ? rows()+i : i] == end(), "Match Surface richiede estremi NURBS bloccati.");
        std::vector<double> values(4*(p+1));
        detail::basisFunctionDerivatives(knots(),span,end(),p,std::min(3,p),values.data());
        std::array<std::array<double,4>,4> c{};
        for (int k=0;k<=std::min(p,3);++k)
            for (int j=0;j<=k;++j)
                c[k][j] = (high && k%2 ? -1. : 1.)*values[k*(p+1)+(high ? p-j : j)];
        return c;
    }
};

detail::MatchTrace trace(const Body &body, MatchBoundary ref) {
    require(body.contains(ref.face) && body.contains(ref.edge), "Match Surface richiede faccia e bordo validi.");
    const auto *s = dynamic_cast<const BSplineSurface *>(body.face(ref.face).surface.get());
    require(s, "Match Surface richiede una faccia NURBS.");
    const auto &edge = body.edge(ref.edge);
    FinId fin;
    for (auto f : {edge.forward,edge.backward}) if (body.contains(f) && body.finFace(f)==ref.face) {
        require(!fin.valid(), "Il bordo di cucitura periodico è ambiguo.");
        fin = f;
    }
    require(fin.valid(), "Il bordo non appartiene alla faccia selezionata.");
    const auto &pc = body.fin(fin).pcurve;
    require(bool(pc), "Coordinate del bordo assenti.");
    require(edge.range.isFinite() && edge.range.length()>0, "Intervallo del bordo non valido.");
    return {*s,pc,edge.range};
}

Side side(const detail::MatchTrace &trace) {
    const auto &pc=trace.pc;
    const auto &s=trace.s;
    const auto box=conservativePCurveBox(pc,trace.range);
    if (!box) return {s,-1,false};
    const Vec2 p=pc->point(trace.range.lo), q=pc->point(trace.range.hi);
    for (int axis : {0,1}) for (bool high : {false,true}) {
        Side a{s,axis,high};
        const auto r = a.along();
        const double eps = 1.e-12*a.across().length();
        if (std::abs(box->lo[axis]-a.end())>eps || std::abs(box->hi[axis]-a.end())>eps) continue;
        if (std::abs(std::min(p[1-axis],q[1-axis])-r.lo)>1.e-12*r.length() ||
            std::abs(std::max(p[1-axis],q[1-axis])-r.hi)>1.e-12*r.length()) continue;
        require(!(axis ? s.isVPeriodic() : s.isUPeriodic()), "Lato periodico non modificabile.");
        return a;
    }
    return {s,-1,false};
}

// Cambi di base esatti per righe in coordinate omogenee. La direzione
// normale al giunto non deve avere lo stesso grado sulle due facce.
BSplineSurfacePtr refined(const BSplineSurface &s, int axis, int degree,
                          const std::vector<std::pair<double,int>> &insertions) {
    const Side side{s,axis,false};
    std::vector<Vec3> xyz;
    std::vector<double> weights,knots;
    int rows=0;
    for (int i=0;i<side.count();++i) {
        cancellationPoint();
        std::vector<Vec3> line;
        std::vector<double> w;
        for (int k=0;k<side.rows();++k) {
            line.push_back(s.pole(axis?i:k,axis?k:i));
            if (s.isRational()) w.push_back(s.weight(axis?i:k,axis?k:i));
        }
        BSplineCurve<3> c(side.degree(),side.knots(),std::move(line),std::move(w));
        if (degree>side.degree()) {
            const auto pieces=detail::loftParameterPieces(c,c.domain(),degree);
            std::vector<double> breaks{c.domain().lo};
            for (const auto &piece:pieces) breaks.push_back(piece.domain().hi);
            c=joinBezierPieces(pieces,breaks);
        }
        for (auto [x,m]:insertions) {
            int add=m-c.multiplicity(x);
            if (add>0) c=c.insertKnot(x,add);
        }
        if (!i) {
            knots=c.knots();
            rows=c.poleCount();
            require(size_t(rows)*side.count()<=4000000,"Griglia comune troppo grande per Match Surface.");
            xyz.resize(size_t(rows)*side.count());
            if (s.isRational()) weights.resize(xyz.size());
        }
        require(c.knots()==knots,"Cambio di base non uniforme.");
        for (int k=0;k<rows;++k) {
            const int pos=axis?i*rows+k:k*side.count()+i;
            xyz[pos]=c.poles()[k];
            if (!weights.empty()) weights[pos]=c.weight(k);
        }
    }
    return std::make_shared<BSplineSurface>(axis?s.uDegree():degree,axis?degree:s.vDegree(),
        axis?s.uKnots():knots,axis?knots:s.vKnots(),axis?s.uPoleCount():rows,axis?rows:s.vPoleCount(),
        std::move(xyz),std::move(weights),s.isUPeriodic(),s.isVPeriodic());
}

void commonBasis(const Side &a, const Side &b, bool reverse, BSplineSurfacePtr &left, BSplineSurfacePtr &right) {
    if (a.alongDegree()==b.alongDegree() && a.count()==b.count()) {
        const auto &x=a.alongKnots(),&y=b.alongKnots();
        bool same=true;
        for (size_t i=0;i<x.size();++i) {
            const double l=(x[i]-a.along().lo)/a.along().length();
            const double r=(y[reverse ? y.size()-1-i : i]-b.along().lo)/b.along().length();
            if (std::abs(l-(reverse ? 1.-r : r))>1.e-12) {same=false;break;}
        }
        if (same) return;
    }
    const auto degree=std::max(a.alongDegree(),b.alongDegree());
    const bool elevate=a.alongDegree()!=b.alongDegree();
    using Nodes=std::vector<std::pair<double,int>>;
    const auto nodes=[&](const Side &d,bool flipped) {
        Nodes result;
        const auto &knots=d.alongKnots();
        const auto r=d.along();
        require(knots.front()==r.lo && knots.back()==r.hi,"Bordo con estremi NURBS non bloccati.");
        for (int i=d.alongDegree()+1;i<d.count();) {
            int j=i+1;
            while (j<d.count() && knots[j]==knots[i]) ++j;
            const double t=(knots[i]-r.lo)/r.length();
            result.emplace_back(flipped?1.-t:t,elevate ? degree : j-i);
            i=j;
        }
        if (flipped) std::reverse(result.begin(),result.end());
        return result;
    };
    const auto x=nodes(a,false), y=nodes(b,reverse);
    const auto ka=detail::knotBreakpoints(a.alongKnots(),a.along());
    const auto kb=detail::knotBreakpoints(b.alongKnots(),b.along());
    Nodes addA,addB;
    for (size_t i=0,j=0;i<x.size() || j<y.size();) {
        const auto l=i<x.size()?x[i]:std::make_pair(2.,0);
        const auto r=j<y.size()?y[j]:std::make_pair(2.,0);
        const bool same=std::abs(l.first-r.first)<=1.e-12;
        const bool haveA=same || l.first<r.first,haveB=same || r.first<l.first;
        const int mult=same?std::max(l.second,r.second):haveA?l.second:r.second;
        if (!haveA || mult>l.second || (elevate && a.alongDegree()==degree))
            addA.emplace_back(haveA?ka[i+1]:a.along().lo+r.first*a.along().length(),mult);
        if (!haveB || mult>r.second || (elevate && b.alongDegree()==degree))
            addB.emplace_back(haveB?kb[reverse?y.size()-j:j+1]:
                b.along().lo+(reverse ? 1.-l.first : l.first)*b.along().length(),mult);
        if (haveA) ++i;
        if (haveB) ++j;
    }
    if (!addA.empty() || a.alongDegree()<degree) left=refined(a.s,1-a.axis,degree,addA);
    if (!addB.empty() || b.alongDegree()<degree) right=refined(b.s,1-b.axis,degree,addB);
}


struct Homogeneous {
    Vec3 point{};
    double w = 0;
    void add(const Homogeneous &a, double factor) {
        point += a.point*factor;
        w += a.w*factor;
    }
};

Homogeneous pole(const Side &a, int row, int i, Vec3 origin) {
    const int k = a.index(row,i), u = k/a.s.vPoleCount(), v = k%a.s.vPoleCount();
    const double w = a.s.weight(u,v);
    return {(a.s.pole(u,v)-origin)*w,w};
}

double speedRatio(const Side &a, const Side &b, bool reverse) {
    std::vector<double> ratios;
    for (int i=0; i<=16; ++i) {
        const double t = i/16.;
        Vec3 x[9],y[9];
        a.evaluate(t,0,x);
        b.evaluate(reverse ? 1-t : t,0,y);
        const double u = norm(x[a.axis ? 1 : 3]), v = norm(y[b.axis ? 1 : 3]);
        if (u>0 && v>0) ratios.push_back(u/v);
    }
    require(!ratios.empty(), "Direzione trasversale degenere.");
    std::sort(ratios.begin(),ratios.end());
    return ratios[ratios.size()/2];
}

BSplineSurfacePtr matched(const Side &a, const Side &b, const MatchOptions &o, MatchReport &report) {
    require(a.rows()>o.order+1 && a.degree()>=o.order,
            "Grado o numero di file insufficiente per preservare il bordo opposto.");
    require(a.count()==b.count() && a.alongDegree()==b.alongDegree(), "Basi NURBS lungo il bordo incompatibili.");
    const auto &ka = a.alongKnots(), &kb = b.alongKnots();
    for (std::size_t i=0; i<ka.size(); ++i) {
        const double x = (ka[i]-a.along().lo)/a.along().length();
        const double y = (kb[o.reverse ? kb.size()-1-i : i]-b.along().lo)/b.along().length();
        require(std::abs(x-(o.reverse ? 1-y : y))<=1.e-12, "Nodi NURBS lungo il bordo incompatibili.");
    }
    const auto ca = a.coefficients(), cb = b.coefficients();
    const double ratio = o.order ? speedRatio(a,b,o.reverse) : 1.;
    const double gauge = pole(a,0,0,{}).w/pole(b,0,o.reverse ? b.count()-1 : 0,{}).w;
    const auto &s = a.s;
    std::vector<Vec3> xyz;
    std::vector<double> weights;
    xyz.reserve(std::size_t(s.uPoleCount())*s.vPoleCount());
    weights.reserve(xyz.capacity());
    for (int u=0; u<s.uPoleCount(); ++u)
        for (int v=0; v<s.vPoleCount(); ++v) {
            xyz.push_back(s.pole(u,v));
            weights.push_back(s.weight(u,v));
        }
    // Impone in coordinate omogenee le derivate trasversali fino al terzo ordine.
    // Una sola scala per l'intero giunto conserva anche la derivata mista.
    // Il cambio di lato inverte gli ordini dispari.
    for (int i=0; i<a.count(); ++i) {
        cancellationPoint();
        const int other = o.reverse ? b.count()-1-i : i;
        const Vec3 origin = xyz[a.index(0,i)];
        std::array<Homogeneous,4> rows{};
        double scale = gauge;
        for (int k=0; k<=o.order; ++k) {
            Homogeneous rhs;
            for (int j=0; j<=std::min(k,b.degree()); ++j)
                rhs.add(pole(b,j,other,origin),scale*cb[k][j]);
            for (int j=0; j<k; ++j) rhs.add(rows[j],-ca[k][j]);
            auto &value = rows[k];
            value.add(rhs,1./ca[k][k]);
            require(std::isfinite(value.w) && value.w>0, "Pesi NURBS incompatibili con la continuità richiesta.");
            const int index = a.index(k,i);
            const auto next = origin+value.point/value.w;
            require(isFinite(next), "Polo non finito.");
            report.maxPoleShift = std::max(report.maxPoleShift,distance(xyz[index],next));
            require(report.maxPoleShift<=o.maxPoleShift, "Match Surface supera lo spostamento massimo dei poli.");
            xyz[index] = next;
            weights[index] = value.w;
            scale *= -ratio;
        }
    }
    if (std::all_of(weights.begin(),weights.end(),[](double w){return w==1.;})) weights.clear();
    return std::make_shared<const BSplineSurface>(s.uDegree(),s.vDegree(),s.uKnots(),s.vKnots(),
        s.uPoleCount(),s.vPoleCount(),std::move(xyz),std::move(weights),s.isUPeriodic(),s.isVPeriodic());
}

Vec3 normal(const Vec3 *d) {
    auto n = cross(d[3],d[1]);
    const double length = norm(n);
    require(length>1.e-12*norm(d[3])*norm(d[1]) && std::isfinite(length), "Giunto singolare.");
    return n/length;
}

void verify(const Side &before, const Side &a, const Side &b, const MatchOptions &o, MatchReport &report) {
    const auto &knots = a.alongKnots();
    for (int i=a.alongDegree(); i<a.count(); ++i) {
        cancellationPoint();
        if (knots[i]==knots[i+1]) continue;
        for (int j=0; j<=8; ++j) {
            double t = knots[i]+(knots[i+1]-knots[i])*(j/8.);
            if (j==8 && i+1<a.count()) t = std::nextafter(knots[i+1],knots[i]);
            t = (t-a.along().lo)/a.along().length();
            detail::checkMatchSample(a.s,a.uv(t),b.s,b.uv(o.reverse?1-t:t),
                                     a.axis ? Vec2{1,0} : Vec2{0,1},o,report);
            // Un accoppiamento invertito o una guida incompatibile può
            // produrre una piega fra le file modificate e quelle libere.
            const auto &k = a.knots();
            const double width = std::abs(k[a.high ? a.rows()-1 : a.degree()+1]-a.end());
            if (j%4==0) for (int step=0; step<=8; ++step) {
                Vec3 old[9],now[9];
                before.evaluate(t,width*step/8.,old);
                a.evaluate(t,width*step/8.,now);
                require(dot(normal(old),normal(now))>0, "Inversione locale. Controllare il verso degli estremi e la guida.");
            }
        }
    }
    detail::checkMatchLimits(o,report);
}
} // namespace

void detail::checkMatchSample(const Surface &a,Vec2 u,const Surface &b,Vec2 v,Vec2 tangent,
                              const MatchOptions &o,MatchReport &report) {
    Vec3 x[9],y[9];
    a.evaluate(u.x(),u.y(),2,x);
    b.evaluate(v.x(),v.y(),2,y);
    require(isFinite(x[0]) && isFinite(y[0]),"Punto del giunto non finito.");
    report.gap=std::max(report.gap,distance(x[0],y[0]));
    if (o.order==0) return;
    const auto nx = normal(x), ny = normal(y);
    report.angle = std::max(report.angle,std::atan2(norm(cross(nx,ny)),std::abs(dot(nx,ny)))*180/kPi);
    if (o.order<2) return;
    // Confronto della seconda forma nel riferimento mondo, come in
    // Giunzioni. Include il termine misto e la direzione lungo il bordo.
    const auto tensor = [](const Vec3 *d, Vec3 n) {
        const auto u=d[3], v=d[1];
        const double det=squaredNorm(cross(u,v)), f=dot(u,v);
        const auto du=(u*squaredNorm(v)-v*f)/det, dv=(v*squaredNorm(u)-u*f)/det;
        std::array<double,9> t{};
        for (int i=0;i<3;++i) for (int j=0;j<3;++j)
            t[3*i+j]=dot(n,d[6])*du[i]*du[j] + dot(n,d[2])*dv[i]*dv[j]
                    + dot(n,d[4])*(du[i]*dv[j]+dv[i]*du[j]);
        return t;
    };
    const auto left=tensor(x,nx), right=tensor(y,dot(nx,ny)<0 ? -ny : ny);
    double delta=0;
    for (int q=0;q<9;++q) delta=std::hypot(delta,left[q]-right[q]);
    require(std::isfinite(delta),"Curvatura non valutabile.");
    report.curvature = std::max(report.curvature,delta);
    if (o.order==3) {
        const auto edge=x[3]*tangent.x()+x[1]*tangent.y();
        const double rate=std::abs(transverseRate(a,u,nx,edge)-transverseRate(b,v,dot(nx,ny)<0?-ny:ny,edge));
        require(std::isfinite(rate),"Variazione di curvatura non valutabile.");
        report.rate=std::max(report.rate,rate);
    }
}

void detail::checkMatchLimits(const MatchOptions &o,const MatchReport &report) {
    require(report.gap<=o.tolerance && report.angle<=1.e-5 && report.curvature<=.001 && report.rate<=1.e-5,
            "Verifica del giunto fallita al livello di continuità richiesto.");
}


Body matchSurface(const Body &source, MatchBoundary moving, const Body &guide, MatchBoundary fixed,
                  const MatchOptions &o, MatchReport *report, BodyHistory *history) {
    require(o.order>=0 && o.order<=3 && std::isfinite(o.maxPoleShift) && o.maxPoleShift>0 &&
            std::isfinite(o.tolerance) && o.tolerance>=1.e-9 && o.tolerance<=.01, "Parametri Match Surface non validi.");
    require(o.planes.empty() || (o.regularize && o.sectionFairing),"Attivare la guida per sezioni prima di scegliere i piani.");
    require(&source!=&guide || moving.face!=fixed.face, "Scegliere due facce diverse.");
    const auto first=trace(source,moving),second=trace(guide,fixed);
    const auto a=side(first),b=side(second);
    MatchReport r;
    BSplineSurfacePtr support;
    if (a.axis<0 || b.axis<0) {
        support=detail::matchTrim(source,moving.face,first,second,o,r);
    } else {
        BSplineSurfacePtr left,right;
        commonBasis(a,b,o.reverse,left,right);
        if (a.rows()<=o.order+1 || a.degree()<o.order || (o.order==3 && a.rows()<8)) {
            left=refined(left?*left:a.s,a.axis,std::max(a.degree(),o.order==3?7:o.order+1),{});
        }
        // Su una sola campata alta localizza il jet di bordo con un nodo
        // interno C3. Nessun refit, la rete iniziale resta equivalente.
        if (o.order==3 && a.rows()==a.degree()+1 && a.degree()>=8) {
            const auto mid=a.across().lo+a.across().length()*.5;
            left=refined(left?*left:a.s,a.axis,a.degree(),{{mid,a.degree()-3}});
        }
        const Side start{left?*left:a.s,a.axis,a.high},target{right?*right:b.s,b.axis,b.high};
        support = matched(start,target,o,r);
        if (o.regularize) {
            support=regularizeSurface(source,moving.face,support,{},o.maxPoleShift,r.fair,a.axis,a.high,o.sectionFairing,o.planes,o.tolerance);
            r.maxPoleShift=std::max(r.maxPoleShift,r.fair.shift);
        }
        verify(start,{*support,a.axis,a.high},b,o,r);
    }
    Body result = editBodyFacesPoles(source,{{moving.face,{},support}},o.tolerance,history);
    if (report) *report = r;
    return result;
}
} // namespace ForgeCad::Kernel

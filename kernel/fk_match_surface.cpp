#include "fk_match_surface.h"
#include "fk_bspline_basis.h"
#include "fk_cancel.h"
#include "fk_classify_uv.h"
#include "fk_surface_tools.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace ForgeCad::Kernel {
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
    void evaluate(double t, double inset, Vec3 *d) const {
        const auto x = end() + (high ? -inset : inset);
        const auto y = along().lo + along().length()*t;
        s.evaluate(axis ? y : x, axis ? x : y, 2, d);
    }
    std::array<std::array<double,3>,3> coefficients() const {
        const int p = degree(), span = high ? rows()-1 : p;
        for (int i=0; i<=p; ++i)
            require(knots()[high ? rows()+i : i] == end(), "Match Surface richiede estremi NURBS bloccati.");
        std::vector<double> values(3*(p+1));
        detail::basisFunctionDerivatives(knots(),span,end(),p,std::min(2,p),values.data());
        std::array<std::array<double,3>,3> c{};
        for (int k=0;k<=std::min(p,2);++k)
            for (int j=0;j<=k;++j)
                c[k][j] = (high && k==1 ? -1. : 1.)*values[k*(p+1)+(high ? p-j : j)];
        return c;
    }
};

Side side(const Body &body, MatchBoundary ref) {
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
    const auto box = conservativePCurveBox(pc,edge.range);
    require(bool(box), "Rifilo del bordo non certificabile.");
    const Vec2 p = pc->point(edge.range.lo), q = pc->point(edge.range.hi);
    for (int axis : {0,1}) for (bool high : {false,true}) {
        Side a{*s,axis,high};
        const auto r = a.along();
        const double eps = 1.e-12*a.across().length();
        if (std::abs(box->lo[axis]-a.end())>eps || std::abs(box->hi[axis]-a.end())>eps) continue;
        if (std::abs(std::min(p[1-axis],q[1-axis])-r.lo)>1.e-12*r.length() ||
            std::abs(std::max(p[1-axis],q[1-axis])-r.hi)>1.e-12*r.length()) continue;
        require(!(axis ? s->isVPeriodic() : s->isUPeriodic()), "Lato periodico non modificabile.");
        return a;
    }
    throw std::domain_error("Selezionare un bordo naturale NURBS completo. Per un rifilo agire sulla superficie a monte.");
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
    // Impone in coordinate omogenee le derivate trasversali 0, 1, 2.
    // Una sola scala per l'intero giunto conserva anche la derivata mista.
    // Il cambio di lato inverte il primo ordine e conserva il secondo.
    for (int i=0; i<a.count(); ++i) {
        cancellationPoint();
        const int other = o.reverse ? b.count()-1-i : i;
        const Vec3 origin = xyz[a.index(0,i)];
        std::array<Homogeneous,3> rows{};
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
            Vec3 x[9], y[9];
            a.evaluate(t,0,x);
            b.evaluate(o.reverse ? 1-t : t,0,y);
            report.gap = std::max(report.gap,distance(x[0],y[0]));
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
            if (o.order==0) continue;
            const auto nx = normal(x), ny = normal(y);
            report.angle = std::max(report.angle,std::atan2(norm(cross(nx,ny)),std::abs(dot(nx,ny)))*180/kPi);
            if (o.order<2) continue;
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
        }
    }
    require(report.gap<=o.tolerance && report.angle<=1.e-5 && report.curvature<=.001,
            "Verifica del giunto fallita al livello di continuità richiesto.");
}
} // namespace

Body matchSurface(const Body &source, MatchBoundary moving, const Body &guide, MatchBoundary fixed,
                  const MatchOptions &o, MatchReport *report, BodyHistory *history) {
    require(o.order>=0 && o.order<=2 && std::isfinite(o.maxPoleShift) && o.maxPoleShift>0 &&
            std::isfinite(o.tolerance) && o.tolerance>=1.e-9 && o.tolerance<=.01, "Parametri Match Surface non validi.");
    require(&source!=&guide || moving.face!=fixed.face, "Scegliere due facce diverse.");
    const auto a = side(source,moving), b = side(guide,fixed);
    MatchReport r;
    const auto support = matched(a,b,o,r);
    verify(a,{*support,a.axis,a.high},b,o,r);
    Body result = editBodyFacesPoles(source,{{moving.face,{},support}},o.tolerance,history);
    if (report) *report = r;
    return result;
}
} // namespace ForgeCad::Kernel

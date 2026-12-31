#include "cad_shape_analysis_internal.h"
#include "fk_bspline_surface.h"
#include "fk_cancel.h"
#include "fk_classify_uv.h"
#include "fk_precision.h"
#include "fk_intersect.h"
#include <algorithm>
#include <cmath>

namespace ForgeCad {
namespace {
using namespace Kernel;
constexpr double gapLimit = 1e-5; // stessa soglia del semaforo, in mm
constexpr int sampleBudget = 32768;

struct Deviation {
    double gap = -1, angle = 0, curvature = 0, variation = -1;
    Vec3 point{};
    bool regular = false;
};

// Sezione normale perpendicolare alla tangente comune. A velocità
// unitaria l'accelerazione al contatto è normale. Si compensano quindi
// le componenti tangenziali di S'' prima di proiettare la derivata terza.
// Il confronto non dipende dalla velocità delle coordinate UV.
double transverseRate(const Surface &s, Vec2 uv, Vec3 normal, const Vec3 &edgeTangent) {
    Vec3 d[16];
    s.evaluate(uv.x(),uv.y(),3,d);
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

template<class Tangent>
Deviation measure(const Surface &a, Vec2 u, const Surface &b, Vec2 v, bool variation, const Tangent &tangent) {
    SurfaceCurvature s,t;
    Deviation d;
    const auto p = a.point(u.x(),u.y()), q = b.point(v.x(),v.y());
    if (!isFinite(p) || !isFinite(q)) return d;
    d.point = (p+q)*.5;
    d.gap = distance(p,q);
    if (!surfaceCurvature(a,u.x(),u.y(),s) || !surfaceCurvature(b,v.x(),v.y(),t)) return d;
    const double sign = dot(s.normal,t.normal) < 0 ? -1. : 1.;
    d.angle = std::atan2(norm(cross(s.normal,t.normal)),std::abs(dot(s.normal,t.normal)))*180/kPi;
    // Stesso riferimento mondo e stesso verso del normale anche a UV invertite.
    for (int i=0;i<3;++i) for (int j=0;j<3;++j) {
        const double delta = s.tensor[i][j]-sign*t.tensor[i][j];
        d.curvature = std::hypot(d.curvature,delta);
    }
    d.regular = std::isfinite(d.curvature) && std::isfinite(d.angle);
    if (variation && d.regular) {
        try {
            const Vec3 edge = normalized(tangent());
            const double rate = std::abs(transverseRate(a,u,s.normal,edge)-transverseRate(b,v,sign*t.normal,edge));
            if (std::isfinite(rate)) d.variation = rate;
        } catch (const std::exception &) {
            // Una singolarità del bordo non invalida la misura G0–G2.
        }
    }
    return d;
}

struct Maximum {
    double value = -1;
    Vec3 point{};
    void take(double number, Vec3 where) {
        if (number > value) {value = number; point = where;}
    }
    QString text() const {
        if (value < 0) return QStringLiteral("n.d.");
        return QString::number(value,'g',6);
    }
};

struct Joint {
    Maximum gap, angle, curvature, variation;
    int variationCount = 0;
    bool checkVariation = false;
    int total = 0, valid = 0;
    bool incomplete = false, noInterior = false;

    template<class Probe>
    void sample(std::vector<double> cuts, Interval range, const Probe &probe) {
        cuts.push_back(range.lo);
        cuts.push_back(range.hi);
        std::sort(cuts.begin(), cuts.end());
        cuts.erase(std::unique(cuts.begin(),cuts.end()),cuts.end());
        const auto evaluate = [&](double t) {
            if (overBudget()) return Deviation{};
            ++total;
            cancellationPoint();
            Deviation d;
            try { d = probe(t); }
            catch (const std::exception &) { incomplete = true; return d; }
            // La posizione resta misurabile anche a un polo singolare.
            gap.take(d.gap,d.point);
            if (!d.regular) { incomplete = true; return d; }
            ++valid;
            angle.take(d.angle,d.point);
            curvature.take(d.curvature,d.point);
            if (d.variation>=0) { variation.take(d.variation,d.point); ++variationCount; }
            return d;
        };
        // Conserva tutte le posizioni dell'analisi precedente, estremi inclusi.
        for (int i = 0; i <= 32; ++i) evaluate(range.lo + range.length()*(i/32.));
        for (std::size_t i = 1; i < cuts.size() && !overBudget(); ++i) {
            const double a = cuts[i-1], b = cuts[i];
            if (!(a >= range.lo && b <= range.hi && a < b)) continue;
            // Vicino ai nodi valutare entrambi i limiti. Un solo campione
            // sul nodo prenderebbe il lato scelto dal valutatore B-spline.
            const double h = (b-a)*1e-7;
            const double l = std::max(a+h,std::nextafter(a,b)), r = std::min(b-h,std::nextafter(b,a));
            if (i > 1) evaluate(a);
            // Due tagli distinti possono distare una o due unità di
            // rappresentazione. Non fonderli né saltare il solo punto interno.
            if (l > r) { noInterior = incomplete = true; continue; }
            if (l == r) { evaluate(l); continue; }
            const int parts = std::max(4,int(std::ceil(32*((b-a)/range.length()))));
            auto prev = evaluate(l);
            double left = l;
            for (int j = 1; j <= parts && !overBudget(); ++j) {
                const double right = j == parts ? r : a+(b-a)*j/parts;
                auto next = evaluate(right);
                const auto refine = [&](auto &&self, double lo, double hi, const Deviation &x,
                                        const Deviation &y, int depth) -> void {
                    if (depth >= 4 || overBudget() || !x.regular || !y.regular) return;
                    const double mid = lo + .5*(hi-lo);
                    if (mid <= lo || mid >= hi) return;
                    auto m = evaluate(mid);
                    if (!m.regular) return;
                    const auto bends = [](double a, double v, double b, double floor) {
                        return std::abs(v-(a+b)*.5) > .02*std::max({a,b,v,floor});
                    };
                    if (bends(x.gap,m.gap,y.gap,gapLimit) || bends(x.angle,m.angle,y.angle,1e-5)
                        || bends(x.curvature,m.curvature,y.curvature,1e-8)
                        || (x.variation>=0 && m.variation>=0 && y.variation>=0 &&
                            bends(x.variation,m.variation,y.variation,1e-10))) {
                        self(self,lo,mid,x,m,depth+1);
                        self(self,mid,hi,m,y,depth+1);
                    }
                };
                refine(refine,left,right,prev,next,0);
                left = right;
                prev = next;
            }
        }
    }

    bool overBudget() {
        if (total < sampleBudget) return false;
        incomplete = true;
        return true;
    }

    void publish(ShapeAnalysis &out, const QString &name, ShapeAnalysis::Border border,
                 double angleLimit, double curvatureLimit) const {
        const bool position = gap.value > gapLimit, tangent = angle.value > angleLimit;
        const bool bend = curvature.value > curvatureLimit;
        const auto &worst = position ? gap : tangent ? angle : curvature;
        QString state;
        if (position || tangent) {
            border.color = {1,.15f,.12f,1};
            state = position ? QStringLiteral("scarto di posizione") : QStringLiteral("salto di tangenza");
        } else if (bend) {
            border.color = {1,.65f,.05f,1};
            state = QStringLiteral("salto di curvatura");
        } else if (incomplete || !valid) {
            border.color = {.5f,.5f,.5f,1};
            state = QStringLiteral("verifica incompleta");
        } else {
            border.color = {.15f,.9f,.35f,1};
            state = QStringLiteral("regolare nei campioni");
        }
        if (worst.value >= 0 && (position || tangent || bend)) {
            const auto &p = worst.point;
            state += QStringLiteral(" in (%1, %2, %3) mm")
                .arg(p.x(),0,'g',8).arg(p.y(),0,'g',8).arg(p.z(),0,'g',8);
            if (incomplete) state += QStringLiteral(" · verifica incompleta");
        }
        if (noInterior) state += QStringLiteral(" (intervallo senza parametri interni rappresentabili)");
        out.report << QStringLiteral("%1 · %2 · G0 %3 mm · G1 %4° · G2 %5 mm⁻¹ · %6 campioni validi")
            .arg(name,state,gap.text(),angle.text(),curvature.text()).arg(valid);
        if (checkVariation && !position && !tangent && !bend && !incomplete && valid) {
            if (variationCount==valid) {
                const auto &p = variation.point;
                out.report.last() += QStringLiteral(" · Δ(dκ/ds) trasversale %1 mm⁻² in (%2, %3, %4) mm")
                    .arg(variation.text()).arg(p.x(),0,'g',8).arg(p.y(),0,'g',8).arg(p.z(),0,'g',8);
            } else {
                out.report.last() += QStringLiteral(" · variazione trasversale non determinata in tutti i campioni");
            }
        }
        out.borders.append(std::move(border));
    }
};

// Anche uno spigolo rettilineo senza nodi può attraversare molte
// campate del supporto. Trasporta i tagli UV nel parametro comune.
void supportCuts(const Surface &s, const Curve<2> &pc, Interval range, std::vector<double> &cuts, Joint &joint) {
    const auto spans = pc.breakpoints(range);
    cuts.insert(cuts.end(),spans.begin(),spans.end());
    if (s.type() != SurfaceType::BSpline) return;
    const auto *curve = dynamic_cast<const BSplineCurve<2> *>(&pc);
    const bool linear = pc.type() == CurveType::Line || (curve && curve->degree() == 1 && !curve->isRational());
    for (int axis : {0,1}) {
        const auto breaks = [&](Interval r) { return axis ? s.vBreakpoints(r) : s.uBreakpoints(r); };
        if (linear) {
            for (std::size_t i = 1; i < spans.size(); ++i) {
                cancellationPoint();
                const double a = spans[i-1], b = spans[i];
                const double x = pc.point(a)[axis], y = pc.point(b)[axis];
                if (x == y) continue;
                for (double k : breaks({std::min(x,y),std::max(x,y)}))
                    if (k > std::min(x,y) && k < std::max(x,y)) cuts.push_back(a+(b-a)*((k-x)/(y-x)));
            }
        } else {
            const auto domain = axis ? s.vDomain() : s.uDomain();
            const Vec2 normal(axis == 0 ? 1 : 0,axis == 1 ? 1 : 0);
            for (double k : breaks(domain)) {
                if (k <= domain.lo || k >= domain.hi) continue;
                cancellationPoint();
                if (cuts.size() > sampleBudget) {joint.incomplete = true; return;}
                const auto roots = planeRoots(pc,range,normal,k,0.);
                cuts.insert(cuts.end(),roots.parameters.begin(),roots.parameters.end());
                for (const auto &span : roots.coincident) {
                    cuts.push_back(span.lo);
                    cuts.push_back(span.hi);
                }
            }
        }
    }
}

template<class Point>
ShapeAnalysis::Border borderPoints(Interval range, const Point &point) {
    ShapeAnalysis::Border border;
    border.color = {.5f,.5f,.5f,1};
    for (int i=0;i<=32;++i) {
        auto p = point(range.lo+range.length()*(i/32.));
        border.points.append(QVector3D(p.x(),p.y(),p.z()));
    }
    return border;
}

struct Seam { int axis; double t; };

// Si possono saltare solo le campate già C2 (o C3) per costruzione.
std::vector<Seam> seams(const BSplineSurface &s, bool variation) {
    std::vector<Seam> result;
    for (int axis : {0,1}) {
        const auto &knots = axis ? s.vKnots() : s.uKnots();
        const int degree = axis ? s.vDegree() : s.uDegree();
        const auto domain = axis ? s.vDomain() : s.uDomain();
        for (std::size_t i=0; i<knots.size();) {
            std::size_t j=i+1;
            while (j<knots.size() && knots[i]==knots[j]) ++j;
            if (knots[i]>domain.lo && knots[i]<domain.hi && int(j-i)>=degree-(variation ? 2 : 1))
                result.push_back({axis,knots[i]});
            i=j;
        }
    }
    return result;
}

// Per le misure il dominio è quello delle SP-curve del B-rep. La mesh
// usata per disegnare linee e pettini non determina gli estremi del giunto.
std::vector<Interval> trimSeam(const Body &body, FaceId id, const BSplineSurface &s,
                               const FaceParameterClassifier &classifier, Seam seam, bool &unresolved) {
    const int axis = seam.axis;
    const Interval range = axis ? s.uDomain() : s.vDomain();
    const double period[] = {s.isUPeriodic() ? s.uPeriod() : 0., s.isVPeriodic() ? s.vPeriod() : 0.};
    const Vec2 normal(axis == 0 ? 1 : 0,axis == 1 ? 1 : 0);
    std::vector<double> cuts{range.lo, range.hi};
    for (auto loop : body.face(id).loops) for (auto f : body.finCycle(loop)) {
        cancellationPoint();
        const auto &fin = body.fin(f);
        const auto edgeRange = body.edge(fin.edge).range;
        if (!fin.pcurve) throw std::domain_error("Manca una curva di rifilo.");
        const auto &pc = *fin.pcurve;
        const auto cut = [&](double t) {
            double x = pc.point(t)[1-axis];
            if (!std::isfinite(x)) throw std::domain_error("Parametro del rifilo non finito.");
            if (double p = period[1-axis]; p > 0) x -= p*std::floor((x-range.lo)/p);
            if (range.lo < x && x < range.hi) cuts.push_back(x);
        };
        double start = seam.t, end = seam.t;
        if (double p = period[axis]; p > 0) {
            const auto box = conservativePCurveBox(fin.pcurve,edgeRange);
            if (!box) throw std::domain_error("Estensione del rifilo periodico non determinabile.");
            start += p*std::ceil((box->lo[axis]-seam.t)/p);
            end = box->hi[axis];
            if (start+p <= start || (end-start)/p > sampleBudget)
                throw std::domain_error("Troppi periodi del rifilo.");
        }
        for (double offset = start; offset <= end;) {
            const auto roots = planeRoots(pc,edgeRange,normal,offset,0.);
            for (double t : roots.parameters) cut(t);
            for (const auto &span : roots.coincident) {cut(span.lo); cut(span.hi);}
            if (!(period[axis] > 0 && offset+period[axis] > offset)) break;
            offset += period[axis];
        }
    }
    std::sort(cuts.begin(),cuts.end());
    cuts.erase(std::unique(cuts.begin(),cuts.end()),cuts.end());
    std::vector<Interval> spans;
    for (std::size_t i=1; i<cuts.size(); ++i) {
        const double a = cuts[i-1], b = cuts[i], t = a+.5*(b-a);
        const auto location = [&](double x) {
            return classifier.classify(axis ? Vec2(x,seam.t) : Vec2(seam.t,x));
        };
        // Il rifilo può cadere sul double precedente il limite del supporto.
        // Se entrambi gli estremi sono sul bordo, non resta alcun parametro
        // interno. Negli altri casi segnala il dubbio e conserva gli altri tratti.
        if (!(a<t && t<b)) {
            if (location(a)!=PointLocation::Boundary || location(b)!=PointLocation::Boundary) unresolved = true;
            continue;
        }
        // Un tratto coincidente con il contorno non ha due lati interni.
        if (location(t) == PointLocation::Inside) spans.push_back({a,b});
    }
    return spans;
}

void internalJoints(const Body &body, int faceId, double angle, double curvature, ShapeAnalysis &out, bool variation) {
    for (auto id : body.faces()) {
        if (faceId >= 0 && id.index != faceId) continue;
        const auto *s = dynamic_cast<const BSplineSurface *>(body.face(id).surface.get());
        if (!s) continue;
        const auto joints = seams(*s,variation);
        if (joints.empty()) continue;
        const FaceParameterClassifier classifier(body,id,linearResolution());
        for (const auto &seam : joints) {
            cancellationPoint();
            const int axis = seam.axis;
            const double k = seam.t;
            const auto domain = axis ? s->vDomain() : s->uDomain();
            const double a = std::nextafter(k,domain.lo), b = std::nextafter(k,domain.hi);
            const auto uv = [axis](double value, double t) { return axis ? Vec2(t,value) : Vec2(value,t); };
            const QString name = QStringLiteral("F%1 · %2=%3").arg(id.index).arg(axis ? "V" : "U").arg(k,0,'g',12);
            try {
                bool unresolved = false;
                const auto spans = trimSeam(body,id,*s,classifier,seam,unresolved);
                if (unresolved) out.report << name+QStringLiteral(" · verifica incompleta · rifili senza parametri interni rappresentabili");
                for (auto span : spans) {
                    const auto cuts = axis ? s->uBreakpoints(span) : s->vBreakpoints(span);
                    Joint joint;
                    joint.checkVariation = variation;
                    joint.sample(cuts,span,[&](double t) {
                        return measure(*s,uv(a,t),*s,uv(b,t),variation,[&] {
                            Vec3 jet[4];
                            s->evaluate(uv(k,t).x(),uv(k,t).y(),1,jet);
                            return jet[axis ? 2 : 1];
                        });
                    });
                    auto border = borderPoints(span,[&](double t) {return s->point(uv(k,t).x(),uv(k,t).y());});
                    joint.publish(out,name,std::move(border),angle,curvature);
                }
            } catch (const std::exception &error) {
                out.report << name+QStringLiteral(" · verifica incompleta · ")+QString::fromUtf8(error.what());
            }
        }
    }
}
Joint measureEdge(const Body &body, const Edge &e, bool variation) {
    const auto &f1 = body.fin(e.forward), &f2 = body.fin(e.backward);
    const auto &s1 = body.face(body.finFace(e.forward)).surface, &s2 = body.face(body.finFace(e.backward)).surface;
    Joint joint;
    joint.checkVariation = variation;
    if (s1 && s2 && f1.pcurve && f2.pcurve) {
        auto cuts = e.curve->breakpoints(e.range);
        try {
            supportCuts(*s1,*f1.pcurve,e.range,cuts,joint);
            supportCuts(*s2,*f2.pcurve,e.range,cuts,joint);
        } catch (const std::exception &) { joint.incomplete = true; }
        joint.sample(std::move(cuts),e.range,[&](double t) {
            return measure(*s1,f1.pcurve->point(t),*s2,f2.pcurve->point(t),variation,
                           [&] { return e.curve->derivative(t); });
        });
    }
    return joint;
}
} // namespace

ShapeAnalysis analyzePreviewJoints(const ExtrusionObject &object, const QVector<int> &visibleFaces) {
    ShapeAnalysis out;
    if (!object.forgeBody) return out;
    const auto &body = *object.forgeBody;
    constexpr double angleLimit = .1, curvatureLimit = .001;
    int total = 0, broken = 0, bent = 0, uncertain = 0, regular = 0;
    QString detail;
    int priority = -1;
    double peak = -1;
    for (auto id : body.edges()) {
        cancellationPoint();
        const auto &e = body.edge(id);
        if (!e.curve || !body.contains(e.forward) || !body.contains(e.backward)) continue;
        const auto a=body.finFace(e.forward), b=body.finFace(e.backward);
        if (a==b || !body.contains(a) || !body.contains(b)) continue;
        if (!visibleFaces.isEmpty() && (!visibleFaces.contains(a.index) || !visibleFaces.contains(b.index))) continue;
        const auto joint = measureEdge(body,e,false);
        ShapeAnalysis result;
        const auto name = QStringLiteral("E%1").arg(id.index);
        auto border = borderPoints(e.range,[&](double t){return e.curve->point(t);});
        joint.publish(result,name,std::move(border),angleLimit,curvatureLimit);
        const auto &line = result.borders.first();
        for (qsizetype i=1; i<line.points.size(); ++i) {
            out.lines.append({line.points[i-1],line.color});
            out.lines.append({line.points[i],line.color});
        }
        ++total;
        int level = 0;
        double value = joint.curvature.value;
        if (joint.gap.value>gapLimit) { ++broken; level=4; value=joint.gap.value; }
        else if (joint.angle.value>angleLimit) { ++broken; level=3; value=joint.angle.value; }
        else if (joint.curvature.value>curvatureLimit) { ++bent; level=2; }
        else if (joint.incomplete || !joint.valid) { ++uncertain; level=1; }
        else ++regular;
        if (level>priority || (level==priority && value>peak)) {
            priority=level;
            peak=value;
            detail=result.report.first();
        }
    }
    if (total) {
        out.report << QStringLiteral("Giunti %1 · Entro soglia %2 · Salti G0/G1 %3 · Salti G2 %4 · Incerti %5.")
            .arg(total).arg(regular).arg(broken).arg(bent).arg(uncertain) << QLatin1Char('\n')+detail;
    } else {
        out.report << QStringLiteral("Nessun bordo condiviso tra facce visibili. Usa i pettini per controllare l’interno.");
    }
    return out;
}

ShapeAnalysis analyzeJoints(const ExtrusionObject &object, double angleTolerance, double curvatureTolerance, int faceId, bool variation) {
    ShapeAnalysis out;
    if (!object.forgeBody) return out;
    const auto &body = *object.forgeBody;
    for (auto id : body.edges()) {
        cancellationPoint();
        const auto &e = body.edge(id);
        if (!e.curve || !touchesAnalysisFace(body,e,faceId)) continue;
        auto border = borderPoints(e.range,[&](double t){return e.curve->point(t);});
        const QString name = QStringLiteral("E%1").arg(id.index);
        if (!body.contains(e.forward) || !body.contains(e.backward)
            || !body.contains(body.finFace(e.forward)) || !body.contains(body.finFace(e.backward))) {
            out.borders.append(std::move(border));
            out.report << name+QStringLiteral(" · bordo libero");
            continue;
        }
        const Joint joint = measureEdge(body,e,variation);
        joint.publish(out,name,std::move(border),angleTolerance,curvatureTolerance);
    }
    try {
        internalJoints(body,faceId,angleTolerance,curvatureTolerance,out,variation);
    } catch (const std::exception &error) {
        out.report << QStringLiteral("Verifica incompleta dei nodi interni. %1").arg(QString::fromUtf8(error.what()));
    }
    return out;
}
} // namespace ForgeCad

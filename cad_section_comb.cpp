#include "cad_shape_analysis.h"
#include "fk_boolean.h"
#include "fk_cancel.h"
#include "fk_classify.h"
#include "fk_intersect.h"
#include "fk_sheet.h"
#include "fk_surface_algo.h"
#include <algorithm>
#include <cmath>

namespace ForgeCad {
namespace {
using namespace Kernel;

// Il box conservativo di un cerchio si estende del raggio anche lungo
// l'asse. Per posizionare il cursore su piani e superfici estruse usiamo
// invece punti dei contorni. Il taglio si calcola sempre sul corpo intero.
Box sliderBox(const Body &body, FaceId id, const Box &bound) {
    const auto &face = body.face(id);
    const auto type = face.surface->type();
    if (type!=SurfaceType::Plane && type!=SurfaceType::Cylinder && type!=SurfaceType::Extrusion)
        return bound;
    Box box;
    for (auto loop : face.loops) for (auto fin : body.finCycle(loop)) {
        const auto &edge = body.edge(body.fin(fin).edge);
        const int n = edge.curve->type()==CurveType::Line ? 1 : 32;
        for (int i=0; i<=n; ++i)
            box.add(edge.curve->point(edge.range.lo + edge.range.length()*(double(i)/n)));
    }
    return box.isEmpty() ? bound : box;
}

struct Tooth {
    Vec3 point, direction;
    double curvature = 0;
    bool extremum = false, inflection = false;
};

// La curva d'intersezione serve a trovare i punti, non a stimare la
// curvatura dalle derivate del fit. La curvatura normale è la proiezione
// della curvatura della sezione sulla normale della superficie (Meusnier).
bool sectionTooth(const Surface &surface, const Vec3 &point, const Vec3 &axis,
                  double tolerance, Tooth &sample) {
    SurfaceProjection uv;
    SurfaceCurvature s;
    if (!isFinite(point) || !projectPointWithin(surface,point,tolerance,uv) ||
        !surfaceCurvature(surface,uv.u,uv.v,s)) return false;
    const Vec3 tangent = cross(axis,s.normal);
    const double sine = norm(tangent);
    if (!(sine > 1e-8)) return false; // piano tangente, direzione indeterminata
    const Vec3 t = tangent/sine;
    double normal = 0;
    for (int i=0; i<3; ++i) for (int j=0; j<3; ++j)
        normal += t[i]*s.tensor[i][j]*t[j];
    sample = {point, cross(t,axis), normal/sine};
    return std::isfinite(sample.curvature);
}

// Il fit del kernel può contenere migliaia di nodi anche su un solo
// tratto regolare. Distribuiamo i denti per lunghezza di corda cumulata,
// addensandoli alle estremità. I punti sono poi valutati sulla curva.
std::vector<double> stations(const BodySectionCurve &piece, int count) {
    auto params = piece.curve->breakpoints(piece.range);
    for (int i=0; i<=count; ++i)
        params.push_back(piece.range.lo + piece.range.length()*(double(i)/count));
    std::sort(params.begin(),params.end());
    params.erase(std::unique(params.begin(),params.end()),params.end());
    std::vector<double> length(params.size());
    auto last = piece.curve->point(params.front());
    for (size_t i=1; i<params.size(); ++i) {
        const auto p = piece.curve->point(params[i]);
        length[i] = length[i-1]+distance(p,last);
        last = p;
    }
    std::vector<double> result;
    if (!(length.back()>0) || !std::isfinite(length.back())) return result;
    for (int i=0; i<=count; ++i) {
        const double f = (i+.01)/(count+.02);
        const double target = .5*(1-std::cos(kPi*f))*length.back();
        const auto it = std::upper_bound(length.begin(),length.end(),target);
        if (it==length.end()) break;
        const auto j = size_t(it-length.begin());
        const double u = (target-length[j-1])/(length[j]-length[j-1]);
        result.push_back(params[j-1]+u*(params[j]-params[j-1]));
    }
    return result;
}

struct Profile {
    int face;
    std::vector<Tooth> teeth;
};

// Isteresi locale solo per i marcatori. Nessuna modifica delle misure
// né delle tolleranze geometriche. Un pianerottolo conta una sola volta.
bool markChanges(std::vector<Tooth> &path, int &turns, int &flips) {
    double peak = 0;
    for (const auto &q : path) peak = std::max(peak,std::abs(q.curvature));
    double length = 0;
    for (size_t i=1; i<path.size(); ++i) length+=distance(path[i].point,path[i-1].point);
    // Per un arco quasi rettilineo la freccia è circa |κ| L² / 8.
    // Evita di amplificare altezze sotto la risoluzione del documento.
    if (!(length>0) || peak*length*length<=8*linearResolution()) return false;
    const double band = std::max(8*linearResolution()/(length*length),peak*1e-5);
    int trend = 0, sign = 0;
    size_t high = 0, low = 0, last = 0;
    for (size_t i=0; i<path.size(); ++i) {
        const double k = path[i].curvature;
        if (std::abs(k)>band) {
            const int next = k>0 ? 1 : -1;
            if (sign && next!=sign) {
                ++flips;
                path[std::abs(path[last].curvature)<std::abs(k) ? last : i].inflection = true;
            }
            sign = next;
            last = i;
        }
        if (k>path[high].curvature) high=i;
        if (k<path[low].curvature) low=i;
        if (trend>=0 && path[high].curvature-k>band) {
            if (trend>0) { path[high].extremum=true; ++turns; }
            trend=-1;
            low=i;
        } else if (trend<=0 && k-path[low].curvature>band) {
            if (trend<0) { path[low].extremum=true; ++turns; }
            trend=1;
            high=i;
        }
    }
    return true;
}

QVector3D displayPoint(const Vec3 &v) { return {float(v.x()),float(v.y()),float(v.z())}; }
} // namespace

ShapeAnalysis analyzeSectionComb(const ExtrusionObject &object, const PreviewInspectionOptions &settings,
                                 const QVector<int> &visibleFaces) {
    ShapeAnalysis out;
    if (!object.forgeBody || !settings.section()) return out;
    if (!std::isfinite(settings.scale) || settings.scale<0 ||
        (settings.reference && (!(settings.reference->scale>0) || !std::isfinite(settings.reference->scale))))
        throw std::invalid_argument("Scala pettine non valida");
    const Body &body = *object.forgeBody;
    Box box, bounds;
    const auto visible = [&](FaceId id) { return visibleFaces.isEmpty() || visibleFaces.contains(id.index); };
    for (auto id : body.faces()) {
        cancellationPoint();
        if (!visible(id)) continue;
        const auto bound = faceBox(body,id);
        bounds.add(bound);
        if (!settings.reference && !settings.sectionCoordinate) box.add(sliderBox(body,id,bound));
    }
    if (box.isEmpty()) box=bounds;
    if (box.isEmpty()) { out.report << QStringLiteral("Nessuna faccia visibile."); return out; }
    const int axis = int(settings.lines)-int(PreviewInspectionOptions::Lines::SectionX);
    Vec3 normal{}, along{}, origin = .5*(bounds.lo+bounds.hi);
    normal[axis] = 1;
    along[(axis+1)%3] = 1;
    origin[axis] = settings.reference ? settings.reference->coordinate : settings.sectionCoordinate.value_or(
        box.lo[axis]+(box.hi[axis]-box.lo[axis])*std::clamp(settings.sectionPercent,1,99)/100.);
    if (!isFinite(origin) || !std::isfinite(bounds.diagonal()))
        throw std::invalid_argument("Piano di sezione non valido");
    out.report << QStringLiteral("%1 = %2 mm.").arg(QStringLiteral("XYZ").at(axis)).arg(origin[axis],0,'g',9);
    const Body plane = makePlaneSheet(Frame3(origin,normal,along),2*std::max(1.,bounds.diagonal()));
    BooleanOptions options;
    options.threads = 1;
    std::vector<Profile> paths;
    int skipped = 0, uncertain = 0, budget = 8192;
    const auto sections = bodySectionCurvesWithOrigins(plane,body,options);
    const int pieces = int(std::count_if(sections.begin(),sections.end(),[&](const auto &s) {
        return visible(s.secondFace) && !s.coincident && !s.tangent;
    }));
    const int requested = std::clamp(settings.density,1,16)*20;
    const int samples = std::clamp(budget/std::max(1,pieces)-1,4,requested);
    for (const auto &piece : sections) {
        cancellationPoint();
        if (!visible(piece.secondFace)) continue;
        if (piece.coincident || piece.tangent || !piece.curve || !body.contains(piece.secondFace)
            || !(piece.range.length()>0)) { ++skipped; continue; }
        const auto &face = body.face(piece.secondFace);
        const auto params = stations(piece,samples);
        if (params.size()<2) { ++skipped; continue; }
        bool start = true;
        for (const double t : params) {
            cancellationPoint();
            if (!budget) break;
            --budget;
            Tooth q;
            try {
                const auto p = piece.curve->point(t);
                if (std::abs(p[axis]-origin[axis])>options.tolerance ||
                    !sectionTooth(*face.surface,p,normal,options.tolerance,q)) {
                    ++uncertain; start=true; continue;
                }
            } catch (const std::exception &) {
                ++uncertain; start=true; continue;
            }
            if (start) paths.push_back({piece.secondFace.index,{}});
            start=false;
            paths.back().teeth.push_back(q);
        }
        if (!budget) break;
    }
    int turns = 0, flips = 0, count = 0, peakFace = -1;
    Vec3 peakPoint;
    double peak = -1;
    bool resolvedBend = false;
    Box extent;
    for (auto &path : paths) {
        if (path.teeth.size()<2) { ++uncertain; continue; }
        ++count;
        if (markChanges(path.teeth,turns,flips)) resolvedBend=true;
        for (const auto &q : path.teeth) {
            extent.add(q.point);
            if (std::abs(q.curvature)>peak) {
                peak = std::abs(q.curvature); peakPoint = q.point; peakFace = path.face;
            }
        }
    }
    if (!count) out.report << QStringLiteral("Nessun tratto trasversale. Sposta il piano o cambia asse.");
    else {
        auto trace = std::make_shared<SectionTrace>();
        trace->coordinate = origin[axis];
        const double scale = settings.reference ? settings.reference->scale
            : settings.scale>0 ? settings.scale : (resolvedBend ? .12*extent.diagonal()/peak : 1.);
        trace->scale = scale;
        const QVector4D oldColor(.63f,1,.28f,1);
        if (settings.reference) out.grid = settings.reference->outline;
        const QVector4D cyan(.1f,.9f,1,1), amber(1,.55f,.08f,1), pink(1,.2f,.75f,1);
        // Il campionamento per la misura resta fitto. Disegnare tutti i
        // denti coprirebbe il profilo, soprattutto sulle facce corte.
        const double pitch = extent.diagonal()/(18.*std::clamp(settings.density,1,16));
        const double mark = .004*extent.diagonal();
        for (const auto &path : paths) {
            if (path.teeth.size()<2) continue;
            QVector3D previous, previousTip;
            Vec3 lastTooth;
            bool have = false;
            for (const auto &q : path.teeth) {
                const auto p = displayPoint(q.point);
                const Vec3 end = q.point - (q.curvature*scale)*q.direction;
                const auto tip = displayPoint(end);
                const auto &color = q.inflection ? pink : q.extremum ? amber : cyan;
                if (!have || q.extremum || q.inflection || distance(q.point,lastTooth)>=pitch || &q==&path.teeth.back()) {
                    out.lines.append({p,color}); out.lines.append({tip,color});
                    lastTooth=q.point;
                }
                // Al flesso il dente può avere lunghezza nulla. La crocetta
                // distingue il marcatore dalla lunghezza misurata.
                if (q.inflection || q.extremum) {
                    const Vec3 center = q.inflection ? q.point : end;
                    const Vec3 t = cross(normal,q.direction);
                    for (const Vec3 &axis : {t+q.direction,t-q.direction}) {
                        out.lines.append({displayPoint(center-mark*axis),color});
                        out.lines.append({displayPoint(center+mark*axis),color});
                    }
                }
                if (have) {
                    trace->outline.append({previous,oldColor}); trace->outline.append({p,oldColor});
                    trace->outline.append({previousTip,oldColor}); trace->outline.append({tip,oldColor});
                    out.grid.append({previous,cyan}); out.grid.append({p,cyan});
                    out.lines.append({previousTip,color}); out.lines.append({tip,color});
                }
                previous=p; previousTip=tip; have=true;
            }
        }
        out.section = std::move(trace);
        out.report << QStringLiteral("Tratti %1 · Estremi interni %2 · Cambi di segno %3. "
                                     "Picco |κ| %4 mm⁻¹ su F%5 in (%6, %7, %8) mm. Scala %9 mm².")
            .arg(count).arg(turns).arg(flips).arg(peak,0,'g',6).arg(peakFace)
            .arg(peakPoint.x(),0,'g',6).arg(peakPoint.y(),0,'g',6).arg(peakPoint.z(),0,'g',6).arg(scale,0,'g',5);
    }
    if (skipped || uncertain || !budget)
        out.report << QStringLiteral("Parziale. Tratti esclusi %1, campioni incerti %2.").arg(skipped).arg(uncertain);
    if (samples<requested && budget) out.report << QStringLiteral("Densità ridotta per il numero di tratti.");
    if (!budget) out.report << QStringLiteral("Raggiunto il limite di campionamento.");
    return out;
}
} // namespace ForgeCad

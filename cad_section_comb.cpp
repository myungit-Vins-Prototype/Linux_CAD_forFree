#include "fk_section_comb.h"
#include "cad_shape_analysis.h"
#include "cad_section_peak.h"
#include <set>
#include "fk_boolean.h"
#include "fk_cancel.h"
#include "fk_classify.h"
#include "fk_classify_uv.h"
#include <limits>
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

struct CombPath {
    int face;
    std::vector<SectionTooth> teeth;
};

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
    using Lines=PreviewInspectionOptions::Lines;
    FairingPlane cut;
    if (settings.lines==Lines::Oblique) cut={3,0.,settings.azimuth,settings.elevation};
    else cut.axis=int(settings.lines)-int(Lines::SectionX);
    const auto normal=sectionNormal(cut);
    double lo=0,hi=0;
    for (int i=0;i<3;++i) {
        const double a=box.lo[i]*normal[i],b=box.hi[i]*normal[i];
        lo+=std::min(a,b);
        hi+=std::max(a,b);
    }
    cut.coordinate=settings.reference ? settings.reference->coordinate : settings.sectionCoordinate.value_or(
        lo+(hi-lo)*std::clamp(settings.sectionPercent,1,99)/100.);
    if (!cut.valid() || !std::isfinite(bounds.diagonal())) throw std::invalid_argument("Piano di sezione non valido");
    const auto label=cut.axis==3 ? QStringLiteral("Obliquo · azimut %1° · elevazione %2° · d").arg(cut.azimuth).arg(cut.elevation)
                                  : QString(QStringLiteral("XYZ").at(cut.axis));
    out.report << QStringLiteral("%1 = %2 mm.").arg(label).arg(cut.coordinate,0,'g',9);
    const Body plane=makePlaneSheet(sectionFrame(cut,bounds),2*std::max(1.,bounds.diagonal()));
    BooleanOptions options;
    options.threads = 1;
    std::vector<CombPath> paths;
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
        const auto params = sectionStations(piece,samples);
        if (params.size()<2) { ++skipped; continue; }
        bool start = true;
        for (const double t : params) {
            cancellationPoint();
            if (!budget) break;
            --budget;
            SectionTooth q;
            try {
                const auto p = piece.curve->point(t);
                if (std::abs(dot(normal,p)-cut.coordinate)>options.tolerance ||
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
        if (markSectionChanges(path.teeth,turns,flips)) resolvedBend=true;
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
        trace->coordinate = cut.coordinate;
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
        // Mantieni il pettine campionato. Su una NURBS con misura
        // completa sostituisci solo i marcatori dei cambi di segno.
        std::set<int> verified;
        if (settings.verifySectionInflections) {
            std::set<int> checked;
            for (const auto &path:paths) {
                if (path.teeth.size()<2 || !checked.insert(path.face).second) continue;
                const FaceId id(path.face);
                const auto *s=dynamic_cast<const BSplineSurface *>(body.face(id).surface.get());
                if (!s) continue;
                auto roots=Kernel::detail::sectionInflections(*s,Kernel::detail::supportSpans(*s),normal,cut.coordinate);
                if (!roots.complete) {
                    out.report << QStringLiteral("F%1 · flessi indeterminati, marcatori campionati.").arg(path.face);
                    continue;
                }
                verified.insert(path.face);
                FaceParameterClassifier clip(body,id,options.tolerance);
                std::vector<Vec3> points;
                int boundary=0;
                for (auto uv:roots.roots) {
                    auto where=clip.classify(uv);
                    if (where==PointLocation::Inside) points.push_back(s->point(uv.x(),uv.y()));
                    if (where==PointLocation::Boundary) ++boundary;
                }
                double nearest=std::numeric_limits<double>::infinity();
                const Vec3 a=normalized(cross(normal,std::abs(normal.z())<.9 ? Vec3{0,0,1} : Vec3{1,0,0}));
                const auto b=cross(normal,a);
                for (size_t i=0;i<points.size();++i) {
                    const auto &p=points[i];
                    for (size_t j=0;j<i;++j) nearest=std::min(nearest,distance(p,points[j]));
                    for (const auto &axis:{a+b,a-b}) {
                        out.lines.append({displayPoint(p-mark*axis),pink});
                        out.lines.append({displayPoint(p+mark*axis),pink});
                    }
                }
                QString message=QStringLiteral("F%1 · flessi interni verificati %2").arg(path.face).arg(points.size());
                if (std::isfinite(nearest))
                    message+=QStringLiteral(" · distanza minima 3D %1 mm").arg(nearest,0,'g',6);
                if (boundary) message+=QStringLiteral(" · esclusi sul rifilo %1").arg(boundary);
                out.report << message+QStringLiteral(".");
            }
        }
        for (const auto &path : paths) {
            if (path.teeth.size()<2) continue;
            QVector3D previous, previousTip;
            Vec3 lastTooth;
            bool have = false;
            for (const auto &q : path.teeth) {
                const auto p = displayPoint(q.point);
                const Vec3 end = q.point - (q.curvature*scale)*q.direction;
                const auto tip = displayPoint(end);
                const bool inflection=q.inflection && !verified.count(path.face);
                const auto &color = inflection ? pink : q.extremum ? amber : cyan;
                if (!have || q.extremum || inflection || distance(q.point,lastTooth)>=pitch || &q==&path.teeth.back()) {
                    out.lines.append({p,color}); out.lines.append({tip,color});
                    lastTooth=q.point;
                }
                // Al flesso il dente può avere lunghezza nulla. La crocetta
                // distingue il marcatore dalla lunghezza misurata.
                if (inflection || q.extremum) {
                    const Vec3 center = inflection ? q.point : end;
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
        out.report << QStringLiteral("Tratti %1 · Estremi interni %2 · Cambi di segno %3 (campionati). "
                                     "Picco campionato |κ| %4 mm⁻¹ su F%5 in (%6, %7, %8) mm. Scala %9 mm².")
            .arg(count).arg(turns).arg(flips).arg(peak,0,'g',6).arg(peakFace)
            .arg(peakPoint.x(),0,'g',6).arg(peakPoint.y(),0,'g',6).arg(peakPoint.z(),0,'g',6).arg(scale,0,'g',5);
    }
    if (settings.verifySectionPeak) {
        std::set<int> checked;
        for (const auto &path:paths) {
            if (!checked.insert(path.face).second) continue;
            const auto &face=body.face(FaceId(path.face));
            const auto *s=dynamic_cast<const BSplineSurface *>(face.surface.get());
            if (!s) continue;
            const auto maximum=Kernel::detail::sectionPeak(*s,Kernel::detail::supportSpans(*s),normal,
                                                           {cut.coordinate,cut.coordinate});
            out.report << QStringLiteral("F%1 · massimo |κ| sul supporto NURBS senza rifili · %2.")
                              .arg(path.face).arg(sectionPeakText(maximum));
        }
    }
    if (skipped || uncertain || !budget)
        out.report << QStringLiteral("Parziale. Tratti esclusi %1, campioni incerti %2.").arg(skipped).arg(uncertain);
    if (samples<requested && budget) out.report << QStringLiteral("Densità ridotta per il numero di tratti.");
    if (!budget) out.report << QStringLiteral("Raggiunto il limite di campionamento.");
    return out;
}
} // namespace ForgeCad

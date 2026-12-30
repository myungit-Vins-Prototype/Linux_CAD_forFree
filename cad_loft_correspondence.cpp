#include "cad_loft_correspondence.h"
#include "cad_curve_solver.h"
#include "cad_datum.h"
#include "cad_features.h"
#include "cad_forge.h"
#include "cad_kernel.h"
#include <cmath>
#include <stdexcept>
namespace ForgeCad {
using namespace Kernel;
std::vector<LoftSection> resolveLoftSections(const ExtrusionObject &d, int owner, const QVector<SketchObject> &sketches,
                                             const QVector<ExtrusionObject> &bodies) {
    if (owner < 0)
        owner = bodies.size();
    QVector<GeometryRef> refs = d.loftSections;
    if (refs.isEmpty())
        for (int index : d.loftSketches) {
            GeometryRef ref;
            ref.kind = 7;
            ref.index = index;
            ref.element = {-1, -1, -1};
            refs.append(ref);
        }
    std::vector<LoftSection> result;
    for (int k = 0; k < refs.size(); ++k) {
        auto ref = refs[k];
        if(ref.kind==7 && ref.index>=0 && ref.index<sketches.size()) {
            const auto &sketch=sketches[ref.index];
            int point=-1,count=0;
            if(ref.element.kind==-1 && forgeSketchSegments(sketch).empty()) {
                for(int i=0;i<sketch.curves.size();++i)
                    if(sketch.curves[i].tool==DrawingTool::Point && isSketchEntityVisible(sketch,1,i,false)){point=i;++count;}
                if(count==1)ref.element={1,point,0};
            }
            if(ref.element.kind==1 && ref.element.element>=0 && ref.element.element<sketch.curves.size()
                && sketch.curves[ref.element.element].tool==DrawingTool::Point) {
                ref.kind=6;ref.element.point=0;
            }
        }
        LoftSection section;
        const auto fail = [&](QString message) {
            throw std::domain_error((message + QStringLiteral(" [[loft-section=%1]]").arg(k)).toStdString());
        };
        if (ref.kind == 7 || ref.kind == 6) {
            if (ref.index < 0 || ref.index >= sketches.size())
                fail(QStringLiteral("Lo schizzo della sezione non esiste piu'."));
            if (ref.element.kind >= 0 &&
                !isSketchEntityVisible(sketches[ref.index], ref.element.kind, ref.element.element, false))
                fail(QStringLiteral("Un'entita' di costruzione non e' una sezione."));
        }
        if(geometryRefRoles(ref,sketches)&DatumRolePoint) {
            ResolvedRef resolved;QString error;
            if(!resolveGeometryRef(ref,owner,sketches,bodies,resolved,&error) || !resolved.hasPoint)fail(error);
            section.point=resolved.point;
            if(ref.kind==6){double height;forgeSketchFrame(sketches[ref.index],0.0,section.frame,height);}
        } else if (ref.kind == 7) {
            const auto &sketch = sketches.at(ref.index);
            if (sketch.datumPlane >= owner)
                fail(QStringLiteral("Una sezione sta su un piano successivo."));
            // Anche una singola entità scelta mantiene il piano esatto dello schizzo.
            section.frame = sketchAxes(sketch);
            const int index = ref.element.element;
            if (ref.element.kind == -1 || ref.isSketchChain()) {
                std::vector<ProfileSegment> pieces;
                if (ref.isSketchChain()) {
                    SketchPathRef selection;
                    selection.sketch = ref.index;
                    if (ref.sketchChain.size() < 2) fail(QStringLiteral("Scegli almeno due tratti."));
                    for (const auto &member : ref.sketchChain) {
                        const int id = member.element;
                        if ((member.kind != 0 && member.kind != 1) || id < 0
                            || id >= (member.kind == 0 ? sketch.segments.size() : sketch.curves.size())
                            || !isSketchEntityVisible(sketch, member.kind, id, false))
                            fail(QStringLiteral("Un tratto della sezione manca o è di costruzione."));
                        auto &indices = member.kind == 0 ? selection.segments : selection.curves;
                        if (indices.contains(id)) fail(QStringLiteral("Tratto ripetuto nella sezione."));
                        indices.append(id);
                    }
                    std::vector<SketchPathSource> sources;
                    pieces = forgeSketchSegments(sketchPathSubset(sketch, selection), &sources);
                    // Una curva può generare più pezzi. Ogni entità deve
                    // comunque contribuire, anche dopo modifiche allo schizzo.
                    int used = 0;
                    ConstraintRef previous;
                    for (const auto &source : sources) if (source.entity != previous) {
                        previous = source.entity;
                        ++used;
                    }
                    if (used != ref.sketchChain.size()) fail(QStringLiteral("Tratto della sezione senza geometria."));
                    const double tolerance = sketchConnectionTolerance();
                    std::vector<Vec2> ends;
                    ends.reserve(2 * pieces.size());
                    for (const auto &piece : pieces) {
                        ends.push_back(piece.start());
                        ends.push_back(piece.end());
                    }
                    for (const auto &vertex : ends) {
                        int degree = 0;
                        for (const auto &end : ends)
                            if (distance(vertex, end) <= tolerance && ++degree > 2)
                                fail(QStringLiteral("La sezione contiene una diramazione."));
                    }
                } else pieces = forgeSketchSegments(sketch);
                const auto profile = buildProfile(pieces, sketchConnectionTolerance());
                if (profile.regions.size() == 1 && profile.regions.front().holes.empty() && profile.chains.empty())
                    section.loop = profile.regions.front().outer;
                else if (profile.regions.empty() && profile.chains.size() == 1)
                    section.loop = profile.chains.front();
                else
                    fail(ref.isSketchChain() ? QStringLiteral("I tratti devono formare una sola catena continua.")
                                             : QStringLiteral("Serve un solo contorno senza fori o una sola catena."));
                if (ref.isSketchChain() && section.loop.segments.size() != pieces.size())
                    fail(QStringLiteral("I tratti devono formare una sola catena continua."));
            } else if (ref.element.kind == 0 && index >= 0 && index < sketch.segments.size()) {
                const auto &segment = sketch.segments.at(index);
                const Vec2 start(segment.first.x(), segment.first.y());
                const Vec2 end(segment.second.x(), segment.second.y());
                const double length = distance(start, end);
                if (length < 1e-12) fail(QStringLiteral("Segmento di lunghezza nulla."));
                section.loop.segments.push_back({std::make_shared<Line<2>>(start, end - start), {0.0, length}});
            } else if (ref.element.kind == 1 && index >= 0 && index < sketch.curves.size()) {
                section.loop.segments = curveGeometry(sketch.curves.at(index));
                if (section.loop.segments.empty()) fail(QStringLiteral("La curva della sezione non ha geometria."));
            } else {
                fail(QStringLiteral("L'entità di schizzo della sezione non esiste più."));
            }
        } else {
            QString error;
            if (!geometryRefPath(ref, owner, sketches, bodies, section.path, &error))
                fail(error);
        }
        result.push_back(std::move(section));
    }
    return result;
}
void applyLoftCorrespondences(const QVector<LoftSectionCorrespondence> &controls,
                              const std::vector<LoftSection> &sections, LoftOptions &options) {
    options.correspondencePoints.clear();
    options.reverseSections.clear();
    if (controls.isEmpty())
        return;
    if (controls.size() != int(sections.size()))
        throw std::domain_error("loft: corrispondenze incomplete");
    const int count = controls.front().positions.size();
    if (count < 1 || count > 64)
        throw std::domain_error("loft: numero di collegamenti non valido");
    for (int i = 0; i < controls.size(); ++i) {
        if (controls[i].positions.size() != count)
            throw std::domain_error("loft: manca un punto di corrispondenza");
        std::vector<Vec3> points;
        for (double position : controls[i].positions)
            points.push_back(loftSectionPoint(sections[i], position));
        options.correspondencePoints.push_back(std::move(points));
        options.reverseSections.push_back(controls[i].reverse);
    }
}
} // namespace ForgeCad

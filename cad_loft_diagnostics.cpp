#include "cad_loft_diagnostics.h"
#include "cad_datum.h"
#include "cad_features.h"
#include "cad_forge.h"
#include "cad_loft_correspondence.h"
#include "cad_topology_ref.h"
#include "fk_fill.h"
#include "fk_intersect.h"
#include "fk_surface_algo.h"
#include <QHash>
#include <QRegularExpression>
#include <algorithm>

namespace ForgeCad {
namespace {
GeometryRef wholeSketch(int index) {
    GeometryRef ref; ref.kind=7; ref.index=index; ref.element={-1,-1,-1}; return ref;
}
QString sectionLabel(int index, const ExtrusionObject &d, const QVector<SketchObject> &sketches,
                     const QVector<ExtrusionObject> &bodies) {
    const auto refs=d.loftSections;
    const auto ref=refs.isEmpty()?wholeSketch(d.loftSketches.value(index,-1)):refs.value(index);
    return QStringLiteral("Sezione %1 — %2").arg(index+1).arg(geometryRefText(ref,sketches,bodies));
}
int guideSource(int index,const ExtrusionObject &d) {
    return loftGuideSequence(d).value(index,-1);
}
QString guideLabel(int index,const ExtrusionObject &d,const QVector<SketchObject> &sketches,
                   const QVector<ExtrusionObject> &bodies) {
    const int source=guideSource(index,d), partial=source-d.loftGuides.size();
    QString name;
    if(source>=0 && source<d.loftGuides.size())name=geometryRefText(wholeSketch(d.loftGuides[source]),sketches,bodies);
    else if(partial>=0 && partial<d.loftGuidePaths.size())
        name=geometryRefText(wholeSketch(d.loftGuidePaths[partial].sketch),sketches,bodies)+QStringLiteral(" (catena)");
    else if(partial>=d.loftGuidePaths.size() && partial-d.loftGuidePaths.size()<d.loftEdgeGuides.size())
        name=geometryRefText(d.loftEdgeGuides[partial-d.loftGuidePaths.size()],sketches,bodies);
    return QStringLiteral("Guida %1 — %2").arg(index+1).arg(name.isEmpty()?QStringLiteral("riferimento non disponibile"):name);
}
}
LoftFailure loftFailure(const QString &error) {
    const auto index=[&](const QString &name) {
        const auto match=QRegularExpression(QStringLiteral("\\[\\[loft-%1=(\\d+)\\]\\]").arg(name)).match(error);
        bool ok=false;const int value=match.captured(1).toInt(&ok);return ok?value:-1;
    };
    return {index(QStringLiteral("guide")),index(QStringLiteral("section"))};
}
QString visibleLoftError(QString error) {
    error.remove(QRegularExpression(QStringLiteral("\\s*\\[\\[loft-(section|guide)=\\d+\\]\\]")));
    return error.trimmed();
}
QString namedLoftError(const QString &error,const ExtrusionObject &d,const QVector<SketchObject> &sketches,
                       const QVector<ExtrusionObject> &bodies) {
    if(error.isEmpty())return error;
    const auto failure=loftFailure(error);
    QString result=visibleLoftError(error);
    if(failure.guide>=0)result+=QStringLiteral("\n%1").arg(guideLabel(failure.guide,d,sketches,bodies));
    if(failure.section>=0)result+=QStringLiteral("\n%1").arg(sectionLabel(failure.section,d,sketches,bodies));
    if(failure.guide>=0)result+=QStringLiteral(" [[loft-guide=%1]]").arg(failure.guide);
    if(failure.section>=0)result+=QStringLiteral(" [[loft-section=%1]]").arg(failure.section);
    return result;
}
QVector<LoftDiagnosticPath> loftDiagnosticPaths(LoftFailure failure,const ExtrusionObject &d,int owner,
                                              const QVector<SketchObject> &sketches,const QVector<ExtrusionObject> &bodies) {
    QVector<LoftDiagnosticPath> result;
    const auto append=[&](bool guide, const QString &label, const GeometryRef &ref) {
        LoftDiagnosticPath item;item.guide=guide;item.label=label;QString error;
        if (ref.isSketchChain()) {
            ExtrusionObject section;
            section.loftSections = {ref};
            try {
                item.path = Kernel::loftSectionPath(resolveLoftSections(section, owner, sketches, bodies).front());
            } catch (const std::exception &) {
                // Il profilo interrotto non ha un percorso unico da tracciare.
                return;
            }
        } else if (!geometryRefPath(ref, owner, sketches, bodies, item.path, &error)) return;
        if (!item.path.empty()) result.append(std::move(item));
    };
    const int source=guideSource(failure.guide,d), partial=source-d.loftGuides.size();
    if(source>=0 && source<d.loftGuides.size())
        append(true,guideLabel(failure.guide,d,sketches,bodies),wholeSketch(d.loftGuides[source]));
    else if(partial>=0 && partial<d.loftGuidePaths.size()) {
        const auto &selection=d.loftGuidePaths[partial];
        if(selection.sketch>=0 && selection.sketch<sketches.size()) {
            LoftDiagnosticPath item;item.guide=true;item.label=guideLabel(failure.guide,d,sketches,bodies);QString error;
            if(sketchPath(sketchPathSubset(sketches[selection.sketch],selection),item.path,&error))result.append(std::move(item));
        }
    } else if(partial>=d.loftGuidePaths.size() && partial-d.loftGuidePaths.size()<d.loftEdgeGuides.size())
        append(true,guideLabel(failure.guide,d,sketches,bodies),d.loftEdgeGuides[partial-d.loftGuidePaths.size()]);
    const int sections=d.loftSections.isEmpty()?d.loftSketches.size():d.loftSections.size();
    if(failure.section>=0 && failure.section<sections)
        append(false,sectionLabel(failure.section,d,sketches,bodies),d.loftSections.isEmpty()
            ?wholeSketch(d.loftSketches[failure.section]):d.loftSections[failure.section]);
    return result;
}

Kernel::SurfaceTangencies surfaceTangencies(const ExtrusionObject &d, int owner,
    const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies) {
    using namespace Kernel;
    if (owner < 0) owner = bodies.size();
    const bool extension = d.extendLinear && (d.feature == BodyFeature::SheetExtend ||
        (d.feature == BodyFeature::SurfaceTools && d.surfaceTool.mode == 0));
    if (d.operation >= 0 || (!extension && d.feature != BodyFeature::Loft && d.feature != BodyFeature::Ruled
        && d.feature != BodyFeature::FillSurface && d.feature != BodyFeature::BoundarySurface)) return {};
    QString error;
    const auto path = [&](const QVector<GeometryRef> &refs) {
        std::vector<PathSegment> result;
        for (const auto &ref : refs) {
            std::vector<PathSegment> pieces;
            if (!geometryRefPath(ref, owner, sketches, bodies, pieces, &error)) return std::vector<PathSegment>{};
            result.insert(result.end(), pieces.begin(), pieces.end());
        }
        return result;
    };
    QHash<int, double> reach;
    const auto face = [&](const GeometryRef &ref) {
        LoftContact contact;
        const int index = referenceBody(ref, owner, bodies);
        if (ref.kind != 5 || index < 0 || index >= bodies.size()) return contact;
        contact.body = bodies[index].forgeBody;
        if (!contact.body) return contact;
        if (!reach.contains(index)) {
            Box box;
            for (const auto vertex : contact.body->vertices()) box.add(contact.body->vertex(vertex).point);
            reach.insert(index, 1e-3 * std::max(1.0, box.diagonal()));
        }
        contact.face = resolveFaceReference(*contact.body, ref.point, reach.value(index));
        return contact;
    };
    try {
        if (extension) {
            if (d.firstBody < 0 || d.firstBody >= owner || d.firstBody >= bodies.size()) return {};
            const auto &sheet = bodies[d.firstBody].forgeBody;
            if (!sheet || !sheet->isSheet()) return {};
            Box box;
            for (const auto vertex : sheet->vertices()) box.add(sheet->vertex(vertex).point);
            SurfaceTangencies result;
            for (const auto &ref : d.blendEdges) {
                const auto id = resolveEdgeReference(*sheet, ref, 1e-3 * std::max(1.0, box.diagonal()));
                if (!id.valid()) continue;
                const auto &edge = sheet->edge(id);
                if (edge.forward.valid() == edge.backward.valid()) continue;
                const auto finId = edge.forward.valid() ? edge.forward : edge.backward;
                const auto &fin = sheet->fin(finId);
                const auto &support = sheet->face(sheet->finFace(finId));
                const double t = edge.range.lo + .5 * edge.range.length();
                const Vec3 point = edge.curve->point(t);
                Vec2 uv;
                if (fin.pcurve) uv = fin.pcurve->point(t);
                else {
                    const auto projection = projectPoint(*support.surface, point);
                    uv = {projection.u, projection.v};
                }
                const Vec3 normal = support.surface->normal(uv.x(), uv.y());
                const Vec3 outward = cross(edge.curve->derivative(t), normal);
                if (norm(outward) > 0) result.push_back({point, normalized(fin.sense == support.sense ? outward : -outward), 1});
                if (result.size() == 96) break;
            }
            return result;
        }
        if (d.feature == BodyFeature::FillSurface || d.feature == BodyFeature::BoundarySurface) {
            std::vector<FillContact> contacts;
            for (int i = 0; i < d.ruledSecond.size(); ++i) {
                int order = d.fillFaceContinuities.value(i, -1);
                if (order < 0) order = d.fillContinuity;
                if (!order && d.boundaryProfiles.isEmpty()) continue;
                const auto support = face(d.ruledSecond[i]);
                if (support.face.valid()) contacts.push_back({support.body, support.face, -1, order});
            }
            if (d.boundaryProfiles.isEmpty()) return fillTangencies(path(d.planarRefs), contacts, d.fillContinuity);
            std::vector<PathSegment> boundary;
            std::vector<BoundaryProfile> profiles;
            for (int i = 0; i < d.planarRefs.size(); ++i) {
                const auto pieces = path({d.planarRefs[i]});
                boundary.insert(boundary.end(), pieces.begin(), pieces.end());
                profiles.resize(boundary.size(), d.boundaryProfiles.value(i));
            }
            return fillTangencies(boundary, contacts, d.fillContinuity, profiles);
        }
        LoftOptions options;
        options.ruled = d.loftRuled;
        options.startReverse = d.loftStartReverse;
        options.endReverse = d.loftEndReverse;
        options.startInfluence = d.loftStartInfluence;
        options.endInfluence = d.loftEndInfluence;
        for (bool end : {false, true}) {
            const int mode = end ? d.loftEndContinuity : d.loftStartContinuity;
            if (!mode) continue;
            const auto &refs = end ? d.loftEndFaces : d.loftStartFaces;
            auto &contacts = end ? options.endFaces : options.startFaces;
            if (mode == 3) {
                for (const auto &ref : refs) {
                    auto support = face(ref);
                    if (support.face.valid()) contacts.push_back(std::move(support));
                }
                if (contacts.empty()) continue;
            } else if (mode == 4) {
                ResolvedRef plane;
                if (refs.size() != 1 || !resolveGeometryRef(refs.front(), owner, sketches, bodies, plane, &error)
                    || !plane.hasPlane) continue;
                const Vec3 axis = std::abs(plane.direction.x()) < .8 ? Vec3(1,0,0) : Vec3(0,1,0);
                LoftContact contact;
                contact.plane = Frame3(plane.point, plane.direction, axis);
                contacts.push_back(std::move(contact));
            }
            (end ? options.endContinuity : options.startContinuity) = mode == 2 ? 2 : 1;
        }
        const bool profiles = options.startContinuity || options.endContinuity;
        if (d.feature == BodyFeature::Ruled) {
            if (!profiles || d.ruledFirst.isEmpty() || d.ruledSecond.isEmpty()) return {};
            const auto first = path(d.ruledFirst), second = path(d.ruledSecond);
            if (first.empty() || second.empty()) return {};
            return ruledTangencies(first, second, options);
        }
        const auto sequence = loftGuideSequence(d);
        if (!profiles && (options.ruled || sequence.isEmpty())) return {};
        for (int source : sequence) {
            const auto paths = loftDiagnosticPaths({int(options.guides.size()), -1}, d, owner, sketches, bodies);
            if (paths.isEmpty()) return {};
            options.guides.push_back(paths.front().path);
            LoftGuideCondition condition(d.loftGuideContinuities.value(source, d.loftGuideContinuity),
                                         d.loftGuideInfluences.value(source, d.loftGuideInfluence));
            const auto cross = d.loftGuideCrossConditions.value(source);
            if (cross.mode == 1 && resolveLoftGuideProfileNormal(d, source, owner, sketches, bodies, condition.profileNormal)) {
                condition.crossMode = 1;
                condition.reverse = cross.reverse;
            } else if (cross.mode == 2) {
                for (const auto &ref : cross.references) {
                    auto support = face(ref);
                    if (support.face.valid()) condition.faces.push_back(std::move(support));
                }
                if (!condition.faces.empty()) condition.crossMode = 2;
            }
            options.guideConditions.push_back(std::move(condition));
        }
        const auto sections = resolveLoftSections(d, owner, sketches, bodies);
        applyLoftCorrespondences(d.loftCorrespondences, sections, options);
        return loftTangencies(sections, options);
    } catch (const std::exception &) {
        // Una selezione incompleta non deve interrompere il pannello.
        // La costruzione conserva la propria diagnostica.
        return {};
    }
}

std::optional<QPair<QVector3D, QVector3D>> loftGuideNormalArrow(const ExtrusionObject &d, int guide, int owner,
    const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies) {
    if (d.loftRuled) return std::nullopt;
    const int source = guideSource(guide, d);
    if (source < 0 || !d.loftGuideContinuities.value(source, d.loftGuideContinuity)
        || d.loftGuideInfluences.value(source, d.loftGuideInfluence) <= 0) return std::nullopt;
    Kernel::Vec3 normal;
    if (!resolveLoftGuideProfileNormal(d, source, owner, sketches, bodies, normal)) return std::nullopt;
    const auto paths = loftDiagnosticPaths({guide, -1}, d, owner, sketches, bodies);
    if (paths.isEmpty() || paths.front().path.empty()) return std::nullopt;
    const auto &path = paths.front().path;
    const auto piece = std::max_element(path.begin(), path.end(), [](const auto &a, const auto &b) {
        const auto chord = [](const auto &s) {
            return Kernel::distance(s.curve->point(s.range.lo), s.curve->point(s.range.hi));
        };
        return chord(a) < chord(b);
    });
    const auto origin = piece->curve->point(0.5 * (piece->range.lo + piece->range.hi));
    if (d.loftGuideCrossConditions.at(source).reverse) normal = -normal;
    const auto vector = [](const Kernel::Vec3 &v) { return QVector3D(float(v.x()), float(v.y()), float(v.z())); };
    return QPair<QVector3D, QVector3D>{vector(origin), vector(normal)};
}
}

#include "cad_feature_dependencies.h"
#include "cad_geometry_refs.h"

#include <QHash>
#include <QSet>
#include <algorithm>

namespace ForgeCad {

bool validTrimRemoval(const ExtrusionObject &body) {
    if (!body.trimRemove) return true;
    if (body.feature != BodyFeature::SheetTrim || body.operation >= 0 || body.trimKeepAll || body.trimProject)
        return false;
    if (body.trimSharedTool) return validSharedTrim(body);
    if (body.firstBody < 0 || body.secondBody < 0 || body.firstBody == body.secondBody || body.sketchIndex >= 0)
        return false;
    // Il rifilo semplice di entrambi i corpi usa trimKeep e trimToolKeep.
    if (body.trimRegions.isEmpty()) return body.trimBoth && body.booleanTools.isEmpty();
    if (body.trimRegions.size() != 2 + body.booleanTools.size()) return false;
    if (!body.trimBoth) return !body.trimRegions.front().isEmpty();
    return std::any_of(body.trimRegions.cbegin(), body.trimRegions.cend(), [](const auto &group) { return !group.isEmpty(); });
}

bool validSharedTrim(const ExtrusionObject &body) {
    if (!body.trimSharedTool || body.feature != BodyFeature::SheetTrim || body.operation >= 0 ||
        body.trimKeepAll || body.firstBody < 0 || body.secondBody < -1 ||
        body.sketchIndex < -1 || body.secondBody == body.firstBody ||
        (body.secondBody >= 0 && body.sketchIndex >= 0) || body.trimPlane < 0 || body.trimPlane > 2) return false;
    QSet<int> seen{body.firstBody, body.secondBody};
    for (const int index : body.booleanTools) {
        if (index < 0 || seen.contains(index)) return false;
        seen.insert(index);
    }
    if (body.trimBoth) {
        return body.secondBody >= 0 && !body.trimProject && body.trimRegions.size() == 2 + body.booleanTools.size()
            && std::any_of(body.trimRegions.cbegin(), body.trimRegions.cend(), [](const auto &group) { return !group.isEmpty(); });
    }
    if (body.trimProject) return !body.trimRemove && body.sketchIndex >= 0 && body.trimRegions.isEmpty()
        && body.projectionMode >= 0 && body.projectionMode <= 2;
    return body.trimRegions.size() == 1 + body.booleanTools.size()
        && std::all_of(body.trimRegions.cbegin(), body.trimRegions.cend(), [](const auto &group) { return !group.isEmpty(); });
}

bool hasGeometry(const ExtrusionObject &body) {
    if (isCurveBody(body)) return body.curve != nullptr;
    if (isDatumBody(body)) return body.datumValid;
    return body.forgeBody != nullptr;
}
// Funzione curva (elica, spirale): niente solido ne' superficie, solo la curva.
bool isCurveBody(const ExtrusionObject &body) {
    return body.operation < 0 && (body.feature == BodyFeature::Helix || body.feature == BodyFeature::ProjectedCurve || body.feature == BodyFeature::ExtractedCurve || body.feature == BodyFeature::SpatialSketch);
}
// Funzioni che si possono fondere con i solidi (mergeOperation): estrusione, rivoluzione, sweep.
bool mergingFeature(const ExtrusionObject &body) {
    return body.operation < 0
        && (body.feature == BodyFeature::Extrusion || body.feature == BodyFeature::Revolution || body.feature == BodyFeature::Sweep);
}
// Piano di costruzione: niente solido, solo il piano (datumFrame).
bool isDatumBody(const ExtrusionObject &body) { return body.operation < 0 && body.feature == BodyFeature::DatumPlane; }
// Corpo con una forma (solido o superficie): non una curva ne' un piano di costruzione.
bool isShapeBody(const ExtrusionObject &body) { return hasGeometry(body) && !isCurveBody(body) && !isDatumBody(body); }
// Corpi da cui dipende il corpo: operandi delle booleane, base dei raccordi,
// superficie (e strumento) dei tagli e delle estensioni. Hanno indice minore.
QVector<int> bodyOperands(const ExtrusionObject &body) {
    using Family = GeometryRefFamily;
    const auto appendRefs = [&](QVector<int> &indices, std::initializer_list<Family> families, bool distinct = true) {
        visitGeometryRefs(body, families, [&](const GeometryRef &ref, Family, int) {
            if (isBodyRef(ref) && (!distinct || !indices.contains(ref.index))) indices.append(ref.index);
        });
    };
    if (body.operation >= 0) return QVector<int>{body.firstBody, body.secondBody} + body.booleanTools;
    switch (body.feature) {
    case BodyFeature::Extrusion: {
        QVector<int> bodies = body.mergeOperation != 0 || body.mergeCutOnOverlap ? body.mergeBodies : QVector<int>();
        if (body.extent == 4) {
            for (int target : body.booleanTools) if (!bodies.contains(target)) bodies.append(target);
        } else if (body.extent != 0) appendRefs(bodies, {Family::Extent}, false);
        return bodies;
    }
    case BodyFeature::Revolution: {
        QVector<int> bodies = body.mergeOperation != 0 || body.mergeCutOnOverlap ? body.mergeBodies : QVector<int>();
        if (body.revolveAxis == kRevolveAxisReference) appendRefs(bodies, {Family::RevolveAxis}, false);
        return bodies;
    }
    case BodyFeature::SpatialSketch: {
        QVector<int> result;
        appendRefs(result, {Family::SpatialBridgeSources});
        return result;
    }
    case BodyFeature::ExtractedCurve: {
        QVector<int> result;
        const auto &p = body.curveExtraction;
        appendRefs(result, {p.sources.isEmpty() ? Family::ExtractedSource : Family::ExtractedSources});
        if (p.trimmed) appendRefs(result, {Family::ExtractedTool});
        return result;
    }
    case BodyFeature::Thicken: {
        QVector<int> refs{body.firstBody};
        appendRefs(refs, {Family::ThickenDirection});
        return refs;
    }
    case BodyFeature::Draft: {
        QVector<int> refs{body.firstBody};
        appendRefs(refs, {Family::DraftNeutral});
        return refs;
    }
    case BodyFeature::SurfaceTools: {
        QVector<int> refs;if(body.surfaceTool.mode!=1)refs.append(body.firstBody);
        appendRefs(refs, {Family::SurfaceSources, Family::SurfaceTargets, Family::RuledFirst, Family::RuledSecond});
        if(body.surfaceTool.mode==0&&body.surfaceTool.targets.isEmpty())appendRefs(refs, {Family::Extent});
        return refs;
    }
    case BodyFeature::Blend:
    case BodyFeature::SheetExtend:
    case BodyFeature::SurfaceOffset:
    case BodyFeature::DeleteFace:
    case BodyFeature::Shell:
    case BodyFeature::VolumetricStructure:
    case BodyFeature::Scale: return {body.firstBody};
    case BodyFeature::Thread: {
        QVector<int> refs{body.firstBody};
        appendRefs(refs, {Family::ThreadCenters, Family::ThreadDirection});
        return refs;
    }
    case BodyFeature::ProjectedCurve: return body.projectionMode == 1 ? QVector<int>{} : QVector<int>{body.firstBody};
    case BodyFeature::Sew: return QVector<int>{body.firstBody} + body.booleanTools;
    case BodyFeature::SheetTrim:
        if (body.trimSharedTool) {
            auto result = QVector<int>{body.firstBody} + body.booleanTools;
            if (body.secondBody >= 0) result.append(body.secondBody);
            return result;
        }
        if (!body.trimRegions.isEmpty()) return QVector<int>{body.firstBody, body.secondBody} + body.booleanTools;
        return body.secondBody >= 0 ? QVector<int>{body.firstBody, body.secondBody} : QVector<int>{body.firstBody};
    case BodyFeature::Helix: return body.helix.source != 0 ? QVector<int>{body.firstBody} : QVector<int>{};
    case BodyFeature::Sweep: {
        QVector<int> result = body.sweepPathRef.kind < 0 && body.sweepPath == 1 ? QVector<int>{body.firstBody} : QVector<int>();
        appendRefs(result, {Family::SweepProfile, Family::SweepPath});
        if (body.mergeOperation != 0) result += body.mergeBodies;
        return result;
    }
    case BodyFeature::DatumPlane: {
        QVector<int> bodies;
        appendRefs(bodies, {Family::Datum}, false);
        return bodies;
    }
    case BodyFeature::Pattern: {
        QVector<int> bodies{body.firstBody};
        if (body.pattern.featureOnly && body.secondBody >= 0) bodies.append(body.secondBody);
        appendRefs(bodies, {Family::Pattern}, false);
        return bodies;
    }
    case BodyFeature::Transform: {
        QVector<int> bodies{body.firstBody};
        appendRefs(bodies, {Family::MoveAxis, Family::Assembly});
        return bodies;
    }
    case BodyFeature::Loft:
    case BodyFeature::Ruled:
    case BodyFeature::PlanarSurface:
    case BodyFeature::BoundarySurface:
    case BodyFeature::FillSurface: {
        QVector<int> bodies;
        appendRefs(bodies, {Family::SurfaceTargets, Family::RuledFirst, Family::RuledSecond, Family::Planar,
                            Family::LoftStartFaces, Family::LoftEndFaces, Family::LoftSections, Family::LoftEdgeGuides, Family::LoftGuideSupports});
        return bodies;
    }
    default: return {};
    }
}
// Riferimento a un corpo (vertice, spigolo, faccia, piano di costruzione, curva) o a uno schizzo (punto, entita').
bool isBodyRef(const GeometryRef &ref) {
    return ref.kind == 3 || ref.kind == 4 || ref.kind == 5 || ref.kind == 8 || ref.kind == 9 || ref.kind == 10 || ref.kind == 11;
}
bool isSketchRef(const GeometryRef &ref) { return ref.kind == 6 || ref.kind == 7; }
// Schizzi da cui nasce il corpo: estrusione, rivoluzione, base dell'elica,
// profilo e percorso dello sweep, sezioni e guide del loft.
QVector<int> sketchesOf(const ExtrusionObject &body) {
    using Family = GeometryRefFamily;
    const auto appendRefs = [&](QVector<int> &indices, std::initializer_list<Family> families, bool distinct = true) {
        visitGeometryRefs(body, families, [&](const GeometryRef &ref, Family, int) {
            if (isSketchRef(ref) && (!distinct || !indices.contains(ref.index))) indices.append(ref.index);
        });
    };
    if (body.operation >= 0) return {};
    switch (body.feature) {
    case BodyFeature::Extrusion: {
        QVector<int> refs{body.sketchIndex};
        if (body.extent != 0 && body.extent != 4) appendRefs(refs, {Family::Extent});
        return refs;
    }
    case BodyFeature::Revolution: {
        QVector<int> refs{body.sketchIndex};
        if (body.revolveAxis == kRevolveAxisReference) appendRefs(refs, {Family::RevolveAxis});
        return refs;
    }
    case BodyFeature::SpatialSketch: {
        QVector<int> result;
        appendRefs(result, {Family::SpatialBridgeSources});
        return result;
    }
    case BodyFeature::ExtractedCurve: {
        QVector<int> result;
        const auto &p = body.curveExtraction;
        appendRefs(result, {p.sources.isEmpty() ? Family::ExtractedSource : Family::ExtractedSources});
        if (p.trimmed) appendRefs(result, {Family::ExtractedTool});
        return result;
    }
    case BodyFeature::Draft: {
        QVector<int> refs; appendRefs(refs, {Family::DraftNeutral}); return refs;
    }
    case BodyFeature::Thicken: {
        QVector<int> refs; appendRefs(refs, {Family::ThickenDirection}); return refs;
    }
    case BodyFeature::Transform: {
        QVector<int> refs; appendRefs(refs, {Family::MoveAxis, Family::Assembly}); return refs;
    }
    case BodyFeature::Thread: {
        QVector<int> refs;
        appendRefs(refs, {Family::ThreadCenters, Family::ThreadDirection});
        return refs;
    }
    case BodyFeature::Helix: return body.helix.source == 0 ? QVector<int>{body.sketchIndex} : QVector<int>{};
    case BodyFeature::SheetTrim: return body.sketchIndex >= 0 ? QVector<int>{body.sketchIndex} : QVector<int>{};
    case BodyFeature::ProjectedCurve: {
        if (body.projectionMode != 1) return {body.sketchIndex};
        QVector<int> result; appendRefs(result, {Family::RuledFirst, Family::RuledSecond}); return result;
    }
    case BodyFeature::Sweep: {
        QVector<int> result;
        if (body.sweepProfileRef.kind < 0) result.append(body.sketchIndex);
        if (body.sweepPathRef.kind < 0 && body.sweepPath == 0) result.append(body.pathSketch);
        appendRefs(result, {Family::SweepProfile, Family::SweepPath});
        return result;
    }
    case BodyFeature::Loft: {
        QVector<int> result = body.loftSections.isEmpty() ? body.loftSketches : QVector<int>{};
        appendRefs(result, {Family::LoftSections, Family::LoftEdgeGuides, Family::LoftGuideSupports});
        for (int guide : body.loftGuides)
            if (!result.contains(guide)) result.append(guide);
        for (const SketchPathRef &guide : body.loftGuidePaths)
            if (!result.contains(guide.sketch)) result.append(guide.sketch);
        return result;
    }
    case BodyFeature::DatumPlane:
    case BodyFeature::Pattern: {
        QVector<int> sketches;
        appendRefs(sketches, {body.feature == BodyFeature::Pattern ? Family::Pattern : Family::Datum}, false);
        return sketches;
    }
    case BodyFeature::SurfaceTools:
    case BodyFeature::Ruled:
    case BodyFeature::PlanarSurface:
    case BodyFeature::BoundarySurface:
    case BodyFeature::FillSurface: {
        QVector<int> sketches;
        if (body.feature == BodyFeature::PlanarSurface && body.planarRefs.isEmpty()) sketches.append(body.sketchIndex);
        if(body.feature==BodyFeature::SurfaceTools&&body.surfaceTool.mode==0&&body.surfaceTool.targets.isEmpty())appendRefs(sketches, {Family::Extent});
        appendRefs(sketches, {Family::SurfaceTargets, Family::RuledFirst, Family::RuledSecond, Family::Planar,
                             Family::LoftStartFaces, Family::LoftEndFaces, Family::LoftSections, Family::LoftEdgeGuides, Family::LoftGuideSupports});
        return sketches;
    }
    default: return {};
    }
}

QVector<int> nextExtrusionCandidates(int index, const QVector<ExtrusionObject> &bodies) {
    const int end = index < 0 ? int(bodies.size()) : std::min(index, int(bodies.size()));
    QHash<quint64, int> last;
    QSet<quint64> consumed;
    QSet<int> consumedIndices;
    QVector<int> ungrouped;
    for (int i = 0; i < end; ++i) {
        const auto &feature = bodies.at(i);
        if (feature.suppressed || !feature.error.isEmpty() || isCurveBody(feature) || isDatumBody(feature)) continue;
        if (!feature.deferredGeometry && (!feature.forgeBody || !feature.solid)) continue;
        for (int operand : hiddenOperands(feature, bodies)) if (operand >= 0 && operand < i) {
            if (bodies.at(operand).modelBodyId && bodies.at(operand).modelBodyId != feature.modelBodyId)
                consumed.insert(bodies.at(operand).modelBodyId);
            else if (!bodies.at(operand).modelBodyId) consumedIndices.insert(operand);
        }
        // Un risultato differito continua a consumare gli utensili. Un
        // vecchio stadio residente dopo il rollback non è un candidato.
        if (feature.deferredGeometry) last.remove(feature.modelBodyId);
        else if (feature.modelBodyId) last.insert(feature.modelBodyId, i);
        else ungrouped.append(i);
    }
    QVector<int> result;
    for (auto it = last.cbegin(); it != last.cend(); ++it)
        if (!consumed.contains(it.key())) result.append(it.value());
    for (int i : ungrouped) if (!consumedIndices.contains(i)) result.append(i);
    result.erase(std::remove_if(result.begin(), result.end(), [&](int i) {
        const auto &feature = bodies.at(i);
        return feature.feature == BodyFeature::Pattern && feature.patternComponent < 0
            && hasDerivedPatternResults(i, bodies);
    }), result.end());
    std::sort(result.begin(), result.end());
    return result;
}

// Corpi che la funzione nasconde (operandi delle booleane, corpi in cui si fonde l'estrusione).
QVector<int> hiddenOperands(const ExtrusionObject &body) {
    if (body.operation >= 0) return QVector<int>{body.firstBody, body.secondBody} + body.booleanTools;
    if (body.feature == BodyFeature::ExtractedCurve && body.curveExtraction.trimmed) {
        QVector<int> replaced;
        visitGeometryRefs(body, body.curveExtraction.sources.isEmpty() ? GeometryRefFamily::ExtractedSource : GeometryRefFamily::ExtractedSources,
            [&](const GeometryRef &ref, GeometryRefFamily, int) {
                if(ref.kind==9&&!replaced.contains(ref.index))replaced.append(ref.index);
            });
        return replaced;
    }
    if (mergingFeature(body) && body.mergeOperation != 0) return body.mergeBodies;
    if (body.feature==BodyFeature::SurfaceTools && (body.surfaceTool.mode==5 || body.surfaceTool.mode==6)) return {body.firstBody};
    if (body.feature==BodyFeature::SurfaceTools && body.surfaceTool.mode==4 && !body.surfaceTool.mappingCopy) {
        if (body.surfaceTool.sources.isEmpty()) return {body.firstBody};
        QVector<int> consumed;
        for (const auto &ref : body.surfaceTool.sources)
            if (ref.kind==11&&!consumed.contains(ref.index)) consumed.append(ref.index);
        return consumed;
    }
    if (body.feature == BodyFeature::Transform && !body.move.copy) return {body.firstBody};
    if (body.feature==BodyFeature::Pattern && body.pattern.kind>=3 && !body.pattern.featureOnly) return {body.firstBody};
    if (body.feature == BodyFeature::Pattern && body.pattern.featureOnly && body.secondBody >= 0) return {body.secondBody};
    if (body.feature == BodyFeature::VolumetricStructure) return {body.firstBody};
    if (body.feature == BodyFeature::Sew) return QVector<int>{body.firstBody} + body.booleanTools;
    if (body.feature == BodyFeature::SheetTrim) {
        if (body.trimSharedTool) {
            auto hidden = QVector<int>{body.firstBody} + body.booleanTools;
            if (body.trimBoth) hidden.append(body.secondBody);
            return hidden;
        }
        if (!body.trimBoth || body.secondBody < 0) return {body.firstBody};
        if (!body.trimRegions.isEmpty()) return QVector<int>{body.firstBody, body.secondBody} + body.booleanTools;
        return {body.firstBody, body.secondBody};
    }
    return {};
}


bool hasDerivedPatternResults(int index, const QVector<ExtrusionObject> &bodies) {
    if (index < 0 || index >= bodies.size()) return false;
    for (const auto &part : bodies)
        if (part.feature == BodyFeature::Pattern && part.patternComponent > 0 && part.firstBody == index) return true;
    return false;
}

bool isExposedPatternAggregate(int index, const QVector<ExtrusionObject> &bodies, int end) {
    if (index < 0 || index >= bodies.size()) return false;
    const auto &source = bodies.at(index);
    if (source.feature != BodyFeature::Pattern || source.patternComponent != -1) return false;
    const int stop = end < 0 ? int(bodies.size()) : qMin(end, int(bodies.size()));
    for (int i = index + 1; i < stop; ++i) {
        const auto &part = bodies.at(i);
        if (part.feature == BodyFeature::Pattern && part.patternComponent > 0 && part.firstBody == index
            && !part.suppressed && part.error.isEmpty() && part.forgeBody) return true;
    }
    return false;
}

QVector<int> hiddenOperands(const ExtrusionObject &body, const QVector<ExtrusionObject> &bodies) {
    QVector<int> hidden = hiddenOperands(body);
    QVector<int> aggregates = hidden;
    // Un modificatore dello stesso corpo (per esempio Scala) sostituisce
    // implicitamente la base, anche se non compare in hiddenOperands.
    if (!(body.feature == BodyFeature::Pattern && body.patternComponent > 0)
        && body.firstBody >= 0 && body.firstBody < bodies.size()
        && body.modelBodyId && body.modelBodyId == bodies.at(body.firstBody).modelBodyId)
        aggregates.append(body.firstBody);
    for (int root : aggregates) {
        if (root < 0 || root >= bodies.size()) continue;
        const auto &source = bodies.at(root);
        if (source.feature != BodyFeature::Pattern || source.patternComponent != -1) continue;
        for (int i = root + 1; i < bodies.size(); ++i) {
            const auto &part = bodies.at(i);
            if (part.feature == BodyFeature::Pattern && part.patternComponent > 0
                && part.firstBody == root && !hidden.contains(i)) hidden.append(i);
        }
    }
    return hidden;
}

}

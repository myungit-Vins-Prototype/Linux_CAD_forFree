#include "cad_sketch_reference_usage.h"
#include "cad_geometry_refs.h"
#include "cad_sketch_edit.h"

#include <limits>

namespace ForgeCad {
QVector<ConstraintRef> sketchConstraintReferences(const SketchConstraint &c) {
    QVector<ConstraintRef> result{c.first, c.second, c.third};
    if (c.type == ConstraintType::Pattern) {
        result += c.pattern.sources; result += c.pattern.copies;
        result += QVector<ConstraintRef>{c.pattern.direction, c.pattern.direction2, c.pattern.axis, c.pattern.center};
    }
    if (c.type == ConstraintType::Offset) { result += c.offset.sources; result += c.offset.copies; }
    return result;
}

namespace {
bool targetsSketch(const GeometryRef &r, int index, const QVector<SketchObject> &sketches) {
    return (r.kind == 6 || r.kind == 7) && (r.featureId ? r.featureId == sketches[index].storyId : r.index == index);
}
bool remapList(QVector<int> &values, const QVector<int> &map) {
    if (map.isEmpty()) return true;
    for (int &value : values) {
        value = map.value(value, -1);
        if (value < 0) return false;
    }
    return true;
}
bool hasExplicitHelixBase(const ExtrusionObject &body, int sketchIndex) {
    return body.feature == BodyFeature::Helix && body.helix.source == 0
        && body.sketchIndex == sketchIndex && body.helix.curve >= 0;
}
}

void remapSketchPathIndices(QVector<int> &segments, QVector<int> &curves,
                            const QVector<int> &segmentMap, const QVector<int> &curveMap) {
    // La selezione resta esplicita e fallisce anche nei lettori che saltano
    // gli indici mancanti e interpretano due liste vuote come intero schizzo.
    if (!remapList(segments, segmentMap)) {
        segments = {-1};
        curves.clear();
    } else if (!remapList(curves, curveMap)) {
        segments.clear();
        curves = {-1};
    }
}

SketchReferenceRemap pruneUnusedSketchReferences(int index, QVector<SketchObject> &sketches,
    QVector<ExtrusionObject> &bodies, const QVector<ConstraintRef> &pending) {
    if (index < 0 || index >= sketches.size() || sketches.at(index).linkedReferences.isEmpty()) return {};
    const auto &input = sketches.at(index);
    const int segments = input.segments.size(), curves = input.curves.size();
    QVector<bool> used(segments + curves, false);
    const auto key = [&](const ConstraintRef &r) {
        if (r.kind == 0 && r.element >= 0 && r.element < segments) return r.element;
        if (r.kind == 1 && r.element >= 0 && r.element < curves) return segments + r.element;
        return -1;
    };
    const auto mark = [&](const ConstraintRef &r) { if (key(r) >= 0) used[key(r)] = true; };
    for (const auto &link : input.linkedReferences) if (link && (link->visible || !link->construction))
        for (const auto &r : link->entities) mark(r);
    for (const auto &c : input.geometricConstraints) {
        // Una cache non deve "riparare" perdendo vincoli gia' malformati.
        // Lascia lo schizzo diagnosticabile finche' l'utente li risolve.
        if ((c.type == ConstraintType::Pattern && c.pattern.sources.isEmpty())
            || (c.type == ConstraintType::Offset && (c.offset.sources.isEmpty() || c.offset.copies.isEmpty()))) return {};
        for (const auto &r : sketchConstraintReferences(c)) {
            if ((r.kind == 0 || r.kind == 1) && key(r) < 0) return {};
            mark(r);
        }
    }
    for (const auto &r : pending) mark(r);
    const auto protect = [&](const GeometryRef &r, auto, int) {
        if (!targetsSketch(r, index, sketches)) return;
        mark(r.element);
        for (const auto &member : r.sketchChain) mark(member);
    };
    for (const auto &s : std::as_const(sketches)) visitSketchGeometryRefs(s, protect);
    for (const auto &body : std::as_const(bodies)) {
        visitGeometryRefs(body, protect);
        if (body.feature == BodyFeature::Revolution && body.sketchIndex == index && body.revolveAxis >= 0)
            mark({0, body.revolveAxis, -1});
        if (hasExplicitHelixBase(body, index)) mark({1, body.helix.curve, -1});
        if (body.pathSketch == index) {
            for (int i : body.pathSegments) mark({0, i, -1});
            for (int i : body.pathCurves) mark({1, i, -1});
        }
        for (const auto &p : body.loftGuidePaths) if (p.sketch == index) {
            for (int i : p.segments) mark({0, i, -1});
            for (int i : p.curves) mark({1, i, -1});
        }
    }
    QSet<int> removedSegments, removedCurves;
    bool removedReportedError = false;
    for (const auto &link : input.linkedReferences) if (link && !link->visible && link->construction) {
        bool keep = false;
        for (const auto &r : link->entities) if (key(r) >= 0 && used[key(r)]) keep = true;
        if (!keep && !link->entities.isEmpty() && !link->error.isEmpty() && input.referenceError.contains(link->error))
            removedReportedError = true;
        if (!keep) for (const auto &r : link->entities) {
            if (r.kind == 0 && key(r) >= 0) removedSegments.insert(r.element);
            if (r.kind == 1 && key(r) >= 0) removedCurves.insert(r.element);
        }
    }
    if (removedSegments.isEmpty() && removedCurves.isEmpty()) return {};
    SketchReferenceRemap result;
    result.segments = removeSketchEntities(sketches[index], removedSegments, removedCurves, &result.curves);
    if (removedReportedError) {
        auto &sketch = sketches[index];
        sketch.referenceError.clear();
        const auto appendError=[&](const QString &error) {
            if(!sketch.referenceError.isEmpty())sketch.referenceError+=QLatin1Char('\n');
            sketch.referenceError+=error;
        };
        for (const auto &link : sketch.linkedReferences)
            if (!link || !link->error.isEmpty())
                appendError(link ? link->error : QStringLiteral("Riferimento associativo mancante."));
        for (const auto &c : sketch.geometricConstraints)
            if (c.pierce && !c.pierce->error.isEmpty()) appendError(c.pierce->error);
    }
    const auto remap = [&](GeometryRef &r, auto, int) {
        if (!targetsSketch(r, index, sketches)) return;
        r.index = index;
        if (r.isSketchChain()) r.remapChain(result.segments, result.curves);
        if (r.element.kind == 0 && !result.segments.isEmpty()) r.element.element = result.segments.value(r.element.element, -1);
        if (r.element.kind == 1 && !result.curves.isEmpty()) r.element.element = result.curves.value(r.element.element, -1);
    };
    for (auto &s : sketches) visitSketchGeometryRefs(s, remap);
    for (auto &body : bodies) {
        visitGeometryRefs(body, remap);
        if (body.feature == BodyFeature::Revolution && body.sketchIndex == index && body.revolveAxis >= 0) {
            const int axis = result.segments.value(body.revolveAxis, -1);
            body.revolveAxis = axis >= 0 ? axis : -3;
        }
        if (!result.curves.isEmpty() && hasExplicitHelixBase(body, index)) {
            const int curve = result.curves.value(body.helix.curve, -1);
            body.helix.curve = curve >= 0 ? curve : std::numeric_limits<int>::max();
        }
        if (body.pathSketch == index) remapSketchPathIndices(body.pathSegments, body.pathCurves, result.segments, result.curves);
        for (auto &path : body.loftGuidePaths)
            if (path.sketch == index) remapSketchPathIndices(path.segments, path.curves, result.segments, result.curves);
    }
    return result;
}
void pruneUnusedSketchReferences(DocumentState &state) {
    for (int pass = 0; pass < state.sketches.size(); ++pass) {
        bool changed = false;
        for (int i = state.sketches.size() - 1; i >= 0; --i)
            changed = pruneUnusedSketchReferences(i, state.sketches, state.extrusions).changed() || changed;
        if (!changed) break;
    }
}
}

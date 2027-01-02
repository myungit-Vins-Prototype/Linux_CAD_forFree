#include "cad_history_chain.h"
#include "cad_feature_dependencies.h"
#include "cad_geometry_refs.h"
#include "cad_model_history.h"

#include <QHash>

namespace ForgeCad {

QVector<int> reconnectMergedHistory(QVector<ExtrusionObject> &features, const QSet<quint64> &bodyIds) {
    QHash<quint64, int> previous;
    QVector<int> changed;
    for (int index = 0; index < features.size(); ++index) {
        auto &feature = features[index];
        const quint64 owner = feature.modelBodyId;
        if (!owner || (!bodyIds.isEmpty() && !bodyIds.contains(owner))) continue;
        const int base = previous.value(owner, -1);
        if (base >= 0 && mergingFeature(feature) && feature.mergeOperation != 0) {
            for (int &target : feature.mergeBodies) {
                // Conserva bersagli di altri corpi e riferimenti non validi:
                // quelli devono mantenere la propria diagnostica esplicita.
                if (target < 0 || target >= index || features.at(target).modelBodyId != owner) continue;
                if (target != base) {
                    target = base;
                    feature.cachedGeometry = false;
                    changed.append(index);
                }
                break;
            }
        }
        previous.insert(owner, index);
    }
    return changed;
}

// Nodi delle lavorazioni seguiti dagli schizzi. Solo per l'invalidazione
// (nextExtents richiesto) si attraversano i passaggi soppressi al posto
// delle loro definizioni e si considerano i possibili limiti futuri.
static QVector<QVector<int>> directConsumers(const QVector<SketchObject> &sketches,
                                             const QVector<ExtrusionObject> &features,
                                             QVector<int> *nextExtents) {
    const int featureCount = features.size();
    QVector<QVector<int>> consumers(featureCount + sketches.size());
    QHash<quint64, int> featureIndices, sketchIndices, previousBodyStage;
    for (int index = 0; index < featureCount; ++index) {
        const auto &feature = features.at(index);
        if (feature.featureId) featureIndices.insert(feature.featureId, index);
        const int previous = previousBodyStage.value(feature.modelBodyId, -1);
        previousBodyStage.insert(feature.modelBodyId, index);
        if (nextExtents && feature.suppressed) {
            // La soppressione copia il risultato dello stadio precedente.
            if (previous >= 0) consumers[previous].append(index);
            continue;
        }
        for (int source : bodyOperands(feature))
            if (source >= 0 && source < featureCount) consumers[source].append(index);
        for (int source : sketchesOf(feature))
            if (source >= 0 && source < sketches.size()) consumers[featureCount + source].append(index);
        if (nextExtents && feature.operation < 0 && feature.feature == BodyFeature::Extrusion && feature.extent == 4)
            nextExtents->append(index);
    }
    for (int index = 0; index < sketches.size(); ++index)
        if (sketches.at(index).storyId) sketchIndices.insert(sketches.at(index).storyId, index);
    for (int index = 0; index < sketches.size(); ++index) {
        const auto &sketch = sketches.at(index);
        const int node = featureCount + index;
        if (sketch.datumPlane >= 0 && sketch.datumPlane < featureCount)
            consumers[sketch.datumPlane].append(node);
        visitSketchGeometryRefs(sketch, [&](const GeometryRef &ref, SketchGeometryRefFamily, int) {
            if (isBodyRef(ref)) {
                const int source = ref.featureId ? featureIndices.value(ref.featureId, -1) : ref.index;
                if (source >= 0 && source < featureCount) consumers[source].append(node);
            } else if (isSketchRef(ref)) {
                const int source = ref.featureId ? sketchIndices.value(ref.featureId, -1) : ref.index;
                if (source >= 0 && source < sketches.size()) consumers[featureCount + source].append(node);
            }
        });
    }
    return consumers;
}

QVector<QVector<int>> storyUses(const QVector<SketchObject> &sketches,
                                const QVector<ExtrusionObject> &features,
                                const QVector<StoryStep> &story) {
    const auto consumers = directConsumers(sketches, features, nullptr);
    QVector<int> positions(consumers.size(), -1);
    for (int p = 0; p < story.size(); ++p) {
        const auto step = story.at(p);
        positions[step.sketch ? features.size() + step.index : step.index] = p;
    }
    for (int i = 0; i < features.size(); ++i)
        positions[i] = positions.at(patternSourceIndex(features, i));

    QVector<QVector<int>> uses(story.size());
    for (int i = 0; i < consumers.size(); ++i) {
        const int from = positions.at(i);
        if (from < 0) continue;
        for (int consumer : consumers.at(i)) {
            const int to = positions.at(consumer);
            if (to >= 0 && to != from && !uses.at(from).contains(to)) uses[from].append(to);
        }
    }
    return uses;
}

HistoryDependents historyDependents(const QVector<SketchObject> &sketches,
                                   const QVector<ExtrusionObject> &features,
                                   const QVector<bool> &changedFeatures,
                                   const QSet<int> &changedSketches) {
    const int featureCount = features.size();
    HistoryDependents result{QVector<bool>(featureCount, false), {}};
    QVector<int> queue;
    // Nodi delle lavorazioni seguiti dai nodi degli schizzi.
    const auto mark = [&](int node) {
        if (node < featureCount) {
            if (result.features.at(node)) return;
            result.features[node] = true;
        } else {
            const int sketch = node - featureCount;
            if (result.sketches.contains(sketch)) return;
            result.sketches.insert(sketch);
        }
        queue.append(node);
    };
    for (int index = 0; index < featureCount && index < changedFeatures.size(); ++index)
        if (changedFeatures.at(index)) mark(index);
    for (int index : changedSketches)
        if (index >= 0 && index < sketches.size()) mark(featureCount + index);
    if (queue.isEmpty()) return result;

    QVector<int> nextExtents;
    const auto consumers = directConsumers(sketches, features, &nextExtents);
    for (int pos = 0; pos < queue.size(); ++pos) {
        const int node = queue.at(pos);
        for (int consumer : consumers.at(node)) mark(consumer);
        if (node >= featureCount || isCurveBody(features.at(node)) || isDatumBody(features.at(node))) continue;
        // Anche una forma assente o esclusa prima della modifica puo' diventare
        // un solido candidato per un'estrusione successiva "Fino al prossimo".
        while (!nextExtents.isEmpty() && nextExtents.last() > node) mark(nextExtents.takeLast());
    }
    return result;
}

void invalidateHistoryCaches(DocumentState &state, const QVector<int> &changed) {
    if (changed.isEmpty()) return;
    QVector<bool> seeds(state.extrusions.size(), false);
    for (int index : changed)
        if (index >= 0 && index < seeds.size()) seeds[index] = true;
    const auto affected = historyDependents(state.sketches, state.extrusions, seeds, {});
    for (int index = 0; index < affected.features.size(); ++index)
        if (affected.features.at(index)) {
            state.extrusions[index].cachedGeometry = false;
            state.extrusions[index].deferredGeometry = false;
        }
}

}

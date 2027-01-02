#include "cad_model_history.h"
#include "cad_feature_dependencies.h"
#include "cad_geometry_refs.h"

#include <algorithm>
#include <utility>

#include <QHash>
#include <QSet>

namespace ForgeCad {
namespace {

bool isReferenceFeature(const ExtrusionObject &feature) {
    return feature.operation < 0
        && (feature.feature == BodyFeature::DatumPlane || feature.feature == BodyFeature::Helix || feature.feature == BodyFeature::ProjectedCurve || feature.feature == BodyFeature::ExtractedCurve || feature.feature == BodyFeature::SpatialSketch);
}

bool isValidHistoryStage(const ExtrusionObject &feature) {
    if (feature.historyRebuildPending || feature.suppressed || !feature.error.isEmpty()) return false;
    if (feature.operation < 0 && feature.feature == BodyFeature::DatumPlane) return feature.datumValid;
    if (feature.operation < 0 && (feature.feature == BodyFeature::Helix || feature.feature == BodyFeature::ProjectedCurve || feature.feature == BodyFeature::ExtractedCurve || feature.feature == BodyFeature::SpatialSketch))
        return feature.curve != nullptr;
    return feature.deferredGeometry || feature.forgeBody != nullptr;
}

quint64 inheritedBody(const QVector<ExtrusionObject> &features, const ExtrusionObject &feature) {
    const auto owner = [&](int index) {
        return index >= 0 && index < features.size() ? features.at(index).modelBodyId : quint64(0);
    };
    if (isReferenceFeature(feature)) return 0;
    if (feature.operation >= 0) return owner(feature.firstBody);
    switch (feature.feature) {
    case BodyFeature::SurfaceTools: return feature.surfaceTool.mode==1 || feature.surfaceTool.mode==3 || (feature.surfaceTool.mode==4 && (feature.surfaceTool.mappingCopy || (!feature.surfaceTool.sources.isEmpty() && (feature.surfaceTool.sources.size()!=1 || feature.surfaceTool.sources[0].kind!=11)))) ? 0 : owner(feature.firstBody);
    case BodyFeature::Blend:
    case BodyFeature::SheetTrim:
    case BodyFeature::SheetExtend:
    case BodyFeature::Scale:
    case BodyFeature::VolumetricStructure:
    case BodyFeature::Sew:
    case BodyFeature::Shell:
    case BodyFeature::Thread:
        return owner(feature.firstBody);
    case BodyFeature::Transform:
        return feature.move.copy ? 0 : owner(feature.firstBody);
    case BodyFeature::Pattern:
        return feature.patternComponent > 0 ? 0 : owner(feature.firstBody);
    case BodyFeature::Draft:
    case BodyFeature::DeleteFace:
        // La prima componente prosegue la base; le altre sono corpi
        // distinti, con identita' assegnata alla creazione.
        return feature.deleteComponent > 0 ? 0 : owner(feature.firstBody);
    case BodyFeature::Thicken:
        // Tutta la superficie diventa un solido: lo stesso corpo; facce scelte: un corpo nuovo.
        return feature.offsetFaces.isEmpty() ? owner(feature.firstBody) : 0;
    case BodyFeature::Ruled:
    case BodyFeature::PlanarSurface:
    case BodyFeature::BoundarySurface:
    case BodyFeature::FillSurface:
        return 0;  // superfici nuove: le curve e i bordi scelti restano dei loro corpi
    case BodyFeature::Extrusion:
    case BodyFeature::Revolution:
    case BodyFeature::Sweep:
        if (feature.mergeOperation != 0 && !feature.mergeBodies.isEmpty()) return owner(feature.mergeBodies.first());
        return 0;
    default:
        return 0;
    }
}

}

quint64 inheritedModelBody(const QVector<ExtrusionObject> &features, const ExtrusionObject &feature) {
    return inheritedBody(features, feature);
}

int modelBodyTipIndex(const DocumentState &state, quint64 bodyId) {
    for (int index = state.extrusions.size() - 1; index >= 0; --index)
        if (state.extrusions.at(index).modelBodyId == bodyId && isValidHistoryStage(state.extrusions.at(index))) return index;
    return -1;
}

QVector<quint64> allocateFeatureIds(const QVector<ExtrusionObject> &features, qsizetype count) {
    QVector<quint64> ids;
    if (count <= 0) return ids;
    ids.reserve(count);
    QSet<quint64> reserved;
    quint64 candidate = 0;
    for (const auto &feature : features) {
        candidate = std::max(candidate, feature.featureId);
        reserved.insert(feature.featureId);
        visitGeometryRefs(feature, [&](const GeometryRef &ref, GeometryRefFamily, int) {
            if (isBodyRef(ref)) reserved.insert(ref.featureId);
        });
    }
    while (ids.size() < count) {
        ++candidate;
        if (candidate && !reserved.contains(candidate)) ids.append(candidate);
    }
    return ids;
}

void normalizeModelHistory(QVector<ExtrusionObject> &features, QVector<ModelBody> &modelBodies) {
    quint64 nextBody = 1;
    QHash<quint64, int> featureIndices;
    QSet<quint64> bodyIds;
    for (int index = 0; index < features.size(); ++index) {
        const auto &feature = features.at(index);
        if (feature.featureId && !featureIndices.contains(feature.featureId))
            featureIndices.insert(feature.featureId, index);
        if (feature.modelBodyId) nextBody = std::max(nextBody, feature.modelBodyId + 1);
    }
    for (const ModelBody &body : modelBodies)
        if (body.id) nextBody = std::max(nextBody, body.id + 1);

    const auto newIds = allocateFeatureIds(features, features.size() - featureIndices.size());
    qsizetype assigned = 0;
    for (int index = 0; index < features.size(); ++index) {
        ExtrusionObject &feature = features[index];
        if (featureIndices.value(feature.featureId, -1) != index) {
            feature.featureId = newIds.at(assigned++);
            featureIndices.insert(feature.featureId, index);
        }
        if (isReferenceFeature(feature)) {
            feature.modelBodyId = 0;
            continue;
        }
        // Una modifica a monte puo' cambiare il corpo della base lasciando
        // nei discendenti il vecchio ID, gia' consumato da una cucitura o
        // booleana. Riallinea tutti gli stadi in ordine di dipendenza, anche
        // alla lettura di documenti salvati prima di questa correzione.
        const quint64 inherited = inheritedBody(features, feature);
        if (inherited) feature.modelBodyId = inherited;
        if (!feature.modelBodyId) feature.modelBodyId = nextBody++;
        bodyIds.insert(feature.modelBodyId);
    }

    // Migrazione dei riferimenti nati prima della storyboard: l'indice resta
    // la cache usata dal grafo, l'ID impedisce che un riordino li leghi a una
    // feature diversa.
    const auto bindOwner = [&](GeometryRef &ref) {
        if (!isBodyRef(ref)) return;
        if (ref.featureId) ref.index = featureIndices.value(ref.featureId, -1);
        else if (ref.index >= 0 && ref.index < features.size()) ref.featureId = features.at(ref.index).featureId;
    };
    for (ExtrusionObject &feature : features)
        visitGeometryRefs(feature, [&](GeometryRef &ref, GeometryRefFamily, int) { bindOwner(ref); });

    // I flag dei risultati vengono spenti dai comandi che consumano un
    // operando. Non sono una nuova preferenza Nascondi del corpo logico.
    QSet<quint64> consumed;
    for (const auto &feature : features) {
        if (feature.historyRebuildPending || feature.suppressed || !feature.error.isEmpty()) continue;
        for (int operand : hiddenOperands(feature, features)) {
            if (operand < 0 || operand >= features.size()) continue;
            const quint64 id = features.at(operand).modelBodyId;
            if (id && id != feature.modelBodyId) consumed.insert(id);
        }
    }

    QHash<quint64, ModelBody> existing;
    for (const ModelBody &body : modelBodies)
        if (body.id && bodyIds.contains(body.id)) existing.insert(body.id, body);
    // Raggruppa una volta gli stadi: evita di scandire l'intera storia per
    // ogni corpo e conserva l'ordine della prima apparizione nel documento.
    QVector<quint64> ordered;
    QHash<quint64, QVector<int>> stages;
    for (int index = 0; index < features.size(); ++index) {
        const quint64 id = features.at(index).modelBodyId;
        if (!id) continue;
        auto found = stages.find(id);
        if (found == stages.end()) {
            ordered.append(id);
            found = stages.insert(id, {});
        }
        found.value().append(index);
    }

    QVector<ModelBody> bodies;
    int number = 1;
    for (quint64 id : ordered) {
        const bool hadBody = existing.contains(id);
        ModelBody body = existing.value(id);
        const quint64 previousTip = body.tipFeatureId;
        body.id = id;
        if (body.name.trimmed().isEmpty()) body.name = QStringLiteral("Corpo %1").arg(number);
        const QVector<int> &indices = stages[id];
        int tip = -1, lastActive = -1, lastWithoutError = -1, savedTip = -1;
        for (int index : indices) {
            const ExtrusionObject &feature = features.at(index);
            if (feature.suppressed) continue;
            lastActive = index;
            if (feature.historyRebuildPending || !feature.error.isEmpty()) continue;
            lastWithoutError = index;
            if (feature.featureId == previousTip) savedTip = index;
            if (isValidHistoryStage(feature)) tip = index;
        }
        // Durante la lettura le definizioni precedono la cache geometrica:
        // conserva il tip serializzato, o l'ultimo stadio senza errore dei
        // vecchi documenti, quando la geometria non e' ancora disponibile.
        if (tip < 0) tip = savedTip >= 0 ? savedTip : lastWithoutError;
        body.tipFeatureId = tip >= 0 ? features.at(tip).featureId : 0;
        // Il flag storico del tip registra la visibilita' del corpo anche per
        // i documenti precedenti al formato storyboard e quando un altro
        // corpo lo consuma. Se pero' la coda della storia e' fallita, il flag
        // del vecchio stadio valido era stato spento quando quella feature
        // era ancora il tip. Lo stesso vale per la coda da rigenerare:
        // lo stato del corpo e'
        // autorevole e va conservato.
        const bool inactiveTail = lastActive >= 0 && lastActive != tip
            && (features.at(lastActive).historyRebuildPending || !features.at(lastActive).error.isEmpty());
        // Lo stesso quando il tip si sposta da solo: una feature fallita che ora
        // riesce (riattivata, o corretta in "Modifica parametri") ha il flag
        // spento, perche' finche' falliva si mostrava lo stadio precedente.
        const bool tipMoved = hadBody && previousTip && tip >= 0 && features.at(tip).featureId != previousTip;
        // Se tutti gli stadi erano soppressi o falliti, il corpo non aveva
        // tip e ogni feature era nascosta. Il recupero della geometria deve
        // riprendere la preferenza del corpo, anche quando era nascosto a mano.
        const bool tipRecovered = hadBody && !previousTip && tip >= 0;
        if ((!hadBody || (!inactiveTail && !tipMoved && !tipRecovered && !consumed.contains(id))) && tip >= 0)
            body.visible = features.at(tip).visible;
        for (int index : indices) features[index].visible = index == tip && body.visible;
        bodies.append(body);
        ++number;
    }
    modelBodies = std::move(bodies);
}

void normalizeModelHistory(DocumentState &state) {
    normalizeModelHistory(state.extrusions, state.modelBodies);
    normalizeSketchHistory(state.sketches, state.extrusions);
}

int patternSourceIndex(const QVector<ExtrusionObject> &features, int index) {
    if (index < 0 || index >= features.size()) return index;
    const auto &part = features.at(index);
    const int root = part.firstBody;
    if (part.feature == BodyFeature::Pattern && part.patternComponent > 0
        && root >= 0 && root < features.size() && root != index
        && features.at(root).feature == BodyFeature::Pattern && features.at(root).patternComponent <= 0)
        return root;
    return index;
}

void remapFeatureBodies(QVector<ExtrusionObject> &features, const std::function<int(int)> &map) {
    for (auto &feature : features) {
        feature.firstBody = map(feature.firstBody);
        feature.secondBody = map(feature.secondBody);
        for (int &i : feature.booleanTools) i = map(i);
        for (int &i : feature.mergeBodies) i = map(i);
        visitGeometryRefs(feature, [&](GeometryRef &ref, GeometryRefFamily, int) {
            if (isBodyRef(ref)) ref.index = map(ref.index);
        });
    }
}

QVector<int> normalizePatternResultOrder(QVector<SketchObject> &sketches, QVector<ExtrusionObject> &features) {
    QVector<QVector<int>> children(features.size());
    for (int i = 0; i < features.size(); ++i) {
        const int root = patternSourceIndex(features, i);
        if (root != i) children[root].append(i);
    }
    QVector<int> order;
    for (int i = 0; i < features.size(); ++i) {
        if (patternSourceIndex(features, i) != i) continue;
        order.append(i);
        auto &parts = children[i];
        std::stable_sort(parts.begin(), parts.end(), [&](int a, int b) {
            return features.at(a).patternComponent < features.at(b).patternComponent;
        });
        order += parts;
    }
    bool changed = false;
    for (int i = 0; i < order.size(); ++i) if (order.at(i) != i) { changed = true; break; }
    if (!changed) return {};
    QVector<int> map(features.size(), -1);
    QVector<ExtrusionObject> reordered;
    reordered.reserve(features.size());
    for (int old : order) { map[old] = reordered.size(); reordered.append(features.at(old)); }
    const auto mapped = [&](int old) { return old >= 0 ? map.value(old, -1) : old; };
    remapFeatureBodies(reordered, mapped);
    remapSketchSupports(sketches, mapped);
    features = std::move(reordered);
    return map;
}

int storyFeatureLimit(const QVector<ExtrusionObject> &features, const QVector<StoryStep> &steps, int position) {
    if (position < 0 || position >= steps.size()) return features.size();
    int end = 0;
    for (int p = 0; p < position; ++p) if (!steps.at(p).sketch) {
        const int root = steps.at(p).index;
        int limit = root + 1;
        while (limit < features.size() && patternSourceIndex(features, limit) == root) ++limit;
        end = std::max(end, limit);
    }
    return end;
}

QVector<StoryStep> modelStory(const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &features) {
    QHash<quint64, int> featureIndices;
    for (int i = 0; i < features.size(); ++i) if (features.at(i).featureId) featureIndices.insert(features.at(i).featureId, i);
    QVector<QVector<int>> before(features.size() + 1);
    for (int s = 0; s < sketches.size(); ++s) {
        int anchor = featureIndices.value(sketches.at(s).beforeFeatureId, features.size());
        const int root = patternSourceIndex(features, anchor);
        if (root != anchor) {
            // Un vecchio ancoraggio fra madre e risultato resta dopo l'intera
            // operazione, altrimenti lo schizzo precederebbe il suo appoggio.
            anchor = root + 1;
            while (anchor < features.size() && patternSourceIndex(features, anchor) != anchor) ++anchor;
        }
        before[anchor].append(s);
    }
    QVector<StoryStep> result;
    for (int f = 0; f <= features.size(); ++f) {
        std::stable_sort(before[f].begin(), before[f].end(), [&](int a, int b) {
            return sketches.at(a).storyOrder < sketches.at(b).storyOrder;
        });
        for (int s : before.at(f)) result.append({true, s});
        if (f < features.size() && patternSourceIndex(features, f) == f) result.append({false, f});
    }
    return result;
}

void placeStorySketches(QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &features, const QVector<StoryStep> &order) {
    quint64 next = 0;
    for (int i = order.size() - 1; i >= 0; --i) {
        const auto step = order.at(i);
        if (!step.sketch) next = features.at(step.index).featureId;
        else {
            sketches[step.index].beforeFeatureId = next;
            sketches[step.index].storyOrder = i;
        }
    }
}

void normalizeSketchHistory(QVector<SketchObject> &sketches, QVector<ExtrusionObject> &features) {
    quint64 next = 1;
    for (const auto &s : sketches) next = std::max(next, s.storyId + 1);
    QSet<quint64> reserved;
    const auto allocateId = [&] {
        if (reserved.isEmpty()) {
            // Un riferimento orfano conserva il suo ID anche dopo la cancellazione.
            reserved.insert(0);
            const auto reserveSource = [&](const GeometryRef &ref, auto, int) {
                if (isSketchRef(ref)) reserved.insert(ref.featureId);
            };
            for (const auto &sketch : std::as_const(sketches)) {
                reserved.insert(sketch.storyId);
                visitSketchGeometryRefs(sketch, reserveSource);
            }
            for (const auto &feature : std::as_const(features)) visitGeometryRefs(feature, reserveSource);
        }
        while (reserved.contains(next)) ++next;
        const auto id = next++;
        reserved.insert(id);
        return id;
    };
    QSet<quint64> seen;
    for (int s = 0; s < sketches.size(); ++s) {
        auto &sketch = sketches[s];
        QSet<quint64> parameterIds;
        for (const auto &constraint : sketch.geometricConstraints)
            sketch.nextParameterId = std::max(sketch.nextParameterId, constraint.parameterId + 1);
        for (auto &constraint : sketch.geometricConstraints) {
            if (!constraint.parameterId || parameterIds.contains(constraint.parameterId))
                constraint.parameterId = sketch.nextParameterId++;
            parameterIds.insert(constraint.parameterId);
        }
        if (!sketch.support && sketch.datumPlane >= 0 && sketch.datumPlane < features.size()) {
            auto ref = std::make_shared<GeometryRef>();
            ref->kind = 8; ref->index = sketch.datumPlane; ref->featureId = features.at(sketch.datumPlane).featureId;
            sketch.support = std::move(ref);
        }
        if (sketch.storyId && !seen.contains(sketch.storyId)) { seen.insert(sketch.storyId); continue; }
        sketch.storyId = allocateId();
        seen.insert(sketch.storyId);
        sketch.beforeFeatureId = 0;
        sketch.storyOrder = s;
        // Migrazione: conserva il contesto che l'albero mostrava, davanti al
        // primo utilizzatore; gli schizzi liberi restano alla fine.
        for (int f = 0; f < features.size(); ++f) if (sketchesOf(features.at(f)).contains(s)) {
            sketch.beforeFeatureId = features.at(f).featureId;
            break;
        }
    }
    const auto bindSketchOwner = [&](GeometryRef &ref) {
        if (!isSketchRef(ref)) return;
        if (ref.index >= 0 && ref.index < sketches.size()) {
            const auto id = sketches.at(ref.index).storyId;
            if (!ref.featureId || ref.featureId == id) {
                ref.featureId = id;
                return;
            }
        }
        ref.index = -1;
        if (!ref.featureId) return;
        for (int i = 0; i < sketches.size(); ++i)
            if (sketches.at(i).storyId == ref.featureId) { ref.index = i; break; }
    };
    for (int i = 0; i < features.size(); ++i)
        if (features.at(i).feature == BodyFeature::SpatialSketch || features.at(i).feature == BodyFeature::Thread)
            visitGeometryRefs(features[i], {GeometryRefFamily::SpatialBridgeSources, GeometryRefFamily::ThreadCenters, GeometryRefFamily::ThreadDirection},
                              [&](GeometryRef &ref, GeometryRefFamily, int) { bindSketchOwner(ref); });
    for (auto &sketch : sketches) visitSketchGeometryRefs(sketch, [&](GeometryRef &ref, SketchGeometryRefFamily, int) {
        if (isBodyRef(ref)) {
            if (!ref.featureId && ref.index >= 0 && ref.index < features.size()) ref.featureId = features[ref.index].featureId;
            return;
        }
        bindSketchOwner(ref);
    });
}

QString storySketchDependencyError(const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &features,
                                   const QVector<StoryStep> &order) {
    QVector<int> sp(sketches.size(), -1), fp(features.size(), -1);
    for (int i = 0; i < order.size(); ++i) {
        const auto step = order.at(i);
        auto &positions = step.sketch ? sp : fp;
        if (step.index < 0 || step.index >= positions.size() || positions.at(step.index) >= 0)
            return QStringLiteral("Sequenza della storia non valida.");
        positions[step.index] = i;
    }
    for (int f = 0; f < features.size(); ++f)
        if (patternSourceIndex(features, f) != f) fp[f] = fp.at(patternSourceIndex(features, f));
    if (sp.contains(-1) || fp.contains(-1)) return QStringLiteral("La storia deve contenere tutti gli schizzi e le lavorazioni.");
    for (int f = 0; f < features.size(); ++f) for (int s : sketchesOf(features.at(f)))
        if (s >= 0 && s < sp.size() && sp.at(s) >= fp.at(f))
            return QStringLiteral("\"%1\" deve precedere \"%2\", che lo utilizza.").arg(sketches.at(s).name, features.at(f).name);
    const auto referenceError = [&](int s, const GeometryRef &ref) -> QString {
        const bool body = isBodyRef(ref), sketch = isSketchRef(ref);
        if (!body && !sketch) return {};
        const auto &positions = body ? fp : sp;
        int index = ref.index;
        if (ref.featureId) {
            index = -1;
            if (body) {
                for (int f = 0; f < features.size(); ++f) if (features.at(f).featureId == ref.featureId) { index = f; break; }
            } else {
                for (int i = 0; i < sketches.size(); ++i) if (sketches.at(i).storyId == ref.featureId) { index = i; break; }
            }
        }
        if (index < 0 || index >= positions.size() || positions.at(index) >= sp.at(s))
            return QStringLiteral("\"%1\" deve restare dopo il riferimento che utilizza.").arg(sketches.at(s).name);
        return {};
    };
    for (int s = 0; s < sketches.size(); ++s) {
        const auto &sketch = sketches.at(s);
        if (sketch.datumPlane >= 0) {
            GeometryRef ref; ref.kind = 8; ref.index = sketch.datumPlane;
            const QString error = referenceError(s, ref); if (!error.isEmpty()) return error;
        }
        QString error;
        visitSketchGeometryRefs(sketch, [&](const GeometryRef &ref, SketchGeometryRefFamily, int) {
            if (error.isEmpty()) error = referenceError(s, ref);
        });
        if (!error.isEmpty()) return error;
    }
    return {};
}

void remapSketchSupports(QVector<SketchObject> &sketches, const std::function<int(int)> &map) {
    for (auto &sketch : sketches) {
        if (sketch.datumPlane >= 0) sketch.datumPlane = map(sketch.datumPlane);
        visitSketchGeometryRefs(sketch, [&](GeometryRef &ref, SketchGeometryRefFamily, int) {
            if (isBodyRef(ref)) ref.index = map(ref.index);
        });
    }
}

}

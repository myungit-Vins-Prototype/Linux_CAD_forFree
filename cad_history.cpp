#include "cad_history.h"

#include <QHash>
#include <QSet>
#include <algorithm>

#include <utility>

namespace ForgeCad {

namespace {

// La geometria esatta e le configurazioni restano negli snapshot. Le mesh
// delle istanze flessibili si recuperano dalla vista o si rigenerano al ripristino.
void discardFlexibleDisplays(DocumentState &state) {
    if (!state.assemblyDocument) return;
    QSet<quint64> models;
    for (const auto &body:std::as_const(state.extrusions))
        if (body.feature==BodyFeature::Imported && body.modelBodyId && body.importData.startsWith("FBR4"))
            models.insert(body.modelBodyId);
    if (models.isEmpty()) return;
    for (int i=0;i<state.extrusions.size();++i) {
        const auto &body=state.extrusions.at(i);
        if (body.forgeBody && models.contains(body.modelBodyId) && body.display.quality>=0 &&
            (body.feature==BodyFeature::Imported || body.feature==BodyFeature::Transform))
            state.extrusions[i].display={};
    }
}

void recoverSharedDisplays(DocumentState &restored,const DocumentState &previous) {
    if (!restored.assemblyDocument) return;
    const auto count=std::min(restored.extrusions.size(),previous.extrusions.size());
    for (qsizetype i=0;i<count;++i) {
        const auto &body=restored.extrusions.at(i);
        const auto &other=previous.extrusions.at(i);
        if (body.display.quality<0 && other.display.quality>=0 && body.forgeBody &&
            body.forgeBody==other.forgeBody && body.featureId==other.featureId &&
            (body.feature==BodyFeature::Imported || body.feature==BodyFeature::Transform))
            restored.extrusions[i].display=other.display;
    }
}

void keepProfileSourceHighWater(DocumentState &restored, const DocumentState &previous) {
    QHash<quint64, const SketchObject *> byStory;
    for (const auto &sketch : previous.sketches)
        if (sketch.storyId) byStory.insert(sketch.storyId, &sketch);
    const auto retain = [](SketchProfileSources &sources, qsizetype size, quint64 minimum) {
        if (minimum <= sources.after(size)) return;
        sources.materialize(size);
        sources.next = minimum;
    };
    for (qsizetype i = 0; i < restored.sketches.size(); ++i) {
        auto &sketch = restored.sketches[i];
        const SketchObject *old = byStory.value(sketch.storyId);
        if (!sketch.storyId && i < previous.sketches.size() && !previous.sketches.at(i).storyId)
            old = &previous.sketches.at(i);
        if (!old) continue;
        retain(sketch.segmentSources, sketch.segments.size(), old->segmentSources.after(old->segments.size()));
        retain(sketch.curveSources, sketch.curves.size(), old->curveSources.after(old->curves.size()));
    }
}

}

void History::record(const DocumentState &current) {
    undo_.append(current);
    discardFlexibleDisplays(undo_.last());
    if (undo_.size() > limit_) undo_.removeFirst();
    redo_.clear();
}

bool History::undo(DocumentState &current) {
    if (undo_.isEmpty()) return false;
    const auto identity = current.version; const auto base = current.baseCheckinId;
    redo_.append(std::move(current));
    current = undo_.takeLast();
    recoverSharedDisplays(current, redo_.back());
    discardFlexibleDisplays(redo_.back());
    keepProfileSourceHighWater(current, redo_.back());
    current.version = identity; current.baseCheckinId = base;
    return true;
}

bool History::redo(DocumentState &current) {
    if (redo_.isEmpty()) return false;
    const auto identity = current.version; const auto base = current.baseCheckinId;
    undo_.append(std::move(current));
    current = redo_.takeLast();
    recoverSharedDisplays(current, undo_.back());
    discardFlexibleDisplays(undo_.back());
    keepProfileSourceHighWater(current, undo_.back());
    current.version = identity; current.baseCheckinId = base;
    return true;
}

void History::clear() {
    undo_.clear();
    redo_.clear();
}

}

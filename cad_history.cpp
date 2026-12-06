#include "cad_history.h"

#include <QHash>

#include <utility>

namespace ForgeCad {

namespace {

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
    if (undo_.size() > limit_) undo_.removeFirst();
    redo_.clear();
}

bool History::undo(DocumentState &current) {
    if (undo_.isEmpty()) return false;
    const auto identity = current.version; const auto base = current.baseCheckinId;
    redo_.append(std::move(current));
    current = undo_.takeLast();
    keepProfileSourceHighWater(current, redo_.back());
    current.version = identity; current.baseCheckinId = base;
    return true;
}

bool History::redo(DocumentState &current) {
    if (redo_.isEmpty()) return false;
    const auto identity = current.version; const auto base = current.baseCheckinId;
    undo_.append(std::move(current));
    current = redo_.takeLast();
    keepProfileSourceHighWater(current, undo_.back());
    current.version = identity; current.baseCheckinId = base;
    return true;
}

void History::clear() {
    undo_.clear();
    redo_.clear();
}

}

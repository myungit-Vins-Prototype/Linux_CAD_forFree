#ifndef FORGECAD_SKETCH_REFERENCE_USAGE_H
#define FORGECAD_SKETCH_REFERENCE_USAGE_H
#include "cad_types.h"
namespace ForgeCad {
QVector<ConstraintRef> sketchConstraintReferences(const SketchConstraint &constraint);
struct SketchReferenceRemap {
    QVector<int> segments, curves; // vuote: invariati; altrimenti vecchio -> nuovo
    bool changed() const { return !segments.isEmpty() || !curves.isEmpty(); }
};
// Rimuove soltanto cache automatiche senza vincoli o consumatori. Conserva
// conversioni esplicite, ogni vincolo esistente e tutti i riferimenti a valle.
SketchReferenceRemap pruneUnusedSketchReferences(int index, QVector<SketchObject> &sketches,
    QVector<ExtrusionObject> &bodies, const QVector<ConstraintRef> &pending = {});
void pruneUnusedSketchReferences(DocumentState &state);
// Conserva la selezione esplicita con una sentinella se manca un tratto.
void remapSketchPathIndices(QVector<int> &segments, QVector<int> &curves,
                            const QVector<int> &segmentMap, const QVector<int> &curveMap);
}
#endif

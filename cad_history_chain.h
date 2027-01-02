#ifndef FORGECAD_HISTORY_CHAIN_H
#define FORGECAD_HISTORY_CHAIN_H

#include "cad_types.h"
#include <QSet>

namespace ForgeCad {

// La base di una fusione/sottrazione di profilo e' lo stadio precedente del
// corpo logico, distinto dai riferimenti espliciti a facce, bordi e assi.
// Restituisce le feature ricollegate; un insieme vuoto considera tutti i corpi.
QVector<int> reconnectMergedHistory(QVector<ExtrusionObject> &features,
                                   const QSet<quint64> &bodyIds = {});

// Per ogni posizione della storia, posizioni degli utilizzatori diretti nella
// definizione (anche soppressi). Le copie confluiscono nell'evento di origine.
QVector<QVector<int>> storyUses(const QVector<SketchObject> &sketches,
                                const QVector<ExtrusionObject> &features,
                                const QVector<StoryStep> &story);

struct HistoryDependents {
    QVector<bool> features;
    QSet<int> sketches;
};

// Chiude le modifiche sulle dipendenze di lavorazioni e schizzi, includendo i semi.
HistoryDependents historyDependents(const QVector<SketchObject> &sketches,
                                   const QVector<ExtrusionObject> &features,
                                   const QVector<bool> &changedFeatures,
                                   const QSet<int> &changedSketches);

// Le cache dei consumatori di una definizione ricollegata non rappresentano
// piu' il documento. Propaga anche attraverso appoggi/riferimenti degli schizzi.
void invalidateHistoryCaches(DocumentState &state, const QVector<int> &changed);

}
#endif

#ifndef FORGECAD_MODEL_HISTORY_H
#define FORGECAD_MODEL_HISTORY_H

#include "cad_types.h"
#include <functional>

namespace ForgeCad {

// Nuovi ID distinti da quelli esistenti e dai proprietari di riferimenti
// ancora citati nelle feature del documento, compresi quelli orfani.
QVector<quint64> allocateFeatureIds(const QVector<ExtrusionObject> &features, qsizetype count);

// Completa/migra gli identificatori della storyboard e sincronizza il vecchio
// flag di visibilita' delle feature: per ogni corpo e' visibile soltanto
// l'ultimo stadio valido; le feature successive in errore restano nella storia.
void normalizeModelHistory(DocumentState &state);
void normalizeModelHistory(QVector<ExtrusionObject> &features, QVector<ModelBody> &bodies);

// I risultati separati di una ripetizione appartengono alla stessa operazione.
int patternSourceIndex(const QVector<ExtrusionObject> &features, int index);
void remapFeatureBodies(QVector<ExtrusionObject> &features, const std::function<int(int)> &map);
// Da usare dopo la decodifica completa: sposta anche le cache insieme ai record.
// Restituisce la mappa vecchio->nuovo, vuota quando l'ordine e' gia' corretto.
QVector<int> normalizePatternResultOrder(QVector<SketchObject> &sketches, QVector<ExtrusionObject> &features);
int storyFeatureLimit(const QVector<ExtrusionObject> &features, const QVector<StoryStep> &steps, int position);

// Sequenza unificata: gli schizzi conservano una posizione propria anche
// quando nessuna lavorazione li usa. Gli indici sono solo viste operative.
QVector<StoryStep> modelStory(const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &features);
void normalizeSketchHistory(QVector<SketchObject> &sketches, QVector<ExtrusionObject> &features);
void placeStorySketches(QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &features, const QVector<StoryStep> &order);
QString storySketchDependencyError(const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &features,
                                   const QVector<StoryStep> &order);

// Ricalcola le cache operative degli appoggi dopo riordino/eliminazione,
// mantenendo l'identita' persistente e senza mutare le istantanee Undo.
void remapSketchSupports(QVector<SketchObject> &sketches, const std::function<int(int)> &map);

// Corpo logico di cui la feature e' uno stadio per le sue dipendenze (la base
// di un raccordo, il primo corpo in cui si fonde un'estrusione, la prima
// superficie di una cucitura...), 0 se apre un corpo nuovo.
quint64 inheritedModelBody(const QVector<ExtrusionObject> &features, const ExtrusionObject &feature);

// Indice dell'ultimo stadio valido di un corpo.
int modelBodyTipIndex(const DocumentState &state, quint64 bodyId);

}

#endif

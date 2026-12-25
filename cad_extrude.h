#ifndef FORGECAD_EXTRUDE_H
#define FORGECAD_EXTRUDE_H

#include <QString>
#include <QVector>
#include <functional>

#include "cad_types.h"
#include "fk_topology.h"

// Estrusione con le condizioni di fine (fino a un punto, a uno spigolo, a una
// faccia o a un piano) e la fusione con altri solidi (unione o sottrazione,
// anche con i corpi scelti in automatico). Tutto sul B-rep esatto.
namespace ForgeCad {

// Corpo dell'estrusione `body` (BodyFeature::Extrusion, indice `index`): i
// riferimenti e i corpi da fondere vengono da `sketches` e `bodies` (indici
// minori). Con `body.mergeProbe` i corpi di mergeBodies sono candidati e vi
// restano solo quelli che hanno punti in comune con l'estrusione. Con
// `body.mergeCutOnOverlap` la sovrapposizione con un candidato cambia
// mergeOperation in sottrazione e lascia in mergeBodies i soli solidi tagliati.
ForgeBody forgeExtrusionFeature(ExtrusionObject &body, int index, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies,
                                QString *error);

// Applica al risultato gia' costruito di una funzione l'unione o la
// sottrazione richieste da mergeOperation. Usata dalle estrusioni e dagli
// sweep; con mergeProbe conserva in mergeBodies soltanto i solidi toccati.
ForgeBody forgeMergeFeatureResult(ExtrusionObject &body, const ForgeBody &result, int index,
                                  const QVector<ExtrusionObject> &bodies, QString *error);

// Estrusione e corpo hanno punti in comune: per l'unione si toccano (il
// risultato ha meno componenti), per la sottrazione si sovrappongono.
bool forgeSharesMaterial(const ForgeBody &tool, const ForgeBody &body, bool subtract);

// Due body in uno solo senza booleana: pezzi separati, anche se si toccano
// lungo uno spigolo o in un vertice, dove l'unione non e' un solido.
ForgeBody forgeCombined(const ForgeBody &first, const ForgeBody &second);

// Solo le shell di `body` per cui `keep` e' vero, come body nuovo (vuoto: nessuna).
ForgeBody forgeKeepShells(const ForgeBody &body, const std::function<bool(const Kernel::Body &, Kernel::ShellId)> &keep);

// Componenti del body: solidi separati (shell esterne; le cavita' dentro un
// altro solido non contano) e superfici separate (lamine connesse).
void forgeComponentCounts(const ForgeBody &body, int &solids, int &sheets);

}

#endif

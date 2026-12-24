#ifndef FORGECAD_FEATURE_BUILD_H
#define FORGECAD_FEATURE_BUILD_H

#include "cad_types.h"

namespace ForgeCad {

// Componenti dello sformo, con origini ricondotte al solido di partenza.
QVector<ForgeBody> draftComponents(const ExtrusionObject &body, int index, const QVector<ExtrusionObject> &bodies);

// Riserva per la conferma lo stesso ID che assegnerà la normalizzazione della storia.
void assignCreationFeatureId(ExtrusionObject &body, const QVector<ExtrusionObject> &bodies);

// Costruzione della feature da copie di schizzi e stadi precedenti. Il modulo
// non accede alla GUI e puo' essere usato dai worker e dalle anteprime.
// buildGeometry aggiorna risultato, tipo ed errore; buildBody gestisce anche
// cache al caricamento, tessellazione e istanze delle ripetizioni.
void buildGeometry(ExtrusionObject &body, int index, const QVector<SketchObject> &sketches,
                   const QVector<ExtrusionObject> &bodies);
void buildBody(ExtrusionObject &body, int index, const QVector<SketchObject> &sketches,
               const QVector<ExtrusionObject> &bodies, int quality, bool prepareDisplay = true);
void tessellateGeometry(const ExtrusionObject &body, int quality, BodyDisplay &display);
// Come tessellateGeometry, ma un errore resta in display.failure: la mesh di
// un corpo non deve interrompere il documento. L'annullamento si propaga.
void tessellateForScene(const ExtrusionObject &body, int quality, BodyDisplay &display);
// Avviso per una mesh mancante o incompleta, vuoto se la mesh e' completa.
QString displayIssue(const BodyDisplay &display);
void configurePatternInstances(ExtrusionObject &body, int index, const QVector<SketchObject> &sketches,
                               const QVector<ExtrusionObject> &bodies);

}

#endif

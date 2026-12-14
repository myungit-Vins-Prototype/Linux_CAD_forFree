#ifndef FORGECAD_PATTERN_H
#define FORGECAD_PATTERN_H

#include <QString>
#include <QVector>
#include <vector>

#include "cad_types.h"
#include "fk_math.h"

// Ripetizione dei corpi e delle funzioni (BodyFeature::Pattern, vedi
// PatternParameters): movimenti esatti (traslazioni, rotazioni, simmetrie di
// fk_transform), unione dei solidi e raccolta delle superfici in shell separate.
namespace ForgeCad {

// Ammissibilita condivisa fra pannello e costruzione: strumenti di unione/
// differenza, estrusioni, rivoluzioni e sweep solidi associati a corpi.
bool patternFeatureSupported(const ExtrusionObject &source);

// Le trasformazioni delle istanze oltre all'originale (per lo specchio la
// simmetria), dai riferimenti risolti sulla geometria del corpo `owner`
// (i corpi dei riferimenti hanno indice minore).
// Massimo 500 trasformazioni oltre all'originale. Conteggi fuori limite
// rifiutati prima delle allocazioni; su errore l'output e' vuoto.
bool patternPlacements(const PatternParameters &pattern, int owner, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies,
                       std::vector<Kernel::Transform3> &placements, QString *error, int source = -1);

// Il corpo con le sue copie (unione dei solidi, shell separate per le superfici;
// senza l'originale se !keepOriginal).
ForgeBody forgePattern(const ForgeBody &base, const std::vector<Kernel::Transform3> &placements, bool keepOriginal, QString *error);

// Ripetizione della funzione: `target` unito (operation Union) o meno
// (Difference) lo strumento e tutte le sue copie.
ForgeBody forgePatternFeature(const ForgeBody &target, const ForgeBody &tool, BooleanOperation operation,
                              const std::vector<Kernel::Transform3> &placements, QString *error, bool keepOriginal = true);

// Raccoglie istanze gia rigenerate/trasformate: unione solidi o shell separate.
ForgeBody forgePatternBodies(const std::vector<ForgeBody> &bodies, QString *error);

// Componenti esatte: shell separate per le superfici; per i solidi le
// shell dei vuoti restano associate alla shell esterna che le contiene.
QVector<ForgeBody> forgePatternComponents(const ForgeBody &result, QString *error);

// Spostamento del corpo (BodyFeature::Transform, `move`): rotazione attorno
// all'asse risolto, poi traslazione (transformBody: esatto).
ForgeBody forgeMoveBody(const ForgeBody &base, const TransformParameters &move, int mobile, int owner, const QVector<SketchObject> &sketches,
                        const QVector<ExtrusionObject> &bodies, QString *error);

}

#endif

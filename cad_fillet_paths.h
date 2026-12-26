#ifndef FORGECAD_FILLET_PATHS_H
#define FORGECAD_FILLET_PATHS_H
#include "cad_types.h"
#include "fk_blend_paths.h"
namespace ForgeCad {
struct FilletPathGeometry {
  QVector<int> edges;
  Kernel::BlendPath path;
};
// Completa esplicitamente i bordi selezionati con i rispettivi contorni
// chiusi di cavita' estruse. Fallimento atomico per contorni ambigui.
QVector<EdgePoint> filletCavityContours(const ForgeBody &body, const QVector<EdgePoint> &edges, QString *error = nullptr);
struct FilletEdgeSuggestion {
    QString label, caption;
    QVector<EdgePoint> preview; // soli bordi da evidenziare
    QVector<EdgePoint> selection; // riferimenti finali, in ordine
};
// La riga attiva individua il bordo di partenza. Con due facce si può
// sostituire la coppia di contorni con i soli bordi condivisi.
QVector<FilletEdgeSuggestion> filletEdgeSuggestions(const ForgeBody &body,
    const QVector<EdgePoint> &references, int row, QString *error = nullptr);
// Le voci restano associate agli indici dell'elenco selezione originale.
QVector<FilletPathGeometry> filletPathGeometry(const ForgeBody &body,
                                               const QVector<EdgePoint> &edges,
                                               QString *error = nullptr);
QVector<FilletRadiusHandle> filletStations(const ForgeBody &body,
                                           const FilletPathGeometry &geometry,
                                           const FilletPathSpec &parameters,
                                           int pathIndex);
} // namespace ForgeCad
#endif

#ifndef FORGECAD_SKETCH_REGIONS_H
#define FORGECAD_SKETCH_REGIONS_H

#include <QPointF>
#include <QString>
#include <QVector>
#include <vector>

#include "cad_features.h"
#include "cad_types.h"
#include "fk_arrangement.h"

// Aree racchiuse di uno schizzo: riconoscimento, riferimento persistente
// (SketchRegionRef) e regioni esatte per estrusione e rivoluzione.
namespace ForgeCad {

struct SketchAreas {
    std::vector<Kernel::ProfileSegment> segments;  // forgeSketchSegments
    std::vector<SketchRegionSide> sources;         // identita' persistente di ogni tratto
    Kernel::ProfileArrangement arrangement;
    std::vector<Kernel::Vec2> interior;            // un punto interno per area

    int count() const { return int(arrangement.cells.size()); }
    // I contorni si incontrano: tutto il profilo non e' una scelta possibile.
    bool divided() const { return arrangement.branching; }
};

// Aree dello schizzo, senza la geometria di costruzione. Eccezione se un
// incontro fra tratti non si risolve.
SketchAreas sketchAreas(const SketchObject &sketch);
// Area che contiene il punto (-1: nessuna).
int sketchAreaAt(const SketchAreas &areas, const QPointF &point);

// Riferimento a un'area: dipende solo dai tratti del suo contorno. Tratti
// aggiunti dopo non lo cambiano, nemmeno se dividono l'area.
SketchRegionRef sketchAreaReference(const SketchAreas &areas, int area);
// Aree comprese nei riferimenti; `unresolved` riceve i riferimenti senza area.
QVector<int> referencedSketchAreas(const SketchAreas &areas, const QVector<SketchRegionRef> &references,
                                   QVector<SketchRegionRef> *unresolved = nullptr);
// Aggiunge l'area o, se e' gia' compresa, la toglie lasciando le altre.
void toggleSketchArea(const SketchAreas &areas, int area, QVector<SketchRegionRef> &references);

// Aree scelte come punti interni alle celle generate dai soli tratti `inputs`.
struct SketchAreaSelection {
    std::vector<int> inputs;
    std::vector<Kernel::Vec2> points;
};
// Falso con il messaggio se un riferimento non si ritrova in modo univoco.
bool selectSketchAreas(const SketchObject &sketch, const QVector<SketchRegionRef> &references, SketchAreaSelection &selection, QString *error);
// Regioni esatte della scelta; `segments` sono quelli dello schizzo, anche dopo un movimento rigido.
std::vector<Kernel::ProfileRegion> selectedRegions(const std::vector<Kernel::ProfileSegment> &segments, const SketchAreaSelection &selection);
bool sketchAreaRegions(const SketchObject &sketch, const QVector<SketchRegionRef> &references, std::vector<Kernel::ProfileRegion> &regions,
                       QString *error);

// Lato delle aree scelte rispetto all'asse, come revolutionProfileSide (senza aree: tutto il profilo).
int revolutionAreaSide(const SketchObject &sketch, const QVector<SketchRegionRef> &references, const QPointF &point, const QPointF &direction,
                       QString *error);

}

#endif

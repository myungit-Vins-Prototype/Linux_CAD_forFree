#ifndef FORGECAD_DATUM_H
#define FORGECAD_DATUM_H

#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>

#include "cad_types.h"
#include "fk_math.h"
#include "fk_sweep.h"

// Piani di costruzione (BodyFeature::DatumPlane): i riferimenti (GeometryRef)
// si risolvono sulla geometria esatta del corpo (body del kernel), degli
// schizzi e degli assi.
namespace ForgeCad {

// Risolve il corpo precedente a owner per ID persistente o, nei file legacy, per indice.
int referenceBody(const GeometryRef &ref, int owner, const QVector<ExtrusionObject> &bodies);

// Ruoli dei riferimenti nei modi (maschera di bit).
// DatumRoleFace: una faccia qualsiasi, anche curva (la fine di un'estrusione).
enum DatumRole { DatumRolePlane = 1, DatumRolePoint = 2, DatumRoleLine = 4, DatumRoleCurve = 8, DatumRoleFace = 16 };

struct DatumMode {
    QString name;
    QVector<int> roles;   // un ruolo per riferimento
    QStringList labels;   // etichetta di ogni riferimento nella finestra
    bool distance = false, angle = false, onCurve = false;
};
// I modi di DatumParameters::mode, nell'ordine.
const QVector<DatumMode> &datumModes();

// Riferimento risolto: cosa puo' fare (punto, retta, piano, curva) e la sua geometria.
struct ResolvedRef {
    int face = -1; // faccia effettiva risolta, quando il riferimento e' una faccia del corpo
    bool hasPoint = false, hasLine = false, hasPlane = false, hasCurve = false;
    Kernel::Vec3 point;      // il punto; per retta e piano un loro punto
    Kernel::Vec3 direction;  // retta: direzione unitaria; piano: normale unitaria
    // Curva: punto piu' vicino a q e tangente unitaria in quel punto.
    std::function<bool(const Kernel::Vec3 &q, Kernel::Vec3 &foot, Kernel::Vec3 &tangent)> nearest;
};

// Conserva il comportamento storico dei riferimenti privi di nome.
enum class GeometryRefTopology { Legacy, RequireName, RequireNamedEndpoint };

// Risolve il riferimento per il corpo `owner` (i corpi usati devono avere indice minore).
bool resolveGeometryRef(const GeometryRef &ref, int owner, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies,
                        ResolvedRef &resolved, QString *error);
bool resolveGeometryRef(const GeometryRef &ref, int owner, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies,
                        ResolvedRef &resolved, QString *error, GeometryRefTopology topology);

// Appoggio di uno schizzo: se la faccia ha un nome persistente richiede
// una risoluzione genealogica univoca; mai un piano sostitutivo per indice
// o prossimita'. Piani di origine/datum e facce legacy restano compatibili.
bool resolveSketchSupport(const GeometryRef &ref, int owner, const QVector<SketchObject> &sketches,
                          const QVector<ExtrusionObject> &bodies, ResolvedRef &resolved, QString *error,
                          const SketchFrame *previous = nullptr);

// Tratti esatti di un riferimento curva, usato per intero: lo spigolo del
// corpo (la sua curva sul suo intervallo), l'entita' dello schizzo (il
// segmento, o i tratti di curveGeometry portati nel piano dello schizzo), la
// curva di un corpo curva (elica, spirale) sul suo dominio. Gli assi del
// modello e gli altri riferimenti non sono curve limitate: false con l'errore.
// Curva di un corpo curva (eliche, curve proiettate) per un riferimento:
// con piu' curve (ProjectedCurve) quella piu' vicina al punto del riferimento.
ForgeCurve bodyCurveNear(const ExtrusionObject &body, const EdgePoint &point);
// I rami nuovi sono risolti per genealogia persistente, mai per vicinanza.
ForgeCurve bodyCurveForReference(const ExtrusionObject &body, const GeometryRef &reference);
void setCurveReferenceComponent(GeometryRef &reference,const ExtrusionObject &body,int component);


bool geometryRefPath(const GeometryRef &ref, int owner, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies,
                     std::vector<Kernel::PathSegment> &segments, QString *error);
bool geometryRefPath(const GeometryRef &ref, int owner, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies,
                     std::vector<Kernel::PathSegment> &segments, QString *error, GeometryRefTopology topology);

// Punti notevoli associativi di uno spigolo (kind 4). La genealogia resta
// quella dello spigolo, element.kind distingue il punto dalla curva intera.
constexpr int kDatumEdgeMidpoint = 101;
constexpr int kDatumEdgeCenter = 102;
inline bool isDatumEdgePoint(const GeometryRef &ref) {
    return ref.kind == 4 && (ref.element.kind == kDatumEdgeMidpoint || ref.element.kind == kDatumEdgeCenter);
}

struct DatumHandle {
    Kernel::Vec3 origin{}, axis{}, radial{};
    double distance = 0;
};

// Il piano del corpo `index` (origine = centro a video, asse X, normale).
bool computeDatum(const DatumParameters &parameters, int index, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies,
                  SketchFrame &frame, QString *error, DatumHandle *handle = nullptr);

// Nome breve del riferimento (finestre, albero).
QString geometryRefText(const GeometryRef &ref, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies);

// Ruoli che un riferimento di questo tipo puo' avere (prima di risolverlo).
int geometryRefRoles(const GeometryRef &ref, const QVector<SketchObject> &sketches);

}

#endif

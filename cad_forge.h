#ifndef FORGECAD_FORGE_H
#define FORGECAD_FORGE_H

#include <QByteArray>
#include <QString>
#include <QVector3D>
#include <vector>

#include "cad_features.h"
#include "cad_types.h"
#include "fk_math.h"
#include "fk_profile.h"
#include "fk_sweep.h"
#include "fk_loft.h"

// Modellazione con il kernel proprio (kernel/, ForgeCad::Kernel): la geometria
// esatta dello schizzo (le curve di cad_curve_solver), il collegamento degli
// estremi entro kSketchConnectionTolerance e le regole di annidamento dei
// contorni di fk_profile.
namespace ForgeCad::Kernel { enum class BooleanOperation; }

namespace ForgeCad {

struct BuildDiagnostic;

// Booleana interna: propaga le eccezioni e conserva anche esiti vuoti.
// Registra la genealogia dichiarata nell'ordine esatto degli operandi.
ForgeBody forgeBooleanWithHistory(const ForgeBody &first, const ForgeBody &second, Kernel::BooleanOperation operation);

// Tratti esatti dello schizzo nel suo piano (nel nuovo kernel).
std::vector<Kernel::ProfileSegment> forgeSketchSegments(const SketchObject &sketch,
                                                       std::vector<SketchPathSource> *sources = nullptr);

// Sistema del piano di schizzo e altezza con segno lungo la sua normale.
void forgeSketchFrame(const SketchObject &sketch, double distance, Kernel::Frame3 &frame, double &height);

// Estrusione dei contorni chiusi dello schizzo (piu' regioni: un solo body
// con piu' solidi) o, se non ce ne sono, delle catene aperte (una lamina,
// Body::isSheet). nullptr e messaggio in `error` se non riesce.
// `start`: la base parte dal piano dello schizzo spostato di `start` nel verso
// di extrusionVector (estrusioni simmetriche o nei due versi).
// surfaceOnly: anche i contorni chiusi danno una lamina (fianchi senza base e coperchio).
// areas: solo le aree scelte dello schizzo (cad_sketch_regions); vuoto: tutto il profilo.
ForgeBody forgeExtrusion(const SketchObject &sketch, double distance, QString *error, double start = 0.0, bool surfaceOnly = false, bool reverseCaps = false,
                         const QVector<SketchRegionRef> &areas = {});

// Rivoluzione dei contorni chiusi dello schizzo attorno al suo asse `axis`
// (ExtrusionObject::revolveAxis) di `angleDegrees` gradi, come buildRevolution.
ForgeBody forgeRevolution(const SketchObject &sketch, int axis, double angleDegrees, QString *error, const QVector<SketchRegionRef> &areas = {});
// Lo stesso attorno alla retta (punto, direzione unitaria) nelle coordinate dello schizzo.
ForgeBody forgeRevolution(const SketchObject &sketch, const QPointF &point, const QPointF &direction, double angleDegrees, QString *error,
                          const QVector<SketchRegionRef> &areas = {});
// Una retta 3D che sta nel piano dello schizzo, nelle sue coordinate (false con l'errore se esce dal piano).
bool sketchLineFromWorld(const SketchObject &sketch, const Kernel::Vec3 &point, const Kernel::Vec3 &direction, QPointF &linePoint,
                         QPointF &lineDirection, QString *error);

// Solido elementare (parallelepipedo, cilindro, sfera, cono, toro), come buildPrimitive.
ForgeBody forgePrimitive(const PrimitiveParameters &parameters, QString *error);

// Raccordo o smusso degli spigoli di `base` piu' vicini ai punti (fk_blend).
// Smussi: `spec` (ChamferSpec) per due distanze o distanza e angolo.
// `sameState`: i riferimenti sono stati presi su questa base (anche rigenerata):
// gli ID valgono piu' dei punti. Altrimenti (riordino) si cercano per geometria.
ForgeBody forgeBlend(const ForgeBody &base, const QVector<EdgePoint> &points, double size, bool chamfer, QString *error, const ChamferSpec &spec = {},
                     bool sameState = true);
// Falso se il risultato conserva la topologia e area/volume della base entro
// la tolleranza numerica: la booleana del raccordo e' stata un no-op.
bool forgeBlendHasEffect(const ForgeBody &base, const ForgeBody &result);

struct ThreadFaceInfo {
    int face = -1;  // faccia realmente risolta, riusata per la genealogia
    double diameter = 0.0;
    double length = 0.0;
    double taper = 0.0;  // angolo del raggio rispetto all'asse, radianti
    bool internal = false;
    bool conical = false;
    bool planar = false;
    int exitFace = -1; // prima uscita lungo la normale entrante
};
// Dati nominali della faccia scelta e filettatura modellata mediante profilo
// elicoidale: aggiunto all'esterno di un albero, sottratto all'interno di un foro.
bool forgeThreadFaceInfo(const Kernel::Body &body, const EdgePoint &face, ThreadFaceInfo &info, QString *error);
ForgeBody forgeThread(const ForgeBody &base, const ThreadParameters &parameters, QString *error);

// Booleana esatta (con la fusione delle facce sulla stessa superficie).
ForgeBody forgeBoolean(const ForgeBody &first, const ForgeBody &second, BooleanOperation operation, QString *error);

// Taglio della pelle di `sheet` col corpo `tool` (lamina o solido) o, se
// `tool` e' nullo, col piano `plane`; resta la parte piu' vicina a `keep`.
ForgeBody forgeTrimSheet(const ForgeBody &sheet, const ForgeBody &tool, int plane, const EdgePoint &keep, QString *error);
// Rifila ogni bersaglio con lo stesso strumento. I risultati restano
// componenti separate della funzione, con genealogia dei rispettivi corpi.
ForgeBody forgeTrimSelected(const ForgeBody &sheet, const ForgeBody &tool, int plane,
                            const QVector<SpatialPoint> &regions, QString *error, bool removeSelected = false);
// I bersagli sono tagliati soltanto dallo strumento, che a sua volta
// viene suddiviso da tutti i bersagli. L'ultimo gruppo è lo strumento.
ForgeBody forgeTrimSharedBoth(const QVector<ForgeBody> &targets, const ForgeBody &tool,
                              const QVector<QVector<SpatialPoint>> &regions, bool removeSelected, QString *error);
ForgeBody forgeCollectTrim(const QVector<ForgeBody> &results, QString *error);
ForgeBody forgeDivideSheet(const ForgeBody &sheet, const ForgeBody &tool, int plane, QString *error);
QVector<QVector<SheetPiece>> forgeTrimSurfacePieces(const QVector<ForgeBody> &operands, bool reciprocal, QString *error);
QVector<int> forgeTrimRegionIndices(const QVector<ForgeBody> &pieces, const QVector<SpatialPoint> &points);
ForgeBody forgeTrimSurfaces(const QVector<ForgeBody> &operands, const QVector<QVector<SpatialPoint>> &regions,
                            bool reciprocal, QString *error, bool removeSelected = false);
ForgeBody forgeTrimBoth(const ForgeBody &first, const ForgeBody &second, const EdgePoint &firstKeep,
                        const EdgePoint &secondKeep, QString *error);
// Utensili di taglio temporanei: piano illimitato oppure schizzo estruso in
// entrambe le direzioni oltre il corpo da tagliare.
ForgeBody forgeTrimPlaneTool(const ForgeBody &target, const Kernel::Frame3 &frame, QString *error);
ForgeBody forgeTrimSketchTool(const ForgeBody &target, const SketchObject &sketch, QString *error);
// Proiezione di uno schizzo sul corpo lungo la normale del suo piano, sulla
// prima faccia incontrata (fk_project). Il verso di default va verso il
// corpo; `reverse` lo inverte.
Kernel::Vec3 forgeProjectionDirection(const Kernel::Body &target, const SketchObject &sketch, bool reverse);
// Taglio superficie con schizzo proiettato (SheetTrim, trimProject): mode 0 toglie le parti dentro i
// contorni chiusi, 1 tiene solo quelle, 2 divide soltanto le facce.
ForgeBody forgeProjectedCut(const ForgeBody &target, const SketchObject &sketch, int mode, bool reverse, QString *error,
                            QString *summary = nullptr);
// Curve proiettate (BodyFeature::ProjectedCurve): una curva per ogni catena
// continua della proiezione.
QVector<ForgeCurve> forgeProjectedCurves(const ForgeBody &target, const SketchObject &sketch, bool reverse, QString *error,
                                         QString *summary = nullptr);
// Le parti in cui lo strumento divide la superficie, con un punto di ciascuna
// (per scegliere quella da tenere) e la sua area.
QVector<SheetPiece> forgeSheetPieces(const ForgeBody &sheet, const ForgeBody &tool, int plane, QString *error);
int forgeClosestSheetPiece(const QVector<SheetPiece> &pieces, const EdgePoint &point);
// Scala uniforme di `factor` attorno all'origine (mode 0), al baricentro del
// solido (1) o a `point` (2), esatta (fk_transform scaleBody).
ForgeBody forgeScale(const ForgeBody &base, double factor, int mode, const EdgePoint &point, QString *error);
// Estensione dei bordi di `sheet` piu' vicini ai punti (fk_sheet extendSheet).
ForgeBody forgeExtendSheet(const ForgeBody &sheet, const QVector<EdgePoint> &points, double distance, bool linear, QString *error);
// Offset di superficie: lamina a distanza `distance` (lungo la normale
// uscente; negativa verso l'interno) dalle facce `faces` di `base` (vuoto:
// tutte). Le facce tangenti tra loro restano cucite in una superficie, lungo
// gli spigoli vivi le superfici si separano: `summary` lo dice.
// Il corpo senza le facce scelte: lamina con le facce restanti (fk_sew facesAsSheet).
// Guscio: il solido svuotato con lo spessore verso l'interno, le facce scelte tolte (fk_shell).
ForgeBody forgeDraft(const ForgeBody &base, const QVector<EdgePoint> &faces, const Kernel::Vec3 &origin,
                     const Kernel::Vec3 &direction, double angleDegrees, QString *error, bool constantRadius = false);
// Spessore (fk_thicken): le facce scelte del corpo (nessuna: tutta la
// superficie) ispessite di `thickness`; side 0 nel verso, 1 opposto, 2 meta'
// per parte; `direction` nullo: lungo la normale delle facce.
ForgeBody forgeThicken(const ForgeBody &base, const QVector<EdgePoint> &faces, double thickness, int side, const Kernel::Vec3 *direction,
                       QString *error, BuildDiagnostic *diagnostic = nullptr);
ForgeBody forgeShell(const ForgeBody &base, const QVector<EdgePoint> &openFaces, double thickness, QString *error);
// `component` -1 conserva tutte le componenti nello stesso B-rep (file
// precedenti); un valore >= 0 restituisce una sola componente connessa.
ForgeBody forgeDeleteFaces(const ForgeBody &base, const QVector<EdgePoint> &faces, QString *error, int component = -1);
QVector<ForgeBody> forgeDeleteFacesSeparated(const ForgeBody &base, const QVector<EdgePoint> &faces, QString *error);
// Distanza zero: copia esatta delle facce come superficie, conservando i bordi comuni.
ForgeBody forgeOffsetFaces(const ForgeBody &base, const QVector<EdgePoint> &faces, double distance, QString *error, QString *summary = nullptr, bool preserveSeams = true,
                           BuildDiagnostic *diagnostic = nullptr);
// Cucitura delle superfici `sheets` (anche solidi: valgono le loro facce) in
// una sola entro `tolerance`; con `solid` e il risultato chiuso, un solido.
// `summary` dice se e' chiusa e quanti bordi restano liberi.
ForgeBody forgeSew(const QVector<ForgeBody> &sheets, double tolerance, bool solid, QString *error, QString *summary = nullptr,
                  BuildDiagnostic *diagnostic = nullptr);

// Costruisce l'elica da uno spigolo circolare o dalla faccia associativa.
ForgeCurve forgeBodyHelix(const Kernel::Body &body, const HelixParameters &parameters, QString *error);
// Sweep del profilo dello schizzo lungo il percorso (fk_sweep; mode 0 torsione
// minima, 1 Frenet, 2 orientamento costante): solido dai contorni chiusi,
// lamina dalle catene aperte. Con `surface` sempre una lamina senza coperchi
// (fk_sweep sweepSheet: un contorno chiuso da' un tubo aperto).
ForgeBody forgeSweep(const std::vector<Kernel::PathSegment> &section, const std::vector<Kernel::PathSegment> &path, int mode, QString *error, bool surface = false);
ForgeBody forgeSweep(const SketchObject &profile, const std::vector<Kernel::PathSegment> &path, int mode, QString *error, bool surface = false);
// Loft per le sezioni (fk_loft): un contorno chiuso per schizzo (solido) o
// una catena aperta (lamina). Le guide sono catene 3D che attraversano tutte
// le sezioni; continuita' e influenze sono i parametri persistenti G0/G1/G2.
// Con `surface` le sezioni chiuse danno il tubo senza coperchi (loftSheet).
ForgeBody forgeLoft(const QVector<SketchObject> &sections, const QVector<SketchObject> &guides, bool ruled,
                    int startContinuity, int endContinuity, int guideContinuity, double guideInfluence, double startInfluence,
                    double endInfluence, QString *error, bool surface = false,
                    const QVector<QPair<ForgeBody, EdgePoint>> &startFaces = {},
                    const QVector<QPair<ForgeBody, EdgePoint>> &endFaces = {},
                    const std::vector<Kernel::LoftSection> &exactSections = {},
                    const std::vector<std::vector<Kernel::PathSegment>> &exactGuides = {},
                    const std::vector<Kernel::LoftGuideCondition> &guideConditions = {},
                    bool startReverse = false, bool endReverse = false,
                    const QVector<LoftSectionCorrespondence> &correspondences = {}, bool mergeTangentFaces = false,
                    const std::vector<Kernel::LoftContact> &startPlanes = {}, const std::vector<Kernel::LoftContact> &endPlanes = {});
// Risolve sezioni/guide associative e facce di contatto della feature.
QVector<int> loftGuideSequence(const ExtrusionObject &definition);
bool resolveLoftGuideProfileNormal(const ExtrusionObject &definition, int guide, int owner,
    const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies,
    Kernel::Vec3 &normal, QString *error = nullptr);

ForgeBody forgeReferencedLoft(const ExtrusionObject &definition, int owner, const QVector<SketchObject> &sketches,
                              const QVector<ExtrusionObject> &bodies, QString *error);
// Superficie rigata tra due catene di curve 3D (fk_loft ruledSurface): le
// catene sono entrambe aperte o entrambe chiuse; verso e partenza della
// seconda si accordano alla prima.
ForgeBody forgeRuledSurface(const std::vector<Kernel::PathSegment> &first, const std::vector<Kernel::PathSegment> &second, QString *error,
                           int startContinuity = 0, int endContinuity = 0, double startInfluence = 1.0, double endInfluence = 1.0,
                           const QVector<QPair<ForgeBody, EdgePoint>> &startFaces = {},
                           const QVector<QPair<ForgeBody, EdgePoint>> &endFaces = {},
                           bool startReverse = false, bool endReverse = false);
// Superficie planare dei contorni chiusi dello schizzo (come la base di
// un'estrusione, normale lungo quella dello schizzo; fk_planar planarSheet).
ForgeBody forgePlanarSketch(const SketchObject &sketch, QString *error);
// Superficie planare delimitata da tratti 3D complanari: i tratti si
// raggruppano in contorni chiusi per estremi comuni, poi planarSheet.
// Superficie tra curve (patch di Coons, fk_boundary) del contorno chiuso dei tratti.
ForgeBody forgeBoundarySurface(const std::vector<Kernel::PathSegment> &segments, QString *error);
ForgeBody forgePlanarCurves(const std::vector<Kernel::PathSegment> &segments, QString *error);
// Superficie di riempimento (fk_fill): contorno chiuso, curve guida e facce
// adiacenti dei corpi (`contacts`: corpo e riferimento della faccia) con
// cui continuare in tangenza (continuity 1) o curvatura (2). `notice`: gli
// scarti ottenuti e le incompatibilita' tra guide e tangenza.
ForgeBody forgeFillSurface(const std::vector<Kernel::PathSegment> &boundary, const std::vector<Kernel::PathSegment> &guides,
                           const QVector<QPair<ForgeBody, EdgePoint>> &contacts, int continuity, double influence, double guideWeight,
                           QString *error, QString *notice = nullptr, const QVector<double> &faceInfluences = {}, int shapeFace = -1, double shapeWeight = 1.0, const QVector<int> &faceContinuities = {}, bool boundaryPatch = false, const std::vector<Kernel::BoundaryProfile> &profiles = {});
// Facce del corpo con un bordo libero su cui sta un tratto del contorno (le
// facce adiacenti proposte per la superficie di riempimento).
QVector<EdgePoint> forgeFillContactFaces(const std::vector<Kernel::PathSegment> &boundary, const Kernel::Body &body);
inline ForgeBody forgeLoft(const QVector<SketchObject> &sections, bool ruled, QString *error) {
    return forgeLoft(sections, {}, ruled, 0, 0, 1, 1.0, 1.0, 1.0, error);
}

// Corpo importato: ExtrusionObject::importData e' il testo STEP (fk_step) del
// corpo scritto all'importazione, con la stessa geometria del file letto.
ForgeBody forgeImported(const QByteArray &data, QString *error);

// Approssimazione per la visualizzazione (quality 0/1/2), come tessellate().
void forgeTessellate(const Kernel::Body &body, int quality, BodyDisplay &display);
void forgeTessellateFacetedSolid(const Kernel::Body &body, int quality, BodyDisplay &display);
void forgeSurfaceConstructionCurves(const Kernel::Body &body, BodyDisplay &display, int divisions = 4,
                                    bool allFaces = false, const QVector<int> &faceFilter = {});
// Visualizzazione locale del raccordo: solo le superfici nuove rispetto alla
// base, con i loro bordi e le isoparametriche. Il B-rep completo resta separato.
void forgeBlendPreviewDisplay(const Kernel::Body &base, const Kernel::Body &result, int quality,
                              BodyDisplay &display, int divisions = 4, const BodyDisplay *existingDisplay = nullptr);
// Visualizzazione locale di un'estrusione fusa o sottratta: solo le facce del
// risultato che non appartenevano ai corpi modificati. Questi possono cosi'
// restare opachi sotto la patch dell'anteprima.
void forgeExtrusionPreviewDisplay(const QVector<ForgeBody> &bases, const Kernel::Body &result, int quality,
                                  BodyDisplay &display, int divisions = 4, BodyDisplay *retainedDisplay = nullptr,
                                  const BodyDisplay *existingDisplay = nullptr);

// Prepara le cache che la selezione esatta usa sulle facce B-spline (pezze di
// Bezier, gerarchia dei loro box, linee di nodo non C1). Le superfici sono
// immutabili e le cache atomiche: si puo' chiamare da un altro thread.
// Sulle superfici a distanza con centinaia di migliaia di poli la prima
// costruzione prende alcune centinaia di ms, che altrimenti cadrebbero sul
// primo clic.
void forgeWarmPickCaches(const Kernel::Body &body);

// Faccia del body colpita per prima dal raggio, con il suo piano (se e'
// piana) e un punto interno di ogni suo spigolo.
// `window`: vedi firstRayHit (la zona del punto colpito sulla tassellazione).
bool forgePickFace(const Kernel::Body &body, const QVector3D &origin, const QVector3D &direction, FaceHit &hit, const Kernel::RayFaceIndex *index = nullptr,
                   const Kernel::Interval *window = nullptr);

// Funzione che ha creato la faccia `face` di `picked` nel punto `point`:
// la prima di `chain` (le funzioni da cui il corpo deriva, in ordine, con
// i loro corpi) che ha una faccia sulla stessa superficie e che contiene il
// punto. Una faccia tagliata o accorciata da una funzione successiva resta
// della funzione che l'ha creata; un raccordo, un foro o una faccia spostata
// sono della funzione che li ha fatti. -1 se nessuna (non dovrebbe: il corpo
// stesso e' l'ultimo della catena).
int forgeFaceOwner(const Kernel::Body &picked, int face, const Kernel::Vec3 &point,
                   const std::vector<std::pair<int, ForgeBody>> &chain);

// Facce di `result` create dalla funzione `feature` (stessa regola di
// forgeFaceOwner, con la catena fino a `feature` compresa). Per ogni faccia si
// usa il punto della sua etichetta (`faceIds`/`labelPoints` di BodyDisplay)
// riportato esattamente sulla superficie. Serve solo a evidenziare a video.
QVector<int> forgeFeatureFaces(const Kernel::Body &result, const QVector<int> &faceIds, const QVector<QVector3D> &labelPoints,
                               int feature, const std::vector<std::pair<int, ForgeBody>> &chain);

}

#endif

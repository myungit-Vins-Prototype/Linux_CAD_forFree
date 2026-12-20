#ifndef FORGECAD_FK_CLASSIFY_H
#define FORGECAD_FK_CLASSIFY_H

#include <vector>
#include <memory>
#include <memory_resource>
#include <utility>

#include "fk_intersect.h"
#include "fk_topology.h"

// Posizione di un punto rispetto a una faccia o a un solido, sulla geometria
// esatta.
namespace ForgeCad::Kernel {

enum class PointLocation { Outside, Inside, Boundary };

// Distanza del punto dal bordo della faccia (curve esatte degli edge).
double distanceToFaceBoundary(const Body &body, FaceId face, const Vec3 &point);

// Punto (che sta sulla superficie della faccia) dentro la faccia, fuori o
// sul bordo (entro tolerance). Nello spazio (u, v): una semiretta verticale
// dal punto e la prima SP-curve che incontra dice da che parte sta il dominio
// (la faccia e' a sinistra delle fin). Funziona anche sulle superfici
// periodiche in u senza cucitura. Servono le SP-curve di tutte le fin.
PointLocation classifyPointOnFace(const Body &body, FaceId face, const Vec3 &point, double tolerance);

// Classificatore esatto riutilizzabile per una faccia immutabile. Prepara
// estremi parametrici, cammini ai poli e box conservativi dei bordi una volta.
// Corpo e geometria devono restare vivi e invariati per tutta la sua durata.
class FaceClassifier {
public:
    FaceClassifier(const Body &body, FaceId face, double tolerance);
    // Per un lotto con budget. La risorsa deve sopravvivere al classificatore
    // e a tutte le sue copie, inclusa la distruzione dell'ultimo riferimento.
    FaceClassifier(const Body &body, FaceId face, double tolerance, std::pmr::memory_resource &memory);
    PointLocation classify(const Vec3 &point) const;
private:
    struct Data;
    std::shared_ptr<const Data> data_;
};

// Parametro t >= 0 del primo punto in cui la semiretta origin + t direction
// incontra una faccia del body (falso se non la incontra) e, se `face` non e'
// nullo, quella faccia. Serve alla selezione a video.
// Box esatti riutilizzabili finche' la geometria del body non cambia.
// L'app li prepara insieme alla tassellazione, anche nei thread di anteprima.
struct RayFaceIndex {
    explicit RayFaceIndex(const Body &body);
    std::vector<std::pair<FaceId, Box>> faces;
    Box bounds;
};
// `window` (facoltativa): solo i punti a distanza (lungo la direzione
// normalizzata) nell'intervallo, per esempio attorno al punto colpito sulla
// tassellazione: si provano soltanto le facce il cui box lo attraversa li'.
// Il risultato e' esatto; se nella finestra non c'e' nulla, falso.
bool firstRayHit(const Body &body, const Vec3 &origin, const Vec3 &direction, double tolerance, double &t,
                 FaceId *face = nullptr, const RayFaceIndex *index = nullptr, const Interval *window = nullptr);

// Un punto del contorno della shell per la classificazione rispetto ad altre shell.
Vec3 shellBoundaryPoint(const Body &body, ShellId shell);

// Box che contiene la faccia.
Box faceBox(const Body &body, FaceId face);

// Punto dentro, fuori o sul bordo dei solidi del body (raggio: parita' delle
// intersezioni con le facce; si cambia direzione se il raggio sfiora una
// faccia o passa su un edge).
class SolidClassifier {
public:
    // La preparazione delle facce e' utile per molte interrogazioni sullo stesso
    // corpo (campiture); il percorso occasionale conserva il costo precedente.
    SolidClassifier(const Body &body, double tolerance, bool prepareFaces = false);
    // Classifica rispetto alla sola shell; ShellId nullo seleziona tutte le facce.
    SolidClassifier(const Body &body, ShellId shell, double tolerance, bool prepareFaces = false);
    PointLocation classify(const Vec3 &point) const;
    PointLocation classifyFace(FaceId face, const Vec3 &point) const;

private:
    const Body &body_;
    double tolerance_;
    std::vector<FaceId> faces_;
    std::vector<Box> boxes_;
    std::vector<std::pair<FaceId, FaceClassifier>> preparedFaces_;
};

}

#endif

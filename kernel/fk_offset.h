#include "fk_precision.h"
#ifndef FORGECAD_FK_OFFSET_H
#define FORGECAD_FK_OFFSET_H

#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "fk_bspline.h"
#include "fk_history.h"
#include "fk_topology.h"

// Superfici a distanza costante (offset) e lamine a distanza dalle facce di un
// corpo.
//
// La superficie a distanza d da S e' O(u, v) = S(u, v) + d N(u, v), con
// N = Su x Sv unitaria, e ha la stessa parametrizzazione (u, v) di S:
//  - piani, cilindri, coni, sfere e tori restano dello stesso tipo (esatti:
//    piano spostato, raggio R + d, cono con il raggio R + d cos(a) e l'origine
//    spostata di -d sin(a) lungo l'asse; per il toro r + sigma*d, con
//    sigma segno di R+r*cos(v) costante sulla finestra regolare);
//  - estrusioni e rivoluzioni restano estrusioni (della curva base a distanza)
//    e rivoluzioni (del meridiano a distanza): la normale non dipende da v
//    (estrusione) e ruota con u (rivoluzione), quindi basta la curva;
//  - le B-spline diventano B-spline bicubiche C1 (Hermite a tratti con nodi
//    tripli, la stessa costruzione delle SP-curve) raffinate finche' lo scarto
//    da O nello stesso (u, v) e' sotto la tolleranza.
// Le curve a distanza (curva base, meridiano, bordi delle facce) conservano
// forme esatte quando giustificate dai supporti geometrici riconosciuti;
// altrimenti usano cubiche di Hermite nello stesso parametro. Gli offset di
// estrusioni/rivoluzioni con sorgente NURBS usano un limite continuo del residuo
// (fk_curve_fit_bounds.h), con rifiuto se non conclude entro il budget.
// Gli altri fit e le verifiche campionate non certificano l'errore sul continuo
// per callback arbitrarie (migrazione K10 ancora da completare).
namespace ForgeCad::Kernel {

// La posizione viene legata alla faccia sorgente prima di uscire dall'offset.
class OffsetCurvatureError final : public std::domain_error {
public:
    OffsetCurvatureError(const std::string &message, double radius, std::optional<Vec2> uv = {},
                         std::optional<Vec3> sourcePoint = {})
        : std::domain_error(message), radius(radius), uv(uv), sourcePoint(sourcePoint) {}

    double radius;
    std::optional<Vec2> uv;
    std::optional<Vec3> sourcePoint;
};

// La superficie a distanza `distance` lungo Su x Sv, sulla finestra `u` x `v`
// (limita anche la verifica di regolarita' dei supporti toroidali).
// std::domain_error se degenera (raggio nullo o negativo, punti singolari,
// cuspidi: la distanza supera il raggio di curvatura).
SurfacePtr offsetSurface(const Surface &surface, double distance, const Interval &u, const Interval &v, double tolerance = linearResolution());

// B-spline cubica C1 (nodi interni tripli) che approssima f su `range` con
// obiettivo `tolerance`, con lo stesso parametro; `breaks` (dentro range) sono punti in
// cui f puo' avere un angolo (nodi delle curve di partenza). `deviation`
// riceve lo scarto campionato, non un limite globale certificato.
// std::domain_error se il raffinamento fallisce; OperationCancelled se il
// token corrente e' attivo, anche dopo l'ultimo callback. Tolleranza positiva e
// finita e callback finiti richiesti; deviation resta invariata su ogni fallimento.
// Per un limite sull'intera campata usare fitCurveCertified e un provider valido.
std::shared_ptr<BSplineCurve<3>> fitCurve(const std::function<Vec3(double)> &f, const Interval &range,
                                          const std::vector<double> &breaks, double tolerance, double *deviation = nullptr);
namespace detail {
class RangeTeam;
// Lo stesso fit con le campate divise fra i worker del gruppo (nullo: in
// sequenza). f deve essere una funzione pura; poli e nodi non cambiano.
std::shared_ptr<BSplineCurve<3>> fitCurveInTeam(const std::function<Vec3(double)> &f, const Interval &range,
                                                const std::vector<double> &breaks, double tolerance, double *deviation,
                                                RangeTeam *team, std::size_t owner);
}

struct OffsetResult {
    Body body;                       // lamina (o piu' lamine nello stesso body)
    BodyHistory history;             // facce e bordi liberi mappati del percorso Spessore
                                     // rispetto al body di ingresso
    int shells = 0;                  // gruppi di facce unite
    int sharpEdges = 0;              // spigoli vivi tra le facce scelte: li' le superfici restano separate
    std::vector<std::string> notes;  // correzioni (edge tolleranti)
};

// Lamina a distanza `distance` dalle facce `faces` di `body`, lungo la loro
// normale uscente (negativa: verso l'interno). Le facce che si toccano lungo un
// edge tangente (entro 1e-3 radianti e scarto dell'offset entro tolleranza) restano unite lungo
// l'edge a distanza, cucite in una sola superficie; lungo gli spigoli vivi le
// superfici a distanza si staccano (una si allontana dall'altra o la
// attraversa) e il risultato ha piu' shell (sharpEdges le conta).
// Con preserveSeams=true si intersecano localmente i prolungamenti anche
// lungo gli spigoli vivi: bordi rifilati condivisi e vertici comuni a tutte
// le facce incidenti. Se non converge entro tolleranza, l'operazione fallisce
// esplicitamente (non restituisce una cucitura aperta o fuori tolleranza).
// Su un'intera lamina aperta, una fascia chiusa con appoggio planare
// certificato puo' contrarsi o rifilarsi al superamento del raggio.
// Le facce B-spline rettangolari con discontinuita' interne vengono divise
// in pezze regolari e i nuovi bordi partecipano allo stesso trim/cuci.
// Il default false conserva il comportamento dei chiamanti del kernel;
// il comando interattivo abilita la cucitura per le nuove feature.
// Superfici, coppie adiacenti e curve dei bordi sono calcolate in parallelo su
// un numero di worker limitato ai core; la topologia finale viene assemblata in
// ordine deterministico dopo il completamento di ciascuna fase.
// std::domain_error se una faccia degenera.
// `joinAngle` > 0: gli edge con le normali delle due facce entro questo
// angolo (radianti) restano condivisi come quelli tangenti, con la normale
// media; l'edge a distanza diventa tollerante per lo scarto misurato (le pieghe
// piccole di uno sweep lungo una spline solo C1). 0: solo gli edge tangenti.
OffsetResult offsetFaces(const Body &body, const std::vector<FaceId> &faces, double distance, double tolerance = linearResolution(), bool preserveSeams = false,
                         double joinAngle = 0.0);

namespace detail {
// Offset delle facce superstiti. Ogni coppia lega due bordi sorgente gia'
// identificati ai lati della stessa fascia interna collassata.
OffsetResult offsetWithCollapsedRails(const Body &body, const std::vector<FaceId> &faces, double distance,
                                      double tolerance, double joinAngle, const std::vector<std::pair<EdgeId, EdgeId>> &rails);
// Mappa esplicita dai bordi esposti dalla selezione alla lamina a distanza.
OffsetResult offsetWithExposedRails(const Body &body, const std::vector<FaceId> &faces, double distance,
                                   double tolerance, double joinAngle, const std::vector<EdgeId> &rails,
                                   std::vector<EdgeId> &emittedRails);
}

// Offset per faccia di un contorno chiuso, con intersezione dei supporti.
// Specificare ogni faccia viva una sola volta. Distanza zero: supporto
// originale (per esempio la faccia rimossa da uno svuotamento).
struct FaceOffset {
    FaceId face;
    double distance = 0.0;
    // Raccordo degenere da contrarre: due bordi di tangenza verso i supporti
    // sopravvissuti, oppure una pezza d'angolo fra raccordi gia' contratti.
    // Il chiamante determina quali raggi hanno esaurito lo spessore.
    bool collapse = false;
    // Supporto sostitutivo: rifila i bordi sulle intersezioni, senza offset.
    SurfacePtr replacement = {};
};
// Restituisce una lamina chiusa, da orientare/cucire prima delle booleane.
// Mantiene le origini delle facce sopravvissute. Rifiuta contorni aperti,
// raccordi senza appoggi riconosciuti, bordi invertiti e scarti fuori budget.
// La continuazione C2 aggiunge supporti solo fuori dal dominio originale.
// Serve alla rifilatura interna di lamine; controlla le pieghe sul trim reale
// e cerca un ramo regolare quando il vecchio vertice cade sul ramo ripiegato.
enum class OffsetExtension { Polynomial, CurvatureContinuous };
OffsetResult offsetJoinedFaces(const Body &body, const std::vector<FaceOffset> &faces, double tolerance = linearResolution(),
                               OffsetExtension extension = OffsetExtension::Polynomial);

}

#endif

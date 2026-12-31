#ifndef FORGECAD_FK_BLEND_H
#define FORGECAD_FK_BLEND_H

#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "fk_topology.h"
#include "fk_blend_paths.h"

// Raccordi (fillet) e smussi (chamfer) sugli spigoli condivisi di solidi o superfici cucite.
//
// Ogni spigolo si tratta nella sua sezione: il piano normale a uno spigolo
// rettilineo, o il semipiano per l'asse di uno spigolo circolare (chiuso o
// arco). Li' le due facce sono rette o cerchi (piano; cilindro con l'asse
// parallelo allo spigolo; per gli spigoli circolari piano perpendicolare
// all'asse, cilindro, cono, sfera e toro coassiali), il raccordo e' il
// cerchio tangente a entrambe (intersezione delle curve spostate del raggio)
// e lo smusso la corda tra i punti a distanza `size` dallo spigolo. La zona
// tra lo spigolo e il raccordo (o lo smusso), estrusa lungo lo spigolo o
// fatta ruotare attorno all'asse (per l'angolo dell'arco), si toglie dal
// solido se lo spigolo e' convesso o si aggiunge se e' concavo (booleane
// esatte): le facce nuove stanno su cilindri, tori, piani e coni esatti.
//
// Estremi degli spigoli:
//  - la zona finisce nel piano normale allo spigolo nel vertice se le altre
//    facce del vertice vi sono normali (piano perpendicolare, piano per
//    l'asse di un arco) o continuano in modo tangente una delle due facce;
//  - catene di spigoli tangenti (segmenti e archi di un contorno raccordato):
//    le zone si incontrano nella stessa sezione e i loro utensili si cuciono
//    in uno solo (le superfici dei raccordi vi si toccano tangenti);
//  - uno spigolo rettilineo che finisce contro una faccia piana obliqua (un
//    vertice con tre facce): la zona si allunga oltre il vertice e si taglia
//    con il semispazio della faccia;
//  - due spigoli scelti in un vertice: angolo a mitra, come OCCT;
//  - tre spigoli rettilinei convessi tra tre facce piane: pezza d'angolo. Il
//    raccordo finisce sulla sfera tangente ai tre piani (i cilindri
//    lasciano il posto alla sfera nei piani per il suo centro normali agli
//    spigoli); lo smusso sul triangolo per i punti in cui si incontrano i
//    bordi degli smussi (negli angoli non retti OCCT usa invece una pezza
//    B-spline di riempimento).
//
// I bordi di forma libera (spline, NURBS, ellissi) tra una faccia piana e i
// suoi fianchi paralleli alla normale, con i segmenti e gli archi che li
// continuano nel contorno, passano a blendPlanarChains (fk_blend_loop.h):
// palla rotolante, senza booleane.
//
// Nei poliedri convessi si intersecano i semispazi traslati del raggio:
// cilindri sugli spigoli superstiti, calotte sui vertici di qualsiasi valenza,
// tagli ellittici sui piani di arresto. Richiede che siano scelti tutti i
// bordi comuni agli appoggi attivi. Per le altre selezioni restano le
// costruzioni locali e le catene a palla rotolante.
//
// Limiti delle sole sezioni analitiche: altri tipi di facce, spigoli
// circolari tra facce non coassiali, estremi contro facce curve non normali
// o non tangenti, piu' di tre spigoli in un vertice o pezze d'angolo tra
// facce curve, raggi che non stanno nelle facce.
// La preparazione delle sezioni, delle zone e degli utensili dei diversi
// spigoli e' distribuita sui core; cucitura e applicazione finale restano in
// ordine per conservare una topologia deterministica.
namespace ForgeCad::Kernel {

class BodyHistory;

// Incrocio o sovrapposizione accertati sul risultato provvisorio.
// Non implica che il raggio sia impossibile con una diversa rifilatura.
class BlendContourError final : public std::domain_error {
public:
    using std::domain_error::domain_error;
};

// Il contatto richiesto esce dal bordo terminale e la costruzione
// sulle facce adiacenti non ha trovato una chiusura entro il budget.
// L'indice e la corda sono relativi al bordo del corpo in ingresso.
class BlendClosureError final : public std::domain_error {
public:
    EdgeId boundary;
    double chord, gap;
    BlendClosureError(EdgeId id, double length, double residual)
        : std::domain_error("blendEdges: chiusura oltre il bordo terminale E" + std::to_string(id.index)
                            + ", scarto " + std::to_string(residual) + " mm"),
          boundary(id), chord(length), gap(residual) {}
};

// Verifica topologica della selezione esplicita, senza costruire il raccordo.
bool hasBlendZeroVertex(const Body &body, const std::vector<EdgeId> &edges);

// `size`: raggio del raccordo o distanza dello smusso dallo spigolo su
// ciascuna faccia. history facoltativa: facce ereditate e facce generate
// dagli spigoli/vertici, registrate durante la costruzione.
Body blendEdges(const Body &body, const std::vector<EdgeId> &edges, double size, bool chamfer, BodyHistory *history = nullptr,
                bool propagate = true, bool tangentRunout = false);

// Smusso conico: distanza e derivata rispetto alla frazione di lunghezza u.
// Il taglio trasversale resta un segmento. radii = {estremi, centro, estremi}.
std::pair<double,double> chamferConicDistance(double u, double end, double middle, double weight);

// Raccordo con sezione conica razionale: peso centrale rho/(1-rho); rho=0 conserva il
// cerchio. conicRadius>0 controlla il raggio di curvatura al centro della
// sezione. Raggi variabili: valori su stazioni equidistanti lungo il percorso.
// R=0 e' ammesso solo agli estremi di un percorso aperto, con almeno un
// raggio positivo. La sezione collassa nel vertice originale: piu' raccordi
// possono terminarvi a zero senza una pezza d'angolo, anche con valenza >4.
struct BlendProfileSpec {
    double rho = 0.0, conicRadius = 0.0;
    int conicFamily = -1; // -1 automatico, 0 ellisse, 1 parabola, 2 iperbole
    std::vector<double> radii;
    std::vector<BlendRadiusPath> paths;
    bool smooth = true, reverse = false;
    bool saddleRunout = false; // chiusura a zero su stelle complete da quattro rami
    bool chamfer = false; // distanze dai bordi in sezione normale anziché raggi della sfera
};
Body blendProfileEdges(const Body &body, const std::vector<EdgeId> &edges, double size,
                       const BlendProfileSpec &profile, bool propagate = true, BodyHistory *history = nullptr);

// Smusso asimmetrico di un edge: `onReference` sulla faccia la cui normale
// uscente (nel punto medio dello spigolo) e' piu' vicina a `referenceNormal`,
// `onOther` sull'altra (distanze dallo spigolo, come nello smusso simmetrico).
// La faccia si ritrova dalla normale anche dopo che altri spigoli hanno
// cambiato il body.
struct ChamferSides {
    Vec3 referenceNormal;
    double onReference = 0.0, onOther = 0.0;
};

// Smusso degli edge con le distanze di ognuno (sides[i] per edges[i]).
Body chamferEdges(const Body &body, const std::vector<EdgeId> &edges, const std::vector<ChamferSides> &sides,
                  BodyHistory *history = nullptr, bool propagate = true, bool tangentRunout = false);

// Edge del body piu' vicino al punto (non valido se nessuno dista meno di `tolerance`).
EdgeId nearestEdge(const Body &body, const Vec3 &point, double tolerance);

}

#endif

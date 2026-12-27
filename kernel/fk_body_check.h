#ifndef FORGECAD_FK_BODY_CHECK_H
#define FORGECAD_FK_BODY_CHECK_H

#include <string>
#include <vector>

#include "fk_topology.h"

// Controllo di validita' di un body (come PK_BODY_check di Parasolid o
// BRepCheck_Analyzer di OCCT). Va eseguito dopo ogni operazione di
// modellazione: un body che non lo supera non deve arrivare al documento.
namespace ForgeCad::Kernel {

enum class CheckCode {
    // Topologia
    BadReference,      // riferimento a un'entita' inesistente o cancellata
    BrokenLoop,        // ciclo next/previous incoerente o fin fuori dal suo loop
    BadEdge,           // fin dell'edge incoerenti (verso, vertici agli estremi)
    BadOwnership,      // loop/faccia/shell non registrati nel contenitore
    DanglingVertex,    // vertice non usato da nessuna fin o loop
    EulerViolation,    // V - E + F - R = 2 (S - G) non ha soluzione con G >= 0
    // Geometria
    MissingGeometry,   // faccia senza superficie o edge senza curva
    BadRange,          // range dell'edge vuoto o non finito
    VertexOffEdge,     // estremo della curva lontano dal vertice
    EdgeOffFace,       // curva dell'edge lontana dalla superficie di una faccia adiacente
    LoopOrientation,   // loop di una faccia piana orientato al contrario
    PCurveOffEdge,     // SP-curve di una fin che non ricade sulla curva dell'edge
    LoopsCross,        // due loop della stessa faccia si toccano o si incrociano (solo con CheckOptions::loopCrossings)
    FaceCrossing,      // attraversamento trasversale fra facce rifilate
    InvalidTolerance,  // tolleranza locale negativa o non finita (anche senza geometry)
    LoopCrossingUnresolved, // il controllo richiesto non ha determinato se i contorni si incontrano
};

struct CheckIssue {
    CheckCode code;
    std::string message;
};

struct CheckOptions {
    bool geometry = true;  // anche i controlli geometrici (richiedono curve e superfici)
    // Anche i loop della stessa faccia che si toccano o si incrociano nello
    // spazio (u, v) (dalle SP-curve, a meno di periodi interi). Non e' di
    // default: le operazioni locali (raccordi) lo chiedono sulle facce che
    // accorciano, dove un raccordo che invade un altro contorno lascerebbe
    // altrimenti un body con i loop sovrapposti che i controlli non vedono.
    bool loopCrossings = false;
    // Rette, coniche e spline contro piani, cilindri e coni. Anche sezioni
    // interne di coni e spline contro piani e ricerca limitata fra pezze
    // NURBS. Non è un certificato generale di assenza di intersezioni.
    bool faceCrossings = false;
};

// Solo su B-rep già verificati. Si ferma al primo attraversamento.
std::vector<CheckIssue> checkFaceCrossings(const Body &body);

std::vector<CheckIssue> checkBody(const Body &body, const CheckOptions &options = {});

// Genere di una shell chiusa dalla formula di Eulero-Poincare':
// V - E + F - R = 2 (1 - G), con R = anelli (loop oltre al primo di ogni faccia).
// -1 se la formula non ha soluzione intera non negativa.
int shellGenus(const Body &body, ShellId shell);

std::string describe(CheckCode code);

}

#endif

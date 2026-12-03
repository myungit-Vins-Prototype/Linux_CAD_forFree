#ifndef FORGECAD_FK_PERFORATED_CELLS_H
#define FORGECAD_FK_PERFORATED_CELLS_H

#include "fk_topology.h"

namespace ForgeCad::Kernel {

struct Box;

struct PerforatedCells {
    double pitch;
    double cellDiameter;
    double poreDiameter;
    double depth;
    double ligament;
};

// Quote in unità del modello. Il legamento prescritto separa le celle
// e i pori fra loro nella sezione normale all'asse.
void validatePerforatedCells(const PerforatedCells &cells);
PerforatedCells suggestPerforatedCells(const Box &region, int axis);

// Ogni cella contiene una tasca a fondo sferico aperta verso +asse e
// quattro pori cilindrici diretti verso -asse. axis == -1 usa tutto il
// corpo lungo Z. L'intervallo limita i taglienti sugli altri assi.
Body perforatedCellSolid(const Body &source, const PerforatedCells &cells,
                         int axis = -1, double from = 0.0, double to = 0.0);

}

#endif

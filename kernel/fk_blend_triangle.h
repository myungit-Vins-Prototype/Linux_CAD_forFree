#pragma once

#include "fk_history.h"
#include <array>

namespace ForgeCad::Kernel {
// Raccordo G1 con tre linee di contatto assegnate. I bordi liberi
// formano un ciclo su tre facce della lamina. Conserva gli edge e
// chiude in solido solo una frontiera completa orientata verso l'esterno.
// Nessuna approssimazione alternativa in caso di vincoli incompatibili.
Body blendThreeSupports(const Body &sheet, const std::array<EdgeId, 3> &edges, BodyHistory *history = nullptr);

namespace detail {
struct TriangleContact {
    const Body *body;
    FinId fin;
    bool forward;
};

// Senza contorno segue una frontiera libera oppure costruisce le
// tracce interne fra le tangenze isolate delle giunzioni comuni.
Body automaticTriangle(const Body &b, std::array<FaceId, 3> faces, double tolerance, double &position, double &sine);
// Con contorno esplicito mantiene l’ordine dei tratti selezionati.
Body contactTriangle(const std::array<TriangleContact, 3> &contacts, double tolerance, double &positionBound, double &sineBound);
} // namespace detail
} // namespace ForgeCad::Kernel

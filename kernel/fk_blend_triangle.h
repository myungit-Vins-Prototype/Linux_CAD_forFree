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

// Per il riempimento G1 con lo stesso ordine del contorno richiesto.
Body contactTriangle(const std::array<TriangleContact, 3> &contacts, double tolerance, double &positionBound, double &sineBound);
} // namespace detail
} // namespace ForgeCad::Kernel

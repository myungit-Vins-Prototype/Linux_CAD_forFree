#pragma once
#include "fk_topology.h"

namespace ForgeCad::Kernel {
// I punti interni scelgono le porzioni da mantenere dopo il taglio.
// Gestisce incroci tra lamine, giunzioni a T e lembi non adiacenti
// di una lamina ripiegata che mantengono le adiacenze originali.
// Sulla stessa faccia estrusa i clic selezionano i rami esterni di un
// insieme di cappi disgiunti. Ricostruzione di fasce piane, rettangoli
// UV sullo stesso supporto e coppie di patch NURBS tangenti complete.
Body blendCrossingSheets(const Body &body, FaceId a, const Vec3 &keepA, FaceId b, const Vec3 &keepB, double radius,
                         BodyHistory *history = nullptr);
} // namespace ForgeCad::Kernel

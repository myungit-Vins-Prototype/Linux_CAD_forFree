#pragma once
#include "fk_topology.h"

namespace ForgeCad::Kernel {
// I punti interni scelgono le porzioni da mantenere dopo il taglio.
// Gestisce incroci tra lamine, giunzioni a T e lembi non adiacenti
// di una lamina ripiegata che mantengono le adiacenze originali.
// Sulla stessa faccia estrusa i clic selezionano i rami esterni di un
// insieme di cappi. Negli intrecci il primo clic indica il verso.
// In un nodo trasversale multiplo si raggiunge l'ultima uscita libera.
// Contatti interni eliminabili, trim UV equivalenti e ricostruzione
// locale delle pieghe intermedie anche con pesi separabili.
Body blendCrossingSheets(const Body &body, FaceId a, const Vec3 &keepA, FaceId b, const Vec3 &keepB, double radius,
                         BodyHistory *history = nullptr, bool chamfer = false);
} // namespace ForgeCad::Kernel

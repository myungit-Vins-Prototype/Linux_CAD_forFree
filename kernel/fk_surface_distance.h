#ifndef FORGECAD_FK_SURFACE_DISTANCE_H
#define FORGECAD_FK_SURFACE_DISTANCE_H

#include "fk_surface.h"

namespace ForgeCad::Kernel {

// Zero se la distanza minima e' entro tolerance; altrimenti la distanza
// del proiettore globale originale (non la differenza dalla tolleranza).
// Un punto verificato della superficie puo' certificare il caso entro
// soglia senza calcolare il minimo globale. I casi incerti usano projectPoint.
// Sotto la risoluzione lineare si usa il proiettore globale precedente.
// tolerance deve essere finita e non negativa. hint e' soltanto una stima
// in/out per punti consecutivi, locale al chiamante; puo' essere ignorata.
double surfaceDeviationAboveTolerance(const Surface &surface, const Vec3 &p, double tolerance, Vec2 *hint = nullptr);

// Solo la decisione: vero quando la funzione precedente restituisce zero, con lo
// stesso hint in uscita. Oltre la soglia la ricerca si ferma appena e' certo che
// nessuna zona della superficie vi rientra, senza raffinare il minimo, e hint
// resta com'era.
bool surfaceWithinTolerance(const Surface &surface, const Vec3 &p, double tolerance, Vec2 *hint = nullptr);

// Filtro conservativo sull'intero dominio: false certifica distanza oltre
// tolerance; true richiede ancora la proiezione/verifica geometrica. Usa i
// box delle pezze NURBS a pesi positivi; altre superfici restano candidate.
// tolerance finita e non negativa, p finito. Nessuna distanza approssimata.
bool surfaceMayBeWithinTolerance(const Surface &surface, const Vec3 &p, double tolerance);


}

#endif

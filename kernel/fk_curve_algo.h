#ifndef FORGECAD_FK_CURVE_ALGO_H
#define FORGECAD_FK_CURVE_ALGO_H

#include "fk_curve.h"

// Interrogazioni sulle curve: proiezione di un punto, lunghezza d'arco.
namespace ForgeCad::Kernel {

template <int N>
struct CurveProjection {
    double parameter = 0.0;
    Vec<N> point;
    double distance = 0.0;
};

// Punto di range piu' vicino a p (estremi compresi, a differenza di
// GeomAPI_ProjectPointOnCurve che restituisce solo le proiezioni ortogonali).
// Retta e cerchio in forma chiusa; B-spline e NURBS con tutte le radici della
// condizione di stazionarieta' (isolamento di Bernstein, nessun minimo perso);
// le altre curve (ellisse) con campionamento per tratti lisci e Newton.
template <int N>
CurveProjection<N> projectPoint(const Curve<N> &curve, const Vec<N> &p, const Interval &range);
// projectPoint(curve, p, range).distance <= distance, senza cercare il minimo:
// sulle B-spline guarda solo i tratti il cui box arriva a quella distanza.
template <int N>
bool curveWithin(const Curve<N> &curve, const Vec<N> &p, const Interval &range, double distance);
// Tutti i minimi locali della distanza su range, estremi e spigoli compresi
// (in ordine qualsiasi, con possibili doppioni): servono quando il minimo
// globale da solo non basta, per esempio nelle proiezioni su superfici che
// si riducono a una curva. Esaustivo per rette, cerchi e B-spline.
template <int N>
std::vector<CurveProjection<N>> projectPointCandidates(const Curve<N> &curve, const Vec<N> &p, const Interval &range);
// Stesso insieme esaustivo, filtrato alla distanza massima (inclusa).
// Per le B-spline il box conservativo dei poli permette di evitare i tratti
// che non possono contribuire. Nessun minimo entro il limite viene scartato;
// ordine e doppioni coincidono col filtro del risultato non limitato.
// maximumDistance >= 0, anche +infinito; NaN e punti non finiti rifiutati.
template <int N>
std::vector<CurveProjection<N>> projectPointCandidatesWithin(const Curve<N> &curve, const Vec<N> &p,
                                                            const Interval &range, double maximumDistance);
// Sul dominio della curva. Il dominio (o range) puo' essere infinito solo per
// la retta, anche se trasformata o limitata.
template <int N>
CurveProjection<N> projectPoint(const Curve<N> &curve, const Vec<N> &p);

// Lunghezza d'arco su range con quadratura adattiva di Gauss-Kronrod 7-15,
// tratto liscio per tratto liscio. tolerance e' l'errore assoluto stimato.
template <int N>
double arcLength(const Curve<N> &curve, const Interval &range, double tolerance = 1.0e-10);
template <int N>
double arcLength(const Curve<N> &curve, double tolerance = 1.0e-10);

namespace detail {

// Valida i nodi e ripartisce la tolleranza fra i tratti di ampiezza positiva.
double arcLengthSpanTolerance(const std::vector<double> &breaks, const Interval &range, double tolerance);

// Valutazione condivisa dalla lunghezza d'arco e dalla cache del loft.
template <int N>
double arcLengthSpeed(const Curve<N> &curve, double parameter, bool fromLeft = false);

// Integrale condiviso di una singola campata liscia.
template <int N>
double integrateArcLengthSpan(const Curve<N> &curve, Interval span, double tolerance);

}

}

#endif

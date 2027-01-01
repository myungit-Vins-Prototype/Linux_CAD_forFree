#pragma once
#include "fk_surface_fairing.h"

namespace ForgeCad::Kernel::detail {
struct SectionSpan {
    int u,v;
    size_t patch;
};

std::vector<SectionSpan> supportSpans(const BSplineSurface &s);

// Massimo di |κ| delle sezioni n·S=d su unione di campate intere.
// range.lo==range.hi seleziona un solo piano. Il confronto richiede
// basi identiche. Un limite inconcludente non autorizza alcun passo.
PeakBounds sectionPeak(const BSplineSurface &s,const std::vector<SectionSpan> &spans,
                       Vec3 normal,Interval range,const BSplineSurface *original=nullptr,
                       double previousLower=0);

// Zeri trasversali del campo di curvatura sul livello n·S=d.
// Un caso non isolato non autorizza un passo di regolarizzazione.
SectionInflections sectionInflections(const BSplineSurface &s,const std::vector<SectionSpan> &spans,
                                      Vec3 normal,double coordinate);
} // namespace ForgeCad::Kernel::detail

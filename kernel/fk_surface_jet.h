#ifndef FORGECAD_FK_SURFACE_JET_H
#define FORGECAD_FK_SURFACE_JET_H

#include "fk_precision.h"
#include "fk_surface.h"

namespace ForgeCad::Kernel::detail {

// Stesso controllo sui poli sia per Surface::normal sia quando il fit
// riusa punto e normale da una sola valutazione di ordine uno.
inline Vec3 normalFromFirstJet(const Vec3 *d) {
    const Vec3 &su = d[Surface::derivativeIndex(1, 0, 1)];
    const Vec3 &sv = d[Surface::derivativeIndex(0, 1, 1)];
    const Vec3 n = cross(su, sv);
    const double length = norm(n);
    // Relativo alla derivata piu' grande: al polo della sfera Su -> 0.
    const double scale = std::max(norm(su), norm(sv));
    if (!(length > angularResolution() * scale * scale))
        throw std::domain_error("Surface::normal: punto singolare");
    return n / length;
}

}
#endif

#pragma once
#include "fk_surface_tools.h"

namespace ForgeCad::Kernel {

struct FairingReport {
    int moved = 0;
    double shift = 0;
    double before = 0, after = 0; // energia della rete o variazione di curvatura
    int sections = 0;
    int turnsBefore = 0, turnsAfter = 0;
    int flipsBefore = 0, flipsAfter = 0;
};

// Conserva i pesi, le curve di rifilo e le derivate fino al terzo ordine
// alle estremità e alle giunzioni interne con continuità inferiore a C2.
BSplineSurfacePtr regularizeSurface(const Body &body, FaceId face, const BSplineSurfacePtr &input,
                                    const std::vector<SurfacePoleChange> &locked, double limit, FairingReport &report,
                                    int matchAxis=-1, bool high=false, bool sections=false);

// Compone prima le modifiche esplicite dell'utente, poi le mantiene fisse.
SurfaceFacePoleChange regularizeSurfacePoles(const Body &body, const SurfaceFacePoleChange &edit,
                                             double tolerance, double limit, FairingReport &report, bool sections=false);
} // namespace ForgeCad::Kernel

#pragma once
#include "fk_surface_tools.h"
#include "fk_fairing_plane.h"

namespace ForgeCad::Kernel {

struct PeakBounds {
    double lower=0,upper=0;
    bool complete=false; // intervallo verificato sul dominio richiesto
    bool nonIncreasing=false;
};

struct SectionInflections {
    std::vector<Vec2> roots;
    bool complete=false;
};

struct PlaneFairingReport {
    FairingPlane plane;
    int pieces=0;
    int cells=0;
    double stripBefore=0,stripAfter=0; // integrale di |grad k|² dA, mm^-2
    double stripPeakBefore=0,stripPeakAfter=0;
    PeakBounds cutMaximumBefore,cutMaximumAfter,stripMaximumBefore,stripMaximumAfter;
    SectionInflections inflectionsBefore,inflectionsAfter;
    SectionInflections middleBefore,middleAfter; // solo per la fascia collegata
    bool supportOnly=false;
    double before=0,after=0,peakBefore=0,peakAfter=0;
    int turnsBefore=0,turnsAfter=0,flipsBefore=0,flipsAfter=0;
};
struct FairingReport {
    std::vector<PlaneFairingReport> planes;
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
                                    int matchAxis=-1, bool high=false, bool sections=false,
                                    const FairingPlanes &planes={},double tolerance=scaledAccuracy(1e-6));

// Compone prima le modifiche esplicite dell'utente, poi le mantiene fisse.
SurfaceFacePoleChange regularizeSurfacePoles(const Body &body, const SurfaceFacePoleChange &edit,
                                             double tolerance, double limit, FairingReport &report, bool sections=false,
                                             const FairingPlanes &planes={});
} // namespace ForgeCad::Kernel

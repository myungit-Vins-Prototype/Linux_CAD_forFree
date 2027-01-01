#pragma once
#include "fk_surface_fairing.h"
#include "fk_precision.h"

namespace ForgeCad::Kernel {

// Tasso lungo la sezione normale trasversale, anche per Analisi giunzioni.
double transverseRate(const Surface &s, Vec2 uv, Vec3 normal, const Vec3 &edgeTangent);

struct MatchBoundary {
    FaceId face;
    EdgeId edge;
};

struct MatchOptions {
    int order = 1;
    bool reverse = false;
    double maxPoleShift = 1.; // mm, limite sullo spostamento dei poli
    double tolerance = scaledAccuracy(1e-6);
    bool regularize = false;
    bool sectionFairing = false;
    FairingPlanes planes{};
};

struct MatchReport {
    FairingReport fair;
    double maxPoleShift = 0;
    double gap = 0, angle = 0, curvature = 0, rate = 0; // mm, gradi, mm^-1, mm^-2
};

// La guida è immutabile e può essere la faccia adiacente sullo stesso corpo.
// Allineamento delle basi NURBS o soluzione sui rifili UV selezionati.
Body matchSurface(const Body &source, MatchBoundary moving, const Body &guide, MatchBoundary fixed,
                  const MatchOptions &options, MatchReport *report = nullptr, BodyHistory *history = nullptr);

} // namespace ForgeCad::Kernel

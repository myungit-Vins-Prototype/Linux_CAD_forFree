#pragma once
#include "fk_history.h"
#include "fk_precision.h"

namespace ForgeCad::Kernel {

struct MatchBoundary {
    FaceId face;
    EdgeId edge;
};

struct MatchOptions {
    int order = 1;
    bool reverse = false;
    double maxPoleShift = 1.; // mm, limite sullo spostamento dei poli
    double tolerance = scaledAccuracy(1e-6);
};

struct MatchReport {
    double maxPoleShift = 0;
    double gap = 0, angle = 0, curvature = 0; // massimi campionati in mm, gradi e 1/mm
};

// La guida è immutabile e può essere la faccia adiacente sullo stesso corpo.
// Bordi naturali completi con basi lungo il giunto compatibili.
Body matchSurface(const Body &source, MatchBoundary moving, const Body &guide, MatchBoundary fixed,
                  const MatchOptions &options, MatchReport *report = nullptr, BodyHistory *history = nullptr);

} // namespace ForgeCad::Kernel

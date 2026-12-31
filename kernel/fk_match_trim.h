#pragma once
#include "fk_match_surface.h"

namespace ForgeCad::Kernel::detail {
struct MatchTrace {
    const BSplineSurface &s;
    CurvePtr<2> pc;
    Interval range;
};

void checkMatchSample(const Surface &a, Vec2 u, const Surface &b, Vec2 v, Vec2 tangent,
                      const MatchOptions &options, MatchReport &report);
void checkMatchLimits(const MatchOptions &options, const MatchReport &report);
BSplineSurfacePtr matchTrim(const Body &source, FaceId face, const MatchTrace &moving, const MatchTrace &fixed,
                            const MatchOptions &options, MatchReport &report);
} // namespace ForgeCad::Kernel::detail

#pragma once
#include "fk_blend.h"

namespace ForgeCad::Kernel::detail {
// Sezione comune a due fianchi G1 attraversati dallo stesso raccordo.
struct BandContact {
    Vec2 base, side;
    Vec3 point;
};
SurfacePtr fitBandPatch(const Face &base, const Face &side, double radius, const BandContact &start, const BandContact &end);
Body blendTangentBand(const Body &body, const std::vector<EdgeId> &edges, double radius, BodyHistory *history);
} // namespace ForgeCad::Kernel::detail

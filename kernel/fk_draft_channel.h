#pragma once
#include "fk_bspline_surface.h"

namespace ForgeCad::Kernel::detail {
// Le parallele regolari conservano la traiettoria dei centri. L,
// R e r diminuiscono dello spessore. dy e dz restano invariati.
struct ChannelFrame {
    Vec3 base, x, y, z;
    double angle, L, R, r, dy, dz;
};
constexpr int hermiteChannelDegree = 17;
constexpr int polarChannelDegree = 16;
enum class ChannelState { Regular, Exhausted, Partial };
std::shared_ptr<const BSplineSurface> channelSurface(const ChannelFrame &frame,
                                                     double thickness = 0., ChannelState *state = nullptr, bool truncate = false,
                                                     double outerDepth = 0.);
}

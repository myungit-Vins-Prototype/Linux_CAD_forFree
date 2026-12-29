#pragma once
#include "fk_draft_channel.h"
#include "fk_topology.h"
#include <map>

namespace ForgeCad::Kernel::detail {
// O è la proiezione dell'asse del cono sul piano dei due assi trasversali.
// x e y sono le direzioni radiali dei contatti, z punta alla base.
constexpr int triangleChannelDegree = 15;
struct TriangleFrame {
    Vec3 o, x, y, z;
    double angle, radius, delta;
};
SurfacePtr draftTriangle(const Body &, FaceId, FinId, const ConicalSurface &, const std::map<int, SurfacePtr> &,
                         double depth);
std::shared_ptr<const BSplineSurface> triangleSurface(const TriangleFrame &, double thickness = 0.,
                                                      ChannelState *state = nullptr);
// Parallela limitata alla parte di guida in cui il raggio residuo è positivo.
std::shared_ptr<const BSplineSurface> stoppedTriangle(const TriangleFrame &, double thickness);
} // namespace ForgeCad::Kernel::detail

#pragma once
#include "fk_topology.h"
#include <optional>
#include <set>
namespace ForgeCad::Kernel::detail {
// Ricostruzione esplicita di una cintura trasversale completa dopo lo sformo conico.
std::optional<Body> draftRoundedRim(const Body &, const std::vector<FaceId> &, const Vec3 &, const Vec3 &, double, BodyHistory *);
// Stesse entità e stessi identificatori. Anelli e fasce con giunzioni triangolari.
std::optional<Body> analyticBands(const Body &body, const std::set<int> &chosen);
} // namespace ForgeCad::Kernel::detail

#pragma once

#include "fk_convex_hull.h"
#include <optional>

namespace ForgeCad::Kernel::detail {
// Raccordo simultaneo di spigoli convessi, comprese le terminazioni
// su piani obliqui. Nessun risultato parziale se la selezione non è adatta.
std::optional<Body> blendConvexEdges(const Body &body, const std::vector<EdgeId> &edges,
                                     double radius, BodyHistory *history);
Body blendLimit(const Body &body, const std::map<int,HalfSpace> &planes,
                Vec3 origin, double radius, BodyHistory *history);
}

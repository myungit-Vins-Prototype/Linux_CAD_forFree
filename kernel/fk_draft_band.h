#pragma once
#include "fk_topology.h"
#include <optional>
#include <set>
namespace ForgeCad::Kernel::detail {
// Stesse entità e stessi identificatori. Anelli e fasce con giunzioni triangolari.
std::optional<Body> analyticBands(const Body &body, const std::set<int> &chosen);
} // namespace ForgeCad::Kernel::detail

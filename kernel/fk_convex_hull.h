#pragma once

#include "fk_history.h"
#include <map>
#include <optional>

namespace ForgeCad::Kernel::detail {

struct HalfSpace { Vec3 normal; double offset; };

// Piani unitari in coordinate relative a origin, indicizzati per faccia
// sorgente. In sformo le due basi normali a protectedAxis devono sopravvivere.
Body intersectHalfSpaces(const Body &source, const std::map<int,HalfSpace> &planes,
                         const Vec3 &origin, double tolerance, BodyHistory *history,
                         const std::optional<Vec3> &protectedAxis = std::nullopt);
std::vector<Vec3> halfSpaceExtrema(const std::map<int,HalfSpace> &planes, double tolerance);
BodyHistory incidenceHistory(const Body &source, const Body &out, const std::vector<int> &parents);
}

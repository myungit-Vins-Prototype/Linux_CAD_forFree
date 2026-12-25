#pragma once
#include "fk_math.h"
#include <vector>

namespace ForgeCad::Kernel {
// Campioni per la visualizzazione del vincolo, indipendenti dalla tessellazione.
struct SurfaceTangency {
    Vec3 point, direction;
    int continuity = 1;
    bool bilateral = false;
};
using SurfaceTangencies = std::vector<SurfaceTangency>;
}

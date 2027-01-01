#pragma once
#include <vector>

namespace ForgeCad::Kernel {
// Stesso riferimento mondo del pettine di Analisi. Quota in mm.
struct FairingPlane {
    int axis=0;
    double coordinate=0;
};
using FairingPlanes=std::vector<FairingPlane>;
inline constexpr int maxFairingPlanes=6;
} // namespace ForgeCad::Kernel

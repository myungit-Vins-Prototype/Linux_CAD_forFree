#pragma once
#include <vector>

namespace ForgeCad::Kernel {
// Stesso riferimento mondo del pettine di Analisi. Quota in mm.
struct FairingPlane {
    int axis=0;
    double coordinate=0; // n · P, in mm
    double azimuth=0,elevation=0; // gradi della normale, solo per axis=3
    bool toNext=false; // controlla la fascia fino al prossimo piano parallelo
    bool valid() const;
    bool parallel(const FairingPlane &p) const {
        return axis==p.axis && azimuth==p.azimuth && elevation==p.elevation;
    }
};
using FairingPlanes=std::vector<FairingPlane>;
inline constexpr int maxFairingPlanes=6;
} // namespace ForgeCad::Kernel

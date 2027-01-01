#pragma once
#include "fk_surface_fairing.h"

namespace ForgeCad::Kernel::detail {
// Fascia sulla parte modificabile della faccia, fra due tagli paralleli.
struct StripMetric {
    double energy=0,peak=0;
    int cells=0;
};

class SectionStrip {
    Vec3 normal;
    Interval range;
    std::vector<size_t> active;
public:
    SectionStrip(const Body &sheet,const BSplineSurface &s,const std::vector<bool> &fixed,
                 FairingPlane first,FairingPlane last,double tolerance);
    StripMetric measure(const BSplineSurface &s,std::vector<Vec2> *stations=nullptr) const;
};
} // namespace ForgeCad::Kernel::detail

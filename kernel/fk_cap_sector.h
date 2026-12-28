#pragma once
#include "fk_bspline_surface.h"
#include "fk_precision.h"
#include <cmath>
#include <stdexcept>

namespace ForgeCad::Kernel::detail {
// x e y sono le normali radiali agli estremi dell'arco. b è il polo
// di mezzo del cerchio unitario, intersezione delle due tangenti.
// Il ramo ortogonale conserva l'aritmetica della costruzione originale.
struct CapSector {
    Vec3 b;
    double weight, length, tangent2;
    CapSector(Vec3 x, Vec3 y) {
        const double c = dot(x, y);
        if (std::abs(c) <= angularResolution()) {
            b = x + y;
            weight = std::sqrt(.5);
            length = std::sqrt(2.);
            tangent2 = 1.;
        } else {
            if (!(1. + c > angularResolution() && 1. - c > angularResolution()))
                throw std::domain_error("calotta: settore angolare degenere");
            b = (x + y) / (1. + c);
            weight = std::sqrt(.5 * (1. + c));
            length = 1. / weight;
            tangent2 = (1. - c) / (1. + c);
        }
    }

    static Vec3 center(const BSplineSurface &s) {
        const double w = s.weight(1, 0);
        const auto a = s.pole(0, 0), b = s.pole(1, 0), c = s.pole(2, 0);
        if (std::abs(w - std::sqrt(.5)) <= angularResolution())
            return a + c - b;
        if (!(w > 0. && 1. - w * w > angularResolution()))
            throw std::domain_error("calotta: arco di contatto degenere");
        return b + (.5 / (1. - w * w)) * ((a - b) + (c - b));
    }
};
} // namespace ForgeCad::Kernel::detail

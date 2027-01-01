#pragma once
#include "fk_surface_fairing.h"

namespace ForgeCad::Kernel::detail {
class PlaneControl;
// Costruisce la correzione sui soli poli liberi e controlla il profilo
// risultante in stazioni diverse da quelle usate dal solutore.
BSplineSurfacePtr fairSections(const BSplineSurfacePtr &input, const std::vector<bool> &fixed,
                               const std::vector<double> &radius, const std::vector<Vec3> &initial,
                               const std::vector<double> &weights, int matchAxis, FairingReport &report,
                               PlaneControl *guide);
} // namespace ForgeCad::Kernel::detail

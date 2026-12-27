#ifndef FORGECAD_FK_CAP_OFFSET_H
#define FORGECAD_FK_CAP_OFFSET_H

#include "fk_bspline_surface.h"
#include <array>

namespace ForgeCad::Kernel {

struct Box;

// Parallela esatta della calotta biquadratica a sezioni circolari di
// Sformo. La base e la distanza orientata definiscono il supporto.
// Il costruttore verifica la forma e un limite sui raggi di curvatura.
class CapOffsetSurface final : public Surface {
  public:
    CapOffsetSurface(BSplineSurfacePtr basis, double distance);
    SurfaceType type() const override { return SurfaceType::CapOffset; }
    Interval uDomain() const override { return {0., 1.}; }
    Interval vDomain() const override { return {0., 1.}; }
    void evaluate(double u, double v, int order, Vec3 *out) const override;
    const BSplineSurfacePtr &basis() const { return basis_; }
    // Inviluppo della parallela su una sottopezza Bezier della base.
    Box patchBounds(const BSplineSurface &patch) const;
    double offset() const { return offset_; }

  private:
    BSplineSurfacePtr basis_;
    double offset_;
    std::array<Vec3, 9> normalNet_;
};

} // namespace ForgeCad::Kernel

#endif

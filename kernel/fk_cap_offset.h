#ifndef FORGECAD_FK_CAP_OFFSET_H
#define FORGECAD_FK_CAP_OFFSET_H

#include "fk_bspline_surface.h"
#include <array>

namespace ForgeCad::Kernel {

struct Box;

// Parallela esatta di una NURBS regolare o di una calotta di Sformo.
// Solo la calotta ammette il polo singolare, con normale desingularizzata.
// Il costruttore verifica la forma e un limite sui raggi di curvatura.
class CapOffsetSurface final : public Surface {
  public:
    enum class Kind { CircularCap, Freeform };
    CapOffsetSurface(BSplineSurfacePtr basis, double distance, Kind kind = Kind::CircularCap);
    Kind kind() const { return kind_; }
    // Per formati esterni che non distinguono i due certificati.
    static SurfacePtr fromSpline(BSplineSurfacePtr basis, double distance);
    SurfaceType type() const override {
        return SurfaceType::CapOffset;
    }
    Interval uDomain() const override {
        return kind_ == Kind::Freeform ? basis_->uDomain() : Interval{0., 1.};
    }
    Interval vDomain() const override {
        return kind_ == Kind::Freeform ? basis_->vDomain() : Interval{0., 1.};
    }
    std::vector<double> uBreakpoints(const Interval &r) const override {
        return kind_ == Kind::Freeform ? basis_->uBreakpoints(r) : Surface::uBreakpoints(r);
    }
    std::vector<double> vBreakpoints(const Interval &r) const override {
        return kind_ == Kind::Freeform ? basis_->vBreakpoints(r) : Surface::vBreakpoints(r);
    }

    void evaluate(double u, double v, int order, Vec3 *out) const override;
    const BSplineSurfacePtr &basis() const { return basis_; }
    // Inviluppo della parallela su una sottopezza Bezier della base.
    Box patchBounds(const BSplineSurface &patch) const;
    double offset() const { return offset_; }

  private:
    BSplineSurfacePtr basis_;
    double offset_;
    Kind kind_;
    std::array<Vec3, 9> normalNet_;
};

} // namespace ForgeCad::Kernel

#endif

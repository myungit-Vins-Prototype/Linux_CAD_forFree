#pragma once
#include "fk_surface_fairing.h"

namespace ForgeCad::Kernel::detail {
// Ogni prova riparte dalla stessa faccia rifilata e dagli stessi piani mondo.
class PlaneControl {
    Body sheet;
    std::vector<Body> cutters;
    std::vector<std::vector<Vec2>> stations;
    std::vector<PlaneFairingReport> preview;
    double best=0;
    PlaneFairingReport measure(FairingPlane plane,size_t index,bool collect);
public:
    PlaneControl(const Body &source,FaceId face,const BSplineSurfacePtr &surface,
                 const FairingPlanes &planes,FairingReport &report,double tolerance);
    // Stazione trasversale dei tagli nel supporto di una finestra.
    bool target(bool reverse,Interval along,Interval across,double &q,int focus) const;
    bool improves(const BSplineSurfacePtr &candidate,FairingReport &report);
};
} // namespace ForgeCad::Kernel::detail

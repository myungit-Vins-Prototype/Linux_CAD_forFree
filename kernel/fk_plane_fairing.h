#pragma once
#include "fk_section_strip.h"

namespace ForgeCad::Kernel::detail {
// Ogni prova riparte dalla stessa faccia rifilata e dagli stessi piani mondo.
class PlaneControl {
    Body sheet;
    BSplineSurfacePtr initial;
    std::vector<SectionSpan> spans;
    bool supportOnly=false;
    std::vector<Body> cutters;
    std::vector<std::vector<Vec2>> stations;
    std::vector<PlaneFairingReport> preview;
    std::vector<std::unique_ptr<SectionStrip>> strips;
    double best=0;
    PlaneFairingReport measure(FairingPlane plane,size_t index,bool collect);
public:
    PlaneControl(const Body &source,FaceId face,const BSplineSurfacePtr &surface,
                 const FairingPlanes &planes,FairingReport &report,double tolerance,
                 const std::vector<bool> &fixed);
    // Stazione trasversale dei tagli nel supporto di una finestra.
    bool target(bool reverse,Interval along,Interval across,double &q,int focus) const;
    bool improves(const BSplineSurfacePtr &candidate,FairingReport &report);
};
} // namespace ForgeCad::Kernel::detail

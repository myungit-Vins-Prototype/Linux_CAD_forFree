#pragma once
#include "fk_draft.h"
#include "fk_convex_hull.h"
#include <map>
#include <optional>
#include <set>

namespace ForgeCad::Kernel::detail {
BodyHistory draftIncidenceHistory(const Body &source, const Body &out, const std::vector<int> &parents);
std::optional<Body> draftConcave(const Body &body,const std::set<int> &chosen,const Vec3 &origin,
                                 const Vec3 &pull,double angle,BodyHistory *history,
                                 const std::map<int,double> &rates={});
struct RoundTip {
    FaceId face,sideA,sideB;
    Vec3 point,n,m;
};

Body draftTipFront(const Body &body,const std::vector<RoundTip> &tips,const std::set<int> &chosen,
                   Vec3 origin,Vec3 pull,double slope,BodyHistory &history);
using DraftPlane = HalfSpace;
// Solo per intersezioni convesse di semispazi, in coordinate relative al piano neutro.
Body rebuildDraftHull(const Body &source, const std::map<int,DraftPlane> &planes,
                      const Vec3 &origin, const Vec3 &pull, double tolerance, BodyHistory *history);
}

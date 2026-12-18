#include "fk_draft_convex.h"

namespace ForgeCad::Kernel::detail {
BodyHistory draftIncidenceHistory(const Body &source, const Body &out, const std::vector<int> &parents) {
    return incidenceHistory(source,out,parents);
}

Body rebuildDraftHull(const Body &source, const std::map<int,DraftPlane> &planes,
                      const Vec3 &origin, const Vec3 &pull, double tol, BodyHistory *history) {
    return intersectHalfSpaces(source,planes,origin,tol,history,pull);
}
}

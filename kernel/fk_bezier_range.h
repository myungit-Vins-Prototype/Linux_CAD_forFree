#pragma once

#include "fk_bspline.h"
#include <algorithm>
#include <utility>
#include "fk_cancel.h"

namespace ForgeCad::Kernel::detail {

// Le campate interne si visitano per riferimento. Solo le due campate
// di estremità possono richiedere l'inserimento di un nodo di taglio.
template<int N, class Visit>
void visitBezierRange(const BSplineCurve<N> &spline, const Interval &range, Visit visit) {
    const auto segments = spline.cachedBezierSegments();
    const auto first = std::partition_point(segments->begin(), segments->end(),
        [&](const BSplineCurve<N> &s) { return s.domain().hi <= range.lo; });
    for (auto it = first; it != segments->end() && it->domain().lo < range.hi; ++it) {
        cancellationPoint();
        if (it->domain().lo >= range.lo && it->domain().hi <= range.hi) {
            visit(*it);
            continue;
        }
        auto part = *it;
        if (part.domain().lo < range.lo)
            part = part.insertKnot(range.lo, part.degree()).bezierSegments().back();
        if (part.domain().hi > range.hi)
            part = part.insertKnot(range.hi, part.degree()).bezierSegments().front();
        visit(std::move(part));
    }
}

} // namespace ForgeCad::Kernel::detail

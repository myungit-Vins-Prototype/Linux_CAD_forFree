#pragma once
#include "fk_topology.h"
#include <sstream>
namespace ForgeCad::Kernel::detail {
inline std::domain_error boreClosure(const Body &b, FaceId id, double radius, double rate) {
    if (rate == 0.)
        return std::domain_error("sformo: il foro non ha raggio positivo");
    bool blind = false;
    for (auto l : b.face(id).loops)
        for (auto f : b.loopFins(l)) {
            auto other = b.otherFin(f);
            if (other.valid() && b.face(b.finFace(other)).loops.front() == b.fin(other).loop)
                blind = true;
        }
    std::ostringstream out;
    out.precision(10);
    out << (blind ? "sformo: la cavità del risalto o del foro cieco" : "sformo: il foro") << " si chiude a quota "
        << -radius / rate << " mm dal piano neutro lungo il tiro";
    return std::domain_error(out.str());
}
} // namespace ForgeCad::Kernel::detail

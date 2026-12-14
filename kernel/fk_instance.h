#pragma once
#include "fk_topology.h"

namespace ForgeCad::Kernel {
// Isometria diretta. La parametrizzazione UV non cambia. Le curve spline
// restano nella base e vengono valutate attraverso la trasformazione.
Body placeInstance(const Body &base,const Transform3 &pose,BodyHistory *history=nullptr);
}

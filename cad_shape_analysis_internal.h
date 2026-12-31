#pragma once
#include "cad_shape_analysis.h"
#include "fk_topology.h"

namespace ForgeCad {
bool touchesAnalysisFace(const Kernel::Body &body, const Kernel::Edge &edge, int faceId);
}

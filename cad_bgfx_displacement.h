#pragma once

#include "forgeCad2026_viewport_rhi.h"

namespace ForgeCad::Gui {

void applyRenderDisplacement(RhiViewportFrame::Geometry &geometry, const RenderTexture &texture,
                             const QVector4D &projection, int extraTriangles);

} // namespace ForgeCad::Gui

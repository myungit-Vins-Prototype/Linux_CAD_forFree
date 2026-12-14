#pragma once

#include "cad_viewport_frame.h"
#include <vector>

namespace ForgeCad::Gui {

struct RenderFloorVertex {
    QVector3D position;
    QVector3D normal;
};

// Posizioni locali in raggi di scena, stessa griglia per raster e BVH.
inline constexpr float renderFloorSpan = 22.f;
std::vector<RenderFloorVertex> renderFloorMesh(const RenderTexture &texture, float radius);

void applyRenderDisplacement(ViewportFrame::Geometry &geometry, const RenderTexture &texture,
                             const QVector4D &projection, int extraTriangles);

} // namespace ForgeCad::Gui

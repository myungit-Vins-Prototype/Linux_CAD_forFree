#pragma once

#include "cad_types.h"
#include "kernel/fk_classify.h"

#include <algorithm>

namespace ForgeCad {

// Freccia nominale usata sia nella tassellazione sia nel disegno dei bordi.
inline double meshDeflection(double diagonal, int quality) {
    return diagonal * (quality <= 0 ? 4.0e-3 : quality == 1 ? 1.0e-3 : 2.0e-4);
}

namespace Gui {
inline QColor meshEdgeColor(const QColor &mesh, bool wireframe) {
    // Luma Rec. 709 sui canali sRGB. In fil di ferro manca la faccia di sfondo.
    const int luma = 2126 * mesh.red() + 7152 * mesh.green() + 722 * mesh.blue();
    return !wireframe && mesh.isValid() && luma >= 150 * 10000
        ? QColor(45, 50, 56) : QColor(209, 232, 245);
}

// Scostamento lungo la vista, in unità modello. La parte dovuta alla
// tessellazione è limitata in pixel anche ingrandendo molto un dettaglio.
inline float meshEdgeBias(const BodyDisplay &display, double pixelSize, double width) {
    const auto &mesh = display.instancedBase ? *display.instancedBase : display;
    const double deviation = mesh.rayIndex && mesh.quality >= 0
        ? meshDeflection(mesh.rayIndex->bounds.diagonal(), mesh.quality) : pixelSize;
    const double margin = std::clamp(deviation, 0.75 * pixelSize, 2.5 * pixelSize);
    return float(margin + 0.5 * width * pixelSize);
}
}
}

#pragma once

#include <QImage>
#include <QString>
#include <array>
#include <atomic>
#include <memory>
#include <vector>

namespace ForgeCad::Gui {

// RGBA32F sums read from bgfx, in the order beauty, albedo, normal.
using PathTraceHdrPixel = std::array<float, 4>;
using PathTraceHdrLayers = std::array<std::vector<PathTraceHdrPixel>, 3>;

struct PathTraceOidnJob {
    std::atomic_bool canceled{false};
    std::atomic_bool ready{false};
    QImage image;
    QString error;
};

bool pathTraceOidnAvailable();
std::shared_ptr<PathTraceOidnJob> startPathTraceOidn(QSize size, int samples, PathTraceHdrLayers layers);

} // namespace ForgeCad::Gui

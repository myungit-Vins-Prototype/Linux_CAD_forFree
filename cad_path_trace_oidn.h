#pragma once

#include <QImage>
#include <QString>
#include <array>
#include <atomic>
#include <memory>
#include <vector>

namespace ForgeCad::Gui {

enum class PathTraceDenoiser;

// RGBA32F sums read from bgfx, in the order beauty, albedo, normal.
using PathTraceHdrPixel = std::array<float, 4>;
using PathTraceHdrLayers = std::array<std::vector<PathTraceHdrPixel>, 3>;

struct PathTraceOidnJob {
    std::atomic_bool canceled{false};
    std::atomic_bool ready{false};
    QImage image;
    QString error;
};

bool pathTraceOidnAvailable(PathTraceDenoiser denoiser);
std::shared_ptr<PathTraceOidnJob> startPathTraceOidn(PathTraceDenoiser denoiser, QSize size, int samples,
                                                       PathTraceHdrLayers layers);

} // namespace ForgeCad::Gui

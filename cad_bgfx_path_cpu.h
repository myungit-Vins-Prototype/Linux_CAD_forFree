#pragma once

#include "cad_bgfx_render_images.h"
#include "cad_path_trace_oidn.h"

namespace ForgeCad::Gui {

struct PathTraceBand { int firstRow, rows; };

struct PathTraceCpuScene {
    static constexpr int uniformCount = 29;
    QSize size;
    std::array<QVector4D, uniformCount> uniforms;
    std::vector<QVector4D> packed;
    PathTraceTextureSnapshot textures;
};

struct PathTraceCpuProbe {
    std::atomic_bool canceled{false}, ready{false};
    int tileRows = 1;
    qint64 elapsedNs = 0;
    QString error;
};

struct PathTraceCpuJob {
    struct Tile { int firstRow, rows, offsetRows; };
    std::atomic_bool canceled{false}, ready{false};
    std::atomic_int completedRows{0};
    std::vector<Tile> tiles;
    std::unique_ptr<std::atomic_bool[]> completedTiles;
    QImage display;
    PathTraceHdrLayers layers;
    QString error;
};

std::shared_ptr<PathTraceCpuProbe> startPathTraceCpuProbe(std::shared_ptr<const PathTraceCpuScene> scene,
    PathTraceBand band, int samples, PathTraceDenoiser denoiser);
std::shared_ptr<PathTraceCpuJob> startPathTraceCpuJob(std::shared_ptr<const PathTraceCpuScene> scene,
    const std::vector<PathTraceBand> &bands, int tileRows, int samples, PathTraceDenoiser denoiser);

} // namespace ForgeCad::Gui

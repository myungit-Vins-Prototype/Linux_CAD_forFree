#pragma once

#include <QImage>
#include <QSize>
#include <QString>
#include <functional>

class QMenu;
class QWidget;

namespace ForgeCad::Gui {

enum class TraceMode { Path, Ray };

enum class PathTraceDenoiser { None, Bgfx, Oidn, OidnMetal };

constexpr bool isPathTraceOidn(PathTraceDenoiser denoiser) {
    return denoiser == PathTraceDenoiser::Oidn || denoiser == PathTraceDenoiser::OidnMetal;
}

struct PathTraceSettings {
    static constexpr int minTileRows = 8;
    static constexpr int maxTileRows = 256;
    QSize resolution{1280, 720};
    int samples = 64;
    int bounces = 6;
    PathTraceDenoiser denoiser = PathTraceDenoiser::Bgfx;
    int tileRows = 0; // Zero selects the automatic GPU calibration.
    bool hybrid = false;
    TraceMode mode = TraceMode::Path;
    int caustics = 0; // Intensità percentuale. Zero evita anche la preparazione della mappa.
    static constexpr int maxCaustics = 400;
    int abbe = 50; // Zero per un indice indipendente dal colore.
    static constexpr int maxAbbe = 100;
};

struct PathTraceProgress {
    int samples = 0;
    int percent = 0;
    int tileRows = 0;
    int cpuTileRows = 0;
    int cpuRows = 0;
    bool finished = false;
    bool tuningTiles = false;
    bool denoising = false;
    QImage image;
    QString error;
};

struct PathTraceRequest {
    const PathTraceSettings *start = nullptr;
    bool cancel = false;
    bool handled = false;
    PathTraceProgress progress;
};

using PathTraceStep = std::function<PathTraceProgress(const PathTraceSettings *, bool)>;
void installPathTraceAction(QMenu *menu, QWidget *owner, PathTraceStep step, bool oidnAvailable, bool oidnMetalAvailable);

} // namespace ForgeCad::Gui

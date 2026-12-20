#ifndef FORGECAD_RENDER_METRICS_H
#define FORGECAD_RENDER_METRICS_H

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace ForgeCad {

enum class CameraInput { None, Orbit, Zoom };

struct GraphicsMemoryBudget {
    enum class Kind { MetalUnified, MetalDedicated, VulkanLocal, D3D11Local, D3D11Unified };
    Kind kind;
    std::uint64_t usedBytes, budgetBytes;
    // Solo per memoria unificata. Zero se manca il campione della RAM.
    std::uint64_t availableSystemBytes = 0;
};

struct ViewportMemory {
    std::uint64_t meshBytes = 0, sceneBytes = 0, blurBytes = 0, compositionBytes = 0;
    std::optional<GraphicsMemoryBudget> device;
};

struct RenderCounters {
    std::uint64_t meshHits = 0, meshMisses = 0;
    std::uint64_t vertexBuffers = 0, indexBuffers = 0, retiredBuffers = 0;
    std::uint64_t staticMeshBytes = 0, dynamicVertexBytes = 0;
    std::uint64_t drawCalls = 0, submittedTriangles = 0;
    std::uint64_t pipelineRebuilds = 0;
};

struct RenderSample {
    std::int64_t timeUs = 0, intervalUs = -1, cpuUs = -1, imageToSignalUs = -1;
    std::int64_t acquireUs = -1, submitCallUs = -1, gpuCompletedUs = -1;
    std::int64_t inputToSignalUs = -1, idleBeforeInputUs = -1;
    std::uint64_t tessellations = 0;
    CameraInput input = CameraInput::None;
    RenderCounters counters;
};

// Proprietà del viewport, usato sul thread GUI. La ring nasce alla prima
// acquisizione. Il contatore delle tassellazioni somma i worker del processo.
class RenderMetrics {
public:
    using Clock = std::chrono::steady_clock;
    RenderMetrics();
    ~RenderMetrics();

    void setEnabled(bool enabled);
    bool enabled() const { return bool(session_); }
    bool running() const;
    void pause();
    void cameraInput(CameraInput input, Clock::time_point at = Clock::now());
    void submitted();
    std::vector<RenderSample> snapshot() const;
    std::uint64_t overwrittenSamples() const;

    static void tessellationStarted();
    static bool gpuTimingRequested();

private:
    friend class RenderMeasurement;
    struct Session;
    std::unique_ptr<Session> session_;
};

// Contatori del frame attivo sul thread di rendering. Neppure una lettura
// dell'orologio quando la registrazione è spenta.
class RenderMeasurement {
public:
    explicit RenderMeasurement(RenderMetrics *metrics);
    ~RenderMeasurement();
    RenderMeasurement(const RenderMeasurement &) = delete;
    RenderMeasurement &operator=(const RenderMeasurement &) = delete;

    static RenderCounters *counters() { return counters_; }
    bool active() const { return metrics_ != nullptr; }
    void complete();
    RenderSample &sample() { return sample_; }

private:
    RenderMetrics *metrics_;
    RenderCounters *previous_;
    RenderMetrics::Clock::time_point start_;
    RenderSample sample_;
    static thread_local RenderCounters *counters_;
};

}
#endif

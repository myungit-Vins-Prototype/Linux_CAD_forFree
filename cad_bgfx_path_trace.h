#pragma once

#include "cad_bgfx_path_cpu.h"
#include "cad_path_trace_dialog.h"
#include "cad_path_trace_oidn.h"

#include <QElapsedTimer>
#include <QVector4D>
#include <array>
#include <functional>

namespace ForgeCad::Gui {

struct ViewportFrame;
struct PathTraceGeometryCache;

// Snapshot GPU del render finale, a risoluzione indipendente dal widget.
class BgfxPathTracer {
public:
    void advance(PathTraceRequest &request, const std::function<ViewportFrame()> &buildFrame);
    void release(bool clearGeometryCache = false);

    QString startPreview(QSize resolution, int bounces, TraceMode mode, int caustics, int abbe, const ViewportFrame &frame);
    QString resetPreviewCamera(const ViewportFrame &frame);
    void advancePreview();
    bgfx::TextureHandle previewTexture() const { return output_; }
    int previewSamples() const { return samplesDone_; }
    static constexpr int previewSampleLimit = 48;

private:
    QString start(const PathTraceSettings &settings, const ViewportFrame &frame, bool interactive = false);
    QString setCamera(const ViewportFrame &frame, QSize size);
    void matchLighting(PathTraceCpuScene &scene);
    void packLights(const QVector<RenderSceneLight> &lights, QVector4D *out) const;
    void dispatch(bgfx::ViewId view, int firstRow, int rows, int previousSamples, int batch);
    void tuneTiles();
    void startCpuTiles();
    QImage combinedPreview() const;
    void uploadCpuDenoiseLayers();
    QString prepareDenoise(const PathTraceSettings &settings);
    void denoiseRows(int rows);
    void requestReadback(bgfx::TextureHandle source, bgfx::TextureHandle destination, void *pixels);
    void requestReadback(const bgfx::TextureRegion &source, const bgfx::TextureRegion &destination, void *pixels);
    void advanceOidn(PathTraceProgress &result);
    bool pollImage();
    void reportTiming() const;

    std::shared_ptr<PathTraceGeometryCache> geometryCache_;
    QElapsedTimer jobTimer_;
    qint64 geometryNs_ = 0, preparedAt_ = 0, tracedAt_ = 0, filteredAt_ = 0, readAt_ = 0;
    bool geometryReused_ = false, profile_ = false;

    PathTraceSettings settings_;
    BgfxRenderImages images_;
    BgfxBodyTextures textures_;
    QVector<RenderSceneLight> viewportLights_;
    std::array<QVector4D, PathTraceCpuScene::uniformCount> uniforms_{};
    bgfx::ProgramHandle program_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle parameters_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle geometrySampler_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle environmentSampler_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle backgroundSampler_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle bodyTextureSampler_ = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle geometry_ = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle accumulation_ = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle output_ = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle readback_ = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle fallback_ = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle denoiseGuide_ = BGFX_INVALID_HANDLE;
    bgfx::ProgramHandle denoiseProgram_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle denoiseUniform_ = BGFX_INVALID_HANDLE;
    std::array<bgfx::UniformHandle, 4> denoiseSamplers_{{
        BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE}};
    std::array<bgfx::TextureHandle, 2> denoiseBuffers_{{BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE}};
    std::array<bgfx::TextureHandle, 2> oidnGuides_{{BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE}};
    bgfx::TextureHandle oidnReadback_ = BGFX_INVALID_HANDLE;
    PathTraceHdrLayers oidnLayers_;
    size_t oidnLayersQueued_ = 0;
    std::shared_ptr<PathTraceOidnJob> oidnJob_;
    bgfx::TextureHandle tileProbe_ = BGFX_INVALID_HANDLE;
    uint32_t tileProbePixel_ = 0;
    std::shared_ptr<PathTraceCpuScene> cpuScene_, previewMeter_;
    std::shared_ptr<PathTraceCpuProbe> cpuProbe_;
    std::shared_ptr<PathTraceCpuJob> cpuJob_;
    int cpuRows_ = 0, cpuTileRows_ = 0, previewCpuRows_ = 0;
    qint64 gpuProbeNs_ = 0, gpuReadbackNs_ = 0;
    bool gpuPreviewReady_ = false, cpuLayersUploaded_ = false;
    int tileRows_ = 0;
    int tileProbeTop_ = 0;
    int tileProbeHeight_ = 0;
    int tileProbeStep_ = 0;
    std::array<qint64, 3> tileTimes_{};
    QImage readImage_;
    uint32_t readFrame_ = 0;
    int rowsDone_ = 0;
    int samplesDone_ = 0;
    int denoisePass_ = 0;
    bool pendingImage_ = false;
};

} // namespace ForgeCad::Gui

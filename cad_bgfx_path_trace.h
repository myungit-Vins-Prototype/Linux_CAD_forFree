#pragma once

#include "cad_bgfx_render_images.h"
#include "cad_path_trace_dialog.h"
#include "cad_path_trace_oidn.h"

#include <QVector4D>
#include <array>
#include <functional>

namespace ForgeCad::Gui {

struct RhiViewportFrame;

// Snapshot GPU del render finale, a risoluzione indipendente dal widget.
class BgfxPathTracer {
public:
    void advance(PathTraceRequest &request, const std::function<RhiViewportFrame()> &buildFrame);
    void release();

private:
    QString start(const PathTraceSettings &settings, const RhiViewportFrame &frame);
    void dispatch(int firstRow, int rows, int previousSamples, int batch);
    void tuneTiles();
    QString prepareDenoise(const PathTraceSettings &settings);
    void denoiseRows(int rows);
    void requestReadback(bgfx::TextureHandle source, bgfx::TextureHandle destination, void *pixels);
    void requestReadback(const bgfx::TextureRegion &source, const bgfx::TextureRegion &destination, void *pixels);
    void advanceOidn(PathTraceProgress &result);
    bool pollImage();

    PathTraceSettings settings_;
    BgfxRenderImages images_;
    BgfxBodyTextures textures_;
    std::array<QVector4D, 19> uniforms_{};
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

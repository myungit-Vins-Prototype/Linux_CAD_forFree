#ifndef FORGECAD_BGFX_VIEWPORT_H
#define FORGECAD_BGFX_VIEWPORT_H

#include "cad_render_metrics.h"
#include "cad_render_material_preview.h"
#include "cad_path_trace_dialog.h"
#include "cad_viewport_frame.h"
#include "cad_sketch_markers.h"

#ifdef FORGECAD_HAS_BGFX_EGL
#include <QOpenGLWidget>
#endif

namespace ForgeCad::Gui {

class BgfxGlassCompositor;

struct BgfxPathPreviewState {
    TraceMode mode = TraceMode::Path;
    int caustics = 0;
    int abbe = 0;
    int bounces = 0;
    int samples = 0;
    int refreshMs = -1;
    QString error;
};

class BgfxViewport {
public:
    using PrepareFrame = std::function<bool()>;
    using BuildFrame = std::function<ViewportFrame()>;
    using ReportDevice = std::function<void(const QString &)>;
    using Submitted = std::function<void()>;

    static QWidget *create(const QByteArray &request,
                           BgfxViewport::PrepareFrame prepare, BgfxViewport::BuildFrame build,
                           BgfxViewport::ReportDevice report, Submitted submitted,
                           RenderMetrics &metrics, QWidget *parent, bool requireNvidia = false);
    virtual ~BgfxViewport() = default;
    virtual void setSceneSampleCount(int samples) = 0;
    virtual int sceneSampleCount() const = 0;
    virtual int maxSceneSampleCount() const = 0;
    virtual bool ready() const = 0;
    virtual void requestFrame() = 0;
    virtual std::optional<ViewportMemory> memoryUsage() const { return std::nullopt; }
    virtual QImage capture() = 0;

    // Solo per la presentazione asincrona su QWidget. Se il callback disegna
    // anche lo schizzo piano, la picture basta durante il pan e lo zoom.
    struct AnnotationFrame {
        QPicture drawing;
        QSize logicalSize;
        bool direct = false;
        SketchMarkerLayer markers;
    };
    std::function<bool(const ViewportFrame &, AnnotationFrame &, bool)> recordAnnotations;
    const std::optional<AnnotationFrame> &presentedAnnotations() const { return presentedAnnotations_; }
    virtual BgfxGlassCompositor &glass() = 0;
    QImage captureMaterialPreview(const MaterialPreviewOptions &options);
    PathTraceProgress advancePathTrace(const PathTraceSettings *settings, bool cancel);
    void setPathTracePreview(int bounces, TraceMode mode, int caustics, int abbe);
    void setMeshFallback(std::function<void()> fallback) { meshFallback_ = std::move(fallback); }
    void setRenderModeFallback(std::function<bool()> fallback);
    const BgfxPathPreviewState &pathPreviewState() const { return pathPreview_; }

protected:
    std::optional<AnnotationFrame> presentedAnnotations_;
    virtual void runPathTrace(PathTraceRequest &request) = 0;
    void schedulePathPreview(QWidget &surface);
    bool leaveRenderMode();
    void reportSceneResourceError(const QString &message, const BgfxViewport::ReportDevice &report);
    bool sceneResourceError_ = false;
    std::function<bool()> renderModeFallback_;
    std::function<void()> meshFallback_;
    BgfxPathPreviewState pathPreview_;
    bool pathPreviewUpdatePending_ = false;
    std::optional<MaterialPreviewOptions> materialPreview_;
    bool materialPreviewDrawn_ = false;
};

#ifdef FORGECAD_HAS_BGFX_EGL
// Qt compone la texture bgfx insieme agli altri widget della finestra.
class BgfxViewportSurface final : public QOpenGLWidget, public BgfxViewport {
public:
    ~BgfxViewportSurface() override;
    void setSceneSampleCount(int samples) override;
    int sceneSampleCount() const override;
    int maxSceneSampleCount() const override;
    bool ready() const override;
    QImage capture() override { return grabFramebuffer(); }
    void requestFrame() override { update(); }
    BgfxGlassCompositor &glass() override { return *glass_; }

protected:
    void initializeGL() override;
    void paintGL() override;
    void runPathTrace(PathTraceRequest &request) override;

private:
    friend class BgfxViewport;
    struct Resources;
    BgfxViewportSurface(BgfxViewport::PrepareFrame prepare, BgfxViewport::BuildFrame build,
                        BgfxViewport::ReportDevice report, Submitted submitted,
                        RenderMetrics &metrics, QWidget *parent);
    bool ensureOutput(const QSize &pixels);
    void releaseResources();
    void fail(const QString &message);

    BgfxViewport::PrepareFrame prepare_;
    BgfxViewport::BuildFrame build_;
    BgfxViewport::ReportDevice report_;
    Submitted submitted_;
    RenderMetrics &metrics_;
    std::unique_ptr<BgfxGlassCompositor> glass_;
    std::unique_ptr<Resources> resources_;
    QMetaObject::Connection cleanup_;
    int requestedSamples_ = 1;
};
#endif

}
#endif

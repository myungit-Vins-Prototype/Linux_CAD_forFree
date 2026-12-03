#include "forgeCad2026_viewport_internal.h"

#ifdef FORGECAD_HAS_RHI
#include "cad_document_tabs.h"
#include "forgeCad2026_viewport_rhi.h"
#ifdef FORGECAD_HAS_DIRECT_VULKAN
#include "forgeCad2026_viewport_direct.h"
#endif
#endif

class CadViewport::OpenGLSurface final : public QOpenGLWidget {
public:
    explicit OpenGLSurface(CadViewport *viewport) : QOpenGLWidget(viewport), viewport_(viewport) {}

protected:
    void initializeGL() override { viewport_->initializeGL(); }
    void paintGL() override { viewport_->paintGL(); }

private:
    CadViewport *viewport_;
};

#ifdef FORGECAD_HAS_RHI
namespace {
class ViewportAnnotations final : public QWidget {
public:
    ViewportAnnotations(QWidget *parent, std::function<void(QPainter &)> paint)
        : QWidget(parent), paint_(std::move(paint)) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        paint_(painter);
    }

private:
    std::function<void(QPainter &)> paint_;
};
}
#endif

void CadViewport::initializeRenderSurface() {
    // All viewports in a Qt top-level widget, including the file preview,
    // have to agree on the backend before their window is created.
    const auto request = qgetenv("FORGECAD_RENDERER").trimmed().toLower();
#ifdef FORGECAD_HAS_RHI
    using ForgeCad::Gui::ViewportRhiWidget;
    const auto prepare = [this] { return !responsiveWork_ && prepareDisplayFrame(true); };
    const auto build = [this] { return buildRhiFrame(); };
    const auto report = [this](const QString &description) {
        if (rendererCallback_) rendererCallback_(description);
    };
    const auto createAnnotations = [this] {
        annotationSurface_ = new ViewportAnnotations(this, [this](QPainter &painter) {
            if (!painted_ || responsiveWork_) return;
            if (const auto *glass = rhiGlass()) glass->clipAnnotations(painter, rect());
            if (!surfacePoleOverlay_.isEmpty()) visibleSurfacePoles();
            drawViewportAnnotations(painter);
        });
        annotationSurface_->setGeometry(rect());
    };
    const auto translucentHost = [this] {
        QWidget *host = window();
        // La pagina può nascere come QMainWindow prima di entrare nelle schede.
        if (host->property("documentWorkspace").toBool())
            if (auto *tabs = ForgeCad::documentTabsWindow(this)) host = tabs;
        if (!host->windowHandle() && !host->testAttribute(Qt::WA_TranslucentBackground)) {
            host->setAttribute(Qt::WA_TranslucentBackground);
            host->setAttribute(Qt::WA_NoSystemBackground, false);
        }
        return host->testAttribute(Qt::WA_TranslucentBackground);
    };
    if (request == "vulkan-direct") {
#ifdef FORGECAD_HAS_DIRECT_VULKAN
        using ForgeCad::Gui::ViewportDirectSurface;
        const auto samples = ViewportDirectSurface::supportedSampleCounts();
        if (!samples.isEmpty() && translucentHost()) {
            rhiSampleCounts_ = samples;
            auto *surface = new ViewportDirectSurface(prepare, build, report, [this] { emit frameSwapped(); }, this);
            directSurface_ = surface;
            surface->setGeometry(rect());
            createAnnotations();
            return;
        }
#endif
        qWarning("ForgeCAD: Vulkan diretto non disponibile, provo QRhiWidget Vulkan.");
    }
    const auto api = ViewportRhiWidget::requestedApi(request);
    if (api != QRhiWidget::Api::OpenGL) {
        static const auto samples = ViewportRhiWidget::probe(api);
        if (!samples.isEmpty()) {
            // Su Wayland Qt deve comporre i glifi raster come ARGB premoltiplicato.
            if (QGuiApplication::platformName().startsWith(QStringLiteral("wayland"))) translucentHost();
            rhiSampleCounts_ = samples;
            auto *surface = new ViewportRhiWidget(api, prepare, build, report, this);
            rhiSurface_ = surface;
            surface->setAttribute(Qt::WA_TransparentForMouseEvents);
            createAnnotations();
            connect(surface, &QRhiWidget::frameSubmitted, this, &CadViewport::frameSwapped);
            connect(surface, &QRhiWidget::renderFailed, this, [this, api, reported = false]() mutable {
                if (reported) return;
                reported = true;
                const auto message = QStringLiteral("QRhi %1: composizione della finestra non disponibile. "
                                                    "Riavviare ForgeCAD con FORGECAD_RENDERER=opengl.")
                                         .arg(ViewportRhiWidget::apiName(api));
                qWarning().noquote() << message;
                if (rendererCallback_) rendererCallback_(message);
            });
            surface->setGeometry(rect());
            return;
        }
    }
#endif
    if (!request.isEmpty() && request != "opengl") {
        static const bool logged = [&request] {
            qWarning().noquote() << QStringLiteral("Renderer %1 non disponibile. ForgeCAD usa OpenGL.")
                                        .arg(QString::fromUtf8(request));
            return true;
        }();
        Q_UNUSED(logged);
    }

    glSurface_ = new OpenGLSurface(this);
    glSurface_->setAttribute(Qt::WA_TransparentForMouseEvents);
    glSurface_->setGeometry(rect());
    connect(glSurface_, &QOpenGLWidget::frameSwapped, this, &CadViewport::frameSwapped);
}

void CadViewport::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    if (glSurface_) glSurface_->setGeometry(rect());
    if (rhiSurface_) rhiSurface_->setGeometry(rect());
    if (directSurface_) directSurface_->setGeometry(rect());
    if (annotationSurface_) annotationSurface_->setGeometry(rect());
    if (camera_.autoFit_ && painted_ && !sketchMode_) fitView(sceneGeometryPoints());
}

void CadViewport::update() {
    if (glSurface_) glSurface_->update();
    if (rhiSurface_) rhiSurface_->update();
#ifdef FORGECAD_HAS_DIRECT_VULKAN
    if (directSurface_) static_cast<ForgeCad::Gui::ViewportDirectSurface *>(directSurface_)->requestFrame();
#endif
    if (annotationSurface_) annotationSurface_->update();
}

ForgeCad::Gui::RhiGlassCompositor *CadViewport::rhiGlass() const {
#ifdef FORGECAD_HAS_DIRECT_VULKAN
    if (directSurface_) return &static_cast<ForgeCad::Gui::ViewportDirectSurface *>(directSurface_)->glass();
#endif
#ifdef FORGECAD_HAS_RHI
    if (rhiSurface_) return &static_cast<ForgeCad::Gui::ViewportRhiWidget *>(rhiSurface_)->glass();
#endif
    return nullptr;
}

void CadViewport::setGlassPanel(quintptr id, const QRect &rect, int blur, int radius, bool visible) {
#ifdef FORGECAD_HAS_RHI
    if (auto *glass = rhiGlass()) {
        if (glass->setPanel(id, rect, blur, radius, visible)) update();
        return;
    }
#endif
    glassCompositor_.setPanel(id, rect, blur, radius, visible);
    update();
}

void CadViewport::removeGlassPanel(quintptr id) {
#ifdef FORGECAD_HAS_RHI
    if (auto *glass = rhiGlass()) {
        if (glass->removePanel(id)) update();
        return;
    }
#endif
    glassCompositor_.removePanel(id);
    update();
}

bool CadViewport::gpuGlassAvailable() const {
#ifdef FORGECAD_HAS_RHI
    if (const auto *glass = rhiGlass()) return glass->available();
#endif
    return glSurface_ && glassCompositor_.available();
}

QImage CadViewport::grabFramebuffer() {
#ifdef FORGECAD_HAS_DIRECT_VULKAN
    if (directSurface_) return static_cast<ForgeCad::Gui::ViewportDirectSurface *>(directSurface_)->grabFramebuffer();
#endif
#ifdef FORGECAD_HAS_RHI
    if (rhiSurface_) {
        if (responsiveWork_) return {};
        prepareDisplayFrame();
        return static_cast<ForgeCad::Gui::ViewportRhiWidget *>(rhiSurface_)->grabFramebuffer();
    }
#endif
    return glSurface_ ? glSurface_->grabFramebuffer() : QImage();
}

QOpenGLContext *CadViewport::context() const {
    return glSurface_ ? glSurface_->context() : nullptr;
}

bool CadViewport::isValid() const {
#ifdef FORGECAD_HAS_DIRECT_VULKAN
    if (directSurface_) return static_cast<const ForgeCad::Gui::ViewportDirectSurface *>(directSurface_)->ready();
#endif
#ifdef FORGECAD_HAS_RHI
    if (rhiSurface_) return static_cast<ForgeCad::Gui::ViewportRhiWidget *>(rhiSurface_)->ready();
#endif
    return glSurface_ && glSurface_->isValid();
}

void CadViewport::makeCurrent() {
    if (glSurface_) glSurface_->makeCurrent();
}

void CadViewport::doneCurrent() {
    if (glSurface_) glSurface_->doneCurrent();
}

GLuint CadViewport::defaultFramebufferObject() const {
    return glSurface_ ? glSurface_->defaultFramebufferObject() : 0;
}

QWidget *CadViewport::glPaintDevice() const {
    return glSurface_;
}

void CadViewport::setAntialiasing(int samples) {
#ifdef FORGECAD_HAS_RHI
    if (rhiSurface_ || directSurface_) {
        int selected = 1;
        for (const int count : rhiSampleCounts_)
            if (count <= samples) selected = qMax(selected, count);
#ifdef FORGECAD_HAS_DIRECT_VULKAN
        if (directSurface_) static_cast<ForgeCad::Gui::ViewportDirectSurface *>(directSurface_)->setSampleCount(selected);
        else
#endif
            static_cast<ForgeCad::Gui::ViewportRhiWidget *>(rhiSurface_)->setSampleCount(selected);
    } else
#endif
        sceneRenderer_.setAntialiasing(samples);
    update();
}

int CadViewport::antialiasing() const {
#ifdef FORGECAD_HAS_DIRECT_VULKAN
    if (directSurface_) {
        const int count = static_cast<const ForgeCad::Gui::ViewportDirectSurface *>(directSurface_)->sampleCount();
        return count == 1 ? 0 : count;
    }
#endif
#ifdef FORGECAD_HAS_RHI
    if (rhiSurface_) {
        const int count = static_cast<ForgeCad::Gui::ViewportRhiWidget *>(rhiSurface_)->sampleCount();
        return count == 1 ? 0 : count;
    }
#endif
    return sceneRenderer_.antialiasing();
}

int CadViewport::maxAntialiasing() const {
    int samples = 0;
    for (const int count : rhiSampleCounts_)
        if (count > 1) samples = qMax(samples, count);
    return (rhiSurface_ || directSurface_) ? samples : sceneRenderer_.maxAntialiasing();
}

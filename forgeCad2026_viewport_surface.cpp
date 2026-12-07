#include "forgeCad2026_viewport_internal.h"
#include "cad_render_material_preview.h"
#include "cad_path_trace_dialog.h"

#include <QKeySequence>
#include <QSettings>
#include <algorithm>

#include <QMenu>

#include <QOpenGLTimerQuery>

#ifdef FORGECAD_HAS_BGFX
#include "cad_bgfx_glass.h"
#include "cad_bgfx_startup.h"
#include "cad_bgfx_viewport.h"
#include "cad_path_trace_oidn.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QScopeGuard>
#include <QPointer>
#include <QScreen>
#include <QVBoxLayout>
#endif

#ifdef FORGECAD_HAS_RHI
#include "cad_document_tabs.h"
#include "forgeCad2026_viewport_rhi.h"
#ifdef FORGECAD_HAS_DIRECT_VULKAN
#include "forgeCad2026_viewport_direct.h"
#endif
#endif

void ForgeCad::Gui::installMaterialPreviewAction(QMenu *menu, CadViewport *viewport) {
#ifdef FORGECAD_HAS_BGFX
    BgfxViewport *surface = nullptr;
    for (auto *child : viewport->children()) {
        if (auto *bgfx = dynamic_cast<BgfxViewport *>(child)) {
            surface = bgfx;
            break;
        }
    }
    auto *renderMenu = installCadRenderActions(menu, viewport, surface ? validateRenderImage : nullptr);
#else
    auto *renderMenu = installCadRenderActions(menu, viewport, nullptr);
#endif
    PathTraceStep trace;
    bool oidnAvailable = false;
    bool oidnMetalAvailable = false;
#ifdef FORGECAD_HAS_BGFX
    if (surface) {
        auto *raster = renderMenu->findChild<QAction *>(QStringLiteral("bgfxCadRenderAction"));
        if (raster) {
            surface->setRenderModeFallback([action = QPointer<QAction>(raster)] {
                if (!action || !action->isChecked()) return false;
                action->setChecked(false);
                return true;
            });
            auto *preview = new QAction(QStringLiteral("Anteprima path tracing"), renderMenu);
            preview->setObjectName(QStringLiteral("bgfxPathTracePreviewAction"));
            preview->setCheckable(true);
            preview->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_R));
            preview->setShortcutContext(Qt::WidgetWithChildrenShortcut);
            preview->setStatusTip(QStringLiteral("Calcola campioni progressivi quando la vista è ferma"));
            viewport->addAction(preview);
            const auto actions = renderMenu->actions();
            renderMenu->insertAction(actions.value(actions.indexOf(raster) + 1), preview);
            QObject::connect(preview, &QAction::toggled, viewport, [surface, viewport, raster](bool enabled) {
                int bounces = 0;
                if (enabled) {
                    raster->setChecked(true);
                    viewport->setFocus(Qt::ShortcutFocusReason);
                    const QSettings preferences;
                    const PathTraceSettings defaults;
                    bounces = std::clamp(preferences.value(QStringLiteral("interface/finalRender/pathTraceBounces"),
                                                           defaults.bounces).toInt(), 1, 16);
                }
                surface->setPathTracePreview(bounces);
                viewport->update();
            });
            QObject::connect(raster, &QAction::toggled, preview, [preview](bool enabled) {
                if (!enabled) preview->setChecked(false);
            });
        }
        oidnAvailable = pathTraceOidnAvailable(PathTraceDenoiser::Oidn);
        oidnMetalAvailable = effectiveRendererRequest() == "bgfx-metal"
            && pathTraceOidnAvailable(PathTraceDenoiser::OidnMetal);
        trace = [surface, viewport](const PathTraceSettings *settings, bool cancel) {
            if (!settings) return surface->advancePathTrace(nullptr, cancel);
            viewport->initializeRenderLighting();
            if (surface->pathPreviewState().bounces && surface->pathPreviewState().bounces != settings->bounces)
                surface->setPathTracePreview(settings->bounces);
            const auto previous = viewport->property("bgfxPathTraceScene");
            viewport->setProperty("bgfxPathTraceScene", true);
            const auto restore = qScopeGuard([&] { viewport->setProperty("bgfxPathTraceScene", previous); });
            return surface->advancePathTrace(settings, cancel);
        };
    }
#endif
    renderMenu->addSeparator();
    installPathTraceAction(renderMenu, viewport, std::move(trace), oidnAvailable, oidnMetalAvailable);
    auto *action = renderMenu->addAction(QStringLiteral("Prova rendering materiali…"));
    action->setObjectName(QStringLiteral("bgfxMaterialPreviewAction"));
#ifdef FORGECAD_HAS_BGFX
    if (surface) {
        QObject::connect(action, &QAction::triggered, viewport, [surface, viewport] {
            QDialog dialog(viewport->window());
            dialog.setObjectName(QStringLiteral("bgfxMaterialPreviewDialog"));
            dialog.setWindowTitle(QStringLiteral("Prova rendering materiali"));
            auto *layout = new QVBoxLayout(&dialog);
            auto *preview = new QLabel(&dialog);
            preview->setObjectName(QStringLiteral("bgfxMaterialPreviewImage"));
            preview->setAlignment(Qt::AlignCenter);
            layout->addWidget(preview);
            auto *captions = new QHBoxLayout;
            const auto caption = [&](const QString &text) {
                auto *label = new QLabel(text, &dialog);
                label->setAlignment(Qt::AlignCenter);
                captions->addWidget(label, 1);
            };
            caption(QStringLiteral("Acciaio lucidato · rugosità 0,10"));
            caption(QStringLiteral("Alluminio satinato · rugosità 0,38"));
            layout->addLayout(captions);
            auto *reflections = new QCheckBox(QStringLiteral("Riflessi dell’ambiente"), &dialog);
            auto *shadows = new QCheckBox(QStringLiteral("Ombre sul pavimento"), &dialog);
            reflections->setObjectName(QStringLiteral("bgfxMaterialReflections"));
            shadows->setObjectName(QStringLiteral("bgfxMaterialShadows"));
            reflections->setChecked(true);
            shadows->setChecked(true);
            auto *controls = new QHBoxLayout;
            controls->addWidget(reflections);
            controls->addWidget(shadows);
            controls->addStretch(1);
            auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
            QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
            controls->addWidget(buttons);
            layout->addLayout(controls);

            // Acquisisci tutti i confronti nello stesso viewport prima di
            // aprire il dialogo, che può cambiare schermo o geometria.
            const QSize available = viewport->screen()->availableGeometry().size();
            const QSize limit(qRound(available.width() * .86), qRound(available.height() * .74));
            std::array<QPixmap, 4> frames;
            for (int index = 3; index >= 0; --index) {
                QImage image = surface->captureMaterialPreview({bool(index & 2), bool(index & 1)});
                if (image.isNull()) continue;
                image.setDevicePixelRatio(1);
                if (image.width() > limit.width() || image.height() > limit.height())
                    image = image.scaled(limit, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                frames[size_t(index)] = QPixmap::fromImage(image);
            }
            viewport->update();
            const auto showFrame = [&] {
                const size_t index = 2 * size_t(reflections->isChecked()) + size_t(shadows->isChecked());
                if (frames[index].isNull()) {
                    preview->setPixmap({});
                    preview->setText(QStringLiteral("Impossibile acquisire la prova di rendering bgfx."));
                    return;
                }
                preview->setPixmap(frames[index]);
            };
            QObject::connect(reflections, &QCheckBox::toggled, &dialog, showFrame);
            QObject::connect(shadows, &QCheckBox::toggled, &dialog, showFrame);
            showFrame();
            dialog.exec();
        });
        return;
    }
#endif
    action->setEnabled(false);
    action->setToolTip(QStringLiteral("Disponibile con un renderer bgfx attivo"));
}

class CadViewport::OpenGLSurface final : public QOpenGLWidget {
public:
    explicit OpenGLSurface(CadViewport *viewport) : QOpenGLWidget(viewport), viewport_(viewport) {}

protected:
    void initializeGL() override {
        viewport_->initializeGL();
        timerCleanup_ = connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, [this] { clearTimer(); },
                Qt::DirectConnection);
    }

    void paintGL() override {
        ForgeCad::RenderMeasurement frame(&viewport_->renderMetrics_);
        bool timing = false;
        if (frame.active() && ForgeCad::RenderMetrics::gpuTimingRequested()) {
            if (!timer_ && !timerTried_) {
                timerTried_ = true;
                timer_ = std::make_unique<QOpenGLTimerQuery>();
                if (!timer_->create()) timer_.reset();
            }
            if (timer_ && timerPending_ && timer_->isResultAvailable()) {
                if (timerValid_) frame.sample().gpuCompletedUs = timer_->waitForResult() / 1000;
                timerPending_ = false;
            }
            timing = timer_ && !timerPending_;
            if (timing) timer_->begin();
        }
        const auto before = viewport_->renderedFrameSerial_;
        viewport_->paintGL();
        if (timing) {
            if (QOpenGLContext::currentContext() != context()) makeCurrent();
            timer_->end();
            timerValid_ = before != viewport_->renderedFrameSerial_;
            timerPending_ = true;
        }
        if (before != viewport_->renderedFrameSerial_) frame.complete();
    }

public:
    ~OpenGLSurface() override {
        disconnect(timerCleanup_);
        clearTimer();
    }

private:
    void clearTimer() {
        if (timer_) {
            makeCurrent();
            timer_.reset();
            doneCurrent();
        }
        timerPending_ = timerTried_ = false;
    }

    CadViewport *viewport_;
    QMetaObject::Connection timerCleanup_;
    std::unique_ptr<QOpenGLTimerQuery> timer_;
    bool timerPending_ = false, timerTried_ = false, timerValid_ = false;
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
#ifdef FORGECAD_HAS_BGFX
    const auto request = ForgeCad::Gui::effectiveRendererRequest();
#else
    const auto request = qgetenv("FORGECAD_RENDERER").trimmed().toLower();
#endif
    connect(this, &CadViewport::frameSwapped, this, [this] { renderMetrics_.submitted(); });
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
            const bool rendering = renderMaterialsActive();
#ifdef FORGECAD_HAS_BGFX
            if (auto *surface = dynamic_cast<ForgeCad::Gui::BgfxViewport *>(directSurface_)) {
                surface->glass().clipAnnotations(painter, rect());
                const auto &preview = surface->pathPreviewState();
                if (rendering && preview.bounces && (preview.samples || preview.refreshMs >= 0 || !preview.error.isEmpty())) {
                    const QString label = !preview.error.isEmpty() ? preview.error
                        : preview.samples ? QStringLiteral("Path tracing · %1 campioni").arg(preview.samples)
                                          : QStringLiteral("Preparazione anteprima path tracing…");
                    const QRect available = rect().adjusted(16, 16, -16, -16);
                    const QRect measured = painter.boundingRect(available, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, label);
                    painter.save();
                    painter.fillRect(measured.adjusted(-6, -3, 6, 3), QColor(15, 23, 33, 210));
                    painter.setPen(Qt::white);
                    painter.drawText(measured, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, label);
                    painter.restore();
                }
            }
#endif
            if (rendering && !property("sceneLightGuideIndex").isValid()
                && !property("renderLightGuideIndex").isValid()) return;
            if (const auto *glass = rhiGlass()) glass->clipAnnotations(painter, rect());
            if (!surfacePoleOverlay_.isEmpty()) visibleSurfacePoles();
            drawViewportAnnotations(painter);
        });
        annotationSurface_->setGeometry(rect());
    };
    QWidget *host = window();
    // Una pagina può nascere come QMainWindow prima di entrare nelle schede.
    if (host->property("documentWorkspace").toBool())
        if (auto *tabs = ForgeCad::documentTabsWindow(this)) host = tabs;
    const auto translucentHost = [host] {
        if (!host->windowHandle() && !host->testAttribute(Qt::WA_TranslucentBackground)) {
            host->setAttribute(Qt::WA_TranslucentBackground);
            host->setAttribute(Qt::WA_NoSystemBackground, false);
        }
        return host->testAttribute(Qt::WA_TranslucentBackground);
    };
#ifdef FORGECAD_HAS_BGFX
    if (request == "bgfx" || request == "bgfx-vulkan" || request == "bgfx-metal" || request == "bgfx-d3d11") {
        if (request == "bgfx-vulkan" && QGuiApplication::platformName().startsWith(QStringLiteral("wayland")))
            translucentHost();
        auto *surface = ForgeCad::Gui::BgfxViewport::create(request, host, prepare, build, report,
            [this] { emit frameSwapped(); }, renderMetrics_, this, ForgeCad::Gui::automaticVulkanUsesNvidia());
        if (surface) {
            directSurface_ = surface;
            surface->setGeometry(rect());
            createAnnotations();
            connect(this, &CadViewport::frameSwapped, annotationSurface_,
                    [this, previousSamples = 0, previousPending = false, previousError = QString{}]() mutable {
                const auto *bgfx = dynamic_cast<const ForgeCad::Gui::BgfxViewport *>(directSurface_);
                if (!bgfx) return;
                const auto &preview = bgfx->pathPreviewState();
                const bool pending = preview.refreshMs >= 0;
                if (previousSamples == preview.samples && previousPending == pending && previousError == preview.error) return;
                previousSamples = preview.samples;
                previousPending = pending;
                previousError = preview.error;
                annotationSurface_->update();
            });
            return;
        }
    }
#endif
    if (request == "vulkan-direct") {
#ifdef FORGECAD_HAS_DIRECT_VULKAN
        using ForgeCad::Gui::ViewportDirectSurface;
        const auto samples = ViewportDirectSurface::supportedSampleCounts();
        if (!samples.isEmpty() && translucentHost()) {
            rhiSampleCounts_ = samples;
            auto *surface = new ViewportDirectSurface(prepare, build, report, [this] { emit frameSwapped(); }, this, &renderMetrics_);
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
            auto *surface = new ViewportRhiWidget(api, prepare, build, report, this, &renderMetrics_);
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
#ifdef FORGECAD_HAS_BGFX
    if (dynamic_cast<ForgeCad::Gui::BgfxViewport *>(directSurface_)) directSurface_->update();
    else
#endif
    {
#ifdef FORGECAD_HAS_DIRECT_VULKAN
        if (directSurface_) static_cast<ForgeCad::Gui::ViewportDirectSurface *>(directSurface_)->requestFrame();
#endif
    }
    if (annotationSurface_) annotationSurface_->update();
}

ForgeCad::Gui::RhiGlassCompositor *CadViewport::rhiGlass() const {
#ifdef FORGECAD_HAS_BGFX
    if (dynamic_cast<ForgeCad::Gui::BgfxViewport *>(directSurface_)) return nullptr;
#endif
#ifdef FORGECAD_HAS_DIRECT_VULKAN
    if (directSurface_) return &static_cast<ForgeCad::Gui::ViewportDirectSurface *>(directSurface_)->glass();
#endif
#ifdef FORGECAD_HAS_RHI
    if (rhiSurface_) return &static_cast<ForgeCad::Gui::ViewportRhiWidget *>(rhiSurface_)->glass();
#endif
    return nullptr;
}

void CadViewport::setGlassPanel(quintptr id, const QRect &rect, int blur, int radius, bool visible) {
#ifdef FORGECAD_HAS_BGFX
    if (auto *surface = dynamic_cast<ForgeCad::Gui::BgfxViewport *>(directSurface_)) {
        if (surface->glass().setPanel(id, rect, blur, radius, visible)) update();
        return;
    }
#endif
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
#ifdef FORGECAD_HAS_BGFX
    if (auto *surface = dynamic_cast<ForgeCad::Gui::BgfxViewport *>(directSurface_)) {
        if (surface->glass().removePanel(id)) update();
        return;
    }
#endif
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
#ifdef FORGECAD_HAS_BGFX
    if (auto *surface = dynamic_cast<ForgeCad::Gui::BgfxViewport *>(directSurface_))
        return surface->glass().available();
#endif
#ifdef FORGECAD_HAS_RHI
    if (const auto *glass = rhiGlass()) return glass->available();
#endif
    return glSurface_ && glassCompositor_.available();
}

QImage CadViewport::grabFramebuffer() {
#ifdef FORGECAD_HAS_BGFX
    if (auto *surface = dynamic_cast<ForgeCad::Gui::BgfxViewport *>(directSurface_)) {
        if (responsiveWork_) return {};
        return surface->capture();
    }
#endif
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
#ifdef FORGECAD_HAS_BGFX
    if (auto *surface = dynamic_cast<const ForgeCad::Gui::BgfxViewport *>(directSurface_)) return surface->ready();
#endif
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

std::optional<ForgeCad::ViewportMemory> CadViewport::renderMemory() const {
#ifdef FORGECAD_HAS_BGFX
    if (const auto *surface = dynamic_cast<const ForgeCad::Gui::BgfxViewport *>(directSurface_))
        return surface->memoryUsage();
#endif
    return std::nullopt;
}

void CadViewport::setAntialiasing(int samples) {
#ifdef FORGECAD_HAS_BGFX
    if (auto *surface = dynamic_cast<ForgeCad::Gui::BgfxViewport *>(directSurface_)) {
        surface->setSceneSampleCount(samples);
        return;
    }
#endif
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
#ifdef FORGECAD_HAS_BGFX
    if (auto *surface = dynamic_cast<const ForgeCad::Gui::BgfxViewport *>(directSurface_)) {
        const int count = surface->sceneSampleCount();
        return count == 1 ? 0 : count;
    }
#endif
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
#ifdef FORGECAD_HAS_BGFX
    if (auto *surface = dynamic_cast<const ForgeCad::Gui::BgfxViewport *>(directSurface_)) {
        const int count = surface->maxSceneSampleCount();
        return count == 1 ? 0 : count;
    }
#endif
    int samples = 0;
    for (const int count : rhiSampleCounts_)
        if (count > 1) samples = qMax(samples, count);
    return (rhiSurface_ || directSurface_) ? samples : sceneRenderer_.maxAntialiasing();
}

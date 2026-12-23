#include "cad_icons.h"
#include "forgeCad2026_viewport_internal.h"
#include "cad_render_material_preview.h"
#include "cad_path_trace_dialog.h"

#include <QFile>
#include <QFileInfo>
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

#include <QActionGroup>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QScopeGuard>
#include <QPointer>
#include <QScreen>
#include <QVBoxLayout>
#endif

void ForgeCad::Gui::installMeshFallback(CadViewport *viewport, std::function<void()> fallback) {
#ifdef FORGECAD_HAS_BGFX
    for (auto *child : viewport->children()) {
        if (auto *surface = dynamic_cast<BgfxViewport *>(child)) {
            surface->setMeshFallback(std::move(fallback));
            break;
        }
    }
#else
    Q_UNUSED(viewport);
    Q_UNUSED(fallback);
#endif
}

// Nessun accesso esterno nel codec, nelle tavole o nelle aperture solo geometria.
void CadViewport::loadLinkedEnvironment() {
#ifdef FORGECAD_HAS_BGFX
    const auto &path = renderAssets_.environmentLink;
    if (path.isEmpty() || !renderAssets_.environment.isEmpty()) return;
    const QFileInfo info(path);
    if (!info.isAbsolute() || path.startsWith(QStringLiteral("//")) ||
        !(path.endsWith(QStringLiteral(".exr"), Qt::CaseInsensitive) ||
          path.endsWith(QStringLiteral(".hdr"), Qt::CaseInsensitive)) || !info.isFile()) return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return;
    const auto data = file.read(ForgeCad::maxRenderAssetBytes + 1);
    if (ForgeCad::Gui::validateRenderImage(data, true).isEmpty()) renderAssets_.environment = data;
#endif
}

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
            auto *previews = new QActionGroup(renderMenu);
            previews->setExclusionPolicy(QActionGroup::ExclusionPolicy::ExclusiveOptional);
            const auto actions = renderMenu->actions();
            auto *before = actions.value(actions.indexOf(raster) + 1);
            for (const auto mode : {TraceMode::Path, TraceMode::Ray}) {
                const bool classic = mode == TraceMode::Ray;
                auto *preview = new QAction(classic ? QStringLiteral("Anteprima ray tracing")
                                                    : QStringLiteral("Anteprima path tracing"), renderMenu);
                preview->setIcon(ForgeCad::commandIcon(classic ? "renderRay" : "renderPath"));
                preview->setObjectName(classic ? QStringLiteral("bgfxRayTracePreviewAction")
                                               : QStringLiteral("bgfxPathTracePreviewAction"));
                preview->setCheckable(true);
                previews->addAction(preview);
                if (!classic) {
                    preview->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_R));
                    preview->setShortcutContext(Qt::WidgetWithChildrenShortcut);
                }
                preview->setStatusTip(classic ? QStringLiteral("Luce diretta, ombre, riflessi e rifrazione")
                                              : QStringLiteral("Illuminazione globale con rimbalzi diffusi"));
                viewport->addAction(preview);
                renderMenu->insertAction(before, preview);
                QObject::connect(preview, &QAction::toggled, viewport, [surface, viewport, raster, mode](bool enabled) {
                    int bounces = 0, caustics = 0, abbe = 0;
                    if (enabled) {
                        raster->setChecked(true);
                        viewport->setFocus(Qt::ShortcutFocusReason);
                        const QSettings preferences;
                        const PathTraceSettings defaults;
                        bounces = std::clamp(preferences.value(QStringLiteral("interface/finalRender/pathTraceBounces"),
                                                               defaults.bounces).toInt(), 1, 16);
                        caustics = std::clamp(preferences.value(QStringLiteral("interface/finalRender/pathTraceCaustics"),
                                                               defaults.caustics).toInt(), 0, PathTraceSettings::maxCaustics);
                        abbe = std::clamp(preferences.value(QStringLiteral("interface/finalRender/pathTraceAbbe"),
                                                           defaults.abbe).toInt(), 0, PathTraceSettings::maxAbbe);
                    }
                    surface->setPathTracePreview(bounces, mode, caustics, abbe);
                    viewport->update();
                });
                QObject::connect(raster, &QAction::toggled, preview, [preview](bool enabled) {
                    if (!enabled) preview->setChecked(false);
                });
            }
        }
        oidnAvailable = pathTraceOidnAvailable(PathTraceDenoiser::Oidn);
        oidnMetalAvailable = effectiveRendererRequest() == "bgfx-metal"
            && pathTraceOidnAvailable(PathTraceDenoiser::OidnMetal);
        trace = [surface, viewport](const PathTraceSettings *settings, bool cancel) {
            if (!settings) return surface->advancePathTrace(nullptr, cancel);
            viewport->initializeRenderLighting();
            const auto &preview = surface->pathPreviewState();
            if (preview.bounces && (preview.bounces != settings->bounces || preview.caustics != settings->caustics
                                    || preview.abbe != settings->abbe))
                surface->setPathTracePreview(settings->bounces, preview.mode, settings->caustics, settings->abbe);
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
    action->setIcon(ForgeCad::commandIcon("renderTest"));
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

#ifdef FORGECAD_HAS_BGFX
namespace {
// Il gradiente è fisso nello spazio dello schermo. Mantieni una sola
// immagine per vista finché dura la navigazione piana.
struct SketchBackground {
    QImage image;
    QLinearGradient fill;

    void paint(QPainter &painter, QSize size, const BackgroundSettings &background) {
        const QRect bounds(QPoint(), size);
        const QPointF center = QRectF(bounds).center();
        const double angle = qDegreesToRadians(double(background.angle));
        const QPointF direction(std::cos(angle), -std::sin(angle));
        const auto offset = direction * (std::abs(direction.x()) * center.x() + std::abs(direction.y()) * center.y());
        QLinearGradient gradient(center - offset, center + offset);
        const auto start = background.startColor;
        const auto end = background.gradient ? background.endColor : start;
        gradient.setColorAt(0, start);
        gradient.setColorAt(1, end);
        gradient.setColorAt(background.position, QColor::fromRgbF((start.redF()+end.redF())*.5,
                            (start.greenF()+end.greenF())*.5, (start.blueF()+end.blueF())*.5));
        const auto dpr = painter.device()->devicePixelRatioF();
        const QSize pixels = size * dpr;
        if (image.size() != pixels || image.devicePixelRatio() != dpr || fill != gradient) {
            image = QImage(pixels, QImage::Format_RGB32);
            if (image.isNull()) {
                painter.fillRect(bounds, gradient);
                return;
            }
            image.setDevicePixelRatio(dpr);
            fill = gradient;
            QPainter raster(&image);
            raster.fillRect(bounds, fill);
        }
        painter.drawImage(QPoint(), image);
    }
};

// Il pan di uno schizzo senza solidi non richiede profondità. Riusa i
// vertici già preparati per bgfx, compresi tratteggi e punti di costruzione.
bool paintPlanarPan(QPainter &painter, const ForgeCad::Gui::ViewportFrame &frame, QSize size) {
    using Pass = ForgeCad::Gui::ViewportFrame::Pass;
    if (frame.renderCadScene || !frame.viewProjection.isAffine()) return false;
    for (size_t i = 0; i < frame.batches.size(); ++i) {
        if (!frame.geometry[i].isEmpty()) return false;
        if (frame.batches[i].isEmpty()) continue;
        switch (Pass(i)) {
        case Pass::Background: case Pass::GuideFaces: case Pass::Guides:
        case Pass::Overlay: case Pass::PickHighlight: case Pass::SketchStrokes: break;
        default: return false;
        }
    }
    const QPointF center(size.width() * .5, size.height() * .5);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const auto project = [&](const QVector3D &point) {
        const auto ndc = frame.viewProjection.map(point);
        return QPointF((1. + ndc.x()) * center.x(), (1. - ndc.y()) * center.y());
    };
    QVector<QLineF> lines;
    for (const Pass pass : {Pass::GuideFaces, Pass::Guides, Pass::Overlay, Pass::PickHighlight, Pass::SketchStrokes}) {
        const auto &vertices = frame.batches[size_t(pass)];
        const bool faces = pass == Pass::GuideFaces || pass == Pass::PickHighlight;
        const int stride = faces ? 3 : 2;
        for (qsizetype i = 0; i + stride <= vertices.size(); i += stride) {
            const auto c = vertices[i].color;
            const QColor color = QColor::fromRgbF(c.x(), c.y(), c.z(), c.w());
            const auto a = project(vertices[i].position), b = project(vertices[i+1].position);
            if (faces) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(color);
                painter.drawConvexPolygon(QPolygonF{a, b, project(vertices[i+2].position)});
            } else {
                painter.setPen(QPen(color, pass == Pass::SketchStrokes ? frame.faceEdgeWidth + 1. : 1.,
                                    Qt::SolidLine, Qt::FlatCap));
                lines.append(QLineF(a, b));
                // Mantieni l'ordine dei tratti anche se colori diversi si sovrappongono.
                while (i + 3 < vertices.size() && vertices[i+2].color == c) {
                    i += 2;
                    lines.append(QLineF(project(vertices[i].position), project(vertices[i+1].position)));
                }
                painter.drawLines(lines);
                lines.clear();
            }
        }
    }
    painter.restore();
    return true;
}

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
#ifdef FORGECAD_HAS_BGFX
    const auto request = ForgeCad::Gui::effectiveRendererRequest();
#else
    const auto request = qgetenv("FORGECAD_RENDERER").trimmed().toLower();
#endif
    connect(this, &CadViewport::frameSwapped, this, [this] { renderMetrics_.submitted(); });
#ifdef FORGECAD_HAS_BGFX
    const auto prepare = [this] { return !responsiveWork_ && prepareDisplayFrame(true); };
    const auto build = [this] { return buildViewportFrame(); };
    const auto report = [this](const QString &description) {
        if (rendererCallback_) rendererCallback_(description);
    };
    const auto createAnnotations = [this] {
        annotationSurface_ = new ViewportAnnotations(this, [this, background = SketchBackground{}](QPainter &painter) mutable {
            if (!painted_ || responsiveWork_) return;
            const bool rendering = renderMaterialsActive();
            if (auto *surface = dynamic_cast<ForgeCad::Gui::BgfxViewport *>(bgfxSurface_)) {
                surface->glass().clipAnnotations(painter, rect());
                const auto &annotations = surface->presentedAnnotations();
                if (annotations && annotations->direct) background.paint(painter, size(), background_);
                else background.image = {};
                if (annotations) {
                    if (annotations->logicalSize.isEmpty()) return;
                    const auto &picture = annotations->drawing;
                    // Come drawImage(rect(), displayed_) durante un resize.
                    painter.scale(double(width()) / annotations->logicalSize.width(),
                                  double(height()) / annotations->logicalSize.height());
                    // QPicture compensa automaticamente i DPI della destinazione.
                    // Qui le coordinate sono già in pixel logici del widget.
                    const auto replay = [&](const QPicture &layer) {
                        painter.save();
                        painter.scale(double(layer.logicalDpiX()) / painter.device()->logicalDpiX(),
                                      double(layer.logicalDpiY()) / painter.device()->logicalDpiY());
                        painter.drawPicture(0, 0, layer);
                        painter.restore();
                    };
                    replay(picture);
                    if (!annotations->markers.batches.isEmpty()) {
                        annotations->markers.paint(painter);
                        replay(annotations->markers.foreground);
                        if (annotations->markers.paintConstraints) {
                            annotations->markers.paintConstraints(painter);
                            replay(annotations->markers.overlay);
                        }
                    }
                    return;
                }
                // Su QWidget la scena CAD e le sue annotazioni hanno la
                // stessa lettura pendente. EGL compone nel paint di Qt.
                if (!rendering && !qobject_cast<QOpenGLWidget *>(bgfxSurface_)) return;
                const auto &preview = surface->pathPreviewState();
                if (rendering && preview.bounces && (preview.samples || preview.refreshMs >= 0 || !preview.error.isEmpty())) {
                    const QString method = preview.mode == ForgeCad::Gui::TraceMode::Ray
                        ? QStringLiteral("Ray tracing") : QStringLiteral("Path tracing");
                    const QString label = !preview.error.isEmpty() ? preview.error
                        : preview.samples ? QStringLiteral("%1 · %2 campioni").arg(method).arg(preview.samples)
                                          : QStringLiteral("%1 · Preparazione anteprima…").arg(method);
                    const QRect available = rect().adjusted(16, 16, -16, -16);
                    const QRect measured = painter.boundingRect(available, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, label);
                    painter.save();
                    painter.fillRect(measured.adjusted(-6, -3, 6, 3), QColor(15, 23, 33, 210));
                    painter.setPen(Qt::white);
                    painter.drawText(measured, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, label);
                    painter.restore();
                }
            }
            if (rendering && !property("sceneLightGuideIndex").isValid()
                && !property("renderLightGuideIndex").isValid()) return;
            if (!surfacePoleOverlay_.isEmpty()) visibleSurfacePoles();
            drawViewportAnnotations(painter);
        });
        annotationSurface_->setGeometry(rect());
    };
    if (request == "bgfx" || request == "bgfx-vulkan" || request == "bgfx-metal" || request == "bgfx-d3d11") {
        auto *surface = ForgeCad::Gui::BgfxViewport::create(request, prepare, build, report,
            [this] { emit frameSwapped(); }, renderMetrics_, this, ForgeCad::Gui::preferNvidiaRenderer());
        if (surface) {
            bgfxSurface_ = surface;
            surface->setGeometry(rect());
            createAnnotations();
            if (auto *bgfx = dynamic_cast<ForgeCad::Gui::BgfxViewport *>(surface)) {
                bgfx->recordAnnotations = [this](const ForgeCad::Gui::ViewportFrame &scene,
                                                  ForgeCad::Gui::BgfxViewport::AnnotationFrame &frame, bool interactive) {
                    // Il contatore progressivo del render resta sul percorso live.
                    if (scene.renderCadScene) return false;
                    if (!surfacePoleOverlay_.isEmpty()) visibleSurfacePoles();
                    QPainter painter(&frame.drawing);
                    painter.setFont(font());
                    const bool direct = sketchMode_ && interactive && (panning_ || wheelZoom_.timer()->isActive())
                        && sketchCameraLocked_ && !sketchViewUnlocked_
                        && extrusions_.isEmpty() && !section_.enabled && preview_.key.isEmpty()
                        && paintPlanarPan(painter, scene, size());
                    drawViewportAnnotations(painter, &frame.markers);
                    return direct;
                };
            }
            connect(this, &CadViewport::frameSwapped, annotationSurface_,
                    [this, previousSamples = 0, previousPending = false, previousError = QString{}]() mutable {
                const auto *bgfx = dynamic_cast<const ForgeCad::Gui::BgfxViewport *>(bgfxSurface_);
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
    if (!request.isEmpty() && request != "opengl" && request != "auto") {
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
    if (bgfxSurface_) bgfxSurface_->setGeometry(rect());
    if (annotationSurface_) annotationSurface_->setGeometry(rect());
    if (camera_.autoFit_ && painted_ && !sketchMode_) fitView(sceneGeometryPoints());
}

void CadViewport::update() {
    if (glSurface_) glSurface_->update();
#ifdef FORGECAD_HAS_BGFX
    if (auto *surface = dynamic_cast<ForgeCad::Gui::BgfxViewport *>(bgfxSurface_)) surface->requestFrame();
#endif
    // Su QWidget il paint del fotogramma pubblicato ridisegna già il
    // fratello trasparente. Evita di ripetere il fotogramma precedente.
    if (annotationSurface_ && (renderMaterialsActive() || qobject_cast<QOpenGLWidget *>(bgfxSurface_)))
        annotationSurface_->update();
}

void CadViewport::setGlassPanel(quintptr id, const QRect &rect, int blur, int radius, bool visible) {
#ifdef FORGECAD_HAS_BGFX
    if (auto *surface = dynamic_cast<ForgeCad::Gui::BgfxViewport *>(bgfxSurface_)) {
        if (surface->glass().setPanel(id, rect, blur, radius, visible)) update();
        return;
    }
#endif
    glassCompositor_.setPanel(id, rect, blur, radius, visible);
    update();
}

void CadViewport::removeGlassPanel(quintptr id) {
#ifdef FORGECAD_HAS_BGFX
    if (auto *surface = dynamic_cast<ForgeCad::Gui::BgfxViewport *>(bgfxSurface_)) {
        if (surface->glass().removePanel(id)) update();
        return;
    }
#endif
    glassCompositor_.removePanel(id);
    update();
}

bool CadViewport::gpuGlassAvailable() const {
#ifdef FORGECAD_HAS_BGFX
    if (auto *surface = dynamic_cast<ForgeCad::Gui::BgfxViewport *>(bgfxSurface_))
        return surface->glass().available();
#endif
    return glSurface_ && glassCompositor_.available();
}

QImage CadViewport::grabFramebuffer() {
#ifdef FORGECAD_HAS_BGFX
    if (auto *surface = dynamic_cast<ForgeCad::Gui::BgfxViewport *>(bgfxSurface_)) {
        if (responsiveWork_) return {};
        return surface->capture();
    }
#endif
    return glSurface_ ? glSurface_->grabFramebuffer() : QImage();
}

QOpenGLContext *CadViewport::context() const {
    return glSurface_ ? glSurface_->context() : nullptr;
}

bool CadViewport::isValid() const {
#ifdef FORGECAD_HAS_BGFX
    if (auto *surface = dynamic_cast<const ForgeCad::Gui::BgfxViewport *>(bgfxSurface_)) return surface->ready();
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
    if (const auto *surface = dynamic_cast<const ForgeCad::Gui::BgfxViewport *>(bgfxSurface_))
        return surface->memoryUsage();
#endif
    return std::nullopt;
}

void CadViewport::setAntialiasing(int samples) {
#ifdef FORGECAD_HAS_BGFX
    if (auto *surface = dynamic_cast<ForgeCad::Gui::BgfxViewport *>(bgfxSurface_)) {
        surface->setSceneSampleCount(samples);
        return;
    }
#endif
    sceneRenderer_.setAntialiasing(samples);
    update();
}

int CadViewport::antialiasing() const {
#ifdef FORGECAD_HAS_BGFX
    if (auto *surface = dynamic_cast<const ForgeCad::Gui::BgfxViewport *>(bgfxSurface_)) {
        const int count = surface->sceneSampleCount();
        return count == 1 ? 0 : count;
    }
#endif
    return sceneRenderer_.antialiasing();
}

int CadViewport::maxAntialiasing() const {
#ifdef FORGECAD_HAS_BGFX
    if (auto *surface = dynamic_cast<const ForgeCad::Gui::BgfxViewport *>(bgfxSurface_)) {
        const int count = surface->maxSceneSampleCount();
        return count == 1 ? 0 : count;
    }
#endif
    return sceneRenderer_.maxAntialiasing();
}

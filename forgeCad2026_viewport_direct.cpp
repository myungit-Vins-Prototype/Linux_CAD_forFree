#include "cad_render_metrics.h"
#include "forgeCad2026_viewport_direct.h"

#include <QApplication>
#include <QPainter>
#include <QPlatformSurfaceEvent>
#include <QScopedValueRollback>
#include <QVulkanInstance>
#include <QWindow>
#include <QtWaylandClient/private/qwaylandsubsurface_p.h>
#include <QtWaylandClient/private/qwaylandwindow_p.h>
#include <private/qvulkandefaultinstance_p.h>
#include <rhi/qrhi.h>
#include <rhi/qrhi_platform.h>

namespace ForgeCad::Gui {
namespace {
struct SceneTarget {
    QSize pixels;
    int samples = 1;
    std::unique_ptr<QRhiTexture> color;
    std::unique_ptr<QRhiRenderBuffer> msaaColor, depth;
    std::unique_ptr<QRhiRenderPassDescriptor> descriptor;
    std::unique_ptr<QRhiTextureRenderTarget> target;

    bool create(QRhi *device, const QSize &size, int sampleCount) {
        pixels = size;
        samples = sampleCount;
        color.reset(device->newTexture(QRhiTexture::RGBA8, size, 1,
            QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
        depth.reset(device->newRenderBuffer(QRhiRenderBuffer::DepthStencil, size, sampleCount));
        if (!color->create() || !depth->create()) return false;
        QRhiColorAttachment attachment(color.get());
        if (sampleCount > 1) {
            msaaColor.reset(device->newRenderBuffer(QRhiRenderBuffer::Color, size, sampleCount));
            if (!msaaColor->create()) return false;
            attachment = QRhiColorAttachment(msaaColor.get());
            attachment.setResolveTexture(color.get());
        }
        target.reset(device->newTextureRenderTarget({attachment, depth.get()}));
        descriptor.reset(target->newCompatibleRenderPassDescriptor());
        target->setRenderPassDescriptor(descriptor.get());
        return target->create();
    }
};
}

class ViewportDirectSurface::RenderWindow final : public QWindow {
public:
    explicit RenderWindow(ViewportDirectSurface &surface, QWindow *host)
        : QWindow(host), surface_(surface) {
        setObjectName(QStringLiteral("forgecadDirectViewport"));
        setSurfaceType(VulkanSurface);
        setFlags(Qt::FramelessWindowHint | Qt::WindowTransparentForInput | Qt::WindowDoesNotAcceptFocus);
        setVulkanInstance(QVulkanDefaultInstance::instance());
    }

    ~RenderWindow() override {
        releaseSurface();
        destroy();
    }

    bool ready() const { return ready_; }
    bool rendering() const { return rendering_; }

    QImage capture() {
        if (rendering_ || !ready_) return {};
        QScopedValueRollback guard(rendering_, true);
        const bool prepared = surface_.prepare_();
        if (!isVisible()) {
            surface_.requestFrame();
            return {};
        }
        if (!prepared || !ready_) return {};
        QRhiCommandBuffer *commands = nullptr;
        if (device_->beginOffscreenFrame(&commands) != QRhi::FrameOpSuccess) return {};
        QRhiReadbackResult result;
        if (drawScene(commands, nullptr)) {
            auto *updates = device_->nextResourceUpdateBatch();
            updates->readBackTexture({scene_->color.get()}, &result);
            commands->resourceUpdate(updates);
        }
        device_->endOffscreenFrame();
        if (result.data.isEmpty()) return {};
        QImage image(reinterpret_cast<const uchar *>(result.data.constData()),
                     result.pixelSize.width(), result.pixelSize.height(), QImage::Format_RGBA8888);
        image.setDevicePixelRatio(devicePixelRatio());
        return image.copy();
    }

protected:
    bool event(QEvent *event) override {
        if (event->type() == QEvent::PlatformSurface
            && static_cast<QPlatformSurfaceEvent *>(event)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
            releaseSurface();
        } else if (event->type() == QEvent::UpdateRequest) {
            render();
            return true;
        }
        return QWindow::event(event);
    }

    void exposeEvent(QExposeEvent *) override {
        if (isExposed()) requestUpdate();
    }

private:
    void releaseSurface() {
        ready_ = false;
        stacked_ = false;
        if (device_) device_->finish();
        surface_.glass_.clearResources();
        renderer_.clearResources();
        scene_.reset();
        swapChain_.reset();
        swapPass_.reset();
        device_.reset();
    }

    bool placeUnderWidgets() {
        if (stacked_) return true;
        auto *platform = static_cast<QtWaylandClient::QWaylandWindow *>(handle());
        auto *sub = platform ? platform->subSurfaceWindow() : nullptr;
        if (!sub || !sub->parent()->wlSurface()) return false;
        sub->place_below(sub->parent()->wlSurface());
        if (sub->isSync()) sub->setDeSync();
        // La posizione e l'ordine della superficie si applicano al commit del padre.
        surface_.window()->update();
        stacked_ = true;
        return true;
    }

    bool ensureSwapChain() {
        if (!device_) {
            QRhiVulkanInitParams params;
            params.inst = vulkanInstance();
            params.window = this;
            const auto flags = RenderMetrics::gpuTimingRequested() ? QRhi::EnableTimestamps : QRhi::Flags{};
            device_.reset(QRhi::create(QRhi::Vulkan, &params, flags));
            if (!device_) return false;
            swapChain_.reset(device_->newSwapChain());
            swapChain_->setWindow(this);
            if (qEnvironmentVariableIntValue("FORGECAD_VULKAN_LOW_LATENCY") == 1)
                swapChain_->setFlags(QRhiSwapChain::NoVSync);
            swapPass_.reset(swapChain_->newCompatibleRenderPassDescriptor());
            swapChain_->setRenderPassDescriptor(swapPass_.get());
            surface_.report_(QStringLiteral("QRhi Vulkan diretto | %1 | sperimentale")
                                 .arg(QString::fromUtf8(device_->driverInfo().deviceName)));
        }
        const QSize pixels = swapChain_->surfacePixelSize();
        return !pixels.isEmpty()
            && (swapChain_->currentPixelSize() == pixels || swapChain_->createOrResize());
    }

    bool drawScene(QRhiCommandBuffer *commands, QRhiRenderTarget *presentation) {
        const auto size = swapChain_->currentPixelSize();
        const int samples = surface_.sampleCount();
        if (!scene_ || scene_->pixels != size || scene_->samples != samples) {
            auto target = std::make_unique<SceneTarget>();
            if (!target->create(device_.get(), size, samples)) return false;
            surface_.glass_.clearResources();
            scene_ = std::move(target);
        }
        return renderer_.render(commands, scene_->target.get(), surface_.build_())
            && surface_.glass_.draw(commands, scene_->color.get(), surface_.size(), presentation);
    }

    void render() {
        if (rendering_ || !isExposed() || !surface_.isVisible()) return;
        QScopedValueRollback guard(rendering_, true);
        RenderMeasurement measurement(surface_.metrics_);
        const bool prepared = surface_.prepare_();
        if (!isVisible()) {
            surface_.requestFrame();
            return;
        }
        if (!prepared) return;
        if (!placeUnderWidgets() || !ensureSwapChain()) {
            reportFailure();
            return;
        }
        const auto acquireStart = measurement.active() ? RenderMetrics::Clock::now() : RenderMetrics::Clock::time_point{};
        auto status = device_->beginFrame(swapChain_.get());
        if (status == QRhi::FrameOpSwapChainOutOfDate && swapChain_->createOrResize())
            status = device_->beginFrame(swapChain_.get());
        if (status != QRhi::FrameOpSuccess) {
            reportFailure();
            return;
        }

        auto *commands = swapChain_->currentFrameCommandBuffer();
        if (measurement.active()) {
            measurement.sample().acquireUs = std::chrono::duration_cast<std::chrono::microseconds>(
                RenderMetrics::Clock::now() - acquireStart).count();
            if (const auto seconds = commands->lastCompletedGpuTime(); seconds > 0)
                measurement.sample().gpuCompletedUs = std::int64_t(seconds * 1e6);
        }
        const bool drew = drawScene(commands, swapChain_->currentFrameRenderTarget());
        const auto submitStart = measurement.active() ? RenderMetrics::Clock::now() : RenderMetrics::Clock::time_point{};
        const auto submitted = device_->endFrame(swapChain_.get(), drew ? QRhi::EndFrameFlags{} : QRhi::SkipPresent);
        if (measurement.active())
            measurement.sample().submitCallUs = std::chrono::duration_cast<std::chrono::microseconds>(
                RenderMetrics::Clock::now() - submitStart).count();
        ready_ = drew && submitted == QRhi::FrameOpSuccess;
        if (!ready_) {
            reportFailure();
            return;
        }
        if (!surface_.transparent_) {
            surface_.transparent_ = true;
            surface_.update();
        }
        measurement.complete();
        surface_.submitted_();
    }

    void reportFailure() {
        if (reportedFailure_) return;
        reportedFailure_ = true;
        const QString message = QStringLiteral("Vulkan diretto non disponibile. Riavviare ForgeCAD con FORGECAD_RENDERER=vulkan.");
        qWarning().noquote() << message;
        surface_.report_(message);
    }

    ViewportDirectSurface &surface_;
    std::unique_ptr<QRhi> device_;
    std::unique_ptr<QRhiRenderPassDescriptor> swapPass_;
    std::unique_ptr<QRhiSwapChain> swapChain_;
    std::unique_ptr<SceneTarget> scene_;
    ViewportRhiRenderer renderer_;
    bool rendering_ = false;
    bool ready_ = false;
    bool stacked_ = false;
    bool reportedFailure_ = false;
};

QList<int> ViewportDirectSurface::supportedSampleCounts() {
    if (!QGuiApplication::platformName().startsWith(QStringLiteral("wayland"))) return {};
    static const auto samples = [] {
        QRhiVulkanInitParams params;
        params.inst = QVulkanDefaultInstance::instance();
        if (!params.inst) return QList<int>{};
        std::unique_ptr<QRhi> device(QRhi::create(QRhi::Vulkan, &params));
        return device ? device->supportedSampleCounts() : QList<int>{};
    }();
    return samples;
}

ViewportDirectSurface::ViewportDirectSurface(ViewportRhiWidget::PrepareFrame prepare,
                                             ViewportRhiWidget::BuildFrame build,
                                             ViewportRhiWidget::ReportDevice report, Submitted submitted,
                                             QWidget *parent, RenderMetrics *metrics)
    : QWidget(parent), prepare_(std::move(prepare)), build_(std::move(build)),
      report_(std::move(report)), submitted_(std::move(submitted)), metrics_(metrics) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
}

ViewportDirectSurface::~ViewportDirectSurface() { delete renderWindow_.data(); }

void ViewportDirectSurface::requestFrame() {
    if (!syncQueued_) {
        syncQueued_ = true;
        QMetaObject::invokeMethod(this, [this] {
            syncQueued_ = false;
            syncWindow();
            if (renderWindow_ && isVisible()) renderWindow_->requestUpdate();
        }, Qt::QueuedConnection);
    }
}

void ViewportDirectSurface::syncWindow() {
    if (renderWindow_ && renderWindow_->rendering()) return;
    // Wayland ricrea il ruolo di sottosuperficie dopo hide(). Serve una
    // finestra nuova per ricevere di nuovo il primo evento di esposizione.
    if (renderWindow_ && !renderWindow_->isVisible()) delete renderWindow_.data();
    if (!isVisible()) return;
    auto *host = window();
    if (!host->windowHandle()) return;
    if (host_ != host) {
        if (host_) host_->removeEventFilter(this);
        host_ = host;
        host_->installEventFilter(this);
        delete renderWindow_.data();
    }
    if (!renderWindow_) {
        transparent_ = false;
        renderWindow_ = new RenderWindow(*this, host_->windowHandle());
    }
    const QRect geometry(mapTo(host_, QPoint()), size());
    if (renderWindow_->geometry() != geometry) renderWindow_->setGeometry(geometry);
    if (!renderWindow_->isVisible()) renderWindow_->show();
}

void ViewportDirectSurface::setSampleCount(int samples) {
    if (samples_ == samples) return;
    samples_ = samples;
    requestFrame();
}

bool ViewportDirectSurface::ready() const { return renderWindow_ && renderWindow_->ready(); }
QImage ViewportDirectSurface::grabFramebuffer() { return renderWindow_ ? renderWindow_->capture() : QImage(); }

bool ViewportDirectSurface::event(QEvent *event) {
    const bool result = QWidget::event(event);
    switch (event->type()) {
    case QEvent::Show:
    case QEvent::Resize:
    case QEvent::Move:
    case QEvent::ParentChange:
        requestFrame();
        break;
    case QEvent::Hide:
        if (renderWindow_) {
            renderWindow_->hide();
            requestFrame();
        }
        transparent_ = false;
        break;
    default:
        break;
    }
    return result;
}

bool ViewportDirectSurface::eventFilter(QObject *watched, QEvent *event) {
    if (watched == host_ && (event->type() == QEvent::Resize || event->type() == QEvent::WindowStateChange))
        requestFrame();
    return QWidget::eventFilter(watched, event);
}

void ViewportDirectSurface::paintEvent(QPaintEvent *) {
    // Solo questo widget apre il foro nel backing store. Il ribbon, le
    // annotazioni e i pannelli disegnano normalmente sopra il foro.
    QPainter painter(this);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(rect(), transparent_ ? QColor(Qt::transparent) : QColor(9, 17, 27));
}

} // namespace ForgeCad::Gui

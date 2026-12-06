#include "cad_bgfx_glass.h"
#include "cad_render_metrics.h"

#include <QFile>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>
#include <QVector4D>
#include <QtMath>

#include <bgfx/bgfx.h>

#include <array>

namespace ForgeCad::Gui {

bgfx::ShaderHandle loadBgfxShader(const char *name) {
    const char *suffix = ".bin";
    switch (bgfx::getRendererType()) {
    case bgfx::RendererType::Vulkan: suffix = ".spirv.bin"; break;
    case bgfx::RendererType::Metal: suffix = ".metal.bin"; break;
    case bgfx::RendererType::Direct3D11: suffix = ".s_5_0.bin"; break;
    default: break;
    }
    QFile file(QStringLiteral(":/forgecad/bgfx/") + QString::fromLatin1(name) + QString::fromLatin1(suffix));
    if (!file.open(QIODevice::ReadOnly)) return BGFX_INVALID_HANDLE;
    const auto bytes = file.readAll();
    if (bytes.isEmpty()) return BGFX_INVALID_HANDLE;
    return bgfx::createShader(bgfx::copy(bytes.constData(), std::uint32_t(bytes.size())));
}

namespace {
constexpr bgfx::ViewId horizontalView = bgfxSceneView + 1;
constexpr bgfx::ViewId verticalView = bgfxSceneView + 2;
constexpr bgfx::ViewId presentationView = bgfxSceneView + 3;
constexpr auto colorFormat = bgfx::TextureFormat::RGBA8;
bgfx::TextureFormat::Enum depthFormat() {
    return bgfx::getRendererType() == bgfx::RendererType::Metal
        ? bgfx::TextureFormat::D32FS8 : bgfx::TextureFormat::D24S8;
}
constexpr auto samplerFlags = BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP;

struct SampleMode {
    std::uint64_t flags;
    std::uint32_t capability;
};

SampleMode sampleMode(int samples) {
    switch (samples) {
    case 8: return {BGFX_TEXTURE_RT_MSAA_X8, BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER_MSAA_X8};
    case 4: return {BGFX_TEXTURE_RT_MSAA_X4, BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER_MSAA_X4};
    case 2: return {BGFX_TEXTURE_RT_MSAA_X2, BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER_MSAA_X2};
    default: return {BGFX_TEXTURE_RT, BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER};
    }
}

template <typename Handle>
void release(Handle &handle) {
    if (bgfx::isValid(handle)) bgfx::destroy(handle);
    handle = BGFX_INVALID_HANDLE;
}

QRect pixelArea(const QRect &rect, const QSize &logical, const QSize &pixels) {
    const auto sx = qreal(pixels.width()) / logical.width();
    const auto sy = qreal(pixels.height()) / logical.height();
    return QRect(QPoint(qFloor(rect.x() * sx), qFloor(rect.y() * sy)),
                 QPoint(qCeil((rect.right() + 1) * sx) - 1, qCeil((rect.bottom() + 1) * sy) - 1));
}
} // namespace

struct BgfxGlassCompositor::Resources {
    ~Resources() {
        release(scene);
        for (auto &target : work) release(target);
        release(triangle);
        release(program);
        release(sampler);
        release(parameters);
        release(panelRect);
    }

    bool initialize() {
        auto vertex = loadBgfxShader("bgfx_glass.vert");
        auto fragment = loadBgfxShader("bgfx_glass.frag");
        if (!bgfx::isValid(vertex) || !bgfx::isValid(fragment)) {
            release(vertex);
            release(fragment);
            return false;
        }
        program = bgfx::createProgram(vertex, fragment, true);
        sampler = bgfx::createUniform("s_forgeGlass", bgfx::UniformType::Sampler);
        parameters = bgfx::createUniform("u_forgeGlassParams", bgfx::UniformType::Vec4);
        panelRect = bgfx::createUniform("u_forgeGlassRect", bgfx::UniformType::Vec4);

        bgfx::VertexLayout layout;
        layout.begin().add(bgfx::Attrib::Position, 2, bgfx::AttribType::Float).end();
        const float corners[]{0, 0, 2, 0, 0, 2};
        triangle = bgfx::createVertexBuffer(bgfx::copy(corners, sizeof(corners)), layout);
        bgfx::setViewName(horizontalView, "Glass horizontal");
        bgfx::setViewName(verticalView, "Glass vertical");
        bgfx::setViewName(presentationView, "Glass composition");
        framebufferUp = bgfx::getCaps()->originBottomLeft ? 1.0f : 0.0f;
        return bgfx::isValid(triangle) && bgfx::isValid(program) && bgfx::isValid(sampler)
            && bgfx::isValid(parameters) && bgfx::isValid(panelRect);
    }

    bool setScene(const QSize &size, int sampleCount) {
        if (bgfx::isValid(scene) && pixels == size && samples == sampleCount) return true;
        const auto mode = sampleMode(sampleCount);
        const auto *caps = bgfx::getCaps();
        if (size.width() > int(caps->limits.maxTextureSize) || size.height() > int(caps->limits.maxTextureSize)
            || !(caps->formats[colorFormat] & mode.capability) || !(caps->formats[depthFormat()] & mode.capability))
            return false;

        release(scene);
        auto color = bgfx::createTexture2D(std::uint16_t(size.width()), std::uint16_t(size.height()),
            false, 1, colorFormat, mode.flags | samplerFlags);
        auto depth = bgfx::createTexture2D(std::uint16_t(size.width()), std::uint16_t(size.height()),
            false, 1, depthFormat(), mode.flags | BGFX_TEXTURE_RT_WRITE_ONLY);
        if (bgfx::isValid(color) && bgfx::isValid(depth)) {
            bgfx::Attachment attachments[2];
            attachments[0].init(color, bgfx::Access::Write, 0, 1, 0, BGFX_ATTACHMENT_NONE);
            attachments[1].init(depth, bgfx::Access::Write, 0, 1, 0, BGFX_ATTACHMENT_NONE);
            if (bgfx::isFrameBufferValid(2, attachments))
                scene = bgfx::createFrameBuffer(2, attachments);
        }
        // Il framebuffer acquisisce un riferimento solo se creato.
        release(color);
        release(depth);
        if (!bgfx::isValid(scene)) return false;
        pixels = size;
        samples = sampleCount;
        return true;
    }

    bool setWorkSize(const QSize &size) {
        if (size == workSize) return true;
        for (auto &target : work) {
            release(target);
            target = bgfx::createFrameBuffer(std::uint16_t(size.width()), std::uint16_t(size.height()), colorFormat, samplerFlags);
            if (!bgfx::isValid(target)) return false;
        }
        workSize = size;
        return true;
    }

    void setPass(bgfx::ViewId view, bgfx::FrameBufferHandle target, const QSize &size) {
        bgfx::setViewFrameBuffer(view, target);
        bgfx::setViewRect(view, 0, 0, std::uint16_t(size.width()), std::uint16_t(size.height()));
        bgfx::setViewMode(view, bgfx::ViewMode::Sequential);
        bgfx::setViewClear(view, BGFX_CLEAR_NONE);
    }

    void draw(bgfx::ViewId view, bgfx::TextureHandle source, const QRect &scissor, const QVector4D &options,
              const QVector4D &rect = {}, bool blend = false) {
        if (scissor.isEmpty()) return;
        bgfx::setScissor(std::uint16_t(scissor.x()), std::uint16_t(scissor.y()),
                         std::uint16_t(scissor.width()), std::uint16_t(scissor.height()));
        bgfx::setUniform(parameters, &options);
        bgfx::setUniform(panelRect, &rect);
        bgfx::setTexture(0, sampler, source);
        bgfx::setVertexBuffer(0, triangle);
        constexpr auto write = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A;
        constexpr auto alpha = BGFX_STATE_BLEND_FUNC_SEPARATE(
            BGFX_STATE_BLEND_SRC_ALPHA, BGFX_STATE_BLEND_INV_SRC_ALPHA, BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_INV_SRC_ALPHA);
        bgfx::setState(blend ? write | alpha : write);
        bgfx::submit(view, program);
        if (auto *counts = RenderMeasurement::counters()) ++counts->drawCalls;
    }

    bgfx::FrameBufferHandle scene = BGFX_INVALID_HANDLE;
    std::array<bgfx::FrameBufferHandle, 2> work{{BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE}};
    bgfx::VertexBufferHandle triangle = BGFX_INVALID_HANDLE;
    bgfx::ProgramHandle program = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle sampler = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle parameters = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle panelRect = BGFX_INVALID_HANDLE;
    QSize pixels, workSize;
    int samples = 1;
    float framebufferUp = 0;
};

BgfxGlassCompositor::BgfxGlassCompositor() = default;
BgfxGlassCompositor::~BgfxGlassCompositor() = default;

int BgfxGlassCompositor::supportedSampleCount(int requested) {
    const auto *caps = bgfx::getCaps();
    for (const int samples : {8, 4, 2, 1}) {
        const auto capability = sampleMode(samples).capability;
        if (samples <= qMax(requested, 1) && (caps->formats[colorFormat] & capability)
            && (caps->formats[depthFormat()] & capability)) return samples;
    }
    return 0;
}

bool BgfxGlassCompositor::setPanel(quintptr id, const QRect &rect, int blur, int radius, bool visible) {
    if (!visible || blur <= 0 || rect.isEmpty()) return removePanel(id);
    const auto it = panels_.constFind(id);
    if (it != panels_.cend() && it->rect == rect && it->blur == blur && it->radius == radius) return false;
    panels_.insert(id, {rect, blur, radius});
    return true;
}

bool BgfxGlassCompositor::removePanel(quintptr id) {
    return panels_.remove(id);
}

void BgfxGlassCompositor::clipAnnotations(QPainter &painter, const QRect &bounds) const {
    if (!available() || panels_.isEmpty()) return;
    QPainterPath visible;
    visible.addRect(bounds);
    for (const auto &panel : panels_) {
        QPainterPath covered;
        covered.addRoundedRect(QRectF(panel.rect), panel.radius, panel.radius);
        visible = visible.subtracted(covered);
    }
    painter.setClipPath(visible, Qt::IntersectClip);
}

bool BgfxGlassCompositor::beginScene(const QSize &pixels, const QSize &logicalSize, int samples,
                                     std::uint16_t targetIndex, bool includePanels) {
    blur_ = 0;
    targetIndex_ = targetIndex;
    if (pixels.isEmpty() || logicalSize.isEmpty() || !bgfx::isValid(bgfx::FrameBufferHandle{targetIndex}))
        return false;
    const QRect bounds(QPoint(), logicalSize);
    if (includePanels && available()) {
        for (const auto &panel : panels_)
            if (panel.rect.intersects(bounds)) blur_ = qMax(blur_, panel.blur);
    }
    if (!resources_) {
        auto resources = std::make_unique<Resources>();
        if (resources->initialize()) resources_ = std::move(resources);
    }
    bool ready = resources_ && resources_->setScene(pixels, samples);
    if (ready && blur_ > 0) {
        const auto scale = qMax(qreal(pixels.width()) / logicalSize.width(), qreal(pixels.height()) / logicalSize.height());
        // I campioni restano contigui anche con DPI elevati o sfocature ampie.
        const int reduction = qMax(2, qCeil(blur_ * scale / 6));
        const QSize work(qMax(1, (pixels.width() + reduction - 1) / reduction),
                         qMax(1, (pixels.height() + reduction - 1) / reduction));
        ready = resources_->setWorkSize(work);
    }
    if (!ready) {
        const bgfx::FrameBufferHandle defaultTarget = BGFX_INVALID_HANDLE;
        bgfx::setViewFrameBuffer(bgfxSceneView, defaultTarget);
        resources_.reset();
        failed_ = true;
        return false;
    }
    logicalSize_ = logicalSize;
    bgfx::setViewFrameBuffer(bgfxSceneView, resources_->scene);
    return true;
}

bool BgfxGlassCompositor::compose() {
    const bgfx::FrameBufferHandle target{targetIndex_};
    if (!resources_ || !bgfx::isValid(target)) return false;
    auto &gpu = *resources_;
    const QRect pixelBounds(QPoint(), gpu.pixels);
    const auto scene = bgfx::getTexture(gpu.scene);
    // La vista di presentazione segue i filtri. La copia a pieno schermo
    // precede le maschere nello stesso passaggio, anche se non resta vetro.
    gpu.setPass(presentationView, target, gpu.pixels);
    gpu.draw(presentationView, scene, pixelBounds, {0, 0, -1, gpu.framebufferUp});
    if (blur_ == 0) return true;

    const QRect bounds(QPoint(), logicalSize_);
    const QRect workBounds(QPoint(), gpu.workSize);
    const float stepX = qMax(0.25f / gpu.workSize.width(), blur_ / (6.0f * logicalSize_.width()));
    const float stepY = qMax(0.25f / gpu.workSize.height(), blur_ / (6.0f * logicalSize_.height()));
    const int verticalPadding = qCeil(6 * stepY * gpu.workSize.height()) + 1;

    QRegion vertical, horizontal;
    for (const auto &panel : panels_) {
        const auto rect = panel.rect.intersected(bounds);
        if (rect.isEmpty()) continue;
        // I due texel extra coprono il ricampionamento bilineare finale.
        vertical |= pixelArea(rect, logicalSize_, gpu.workSize).adjusted(-2, -2, 2, 2).intersected(workBounds);
    }
    for (const QRect &rect : vertical)
        horizontal |= rect.adjusted(0, -verticalPadding, 0, verticalPadding).intersected(workBounds);

    const auto horizontalTexture = bgfx::getTexture(gpu.work[0]);
    const auto verticalTexture = bgfx::getTexture(gpu.work[1]);
    gpu.setPass(horizontalView, gpu.work[0], gpu.workSize);
    for (const QRect &rect : horizontal)
        gpu.draw(horizontalView, scene, rect, {stepX, 0, 0, gpu.framebufferUp});
    gpu.setPass(verticalView, gpu.work[1], gpu.workSize);
    for (const QRect &rect : vertical)
        gpu.draw(verticalView, horizontalTexture, rect, {0, stepY, 0, gpu.framebufferUp});

    for (const auto &panel : panels_) {
        const auto rect = panel.rect.intersected(bounds);
        if (rect.isEmpty()) continue;
        const QRectF shape(panel.rect);
        const auto halfWidth = shape.width() / 2;
        const auto halfHeight = shape.height() / 2;
        const float radius = float(qBound(qreal(0), qreal(panel.radius), qMin(halfWidth, halfHeight)));
        const QVector4D shapeParams(float(shape.center().x()), float(shape.center().y()),
                                     float(halfWidth), float(halfHeight));
        gpu.draw(presentationView, verticalTexture, pixelArea(rect, logicalSize_, gpu.pixels),
                 {float(logicalSize_.width()), float(logicalSize_.height()), radius, gpu.framebufferUp},
                 shapeParams, true);
    }
    return true;
}

std::uint64_t BgfxGlassCompositor::sceneTextureBytes() const {
    if (!resources_ || !bgfx::isValid(resources_->scene)) return 0;
    const auto &gpu = *resources_;
    const auto pixels = std::uint64_t(gpu.pixels.width()) * gpu.pixels.height();
    const auto depthBytes = depthFormat() == bgfx::TextureFormat::D32FS8 ? 8u : 4u;
    // L'allegato colore campionabile ha anche un resolve quando MSAA è attivo.
    return pixels * ((4u + depthBytes) * gpu.samples + (gpu.samples > 1 ? 4u : 0u));
}

std::uint64_t BgfxGlassCompositor::blurTextureBytes() const {
    if (!resources_ || resources_->workSize.isEmpty()) return 0;
    const auto &size = resources_->workSize;
    return std::uint64_t(size.width()) * size.height() * 4u * resources_->work.size();
}

void BgfxGlassCompositor::detachOutput() {
    bgfx::resetView(presentationView);
    targetIndex_ = UINT16_MAX;
}

void BgfxGlassCompositor::clearResources() {
    detachOutput();
    resources_.reset();
    blur_ = 0;
    failed_ = false;
}

} // namespace ForgeCad::Gui

#include "cad_render_metrics.h"
#include "forgeCad2026_rhi_glass.h"

#include <QFile>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>
#include <QVector2D>
#include <QVector4D>
#include <QtMath>
#include <rhi/qrhi.h>
#include <array>
#include <cstddef>

namespace ForgeCad::Gui {
namespace {

struct GlassVertex {
    QVector2D uv;
    QVector2D panelOffset;
    QVector2D halfSize;
    float radius;
};

void addQuad(QVector<GlassVertex> &vertices, const QRectF &rect, const QSize &logicalSize, int radius) {
    const auto center = rect.center();
    const QVector2D half(float(rect.width() / 2), float(rect.height() / 2));
    const auto r = qMin(float(radius), qMin(half.x(), half.y()));
    const QPointF corners[]{rect.topLeft(), rect.topRight(), rect.bottomRight(), rect.bottomLeft()};
    for (const int index : {0, 1, 2, 0, 2, 3}) {
        const auto point = corners[index];
        vertices.append({{float(point.x() / logicalSize.width()), float(point.y() / logicalSize.height())},
                         QVector2D(point - center), half, r});
    }
}

QShader glassShader(const QString &name) {
    QFile file(QStringLiteral(":/forgecad/shaders/") + name);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QShader::fromSerialized(file.readAll());
}

} // namespace

struct RhiGlassCompositor::Resources {
    struct Pass {
        std::unique_ptr<QRhiRenderPassDescriptor> descriptor;
        std::unique_ptr<QRhiTextureRenderTarget> target;
        std::unique_ptr<QRhiBuffer> uniforms;
        std::unique_ptr<QRhiShaderResourceBindings> bindings;
    };
    QRhiTexture *scene = nullptr;
    bool presents = false;
    QSize pixels, workSize;
    std::array<std::unique_ptr<QRhiTexture>, 2> work;
    std::unique_ptr<QRhiSampler> sampler;
    std::unique_ptr<QRhiBuffer> vertices;
    std::array<Pass, 3> passes;
    std::unique_ptr<QRhiShaderResourceBindings> sceneBindings;
    std::array<std::unique_ptr<QRhiGraphicsPipeline>, 2> pipelines;

    bool create(QRhiTexture *output, QRhiRenderTarget *presentation) {
        scene = output;
        presents = presentation != nullptr;
        auto *device = output->rhi();
        pixels = output->pixelSize();
        workSize = {(pixels.width() + 1) / 2, (pixels.height() + 1) / 2};
        const auto vertex = glassShader(QStringLiteral("glass.vert.qsb"));
        const auto fragment = glassShader(QStringLiteral("glass.frag.qsb"));
        if (!vertex.isValid() || !fragment.isValid() || !output->flags().testFlag(QRhiTexture::RenderTarget)) return false;

        for (auto &texture : work) {
            texture.reset(device->newTexture(QRhiTexture::RGBA8, workSize, 1, QRhiTexture::RenderTarget));
            if (!texture->create()) return false;
        }
        sampler.reset(device->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                         QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
        if (!sampler->create()) return false;
        for (size_t i = 0; i < passes.size(); ++i) {
            auto &pass = passes[i];
            auto *destination = i < work.size() ? work[i].get() : output;
            auto *source = i == 0 ? output : work[i - 1].get();
            const auto flags = i == 2 ? QRhiTextureRenderTarget::PreserveColorContents : QRhiTextureRenderTarget::Flags();
            if (i == 2 && presentation) {
                pass.descriptor.reset(presentation->renderPassDescriptor()->newCompatibleRenderPassDescriptor());
            } else {
                pass.target.reset(device->newTextureRenderTarget(QRhiTextureRenderTargetDescription(QRhiColorAttachment(destination)), flags));
                pass.descriptor.reset(pass.target->newCompatibleRenderPassDescriptor());
                pass.target->setRenderPassDescriptor(pass.descriptor.get());
                if (!pass.target->create()) return false;
            }
            pass.uniforms.reset(device->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(QVector4D)));
            if (!pass.uniforms->create()) return false;
            pass.bindings.reset(device->newShaderResourceBindings());
            using Binding = QRhiShaderResourceBinding;
            pass.bindings->setBindings({
                Binding::uniformBuffer(0, Binding::VertexStage | Binding::FragmentStage, pass.uniforms.get()),
                Binding::sampledTexture(1, Binding::FragmentStage, source, sampler.get())
            });
            if (!pass.bindings->create()) return false;
        }

        if (presentation) {
            using Binding = QRhiShaderResourceBinding;
            sceneBindings.reset(device->newShaderResourceBindings());
            sceneBindings->setBindings({
                Binding::uniformBuffer(0, Binding::VertexStage | Binding::FragmentStage, passes[2].uniforms.get()),
                Binding::sampledTexture(1, Binding::FragmentStage, output, sampler.get())
            });
            if (!sceneBindings->create()) return false;
        }

        QRhiVertexInputLayout layout;
        layout.setBindings({{sizeof(GlassVertex)}});
        layout.setAttributes({
            {0, 0, QRhiVertexInputAttribute::Float2, offsetof(GlassVertex, uv)},
            {0, 1, QRhiVertexInputAttribute::Float2, offsetof(GlassVertex, panelOffset)},
            {0, 2, QRhiVertexInputAttribute::Float2, offsetof(GlassVertex, halfSize)},
            {0, 3, QRhiVertexInputAttribute::Float, offsetof(GlassVertex, radius)}
        });
        for (size_t i = 0; i < pipelines.size(); ++i) {
            auto &pipeline = pipelines[i];
            const auto &pass = passes[i == 0 ? 0 : 2];
            pipeline.reset(device->newGraphicsPipeline());
            pipeline->setShaderStages({{QRhiShaderStage::Vertex, vertex}, {QRhiShaderStage::Fragment, fragment}});
            pipeline->setVertexInputLayout(layout);
            pipeline->setShaderResourceBindings(pass.bindings.get());
            pipeline->setRenderPassDescriptor(pass.descriptor.get());
            if (i == 0) pipeline->setFlags(QRhiGraphicsPipeline::UsesScissor);
            else {
                QRhiGraphicsPipeline::TargetBlend blend;
                blend.enable = true;
                blend.srcColor = QRhiGraphicsPipeline::SrcAlpha;
                pipeline->setTargetBlends({blend});
            }
            if (!pipeline->create()) return false;
        }
        return true;
    }
};

RhiGlassCompositor::RhiGlassCompositor() = default;
RhiGlassCompositor::~RhiGlassCompositor() = default;

bool RhiGlassCompositor::setPanel(quintptr id, const QRect &rect, int blur, int radius, bool visible) {
    if (!visible || blur <= 0 || rect.isEmpty()) return removePanel(id);
    const auto it = panels_.constFind(id);
    if (it != panels_.cend() && it->rect == rect && it->blur == blur && it->radius == radius) return false;
    panels_.insert(id, {rect, blur, radius});
    return true;
}

bool RhiGlassCompositor::removePanel(quintptr id) { return panels_.remove(id); }
bool RhiGlassCompositor::available() const { return !failed_; }

void RhiGlassCompositor::clearResources() {
    resources_.reset();
    failed_ = false;
}

void RhiGlassCompositor::clipAnnotations(QPainter &painter, const QRect &bounds) const {
    if (panels_.isEmpty() || failed_) return;
    QPainterPath visible;
    visible.addRect(bounds);
    for (const auto &panel : panels_) {
        QPainterPath covered;
        covered.addRoundedRect(QRectF(panel.rect), panel.radius, panel.radius);
        visible = visible.subtracted(covered);
    }
    painter.setClipPath(visible, Qt::IntersectClip);
}

bool RhiGlassCompositor::draw(QRhiCommandBuffer *commands, QRhiTexture *scene, const QSize &logicalSize,
                              QRhiRenderTarget *presentation) {
    if (panels_.isEmpty() && !presentation) return true;
    if (logicalSize.isEmpty() || !scene || failed_) return false;
    if (!resources_ || resources_->scene != scene || resources_->pixels != scene->pixelSize()
        || resources_->presents != bool(presentation)
        || (presentation && !resources_->passes[2].descriptor->isCompatible(presentation->renderPassDescriptor()))) {
        auto resources = std::make_unique<Resources>();
        if (!resources->create(scene, presentation)) {
            resources_.reset();
            failed_ = true;
            qWarning("ForgeCAD QRhi: composizione GPU dei pannelli non disponibile");
            return false;
        }
        resources_ = std::move(resources);
    }
    auto &gpu = *resources_;
    const QSize work = gpu.workSize;
    const QRect workBounds(QPoint(), work);
    const QRect logicalBounds(QPoint(), logicalSize);
    QVector<GlassVertex> vertices;
    addQuad(vertices, logicalBounds, logicalSize, presentation ? -1 : 0);
    QRegion vertical;
    int blur = 0;
    for (const auto &panel : panels_) {
        const QRect rect = panel.rect.intersected(logicalBounds);
        if (rect.isEmpty()) continue;
        addQuad(vertices, panel.rect, logicalSize, panel.radius);
        blur = qMax(blur, panel.blur);
        const qreal sx = qreal(work.width()) / logicalSize.width();
        const qreal sy = qreal(work.height()) / logicalSize.height();
        const QPoint top(qFloor(rect.x() * sx), qFloor(rect.y() * sy));
        const QPoint end(qCeil((rect.right() + 1) * sx), qCeil((rect.bottom() + 1) * sy));
        // Extra texels for the bilinear sample used in the composition.
        vertical |= QRect(top, end - QPoint(1, 1)).adjusted(-2, -2, 2, 2).intersected(workBounds);
    }
    if (vertical.isEmpty() && !presentation) return true;

    auto *device = commands->rhi();
    const float stepX = qMax(0.25f / work.width(), blur / (6.0f * logicalSize.width()));
    const float stepY = qMax(0.25f / work.height(), blur / (6.0f * logicalSize.height()));
    const int padding = qCeil(6 * stepY * work.height()) + 1;
    QRegion horizontal;
    for (const QRect &rect : vertical) horizontal |= rect.adjusted(0, -padding, 0, padding).intersected(workBounds);
    const bool framebufferUp = device->isYUpInFramebuffer();
    const float ndcY = device->isYUpInNDC() ? 1.0f : -1.0f;
    const QVector4D params[]{{stepX, 0, ndcY, float(framebufferUp)}, {0, stepY, ndcY, float(framebufferUp)},
                              {0, 0, ndcY, float(framebufferUp)}};
    const int bytes = int(vertices.size() * sizeof(GlassVertex));
    auto *counts = RenderMeasurement::counters();
    if (!gpu.vertices || gpu.vertices->size() < bytes) {
        auto buffer = std::unique_ptr<QRhiBuffer>(device->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer, qMax(4096, bytes)));
        if (!buffer->create()) return false;
        if (counts) {
            ++counts->vertexBuffers;
            if (gpu.vertices) ++counts->retiredBuffers;
        }
        gpu.vertices = std::move(buffer);
    }
    auto *updates = device->nextResourceUpdateBatch();
    updates->updateDynamicBuffer(gpu.vertices.get(), 0, bytes, vertices.constData());
    if (counts) counts->dynamicVertexBytes += bytes;
    for (size_t i = 0; i < gpu.passes.size(); ++i)
        updates->updateDynamicBuffer(gpu.passes[i].uniforms.get(), 0, sizeof(QVector4D), &params[i]);

    const size_t firstPass = vertical.isEmpty() ? 2 : 0;
    for (size_t i = firstPass; i < gpu.passes.size(); ++i) {
        auto &pass = gpu.passes[i];
        const bool compose = i == 2;
        auto *renderTarget = compose && presentation ? presentation : pass.target.get();
        const QSize target = renderTarget->pixelSize();
        commands->beginPass(renderTarget, Qt::transparent, {1, 0}, i == firstPass ? updates : nullptr);
        commands->setGraphicsPipeline(gpu.pipelines[compose ? 1 : 0].get());
        commands->setViewport({0, 0, float(target.width()), float(target.height())});
        const QRhiCommandBuffer::VertexInput input(gpu.vertices.get(), 0);
        if (compose && presentation) {
            // Copia la scena e sovrappone il vetro nella stessa passata della swapchain.
            commands->setShaderResources(gpu.sceneBindings.get());
            commands->setVertexInput(0, 1, &input);
            commands->draw(6);
            if (counts) ++counts->drawCalls;
        }
        if (!compose || vertices.size() > 6) {
            commands->setShaderResources(pass.bindings.get());
            commands->setVertexInput(0, 1, &input);
            if (compose) {
                commands->draw(quint32(vertices.size()) - 6, 1, 6);
                if (counts) ++counts->drawCalls;
            } else {
                for (const QRect &rect : i == 0 ? horizontal : vertical) {
                    commands->setScissor({rect.x(), target.height() - rect.bottom() - 1, rect.width(), rect.height()});
                    commands->draw(6);
                    if (counts) ++counts->drawCalls;
                }
            }
        }
        commands->endPass();
    }
    return true;
}

} // namespace ForgeCad::Gui

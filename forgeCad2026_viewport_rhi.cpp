#include "cad_render_metrics.h"
#include "forgeCad2026_viewport_rhi.h"

#include <QFile>
#include <QLoggingCategory>
#include <QScopedValueRollback>
#include <rhi/qrhi.h>
#include <algorithm>
#include <cstddef>
#include <limits>
#include <unordered_map>
#include <utility>

static bool initializeRhiShaderResources() {
    Q_INIT_RESOURCE(forgecad_rhi_shaders);
    return true;
}

namespace ForgeCad::Gui {

using Pass = RhiViewportFrame::Pass;
using Vertex = RhiViewportFrame::Vertex;
constexpr size_t passCount = size_t(Pass::Count);

struct FrameUniforms {
    float viewProjection[16];
    float view[16];
    float clipCorrection[16];
    float clipPlane[4];
};

// Il blocco std140 usa solo vettori float di quattro componenti.
static_assert(sizeof(RhiViewportFrame::Lighting) == 15 * 16);

struct ViewportRhiRenderer::Resources {
    struct CachedGeometry {
        RhiViewportFrame::Geometry source;
        std::unique_ptr<QRhiBuffer> buffer;
        quint32 vertexCount;
        quint64 usedFrame;
    };
    using GeometryCache = std::unordered_map<RhiViewportFrame::GeometryKey, CachedGeometry, RhiViewportFrame::GeometryHash>;
    GeometryCache geometry;
    quint64 frameSerial = 0;
    std::unique_ptr<QRhiBuffer> uniforms;
    std::unique_ptr<QRhiBuffer> lighting;
    std::unique_ptr<QRhiBuffer> vertices;
    std::unique_ptr<QRhiShaderResourceBindings> bindings;
    std::unique_ptr<QRhiRenderPassDescriptor> renderPass;
    std::array<std::unique_ptr<QRhiGraphicsPipeline>, passCount> pipelines;
    int samples = 1;
};

void RhiViewportFrame::line(Pass pass, const QVector3D &first, const QVector3D &second,
                            const QVector4D &color, bool clipped) {
    auto &batch = batches[size_t(pass)];
    batch.append({first, {}, color, float(clipped)});
    batch.append({second, {}, color, float(clipped)});
}

void RhiViewportFrame::sectionCap(const QVector<QVector3D> &corners) {
    auto &batch = batches[size_t(Pass::SectionCap)];
    for (const int index : {0, 1, 2, 0, 2, 3})
        batch.append({corners.at(index), {}, {0.78f, 0.36f, 0.30f, 1.0f}, 0.0f, float(Material::SectionHatch)});
}

QRhiWidget::Api ViewportRhiWidget::requestedApi(const QByteArray &request) {
#ifdef Q_OS_LINUX
    if (request == "auto" || request == "vulkan" || request == "vulkan-direct" || request == "bgfx-vulkan") return Api::Vulkan;
#elif defined(Q_OS_MACOS)
    if (request == "auto" || request == "metal" || request == "bgfx-metal") return Api::Metal;
#elif defined(Q_OS_WIN)
    if (request == "d3d11" || request == "bgfx-d3d11") return Api::Direct3D11;
#endif
    return Api::OpenGL;
}

QString ViewportRhiWidget::apiName(Api api) {
    if (api == Api::Vulkan) return QStringLiteral("Vulkan");
    if (api == Api::Metal) return QStringLiteral("Metal");
    if (api == Api::Direct3D11) return QStringLiteral("Direct3D 11");
    return QStringLiteral("OpenGL");
}

QList<int> ViewportRhiWidget::probe(Api api) {
    ViewportRhiWidget widget(api, {}, [] { return RhiViewportFrame{}; }, {});
    widget.setFixedColorBufferSize(16, 16);
    if (widget.grabFramebuffer().isNull() || !widget.ready()) return {};
    return widget.supportedSamples_;
}

ViewportRhiWidget::ViewportRhiWidget(Api api, PrepareFrame prepareFrame, BuildFrame buildFrame,
                                     ReportDevice reportDevice, QWidget *parent, RenderMetrics *metrics)
    : QRhiWidget(parent), prepareFrame_(std::move(prepareFrame)), buildFrame_(std::move(buildFrame)),
      reportDevice_(std::move(reportDevice)), metrics_(metrics) {
    setApi(api);
}

ViewportRhiWidget::~ViewportRhiWidget() = default;

bool ViewportRhiWidget::ready() const { return ready_; }

void ViewportRhiWidget::paintEvent(QPaintEvent *event) {
    if (painting_) return;
    QScopedValueRollback painting(painting_, true);
    // The viewport defers any mesh work that can dispatch Qt events.
    if (!prepareFrame_ || prepareFrame_()) QRhiWidget::paintEvent(event);
}

ViewportRhiRenderer::ViewportRhiRenderer() {
    static const bool shaderResources = initializeRhiShaderResources();
    Q_UNUSED(shaderResources);
}

ViewportRhiRenderer::~ViewportRhiRenderer() = default;

void ViewportRhiRenderer::clearResources() { resources_.reset(); }

void ViewportRhiWidget::releaseResources() {
    ready_ = false;
    glass_.clearResources();
    renderer_.clearResources();
}

static QShader loadShader(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    return QShader::fromSerialized(file.readAll());
}

void ViewportRhiWidget::initialize(QRhiCommandBuffer *commands) {
    auto *target = renderTarget();
    if (!target || target->rhi() != commands->rhi() || rhi() != commands->rhi()) {
        releaseResources();
        return;
    }
    ready_ = false;
    glass_.clearResources();
    if (!renderer_.initialize(target)) {
        const auto message = QStringLiteral("QRhi %1: inizializzazione delle risorse di rendering fallita. "
                                            "Riavviare ForgeCAD con FORGECAD_RENDERER=opengl.").arg(apiName(api()));
        qWarning().noquote() << message;
        if (reportDevice_) reportDevice_(message);
        return;
    }

    auto *device = commands->rhi();
    supportedSamples_ = device->supportedSampleCounts();
    if (reportDevice_)
        reportDevice_(QStringLiteral("QRhi %1 | %2 | sperimentale")
                          .arg(apiName(api()), QString::fromUtf8(device->driverInfo().deviceName)));
}

bool ViewportRhiRenderer::initialize(QRhiRenderTarget *target) {
    auto *device = target->rhi();
    const auto *descriptor = target->renderPassDescriptor();
    // I target di screenshot e di finestra possono avere formati compatibili
    // e appartenere a istanze QRhi differenti.
    if (resources_ && resources_->uniforms->rhi() == device && resources_->samples == target->sampleCount()
        && resources_->renderPass->isCompatible(descriptor)) return true;

    clearResources();
    const QShader vertex = loadShader(QStringLiteral(":/forgecad/shaders/viewport.vert.qsb"));
    const QShader fragment = loadShader(QStringLiteral(":/forgecad/shaders/viewport.frag.qsb"));
    const QShader sectionMask = loadShader(QStringLiteral(":/forgecad/shaders/section-mask.frag.qsb"));
    if (!vertex.isValid() || !fragment.isValid() || !sectionMask.isValid()) return false;

    auto resources = std::make_unique<Resources>();
    resources->samples = target->sampleCount();
    resources->renderPass.reset(target->renderPassDescriptor()->newCompatibleRenderPassDescriptor());
    resources->uniforms.reset(device->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(FrameUniforms)));
    resources->lighting.reset(device->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer,
                                                sizeof(RhiViewportFrame::Lighting)));
    if (!resources->uniforms->create() || !resources->lighting->create()) return false;
    resources->bindings.reset(device->newShaderResourceBindings());
    resources->bindings->setBindings({
        QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, resources->uniforms.get()),
        QRhiShaderResourceBinding::uniformBuffer(1, QRhiShaderResourceBinding::FragmentStage, resources->lighting.get())
    });
    if (!resources->bindings->create()) return false;

    QRhiVertexInputLayout layout;
    layout.setBindings({{sizeof(Vertex)}});
    layout.setAttributes({
        {0, 0, QRhiVertexInputAttribute::Float3, offsetof(Vertex, position)},
        {0, 1, QRhiVertexInputAttribute::Float3, offsetof(Vertex, normal)},
        {0, 2, QRhiVertexInputAttribute::Float4, offsetof(Vertex, color)},
        {0, 3, QRhiVertexInputAttribute::Float, offsetof(Vertex, clipped)},
        {0, 4, QRhiVertexInputAttribute::Float, offsetof(Vertex, material)}
    });

    for (size_t index = 0; index < passCount; ++index) {
        const Pass pass = Pass(index);
        const bool depthOnly = pass == Pass::DepthOnly || pass == Pass::PreviewDepth;
        const bool sectionMaskPass = pass == Pass::SectionMask;
        const bool sectionCap = pass == Pass::SectionCap;
        const bool lines = pass == Pass::Guides || pass == Pass::Edges || pass == Pass::PreviewEdges
            || pass == Pass::AnalysisLines || pass == Pass::Overlay;
        const bool biasedFaces = depthOnly || pass == Pass::Faces || pass == Pass::TransparentFaces
            || pass == Pass::PreviewFaces;
        const bool depthTest = biasedFaces || pass == Pass::AnalysisFaces || pass == Pass::HighlightFaces
            || pass == Pass::AnalysisLines || pass == Pass::AnalysisBorders
            || pass == Pass::Edges || pass == Pass::PreviewEdges || sectionCap;
        auto &pipeline = resources->pipelines[index];
        pipeline.reset(device->newGraphicsPipeline());
        pipeline->setTopology(lines ? QRhiGraphicsPipeline::Lines : QRhiGraphicsPipeline::Triangles);
        pipeline->setCullMode(QRhiGraphicsPipeline::None);
        pipeline->setDepthTest(depthTest);
        pipeline->setDepthWrite(pass == Pass::Faces || pass == Pass::AnalysisFaces || depthOnly || sectionCap);
        pipeline->setDepthOp(pass == Pass::TransparentFaces ? QRhiGraphicsPipeline::Equal : QRhiGraphicsPipeline::LessOrEqual);
        if (biasedFaces) {
            pipeline->setDepthBias(2);
            pipeline->setSlopeScaledDepthBias(1.0f);
        }
        if (sectionMaskPass || sectionCap) {
            using Pipeline = QRhiGraphicsPipeline;
            Pipeline::StencilOpState stencil;
            if (sectionMaskPass) {
                stencil.passOp = Pipeline::Invert;
            } else {
                pipeline->setFlags(Pipeline::UsesStencilRef);
                stencil.compareOp = Pipeline::Equal;
                stencil.passOp = Pipeline::StencilZero;
                stencil.depthFailOp = Pipeline::StencilZero;
            }
            pipeline->setStencilTest(true);
            pipeline->setStencilReadMask(1);
            pipeline->setStencilWriteMask(1);
            pipeline->setStencilFront(stencil);
            pipeline->setStencilBack(stencil);
        }
        QRhiGraphicsPipeline::TargetBlend blend;
        if (depthOnly || sectionMaskPass) blend.colorWrite = {};
        blend.enable = pass == Pass::TransparentFaces || pass == Pass::GuideFaces
            || pass == Pass::PreviewFaces || pass == Pass::PreviewXrayFaces;
        blend.srcColor = QRhiGraphicsPipeline::SrcAlpha;
        pipeline->setTargetBlends({blend});
        pipeline->setSampleCount(resources->samples);
        pipeline->setShaderStages({{QRhiShaderStage::Vertex, vertex},
                                   {QRhiShaderStage::Fragment, sectionMaskPass ? sectionMask : fragment}});
        pipeline->setVertexInputLayout(layout);
        pipeline->setShaderResourceBindings(resources->bindings.get());
        pipeline->setRenderPassDescriptor(resources->renderPass.get());
        if (!pipeline->create()) return false;
    }

    resources_ = std::move(resources);
    return true;
}

void ViewportRhiWidget::render(QRhiCommandBuffer *commands) {
    RenderMeasurement measurement(metrics_);
    auto *target = renderTarget();
    if (!target || target->rhi() != commands->rhi() || rhi() != commands->rhi()) {
        ready_ = false;
        return;
    }
    ready_ = renderer_.render(commands, target, buildFrame_());
    if (ready_) {
        glass_.draw(commands, target->sampleCount() > 1 ? resolveTexture() : colorTexture(), size());
        measurement.complete();
    }
}

bool ViewportRhiRenderer::render(QRhiCommandBuffer *commands, QRhiRenderTarget *target,
                                 const RhiViewportFrame &frame) {
    auto *device = commands->rhi();
    if (target->rhi() != device) return false;
    if (!initialize(target)) {
        commands->beginPass(target, QColor(9, 17, 27), {1.0f, 0});
        commands->endPass();
        return false;
    }

    quint64 bytes = 0;
    for (const auto &batch : frame.batches)
        bytes += quint64(batch.size()) * sizeof(Vertex);

    auto &resources = *resources_;
    auto *counts = RenderMeasurement::counters();
    if (counts && resources.frameSerial == 0) ++counts->pipelineRebuilds;
    if (bytes > 0 && (!resources.vertices || bytes > quint64(resources.vertices->size()))) {
        const quint64 capacity = qMax<quint64>(65536, bytes + bytes / 4);
        std::unique_ptr<QRhiBuffer> buffer;
        if (capacity <= std::numeric_limits<int>::max()) {
            buffer.reset(device->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::VertexBuffer, int(capacity)));
            if (!buffer->create()) buffer.reset();
        }
        if (!buffer) {
            qWarning("ForgeCAD QRhi: buffer vertici non disponibile");
            commands->beginPass(target, QColor(9, 17, 27), {1.0f, 0});
            commands->endPass();
            return false;
        }
        if (counts) {
            ++counts->vertexBuffers;
            if (resources.vertices) ++counts->retiredBuffers;
        }
        if (resources.vertices) resources.vertices.release()->deleteLater();
        resources.vertices = std::move(buffer);
    }

    const QMatrix4x4 correction = device->clipSpaceCorrMatrix();
    const QMatrix4x4 projection = correction * frame.viewProjection;
    FrameUniforms uniforms{};
    std::copy_n(projection.constData(), 16, uniforms.viewProjection);
    std::copy_n(frame.view.constData(), 16, uniforms.view);
    std::copy_n(correction.constData(), 16, uniforms.clipCorrection);
    for (int i = 0; i < 4; ++i) uniforms.clipPlane[i] = frame.clipPlane[i];

    auto *updates = device->nextResourceUpdateBatch();
    if (counts) counts->dynamicVertexBytes += bytes;
    updates->updateDynamicBuffer(resources.uniforms.get(), 0, sizeof(uniforms), &uniforms);
    updates->updateDynamicBuffer(resources.lighting.get(), 0, sizeof(frame.lighting), &frame.lighting);
    std::array<quint32, passCount> offsets{};
    quint32 offset = 0;
    for (size_t index = 0; index < passCount; ++index) {
        const auto &batch = frame.batches[index];
        offsets[index] = offset;
        const auto size = quint32(batch.size() * sizeof(Vertex));
        if (size) updates->updateDynamicBuffer(resources.vertices.get(), offset, size, batch.constData());
        offset += size;
    }

    ++resources.frameSerial;
    std::array<QVector<Resources::CachedGeometry *>, passCount> drawGeometry;
    for (size_t index = 0; index < passCount; ++index) {
        for (const auto &geometry : frame.geometry[index]) {
            auto entry = resources.geometry.find(geometry.key);
            if (entry == resources.geometry.end()) {
                if (counts) ++counts->meshMisses;
                const auto packed = geometry.pack();
                if (packed.isEmpty()) continue;
                const quint64 size = quint64(packed.size()) * sizeof(Vertex);
                if (size > std::numeric_limits<int>::max()) continue;
                std::unique_ptr<QRhiBuffer> buffer(
                    device->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer, int(size)));
                if (!buffer->create()) {
                    qWarning("ForgeCAD QRhi: buffer statico non disponibile");
                    continue;
                }
                updates->uploadStaticBuffer(buffer.get(), packed.constData());
                if (counts) {
                    ++counts->vertexBuffers;
                    counts->staticMeshBytes += size;
                }
                entry = resources.geometry.emplace(geometry.key, Resources::CachedGeometry{
                    geometry, std::move(buffer), quint32(packed.size()), resources.frameSerial}).first;
            } else if (counts) ++counts->meshHits;
            entry->second.usedFrame = resources.frameSerial;
            drawGeometry[index].append(&entry->second);
        }
    }
    for (auto entry = resources.geometry.begin(); entry != resources.geometry.end();) {
        if (entry->second.usedFrame != resources.frameSerial) {
            if (counts) ++counts->retiredBuffers;
            entry->second.buffer.release()->deleteLater();
            entry = resources.geometry.erase(entry);
        } else {
            ++entry;
        }
    }

    commands->beginPass(target, QColor(9, 17, 27), {1.0f, 0}, updates);
    const QSize pixels = target->pixelSize();
    const auto bind = [&](Pass pass) {
        commands->setGraphicsPipeline(resources.pipelines[size_t(pass)].get());
        commands->setViewport({0.0f, 0.0f, float(pixels.width()), float(pixels.height())});
        commands->setShaderResources();
    };
    const auto draw = [&](QRhiBuffer *buffer, quint32 first, quint32 count, Pass pass) {
        const QRhiCommandBuffer::VertexInput input(buffer, first);
        commands->setVertexInput(0, 1, &input);
        commands->draw(count);
        if (counts) {
            ++counts->drawCalls;
            if (pass == Pass::Faces || pass == Pass::TransparentFaces)
                counts->submittedTriangles += count / 3;
        }
    };
    const auto drawBatch = [&](size_t index) {
        const auto count = frame.batches[index].size();
        if (count) draw(resources.vertices.get(), offsets[index], quint32(count), Pass(index));
    };
    for (size_t index = 0; index < passCount; ++index) {
        const Pass pass = Pass(index);
        if (pass == Pass::SectionMask) {
            const size_t capIndex = size_t(Pass::SectionCap);
            if (frame.batches[capIndex].isEmpty()) continue;
            // Ogni solido determina il materiale per parità. La stessa
            // campitura azzera lo stencil anche dove il depth test la copre.
            for (const auto *entry : drawGeometry[index]) {
                bind(Pass::SectionMask);
                draw(entry->buffer.get(), 0, entry->vertexCount, Pass::SectionMask);
                bind(Pass::SectionCap);
                commands->setStencilRef(1);
                drawBatch(capIndex);
            }
            continue;
        }
        if (pass == Pass::SectionCap || (frame.batches[index].isEmpty() && drawGeometry[index].isEmpty())) continue;
        bind(pass);
        for (const auto *entry : drawGeometry[index])
            draw(entry->buffer.get(), 0, entry->vertexCount, pass);
        drawBatch(index);
    }
    commands->endPass();
    return true;
}

} // namespace ForgeCad::Gui

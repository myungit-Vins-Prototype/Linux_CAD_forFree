#include "cad_bgfx_viewport.h"
#include "cad_bgfx_material_preview.h"
#include "cad_bgfx_glass.h"
#include "cad_bgfx_path_trace.h"
#include "cad_render_metrics.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QDialog>
#include <QGuiApplication>
#include <QPointer>
#include <QScopedValueRollback>
#include <QScopeGuard>
#include <QScreen>
#include <QTimer>
#include <QWindow>
#include <QtMath>

#ifdef FORGECAD_HAS_BGFX_VULKAN
#include <QVulkanFunctions>
#include <QVulkanInstance>
#include <rhi/qrhi_platform.h>
#endif
#ifdef FORGECAD_HAS_BGFX_D3D11
#include <d3d11.h>
#include <rhi/qrhi_platform.h>
#endif
#if defined(FORGECAD_HAS_BGFX_VULKAN) || defined(FORGECAD_HAS_BGFX_METAL) || defined(FORGECAD_HAS_BGFX_D3D11)
#include <rhi/qrhi.h>
#endif
#ifdef FORGECAD_HAS_BGFX_METAL
#include "cad_bgfx_metal.h"
#endif
#ifdef FORGECAD_HAS_BGFX_EGL
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLFramebufferObject>
#include <EGL/egl.h>
#endif

#include <bgfx/bgfx.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numeric>
#include <limits>
#include <unordered_map>
#include <vector>

static bool initializeBgfxShaderResources() {
    Q_INIT_RESOURCE(forgecad_bgfx_shaders);
    return true;
}

namespace ForgeCad::Gui {

QImage BgfxViewport::captureMaterialPreview(const MaterialPreviewOptions &options) {
    QScopedValueRollback request(materialPreview_, std::optional{options});
    QScopedValueRollback result(materialPreviewDrawn_, false);
    const QImage frame = capture();
    return materialPreviewDrawn_ ? frame : QImage();
}

PathTraceProgress BgfxViewport::advancePathTrace(const PathTraceSettings *settings, bool cancel) {
    PathTraceRequest request{settings, cancel, false, {}};
    runPathTrace(request);
    if (!request.handled)
        request.progress.error = QStringLiteral("La sessione bgfx del viewport non è disponibile.");
    if (pathPreview_.bounces && (cancel || request.progress.finished || !request.progress.error.isEmpty()))
        if (auto *surface = dynamic_cast<QWidget *>(this)) surface->update();
    return std::move(request.progress);
}

void BgfxViewport::setPathTracePreview(int bounces) {
    pathPreview_ = {};
    pathPreview_.bounces = bounces;
    if (auto *surface = dynamic_cast<QWidget *>(this)) surface->update();
}

void BgfxViewport::setRenderModeFallback(std::function<bool()> fallback) {
    renderModeFallback_ = std::move(fallback);
}

bool BgfxViewport::leaveRenderMode() {
    return renderModeFallback_ && renderModeFallback_();
}

void BgfxViewport::reportSceneResourceError(const QString &message, const ViewportRhiWidget::ReportDevice &report) {
    if (sceneResourceError_) return;
    sceneResourceError_ = true;
    qWarning("%s", qPrintable(message));
    report(message);
}

void BgfxViewport::schedulePathPreview(QWidget &surface) {
    if (surface.property("bgfxPathPreviewSamples").toInt() != pathPreview_.samples)
        surface.setProperty("bgfxPathPreviewSamples", pathPreview_.samples);
    if (pathPreview_.refreshMs < 0 || pathPreviewUpdatePending_ || !surface.isVisible()) return;
    pathPreviewUpdatePending_ = true;
    const auto refresh = [&surface, this] {
        pathPreviewUpdatePending_ = false;
        if (pathPreview_.bounces && surface.isVisible()) surface.update();
    };
    QTimer::singleShot(pathPreview_.refreshMs, &surface, refresh);
}

namespace {
using Pass = RhiViewportFrame::Pass;
using Vertex = RhiViewportFrame::Vertex;
constexpr bgfx::ViewId viewId = bgfxSceneView;
#ifdef FORGECAD_HAS_BGFX_EGL
bool eglViewportInUse = false;
#endif

bgfx::SwapChain offscreenSize(const QSize &pixels) {
    bgfx::SwapChain swapChain;
    swapChain.width = std::uint32_t(pixels.width());
    swapChain.height = std::uint32_t(pixels.height());
    swapChain.formatDepthStencil = bgfx::TextureFormat::Count;
    return swapChain;
}

#ifdef FORGECAD_HAS_BGFX_EGL
int supportedSamples(int requested, int limit) {
    for (const int samples : {8, 4, 2})
        if (samples <= requested && samples <= limit) return samples;
    return 1;
}
#endif

bool writesColor(Pass pass) {
    return pass != Pass::DepthOnly && pass != Pass::PreviewDepth && pass != Pass::SectionMask;
}

std::uint64_t drawState(Pass pass) {
    const bool depthOnly = pass == Pass::DepthOnly || pass == Pass::PreviewDepth;
    const bool lines = pass == Pass::Guides || pass == Pass::Edges || pass == Pass::PreviewEdges
        || pass == Pass::AnalysisLines || pass == Pass::Overlay;
    const bool depthTest = depthOnly || pass == Pass::Faces || pass == Pass::TransparentFaces
        || pass == Pass::PreviewFaces || pass == Pass::AnalysisFaces || pass == Pass::HighlightFaces
        || pass == Pass::AnalysisLines || pass == Pass::AnalysisBorders || pass == Pass::Edges
        || pass == Pass::PreviewEdges || pass == Pass::SectionCap || pass == Pass::ExtractedEdges
        || pass == Pass::SketchStrokes;
    const bool depthWrite = pass == Pass::Faces || pass == Pass::AnalysisFaces || depthOnly || pass == Pass::SectionCap;
    const bool blend = pass == Pass::TransparentFaces || pass == Pass::GuideFaces
        || pass == Pass::PreviewFaces || pass == Pass::PreviewXrayFaces;
    std::uint64_t state = BGFX_STATE_MSAA | BGFX_STATE_FRONT_CCW;
    if (writesColor(pass)) state |= BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A;
    if (depthTest) state |= pass == Pass::TransparentFaces ? BGFX_STATE_DEPTH_TEST_EQUAL : BGFX_STATE_DEPTH_TEST_LEQUAL;
    if (depthWrite) state |= BGFX_STATE_WRITE_Z;
    if (blend) state |= BGFX_STATE_BLEND_ALPHA;
    if (lines) state |= BGFX_STATE_PT_LINES;
    return state;
}

class BgfxCallbacks final : public bgfx::CallbackI {
public:
    void fatal(const char *file, std::uint16_t line, bgfx::Fatal::Enum code, const char *message) override {
        std::fprintf(stderr, "%s:%u bgfx: %s\n", file, unsigned(line), message);
        if (code != bgfx::Fatal::DebugCheck) std::abort();
    }

    void traceVargs(const char *, std::uint16_t, const char *format, va_list args) override {
        if (qEnvironmentVariableIntValue("FORGECAD_BGFX_TRACE") == 1) std::vfprintf(stderr, format, args);
    }

    void profilerBegin(const char *, std::uint32_t, const char *, std::uint16_t) override {}
    void profilerBeginLiteral(const char *, std::uint32_t, const char *, std::uint16_t) override {}
    void profilerEnd() override {}
    std::uint32_t cacheReadSize(std::uint64_t) override { return 0; }
    bool cacheRead(std::uint64_t, void *, std::uint32_t) override { return false; }
    void cacheWrite(std::uint64_t, const void *, std::uint32_t) override {}
    void captureBegin(std::uint32_t, std::uint32_t, std::uint32_t, bgfx::TextureFormat::Enum, bool) override {}
    void captureEnd() override {}
    void captureFrame(const void *, std::uint32_t) override {}

    void screenShot(const char *, std::uint32_t, std::uint32_t, std::uint32_t,
                    bgfx::TextureFormat::Enum, const void *, std::uint32_t, bool) override {}
};

// Il flush esegue i comandi bgfx senza presentare la finestra Qt.
void flushBgfxFrame(RenderMeasurement &frame) {
    const auto started = frame.active() ? RenderMetrics::Clock::now() : RenderMetrics::Clock::time_point{};
    bgfx::frame(BGFX_FRAME_FLUSH);
    if (frame.active()) {
        auto &submitUs = frame.sample().submitCallUs;
        submitUs = qMax<std::int64_t>(0, submitUs) + std::chrono::duration_cast<std::chrono::microseconds>(
            RenderMetrics::Clock::now() - started).count();
    }
}

struct StaticUploads {
    RenderMeasurement &frame;
    std::uint64_t budget;
    std::uint64_t pending = 0;

    void beforeUpload(std::uint64_t bytes) {
        if (!budget) return;
        if (pending && pending + bytes > budget) {
            flushBgfxFrame(frame);
            pending = 0;
        }
        pending += bytes;
    }
};

bool samePreviewScene(const RhiViewportFrame &a, const RhiViewportFrame &b) {
    if (!a.renderAssets.sameAppearance(b.renderAssets) || a.renderTextureProjection != b.renderTextureProjection
        || a.renderAssets.lights->size() != b.renderAssets.lights->size()) return false;
    const auto &aFaces = a.geometry[size_t(Pass::Faces)];
    const auto &bFaces = b.geometry[size_t(Pass::Faces)];
    return std::equal(aFaces.cbegin(), aFaces.cend(), bFaces.cbegin(), bFaces.cend(),
                      [](const auto &x, const auto &y) { return x.key == y.key; })
        && std::equal(a.renderMaterials.cbegin(), a.renderMaterials.cend(), b.renderMaterials.cbegin(), b.renderMaterials.cend(),
            [](const auto &x, const auto &y) {
                return x.color == y.color && x.metallic == y.metallic && x.roughness == y.roughness
                    && x.opacity == y.opacity && x.solid == y.solid && x.texture == y.texture;
            });
}

QVector<Vertex> packStrokes(const QVector<Vertex> &lines, RhiViewportFrame::Material material) {
    QVector<Vertex> strokes;
    strokes.reserve(3 * lines.size());
    for (qsizetype i = 0; i + 1 < lines.size(); i += 2) {
        Vertex a = lines.at(i), b = lines.at(i + 1);
        // Il vertex shader usa la tangente con segno per scegliere il lato del tratto.
        a.normal = b.normal = b.position - a.position;
        a.material = b.material = float(material);
        Vertex otherA = a, otherB = b;
        otherA.normal = otherB.normal = -a.normal;
        strokes << a << otherA << b << otherA << otherB << b;
    }
    return strokes;
}

class BgfxSceneRenderer {
public:
    bool initialize() {
        static const bool initialized = initializeBgfxShaderResources();
        Q_UNUSED(initialized);
        layout_.begin()
            .add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
            .add(bgfx::Attrib::Normal, 3, bgfx::AttribType::Float)
            .add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Float)
            .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
            .end();
        if (layout_.getStride() != sizeof(Vertex)) return false;
        program_ = createProgram("bgfx_viewport.vert", "bgfx_viewport.frag");
        if (!bgfx::isValid(program_)) return false;
        if (bgfx::getRendererType() == bgfx::RendererType::Vulkan) {
            // Il driver NVIDIA può arrestarsi compilando lo shader di
            // illuminazione per una pipeline senza scritture colore.
            depthProgram_ = createProgram("bgfx_depth.vert", "bgfx_depth.frag");
            if (!bgfx::isValid(depthProgram_)) return false;
        }
        strokeScale_ = bgfx::createUniform("u_forgeStrokeScale", bgfx::UniformType::Vec4);
        clip_ = bgfx::createUniform("u_forgeClip", bgfx::UniformType::Vec4);
        lighting_ = bgfx::createUniform("u_forgeLighting", bgfx::UniformType::Vec4, 15);
        return bgfx::isValid(clip_) && bgfx::isValid(lighting_) && bgfx::isValid(strokeScale_);
    }

    std::uint64_t meshBytes() const {
        return std::accumulate(cache_.cbegin(), cache_.cend(), std::uint64_t{0},
            [](std::uint64_t total, const auto &entry) {
                return total + std::uint64_t(entry.second.size) * sizeof(Vertex);
            });
    }

    void releaseRenderMode() {
        viewportTracer_.release(true);
        viewportFrame_.reset();
        materialPreview_.release();
    }

    void release() {
        pathTracer_.release(true);
        finalTraceActive_ = false;
        releaseRenderMode();
        for (const auto &entry : cache_) {
            if (bgfx::isValid(entry.second.buffer)) bgfx::destroy(entry.second.buffer);
        }
        cache_.clear();
        for (auto &buffers : drawBuffers_) buffers.clear();
        if (bgfx::isValid(lighting_)) bgfx::destroy(lighting_);
        if (bgfx::isValid(clip_)) bgfx::destroy(clip_);
        if (bgfx::isValid(strokeScale_)) bgfx::destroy(strokeScale_);
        if (bgfx::isValid(program_)) bgfx::destroy(program_);
        if (bgfx::isValid(depthProgram_)) bgfx::destroy(depthProgram_);
        lighting_ = clip_ = strokeScale_ = BGFX_INVALID_HANDLE;
        program_ = depthProgram_ = BGFX_INVALID_HANDLE;
        serial_ = 0;
    }

    void advancePathTrace(PathTraceRequest &request, const ViewportRhiWidget::BuildFrame &build) {
        if (request.start) finalTraceActive_ = true;
        pathTracer_.advance(request, build);
        if (request.cancel || request.progress.finished || !request.progress.error.isEmpty())
            finalTraceActive_ = false;
    }

    bool drawMaterialPreview(const QSize &pixels, const MaterialPreviewOptions &options) {
        return materialPreview_.draw(pixels, options);
    }

    bool draw(const RhiViewportFrame &frame, QSize pixels, QSize logicalSize, RenderMeasurement &measurement,
              BgfxPathPreviewState &preview) {
        if (drawPathPreview(frame, pixels, preview)) return true;
        ++serial_;
        auto *metrics = RenderMeasurement::counters();
        const auto &cap = frame.batches[std::size_t(Pass::SectionCap)];
        bool complete = true;
        // Lo staging Vulkan preallocato da bgfx è di 32 MiB per frame.
        // Lascia spazio alle altre risorse e separa gli upload prima dei draw.
        constexpr std::uint64_t vulkanUploadBudget = 24u * 1024 * 1024;
        StaticUploads uploads{measurement, bgfx::getRendererType() == bgfx::RendererType::Vulkan
                                          ? vulkanUploadBudget : 0};
        for (std::size_t index = 0; index < frame.geometry.size(); ++index) {
            const Pass pass = Pass(index);
            auto &buffers = drawBuffers_[index];
            buffers.clear();
            if (pass == Pass::SectionCap || (pass == Pass::SectionMask && cap.isEmpty())) continue;
            for (const auto &geometry : frame.geometry[index]) {
                const auto *entry = bufferFor(geometry, metrics, uploads);
                if (!entry) complete = false;
                else if (entry->size) buffers.push_back(entry);
            }
        }

        retireBuffers(metrics);
        QMatrix4x4 projection = frame.viewProjection * frame.view.inverted();
        if (frame.renderCadScene && complete) {
            if (uploads.pending && materialPreview_.needsImageUpload(frame.renderAssets)) flushBgfxFrame(measurement);
            return drawCad(frame, pixels, projection, metrics);
        }
        if (!bgfx::getCaps()->homogeneousDepth)
            projection.setRow(2, (projection.row(2) + projection.row(3)) * 0.5f);
        bgfx::setViewTransform(viewId, frame.view.constData(), projection.constData());
        bgfx::setViewRect(viewId, 0, 0, std::uint16_t(pixels.width()), std::uint16_t(pixels.height()));
        bgfx::setViewMode(viewId, bgfx::ViewMode::Sequential);
        bgfx::setViewClear(viewId, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH | BGFX_CLEAR_STENCIL, 0x09111bff, 1.0f, 0);
        bgfx::touch(viewId);

        static_assert(sizeof(QVector4D) == 4 * sizeof(float));
        std::array<QVector4D, 15> lighting;
        lighting[0] = frame.lighting.ambient;
        lighting[1] = frame.lighting.specularShininess;
        std::copy(frame.lighting.positions.begin(), frame.lighting.positions.end(), lighting.begin() + 2);
        std::copy(frame.lighting.colors.begin(), frame.lighting.colors.end(), lighting.begin() + 6);
        lighting[10] = frame.lighting.zebraDirectionFrequency;
        std::copy(frame.lighting.rectangles.begin(), frame.lighting.rectangles.end(), lighting.begin() + 11);
        // La vista è sequenziale. I valori dei parametri restano disponibili
        // anche quando una passata successiva cambia programma.
        bgfx::setUniform(clip_, &frame.clipPlane);
        bgfx::setUniform(lighting_, lighting.data(), std::uint16_t(lighting.size()));
        const float dx = 1.f / qMax(1, logicalSize.width());
        const float dy = 1.f / qMax(1, logicalSize.height());
        constexpr float depthBiasPixels = .55f;
        // Lo scostamento resta subpixel allo zoom corrente. Bordi e schizzi
        // superano gli scarti locali della mesh mantenendo il test di profondità.
        const float depthBias = 2.f * depthBiasPixels * dy * std::abs(projection(2, 2) / projection(1, 1));
        const float edgeWidth = frame.faceEdgeWidth;
        const QVector4D scales(dx * edgeWidth, dy * edgeWidth, depthBias, (edgeWidth + 1.f) / edgeWidth);
        bgfx::setUniform(strokeScale_, &scales);
        const auto submit = [&](Pass pass, std::uint32_t vertices, bool faceStroke = false) {
            const auto state = drawState(pass);
            bgfx::setState(faceStroke ? state & ~BGFX_STATE_PT_MASK : state);
            if (pass == Pass::SectionMask)
                bgfx::setStencil(BGFX_STENCIL_TEST_ALWAYS | BGFX_STENCIL_OP_FAIL_S_KEEP
                                 | BGFX_STENCIL_OP_FAIL_Z_KEEP | BGFX_STENCIL_OP_PASS_Z_INVERT);
            else if (pass == Pass::SectionCap)
                bgfx::setStencil(BGFX_STENCIL_FUNC_REF(1) | BGFX_STENCIL_FUNC_RMASK(1)
                                 | BGFX_STENCIL_TEST_EQUAL | BGFX_STENCIL_OP_FAIL_S_KEEP
                                 | BGFX_STENCIL_OP_FAIL_Z_ZERO | BGFX_STENCIL_OP_PASS_Z_ZERO);
            const auto program = !writesColor(pass) && bgfx::isValid(depthProgram_) ? depthProgram_ : program_;
            bgfx::submit(viewId, program);
            if (metrics) {
                ++metrics->drawCalls;
                if (pass == Pass::Faces || pass == Pass::TransparentFaces)
                    metrics->submittedTriangles += vertices / 3;
            }
        };
        const auto submitBatch = [&](Pass pass, const QVector<Vertex> &vertices) {
            if (vertices.isEmpty()) return;
            if (vertices.size() > std::numeric_limits<std::uint32_t>::max()) {
                complete = false;
                return;
            }
            const auto count = std::uint32_t(vertices.size());
            if (bgfx::getAvailTransientVertexBuffer(count, layout_) != count) {
                complete = false;
                return;
            }
            bgfx::TransientVertexBuffer buffer;
            bgfx::allocTransientVertexBuffer(&buffer, count, layout_);
            std::memcpy(buffer.data, vertices.constData(), buffer.size);
            if (metrics) metrics->dynamicVertexBytes += buffer.size;
            bgfx::setVertexBuffer(0, &buffer);
            submit(pass, count);
        };
        for (std::size_t index = 0; index < drawBuffers_.size(); ++index) {
            const Pass pass = Pass(index);
            if (pass == Pass::SectionCap || (pass == Pass::SectionMask && cap.isEmpty())) continue;
            for (const auto *entry : drawBuffers_[index]) {
                bgfx::setVertexBuffer(0, entry->buffer);
                submit(pass, entry->size, isFaceStroke(entry->geometry.key));
                if (pass == Pass::SectionMask) submitBatch(Pass::SectionCap, cap);
            }
            if (pass == Pass::SketchStrokes)
                submitBatch(pass, packStrokes(frame.batches[index], RhiViewportFrame::Material::SketchStroke));
            else
                submitBatch(pass, frame.batches[index]);
        }
        return complete;
    }

private:
    void retireBuffers(RenderCounters *metrics) {
        for (auto it = cache_.begin(); it != cache_.end();) {
            if (it->second.used == serial_) {
                ++it;
                continue;
            }
            if (bgfx::isValid(it->second.buffer)) {
                bgfx::destroy(it->second.buffer);
                if (metrics) ++metrics->retiredBuffers;
            }
            it = cache_.erase(it);
        }
    }

    bool drawCad(const RhiViewportFrame &frame, QSize pixels, const QMatrix4x4 &projection, RenderCounters *metrics) {
        const auto &buffers = drawBuffers_[size_t(Pass::Faces)];
        if (buffers.size() != size_t(frame.renderMaterials.size())) return false;
        QVector3D minimum, maximum;
        if (!buffers.empty()) {
            minimum = buffers.front()->minimum;
            maximum = buffers.front()->maximum;
        }
        std::vector<BgfxMaterialPreview::Body> bodies;
        bodies.reserve(buffers.size());
        for (size_t i = 0; i < buffers.size(); ++i) {
            const auto &buffer = *buffers[i];
            growBounds(buffer.minimum, minimum, maximum);
            growBounds(buffer.maximum, minimum, maximum);
            const auto &m = frame.renderMaterials.at(qsizetype(i));
            bodies.push_back({buffer.buffer, {}, m.color, m.metallic, m.roughness, m.opacity,
                              (buffer.minimum + buffer.maximum) * .5f, m.solid, m.texture});
            if (metrics) {
                ++metrics->drawCalls;
                metrics->submittedTriangles += buffer.size / 3;
            }
        }
        const bool floor = frame.renderAssets.floor && !bodies.empty();
        return materialPreview_.drawCad(pixels, {frame.renderAssets.reflections, true, floor},
                                        frame.view, projection, minimum, maximum, std::move(bodies),
                                        frame.renderAssets, frame.renderTextureProjection);
    }

    static void growBounds(const QVector3D &point, QVector3D &minimum, QVector3D &maximum) {
        for (int i = 0; i < 3; ++i) {
            minimum[i] = std::min(minimum[i], point[i]);
            maximum[i] = std::max(maximum[i], point[i]);
        }
    }

    static bgfx::ProgramHandle createProgram(const char *vertexName, const char *fragmentName) {
        const auto vertex = loadBgfxShader(vertexName);
        const auto fragment = loadBgfxShader(fragmentName);
        if (bgfx::isValid(vertex) && bgfx::isValid(fragment))
            return bgfx::createProgram(vertex, fragment, true);
        if (bgfx::isValid(vertex)) bgfx::destroy(vertex);
        if (bgfx::isValid(fragment)) bgfx::destroy(fragment);
        return BGFX_INVALID_HANDLE;
    }

    struct Buffer {
        RhiViewportFrame::Geometry geometry;
        bgfx::VertexBufferHandle buffer;
        std::uint32_t size;
        std::uint64_t used;
        QVector3D minimum, maximum;
    };
    static bool isFaceStroke(const RhiViewportFrame::GeometryKey &key) {
        return key.source == RhiViewportFrame::GeometryKey::Source::FaceEdges;
    }

    const Buffer *bufferFor(const RhiViewportFrame::Geometry &geometry, RenderCounters *metrics,
                            StaticUploads &uploads) {
        auto entry = cache_.find(geometry.key);
        if (entry == cache_.end()) {
            if (metrics) ++metrics->meshMisses;
            auto packed = geometry.pack();
            if (isFaceStroke(geometry.key)) packed = packStrokes(packed, RhiViewportFrame::Material::FaceEdge);
            const auto bytes = std::uint64_t(packed.size()) * sizeof(Vertex);
            if (bytes > std::numeric_limits<std::uint32_t>::max()) return nullptr;
            bgfx::VertexBufferHandle handle = BGFX_INVALID_HANDLE;
            if (bytes) {
                uploads.beforeUpload(bytes);
                handle = bgfx::createVertexBuffer(bgfx::copy(packed.constData(), std::uint32_t(bytes)), layout_);
                if (!bgfx::isValid(handle)) return nullptr;
                if (metrics) {
                    ++metrics->vertexBuffers;
                    metrics->staticMeshBytes += bytes;
                }
            }
            QVector3D minimum, maximum;
            if (!packed.isEmpty() && geometry.key.material == RhiViewportFrame::Material::RenderSurface) {
                minimum = maximum = packed.front().position;
                for (const auto &vertex : packed) growBounds(vertex.position, minimum, maximum);
            }
            entry = cache_.emplace(geometry.key, Buffer{geometry, handle, std::uint32_t(packed.size()), serial_, minimum, maximum}).first;
        } else if (metrics) {
            ++metrics->meshHits;
        }
        entry->second.used = serial_;
        return &entry->second;
    }

    bool drawPathPreview(const RhiViewportFrame &frame, QSize pixels, BgfxPathPreviewState &preview) {
        preview.refreshMs = -1;
        if (!preview.bounces || !frame.renderCadScene || frame.renderMaterials.isEmpty()) {
            if (viewportFrame_) viewportTracer_.release(true);
            viewportFrame_.reset();
            preview.samples = 0;
            preview.error.clear();
            return false;
        }

        const QSize resolution = pixels.width() > 480 || pixels.height() > 480
            ? pixels.scaled(480, 480, Qt::KeepAspectRatio).expandedTo({1, 1}) : pixels;
        const bool sceneChanged = !viewportFrame_ || viewportResolution_ != resolution || viewportBounces_ != preview.bounces
            || !samePreviewScene(frame, *viewportFrame_);
        if (sceneChanged || frame.viewProjection != viewportFrame_->viewProjection || frame.view != viewportFrame_->view
            || frame.renderAssets.lights != viewportFrame_->renderAssets.lights) {
            if (sceneChanged) viewportTracer_.release();
            viewportFrame_ = frame;
            viewportResolution_ = resolution;
            viewportBounces_ = preview.bounces;
            preview.samples = 0;
            preview.error.clear();
            viewportQuiet_.start();
        }

        if (finalTraceActive_) {
            return preview.samples > 0 && materialPreview_.drawPreviewImage(pixels, viewportTracer_.previewTexture());
        }
        constexpr int settleMs = 140;
        const qint64 quiet = viewportQuiet_.elapsed();
        if (quiet < settleMs) {
            preview.refreshMs = int(settleMs - quiet);
            return false;
        }
        if (!preview.error.isEmpty()) return false;
        if (preview.samples == 0) {
            preview.error = bgfx::isValid(viewportTracer_.previewTexture())
                ? viewportTracer_.resetPreviewCamera(frame)
                : viewportTracer_.startPreview(resolution, preview.bounces, frame);
            if (!preview.error.isEmpty()) return false;
        }
        if (!materialPreview_.drawPreviewImage(pixels, viewportTracer_.previewTexture())) {
            viewportTracer_.release();
            preview.samples = 0;
            preview.error = QStringLiteral("Impossibile visualizzare l’anteprima path tracing.");
            return false;
        }
        viewportTracer_.advancePreview();
        preview.samples = viewportTracer_.previewSamples();
        if (preview.samples < BgfxPathTracer::previewSampleLimit) preview.refreshMs = 24;
        return true;
    }

    BgfxPathTracer viewportTracer_;
    std::optional<RhiViewportFrame> viewportFrame_;
    QSize viewportResolution_;
    int viewportBounces_ = 0;
    QElapsedTimer viewportQuiet_;
    bool finalTraceActive_ = false;
    BgfxMaterialPreview materialPreview_;
    BgfxPathTracer pathTracer_;
    bgfx::VertexLayout layout_;
    bgfx::ProgramHandle program_ = BGFX_INVALID_HANDLE;
    bgfx::ProgramHandle depthProgram_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle clip_ = BGFX_INVALID_HANDLE, lighting_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle strokeScale_ = BGFX_INVALID_HANDLE;
    std::unordered_map<RhiViewportFrame::GeometryKey, Buffer, RhiViewportFrame::GeometryHash> cache_;
    std::array<std::vector<const Buffer *>, std::size_t(Pass::Count)> drawBuffers_;
    std::uint64_t serial_ = 0;
};
}

namespace {

class BgfxFrameClock final : public QObject {
public:
    explicit BgfxFrameClock(std::function<bool()> frameReady = {}) : frameReady_(std::move(frameReady)) {
        deadline_.setSingleShot(true);
        deadline_.setTimerType(Qt::PreciseTimer);
        connect(&deadline_, &QTimer::timeout, this, [this] { dispatchQueuedUpdate(); });
    }

    void attach(QWidget *viewport) {
        viewport_ = viewport;
        QWidget *host = viewport->window();
        QWindow *handle = host->windowHandle();
        if (host_ == host && window_ == handle) return;
        if (host_) host_->removeEventFilter(this);
        if (window_) window_->removeEventFilter(this);
        host_ = host;
        window_ = handle;
        clockRequested_ = updateQueued_ = false;
        deadline_.stop();
        lastUpdate_.invalidate();
        if (!window_) return;
        host_->installEventFilter(this);
        window_->installEventFilter(this);
    }

    void detach() {
        if (host_) host_->removeEventFilter(this);
        if (window_) window_->removeEventFilter(this);
        host_.clear();
        window_.clear();
        viewport_.clear();
        clockRequested_ = updateQueued_ = false;
        deadline_.stop();
    }

    ~BgfxFrameClock() override { detach(); }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (event->type() != QEvent::UpdateRequest || !window_ || !host_ || dispatchingUpdate_) return false;
        // Una composizione può partire subito, le successive seguono il callback Wayland.
        if (watched == host_ && viewport_ && viewport_->isVisible() && window_->isExposed()) {
            if (clockRequested_) {
                updateQueued_ = true;
                // Se il callback Wayland tarda, recupera il lavoro al prossimo refresh.
                // dispatchQueuedUpdate controlla comunque la disponibilità della GPU.
                if (!deadline_.isActive()) {
                    const auto *screen = window_->screen();
                    const qreal refreshRate = screen ? screen->refreshRate() : 60;
                    const int period = qCeil(1000.0 / (refreshRate > 0 ? refreshRate : 60.0));
                    deadline_.start(int(qMax<qint64>(0, period - lastUpdate_.elapsed())));
                }
                return true;
            }
            if (!gpuReady()) {
                updateQueued_ = true;
                return true;
            }
            updateQueued_ = false;
            deadline_.stop();
            requestClock();
        }
        if (watched != window_ || !std::exchange(clockRequested_, false)) return false;
        deadline_.stop();
        dispatchQueuedUpdate();
        return true;
    }

private:
    void requestClock() {
        lastUpdate_.start();
        clockRequested_ = true;
        QMetaObject::invokeMethod(this, [this] {
            if (clockRequested_ && window_) window_->requestUpdate();
        }, Qt::QueuedConnection);
    }

    bool gpuReady() {
        if (!frameReady_ || frameReady_()) return true;
        if (!deadline_.isActive()) deadline_.start(2);
        return false;
    }

    void dispatchQueuedUpdate() {
        if (!updateQueued_) return;
        if (!host_ || !viewport_ || !viewport_->isVisible() || !window_ || !window_->isVisible()) {
            updateQueued_ = false;
            return;
        }
        if (!gpuReady()) return;
        updateQueued_ = false;
        lastUpdate_.start();
        QScopedValueRollback dispatch(dispatchingUpdate_, true);
        QEvent update(QEvent::UpdateRequest);
        QCoreApplication::sendEvent(host_, &update);
    }

    QPointer<QWidget> viewport_, host_;
    QPointer<QWindow> window_;
    QTimer deadline_;
    QElapsedTimer lastUpdate_;
    const std::function<bool()> frameReady_;
    bool clockRequested_ = false, updateQueued_ = false, dispatchingUpdate_ = false;
};

void submitBgfxFrame(RenderMeasurement &frame) {
    flushBgfxFrame(frame);
    if (!frame.active()) return;
    if (RenderMetrics::gpuTimingRequested()) {
        const auto *stats = bgfx::getStats();
        if (stats && stats->gpuTimerFreq > 0 && stats->gpuTimeEnd > stats->gpuTimeBegin)
            frame.sample().gpuCompletedUs = std::int64_t(1e6 * double(stats->gpuTimeEnd - stats->gpuTimeBegin) / stats->gpuTimerFreq);
    }
}

}

#ifdef FORGECAD_HAS_BGFX_EGL
struct BgfxViewportSurface::Resources {
    Resources() : clock([this] { return gpuFrameReady(); }) {}

    bool gpuFrameReady() {
        // Al massimo due frame della scena possono essere in elaborazione.
        // Il timeout zero interroga la fence senza occupare il thread GUI.
        if (frameFences.back() == EGL_NO_SYNC) return true;
        if (eglClientWaitSync(fenceDisplay, frameFences.front(), 0, 0) == EGL_TIMEOUT_EXPIRED) return false;
        retireOldestFrame();
        return true;
    }

    void markFrame(QOpenGLExtraFunctions &gl) {
        if (fenceDisplay == EGL_NO_DISPLAY) return;
        const auto fence = eglCreateSync(fenceDisplay, EGL_SYNC_FENCE, nullptr);
        if (fence == EGL_NO_SYNC) {
            clearFrameFences();
            fenceDisplay = EGL_NO_DISPLAY;
            return;
        }
        // Un'acquisizione o un resize di Qt può dipingere fuori dalla cadenza
        // ordinaria. La nuova fence sarà successiva a tutte le precedenti.
        if (frameFences.back() != EGL_NO_SYNC) retireOldestFrame();
        auto &slot = frameFences.front() == EGL_NO_SYNC ? frameFences.front() : frameFences.back();
        slot = fence;
        gl.glFlush();
    }

    void clearFrameFences() {
        while (frameFences.front() != EGL_NO_SYNC) retireOldestFrame();
    }

    void retireOldestFrame() {
        eglDestroySync(fenceDisplay, frameFences.front());
        frameFences.front() = std::exchange(frameFences.back(), EGL_NO_SYNC);
    }

    BgfxSceneRenderer renderer;
    BgfxCallbacks callbacks;
    std::unique_ptr<QOpenGLFramebufferObject> output;
    bgfx::FrameBufferHandle target = BGFX_INVALID_HANDLE;
    BgfxFrameClock clock;
    EGLDisplay fenceDisplay = EGL_NO_DISPLAY;
    std::array<EGLSync, 2> frameFences{EGL_NO_SYNC, EGL_NO_SYNC};
    int samples = 1, maxSamples = 8;
    bool initialized = false, rendering = false, ready = false, failed = false, pending = false;
};

BgfxViewportSurface::BgfxViewportSurface(ViewportRhiWidget::PrepareFrame prepare, ViewportRhiWidget::BuildFrame build,
                                         ViewportRhiWidget::ReportDevice report, Submitted submitted,
                                         RenderMetrics &metrics, QWidget *parent)
    : QOpenGLWidget(parent), prepare_(std::move(prepare)), build_(std::move(build)), report_(std::move(report)),
      submitted_(std::move(submitted)), metrics_(metrics), glass_(std::make_unique<BgfxGlassCompositor>()),
      resources_(std::make_unique<Resources>()) {
    eglViewportInUse = true;
    setAttribute(Qt::WA_TransparentForMouseEvents);
    auto format = QSurfaceFormat::defaultFormat();
    format.setRenderableType(QSurfaceFormat::OpenGL);
    format.setVersion(4, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    // MSAA appartiene alla scena bgfx. Qt compone il risultato già risolto.
    format.setSamples(0);
    setFormat(format);
    connect(this, &QOpenGLWidget::frameSwapped, this, [this] {
        if (std::exchange(resources_->pending, false)) submitted_();
    });
}

BgfxViewportSurface::~BgfxViewportSurface() {
    disconnect(cleanup_);
    releaseResources();
    eglViewportInUse = false;
}

void BgfxViewportSurface::initializeGL() {
    auto &gpu = *resources_;
    gpu.failed = false;
    const auto nativeContext = eglGetCurrentContext();
    if (nativeContext == EGL_NO_CONTEXT) {
        fail(QStringLiteral("bgfx/OpenGL: contesto EGL Qt non disponibile"));
        return;
    }
    cleanup_ = connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, [this] { releaseResources(); },
                       Qt::DirectConnection);
    // Il contesto è corrente nella paintGL. Tutte le viste bgfx sono offscreen.
    bgfx::renderFrame();
    bgfx::Init init;
    init.type = bgfx::RendererType::OpenGL;
    init.profile = RenderMetrics::gpuTimingRequested();
    init.fallback = false;
    init.callback = &gpu.callbacks;
    init.platformData.context = nativeContext;
    init.platformData.type = bgfx::NativeWindowHandleType::Wayland;
    init.swapChain = offscreenSize(size() * devicePixelRatioF());
    gpu.initialized = bgfx::init(init);
    if (!gpu.initialized || !(bgfx::getCaps()->supported & BGFX_CAPS_TEXTURE_EXTERNAL)) {
        fail(QStringLiteral("bgfx/OpenGL: inizializzazione EGL o import delle texture Qt non disponibile"));
        return;
    }
    auto *gl = context()->extraFunctions();
    const auto *device = gl->glGetString(GL_RENDERER);
    const auto *version = gl->glGetString(GL_VERSION);
    GLint samples = 1;
    gl->glGetIntegerv(GL_MAX_SAMPLES, &samples);
    gpu.maxSamples = supportedSamples(8, samples);
    if (!device || !version || !gpu.renderer.initialize()) {
        fail(QStringLiteral("bgfx/OpenGL: adattatore o shader della scena non disponibili"));
        return;
    }
    gpu.fenceDisplay = eglGetCurrentDisplay();
    report_(QStringLiteral("bgfx OpenGL | %1 | GL %2 | composizione Qt | sperimentale")
                .arg(QString::fromLatin1(reinterpret_cast<const char *>(device)),
                     QString::fromLatin1(reinterpret_cast<const char *>(version))));
}

bool BgfxViewportSurface::ensureOutput(const QSize &pixels) {
    auto &gpu = *resources_;
    if (gpu.output && gpu.output->size() == pixels) return true;
    if (gpu.output) {
        glass_->detachOutput();
        bgfx::destroy(gpu.target);
        gpu.target = BGFX_INVALID_HANDLE;
        bgfx::frame(BGFX_FRAME_FLUSH);
        gpu.output.reset();
    }
    auto output = std::make_unique<QOpenGLFramebufferObject>(pixels, QOpenGLFramebufferObject::NoAttachment,
                                                             GL_TEXTURE_2D, GL_RGBA8);
    if (!output->isValid()) return false;
    const auto color = bgfx::createTexture2D(std::uint16_t(pixels.width()), std::uint16_t(pixels.height()),
        false, 1, bgfx::TextureFormat::RGBA8, BGFX_TEXTURE_RT, nullptr, output->texture());
    if (!bgfx::isValid(color)) return false;
    const auto target = bgfx::createFrameBuffer(1, &color, true);
    if (!bgfx::isValid(target)) {
        bgfx::destroy(color);
        bgfx::frame(BGFX_FRAME_FLUSH);
        return false;
    }
    const auto swapChain = offscreenSize(pixels);
    bgfx::reset(BGFX_RESET_NONE, &swapChain);
    gpu.output = std::move(output);
    gpu.target = target;
    return true;
}

void BgfxViewportSurface::runPathTrace(PathTraceRequest &request) {
    auto &gpu = *resources_;
    if (!gpu.initialized || gpu.failed || gpu.rendering || !context() || !context()->isValid()) return;
    if (request.start && !prepare_()) return;
    makeCurrent();
    if (QOpenGLContext::currentContext() != context()) return;
    gpu.renderer.advancePathTrace(request, build_);
    doneCurrent();
}

void BgfxViewportSurface::paintGL() {
    auto &gpu = *resources_;
    if (gpu.rendering || !gpu.initialized || gpu.failed) return;
    gpu.clock.attach(this);
    QScopedValueRollback guard(gpu.rendering, true);
    RenderMeasurement frame(&metrics_);
    if (!prepare_()) return;
    if (QOpenGLContext::currentContext() != context()) makeCurrent();
    const QSize pixels = size() * devicePixelRatioF();
    if (pixels.isEmpty() || pixels.width() > 65535 || pixels.height() > 65535) return;
    const int samples = supportedSamples(requestedSamples_, gpu.maxSamples);
    const bool preview = materialPreview_.has_value();
    const auto scene = preview ? RhiViewportFrame{} : build_();
    const auto resourceError = [&](QString reason) {
        if (preview) return;
        if (scene.renderCadScene && leaveRenderMode()) {
            gpu.renderer.releaseRenderMode();
            reason += QStringLiteral(". Ritorno alla vista CAD.");
        }
        reportSceneResourceError(QStringLiteral("bgfx/OpenGL: %1").arg(reason), report_);
    };
    if (!ensureOutput(pixels) || !glass_->beginScene(pixels, size(), samples, gpu.target.idx, !preview)) {
        resourceError(QStringLiteral("destinazione GPU della scena non disponibile"));
        submitBgfxFrame(frame);
        return;
    }
    const bool drawn = preview ? gpu.renderer.drawMaterialPreview(pixels, *materialPreview_)
                               : gpu.renderer.draw(scene, pixels, size(), frame, pathPreview_);
    const bool drew = drawn && glass_->compose();
    if (preview) materialPreviewDrawn_ = drew;
    submitBgfxFrame(frame);
    if (!drew) {
        resourceError(QStringLiteral("risorse della scena insufficienti"));
        return;
    }
    if (!preview) sceneResourceError_ = false;
    // Trasferimento locale tra framebuffer dello stesso contesto.
    auto *gl = context()->extraFunctions();
    gl->glDisable(GL_SCISSOR_TEST);
    gl->glDisable(GL_FRAMEBUFFER_SRGB);
    gl->glBindFramebuffer(GL_READ_FRAMEBUFFER, gpu.output->handle());
    gl->glBindFramebuffer(GL_DRAW_FRAMEBUFFER, defaultFramebufferObject());
    gl->glBlitFramebuffer(0, 0, pixels.width(), pixels.height(), 0, 0, pixels.width(), pixels.height(),
                          GL_COLOR_BUFFER_BIT, GL_NEAREST);
    gl->glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
    gpu.samples = samples;
    gpu.ready = true;
    gpu.pending = true;
    gpu.markFrame(*gl);
    if (!preview) schedulePathPreview(*this);
    frame.complete();
}

void BgfxViewportSurface::releaseResources() {
    auto &gpu = *resources_;
    disconnect(cleanup_);
    gpu.ready = gpu.pending = false;
    gpu.clearFrameFences();
    gpu.fenceDisplay = EGL_NO_DISPLAY;
    if (!gpu.initialized) return;
    const bool needsCurrent = QOpenGLContext::currentContext() != context();
    if (needsCurrent) makeCurrent();
    glass_->clearResources();
    if (bgfx::isValid(gpu.target)) {
        bgfx::destroy(gpu.target);
        gpu.target = BGFX_INVALID_HANDLE;
    }
    gpu.renderer.release();
    bgfx::shutdown();
    gpu.initialized = false;
    gpu.output.reset();
    if (needsCurrent) doneCurrent();
}

void BgfxViewportSurface::fail(const QString &message) {
    resources_->failed = true;
    resources_->ready = resources_->pending = false;
    std::fprintf(stderr, "%s\n", qPrintable(message));
    report_(message);
}

void BgfxViewportSurface::setSceneSampleCount(int samples) {
    if (requestedSamples_ == samples) return;
    requestedSamples_ = samples;
    update();
}

int BgfxViewportSurface::sceneSampleCount() const { return resources_->samples; }
int BgfxViewportSurface::maxSceneSampleCount() const { return resources_->maxSamples; }
bool BgfxViewportSurface::ready() const { return resources_->ready && isValid(); }

#endif

#if defined(FORGECAD_HAS_BGFX_VULKAN) || defined(FORGECAD_HAS_BGFX_METAL) || defined(FORGECAD_HAS_BGFX_D3D11)
namespace {

constexpr int frameLatency = 2;
QPointer<QWidget> bgfxCompositionHost;
int rhiViewportCount = 0;

// bgfx ha uno stato globale. Qt condivide il QRhi fra le schede della stessa
// finestra. Ogni superficie tiene i propri buffer e invia un frame completo
// prima che un'altra scheda riusi gli stessi identificatori di vista.
class BgfxRhiSession {
public:
    static std::shared_ptr<BgfxRhiSession> acquire(QRhi *rhi, bgfx::Init &init) {
        static std::weak_ptr<BgfxRhiSession> current;
        if (auto existing = current.lock())
            return existing->rhi_ == rhi ? existing : nullptr;

        auto session = std::make_shared<BgfxRhiSession>(rhi);
        init.callback = &session->callbacks_;
        init.fallback = false;
        init.profile = RenderMetrics::gpuTimingRequested();
        init.swapChain = offscreenSize({0, 0});
        init.swapChain.maxFrameLatency = frameLatency;
        // I submit sono sul thread GUI e nell'ordine della coda di Qt.
        bgfx::renderFrame();
        session->initialized_ = bgfx::init(init);
        if (!session->initialized_ || !(bgfx::getCaps()->supported & BGFX_CAPS_TEXTURE_EXTERNAL))
            return nullptr;
        if (init.type == bgfx::RendererType::Direct3D11
            && bgfx::getInternalData()->context != init.platformData.context)
            return nullptr;
        if (init.type == bgfx::RendererType::Vulkan) {
            const auto *caps = bgfx::getCaps();
            if (bgfx::getInternalData()->context != init.platformData.context
                || caps->vendorId != init.vendorId || caps->deviceId != init.deviceId)
                return nullptr;
        }
        current = session;
        return session;
    }

    explicit BgfxRhiSession(QRhi *rhi) : rhi_(rhi) {}
    ~BgfxRhiSession() {
        if (initialized_) bgfx::shutdown();
    }

private:
    QRhi *rhi_;
    BgfxCallbacks callbacks_;
    bool initialized_ = false;
};

class BgfxRhiViewportSurface final : public QRhiWidget, public BgfxViewport {
    auto withImmediateContext(QRhiCommandBuffer *commands) {
        // Qt esegue i comandi pendenti prima che bgfx usi l'immediate context
        // D3D11 e invalida il proprio stato di pipeline al rientro.
        const bool sharedContext = api() == Api::Direct3D11;
        if (sharedContext) commands->beginExternal();
        return qScopeGuard([commands, sharedContext] {
            if (sharedContext) commands->endExternal();
        });
    }

public:
    BgfxRhiViewportSurface(Api api, QWidget *compositionHost, ViewportRhiWidget::PrepareFrame prepare,
                           ViewportRhiWidget::BuildFrame build, ViewportRhiWidget::ReportDevice report,
                           Submitted submitted, RenderMetrics &metrics, QWidget *parent, bool requireNvidia)
        : QRhiWidget(parent), prepare_(std::move(prepare)), build_(std::move(build)),
          report_(std::move(report)), metrics_(metrics), requireNvidia_(requireNvidia) {
        bgfxCompositionHost = compositionHost;
        ++rhiViewportCount;
        setApi(api);
        setAutoRenderTarget(false);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        connect(this, &QRhiWidget::frameSubmitted, this, [this, submit = std::move(submitted)] {
            if (std::exchange(pending_, false)) submit();
        });
        connect(this, &QRhiWidget::renderFailed, this, [this] {
            fail(QStringLiteral("composizione Qt non disponibile"));
        });
    }

    ~BgfxRhiViewportSurface() override {
        releaseResources();
        if (--rhiViewportCount == 0) bgfxCompositionHost.clear();
    }

    void setSceneSampleCount(int samples) override {
        if (requestedSamples_ == samples) return;
        requestedSamples_ = samples;
        update();
    }
    int sceneSampleCount() const override { return sceneSamples_; }
    int maxSceneSampleCount() const override { return maxSamples_; }
    bool ready() const override { return ready_; }
    QImage capture() override { return grabFramebuffer(); }
    BgfxGlassCompositor &glass() override { return glass_; }

    std::optional<ViewportMemory> memoryUsage() const override {
        if (!session_) return std::nullopt;
        ViewportMemory memory;
        memory.meshBytes = renderer_.meshBytes();
        memory.sceneBytes = glass_.sceneTextureBytes();
        memory.blurBytes = glass_.blurTextureBytes();
        const auto textureBytes = [](const QRhiTexture *texture) -> std::uint64_t {
            if (!texture) return 0;
            const auto size = texture->pixelSize();
            return std::uint64_t(size.width()) * size.height() * 4u;
        };
        memory.compositionBytes = textureBytes(output_.get()) + textureBytes(colorTexture());
#ifdef FORGECAD_HAS_BGFX_VULKAN
        if (vulkanGetMemoryProperties_) {
            VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{};
            budget.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
            VkPhysicalDeviceMemoryProperties2 memoryProperties{};
            memoryProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
            memoryProperties.pNext = &budget;
            vulkanGetMemoryProperties_(vulkanPhysicalDevice_, &memoryProperties);
            GraphicsMemoryBudget local{GraphicsMemoryBudget::Kind::VulkanLocal, 0, 0};
            const auto &properties = memoryProperties.memoryProperties;
            for (std::uint32_t i = 0; i < properties.memoryHeapCount; ++i) {
                if (!(properties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)) continue;
                local.usedBytes += budget.heapUsage[i];
                local.budgetBytes += budget.heapBudget[i];
            }
            if (local.budgetBytes) memory.device = local;
        }
#endif
#ifdef FORGECAD_HAS_BGFX_METAL
        if (metalDevice_) memory.device = bgfxMetalMemory(metalDevice_);
#endif
        return memory;
    }

protected:
    void hideEvent(QHideEvent *event) override {
        // Il filtro della scheda nascosta non deve intercettare il callback
        // richiesto dalla prossima scheda sulla stessa finestra Wayland.
        clock_.detach();
        QRhiWidget::hideEvent(event);
    }

    void paintEvent(QPaintEvent *event) override {
        if (painting_) return;
        QScopedValueRollback guard(painting_, true);
        if (prepare_()) QRhiWidget::paintEvent(event);
    }

    void initialize(QRhiCommandBuffer *commands) override {
        if (session_ || failed_) return;
        bgfx::Init init;
        QString adapter;
        if (!configureDevice(init, adapter)) {
            fail(QStringLiteral("dispositivo o coda Qt incompatibili con l’import bgfx"));
            return;
        }
        const auto external = withImmediateContext(commands);
        session_ = BgfxRhiSession::acquire(rhi(), init);
        if (!session_) {
            fail(QStringLiteral("import del dispositivo Qt o della texture non disponibile"));
            return;
        }
        maxSamples_ = BgfxGlassCompositor::supportedSampleCount(8);
        if (!maxSamples_ || !renderer_.initialize()) {
            fail(QStringLiteral("formato, MSAA o shader non disponibili"));
            return;
        }
        report_(QStringLiteral("bgfx %1 | %2 | texture GPU condivisa")
                    .arg(ViewportRhiWidget::apiName(api()), adapter));
    }

    void runPathTrace(PathTraceRequest &request) override {
        if (!session_ || failed_) return;
        if (request.start && !prepare_()) return;
        if (api() == Api::Direct3D11) {
            // Riutilizza la stessa sezione esterna del contesto immediato D3D.
            QScopedValueRollback guard(pathTraceRequest_, &request);
            grabFramebuffer();
        } else {
            renderer_.advancePathTrace(request, build_);
        }
    }

    void render(QRhiCommandBuffer *commands) override {
        if (!session_ || failed_) return;
        if (pathTraceRequest_) {
            const auto external = withImmediateContext(commands);
            renderer_.advancePathTrace(*pathTraceRequest_, build_);
            return;
        }
        if (!painting_ && !prepare_()) return;
        if (api() == Api::Vulkan && isVisible()
            && QGuiApplication::platformName().startsWith(QStringLiteral("wayland"))) clock_.attach(this);
        RenderMeasurement frame(&metrics_);
        auto *destination = colorTexture();
        if (!destination || destination->format() != QRhiTexture::RGBA8 || destination->sampleCount() != 1) {
            fail(QStringLiteral("texture di composizione Qt incompatibile"));
            return;
        }
        const QSize pixels = destination->pixelSize();
        const int samples = BgfxGlassCompositor::supportedSampleCount(requestedSamples_);
        if (!renderScene(commands, pixels, samples, frame)) return;
        copyToQt(commands, *destination);
        sceneSamples_ = samples;
        ready_ = pending_ = true;
        frame.complete();
    }

    void releaseResources() override {
        clock_.detach();
        ready_ = pending_ = failed_ = false;
        if (!session_) return;
        glass_.clearResources();
        discardTarget();
        renderer_.release();
        if (session_.use_count() == 1) {
            session_.reset();
            waitForQueue();
        } else {
            // Le viste delle altre schede continuano a usare la sessione.
            flushRetiredResources();
            session_.reset();
        }
        output_.reset();
    }

private:
    bool renderScene(QRhiCommandBuffer *commands, const QSize &pixels, int samples, RenderMeasurement &frame) {
        const auto external = withImmediateContext(commands);
        const bool preview = materialPreview_.has_value();
        const auto scene = preview ? RhiViewportFrame{} : build_();
        const auto resourceError = [&](QString reason) {
            if (preview) return;
            if (scene.renderCadScene && leaveRenderMode()) {
                renderer_.releaseRenderMode();
                reason += QStringLiteral(". Ritorno alla vista CAD.");
            }
            reportSceneResourceError(QStringLiteral("bgfx/%1: %2").arg(ViewportRhiWidget::apiName(api()), reason), report_);
        };
        if (!ensureOutput(pixels) || !samples || !glass_.beginScene(pixels, size(), samples, target_.idx, !preview)) {
            resourceError(QStringLiteral("framebuffer condiviso non disponibile"));
            submitBgfxFrame(frame);
            return false;
        }
        const bool drawn = preview ? renderer_.drawMaterialPreview(pixels, *materialPreview_)
                                   : renderer_.draw(scene, pixels, size(), frame, pathPreview_);
        const bool drew = drawn && glass_.compose();
        if (preview) materialPreviewDrawn_ = drew;
        submitBgfxFrame(frame);
        if (!preview) {
            if (drew) {
                sceneResourceError_ = false;
                schedulePathPreview(*this);
            } else {
                resourceError(QStringLiteral("risorse della scena insufficienti"));
            }
        }
        return drew;
    }

    bool configureDevice(bgfx::Init &init, QString &name) {
#ifdef FORGECAD_HAS_BGFX_D3D11
        if (api() == Api::Direct3D11) {
            const auto *handles = static_cast<const QRhiD3D11NativeHandles *>(rhi()->nativeHandles());
            if (!handles || !handles->dev || !handles->context) return false;
            ID3D11DeviceContext *immediate = nullptr;
            static_cast<ID3D11Device *>(handles->dev)->GetImmediateContext(&immediate);
            if (!immediate) return false;
            const bool sharedContext = immediate == handles->context;
            immediate->Release();
            if (!sharedContext) return false;
            init.type = bgfx::RendererType::Direct3D11;
            init.platformData.context = handles->dev;
            name = QString::fromUtf8(rhi()->driverInfo().deviceName);
            return true;
        }
#endif
#ifdef FORGECAD_HAS_BGFX_VULKAN
        if (api() == Api::Vulkan) {
            const auto *handles = static_cast<const QRhiVulkanNativeHandles *>(rhi()->nativeHandles());
            if (!handles || !handles->inst || !handles->dev || !handles->physDev || !handles->gfxQueue) return false;
            auto *functions = handles->inst->functions();
            VkPhysicalDeviceProperties adapter{};
            functions->vkGetPhysicalDeviceProperties(handles->physDev, &adapter);
            if (requireNvidia_ && adapter.vendorID != 0x10de) return false;
            if (handles->inst->apiVersion() < QVersionNumber(1, 1) || adapter.apiVersion < VK_API_VERSION_1_1
                || !acceptsQtQueue(*handles, adapter)) return false;
            init.type = bgfx::RendererType::Vulkan;
            init.vendorId = std::uint16_t(adapter.vendorID);
            init.deviceId = std::uint16_t(adapter.deviceID);
            init.platformData.context = handles->dev;
            vulkanFunctions_ = handles->inst->deviceFunctions(handles->dev);
            vulkanQueue_ = handles->gfxQueue;
            vulkanPhysicalDevice_ = handles->physDev;
            vulkanGetMemoryProperties_ = vulkanMemoryBudgetQuery(*handles);
            name = QString::fromUtf8(adapter.deviceName);
            return true;
        }
#endif
#ifdef FORGECAD_HAS_BGFX_METAL
        if (!setupBgfxMetalDevice(*rhi(), init, name)) return false;
        metalQueue_ = init.platformData.queue;
        metalDevice_ = init.platformData.context;
        return true;
#else
        return false;
#endif
    }

#ifdef FORGECAD_HAS_BGFX_VULKAN
    static PFN_vkGetPhysicalDeviceMemoryProperties2 vulkanMemoryBudgetQuery(const QRhiVulkanNativeHandles &handles) {
        auto *functions = handles.inst->functions();
        std::uint32_t count = 0;
        if (functions->vkEnumerateDeviceExtensionProperties(handles.physDev, nullptr, &count, nullptr) != VK_SUCCESS)
            return nullptr;
        std::vector<VkExtensionProperties> extensions(count);
        if (functions->vkEnumerateDeviceExtensionProperties(handles.physDev, nullptr, &count, extensions.data()) != VK_SUCCESS)
            return nullptr;
        const auto supported = std::any_of(extensions.cbegin(), extensions.cend(), [](const auto &extension) {
            return std::strcmp(extension.extensionName, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME) == 0;
        });
        return supported ? reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties2>(
            handles.inst->getInstanceProcAddr("vkGetPhysicalDeviceMemoryProperties2")) : nullptr;
    }

    static bool acceptsQtQueue(const QRhiVulkanNativeHandles &handles, const VkPhysicalDeviceProperties &adapter) {
        auto *functions = handles.inst->functions();
        std::uint32_t count = 0;
        if (functions->vkEnumeratePhysicalDevices(handles.inst->vkInstance(), &count, nullptr) != VK_SUCCESS) return false;
        std::vector<VkPhysicalDevice> devices(count);
        if (functions->vkEnumeratePhysicalDevices(handles.inst->vkInstance(), &count, devices.data()) != VK_SUCCESS) return false;
        int matchingAdapters = 0;
        for (auto device : devices) {
            VkPhysicalDeviceProperties candidate{};
            functions->vkGetPhysicalDeviceProperties(device, &candidate);
            if (candidate.vendorID == adapter.vendorID && candidate.deviceID == adapter.deviceID) ++matchingAdapters;
        }
        if (matchingAdapters != 1 || handles.gfxQueueIdx != 0) return false;
        functions->vkGetPhysicalDeviceQueueFamilyProperties(handles.physDev, &count, nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        functions->vkGetPhysicalDeviceQueueFamilyProperties(handles.physDev, &count, families.data());
        // Lo SDK bgfx seleziona la prima famiglia con graphics+compute e la coda 0.
        constexpr VkQueueFlags required = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
        const auto family = std::find_if(families.cbegin(), families.cend(), [](const auto &queue) {
            return queue.queueCount && (queue.queueFlags & required) == required;
        });
        return family != families.cend() && std::distance(families.cbegin(), family) == handles.gfxQueueFamilyIdx;
    }

    void copyVulkanToQt(QRhiCommandBuffer *commands, QRhiTexture &destination) {
        const auto nativeDestination = destination.nativeTexture();
        const auto source = VkImage(output_->nativeTexture().object);
        const auto target = VkImage(nativeDestination.object);
        const auto previous = VkImageLayout(nativeDestination.layout);
        commands->beginExternal();
        const auto *handles = static_cast<const QRhiVulkanCommandBufferNativeHandles *>(commands->nativeHandles());
        const auto command = handles->commandBuffer;
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageMemoryBarrier barriers[2]{};
        for (auto &barrier : barriers) {
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.subresourceRange = range;
        }
        // bgfx consegna le immagini importate in GENERAL dopo il submit.
        barriers[0].image = source;
        barriers[0].oldLayout = barriers[0].newLayout = VK_IMAGE_LAYOUT_GENERAL;
        barriers[0].srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        barriers[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barriers[1].image = target;
        barriers[1].oldLayout = previous;
        barriers[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barriers[1].srcAccessMask = (previous == VK_IMAGE_LAYOUT_UNDEFINED || previous == VK_IMAGE_LAYOUT_PREINITIALIZED)
            ? 0 : VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        barriers[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vulkanFunctions_->vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 2, barriers);
        const VkImageSubresourceLayers layer{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        const auto pixels = destination.pixelSize();
        const VkImageCopy copy{layer, {}, layer, {}, {std::uint32_t(pixels.width()), std::uint32_t(pixels.height()), 1}};
        vulkanFunctions_->vkCmdCopyImage(command, source, VK_IMAGE_LAYOUT_GENERAL, target,
                                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        // La prossima scrittura bgfx segue la lettura Qt sulla stessa coda.
        barriers[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        barriers[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        barriers[1].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barriers[1].newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barriers[1].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barriers[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;
        vulkanFunctions_->vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                | VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 2, barriers);
        commands->endExternal();
        destination.setNativeLayout(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }

#endif

    void waitForQueue() {
#ifdef FORGECAD_HAS_BGFX_VULKAN
        if (api() == Api::Vulkan) {
            vulkanFunctions_->vkQueueWaitIdle(vulkanQueue_);
            return;
        }
#endif
#ifdef FORGECAD_HAS_BGFX_METAL
        drainBgfxMetalQueue(metalQueue_);
#endif
    }

    void discardTarget() {
        if (!bgfx::isValid(target_)) return;
        bgfx::destroy(target_);
        target_ = BGFX_INVALID_HANDLE;
    }

    void flushRetiredResources() {
        // La texture è di Qt. Smaltisce gli accessi e le viste di bgfx
        // prima di liberare o sostituire quella texture.
        for (int i = 0; i <= frameLatency; ++i) bgfx::frame(BGFX_FRAME_FLUSH);
        waitForQueue();
    }

    bool ensureOutput(const QSize &pixels) {
        if (output_ && output_->pixelSize() == pixels) return true;
        if (pixels.isEmpty() || pixels.width() > 65535 || pixels.height() > 65535) return false;
        if (output_) {
            glass_.detachOutput();
            discardTarget();
            flushRetiredResources();
            output_.reset();
        }
        std::unique_ptr<QRhiTexture> output(rhi()->newTexture(QRhiTexture::RGBA8, pixels, 1,
            QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
        if (!output->create()) return false;
        const auto color = bgfx::createTexture2D(std::uint16_t(pixels.width()), std::uint16_t(pixels.height()),
            false, 1, bgfx::TextureFormat::RGBA8, BGFX_TEXTURE_RT, nullptr, output->nativeTexture().object);
        if (!bgfx::isValid(color)) return false;
        target_ = bgfx::createFrameBuffer(1, &color, true);
        if (!bgfx::isValid(target_)) {
            bgfx::destroy(color);
            flushRetiredResources();
            return false;
        }
        output_ = std::move(output);
        return true;
    }

    void copyToQt(QRhiCommandBuffer *commands, QRhiTexture &destination) {
#ifdef FORGECAD_HAS_BGFX_VULKAN
        if (api() == Api::Vulkan) {
            copyVulkanToQt(commands, destination);
            return;
        }
#endif
        // Metal usa la stessa command queue. D3D11 registra la copia sullo
        // stesso immediate context dopo il submit di bgfx.
        auto *copy = rhi()->nextResourceUpdateBatch();
        copy->copyTexture(&destination, output_.get());
        commands->resourceUpdate(copy);
    }

    void fail(const QString &reason) {
        if (failed_) return;
        failed_ = true;
        ready_ = pending_ = false;
        const auto message = QStringLiteral("bgfx/%1: %2").arg(ViewportRhiWidget::apiName(api()), reason);
        qWarning("%s", qPrintable(message));
        report_(message);
    }

    ViewportRhiWidget::PrepareFrame prepare_;
    ViewportRhiWidget::BuildFrame build_;
    PathTraceRequest *pathTraceRequest_ = nullptr;
    ViewportRhiWidget::ReportDevice report_;
    RenderMetrics &metrics_;
    BgfxFrameClock clock_;
    BgfxSceneRenderer renderer_;
    BgfxGlassCompositor glass_;
    std::shared_ptr<BgfxRhiSession> session_;
    std::unique_ptr<QRhiTexture> output_;
    bgfx::FrameBufferHandle target_ = BGFX_INVALID_HANDLE;
#ifdef FORGECAD_HAS_BGFX_VULKAN
    QVulkanDeviceFunctions *vulkanFunctions_ = nullptr;
    VkQueue vulkanQueue_ = VK_NULL_HANDLE;
    VkPhysicalDevice vulkanPhysicalDevice_ = VK_NULL_HANDLE;
    PFN_vkGetPhysicalDeviceMemoryProperties2 vulkanGetMemoryProperties_ = nullptr;
#endif
#ifdef FORGECAD_HAS_BGFX_METAL
    void *metalQueue_ = nullptr;
    void *metalDevice_ = nullptr;
#endif
    [[maybe_unused]] const bool requireNvidia_;
    int requestedSamples_ = 1, sceneSamples_ = 1, maxSamples_ = 8;
    bool painting_ = false, ready_ = false, pending_ = false, failed_ = false;
};

}
#endif

QWidget *BgfxViewport::create(const QByteArray &request, [[maybe_unused]] QWidget *compositionHost,
                             ViewportRhiWidget::PrepareFrame prepare, ViewportRhiWidget::BuildFrame build,
                             ViewportRhiWidget::ReportDevice report, Submitted submitted,
                             RenderMetrics &metrics, QWidget *parent, [[maybe_unused]] bool requireNvidia) {
#ifdef FORGECAD_HAS_BGFX_EGL
    const bool wayland = QGuiApplication::platformName().startsWith(QStringLiteral("wayland"));
    if (request == "bgfx" && wayland && !eglViewportInUse)
        return new BgfxViewportSurface(std::move(prepare), std::move(build), std::move(report),
                                       std::move(submitted), metrics, parent);
#endif
#if defined(FORGECAD_HAS_BGFX_VULKAN) || defined(FORGECAD_HAS_BGFX_METAL) || defined(FORGECAD_HAS_BGFX_D3D11)
    // Il dialogo Apri è una finestra Qt distinta e possiede un altro device.
    // La sua anteprima usa il renderer QRhi nativo della stessa API.
    if (qobject_cast<QDialog *>(compositionHost) || (rhiViewportCount && bgfxCompositionHost != compositionHost))
        return nullptr;
    auto api = QRhiWidget::Api::OpenGL;
#ifdef FORGECAD_HAS_BGFX_VULKAN
    if (request == "bgfx-vulkan" && (wayland || QGuiApplication::platformName() == QStringLiteral("xcb")))
        api = QRhiWidget::Api::Vulkan;
#endif
#ifdef FORGECAD_HAS_BGFX_METAL
    if (request == "bgfx-metal" && QGuiApplication::platformName() == QStringLiteral("cocoa"))
        api = QRhiWidget::Api::Metal;
#endif
#ifdef FORGECAD_HAS_BGFX_D3D11
    if (request == "bgfx-d3d11" && QGuiApplication::platformName() == QStringLiteral("windows"))
        api = QRhiWidget::Api::Direct3D11;
#endif
    if (api != QRhiWidget::Api::OpenGL)
        return new BgfxRhiViewportSurface(api, compositionHost, std::move(prepare), std::move(build), std::move(report),
                                          std::move(submitted), metrics, parent, requireNvidia);
#endif
    return nullptr;
}

}

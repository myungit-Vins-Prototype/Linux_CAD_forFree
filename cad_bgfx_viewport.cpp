#include "cad_bgfx_viewport.h"
#include "cad_bgfx_material_preview.h"
#include "cad_bgfx_glass.h"
#include "cad_bgfx_path_trace.h"
#include "cad_render_metrics.h"
#ifdef FORGECAD_HAS_BGFX_D3D11
#include "cad_d3d11_memory.h"
#endif
#include "cad_mesh_upload_budget.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QGuiApplication>
#include <QPainter>
#include <QPointer>
#include <QScopedValueRollback>
#include <QScreen>
#include <QTimer>
#include <QWidget>
#include <QWindow>
#include <QtMath>

#ifdef FORGECAD_BGFX_VULKAN_DEVICE_INFO
#include <QVulkanFunctions>
#include <QVulkanInstance>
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
        requestFrame();
    return std::move(request.progress);
}

void BgfxViewport::setPathTracePreview(int bounces, TraceMode mode, int caustics, int abbe) {
    pathPreview_ = {};
    pathPreview_.bounces = bounces;
    pathPreview_.mode = mode;
    pathPreview_.caustics = caustics;
    pathPreview_.abbe = abbe;
    requestFrame();
}

void BgfxViewport::setRenderModeFallback(std::function<bool()> fallback) {
    renderModeFallback_ = std::move(fallback);
}

bool BgfxViewport::leaveRenderMode() {
    return renderModeFallback_ && renderModeFallback_();
}

void BgfxViewport::reportSceneResourceError(const QString &message, const BgfxViewport::ReportDevice &report) {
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
        if (pathPreview_.bounces && surface.isVisible()) requestFrame();
    };
    QTimer::singleShot(pathPreview_.refreshMs, &surface, refresh);
}

namespace {
using Pass = ViewportFrame::Pass;
using Vertex = ViewportFrame::Vertex;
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

std::uint64_t drawState(Pass pass, bool sketchThroughBodies) {
    const bool depthOnly = pass == Pass::DepthOnly || pass == Pass::PreviewDepth;
    const bool lines = pass == Pass::Guides || pass == Pass::Edges || pass == Pass::PreviewEdges
        || pass == Pass::AnalysisLines || pass == Pass::Overlay;
    const bool depthTest = depthOnly || pass == Pass::Faces || pass == Pass::TransparentFaces
        || pass == Pass::PreviewFaces || pass == Pass::AnalysisFaces || pass == Pass::HighlightFaces
        || pass == Pass::AnalysisLines || pass == Pass::AnalysisBorders || pass == Pass::Edges
        || pass == Pass::PreviewEdges || pass == Pass::SectionCap || pass == Pass::ExtractedEdges
        || (pass == Pass::SketchStrokes && !sketchThroughBodies);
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
std::uint32_t flushBgfxFrame(RenderMeasurement &frame) {
    const auto started = frame.active() ? RenderMetrics::Clock::now() : RenderMetrics::Clock::time_point{};
    const auto submitted = bgfx::frame(BGFX_FRAME_FLUSH);
    if (frame.active()) {
        auto &submitUs = frame.sample().submitCallUs;
        submitUs = qMax<std::int64_t>(0, submitUs) + std::chrono::duration_cast<std::chrono::microseconds>(
            RenderMetrics::Clock::now() - started).count();
    }
    return submitted;
}

struct StaticUploads {
    RenderMeasurement &frame;
    std::uint64_t budget;
    std::uint64_t pending = 0;

    std::function<std::optional<GraphicsMemoryBudget>()> query{};
    MeshUploadWindow window{};

    void advance() {
        flushBgfxFrame(frame);
        pending = 0;
    }

    bool reserve(std::uint64_t bytes) {
        return !query || window.reserve(bytes, query, [this] { advance(); });
    }

    void beforeUpload(std::uint64_t bytes) {
        if (!budget) return;
        if (pending && pending + bytes > budget) advance();
        pending += bytes;
    }
};

bool samePreviewScene(const ViewportFrame &a, const ViewportFrame &b) {
    if (!a.renderAssets.sameAppearance(b.renderAssets) || a.renderTextureProjection != b.renderTextureProjection
        || a.renderAssets.lights->size() != b.renderAssets.lights->size()) return false;
    const auto &aFaces = a.geometry[size_t(Pass::Faces)];
    const auto &bFaces = b.geometry[size_t(Pass::Faces)];
    return std::equal(aFaces.cbegin(), aFaces.cend(), bFaces.cbegin(), bFaces.cend(),
                      [](const auto &x, const auto &y) { return x.key == y.key; })
        && std::equal(a.renderMaterials.cbegin(), a.renderMaterials.cend(), b.renderMaterials.cbegin(), b.renderMaterials.cend(),
            [](const auto &x, const auto &y) {
                return x.color == y.color && x.metallic == y.metallic && x.roughness == y.roughness
                    && x.opacity == y.opacity && x.ior == y.ior && x.solid == y.solid && x.texture == y.texture;
            });
}

QVector<Vertex> packStrokes(const QVector<Vertex> &lines, ViewportFrame::Material material) {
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
                return total + entry.second.bytes;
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
            destroyBuffers(entry.second, nullptr);
        }
        cache_.clear();
        for (auto &pages:assemblyPages_) pages.clear();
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

    bool finalTraceActive() const { return finalTraceActive_; }

    void advancePathTrace(PathTraceRequest &request, const BgfxViewport::BuildFrame &build) {
        if (request.start) finalTraceActive_ = true;
        pathTracer_.advance(request, build);
        if (request.cancel || request.progress.finished || !request.progress.error.isEmpty())
            finalTraceActive_ = false;
    }

    bool drawMaterialPreview(const QSize &pixels, const MaterialPreviewOptions &options) {
        return materialPreview_.draw(pixels, options);
    }

    bool draw(const ViewportFrame &frame, QSize pixels, QSize logicalSize, RenderMeasurement &measurement,
              BgfxPathPreviewState &preview,
              std::function<std::optional<GraphicsMemoryBudget>()> query = {}) {
        budgetExceeded_ = false;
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
        uploads.query = std::move(query);
        std::vector<Buffer *> missing;
        for (std::size_t index = 0; index < frame.geometry.size(); ++index) {
            const Pass pass = Pass(index);
            auto &buffers = drawBuffers_[index];
            buffers.clear();
            if (pass == Pass::SectionCap || (pass == Pass::SectionMask && cap.isEmpty())) continue;
            const auto &items=frame.geometry[index];
            auto &pages=assemblyPages_[index];
            qsizetype page=0;
            for (qsizetype i=0;i<items.size();) {
                const auto &first=items.at(i);
                auto end=i+1;
                float edgeBias = first.edgeBias;
                if (first.assemblyGroup>=0 && !first.indexed.indices) {
                    // Limita le copie temporanee e lo spazio di staging bgfx.
                    constexpr qsizetype capacity=4*1024*1024/sizeof(Vertex);
                    auto vertices=first.assemblyVertices;
                    while (end<items.size()) {
                        const auto &next=items.at(end);
                        if (next.indexed.indices || next.assemblyGroup!=first.assemblyGroup || next.key.source!=first.key.source
                            || next.assemblyVertices>capacity-vertices) break;
                        vertices+=next.assemblyVertices;
                        edgeBias = std::max(edgeBias, next.edgeBias);
                        ++end;
                    }
                }
                const auto *geometry=&first;
                if (end>i+1) {
                    if (pages.size()==page) pages.append(AssemblyPage{});
                    geometry=&pages[page++].resolve(items,i,end);
                }
                // I puntatori agli elementi restano validi anche dopo un rehash.
                auto [it, added] = cache_.try_emplace(geometry->key, *geometry);
                auto &entry = it->second;
                entry.used = serial_;
                if (added) {
                    missing.push_back(&entry);
                    if (metrics) ++metrics->meshMisses;
                } else if (metrics) ++metrics->meshHits;
                buffers.push_back({&entry,first.model,edgeBias});
                i=end;
            }
            pages.resize(page);
        }

        // Prima individua il riuso dell’intero frame, poi ritira la vecchia
        // qualità. Evita la sovrapposizione di due scene da vari GiB.
        const auto retired = retireBuffers(metrics);
        if (!missing.empty() && retired && uploads.query) {
            uploads.window.retired(retired);
            // Conserva il drenaggio iniziale per i grandi cambi di scena.
            // La finestra avanza ancora solo se manca spazio per un buffer.
            if (retired >= 64ull * 1024 * 1024)
                for (int i = 0; i < 3; ++i) uploads.advance();
        }
        for (auto *entry : missing) {
            if (!upload(*entry, metrics, uploads)) {
                // Non pubblicare né trattenere una scena parziale.
                for (auto *item : missing) item->used = serial_ - 1;
                for (auto &list : drawBuffers_) list.clear();
                retireBuffers(metrics);
                return false;
            }
        }
        for (auto &list : drawBuffers_)
            list.erase(std::remove_if(list.begin(), list.end(), [](const Draw &d) { return !d.entry->size; }), list.end());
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
        // Gli schizzi mantengono lo scostamento subpixel anche dopo i bordi.
        const float depthBias = 2.f * depthBiasPixels * dy * std::abs(projection(2, 2) / projection(1, 1));
        const float edgeWidth = frame.faceEdgeWidth;
        const QVector4D scales(dx * edgeWidth, dy * edgeWidth, depthBias, (edgeWidth + 1.f) / edgeWidth);
        bgfx::setUniform(strokeScale_, &scales);
        float currentBias = depthBias;
        const auto submit = [&](Pass pass, std::uint32_t vertices, bool faceStroke = false, float edgeBias = 0.f) {
            if (faceStroke || pass == Pass::SketchStrokes) {
                const float bias = faceStroke ? edgeBias * std::abs(projection(2, 2)) : depthBias;
                if (bias != currentBias) {
                    auto adjusted = scales;
                    adjusted.setZ(bias);
                    bgfx::setUniform(strokeScale_, &adjusted);
                    currentBias = bias;
                }
            }
            const auto state = drawState(pass, frame.sketchThroughBodies);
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
            for (const auto &[entry,model,edgeBias] : drawBuffers_[index]) {
                // submit azzera la trasformazione. La posa appartiene alla chiamata,
                // non al buffer condiviso fra istanze e passate.
                if (model>=0) bgfx::setTransform(frame.assemblyModels.at(model).constData());
                bgfx::setVertexBuffer(0, entry->buffer);
                if (bgfx::isValid(entry->indices)) bgfx::setIndexBuffer(entry->indices);
                submit(pass, entry->size, isFaceStroke(entry->geometry.key), edgeBias);
                if (pass == Pass::SectionMask) submitBatch(Pass::SectionCap, cap);
            }
            if (pass == Pass::SketchStrokes)
                submitBatch(pass, packStrokes(frame.batches[index], ViewportFrame::Material::SketchStroke));
            else
                submitBatch(pass, frame.batches[index]);
        }
        return complete;
    }

    bool budgetExceeded() const { return budgetExceeded_; }

private:
    bool budgetExceeded_ = false;
    std::uint64_t retireBuffers(RenderCounters *metrics) {
        std::uint64_t retired = 0;
        for (auto it = cache_.begin(); it != cache_.end();) {
            if (it->second.used == serial_) {
                ++it;
                continue;
            }
            retired += it->second.bytes;
            destroyBuffers(it->second, metrics);
            it = cache_.erase(it);
        }
        return retired;
    }

    bool drawCad(const ViewportFrame &frame, QSize pixels, const QMatrix4x4 &projection, RenderCounters *metrics) {
        const auto &buffers = drawBuffers_[size_t(Pass::Faces)];
        if (buffers.size() != size_t(frame.renderMaterials.size())) return false;
        QVector3D minimum, maximum;
        if (!buffers.empty()) {
            minimum = buffers.front().entry->minimum;
            maximum = buffers.front().entry->maximum;
        }
        std::vector<BgfxMaterialPreview::Body> bodies;
        bodies.reserve(buffers.size());
        for (size_t i = 0; i < buffers.size(); ++i) {
            const auto &buffer = *buffers[i].entry;
            growBounds(buffer.minimum, minimum, maximum);
            growBounds(buffer.maximum, minimum, maximum);
            const auto &m = frame.renderMaterials.at(qsizetype(i));
            bodies.push_back({buffer.buffer, {}, m.color, m.metallic, m.roughness, m.opacity,
                              (buffer.minimum + buffer.maximum) * .5f, m.solid, m.texture, m.ior, {}, buffer.indices});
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

    // I vertici contengono già colore e materiale. Non mescolare passate
    // o tipi di primitiva. Le sezioni stencil restano separate per solido.
    struct AssemblyPage {
        using Geometry=ViewportFrame::Geometry;
        QVector<Geometry> sources;
        Geometry combined{};
        const Geometry &resolve(const QVector<Geometry> &items,qsizetype begin,qsizetype end) {
            if (sources.size()==end-begin && std::equal(sources.cbegin(),sources.cend(),items.cbegin()+begin,
                    [](const Geometry &a,const Geometry &b){ return a.key==b.key; })) return combined;
            sources=items.sliced(begin,end-begin);
            auto key=sources.first().key;
            // Il pack conservato nella cache possiede anche l'array che dà
            // identità alla pagina. Non serve duplicare la mesh compressa in RAM.
            key.data={sources.constData(),nullptr,nullptr};
            combined={key,[parts=sources] {
                QVector<Vertex> packed;
                qsizetype count=0;
                for (const auto &part:parts) count+=part.assemblyVertices;
                if (isFaceStroke(parts.first().key)) count/=3;
                packed.reserve(count);
                for (const auto &part:parts) packed+=part.pack();
                return packed;
            }};
            return combined;
        }
    };
    std::array<QVector<AssemblyPage>,std::size_t(Pass::Count)> assemblyPages_;
    struct Buffer {
        ViewportFrame::Geometry geometry;
        explicit Buffer(const ViewportFrame::Geometry &source) : geometry(source) {}
        bgfx::VertexBufferHandle buffer = BGFX_INVALID_HANDLE;
        bgfx::IndexBufferHandle indices = BGFX_INVALID_HANDLE;
        std::uint32_t size = 0; // angoli logici, anche con buffer indicizzato
        std::uint64_t used = 0, bytes = 0;
        QVector3D minimum, maximum;
    };

    static void destroyBuffers(const Buffer &entry, RenderCounters *metrics) {
        if (bgfx::isValid(entry.buffer)) {
            bgfx::destroy(entry.buffer);
            if (metrics) ++metrics->retiredBuffers;
        }
        if (bgfx::isValid(entry.indices)) {
            bgfx::destroy(entry.indices);
            if (metrics) ++metrics->retiredBuffers;
        }
    }

    static bool isFaceStroke(const ViewportFrame::GeometryKey &key) {
        return key.source == ViewportFrame::GeometryKey::Source::FaceEdges;
    }

    bool upload(Buffer &entry, RenderCounters *metrics, StaticUploads &uploads) {
        const auto &geometry = entry.geometry;
        const auto &key = geometry.key;
        const auto &view = geometry.indexed;
        // Il displacement modifica la topologia. Le facce filtrate, le
        // normali separate e le pagine di assieme mantengono il pack originale.
        const bool indexed = view.indices && !key.heightMap && key.face < 0
            && (view.width == 2 || (bgfx::getCaps()->supported & BGFX_CAPS_INDEX32));
        QVector<Vertex> packed;
        if (!indexed) {
            packed = geometry.pack();
            if (isFaceStroke(key)) packed = packStrokes(packed, ViewportFrame::Material::FaceEdge);
        }
        const auto vertexBytes = std::uint64_t(indexed ? view.points : packed.size()) * sizeof(Vertex);
        const auto indexBytes = indexed ? view.indexBytes() : 0;
        constexpr auto maxBytes = std::numeric_limits<std::uint32_t>::max();
        if (vertexBytes > maxBytes || indexBytes > maxBytes || !uploads.reserve(vertexBytes + indexBytes)) {
            budgetExceeded_ = true;
            return false;
        }
        if (!vertexBytes) return true;
        if (indexed) {
            packed.reserve(view.points);
            for (qsizetype i = 0; i < view.points; ++i)
                packed.append({view.positions[i], view.normals[i], key.color, float(key.clipped), float(key.material)});
        }
        uploads.beforeUpload(vertexBytes);
        entry.buffer = bgfx::createVertexBuffer(bgfx::copy(packed.constData(), std::uint32_t(vertexBytes)), layout_);
        if (!bgfx::isValid(entry.buffer)) return false;
        if (indexed) {
            uploads.beforeUpload(indexBytes);
            entry.indices = bgfx::createIndexBuffer(bgfx::copy(view.indices, std::uint32_t(indexBytes)),
                                                     view.width == 4 ? BGFX_BUFFER_INDEX32 : BGFX_BUFFER_NONE);
            if (!bgfx::isValid(entry.indices)) return false;
        }
        entry.size = std::uint32_t(indexed ? view.corners : packed.size());
        entry.bytes = vertexBytes + indexBytes;
        if (metrics) {
            ++metrics->vertexBuffers;
            if (indexed) ++metrics->indexBuffers;
            metrics->staticMeshBytes += entry.bytes;
        }
        if (key.material == ViewportFrame::Material::RenderSurface) {
            // Solo i punti referenziati concorrono ai limiti del materiale.
            const auto point = [&](std::uint32_t i) {
                if (!indexed) return packed.at(i).position;
                const auto j = view.width == 2 ? static_cast<const quint16 *>(view.indices)[i]
                                               : static_cast<const quint32 *>(view.indices)[i];
                return view.positions[j];
            };
            entry.minimum = entry.maximum = point(0);
            for (std::uint32_t i = 1; i < entry.size; ++i) growBounds(point(i), entry.minimum, entry.maximum);
        }
        return true;
    }

    bool drawPathPreview(const ViewportFrame &frame, QSize pixels, BgfxPathPreviewState &preview) {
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
            || viewportMode_ != preview.mode || viewportCaustics_ != preview.caustics || viewportAbbe_ != preview.abbe
            || (preview.caustics && frame.renderAssets.lights != viewportFrame_->renderAssets.lights)
            || !samePreviewScene(frame, *viewportFrame_);
        if (sceneChanged || frame.viewProjection != viewportFrame_->viewProjection || frame.view != viewportFrame_->view
            || frame.renderAssets.lights != viewportFrame_->renderAssets.lights) {
            if (sceneChanged) viewportTracer_.release();
            viewportFrame_ = frame;
            viewportResolution_ = resolution;
            viewportBounces_ = preview.bounces;
            viewportMode_ = preview.mode;
            viewportCaustics_ = preview.caustics;
            viewportAbbe_ = preview.abbe;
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
                : viewportTracer_.startPreview(resolution, preview.bounces, preview.mode, preview.caustics, preview.abbe, frame);
            if (!preview.error.isEmpty()) return false;
        }
        if (!materialPreview_.drawPreviewImage(pixels, viewportTracer_.previewTexture())) {
            viewportTracer_.release();
            preview.samples = 0;
            preview.error = QStringLiteral("Impossibile visualizzare l’anteprima del render.");
            return false;
        }
        viewportTracer_.advancePreview();
        preview.samples = viewportTracer_.previewSamples();
        if (preview.samples < BgfxPathTracer::previewSampleLimit) preview.refreshMs = 24;
        return true;
    }

    BgfxPathTracer viewportTracer_;
    std::optional<ViewportFrame> viewportFrame_;
    QSize viewportResolution_;
    int viewportBounces_ = 0;
    int viewportCaustics_ = 0;
    int viewportAbbe_ = 0;
    TraceMode viewportMode_ = TraceMode::Path;
    QElapsedTimer viewportQuiet_;
    bool finalTraceActive_ = false;
    BgfxMaterialPreview materialPreview_;
    BgfxPathTracer pathTracer_;
    bgfx::VertexLayout layout_;
    bgfx::ProgramHandle program_ = BGFX_INVALID_HANDLE;
    bgfx::ProgramHandle depthProgram_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle clip_ = BGFX_INVALID_HANDLE, lighting_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle strokeScale_ = BGFX_INVALID_HANDLE;
    std::unordered_map<ViewportFrame::GeometryKey, Buffer, ViewportFrame::GeometryHash> cache_;
    struct Draw { const Buffer *entry; int model; float edgeBias; };
    std::array<std::vector<Draw>, std::size_t(Pass::Count)> drawBuffers_;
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

std::uint32_t submitBgfxFrame(RenderMeasurement &frame) {
    const auto submitted = flushBgfxFrame(frame);
    if (frame.active() && RenderMetrics::gpuTimingRequested()) {
        const auto *stats = bgfx::getStats();
        if (stats && stats->gpuTimerFreq > 0 && stats->gpuTimeEnd > stats->gpuTimeBegin)
            frame.sample().gpuCompletedUs = std::int64_t(1e6 * double(stats->gpuTimeEnd - stats->gpuTimeBegin) / stats->gpuTimerFreq);
    }
    return submitted;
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

BgfxViewportSurface::BgfxViewportSurface(BgfxViewport::PrepareFrame prepare, BgfxViewport::BuildFrame build,
                                         BgfxViewport::ReportDevice report, Submitted submitted,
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
    const auto scene = preview ? ViewportFrame{} : build_();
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

constexpr bgfx::ViewId imageReadView = bgfxSceneView + 6;

// bgfx possiede il dispositivo. Le schede e il dialogo Apri condividono
// la sessione e inviano frame completi, con framebuffer e cache propri.
class BgfxDeviceSession {
public:
    static std::shared_ptr<BgfxDeviceSession> acquire(bgfx::RendererType::Enum type, bool requireNvidia) {
        static std::weak_ptr<BgfxDeviceSession> current;
        if (auto existing = current.lock())
            return bgfx::getRendererType() == type
                && (!requireNvidia || bgfx::getCaps()->vendorId == BGFX_PCI_ID_NVIDIA) ? existing : nullptr;

        auto session = std::make_shared<BgfxDeviceSession>();
        bgfx::Init init;
        init.type = type;
        if (requireNvidia) init.vendorId = BGFX_PCI_ID_NVIDIA;
#ifdef FORGECAD_HAS_BGFX_METAL
        if (type == bgfx::RendererType::Metal && !session->metal_.initialize(init)) return nullptr;
#endif
        init.callback = &session->callbacks_;
        init.fallback = false;
        init.profile = RenderMetrics::gpuTimingRequested();
        init.swapChain = offscreenSize({0, 0});
        init.swapChain.maxFrameLatency = 2;
        // Metal e Vulkan usano il thread di rendering bgfx: la lettura GPU puo'
        // procedere mentre Qt prepara le annotazioni della stessa scena.
        if (type != bgfx::RendererType::Metal && type != bgfx::RendererType::Vulkan) bgfx::renderFrame();
        session->initialized_ = bgfx::init(init);
        if (!session->initialized_ || bgfx::getRendererType() != type
            || (requireNvidia && bgfx::getCaps()->vendorId != BGFX_PCI_ID_NVIDIA))
            return nullptr;
        session->identifyDevice();
        current = session;
        return session;
    }

    ~BgfxDeviceSession() {
        if (initialized_) bgfx::shutdown();
    }

    QString description() const {
        return QStringLiteral("bgfx %1 | %2 | composizione Qt")
            .arg(QString::fromLatin1(bgfx::getRendererName(bgfx::getRendererType())), adapter_);
    }

    std::optional<GraphicsMemoryBudget> memory() const {
#ifdef FORGECAD_HAS_BGFX_METAL
        if (bgfx::getRendererType() == bgfx::RendererType::Metal) {
            const auto budget = metal_.memory();
            if (budget.budgetBytes) return budget;
        }
#endif
#ifdef FORGECAD_HAS_BGFX_D3D11
        if (bgfx::getRendererType() == bgfx::RendererType::Direct3D11) return d3d11_.memory();
#endif
#ifdef FORGECAD_BGFX_VULKAN_DEVICE_INFO
        if (vulkanMemoryProperties_) {
            VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{};
            budget.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
            VkPhysicalDeviceMemoryProperties2 memory{};
            memory.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
            memory.pNext = &budget;
            vulkanMemoryProperties_(vulkanDevice_, &memory);
            GraphicsMemoryBudget local{GraphicsMemoryBudget::Kind::VulkanLocal, 0, 0};
            for (std::uint32_t i = 0; i < memory.memoryProperties.memoryHeapCount; ++i) {
                if (!(memory.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)) continue;
                local.usedBytes += budget.heapUsage[i];
                local.budgetBytes += budget.heapBudget[i];
            }
            if (local.budgetBytes) return local;
        }
#endif
        return std::nullopt;
    }

private:
    void identifyDevice() {
        const auto *caps = bgfx::getCaps();
        adapter_ = QStringLiteral("GPU %1:%2")
            .arg(caps->vendorId, 4, 16, QLatin1Char('0')).arg(caps->deviceId, 4, 16, QLatin1Char('0'));
#ifdef FORGECAD_HAS_BGFX_METAL
        if (caps->rendererType == bgfx::RendererType::Metal) adapter_ = metal_.name();
#endif
#ifdef FORGECAD_HAS_BGFX_D3D11
        // acquire() chiama renderFrame prima di init per D3D11. Solo in
        // questo percorso il thread corrente è anche il thread di rendering.
        if (caps->rendererType == bgfx::RendererType::Direct3D11) {
            if (const auto *native = bgfx::getInternalData()) d3d11_.attach(native->context);
        }
#endif
#ifdef FORGECAD_BGFX_VULKAN_DEVICE_INFO
        if (caps->rendererType == bgfx::RendererType::Vulkan) identifyVulkanDevice(*caps);
#endif
    }

#ifdef FORGECAD_BGFX_VULKAN_DEVICE_INFO
    void identifyVulkanDevice(const bgfx::Caps &caps) {
        // Istanza pubblica Qt per l'identificazione. Il dispositivo di
        // rendering e la sua coda sono creati e gestiti da bgfx.
        vulkanInfo_.setApiVersion(QVersionNumber(1, 1));
        if (!vulkanInfo_.create()) return;
        auto *functions = vulkanInfo_.functions();
        const auto instance = vulkanInfo_.vkInstance();
        std::uint32_t count = 0;
        if (functions->vkEnumeratePhysicalDevices(instance, &count, nullptr) != VK_SUCCESS || !count) return;
        std::vector<VkPhysicalDevice> devices(count);
        if (functions->vkEnumeratePhysicalDevices(instance, &count, devices.data()) != VK_SUCCESS) return;
        for (auto device : devices) {
            VkPhysicalDeviceProperties props{};
            functions->vkGetPhysicalDeviceProperties(device, &props);
            if (props.vendorID != caps.vendorId || props.deviceID != caps.deviceId) continue;
            adapter_ = QString::fromUtf8(props.deviceName);
            std::uint32_t extensionCount = 0;
            if (functions->vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionCount, nullptr) != VK_SUCCESS)
                return;
            std::vector<VkExtensionProperties> extensions(extensionCount);
            if (functions->vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionCount, extensions.data()) != VK_SUCCESS)
                return;
            if (!std::any_of(extensions.cbegin(), extensions.cend(), [](const auto &extension) {
                return std::strcmp(extension.extensionName, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME) == 0;
            })) return;
            vulkanDevice_ = device;
            vulkanMemoryProperties_ = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties2>(
                vulkanInfo_.getInstanceProcAddr("vkGetPhysicalDeviceMemoryProperties2"));
            return;
        }
    }

    QVulkanInstance vulkanInfo_;
    VkPhysicalDevice vulkanDevice_ = VK_NULL_HANDLE;
    PFN_vkGetPhysicalDeviceMemoryProperties2 vulkanMemoryProperties_ = nullptr;
#endif
#ifdef FORGECAD_HAS_BGFX_METAL
    BgfxMetalDevice metal_;
#endif
#ifdef FORGECAD_HAS_BGFX_D3D11
    D3D11Memory d3d11_;
#endif
    BgfxCallbacks callbacks_;
    QString adapter_;
    bool initialized_ = false;
};

class BgfxImageViewport final : public QWidget, public BgfxViewport {
public:
    BgfxImageViewport(bgfx::RendererType::Enum type, PrepareFrame prepare,
                      BuildFrame build, ReportDevice report, Submitted submitted,
                      RenderMetrics &metrics, QWidget *parent, bool requireNvidia)
        : QWidget(parent), type_(type), prepare_(std::move(prepare)), build_(std::move(build)),
          report_(std::move(report)), submitted_(std::move(submitted)), metrics_(metrics), requireNvidia_(requireNvidia) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_OpaquePaintEvent);
        refresh_.setSingleShot(true);
        connect(&refresh_, &QTimer::timeout, this, [this] { renderPending(); });
    }

    ~BgfxImageViewport() override {
        refresh_.stop();
        if (session_) {
            finishReadback();
            bgfx::resetView(bgfxSceneView);
            glass_.clearResources();
            releaseOutput();
            renderer_.release();
            bgfx::frame(BGFX_FRAME_FLUSH);
        }
    }

    void requestFrame() override {
        dirty_ = true;
        if (isVisible() && !failed_ && !renderer_.finalTraceActive() && !refresh_.isActive()) refresh_.start(0);
    }

    void setSceneSampleCount(int samples) override {
        if (requestedSamples_ == samples) return;
        requestedSamples_ = samples;
        requestFrame();
    }
    int sceneSampleCount() const override { return sceneSamples_; }
    int maxSceneSampleCount() const override { return maxSamples_; }
    bool ready() const override { return !failed_ && !displayed_.isNull(); }
    BgfxGlassCompositor &glass() override { return glass_; }

    QImage capture() override {
        if (rendering_ || failed_) return {};
        if (renderer_.finalTraceActive()) return displayed_;
        QScopedValueRollback guard(rendering_, true);
        if (!prepare_() || !initialize()) return {};
        publish(finishReadback());
        if (!materialPreview_) dirty_ = false;
        if (const auto frame = submitScene()) {
            auto result = takeImage(*frame);
            if (result.isNull()) result = finishReadback();
            if (!materialPreview_) publish(result);
            return result;
        }
        return {};
    }

    std::optional<ViewportMemory> memoryUsage() const override {
        if (!session_) return std::nullopt;
        ViewportMemory memory;
        memory.meshBytes = renderer_.meshBytes();
        memory.sceneBytes = glass_.sceneTextureBytes();
        memory.blurBytes = glass_.blurTextureBytes();
        memory.compositionBytes = std::uint64_t(outputSize_.width()) * outputSize_.height() * 8u;
        memory.device = session_->memory();
        return memory;
    }

protected:
    void showEvent(QShowEvent *event) override {
        QWidget::showEvent(event);
        requestFrame();
    }

    void hideEvent(QHideEvent *event) override {
        refresh_.stop();
        QWidget::hideEvent(event);
    }

    void resizeEvent(QResizeEvent *event) override {
        QWidget::resizeEvent(event);
        requestFrame();
    }

    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        if (displayed_.isNull()) painter.fillRect(rect(), QColor(9, 17, 27));
        else painter.drawImage(rect(), displayed_);
        painter.end();
        if (std::exchange(awaitingPaint_, false)) submitted_();
    }

    void runPathTrace(PathTraceRequest &request) override {
        if (!session_ || failed_ || rendering_) return;
        QScopedValueRollback guard(rendering_, true);
        if (request.start) {
            if (!prepare_()) return;
            refresh_.stop();
            publish(finishReadback());
        }
        renderer_.advancePathTrace(request, build_);
        if (!renderer_.finalTraceActive()) requestFrame();
    }

private:
    bool initialize() {
        if (session_) return !failed_;
        session_ = BgfxDeviceSession::acquire(type_, requireNvidia_);
        if (!session_) {
            fail(QStringLiteral("dispositivo bgfx non disponibile"));
            return false;
        }
        maxSamples_ = BgfxGlassCompositor::supportedSampleCount(8);
        if (!maxSamples_ || !renderer_.initialize()) {
            fail(QStringLiteral("formato, MSAA o shader non disponibili"));
            return false;
        }
        report_(session_->description());
        return true;
    }

    void renderPending() {
        if (!isVisible() || failed_ || renderer_.finalTraceActive()) return;
        if (!rendering_) {
            QScopedValueRollback guard(rendering_, true);
            if (readFrame_) publish(takeImage(bgfx::frame(BGFX_FRAME_FLUSH)));
            if (!readFrame_ && dirty_ && prepare_() && initialize()) {
                dirty_ = false;
                if (const auto frame = submitScene(true)) publish(takeImage(*frame));
            }
        }
        if (!failed_ && (readFrame_ || dirty_)) {
            // Avanza i primi due frame bgfx senza attese artificiali. Per
            // letture piu' lunghe torna al timer normale, senza attesa attiva.
            if (readFrame_ && immediateReads_ > 0) {
                --immediateReads_;
                refresh_.start(0);
            } else refresh_.start(readFrame_ ? 1 : 16);
        }
    }

    std::optional<std::uint32_t> submitScene(bool interactive = false) {
        RenderMeasurement frame(&metrics_);
        const auto pixels = size() * devicePixelRatioF();
        const int samples = BgfxGlassCompositor::supportedSampleCount(requestedSamples_);
        const bool preview = materialPreview_.has_value();
        const auto scene = preview ? ViewportFrame{} : build_();
        // Una sola lettura pendente: le annotazioni seguono lo stesso slot
        // dell'immagine, anche in caso di cattura o ridimensionamento.
        // Con i corpi visibili serve comunque la scena GPU. Registriamo i
        // simboli dopo l'invio, nella stessa chiamata e prima di pubblicare.
        const bool overlap = interactive && scene.sketchThroughBodies
            && !scene.geometry[size_t(Pass::TransparentFaces)].isEmpty();
        const auto record = [&](bool allowDirect) {
            pendingAnnotations_.reset();
            AnnotationFrame annotations;
            annotations.logicalSize = size();
            annotations.direct = recordAnnotations && recordAnnotations(scene, annotations, allowDirect);
            if (!annotations.drawing.isNull()) pendingAnnotations_ = std::move(annotations);
        };
        if (!preview && !overlap) {
            record(interactive);
            if (pendingAnnotations_ && pendingAnnotations_->direct) {
                presentedAnnotations_ = std::exchange(pendingAnnotations_, std::nullopt);
                awaitingPaint_ = true;
                QWidget::update();
                frame.complete();
                return std::nullopt;
            }
        }
        const auto resourceError = [&](QString reason) {
            if (preview) return;
            if (scene.renderCadScene && leaveRenderMode()) {
                renderer_.releaseRenderMode();
                reason += QStringLiteral(". Ritorno alla vista CAD.");
            }
            reportSceneResourceError(QStringLiteral("bgfx: %1").arg(reason), report_);
        };
        if (!ensureOutput(pixels) || !samples || !glass_.beginScene(pixels, size(), samples, target_.idx, !preview)) {
            resourceError(QStringLiteral("framebuffer del viewport non disponibile"));
            submitBgfxFrame(frame);
            return std::nullopt;
        }
        const bool drawn = preview ? renderer_.drawMaterialPreview(pixels, *materialPreview_)
                                   : renderer_.draw(scene, pixels, size(), frame, pathPreview_, [this] { return session_->memory(); });
        if (!drawn || !glass_.compose()) {
            submitBgfxFrame(frame);
            // Durante la stabilizzazione della camera il raster può
            // aspettare che bgfx ritiri risorse del frame precedente.
            if (!preview && renderer_.budgetExceeded()) {
                if (!sceneResourceError_ && meshFallback_) meshFallback_();
                resourceError(QStringLiteral("Memoria grafica insufficiente per le mesh. Ridurre la qualità o chiudere altre viste."));
            } else if (!preview && pathPreview_.refreshMs >= 0)
                schedulePathPreview(*this);
            else
                resourceError(QStringLiteral("risorse della scena insufficienti"));
            return std::nullopt;
        }

        // Una lettura pendente per vista. La memoria resta di proprietà del
        // viewport finché bgfx segnala il frame di completamento.
        readImage_ = spare_.size() == pixels && spare_.isDetached()
            ? std::exchange(spare_, {}) : QImage(pixels, QImage::Format_RGBX8888);
        if (readImage_.isNull()) {
            resourceError(QStringLiteral("memoria del fotogramma non disponibile"));
            submitBgfxFrame(frame);
            return std::nullopt;
        }
        auto source = textureRegion(bgfx::getTexture(target_), pixels);
        auto destination = textureRegion(staging_, pixels);
        bgfx::setViewName(imageReadView, "Viewport presentation readback");
        bgfx::blit(imageReadView, destination, source);
        readFrame_ = bgfx::read(destination, readImage_.bits());
        const auto submitted = submitBgfxFrame(frame);
        if (overlap) record(false);
        immediateReads_ = overlap ? 2 : 0;
        sceneSamples_ = samples;
        if (preview) {
            materialPreviewDrawn_ = true;
        } else {
            sceneResourceError_ = false;
            schedulePathPreview(*this);
        }
        frame.complete();
        return submitted;
    }

    static bgfx::TextureRegion textureRegion(bgfx::TextureHandle texture, QSize pixels) {
        bgfx::TextureRegion region(texture);
        region.width = std::uint16_t(pixels.width());
        region.height = std::uint16_t(pixels.height());
        return region;
    }

    QImage takeImage(std::uint32_t frame) {
        if (!readFrame_ || std::int32_t(frame - *readFrame_) < 0) return {};
        readFrame_.reset();
        auto image = std::exchange(readImage_, {});
        if (bgfx::getCaps()->originBottomLeft) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
            image.flip(Qt::Vertical);
#else
            image.mirror(false, true);
#endif
        }
        image.setDevicePixelRatio(devicePixelRatioF());
        return image;
    }

    QImage finishReadback() {
        QImage finished;
        while (readFrame_) finished = takeImage(bgfx::frame(BGFX_FRAME_FLUSH));
        return finished;
    }

    void publish(QImage image) {
        if (image.isNull()) return;
        presentedAnnotations_ = std::exchange(pendingAnnotations_, std::nullopt);
        spare_ = std::move(displayed_);
        displayed_ = std::move(image);
        awaitingPaint_ = true;
        QWidget::update();
    }

    bool ensureOutput(const QSize &pixels) {
        if (pixels == outputSize_) return true;
        const int limit = bgfx::getCaps()->limits.maxTextureSize;
        if (pixels.isEmpty() || pixels.width() > limit || pixels.height() > limit) return false;
        releaseOutput();
        const auto width = std::uint16_t(pixels.width()), height = std::uint16_t(pixels.height());
        const auto color = bgfx::createTexture2D(width, height, false, 1, bgfx::TextureFormat::RGBA8, BGFX_TEXTURE_RT);
        if (!bgfx::isValid(color)) return false;
        target_ = bgfx::createFrameBuffer(1, &color, true);
        if (!bgfx::isValid(target_)) {
            bgfx::destroy(color);
            return false;
        }
        staging_ = bgfx::createTexture2D(width, height, false, 1, bgfx::TextureFormat::RGBA8,
                                        BGFX_TEXTURE_BLIT_DST | BGFX_TEXTURE_READ_BACK);
        if (!bgfx::isValid(staging_)) {
            releaseOutput();
            return false;
        }
        outputSize_ = pixels;
        return true;
    }

    void releaseOutput() {
        glass_.detachOutput();
        if (bgfx::isValid(target_)) bgfx::destroy(target_);
        if (bgfx::isValid(staging_)) bgfx::destroy(staging_);
        target_ = BGFX_INVALID_HANDLE;
        staging_ = BGFX_INVALID_HANDLE;
        outputSize_ = {};
    }

    void fail(const QString &reason) {
        failed_ = true;
        const auto message = QStringLiteral("bgfx: %1").arg(reason);
        qWarning("%s", qPrintable(message));
        report_(message);
    }

    const bgfx::RendererType::Enum type_;
    PrepareFrame prepare_;
    BuildFrame build_;
    ReportDevice report_;
    Submitted submitted_;
    RenderMetrics &metrics_;
    const bool requireNvidia_;
    int immediateReads_ = 0;
    QTimer refresh_;
    std::shared_ptr<BgfxDeviceSession> session_;
    BgfxSceneRenderer renderer_;
    BgfxGlassCompositor glass_;
    bgfx::FrameBufferHandle target_ = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle staging_ = BGFX_INVALID_HANDLE;
    QSize outputSize_;
    QImage readImage_, displayed_, spare_;
    std::optional<AnnotationFrame> pendingAnnotations_;
    std::optional<std::uint32_t> readFrame_;
    int requestedSamples_ = 1, sceneSamples_ = 1, maxSamples_ = 8;
    bool rendering_ = false, dirty_ = true, failed_ = false, awaitingPaint_ = false;
};

}
#endif

QWidget *BgfxViewport::create(const QByteArray &request,
                             BgfxViewport::PrepareFrame prepare, BgfxViewport::BuildFrame build,
                             BgfxViewport::ReportDevice report, Submitted submitted,
                             RenderMetrics &metrics, QWidget *parent, [[maybe_unused]] bool requireNvidia) {
#ifdef FORGECAD_HAS_BGFX_EGL
    const bool wayland = QGuiApplication::platformName().startsWith(QStringLiteral("wayland"));
    if (request == "bgfx" && wayland && !eglViewportInUse)
        return new BgfxViewportSurface(std::move(prepare), std::move(build), std::move(report),
                                       std::move(submitted), metrics, parent);
#endif
#if defined(FORGECAD_HAS_BGFX_VULKAN) || defined(FORGECAD_HAS_BGFX_METAL) || defined(FORGECAD_HAS_BGFX_D3D11)
    auto type = bgfx::RendererType::Count;
#ifdef FORGECAD_HAS_BGFX_VULKAN
    if (request == "bgfx-vulkan" && (wayland || QGuiApplication::platformName() == QStringLiteral("xcb")))
        type = bgfx::RendererType::Vulkan;
#endif
#ifdef FORGECAD_HAS_BGFX_METAL
    if (request == "bgfx-metal" && QGuiApplication::platformName() == QStringLiteral("cocoa"))
        type = bgfx::RendererType::Metal;
#endif
#ifdef FORGECAD_HAS_BGFX_D3D11
    if (request == "bgfx-d3d11" && QGuiApplication::platformName() == QStringLiteral("windows"))
        type = bgfx::RendererType::Direct3D11;
#endif
    if (type != bgfx::RendererType::Count)
        return new BgfxImageViewport(type, std::move(prepare), std::move(build),
                                     std::move(report), std::move(submitted), metrics, parent, requireNvidia);
#endif
    return nullptr;
}

}

#include "cad_bgfx_path_trace.h"
#include "cad_bgfx_glass.h"
#include "cad_bgfx_displacement.h"
#include "cad_viewport_frame.h"
#include "kernel/fk_parallel.h"

#include <QElapsedTimer>
#include <QLoggingCategory>
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <new>
#include <vector>

namespace ForgeCad::Gui {
namespace {
constexpr bgfx::ViewId computeView = bgfxSceneView + 4;
constexpr bgfx::ViewId readView = computeView + 1;
Q_LOGGING_CATEGORY(pathTraceTiling, "forgecad.render.tiling", QtWarningMsg)
Q_LOGGING_CATEGORY(pathTraceTiming, "forgecad.render.pathtrace", QtWarningMsg)
constexpr size_t maxTriangles = 1500000;
constexpr size_t leafSize = 4;
constexpr int denoisePasses = 7; // Prefiltro, quattro passate à-trous, stima e applicazione del recupero.
constexpr uint64_t pointFlags = BGFX_SAMPLER_POINT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP;
static_assert(sizeof(QVector4D) == 4 * sizeof(float));

struct Bounds {
    QVector3D low{INFINITY, INFINITY, INFINITY};
    QVector3D high{-INFINITY, -INFINITY, -INFINITY};

    void include(const QVector3D &point) {
        for (int axis = 0; axis < 3; ++axis) {
            low[axis] = std::min(low[axis], point[axis]);
            high[axis] = std::max(high[axis], point[axis]);
        }
    }
};

struct Triangle {
    std::array<QVector3D, 3> points;
    std::array<QVector3D, 3> normals;
    QVector3D center;
    int material;
};

bool finite(const QVector3D &p) {
    return std::isfinite(p.x()) && std::isfinite(p.y()) && std::isfinite(p.z());
}

struct BvhRange {
    size_t first, last, node;
    size_t count() const { return last - first; }
};

// La divisione mediana riempie l’albero fino al penultimo livello.
// A quel livello si suddividono soltanto i gruppi che superano leafSize.
size_t bvhNodes(size_t count) {
    if (count <= leafSize) return 1;
    const size_t groups = std::bit_floor((count - 1) / leafSize);
    return 2 * groups - 1 + 2 * std::min(groups, count - groups * leafSize);
}

// Ogni nodo ha un indice di uscita. Gli intervalli di triangoli e nodi dei
// due sottoalberi sono disgiunti, anche quando il lavoro viene distribuito.
void packBvh(std::vector<Triangle> &triangles, std::vector<QVector4D> &nodes, BvhRange range,
             unsigned depth, std::vector<BvhRange> *jobs) {
    if (jobs && (depth == 0 || range.count() <= 2048)) {
        jobs->push_back(range);
        return;
    }
    Bounds bounds, centers;
    for (size_t i = range.first; i < range.last; ++i) {
        for (const auto &point : triangles[i].points) bounds.include(point);
        centers.include(triangles[i].center);
    }
    const QVector3D padding(2e-6f, 2e-6f, 2e-6f);
    nodes[2 * range.node] = QVector4D(bounds.low - padding, 0);
    nodes[2 * range.node + 1] = QVector4D(bounds.high + padding, float(range.node + bvhNodes(range.count())));
    if (range.count() <= leafSize) {
        nodes[2 * range.node].setW(float(range.first * 8 + range.count()));
        return;
    }
    const QVector3D size = centers.high - centers.low;
    int axis = size.y() > size.x() ? 1 : 0;
    if (size.z() > size[axis]) axis = 2;
    const size_t split = range.first + range.count() / 2;
    std::nth_element(triangles.begin() + range.first, triangles.begin() + split, triangles.begin() + range.last,
                     [axis](const Triangle &a, const Triangle &b) { return a.center[axis] < b.center[axis]; });
    const unsigned nextDepth = jobs ? depth - 1 : 0;
    packBvh(triangles, nodes, {range.first, split, range.node + 1}, nextDepth, jobs);
    packBvh(triangles, nodes, {split, range.last, range.node + 1 + bvhNodes(split - range.first)}, nextDepth, jobs);
}

float linear(float channel) {
    return channel <= .04045f ? channel / 12.92f : std::pow((channel + .055f) / 1.055f, 2.4f);
}

bgfx::TextureRegion whole(bgfx::TextureHandle texture, QSize size) {
    bgfx::TextureRegion region;
    region.init(texture, 0, 0, uint16_t(size.width()), uint16_t(size.height()));
    return region;
}

template <class Handle> void releaseHandle(Handle &handle) {
    if (bgfx::isValid(handle)) bgfx::destroy(handle);
    handle = BGFX_INVALID_HANDLE;
}
} // namespace

struct PathTraceGeometryCache {
    QVector<ViewportFrame::Geometry> source;
    std::vector<QVector4D> packed;
    Bounds bounds;
    size_t triangleOffset = 0;
    QVector3D center;
    float radius = 0.f;

    RenderTexture relief;
    QVector3D floorOffset, floorRotation;

    bool matches(const QVector<ViewportFrame::Geometry> &geometry, const RenderSceneAssets &assets) const {
        const auto &texture = assets.floorMaterial.texture;
        if (relief.displaces() != (assets.floor && texture.displaces())) return false;
        if (relief.displaces() && (!(relief == texture) || floorOffset != assets.floorOffset
                                  || floorRotation != assets.floorRotation)) return false;
        return std::equal(source.cbegin(), source.cend(), geometry.cbegin(), geometry.cend(),
                          [](const auto &a, const auto &b) { return a.key == b.key; });
    }

    QString build(const QVector<ViewportFrame::Geometry> &geometry, const RenderSceneAssets &assets) {
        std::vector<Triangle> triangles;
        for (qsizetype part = 0; part < geometry.size(); ++part) {
            const auto vertices = geometry[part].pack();
            if (triangles.size() + size_t(vertices.size() / 3) > maxTriangles)
                return QStringLiteral("La scena supera il limite di 1,5 milioni di triangoli del render.");
            for (qsizetype i = 0; i + 2 < vertices.size(); i += 3) {
                Triangle triangle{{}, {}, {}, int(part)};
                for (int corner = 0; corner < 3; ++corner) {
                    const auto &vertex = vertices[i + corner];
                    if (!finite(vertex.position) || !finite(vertex.normal))
                        return QStringLiteral("Una mesh contiene coordinate non valide per il render.");
                    triangle.points[corner] = vertex.position;
                    triangle.normals[corner] = vertex.normal;
                }
                for (const auto &point : triangle.points) bounds.include(point);
                triangles.push_back(triangle);
            }
        }
        if (triangles.empty()) return QStringLiteral("La scena non contiene triangoli da renderizzare.");
        center = (bounds.low + bounds.high) * .5f;
        radius = std::max(.000001f, (bounds.high - bounds.low).length() * .5f);
        if (!finite(center) || !std::isfinite(radius))
            return QStringLiteral("Inquadratura del modello non valida.");
        // Il piano non deve cambiare raggio, inquadratura o scala delle luci del modello.
        if (assets.floor && assets.floorMaterial.texture.displaces()) {
            relief = assets.floorMaterial.texture;
            floorOffset = assets.floorOffset;
            floorRotation = assets.floorRotation;
            const auto pose = renderFloorPose(assets, bounds.low, bounds.high, radius * .0003f);
            const auto mesh = renderFloorMesh(relief, radius);
            if (mesh.empty()) return QStringLiteral("Impossibile creare il rilievo del pavimento.");
            if (triangles.size() + mesh.size() / 3 > maxTriangles)
                return QStringLiteral("Con il rilievo del pavimento la scena supera 1,5 milioni di triangoli.");
            triangles.reserve(triangles.size() + mesh.size() / 3);
            for (size_t i = 0; i < mesh.size(); i += 3) {
                Triangle triangle{{}, {}, {}, -2};
                for (int k = 0; k < 3; ++k) {
                    triangle.points[k] = pose.origin + pose.rotation.rotatedVector(mesh[i + k].position * radius);
                    triangle.normals[k] = pose.rotation.rotatedVector(mesh[i + k].normal);
                }
                triangles.push_back(triangle);
            }
        }
        const auto count = triangles.size();
        const unsigned threads = std::min(8u, Kernel::threadCount(0));
        const unsigned workers = count >= 8192 ? threads : 1;
        Kernel::parallelFor(workers, workers, [&](size_t task) {
            for (size_t i = count * task / workers; i < count * (task + 1) / workers; ++i) {
                auto &triangle = triangles[i];
                for (auto &point : triangle.points) point = (point - center) / radius;
                triangle.center = (triangle.points[0] + triangle.points[1] + triangle.points[2]) / 3.f;
            }
        });
        triangleOffset = 2 * bvhNodes(count);
        packed.resize(triangleOffset + 6 * count);
        const BvhRange root{0, count, 0};
        if (workers <= 1) packBvh(triangles, packed, root, 0, nullptr);
        else {
            std::vector<BvhRange> jobs;
            packBvh(triangles, packed, root, std::bit_width(workers) - 1, &jobs);
            Kernel::parallelFor(jobs.size(), workers, [&](size_t i) {
                packBvh(triangles, packed, jobs[i], 0, nullptr);
            });
        }
        for (size_t i = 0; i < count; ++i) {
            const auto &triangle = triangles[i];
            const auto &p = triangle.points;
            auto *out = packed.data() + triangleOffset + 6 * i;
            out[0] = QVector4D(p[0], float(triangle.material));
            out[1] = QVector4D(p[1] - p[0], 0);
            out[2] = QVector4D(p[2] - p[0], 0);
            for (size_t n = 0; n < triangle.normals.size(); ++n) out[3 + n] = QVector4D(triangle.normals[n], 0);
        }
        source = geometry;
        return {};
    }
};

QString BgfxPathTracer::setCamera(const ViewportFrame &frame, QSize size) {
    const auto &center = geometryCache_->center;
    const float radius = geometryCache_->radius;
    const auto point = [&](const QVector3D &world) { return (world - center) / radius; };
    bool invertible = false;
    const auto inverseProjection = frame.viewProjection.inverted(&invertible);
    if (!invertible) {
        return QStringLiteral("La camera CAD non è invertibile.");
    }
    const auto origin = inverseProjection.map(QVector3D(0, 0, -1));
    const auto x = inverseProjection.map(QVector3D(1, 0, -1)) - origin;
    const auto y = inverseProjection.map(QVector3D(0, 1, -1)) - origin;
    const auto direction = (inverseProjection.map(QVector3D(0, 0, 1)) - origin).normalized();
    const auto cameraRight = x.normalized();
    const auto cameraUp = y.normalized();
    const float vertical = y.length() / radius;
    if (!(vertical > 0) || direction.isNull() || cameraRight.isNull()) {
        return QStringLiteral("Inquadratura ortografica non disponibile.");
    }
    uniforms_[1] = QVector4D(point(origin), 0);
    uniforms_[2] = QVector4D(cameraRight * (vertical * float(size.width()) / float(size.height())), 0);
    uniforms_[3] = QVector4D(cameraUp * vertical, 0);
    uniforms_[4] = QVector4D(direction, 0);
    uniforms_[8] = QVector4D(cameraRight, 0);
    uniforms_[9] = QVector4D(cameraUp, 0);
    return {};
}

void BgfxPathTracer::packLights(const QVector<RenderSceneLight> &lights, QVector4D *out) const {
    const auto &center = geometryCache_->center;
    const float radius = geometryCache_->radius;
    for (const auto &light : lights) {
        *out++ = QVector4D((light.position - center) / radius, light.size.x() * .5f / radius);
        *out++ = QVector4D(light.radiance(), light.size.y() * .5f / radius);
        *out++ = QVector4D(light.orientation.rotatedVector({1, 0, 0}), 0);
        *out++ = QVector4D(light.orientation.rotatedVector({0, 1, 0}), 0);
    }
}

QString BgfxPathTracer::startPreview(QSize resolution, int bounces, TraceMode mode, int caustics, int abbe, const ViewportFrame &frame) {
    try {
        return start({resolution, previewSampleLimit, bounces, PathTraceDenoiser::None, 0, false, mode, caustics, abbe}, frame, true);
    } catch (const std::exception &error) {
        release();
        return QStringLiteral("Impossibile preparare l’anteprima del render (%1).").arg(QString::fromUtf8(error.what()));
    }
}

void BgfxPathTracer::matchLighting(PathTraceCpuScene &scene) {
    scene.uniforms = uniforms_;
    const auto exposure = measureTraceLighting(scene);
    for (size_t i = 0; i < exposure.size(); ++i) {
        const auto &meter = exposure[i];
        uniforms_[12][int(i) + 1] = meter.gain;
        if (meter.points && qEnvironmentVariableIsSet("FORGECAD_TRACE_METER"))
            std::fprintf(stderr, "Luce HDR %s: punti=%d path=%.7g ray=%.7g fattore=%.6g\n",
                         i == 2 ? "pavimento" : i == 1 ? "metallo" : "corpi",
                         meter.points, meter.path, meter.ray, meter.gain);
    }
}

QString BgfxPathTracer::resetPreviewCamera(const ViewportFrame &frame) {
    samplesDone_ = 0;
    if (frame.renderAssets.lights && viewportLights_ != *frame.renderAssets.lights) {
        const auto &lights = *frame.renderAssets.lights;
        const int width = int(uniforms_[5].w());
        const int offsetRow = int(uniforms_[10].x()) / width;
        const int rows = int(uniforms_[6].x()) - offsetRow;
        if (lights.size() != int(uniforms_[10].y()) || rows <= 0)
            return QStringLiteral("È cambiato l’elenco delle luci del render.");
        std::vector<QVector4D> data(size_t(width) * size_t(rows));
        packLights(lights, data.data());
        if (previewMeter_)
            std::copy_n(data.begin(), 4 * lights.size(), previewMeter_->packed.begin() + offsetRow * width);
        bgfx::updateTexture2D(geometry_, 0, 0, 0, uint16_t(offsetRow), uint16_t(width), uint16_t(rows),
                              bgfx::copy(data.data(), uint32_t(data.size() * sizeof(QVector4D))));
        viewportLights_ = lights;
    }
    if (auto error = setCamera(frame, settings_.resolution); !error.isEmpty()) return error;
    if (previewMeter_) matchLighting(*previewMeter_);
    return {};
}

void BgfxPathTracer::advancePreview() {
    if (samplesDone_ < settings_.samples) {
        // La vista zero è riservata alle ombre raster quando si disegna la scena raster.
        constexpr bgfx::ViewId previewView = bgfxSceneView - 1;
        bgfx::resetView(previewView);
        dispatch(previewView, 0, settings_.resolution.height(), samplesDone_, 1);
        ++samplesDone_;
    }
}

QString BgfxPathTracer::start(const PathTraceSettings &settings, const ViewportFrame &frame, bool interactive) {
    release();
    const auto *caps = bgfx::getCaps();
    const auto required = BGFX_CAPS_FORMAT_TEXTURE_IMAGE_READ | BGFX_CAPS_FORMAT_TEXTURE_IMAGE_WRITE;
    if (!(caps->supported & BGFX_CAPS_COMPUTE) || (caps->formats[bgfx::TextureFormat::RGBA32F] & required) != required
        || !(caps->formats[bgfx::TextureFormat::RGBA8] & BGFX_CAPS_FORMAT_TEXTURE_IMAGE_WRITE))
        return QStringLiteral("Il dispositivo bgfx attivo non supporta le immagini compute richieste dal render.");
    const QSize size = settings.resolution;
    if (size.isEmpty() || size.width() > std::min(4096, int(caps->limits.maxTextureSize))
        || size.height() > std::min(4096, int(caps->limits.maxTextureSize))
        || int64_t(size.width()) * size.height() > 8400000 || settings.samples < 1 || settings.samples > 4096
        || settings.bounces < 1 || settings.bounces > 16
        || settings.caustics < 0 || settings.caustics > PathTraceSettings::maxCaustics
        || settings.abbe < 0 || settings.abbe > PathTraceSettings::maxAbbe)
        return QStringLiteral("Risoluzione, campioni o rimbalzi fuori intervallo. Il render supporta fino a 8,4 megapixel.");
    if (settings.tileRows != 0 && (settings.tileRows < PathTraceSettings::minTileRows
                                   || settings.tileRows > PathTraceSettings::maxTileRows))
        return QStringLiteral("Altezza dei tasselli fuori intervallo.");
    constexpr uint64_t readFlags = BGFX_TEXTURE_BLIT_DST | BGFX_TEXTURE_READ_BACK;
    if (!interactive && !bgfx::isTextureValid(0, false, 1, bgfx::TextureFormat::RGBA8, readFlags))
        return QStringLiteral("Il dispositivo bgfx non può acquisire il risultato del render.");
    const bool oidn = isPathTraceOidn(settings.denoiser);
    if (settings.denoiser == PathTraceDenoiser::OidnMetal
        && (caps->rendererType != bgfx::RendererType::Metal || !pathTraceOidnAvailable(settings.denoiser)))
        return QStringLiteral("Open Image Denoise (Metal) richiede bgfx/Metal e una GPU Apple supportata da OIDN.");
    if (settings.denoiser == PathTraceDenoiser::Oidn && !pathTraceOidnAvailable(settings.denoiser))
        return QStringLiteral("Open Image Denoise (CPU) non disponibile in questa build o sul dispositivo.");
    if (caps->limits.maxComputeBindings < (oidn ? 8u : 7u))
        return QStringLiteral("Il dispositivo bgfx ha slot compute insufficienti per il render finale.");
    if (oidn && !bgfx::isTextureValid(0, false, 1, bgfx::TextureFormat::RGBA32F, readFlags))
        return QStringLiteral("Il dispositivo bgfx attivo non supporta la lettura HDR per Open Image Denoise.");
    if (!frame.renderCadScene) return QStringLiteral("La scena CAD non è pronta per il render.");
    const auto &geometry = frame.geometry[size_t(ViewportFrame::Pass::Faces)];
    if (geometry.isEmpty() || geometry.size() != frame.renderMaterials.size())
        return QStringLiteral("Mostra almeno un corpo o una superficie da renderizzare.");

    const qint64 geometryStarted = profile_ ? jobTimer_.nsecsElapsed() : 0;
    geometryReused_ = geometryCache_ && geometryCache_->matches(geometry, frame.renderAssets);
    if (!geometryReused_) {
        geometryCache_.reset();
        auto prepared = std::make_shared<PathTraceGeometryCache>();
        if (const auto error = prepared->build(geometry, frame.renderAssets); !error.isEmpty()) return error;
        geometryCache_ = std::move(prepared);
    }
    const auto &bounds = geometryCache_->bounds;
    const auto &center = geometryCache_->center;
    const float radius = geometryCache_->radius;
    const auto point = [&](const QVector3D &world) { return (world - center) / radius; };
    auto packed = geometryCache_->packed;
    const size_t triangleOffset = geometryCache_->triangleOffset;
    geometryNs_ = profile_ ? jobTimer_.nsecsElapsed() - geometryStarted : 0;

    const bool classic = settings.mode == TraceMode::Ray;
    const bool needCpu = settings.hybrid || classic;
    PathTraceTextureSnapshot cpuTextures;
    QList<QByteArray> textureSources;
    textureSources.reserve(frame.renderMaterials.size());
    for (const auto &material : frame.renderMaterials) textureSources.append(material.texture.image);
    const auto &ground = frame.renderAssets.floorMaterial;
    if (frame.renderAssets.floor) textureSources.append(ground.texture.image);
    if (!textures_.update(textureSources, needCpu ? &cpuTextures.bodies : nullptr)) {
        release();
        return QStringLiteral("Impossibile preparare le texture della scena per il render finale.");
    }
    if (bgfx::isValid(textures_.texture())) bgfx::frame(BGFX_FRAME_FLUSH);
    const size_t materialOffset = packed.size();
    for (qsizetype i = 0; i < frame.renderMaterials.size(); ++i) {
        const auto &material = frame.renderMaterials.at(i);
        const auto rect = textures_.rect(i);
        packed.emplace_back(material.color, material.metallic);
        // Il segno distingue le lamine dai solidi; il modulo conserva l’indice di rifrazione.
        packed.emplace_back(material.roughness, material.opacity, material.solid ? material.ior : -material.ior,
                            rect.w() > 0 ? material.texture.repeat : 0.f);
        packed.push_back(rect);
    }
    const auto &floor = ground.color;
    const QVector3D floorColor(linear(floor.redF()), linear(floor.greenF()), linear(floor.blueF()));
    const auto floorRect = textures_.rect(frame.renderMaterials.size());
    const size_t floorMaterialOffset = packed.size();
    packed.emplace_back(floorColor, float(ground.metallic));
    packed.emplace_back(float(ground.roughness), float(ground.opacity), -float(ground.ior),
                        floorRect.w() > 0 ? ground.texture.repeat : 0.f);
    packed.push_back(floorRect);
    // Indirizzamento intero della texture per nodi BVH, triangoli e fotoni.
    const size_t width = std::bit_floor(std::min<size_t>(2048, caps->limits.maxTextureSize));
    const QVector<RenderSceneLight> lights = frame.renderAssets.lights.value_or(QVector<RenderSceneLight>{});
    // Riserva righe separate per aggiornare le lampade nell'anteprima senza ricopiare la BVH.
    const size_t lightOffset = ((packed.size() + width - 1) / width) * width;
    const size_t entries = lightOffset + 4 * size_t(lights.size());
    size_t height = (entries + width - 1) / width;
    if (height > caps->limits.maxTextureSize || entries >= 16777216) {
        release();
        return QStringLiteral("Memoria per la geometria del render insufficiente per questa scena.");
    }
    packed.resize(width * height);
    if (!lights.isEmpty()) packLights(lights, packed.data() + lightOffset);
    uniforms_[10] = QVector4D(float(lightOffset), float(lights.size()), classic ? 1.f : 0.f, float(std::countr_zero(width)));
    if (interactive) viewportLights_ = lights;
    if (const auto error = setCamera(frame, size); !error.isEmpty()) {
        release();
        return error;
    }
    uniforms_[5] = QVector4D(float(triangleOffset / 2), float(triangleOffset), float(materialOffset), float(width));
    // 0 assente, 1 piano analitico, 2 rilievo già incluso nella BVH.
    const float floorMode = !frame.renderAssets.floor ? 0.f : geometryCache_->relief.displaces() ? 2.f : 1.f;
    uniforms_[6] = QVector4D(float(height), 0.f, floorMode, frame.renderAssets.reflections ? 1.f : 0.f);
    uniforms_[7] = QVector4D(floorColor, float(floorMaterialOffset));
    uniforms_[15] = QVector4D(float(size.width()), float(size.height()), float(settings.bounces),
                             settings.denoiser == PathTraceDenoiser::Bgfx ? 1.f : 0.f);

    const auto floorPose = renderFloorPose(frame.renderAssets, bounds.low, bounds.high, radius * .0003f);
    const auto floorNormal = floorPose.rotation.rotatedVector({0, 0, 1});
    const auto floorOrigin = point(floorPose.origin);
    const bool customFloor = frame.renderAssets.hasFloorPose();
    const float floorPlane = customFloor ? QVector3D::dotProduct(floorNormal, floorOrigin) : point(bounds.low).z() - .0003f;
    uniforms_[16] = QVector4D(floorNormal, floorPlane);
    uniforms_[17] = QVector4D(floorOrigin, customFloor ? renderFloorSpan : 0.f);
    uniforms_[18] = QVector4D(floorPose.rotation.rotatedVector({1, 0, 0}),
                              frame.renderAssets.floorShadowsOnPhoto ? 0.f : 1.f);
    const auto &textureProjection = frame.renderTextureProjection;
    uniforms_[19] = textureProjection.w() > 0.f
        ? QVector4D((center - textureProjection.toVector3D()) / textureProjection.w(), radius / textureProjection.w())
        : QVector4D(0, 0, 0, 1);

    const bool glass = std::any_of(frame.renderMaterials.cbegin(), frame.renderMaterials.cend(), [](const auto &m) {
        return m.solid && m.opacity < 1.f && m.ior > 1.f;
    });
    uniforms_[12] = QVector4D(glass && settings.abbe ? 1.f / settings.abbe : 0.f, 1.f, 1.f, 1.f);
    uniforms_[11] = {};
    if (settings.caustics > 0 && !lights.isEmpty()) {
        PathTraceCpuScene scene{size, uniforms_, std::move(packed), {}};
        buildCausticMap(scene, settings.caustics, interactive);
        packed = std::move(scene.packed);
        height = (packed.size() + width - 1) / width;
        if (height > caps->limits.maxTextureSize || packed.size() >= 16777216) {
            release();
            return QStringLiteral("Memoria insufficiente per le caustiche. Riduci la scena o disattiva le caustiche.");
        }
        packed.resize(width * height);
        uniforms_[6].setX(float(height));
        uniforms_[11] = scene.uniforms[11];
    }

    auto shader = classic
        ? loadBgfxShader(oidn ? "bgfx_ray_trace_oidn.comp" : "bgfx_ray_trace.comp")
        : loadBgfxShader(oidn ? "bgfx_path_trace_oidn.comp" : "bgfx_path_trace.comp");
    if (!bgfx::isValid(shader)) {
        release();
        return QStringLiteral("Shader compute del render non disponibile.");
    }
    program_ = bgfx::createProgram(shader, true);
    parameters_ = bgfx::createUniform("u_path", bgfx::UniformType::Vec4, uint16_t(uniforms_.size()));
    geometrySampler_ = bgfx::createUniform("s_pathGeometry", bgfx::UniformType::Sampler);
    environmentSampler_ = bgfx::createUniform("s_pathEnvironment", bgfx::UniformType::Sampler);
    backgroundSampler_ = bgfx::createUniform("s_pathBackground", bgfx::UniformType::Sampler);
    bodyTextureSampler_ = bgfx::createUniform("s_bodyTexture", bgfx::UniformType::Sampler);
    geometry_ = bgfx::createTexture2D(uint16_t(width), uint16_t(height), false, 1, bgfx::TextureFormat::RGBA32F, pointFlags);
    accumulation_ = bgfx::createTexture2D(uint16_t(size.width()), uint16_t(size.height()), false, 1,
                                          bgfx::TextureFormat::RGBA32F, BGFX_TEXTURE_COMPUTE_WRITE);
    output_ = bgfx::createTexture2D(uint16_t(size.width()), uint16_t(size.height()), false, 1,
                                    bgfx::TextureFormat::RGBA8, BGFX_TEXTURE_COMPUTE_WRITE);
    if (!interactive) {
        readback_ = bgfx::createTexture2D(uint16_t(size.width()), uint16_t(size.height()), false, 1,
                                          bgfx::TextureFormat::RGBA8, readFlags);
        readImage_ = QImage(size, QImage::Format_RGBA8888);
    }
    const uint32_t black = 0xff000000;
    fallback_ = bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::RGBA8, 0, bgfx::copy(&black, sizeof(black)));
    if (!bgfx::isValid(program_) || !bgfx::isValid(parameters_) || !bgfx::isValid(geometrySampler_)
        || !bgfx::isValid(environmentSampler_) || !bgfx::isValid(backgroundSampler_) || !bgfx::isValid(bodyTextureSampler_)
        || !bgfx::isValid(geometry_) || !bgfx::isValid(accumulation_) || !bgfx::isValid(output_)
        || !bgfx::isValid(fallback_) || (!interactive && (!bgfx::isValid(readback_) || readImage_.isNull()))) {
        release();
        return QStringLiteral("Risorse GPU o RAM insufficienti per il render.");
    }
    if (const QString error = prepareDenoise(settings); !error.isEmpty()) {
        release();
        return error;
    }
    // Conserva il margine dello staging Vulkan anche per scene grandi.
    const size_t rows = std::max<size_t>(1, (12 * 1024 * 1024) / (width * sizeof(QVector4D)));
    for (size_t yRow = 0; yRow < height; yRow += rows) {
        const size_t count = std::min(rows, height - yRow);
        bgfx::updateTexture2D(geometry_, 0, 0, 0, uint16_t(yRow), uint16_t(width), uint16_t(count),
                              bgfx::copy(packed.data() + yRow * width, uint32_t(count * width * sizeof(QVector4D))));
        bgfx::frame(BGFX_FRAME_FLUSH);
    }
    images_.update(frame.renderAssets, needCpu ? &cpuTextures : nullptr);
    const bool background = bgfx::isValid(images_.background());
    const bool environment = bgfx::isValid(images_.environment());
    if ((!frame.renderAssets.background.isEmpty() && !background) || (!frame.renderAssets.environment.isEmpty() && !environment)) {
        release();
        return QStringLiteral("Impossibile caricare lo sfondo o l’HDRI della scena nel render finale.");
    }
    const QSize photo = images_.backgroundSize();
    const float aspect = float(size.width()) / float(size.height());
    const float photoAspect = background ? float(photo.width()) / float(photo.height()) : aspect;
    uniforms_[14] = QVector4D(background ? 1.f : 0.f, environment ? frame.renderAssets.environmentIntensity : -1.f,
                             std::min(1.f, aspect / photoAspect), std::min(1.f, photoAspect / aspect));
    settings_ = settings;
    if (classic) {
        auto scene = std::make_shared<PathTraceCpuScene>(
            PathTraceCpuScene{size, uniforms_, std::move(packed), std::move(cpuTextures)});
        matchLighting(*scene);
        if (interactive) previewMeter_ = std::move(scene);
        else if (settings.hybrid) {
            packed = std::move(scene->packed);
            cpuTextures = std::move(scene->textures);
        }
    }
    if (interactive) return {};
    tileRows_ = settings.tileRows != 0 ? settings.tileRows
        : std::clamp(131072 / size.width(), PathTraceSettings::minTileRows, 128);
    // Compare each device over the same CAD strip at the same sample count.
    const int probeLimit = std::min({size.height(), PathTraceSettings::maxTileRows, 262144 / size.width()});
    tileProbeHeight_ = int(std::bit_floor(unsigned(probeLimit)));
    if (settings.hybrid || (settings.tileRows == 0 && tileProbeHeight_ >= 32)) {
        const float projectedY = frame.viewProjection.map(center).y();
        const float imageY = std::isfinite(projectedY) ? std::clamp(.5f - .5f * projectedY, 0.f, 1.f) : .5f;
        tileProbeTop_ = std::clamp(qRound(imageY * size.height()) - tileProbeHeight_ / 2, 0, size.height() - tileProbeHeight_);
        tileProbe_ = bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::RGBA8, readFlags);
        if (settings.hybrid) {
            if (size.height() < 2 || !bgfx::isValid(tileProbe_)) {
                release();
                return QStringLiteral("Impossibile calibrare il render CPU + GPU per questa risoluzione.");
            }
            cpuScene_ = std::make_shared<PathTraceCpuScene>(
                PathTraceCpuScene{size, uniforms_, std::move(packed), std::move(cpuTextures)});
        }
    }
    return {};
}

QString BgfxPathTracer::prepareDenoise(const PathTraceSettings &settings) {
    constexpr uint64_t storage = BGFX_TEXTURE_COMPUTE_WRITE | pointFlags;
    if (isPathTraceOidn(settings.denoiser)) {
        const auto width = uint16_t(settings.resolution.width());
        const auto height = uint16_t(settings.resolution.height());
        for (auto &guide : oidnGuides_)
            guide = bgfx::createTexture2D(width, height, false, 1, bgfx::TextureFormat::RGBA32F, storage);
        oidnReadback_ = bgfx::createTexture2D(width, height, false, 1, bgfx::TextureFormat::RGBA32F,
                                            BGFX_TEXTURE_BLIT_DST | BGFX_TEXTURE_READ_BACK);
        if (!bgfx::isValid(oidnReadback_) || !bgfx::isValid(oidnGuides_[0]) || !bgfx::isValid(oidnGuides_[1]))
            return QStringLiteral("Impossibile allocare le guide HDR per Open Image Denoise.");
        return {};
    }

    const QSize guideSize = settings.denoiser == PathTraceDenoiser::Bgfx ? settings.resolution : QSize(1, 1);
    denoiseGuide_ = bgfx::createTexture2D(uint16_t(guideSize.width()), uint16_t(guideSize.height()), false, 1,
                                         bgfx::TextureFormat::RGBA32F, storage);
    if (!bgfx::isValid(denoiseGuide_))
        return QStringLiteral("Impossibile allocare le guide del render.");
    if (settings.denoiser == PathTraceDenoiser::None) return {};

    const auto format = bgfx::TextureFormat::RGBA16F;
    if (!bgfx::isTextureValid(0, false, 1, format, storage))
        return QStringLiteral("Riduzione grana GPU non disponibile sul dispositivo bgfx attivo.");
    const auto shader = loadBgfxShader("bgfx_path_denoise.comp");
    if (!bgfx::isValid(shader)) return QStringLiteral("Shader compute per la riduzione della grana non disponibile.");
    denoiseProgram_ = bgfx::createProgram(shader, true);
    denoiseUniform_ = bgfx::createUniform("u_denoise", bgfx::UniformType::Vec4, 3);
    const char *names[] = {"s_denoiseInput", "s_denoiseGuide", "s_denoiseRaw", "s_denoisePhoto"};
    for (size_t i = 0; i < denoiseSamplers_.size(); ++i)
        denoiseSamplers_[i] = bgfx::createUniform(names[i], bgfx::UniformType::Sampler);
    for (auto &texture : denoiseBuffers_)
        texture = bgfx::createTexture2D(uint16_t(settings.resolution.width()), uint16_t(settings.resolution.height()),
                                        false, 1, format, storage);
    if (!bgfx::isValid(denoiseProgram_) || !bgfx::isValid(denoiseUniform_)
        || !std::all_of(denoiseSamplers_.begin(), denoiseSamplers_.end(), [](auto handle) { return bgfx::isValid(handle); })
        || !std::all_of(denoiseBuffers_.begin(), denoiseBuffers_.end(), [](auto handle) { return bgfx::isValid(handle); }))
        return QStringLiteral("Risorse GPU insufficienti per la riduzione della grana.");
    return {};
}

void BgfxPathTracer::denoiseRows(int rows) {
    const auto &size = settings_.resolution;
    const size_t buffer = size_t(denoisePass_ % 2);
    const bool first = denoisePass_ == 0;
    const bool last = denoisePass_ == denoisePasses - 1;
    const float preparationStage = first ? 1.f : (denoisePass_ == denoisePasses - 2 ? 2.f : 0.f);
    const bool photo = bgfx::isValid(images_.background());
    const QVector4D parameters[] = {
        {float(size.width()), float(size.height()), float(rowsDone_), float(rowsDone_ + rows)},
        {float(1 << std::max(0, denoisePass_ - 1)), float(samplesDone_), preparationStage, last ? 1.f : 0.f},
        {uniforms_[14].z(), uniforms_[14].w(), 2.f * uniforms_[3].toVector3D().length() / size.height(), photo ? 1.f : 0.f}
    };
    bgfx::setViewName(computeView, "Final render denoiser");
    bgfx::setTexture(0, denoiseSamplers_[0], first ? accumulation_ : denoiseBuffers_[1 - buffer], uint32_t(pointFlags));
    bgfx::setTexture(1, denoiseSamplers_[1], denoiseGuide_);
    bgfx::setImage(2, denoiseBuffers_[buffer], 0, bgfx::Access::Write, bgfx::TextureFormat::RGBA16F);
    bgfx::setImage(3, output_, 0, bgfx::Access::Write, bgfx::TextureFormat::RGBA8);
    bgfx::setTexture(4, denoiseSamplers_[2], accumulation_, uint32_t(pointFlags));
    bgfx::setTexture(5, denoiseSamplers_[3], photo ? images_.background() : fallback_);
    bgfx::setUniform(denoiseUniform_, parameters, 3);
    bgfx::dispatch(computeView, denoiseProgram_, uint32_t((size.width() + 7) / 8), uint32_t((rows + 7) / 8));
    bgfx::frame(BGFX_FRAME_FLUSH);
}

void BgfxPathTracer::dispatch(bgfx::ViewId view, int firstRow, int rows, int previousSamples, int batch) {
    uniforms_[0] = QVector4D(float(firstRow), float(rows), float(previousSamples), float(batch));
    bgfx::setViewName(view, settings_.mode == TraceMode::Ray
        ? (view == computeView ? "Final ray tracing" : "Viewport ray tracing")
        : (view == computeView ? "Final path tracing" : "Viewport path tracing"));
    bgfx::setImage(0, accumulation_, 0, bgfx::Access::ReadWrite, bgfx::TextureFormat::RGBA32F);
    bgfx::setImage(1, output_, 0, bgfx::Access::Write, bgfx::TextureFormat::RGBA8);
    bgfx::setTexture(2, geometrySampler_, geometry_);
    bgfx::setTexture(3, environmentSampler_, bgfx::isValid(images_.environment()) ? images_.environment() : fallback_);
    bgfx::setTexture(4, backgroundSampler_, bgfx::isValid(images_.background()) ? images_.background() : fallback_);
    const bool oidn = isPathTraceOidn(settings_.denoiser);
    bgfx::setTexture(oidn ? 5 : 6, bodyTextureSampler_, bgfx::isValid(textures_.texture()) ? textures_.texture() : fallback_);
    if (oidn) {
        bgfx::setImage(6, oidnGuides_[0], 0, bgfx::Access::ReadWrite, bgfx::TextureFormat::RGBA32F);
        bgfx::setImage(7, oidnGuides_[1], 0, bgfx::Access::ReadWrite, bgfx::TextureFormat::RGBA32F);
    } else {
        bgfx::setImage(5, denoiseGuide_, 0, bgfx::Access::Write, bgfx::TextureFormat::RGBA32F);
    }
    bgfx::setUniform(parameters_, uniforms_.data(), uint16_t(uniforms_.size()));
    bgfx::dispatch(view, program_, uint32_t((settings_.resolution.width() + 7) / 8), uint32_t((rows + 7) / 8));
}

void BgfxPathTracer::tuneTiles() {
    const bool warmup = tileProbeStep_ == 0;
    const int smallest = std::max(1, tileProbeHeight_ / 4);
    const int candidates = settings_.tileRows > 0 ? 1 : int(tileTimes_.size());
    const int tile = settings_.tileRows > 0 ? settings_.tileRows : smallest << std::max(0, tileProbeStep_ - 1);
    const int span = warmup ? std::min(tile, tileProbeHeight_) : tileProbeHeight_;
    const int end = tileProbeTop_ + span;
    const int batch = std::min(settings_.samples, settings_.hybrid ? 4 : 2);
    bgfx::TextureRegion pixel;
    pixel.init(output_, uint16_t(settings_.resolution.width() / 2), uint16_t(tileProbeTop_), 1, 1);

    // Time the real trace and wait for GPU completion with a one-pixel readback.
    // These passes use the same samples in every candidate and leave render counters at zero.
    QElapsedTimer timer;
    timer.start();
    for (int row = tileProbeTop_; row < end; row += tile)
        dispatch(computeView, row, std::min(tile, end - row), 0, batch);
    requestReadback(pixel, whole(tileProbe_, QSize(1, 1)), &tileProbePixel_);
    while (!pollImage()) {}
    if (!warmup) {
        tileTimes_[size_t(tileProbeStep_ - 1)] = timer.nsecsElapsed();
    } else if (settings_.hybrid) {
        // Remove the synchronization cost from the GPU throughput estimate.
        timer.restart();
        requestReadback(pixel, whole(tileProbe_, QSize(1, 1)), &tileProbePixel_);
        while (!pollImage()) {}
        gpuReadbackNs_ = timer.nsecsElapsed();
    }
    if (++tileProbeStep_ <= candidates) return;

    const auto fastest = std::min_element(tileTimes_.begin(), tileTimes_.begin() + candidates);
    if (settings_.tileRows == 0) tileRows_ = smallest << (fastest - tileTimes_.begin());
    gpuProbeNs_ = std::max(*fastest / 2, *fastest - gpuReadbackNs_);
    qCDebug(pathTraceTiling) << settings_.resolution << "rows" << smallest << smallest * 2 << smallest * 4
                            << "ns" << tileTimes_[0] << tileTimes_[1] << tileTimes_[2] << "selected" << tileRows_;
    releaseHandle(tileProbe_);
}

void BgfxPathTracer::startCpuTiles() {
    const int height = settings_.resolution.height();
    const double gpuTime = std::max<qint64>(1, gpuProbeNs_);
    const double cpuTime = std::max<qint64>(1, cpuProbe_->elapsedNs);
    cpuRows_ = std::clamp(qRound(height * gpuTime / (gpuTime + cpuTime)), 1, height - 1);
    cpuTileRows_ = cpuProbe_->tileRows;
    // Interleave bands across the image so neither device only sees the background
    // or the CAD-heavy center. The GPU gets the complement of the CPU's bands.
    const int zones = std::min(8, height);
    std::vector<PathTraceBand> cpuBands;
    int nextGpu = 0, gpuRows = 0, gpuBandCount = 0;
    // The shader maps consecutive GPU rows back onto the full image.
    // Dispatches keep their calibrated height even across gaps assigned to the CPU.
    const auto addGpuBand = [&](int end) {
        if (end <= nextGpu) return;
        uniforms_[20 + gpuBandCount++] = QVector4D(float(gpuRows), float(nextGpu - gpuRows), 0, 0);
        gpuRows += end - nextGpu;
    };
    for (int zone = 0; zone < zones; ++zone) {
        const int top = height * zone / zones;
        const int bottom = height * (zone + 1) / zones;
        const int rows = (cpuRows_ * bottom + height / 2) / height - (cpuRows_ * top + height / 2) / height;
        if (rows == 0) continue;
        const int first = top + (bottom - top - rows) / 2;
        addGpuBand(first);
        cpuBands.push_back({first, rows});
        nextGpu = first + rows;
    }
    addGpuBand(height);
    uniforms_[6].setY(float(gpuBandCount));
    cpuJob_ = startPathTraceCpuJob(std::move(cpuScene_), cpuBands, cpuTileRows_, settings_.samples, settings_.denoiser);
    qCDebug(pathTraceTiling) << "hybrid CPU rows" << cpuRows_ << "of" << height
        << "CPU tile" << cpuTileRows_ << "GPU tile" << tileRows_ << "probe ms" << cpuTime / 1e6 << gpuTime / 1e6;
    cpuProbe_.reset();
}

QImage BgfxPathTracer::combinedPreview() const {
    QImage combined = readImage_.copy();
    if (!cpuJob_ || combined.isNull()) return combined;
    if (!gpuPreviewReady_) combined.fill(Qt::black);
    for (size_t i = 0; i < cpuJob_->tiles.size(); ++i) {
        const auto &tile = cpuJob_->tiles[i];
        if (cpuJob_->completedTiles[i].load(std::memory_order_acquire)) {
            std::memcpy(combined.scanLine(tile.firstRow), cpuJob_->display.constScanLine(tile.offsetRows),
                        size_t(tile.rows) * combined.bytesPerLine());
        } else {
            for (int y = 0; y < tile.rows; ++y)
                std::fill_n(reinterpret_cast<uint32_t *>(combined.scanLine(tile.firstRow + y)),
                            combined.width(), 0xff000000u);
        }
    }
    return combined;
}

void BgfxPathTracer::uploadCpuDenoiseLayers() {
    const int width = settings_.resolution.width();
    const bgfx::TextureHandle targets[] = {accumulation_, denoiseGuide_};
    const int maxRows = 12 * 1024 * 1024 / (width * int(sizeof(PathTraceHdrPixel)));
    for (size_t layer = 0; layer < std::size(targets); ++layer) {
        int queuedRows = 0;
        for (const auto &tile : cpuJob_->tiles) {
            for (int row = 0; row < tile.rows; row += maxRows) {
                const int rows = std::min(maxRows, tile.rows - row);
                if (queuedRows + rows > maxRows) {
                    bgfx::frame(BGFX_FRAME_FLUSH);
                    queuedRows = 0;
                }
                queuedRows += rows;
                const auto *pixels = cpuJob_->layers[layer].data() + size_t(tile.offsetRows + row) * width;
                bgfx::updateTexture2D(targets[layer], 0, 0, 0, uint16_t(tile.firstRow + row), uint16_t(width),
                    uint16_t(rows), bgfx::copy(pixels, uint32_t(size_t(rows) * width * sizeof(*pixels))));
            }
        }
        bgfx::frame(BGFX_FRAME_FLUSH);
    }
    cpuLayersUploaded_ = true;
}

void BgfxPathTracer::requestReadback(bgfx::TextureHandle source, bgfx::TextureHandle target, void *pixels) {
    requestReadback(whole(source, settings_.resolution), whole(target, settings_.resolution), pixels);
}

void BgfxPathTracer::requestReadback(const bgfx::TextureRegion &source, const bgfx::TextureRegion &destination, void *pixels) {
    bgfx::setViewName(readView, "Final render readback");
    bgfx::blit(readView, destination, source);
    bgfx::frame(BGFX_FRAME_FLUSH);
    readFrame_ = bgfx::read(destination, pixels);
    pendingImage_ = true;
}

bool BgfxPathTracer::pollImage() {
    if (pendingImage_) {
        const auto frame = bgfx::frame(BGFX_FRAME_FLUSH);
        pendingImage_ = int32_t(frame - readFrame_) < 0;
    }
    return !pendingImage_;
}

void BgfxPathTracer::advanceOidn(PathTraceProgress &result) {
    result.samples = samplesDone_;
    result.percent = 99;
    result.denoising = true;
    if (pendingImage_) {
        if (pollImage() && oidnLayersQueued_ == 0) {
            if (profile_) tracedAt_ = jobTimer_.nsecsElapsed();
            gpuPreviewReady_ = true;
            result.image = cpuJob_ ? combinedPreview() : std::move(readImage_);
        }
        return;
    }
    try {
        if (oidnLayersQueued_ < oidnLayers_.size()) {
            const bgfx::TextureHandle sources[] = {accumulation_, oidnGuides_[0], oidnGuides_[1]};
            auto &layer = oidnLayers_[oidnLayersQueued_];
            layer.resize(size_t(settings_.resolution.width()) * settings_.resolution.height());
            requestReadback(sources[oidnLayersQueued_++], oidnReadback_, layer.data());
        } else if (!oidnJob_) {
            if (profile_) readAt_ = jobTimer_.nsecsElapsed();
            if (cpuJob_) {
                const size_t width = size_t(settings_.resolution.width());
                for (size_t layer = 0; layer < oidnLayers_.size(); ++layer) {
                    for (const auto &tile : cpuJob_->tiles)
                        std::copy_n(cpuJob_->layers[layer].data() + size_t(tile.offsetRows) * width,
                                    size_t(tile.rows) * width,
                                    oidnLayers_[layer].data() + size_t(tile.firstRow) * width);
                }
            }
            oidnJob_ = startPathTraceOidn(settings_.denoiser, settings_.resolution, samplesDone_, std::move(oidnLayers_));
        } else if (oidnJob_->ready.load(std::memory_order_acquire)) {
            result.image = std::move(oidnJob_->image);
            result.error = std::move(oidnJob_->error);
            result.denoising = false;
            result.finished = true;
            result.percent = 100;
            if (profile_ && result.error.isEmpty()) {
                filteredAt_ = jobTimer_.nsecsElapsed();
                reportTiming();
            }
            release();
        }
    } catch (const std::bad_alloc &) {
        release();
        result.error = QStringLiteral("Memoria insufficiente per le immagini HDR di Open Image Denoise.");
    }
}

void BgfxPathTracer::advance(PathTraceRequest &request, const std::function<ViewportFrame()> &buildFrame) {
    request.handled = true;
    auto &result = request.progress;
    if (request.cancel) {
        release();
        result.finished = true;
        return;
    }
    if (request.start) {
        profile_ = pathTraceTiming().isDebugEnabled();
        if (profile_) {
            jobTimer_.start();
            geometryNs_ = preparedAt_ = tracedAt_ = filteredAt_ = readAt_ = 0;
        }
        try {
            result.error = start(*request.start, buildFrame());
        } catch (const std::bad_alloc &) {
            release();
            result.error = QStringLiteral("Memoria insufficiente per preparare il render.");
        } catch (const std::system_error &error) {
            release();
            result.error = QStringLiteral("Preparazione parallela del render non riuscita: %1")
                .arg(QString::fromUtf8(error.what()));
        }
        if (!result.error.isEmpty()) return;
        if (profile_) preparedAt_ = jobTimer_.nsecsElapsed();
    }
    if (!bgfx::isValid(program_)) {
        result.error = QStringLiteral("Il dispositivo bgfx ha perso la sessione del render finale.");
        return;
    }
    if (bgfx::isValid(tileProbe_)) {
        result.tuningTiles = true;
        if (!request.start) tuneTiles();
        return;
    }
    if (cpuScene_) {
        result.tuningTiles = true;
        try {
            if (!cpuProbe_) {
                cpuProbe_ = startPathTraceCpuProbe(cpuScene_, {tileProbeTop_, tileProbeHeight_},
                                                   std::min(settings_.samples, 4), settings_.denoiser);
                return;
            }
            if (!cpuProbe_->ready.load(std::memory_order_acquire)) return;
            result.error = cpuProbe_->error;
            if (result.error.isEmpty()) startCpuTiles();
        } catch (const std::exception &error) {
            result.error = QStringLiteral("Impossibile avviare il tracciatore CPU (%1).").arg(QString::fromUtf8(error.what()));
        }
        if (!result.error.isEmpty()) release();
        return;
    }
    result.tileRows = tileRows_;
    result.cpuTileRows = cpuTileRows_;
    result.cpuRows = cpuRows_;
    const bool cpuComplete = !cpuJob_ || cpuJob_->ready.load(std::memory_order_acquire);
    if (cpuJob_ && cpuComplete && !cpuJob_->error.isEmpty()) {
        result.error = cpuJob_->error;
        release();
        return;
    }
    const bool gpuComplete = samplesDone_ == settings_.samples;
    const bool samplesComplete = gpuComplete && cpuComplete;
    if (samplesComplete && isPathTraceOidn(settings_.denoiser)) {
        advanceOidn(result);
        return;
    }

    const int height = settings_.resolution.height();
    const int cpuFinishedRows = cpuJob_ ? cpuJob_->completedRows.load(std::memory_order_relaxed) : 0;
    const bool native = settings_.denoiser == PathTraceDenoiser::Bgfx;
    if (pendingImage_) {
        if (pollImage()) {
            gpuPreviewReady_ = true;
            result.finished = samplesComplete;
            if (result.finished && cpuJob_ && !native && profile_) tracedAt_ = jobTimer_.nsecsElapsed();
            if (cpuJob_ && denoisePass_ != denoisePasses)
                result.image = combinedPreview();
            else
                result.image = result.finished ? std::move(readImage_) : readImage_.copy();
            previewCpuRows_ = cpuFinishedRows;
        }
    } else if (samplesComplete) {
        if (profile_ && cpuJob_ && !cpuLayersUploaded_) tracedAt_ = jobTimer_.nsecsElapsed();
        if (!native) {
            result.finished = true;
            result.image = cpuJob_ ? combinedPreview() : std::move(readImage_);
        } else {
            if (cpuJob_ && !cpuLayersUploaded_) uploadCpuDenoiseLayers();
            const int tile = std::clamp(131072 / settings_.resolution.width(), 8, 128);
            const int rows = std::min(tile, height - rowsDone_);
            denoiseRows(rows);
            rowsDone_ += rows;
            if (rowsDone_ == height) {
                rowsDone_ = 0;
                if (++denoisePass_ == denoisePasses) {
                    if (profile_) filteredAt_ = jobTimer_.nsecsElapsed();
                    requestReadback(output_, readback_, readImage_.bits());
                }
            }
        }
    } else if (!gpuComplete) {
        // Keep GPU submissions bounded and preserve the original preview cadence.
        constexpr int samplesPerSubmit = 524288;
        const int width = settings_.resolution.width();
        const int gpuRows = height - cpuRows_;
        // OIDN amplifica gli arrotondamenti HDR quando una somma intermedia
        // viene scritta in texture. Mantiene uguali i batch per ogni tiling.
        const int batchRows = isPathTraceOidn(settings_.denoiser) ? PathTraceSettings::maxTileRows : tileRows_;
        const int samplesPerTile = std::clamp(samplesPerSubmit / (width * std::min(batchRows, gpuRows)), 2, 8);
        const int untilPreview = 8 - (samplesDone_ + 1) % 8;
        const int steps = samplesDone_ == 0 ? 1
            : std::min({samplesPerTile, untilPreview, settings_.samples - samplesDone_});
        const int rowBudget = samplesPerSubmit / (width * steps);
        int submitted = 0;
        do {
            const int rows = std::min(tileRows_, gpuRows - rowsDone_);
            dispatch(computeView, rowsDone_, rows, samplesDone_, steps);
            rowsDone_ += rows;
            submitted += rows;
        } while (!request.start && rowsDone_ < gpuRows
                 && submitted + std::min(tileRows_, gpuRows - rowsDone_) <= rowBudget);
        bool preview = false;
        if (rowsDone_ == gpuRows) {
            rowsDone_ = 0;
            samplesDone_ += steps;
            const bool finalSamples = samplesDone_ == settings_.samples;
            preview = finalSamples ? !native : samplesDone_ == 1 || (samplesDone_ + 1) % 8 == 0;
            if (profile_ && finalSamples) tracedAt_ = jobTimer_.nsecsElapsed();
        }
        if (preview) requestReadback(output_, readback_, readImage_.bits());
        else bgfx::frame(BGFX_FRAME_FLUSH);
    } else if (cpuFinishedRows != previewCpuRows_) {
        result.image = combinedPreview();
        previewCpuRows_ = cpuFinishedRows;
    }
    const int64_t pixelRowSamples = int64_t(samplesDone_) * (height - cpuRows_)
                                + int64_t(settings_.samples) * cpuFinishedRows;
    result.samples = int(pixelRowSamples / height);
    result.denoising = settings_.denoiser != PathTraceDenoiser::None && samplesComplete && !result.finished;
    result.percent = result.finished ? 100 : std::min(99, int(100 * pixelRowSamples / (int64_t(height) * settings_.samples)));
    if (result.finished) {
        if (profile_) {
            readAt_ = jobTimer_.nsecsElapsed();
            reportTiming();
        }
        release();
    }
}

void BgfxPathTracer::reportTiming() const {
    const auto ms = [](qint64 ns) { return double(ns) / 1.e6; };
    const bool oidn = isPathTraceOidn(settings_.denoiser);
    const auto filterNs = oidn ? filteredAt_ - readAt_ : filteredAt_ > 0 ? filteredAt_ - tracedAt_ : 0;
    const auto readNs = oidn ? readAt_ - tracedAt_ : readAt_ - std::max(tracedAt_, filteredAt_);
    qCDebug(pathTraceTiming).nospace() << "samples=" << settings_.samples
        << " bvh_cache=" << (geometryReused_ ? "hit" : "miss") << " geometry_ms=" << ms(geometryNs_)
        << " prepare_ms=" << ms(preparedAt_) << " trace_ms=" << ms(tracedAt_ - preparedAt_)
        << " readback_ms=" << ms(readNs) << " filter_ms=" << ms(filterNs)
        << " total_ms=" << ms(std::max(readAt_, filteredAt_))
        << " cpu_rows=" << cpuRows_ << " cpu_tile=" << cpuTileRows_ << " gpu_tile=" << tileRows_;
}

void BgfxPathTracer::release(bool clearGeometryCache) {
    viewportLights_.clear();
    previewMeter_.reset();
    if (clearGeometryCache) geometryCache_.reset();
    if (cpuProbe_) cpuProbe_->canceled.store(true, std::memory_order_relaxed);
    if (cpuJob_) cpuJob_->canceled.store(true, std::memory_order_relaxed);
    cpuProbe_.reset();
    cpuJob_.reset();
    cpuScene_.reset();
    cpuRows_ = cpuTileRows_ = previewCpuRows_ = 0;
    gpuPreviewReady_ = cpuLayersUploaded_ = false;
    gpuProbeNs_ = gpuReadbackNs_ = 0;
    tileTimes_ = {};
    if (oidnJob_) oidnJob_->canceled.store(true, std::memory_order_relaxed);
    oidnJob_.reset();
    while (pendingImage_) pollImage();
    releaseHandle(tileProbe_);
    tileProbeStep_ = 0;
    tileRows_ = 0;
    oidnLayers_ = {};
    oidnLayersQueued_ = 0;
    for (auto &guide : oidnGuides_) releaseHandle(guide);
    releaseHandle(oidnReadback_);
    releaseHandle(program_);
    releaseHandle(parameters_);
    releaseHandle(geometrySampler_);
    releaseHandle(environmentSampler_);
    releaseHandle(backgroundSampler_);
    releaseHandle(bodyTextureSampler_);
    releaseHandle(geometry_);
    releaseHandle(accumulation_);
    releaseHandle(output_);
    releaseHandle(readback_);
    releaseHandle(fallback_);
    releaseHandle(denoiseGuide_);
    releaseHandle(denoiseProgram_);
    releaseHandle(denoiseUniform_);
    for (auto &sampler : denoiseSamplers_) releaseHandle(sampler);
    for (auto &texture : denoiseBuffers_) releaseHandle(texture);
    images_.release();
    textures_.release();
    readImage_ = {};
    samplesDone_ = rowsDone_ = denoisePass_ = 0;
}

} // namespace ForgeCad::Gui

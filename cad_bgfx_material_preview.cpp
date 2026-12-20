#include "cad_bgfx_material_preview.h"
#include "cad_bgfx_glass.h"
#include "cad_bgfx_displacement.h"

#include <QMatrix4x4>
#include <QVector2D>
#include <QVector3D>
#include <QVector4D>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace ForgeCad::Gui {
namespace {
constexpr bgfx::ViewId shadowView = 0;
constexpr uint16_t shadowSize = 1024;
constexpr float sampleSpacing = 1.15f;

struct Vertex {
    QVector3D position;
    QVector3D normal;
};

// Profilo tornito comune alle due finiture. Le normali seguono la tangente
// del profilo e sono condivise dai campioni adiacenti.
std::vector<Vertex> buildSample() {
    constexpr std::array<QVector2D, 20> profile{{
        {0.0f, 0.0f}, {.53f, 0.0f}, {.65f, .011f}, {.73f, .044f}, {.781f, .105f},
        {.803f, .182f}, {.811f, .266f}, {.809f, .35f}, {.79f, .486f}, {.752f, .629f},
        {.69f, .787f}, {.606f, .934f}, {.53f, 1.08f}, {.499f, 1.203f}, {.475f, 1.307f},
        {.431f, 1.393f}, {.357f, 1.446f}, {.264f, 1.47f}, {.142f, 1.474f}, {0.0f, 1.474f}
    }};
    constexpr int steps = 96;
    constexpr float fullTurn = 6.28318530718f;
    const auto vertex = [&](size_t row, int column) {
        const float angle = fullTurn * float(column % steps) / steps;
        const float x = std::cos(angle), y = std::sin(angle);
        const auto tangent = profile[std::min(row + 1, profile.size() - 1)] - profile[row > 0 ? row - 1 : 0];
        const float radius = profile[row].x(), height = profile[row].y();
        return Vertex{{radius * x, radius * y, height},
                      QVector3D(tangent.y() * x, tangent.y() * y, -tangent.x()).normalized()};
    };
    std::vector<Vertex> vertices;
    vertices.reserve((profile.size() - 1) * steps * 6);
    for (size_t row = 0; row + 1 < profile.size(); ++row) {
        for (int step = 0; step < steps; ++step) {
            const Vertex a = vertex(row, step), b = vertex(row, step + 1);
            const Vertex c = vertex(row + 1, step), d = vertex(row + 1, step + 1);
            vertices.insert(vertices.end(), {a, b, d, a, d, c});
        }
    }
    return vertices;
}

QMatrix4x4 deviceProjection(QMatrix4x4 projection) {
    if (!bgfx::getCaps()->homogeneousDepth)
        projection.setRow(2, (projection.row(2) + projection.row(3)) * .5f);
    return projection;
}

bgfx::ProgramHandle program(const char *vertexFile, const char *fragmentFile) {
    const auto vertex = loadBgfxShader(vertexFile);
    const auto fragment = loadBgfxShader(fragmentFile);
    if (bgfx::isValid(vertex) && bgfx::isValid(fragment)) return bgfx::createProgram(vertex, fragment, true);
    if (bgfx::isValid(vertex)) bgfx::destroy(vertex);
    if (bgfx::isValid(fragment)) bgfx::destroy(fragment);
    return BGFX_INVALID_HANDLE;
}

template <typename Handle>
void releaseHandle(Handle &handle) {
    if (bgfx::isValid(handle)) bgfx::destroy(handle);
    handle = BGFX_INVALID_HANDLE;
}

bgfx::FrameBufferHandle createShadowTarget() {
    const auto depthFormat = bgfx::getRendererType() == bgfx::RendererType::Metal
        ? bgfx::TextureFormat::D32FS8 : bgfx::TextureFormat::D24S8;
    constexpr uint64_t sampler = BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP
                               | BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT;
    const auto *caps = bgfx::getCaps();
    if (caps->limits.maxTextureSize < shadowSize
        || !(caps->formats[bgfx::TextureFormat::RGBA8] & BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER)
        || !(caps->formats[depthFormat] & BGFX_CAPS_FORMAT_TEXTURE_FRAMEBUFFER)) return BGFX_INVALID_HANDLE;

    auto color = bgfx::createTexture2D(shadowSize, shadowSize, false, 1, bgfx::TextureFormat::RGBA8, BGFX_TEXTURE_RT | sampler);
    auto depth = bgfx::createTexture2D(shadowSize, shadowSize, false, 1, depthFormat, BGFX_TEXTURE_RT | BGFX_TEXTURE_RT_WRITE_ONLY);
    bgfx::FrameBufferHandle target = BGFX_INVALID_HANDLE;
    if (bgfx::isValid(color) && bgfx::isValid(depth)) {
        bgfx::Attachment attachments[2];
        attachments[0].init(color, bgfx::Access::Write, 0, 1, 0, BGFX_ATTACHMENT_NONE);
        attachments[1].init(depth, bgfx::Access::Write, 0, 1, 0, BGFX_ATTACHMENT_NONE);
        if (bgfx::isFrameBufferValid(2, attachments)) target = bgfx::createFrameBuffer(2, attachments);
    }
    releaseHandle(color);
    releaseHandle(depth);
    return target;
}
} // namespace

bool BgfxMaterialPreview::initialize() {
    // Tutte le risorse sono valide insieme o vengono rilasciate sotto.
    if (bgfx::isValid(surface_)) return true;

    surface_ = program("bgfx_material.vert", "bgfx_material.frag");
    depth_ = program("bgfx_material_shadow.vert", "bgfx_material_shadow.frag");
    shadow_ = createShadowTarget();
    camera_ = bgfx::createUniform("u_materialCamera", bgfx::UniformType::Vec4);
    light_ = bgfx::createUniform("u_renderLightInfo", bgfx::UniformType::Vec4);
    lightSampler_ = bgfx::createUniform("s_renderLights", bgfx::UniformType::Sampler);
    material_ = bgfx::createUniform("u_surfaceMaterial", bgfx::UniformType::Vec4);
    properties_ = bgfx::createUniform("u_surfaceProperties", bgfx::UniformType::Vec4);
    stage_ = bgfx::createUniform("u_materialStage", bgfx::UniformType::Vec4);
    shadowMatrix_ = bgfx::createUniform("u_materialShadowMatrix", bgfx::UniformType::Mat4);
    options_ = bgfx::createUniform("u_materialOptions", bgfx::UniformType::Vec4);
    shadowTexture_ = bgfx::createUniform("s_materialShadow", bgfx::UniformType::Sampler);
    backgroundProgram_ = program("bgfx_glass.vert", "bgfx_material_backdrop.frag");
    backgroundSampler_ = bgfx::createUniform("s_materialBackdrop", bgfx::UniformType::Sampler);
    backgroundScale_ = bgfx::createUniform("u_materialBackdrop", bgfx::UniformType::Vec4);
    environmentSampler_ = bgfx::createUniform("s_materialEnvironment", bgfx::UniformType::Sampler);
    sceneImages_ = bgfx::createUniform("u_sceneImages", bgfx::UniformType::Vec4);
    bodyTexture_ = bgfx::createUniform("s_bodyTexture", bgfx::UniformType::Sampler);
    bodyTextureRect_ = bgfx::createUniform("u_bodyTextureRect", bgfx::UniformType::Vec4);
    bodyTextureProjection_ = bgfx::createUniform("u_bodyTextureProjection", bgfx::UniformType::Vec4);
    bgfx::VertexLayout screen;
    screen.begin().add(bgfx::Attrib::Position, 2, bgfx::AttribType::Float).end();
    const float triangle[]{0, 0, 2, 0, 0, 2};
    backgroundTriangle_ = bgfx::createVertexBuffer(bgfx::copy(triangle, sizeof(triangle)), screen);
    const uint32_t black = 0xff000000;
    emptyTexture_ = bgfx::createTexture2D(1, 1, false, 1, bgfx::TextureFormat::RGBA8, 0,
                                          bgfx::copy(&black, sizeof(black)));
    bgfx::VertexLayout layout;
    layout.begin().add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
                  .add(bgfx::Attrib::Normal, 3, bgfx::AttribType::Float).end();
    if (layout.getStride() == sizeof(Vertex)) {
        const auto vertices = buildSample();
        sample_ = bgfx::createVertexBuffer(bgfx::copy(vertices.data(), uint32_t(vertices.size() * sizeof(Vertex))), layout);
        const QVector3D up(0, 0, 1);
        constexpr float span = renderFloorSpan;
        const Vertex a{{-span, -span, 0}, up}, b{{span, -span, 0}, up};
        const Vertex c{{span, span, 0}, up}, d{{-span, span, 0}, up};
        const std::array<Vertex, 6> floor{a, b, c, a, c, d};
        floor_ = bgfx::createVertexBuffer(bgfx::copy(floor.data(), sizeof(floor)), layout);
    }
    if (bgfx::isValid(surface_) && bgfx::isValid(depth_) && bgfx::isValid(shadow_)
        && bgfx::isValid(camera_) && bgfx::isValid(light_) && bgfx::isValid(lightSampler_) && bgfx::isValid(material_)
        && bgfx::isValid(properties_) && bgfx::isValid(stage_) && bgfx::isValid(shadowMatrix_) && bgfx::isValid(options_) && bgfx::isValid(shadowTexture_)
        && bgfx::isValid(sample_) && bgfx::isValid(floor_) && bgfx::isValid(emptyTexture_)
        && bgfx::isValid(backgroundProgram_) && bgfx::isValid(backgroundTriangle_)
        && bgfx::isValid(backgroundSampler_) && bgfx::isValid(backgroundScale_)
        && bgfx::isValid(environmentSampler_) && bgfx::isValid(sceneImages_)
        && bgfx::isValid(bodyTexture_) && bgfx::isValid(bodyTextureRect_)
        && bgfx::isValid(bodyTextureProjection_)) return true;
    release();
    return false;
}

void BgfxMaterialPreview::release() {
    releaseHandle(shadow_);
    releaseHandle(surface_);
    releaseHandle(depth_);
    releaseHandle(sample_);
    releaseHandle(floor_);
    releaseHandle(displacedFloor_);
    floorTexture_ = {};
    releaseHandle(camera_);
    releaseHandle(light_);
    releaseHandle(lightSampler_);
    releaseHandle(lightData_);
    lightDataSize_ = {};
    lightDataCache_.clear();
    releaseHandle(material_);
    releaseHandle(properties_);
    releaseHandle(stage_);
    releaseHandle(shadowMatrix_);
    releaseHandle(options_);
    releaseHandle(shadowTexture_);
    images_.release();
    textures_.release();
    releaseHandle(bodyTexture_);
    releaseHandle(bodyTextureRect_);
    releaseHandle(bodyTextureProjection_);
    releaseHandle(emptyTexture_);
    releaseHandle(backgroundProgram_);
    releaseHandle(backgroundTriangle_);
    releaseHandle(backgroundSampler_);
    releaseHandle(backgroundScale_);
    releaseHandle(environmentSampler_);
    releaseHandle(sceneImages_);
}

bool BgfxMaterialPreview::drawPreviewImage(QSize pixels, bgfx::TextureHandle image) {
    if (!bgfx::isValid(image) || !initialize()) return false;
    bgfx::setViewName(bgfxSceneView, "Path tracing preview");
    bgfx::setViewRect(bgfxSceneView, 0, 0, uint16_t(pixels.width()), uint16_t(pixels.height()));
    bgfx::setViewMode(bgfxSceneView, bgfx::ViewMode::Sequential);
    bgfx::setViewClear(bgfxSceneView, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH | BGFX_CLEAR_STENCIL, 0x18202dff, 1.f, 0);
    const QVector4D scale(1, 1, 0, 0);
    bgfx::setUniform(backgroundScale_, &scale);
    bgfx::setTexture(0, backgroundSampler_, image, BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
    bgfx::setVertexBuffer(0, backgroundTriangle_);
    bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_MSAA);
    bgfx::submit(bgfxSceneView, backgroundProgram_);
    return true;
}

bool BgfxMaterialPreview::draw(const QSize &pixels, const MaterialPreviewOptions &options) {
    if (pixels.isEmpty() || !initialize()) return false;
    QMatrix4x4 view, projection, left, right;
    view.lookAt({1.05f, -9.1f, 4.05f}, {0, 0, .66f}, {0, 0, 1});
    const float aspect = float(pixels.width()) / float(pixels.height());
    const float halfHeight = std::max(1.38f, 2.64f / aspect);
    projection.ortho(-halfHeight * aspect, halfHeight * aspect, -halfHeight, halfHeight, .1f, 60.f);
    left.translate(-sampleSpacing, 0, 0);
    right.translate(sampleSpacing, 0, 0);
    return drawCad(pixels, options, view, projection, {-2.0f, -.82f, 0}, {2.0f, .82f, 1.48f}, {
        {sample_, left, {.57f, .59f, .61f}, 1, .10f, 1, {-sampleSpacing, 0, .74f}},
        {sample_, right, {.82f, .84f, .88f}, 1, .38f, 1, {sampleSpacing, 0, .74f}}
    });
}

bool BgfxMaterialPreview::drawCad(const QSize &pixels, const MaterialPreviewOptions &options,
                                  const QMatrix4x4 &view, const QMatrix4x4 &projection,
                                  const QVector3D &minimum, const QVector3D &maximum,
                                  std::vector<Body> bodies, const RenderSceneAssets &assets,
                                  const QVector4D &textureProjection) {
    if (pixels.isEmpty() || !initialize()) return false;
    QList<QByteArray> textureSources;
    textureSources.reserve(qsizetype(bodies.size()));
    for (const auto &body : bodies) textureSources.append(body.texture.image);
    const auto &ground = assets.floorMaterial;
    if (options.floor) textureSources.append(ground.texture.image);
    const auto previousAtlas = textures_.texture();
    const bool textured = textures_.update(textureSources) && bgfx::isValid(textures_.texture());
    if (textured && previousAtlas.idx != textures_.texture().idx) bgfx::frame(BGFX_FRAME_FLUSH);
    for (size_t i = 0; i < bodies.size(); ++i) bodies[i].textureRect = textures_.rect(qsizetype(i));
    images_.update(assets);
    const bool backdrop = bgfx::isValid(images_.background());
    const bool hdri = bgfx::isValid(images_.environment());
    const auto center = (minimum + maximum) * .5f;
    const float radius = std::max((maximum - minimum).length() * .5f, .001f);
    const auto floorPose = renderFloorPose(assets, minimum, maximum, radius * .0003f);
    const auto floorNormal = floorPose.rotation.rotatedVector({0, 0, 1});
    const auto studioPosition = center + radius * QVector3D(-1.5f, -.88f, 2.75f);
    const int lightCount = assets.lights ? int(assets.lights->size()) : 1;
    const int lightWidth = std::min({std::max(1, lightCount * 2), 256, int(bgfx::getCaps()->limits.maxTextureSize)});
    const int lightHeight = std::max(1, (lightCount * 2 + lightWidth - 1) / lightWidth);
    const QSize lightSize(lightWidth, lightHeight);
    std::vector<QVector4D> lightData(size_t(lightWidth) * size_t(lightHeight));
    int shadowLight = -1;
    float strongest = 0;
    for (int i = 0; i < lightCount; ++i) {
        const auto *light = assets.lights ? &assets.lights->at(i) : nullptr;
        const auto position = light ? light->position : studioPosition;
        const auto radiance = light ? light->radiance() : QVector3D(1.f, .92f, .8f);
        const float extent = light ? .5f * std::max(light->size.x(), light->size.y()) : radius * .32f;
        const auto offset = position - center;
        const float strength = QVector3D::dotProduct(radiance, {.2126f, .7152f, .0722f});
        if (QVector3D::dotProduct(position - floorPose.origin, floorNormal) > .02f * radius
            && offset.lengthSquared() > .001f * radius * radius && strength > strongest) {
            shadowLight = i;
            strongest = strength;
        }
        lightData[2 * size_t(i)] = QVector4D(position, std::max(offset.lengthSquared(), radius * radius));
        lightData[2 * size_t(i) + 1] = QVector4D(radiance, extent);
    }
    if (!bgfx::isValid(lightData_) || lightSize != lightDataSize_) {
        const auto texture = bgfx::createTexture2D(uint16_t(lightWidth), uint16_t(lightHeight), false, 1,
            bgfx::TextureFormat::RGBA32F, BGFX_SAMPLER_POINT | BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP);
        if (!bgfx::isValid(texture)) return false;
        releaseHandle(lightData_);
        lightData_ = texture;
        lightDataSize_ = lightSize;
        lightDataCache_.clear();
    }
    if (lightData != lightDataCache_) {
        bgfx::updateTexture2D(lightData_, 0, 0, 0, 0, uint16_t(lightWidth), uint16_t(lightHeight),
                              bgfx::copy(lightData.data(), uint32_t(lightData.size() * sizeof(QVector4D))));
        lightDataCache_ = std::move(lightData);
    }
    const QVector4D lampInfo(float(lightCount), float(lightWidth), float(lightHeight), 0.f);
    const bool shadows = options.shadows && options.floor && shadowLight >= 0;
    QMatrix4x4 lightView, lightProjection, shadowTransform, floor;
    floor.translate(floorPose.origin);
    floor.rotate(floorPose.rotation);
    floor.scale(radius);
    const bool relief = options.floor && ground.texture.displaces();
    if (!relief) {
        releaseHandle(displacedFloor_);
        floorTexture_ = {};
    } else if (!bgfx::isValid(displacedFloor_) || floorRadius_ != radius || !(floorTexture_ == ground.texture)) {
        const auto mesh = renderFloorMesh(ground.texture, radius);
        if (mesh.empty()) return false;
        bgfx::VertexLayout layout;
        layout.begin().add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
                      .add(bgfx::Attrib::Normal, 3, bgfx::AttribType::Float).end();
        releaseHandle(displacedFloor_);
        displacedFloor_ = bgfx::createVertexBuffer(
            bgfx::copy(mesh.data(), uint32_t(mesh.size() * sizeof(RenderFloorVertex))), layout);
        if (!bgfx::isValid(displacedFloor_)) return false;
        floorRadius_ = radius;
        floorTexture_ = ground.texture;
    }

    if (shadows) {
        const auto lamp = lightDataCache_[2 * size_t(shadowLight)].toVector3D();
        const auto offset = lamp - center;
        const float distance = offset.length();
        const auto up = std::abs(offset.z()) > .96f * distance ? QVector3D(0, 1, 0) : QVector3D(0, 0, 1);
        lightView.lookAt(lamp, center, up);
        const float extent = radius * 2.3f;
        lightProjection.ortho(-extent, extent, -extent, extent,
                              std::max(radius * .002f, distance - radius * 2.5f), distance + radius * 3.f);
        shadowTransform = lightProjection * lightView;
        lightProjection = deviceProjection(lightProjection);
        bgfx::setViewName(shadowView, "Material shadow");
        bgfx::setViewFrameBuffer(shadowView, shadow_);
        bgfx::setViewRect(shadowView, 0, 0, shadowSize, shadowSize);
        bgfx::setViewTransform(shadowView, lightView.constData(), lightProjection.constData());
        bgfx::setViewClear(shadowView, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, 0xffffffff, 1.f);
        bgfx::touch(shadowView);
        for (const auto &body : bodies) {
            const QVector4D properties(body.metallic, body.roughness, body.opacity, 0);
            bgfx::setUniform(properties_, &properties);
            bgfx::setTransform(body.transform.constData());
            bgfx::setVertexBuffer(0, body.buffer);
            if (bgfx::isValid(body.indices)) bgfx::setIndexBuffer(body.indices);
            bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_Z | BGFX_STATE_DEPTH_TEST_LESS);
            bgfx::submit(shadowView, depth_);
        }
    }

    const auto corrected = deviceProjection(projection);
    bgfx::setViewName(bgfxSceneView, "ForgeCAD scene");
    bgfx::setViewRect(bgfxSceneView, 0, 0, uint16_t(pixels.width()), uint16_t(pixels.height()));
    bgfx::setViewMode(bgfxSceneView, bgfx::ViewMode::Sequential);
    bgfx::setViewTransform(bgfxSceneView, view.constData(), corrected.constData());
    bgfx::setViewClear(bgfxSceneView, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH | BGFX_CLEAR_STENCIL, 0x18202dff, 1.f, 0);
    bgfx::touch(bgfxSceneView);
    if (backdrop) {
        const auto size = images_.backgroundSize();
        const float aspect = float(pixels.width()) / float(pixels.height());
        const float imageAspect = float(size.width()) / float(size.height());
        const QVector4D scale(std::min(1.f, aspect / imageAspect), std::min(1.f, imageAspect / aspect), 0, 0);
        bgfx::setUniform(backgroundScale_, &scale);
        bgfx::setTexture(0, backgroundSampler_, images_.background());
        bgfx::setVertexBuffer(0, backgroundTriangle_);
        bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_MSAA);
        bgfx::submit(bgfxSceneView, backgroundProgram_);
    }
    const bool photoShadow = backdrop && assets.floorShadowsOnPhoto;
    const QVector4D imageFlags(hdri ? assets.environmentIntensity : -1.f, images_.environmentMaxLod(),
                               photoShadow ? 1.f : 0.f, float(shadowLight));
    const QVector4D camera(view.row(2).toVector3D(), 0.f);
    const QVector4D stage(center, radius);
    const auto textureStage = textureProjection.w() > 0.f ? textureProjection : stage;
    const QVector4D controls(options.reflections ? 1.f : 0.f, shadows ? 1.f : 0.f,
                             bgfx::getCaps()->originBottomLeft ? 1.f : -1.f, 1.f / shadowSize);
    const auto submit = [&](const Body &body, bool groundSurface) {
        const QVector4D color(body.color, body.textureRect.w() > 0 ? body.texture.repeat : 0);
        const QVector4D properties(body.metallic, body.roughness, body.opacity, groundSurface ? -body.ior : body.ior);
        bgfx::setTransform(body.transform.constData());
        bgfx::setVertexBuffer(0, body.buffer);
        if (bgfx::isValid(body.indices)) bgfx::setIndexBuffer(body.indices);
        bgfx::setUniform(camera_, &camera);
        bgfx::setUniform(light_, &lampInfo);
        bgfx::setTexture(3, lightSampler_, lightData_);
        bgfx::setUniform(material_, &color);
        bgfx::setUniform(properties_, &properties);
        bgfx::setUniform(stage_, &stage);
        bgfx::setUniform(shadowMatrix_, shadowTransform.constData());
        bgfx::setUniform(options_, &controls);
        bgfx::setTexture(0, shadowTexture_, bgfx::getTexture(shadow_));
        bgfx::setTexture(1, environmentSampler_, hdri ? images_.environment() : emptyTexture_);
        bgfx::setUniform(sceneImages_, &imageFlags);
        bgfx::setTexture(2, bodyTexture_, textured ? textures_.texture() : emptyTexture_);
        bgfx::setUniform(bodyTextureRect_, &body.textureRect);
        bgfx::setUniform(bodyTextureProjection_, &textureStage);
        const bool transparentSolid = !groundSurface && body.opacity < .999f && body.solid;
        const bool blend = body.opacity < .999f || (groundSurface && photoShadow);
        const uint64_t depthOrBlend = blend ? BGFX_STATE_BLEND_ALPHA : BGFX_STATE_WRITE_Z;
        const uint64_t cull = transparentSolid ? BGFX_STATE_CULL_CCW : 0;
        bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | depthOrBlend | cull
                       | BGFX_STATE_FRONT_CCW | BGFX_STATE_DEPTH_TEST_LEQUAL | BGFX_STATE_MSAA);
        bgfx::submit(bgfxSceneView, surface_);
    };
    const auto linear = [](float channel) {
        return channel <= .04045f ? channel / 12.92f : std::pow((channel + .055f) / 1.055f, 2.4f);
    };
    if (options.floor) {
        const auto &color = ground.color;
        submit({relief ? displacedFloor_ : floor_, floor,
                {linear(color.redF()), linear(color.greenF()), linear(color.blueF())},
                float(ground.metallic), float(ground.roughness), float(ground.opacity), floorPose.origin,
                false, ground.texture, float(ground.ior), textures_.rect(bodies.size())}, true);
    }
    const auto transparent = std::stable_partition(bodies.begin(), bodies.end(), [](const Body &body) {
        return body.opacity >= .999f;
    });
    std::stable_sort(transparent, bodies.end(), [&](const Body &a, const Body &b) {
        return view.map(a.center).z() < view.map(b.center).z();
    });
    for (const auto &body : bodies) submit(body, false);
    return true;
}

} // namespace ForgeCad::Gui

#pragma once

#include "cad_render_material_preview.h"
#include "cad_bgfx_render_images.h"

#include <bgfx/bgfx.h>
#include <QSize>
#include <QMatrix4x4>
#include <QVector3D>
#include <array>
#include <vector>

namespace ForgeCad::Gui {

// La scena di prova usa il device e il target colore della vista bgfx.
class BgfxMaterialPreview {
public:
    struct Body {
        bgfx::VertexBufferHandle buffer;
        QMatrix4x4 transform;
        QVector3D color;
        float metallic;
        float roughness;
        float opacity;
        QVector3D center;
        bool solid = true;
        RenderTexture texture{};
        float ior = 1.5f;
        QVector4D textureRect{};
        bgfx::IndexBufferHandle indices = BGFX_INVALID_HANDLE;
    };
    bool draw(const QSize &pixels, const MaterialPreviewOptions &options);
    bool drawPreviewImage(QSize pixels, bgfx::TextureHandle image);
    bool drawCad(const QSize &pixels, const MaterialPreviewOptions &options, const QMatrix4x4 &view,
                 const QMatrix4x4 &projection, const QVector3D &minimum, const QVector3D &maximum,
                 std::vector<Body> bodies, const RenderSceneAssets &assets = {},
                 const QVector4D &textureProjection = {});
    bool needsImageUpload(const RenderSceneAssets &assets) const { return images_.needsUpload(assets); }
    void release();

private:
    bool initialize();

    bgfx::ProgramHandle surface_ = BGFX_INVALID_HANDLE;
    bgfx::ProgramHandle depth_ = BGFX_INVALID_HANDLE;
    bgfx::FrameBufferHandle shadow_ = BGFX_INVALID_HANDLE;
    bgfx::VertexBufferHandle sample_ = BGFX_INVALID_HANDLE;
    bgfx::VertexBufferHandle floor_ = BGFX_INVALID_HANDLE;
    bgfx::VertexBufferHandle displacedFloor_ = BGFX_INVALID_HANDLE;
    RenderTexture floorTexture_;
    float floorRadius_ = 0.f;
    bgfx::UniformHandle camera_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle light_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle lightSampler_ = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle lightData_ = BGFX_INVALID_HANDLE;
    QSize lightDataSize_;
    std::vector<QVector4D> lightDataCache_;
    bgfx::UniformHandle material_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle properties_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle stage_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle shadowMatrix_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle options_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle shadowTexture_ = BGFX_INVALID_HANDLE;
    BgfxRenderImages images_;
    BgfxBodyTextures textures_;
    bgfx::UniformHandle bodyTexture_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle bodyTextureRect_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle bodyTextureProjection_ = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle emptyTexture_ = BGFX_INVALID_HANDLE;
    bgfx::ProgramHandle backgroundProgram_ = BGFX_INVALID_HANDLE;
    bgfx::VertexBufferHandle backgroundTriangle_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle backgroundSampler_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle backgroundScale_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle environmentSampler_ = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle sceneImages_ = BGFX_INVALID_HANDLE;
};

} // namespace ForgeCad::Gui

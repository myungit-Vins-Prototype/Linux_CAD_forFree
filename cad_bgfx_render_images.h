#pragma once

#include "cad_render_scene_assets.h"
#include <QImage>
#include <QList>
#include <QSize>
#include <QVector4D>
#include <bgfx/bgfx.h>
#include <vector>

namespace ForgeCad::Gui {

struct PathTraceTextureSnapshot {
    QImage background, bodies;
    QSize environmentSize;
    std::vector<QVector4D> environment;
};

QImage decodeRenderColorTexture(const QByteArray &bytes);

// Texture e chiavi condividono la durata del device del viewport.
class BgfxRenderImages {
public:
    bool needsUpload(const RenderSceneAssets &assets) const;
    void update(const RenderSceneAssets &assets, PathTraceTextureSnapshot *snapshot = nullptr);
    void release();
    bgfx::TextureHandle background() const { return background_; }
    bgfx::TextureHandle environment() const { return environment_; }
    const QSize &backgroundSize() const { return backgroundSize_; }
    float environmentMaxLod() const { return environmentMaxLod_; }

private:
    QByteArray backgroundData_, environmentData_;
    QSize backgroundSize_;
    bgfx::TextureHandle background_ = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle environment_ = BGFX_INVALID_HANDLE;
    float environmentMaxLod_ = 0;
};

// RGBA8 atlas shared by the preview and the final path tracing implementation.
class BgfxBodyTextures {
public:
    bool update(const QList<QByteArray> &sources, QImage *snapshot = nullptr);
    void release();
    bgfx::TextureHandle texture() const { return texture_; }
    QVector4D rect(qsizetype body) const { return rects_.value(body); }

private:
    QList<QByteArray> sources_;
    QList<QVector4D> rects_;
    bgfx::TextureHandle texture_ = BGFX_INVALID_HANDLE;
    bool valid_ = true;
};

} // namespace ForgeCad::Gui

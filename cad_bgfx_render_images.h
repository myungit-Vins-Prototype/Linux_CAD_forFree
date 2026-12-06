#pragma once

#include "cad_render_scene_assets.h"
#include <QSize>
#include <bgfx/bgfx.h>

namespace ForgeCad::Gui {

// Texture e chiavi condividono la durata del device del viewport.
class BgfxRenderImages {
public:
    bool needsUpload(const RenderSceneAssets &assets) const;
    void update(const RenderSceneAssets &assets);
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

} // namespace ForgeCad::Gui

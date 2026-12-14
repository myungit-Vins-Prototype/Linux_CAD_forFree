#ifndef FORGECAD_BGFX_METAL_H
#define FORGECAD_BGFX_METAL_H

#include "cad_render_metrics.h"
#include <QtCore/QString>

namespace bgfx { struct Init; }

namespace ForgeCad::Gui {

class BgfxMetalDevice {
public:
    BgfxMetalDevice() = default;
    BgfxMetalDevice(const BgfxMetalDevice &) = delete;
    BgfxMetalDevice &operator=(const BgfxMetalDevice &) = delete;
    ~BgfxMetalDevice();
    bool initialize(bgfx::Init &init);
    QString name() const;
    GraphicsMemoryBudget memory() const;

private:
    void *device_ = nullptr;
    void *queue_ = nullptr;
};

}
#endif

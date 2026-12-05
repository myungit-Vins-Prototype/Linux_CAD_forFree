#ifndef FORGECAD_BGFX_METAL_H
#define FORGECAD_BGFX_METAL_H

#include "cad_render_metrics.h"
#include <QtCore/QString>

class QRhi;
namespace bgfx { struct Init; }

namespace ForgeCad::Gui {

bool setupBgfxMetalDevice(QRhi &rhi, bgfx::Init &init, QString &adapter);
GraphicsMemoryBudget bgfxMetalMemory(void *nativeDevice);
void drainBgfxMetalQueue(void *nativeQueue);

}
#endif

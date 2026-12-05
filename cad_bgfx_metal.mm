#include "cad_bgfx_metal.h"

#import <Metal/Metal.h>

#include <bgfx/bgfx.h>
#include <rhi/qrhi.h>
#include <rhi/qrhi_platform.h>

namespace ForgeCad::Gui {

bool setupBgfxMetalDevice(QRhi &rhi, bgfx::Init &init, QString &adapter) {
    if (rhi.backend() != QRhi::Metal) return false;
    const auto *handles = static_cast<const QRhiMetalNativeHandles *>(rhi.nativeHandles());
    if (!handles || !handles->dev || !handles->cmdQueue) return false;
    init.type = bgfx::RendererType::Metal;
    init.platformData.context = (__bridge void *)handles->dev;
    init.platformData.queue = (__bridge void *)handles->cmdQueue;
    id<MTLDevice> device = (__bridge id<MTLDevice>)init.platformData.context;
    adapter = QString::fromUtf8([device.name UTF8String]);
    return true;
}

GraphicsMemoryBudget bgfxMetalMemory(void *nativeDevice) {
    id<MTLDevice> device = (__bridge id<MTLDevice>)nativeDevice;
    const auto kind = device.hasUnifiedMemory ? GraphicsMemoryBudget::Kind::MetalUnified
                                              : GraphicsMemoryBudget::Kind::MetalDedicated;
    return {kind, device.currentAllocatedSize, device.recommendedMaxWorkingSetSize};
}

void drainBgfxMetalQueue(void *nativeQueue) {
    // Solo al ritiro dei framebuffer, dopo avere smaltito i submit bgfx.
    @autoreleasepool {
        id<MTLCommandQueue> queue = (__bridge id<MTLCommandQueue>)nativeQueue;
        id<MTLCommandBuffer> fence = [queue commandBuffer];
        [fence commit];
        [fence waitUntilCompleted];
    }
}

}

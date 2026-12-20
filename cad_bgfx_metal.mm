#include "cad_bgfx_metal.h"
#include "cad_memory.h"

#import <Metal/Metal.h>

#include <bgfx/bgfx.h>

namespace ForgeCad::Gui {

bool BgfxMetalDevice::initialize(bgfx::Init &init) {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    id<MTLCommandQueue> queue = [device newCommandQueue];
    if (!device || !queue) return false;
    device_ = (__bridge_retained void *)device;
    queue_ = (__bridge_retained void *)queue;
    init.platformData.context = device_;
    init.platformData.queue = queue_;
    return true;
}

BgfxMetalDevice::~BgfxMetalDevice() {
    if (queue_) (void)CFBridgingRelease(queue_);
    if (device_) (void)CFBridgingRelease(device_);
}

QString BgfxMetalDevice::name() const {
    id<MTLDevice> device = (__bridge id<MTLDevice>)device_;
    return QString::fromUtf8([device.name UTF8String]);
}

GraphicsMemoryBudget BgfxMetalDevice::memory() const {
    id<MTLDevice> device = (__bridge id<MTLDevice>)device_;
    const auto kind = device.hasUnifiedMemory ? GraphicsMemoryBudget::Kind::MetalUnified
                                              : GraphicsMemoryBudget::Kind::MetalDedicated;
    return {kind, device.currentAllocatedSize, device.recommendedMaxWorkingSetSize,
            device.hasUnifiedMemory ? availableMemoryBytes() : 0};
}

}

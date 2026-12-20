#include "cad_d3d11_memory.h"
#include "cad_memory.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <dxgi1_4.h>

namespace ForgeCad::Gui {

D3D11Memory::~D3D11Memory() {
    if (adapter_) adapter_->Release();
}

void D3D11Memory::attach(void *context) {
    if (!context || adapter_) return;
    auto *device = static_cast<ID3D11Device *>(context);
    IDXGIDevice *dxgi = nullptr;
    if (FAILED(device->QueryInterface(IID_IDXGIDevice, reinterpret_cast<void **>(&dxgi)))) return;
    IDXGIAdapter *adapter = nullptr;
    const auto result = dxgi->GetAdapter(&adapter);
    dxgi->Release();
    if (FAILED(result)) return;
    const auto query = adapter->QueryInterface(IID_IDXGIAdapter3, reinterpret_cast<void **>(&adapter_));
    adapter->Release();
    if (FAILED(query)) return;
    D3D11_FEATURE_DATA_D3D11_OPTIONS2 options{};
    unified_ = SUCCEEDED(device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS2, &options, sizeof(options)))
        && options.UnifiedMemoryArchitecture;
}

std::optional<GraphicsMemoryBudget> D3D11Memory::memory() const {
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if (!adapter_ || FAILED(adapter_->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)))
        return std::nullopt;
    using Kind = GraphicsMemoryBudget::Kind;
    return GraphicsMemoryBudget{unified_ ? Kind::D3D11Unified : Kind::D3D11Local,
                                info.CurrentUsage, info.Budget, unified_ ? availableMemoryBytes() : 0};
}

}

#pragma once

#include "cad_render_metrics.h"

struct IDXGIAdapter3;

namespace ForgeCad::Gui {

// L'adattatore è quello del device bgfx, anche con due GPU dello stesso tipo.
// La sessione conserva una sola interfaccia DXGI condivisa dalle sue viste.
class D3D11Memory {
public:
    D3D11Memory() = default;
    D3D11Memory(const D3D11Memory &) = delete;
    D3D11Memory &operator=(const D3D11Memory &) = delete;
    ~D3D11Memory();
    void attach(void *device);
    std::optional<GraphicsMemoryBudget> memory() const;

private:
    IDXGIAdapter3 *adapter_ = nullptr;
    bool unified_ = false;
};

}

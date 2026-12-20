#include "cad_memory.h"
#include "cad_mesh_page_policy.h"
#include <atomic>
#include <thread>
#include "cad_mesh_upload_budget.h"
#include <iostream>
#include <string_view>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "cad_d3d11_memory.h"
#include <d3d11.h>
#elif defined(FORGECAD_TEST_METAL)
#include "cad_bgfx_metal.h"
#include <bgfx/bgfx.h>
#endif

using namespace ForgeCad;
namespace {
constexpr std::uint64_t MiB = 1024 * 1024;
bool policyTests() {
    using Policy = NativeMemory::MeshPagePolicy;
    constexpr auto low = Policy::lowThreshold, base = Policy::baseThreshold, high = Policy::reuseThreshold;
    static_assert(low == 65536 && base == 131072 && high == 262144);
    Policy p;
    if (p.threshold(base, 0) != base) return false;
    p.sample(1024 * MiB);
    if (p.threshold(base, 0) != base) return false;
    p.sample(1024 * MiB - 1);
    if (p.threshold(base, 0) != low) return false;
    p.sample(0);
    if (p.threshold(base, 0) != low) return false;
    p.sample(1536 * MiB - 1);
    if (p.threshold(base, 0) != low) return false;
    p.sample(1536 * MiB);
    if (p.threshold(base, 0) != base) return false;
    p.acquired(512 * MiB - 1, 0);
    if (p.threshold(base, 0) != base) return false;
    p.acquired(1, 0);
    if (p.threshold(base, 0) != low) return false;
    p.released(256 * MiB - 1, 0, 0);
    if (p.threshold(base, 0) != low) return false;
    p.released(256 * MiB + 1, 0, 0);
    if (p.liveBytes() || p.threshold(base, 0) != base) return false;

    // Rilasci e richieste nella stessa classe, nessuna dipendenza dal timer reale.
    for (auto bytes : {base, base + 32768, base + 65536, high - 1}) {
        for (int cost : {999, 1000}) {
            Policy q;
            q.sample(4096 * MiB);
            for (int i = 0; i < 4; ++i) {
                q.acquired(bytes, cost);
                q.released(bytes, i, 1000);
                if (q.threshold(bytes, i) != (i == 3 && cost == 1000 ? high : base)) return false;
            }
            if (q.threshold(high, 5) != base || q.threshold(base - 1, 5) != base
                || q.threshold(bytes ^ 32768, 5) != base) return false;
            q.sample(4096 * MiB - 1);
            if (q.threshold(bytes, 10) != base) return false;
            q.sample(1);
            if (q.threshold(bytes, 11) != low) return false;
            q.sample(8192 * MiB);
            if (q.threshold(bytes, 2000) != base) return false;
        }
    }
    p.sample(8192 * MiB);
    p.acquired(base, 5000);
    p.released(base, 1, 5000);
    for (int i = 0; i < 10; ++i) if (p.threshold(base, i + 1) != base) return false;
    return true;
}

bool parallelPages() {
    using namespace NativeMemory;
    const auto before = meshPageStats();
    std::atomic<bool> ok{true};
    const auto worker = [&] {
        for (unsigned i = 0; i < 64; ++i) {
            const std::size_t bytes = 131072 + (i % 4) * 32768;
            const auto limit = meshPageThreshold(bytes);
            if (limit != 65536 && limit != 131072 && limit != 262144) ok = false;
            auto *p = static_cast<unsigned char *>(allocateMeshPages(bytes));
            if (!p) { ok = false; continue; }
            p[bytes-1] = 77;
            freeMeshPages(p, bytes);
        }
    };
    std::thread a(worker), b(worker), c(worker);
    worker();
    a.join();
    b.join();
    c.join();
    const auto after = meshPageStats();
    const auto decisions = [](MeshPageStats s) {
        return s.smallDecisions + s.normalDecisions + s.largeDecisions;
    };
    std::cout << "decisions=" << decisions(after) - decisions(before)
              << " live=" << after.liveBytes << '\n';
    return ok && before.liveBytes == after.liveBytes && decisions(after) - decisions(before) == 256;
}

bool pages() {
    using namespace NativeMemory;
    if (allocateMeshPages(0)) return false;
    freeMeshPages(nullptr, 0);
    constexpr std::size_t bytes = 2 * MiB + 17;
    for (int i = 0; i < 12; ++i) {
        auto *p = static_cast<volatile unsigned char *>(allocateMeshPages(bytes));
        if (!p) return false;
        const bool zero = p[0] == 0 && p[bytes-1] == 0;
        for (std::size_t j = 0; j < bytes; j += 4096) p[j] = 42;
        p[bytes-1] = 73;
        releaseUnusedHeapMemory();
        const bool intact = p[0] == 42 && p[bytes-1] == 73;
        freeMeshPages(const_cast<unsigned char *>(p), bytes);
        if (!zero || !intact) return false;
    }
    return true;
}

bool transitions() {
    using Kind = GraphicsMemoryBudget::Kind;
    for (const auto kind : {Kind::VulkanLocal, Kind::MetalDedicated, Kind::MetalUnified,
                            Kind::D3D11Local, Kind::D3D11Unified}) {
        unsigned advances = 0;
        auto advance = [&] { ++advances; };
        GraphicsMemoryBudget sample{kind, 4725473280ull, 5452201984ull, 12 * 1024 * MiB};
        auto query = [&]() -> std::optional<GraphicsMemoryBudget> { return sample; };
        // Il 2550 ha ancora 173 MiB utili per una richiesta complessiva di 189 MiB.
        MeshUploadWindow w;
        if (w.reserve(198387822, query, advance) || advances) return false;
        w.retired(4371720192ull);
        if (!w.reserve(128 * MiB, query, advance) || advances) return false;
        auto delayed = [&]() -> std::optional<GraphicsMemoryBudget> {
            if (advances == 1) return std::nullopt;
            if (advances >= 2) sample.usedBytes = 436928512;
            return sample;
        };
        if (!w.reserve(198387822 - 128 * MiB, delayed, advance) || advances != 2) return false;

        // Nessun credito fittizio con rilascio in ritardo o lettura assente.
        advances = 0;
        MeshUploadWindow stuck;
        stuck.retired(512 * MiB);
        sample = {kind, 5300 * MiB, 6000 * MiB};
        if (!stuck.reserve(80 * MiB, query, advance) || advances) return false;
        if (stuck.reserve(21 * MiB, query, advance) || advances != MeshUploadWindow::maxRetries) return false;
        if (stuck.reserve(21 * MiB, query, advance) || advances != MeshUploadWindow::maxRetries) return false;
        advances = 0;
        MeshUploadWindow absent;
        absent.retired(1 * MiB);
        if (absent.reserve(102 * MiB, query, advance) || advances) return false;
        auto lost = []() -> std::optional<GraphicsMemoryBudget> { return std::nullopt; };
        if (absent.reserve(101 * MiB, lost, advance) || advances != MeshUploadWindow::maxRetries) return false;
        // La RAM resta vincolante anche quando il budget GPU torna disponibile.
        advances = 0;
        MeshUploadWindow unified;
        unified.retired(512 * MiB);
        sample = {kind, 0, 6000 * MiB, 512 * MiB};
        const bool shared = kind == Kind::MetalUnified || kind == Kind::D3D11Unified;
        if (unified.reserve(129 * MiB, query, advance) == shared
            || advances != (shared ? MeshUploadWindow::maxRetries : 0)) return false;
        // Solo la crescita effettiva permette di procedere oltre il primo
        // margine di RAM. Un campione mancante non rinnova il credito.
        if (shared) {
            for (int scenario = 0; scenario < 4; ++scenario) {
                advances = 0;
                MeshUploadWindow batch;
                sample = {kind, 32 * MiB, 6000 * MiB, 512 * MiB};
                if (!batch.reserve(128 * MiB, query, advance) || advances) return false;
                if (scenario != 0) sample.usedBytes += 128 * MiB;
                if (scenario == 2) sample.availableSystemBytes = 0;
                if (scenario == 3) sample.availableSystemBytes = 255 * MiB;
                if (batch.reserve(64 * MiB, query, advance) != (scenario == 1)
                    || advances != 1) return false;
            }
        }
        // Nessun contatore sulla piattaforma, resta il percorso precedente.
        MeshUploadWindow unknown;
        if (!unknown.reserve(256 * MiB, lost, advance)) return false;
    }
    std::cout << "PASS transizioni GPU su 5 tipi di memoria" << std::endl;
    return true;
}

bool budgets() {
    using Kind = GraphicsMemoryBudget::Kind;
    for (auto kind : {Kind::MetalUnified, Kind::D3D11Unified}) {
        if (meshUploadAllowance({kind, 1*MiB, 6000*MiB, 256*MiB}) != 0
            || meshUploadAllowance({kind, 1*MiB, 6000*MiB, 512*MiB}) != 128*MiB
            || meshUploadAllowance({kind, 5300*MiB, 6000*MiB, 512*MiB}) != 100*MiB
            || meshUploadAllowance({kind, 5300*MiB, 6000*MiB, 0}) != 100*MiB) return false;
    }
    for (auto kind : {Kind::MetalDedicated, Kind::VulkanLocal, Kind::D3D11Local}) {
        if (meshUploadAllowance({kind, 1*MiB, 6000*MiB, 1}) != 5399*MiB
            || meshUploadAllowance({kind, 0, 0}) || meshUploadAllowance({kind, 6001*MiB, 6000*MiB}))
            return false;
    }
    return true;
}

#ifdef _WIN32
int probeDevice(D3D_DRIVER_TYPE type) {
    Gui::D3D11Memory sample;
    sample.attach(nullptr);
    if (sample.memory()) return 1;
    ID3D11Device *device = nullptr;
    const auto hr = D3D11CreateDevice(nullptr, type, nullptr, 0, nullptr, 0,
                                      D3D11_SDK_VERSION, &device, nullptr, nullptr);
    std::cout << (type == D3D_DRIVER_TYPE_WARP ? "WARP " : "Hardware ");
    if (FAILED(hr)) {
        std::cout << "D3D11CreateDevice HRESULT=0x" << std::hex << hr << '\n';
        return 77;
    }
    sample.attach(device);
    const auto first = sample.memory();
    const auto second = sample.memory();
    device->Release();
    if (!first || !second) {
        std::cout << "budget DXGI non disponibile\n";
        return 77;
    }
    std::cout << "DXGI local used=" << first->usedBytes << " budget=" << first->budgetBytes
              << " upload=" << meshUploadAllowance(*first) << '\n';
    return meshUploadAllowance(*second) <= second->budgetBytes ? 0 : 1;
}
#elif defined(FORGECAD_TEST_METAL)
int probeMetal() {
    bgfx::Init init;
    Gui::BgfxMetalDevice device;
    if (!device.initialize(init)) return 77;
    const auto sample = device.memory();
    const auto allowance = meshUploadAllowance(sample);
    const bool unified = sample.kind == GraphicsMemoryBudget::Kind::MetalUnified;
    std::cout << device.name().toStdString() << " unified=" << unified
              << " used=" << sample.usedBytes << " recommended=" << sample.budgetBytes
              << " available=" << sample.availableSystemBytes << " upload=" << allowance << '\n';
    if (!sample.budgetBytes) return 77;
    return (!unified || sample.availableSystemBytes) && allowance <= sample.budgetBytes ? 0 : 1;
}
#endif
}

int main(int argc, char **argv) {
#ifdef _WIN32
    if (argc == 2 && std::string_view(argv[1]) == "--device") return probeDevice(D3D_DRIVER_TYPE_HARDWARE);
    if (argc == 2 && std::string_view(argv[1]) == "--warp") return probeDevice(D3D_DRIVER_TYPE_WARP);
#elif defined(FORGECAD_TEST_METAL)
    if (argc == 2 && std::string_view(argv[1]) == "--metal") return probeMetal();
#else
    (void)argc;
    (void)argv;
#endif
    if (!budgets()) return 1;
    if (!transitions()) return 6;
    if (!policyTests()) return 4;
#if defined(_WIN32) || defined(__APPLE__) || defined(__linux__)
    if (!pages()) return 2;
    if (!parallelPages()) return 5;
    const auto available = availableMemoryBytes();
    const auto process = processMemory();
    std::cout << "available=" << available << " rss=" << process.residentBytes
              << " peak=" << process.peakBytes << '\n';
    if (!available || !process.residentBytes || !process.peakBytes) return 3;
#endif
    std::cout << "PASS memoria nativa e limiti GPU\n";
}

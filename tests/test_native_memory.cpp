#include "cad_memory.h"
#include "cad_mesh_heap.h"
#include "cad_mesh_batch.h"
#include "cad_projection_memory.h"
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
bool heapRecovery() {
    using namespace NativeMemory;
    MeshHeapPolicy plan;
    if (plan.due(255 * MiB, false, 0) || !plan.due(256 * MiB, false, 0)) return false;
    plan.observe(1280 * MiB, 1152 * MiB);
    if (!plan.due(128 * MiB, false, 0) || plan.due(127 * MiB, false, 0)) return false;
    for (auto after : {1010 * MiB, 1024 * MiB, 1050 * MiB}) {
        plan.observe(1024 * MiB, after);
        if (plan.due(511 * MiB, false, 0) || !plan.due(512 * MiB, false, 0)) return false;
        if (plan.due(63 * MiB, true, 0) || !plan.due(64 * MiB, true, 0)) return false;
        if (!plan.due(16 * MiB, false, 1) || plan.due(15 * MiB, false, 1)) return false;
    }
    plan.observe(400 * MiB, 0);
    if (!plan.due(256 * MiB, false, 0) || plan.due(128 * MiB, false, 0)) return false;
    const HeapSample small{1024 * MiB, 31 * MiB};
    if (plan.useful(small, false, 0) || !plan.useful(small, true, 0) ||
        !plan.useful(small, false, 1) || !plan.useful({}, false, 0) ||
        !plan.useful({1, 2}, false, 0) || !plan.useful({128 * MiB, 32 * MiB}, false, 0)) return false;
    constexpr auto budget = 1536 * MiB;
    const HeapSample sparse{1200 * MiB, 500 * MiB};
    if (plan.reclaimReduction(15 * MiB, 1, sparse) ||
        !plan.reclaimReduction(16 * MiB, 1, {}) ||
        !plan.reclaimReduction(16 * MiB, 2048 * MiB, sparse) ||
        plan.reclaimReduction(64 * MiB, 0, small) ||
        !plan.reclaimReduction(64 * MiB + 1, 0, {})) return false;
    plan.reduced(16 * MiB);
    if (plan.batchLimit(budget, budget) != budget) return false;
    plan.observe(1280 * MiB, 1024 * MiB, sparse);
    if (plan.batchLimit(budget, budget - 1) != budget ||
        plan.batchLimit(budget, budget) != budget / 2 ||
        plan.batchLimit(128 * MiB, budget) != 128 * MiB) return false;
    plan.observe(1088 * MiB, 1024 * MiB, {1200 * MiB, 320 * MiB});
    if (plan.batchLimit(budget, budget) != budget / 2) return false;
    plan.observe(1280 * MiB, 1024 * MiB, small);
    if (plan.batchLimit(budget, budget) != budget) return false;
    plan.observe(1280 * MiB, 1024 * MiB);
    if (plan.batchLimit(budget, budget) != budget / 2) return false;
    plan.observe(1024 * MiB, 1030 * MiB, sparse);
    if (plan.batchLimit(budget, budget) != budget) return false;
    const auto limited = MeshBatch::plan(20, 8, 16384 * MiB, [](std::size_t) { return 200 * MiB; }, budget / 2);
    const auto oversized = MeshBatch::plan(20, 8, 16384 * MiB, [](std::size_t) { return 900 * MiB; }, budget / 2);
    if (limited.count != 3 || limited.bytes != 600 * MiB || limited.workers != 3 ||
        oversized.count != 1 || oversized.workers != 1) return false;
    std::uint64_t bytes = 63 * MiB;
    plan.publish(bytes, true, 0);
    if (bytes != 63 * MiB) return false;
    bytes = 64 * MiB;
    plan.publish(bytes, true, 0);
    if (bytes) return false;
    std::cout << "PASS politica arene mesh e rilascio adattivo\n";
    return true;
}

bool meshBatches() {
    constexpr auto maxBytes = std::numeric_limits<std::uint64_t>::max();
    if (MeshBatch::estimate(0, 0, 2) != 128 * 1024 ||
        MeshBatch::estimate(1024, 0, 1) != 512 * 1024 ||
        MeshBatch::estimate(1024, 0, 2) != 4 * MiB ||
        MeshBatch::estimate(maxBytes, 0, 2) != maxBytes) return false;
    auto small = [](std::size_t) { return MiB; };
    if (MeshBatch::plan(0, 8, 0, small).count != 0) return false;
    const auto limited = MeshBatch::plan(200, 16, 1024 * MiB, small);
    const auto unknown = MeshBatch::plan(200, 16, 0, small);
    const auto tiny = MeshBatch::plan(200, 16, 1, small);
    if (limited.count != 64 || limited.workers != 4 || unknown.workers != 4 ||
        tiny.count != 1 || tiny.workers != 1) return false;
    const auto fixed = MeshBatch::plan(20, 16, 6144 * MiB, [](std::size_t) { return 256 * MiB; });
    const auto large = MeshBatch::plan(20, 16, maxBytes, [](std::size_t) { return 256 * MiB; });
    const auto fallback = MeshBatch::plan(20, 0, 0, [](std::size_t) { return 64 * MiB; });
    if (fixed.count != 4 || fixed.bytes != 1024 * MiB || large.count != 6 ||
        large.workers != 6 || fallback.count != 2 || fallback.workers != 1) return false;
    // Su un assieme piccolo il chiamante fa parte del gruppo delle facce.
    auto heavy = [](std::size_t k) { return (k < 3 ? 32 : 1) * MiB; };
    const auto ram = 8192 * MiB;
    const auto few = MeshBatch::plan(3, 16, ram, heavy);
    const auto grouped = MeshBatch::split(few, 16, ram, true, heavy);
    if (grouped.bodies != 3 || grouped.leading != 3 || grouped.faces != 5 ||
        grouped.total() != 15 || MeshBatch::split(few, 16, ram, false, heavy).leading) return false;
    const auto many = MeshBatch::plan(128, 16, ram, heavy);
    const auto mixed = MeshBatch::split(many, 16, ram, false, heavy);
    if (mixed.bodies != 13 || mixed.leading != 3 || mixed.faces != 2 || mixed.total() != 16)
        return false;
    const auto flat = [](std::size_t) { return 6 * MiB; };
    const auto full = MeshBatch::plan(128, 16, ram, flat);
    if (MeshBatch::split(full, 16, ram, false, heavy).leading ||
        MeshBatch::split(unknown, 16, 0, true, heavy).leading ||
        MeshBatch::split(tiny, 16, 1, true, heavy).leading ||
        MeshBatch::split(limited, 16, 1024 * MiB, false, small).leading) return false;
    for (unsigned cores = 1; cores <= 64; ++cores) {
        for (unsigned n = 1; n <= 130; ++n) {
            const auto group = MeshBatch::plan(n, cores, ram, heavy);
            const auto split = MeshBatch::split(group, cores, ram, true, heavy);
            if (!split.bodies || split.bodies > n || split.leading > split.bodies ||
                split.total() > MeshBatch::workerBudget(cores, ram)) return false;
        }
    }
    const std::uint64_t sizes[] = {MiB, maxBytes, MiB};
    std::size_t offset = 0;
    while (offset < 3) {
        const auto batch = MeshBatch::plan(3 - offset, 16, 4096 * MiB,
            [&](std::size_t k) { return sizes[offset + k]; });
        if (batch.count != 1 || batch.bytes != sizes[offset] || batch.workers != 1) return false;
        offset += batch.count;
    }
    return true;
}

bool projectionSampling() {
    using namespace NativeMemory;
    using Sampler = ProjectionMemorySampler;
    using namespace std::chrono;
    constexpr auto GiB = 1024 * MiB;
    if (projectionMemoryProbe(1, 6) != &projectionMemoryBytes ||
        projectionMemoryProbe(8, 2048) != &projectionMemoryBytes ||
        projectionMemoryProbe(9, 6) != &availableMemoryBytes ||
        projectionMemoryProbe(1, 2049) != &availableMemoryBytes ||
        projectionMemoryProbe(0, 6) != &availableMemoryBytes ||
        projectionMemoryProbe(1, 0) != &availableMemoryBytes) return false;

    Sampler s;
    Sampler::Clock::time_point time{};
    auto now = [&] { return time; };
    unsigned calls = 0;
    std::uint64_t bytes = 4 * GiB;
    auto read = [&] { ++calls; return bytes; };
    auto sample = [&] { return s.sample(read, now); };
    if (sample() != bytes || calls != 1) return false;
    bytes = 2 * GiB;
    time += milliseconds(99);
    if (sample() != 4 * GiB || calls != 1) return false;
    time += milliseconds(1);
    if (sample() != bytes || calls != 2) return false;
    time += milliseconds(15);
    if (sample() != bytes || calls != 2) return false;
    time += milliseconds(1);
    bytes = 2 * GiB - 1;
    if (sample() != bytes || calls != 3 || sample() != bytes || calls != 4) return false;
    bytes = 0;
    if (sample() != 1 || sample() != 1 || calls != 6) return false;
    bytes = 8 * GiB;
    if (sample() != bytes || sample() != bytes || calls != 7) return false;

    // Riduzione segnalata da un altro percorso prima della scadenza.
    bytes = 1;
    s.invalidate();
    if (sample() != 1 || calls != 8) return false;
    bytes = 6 * GiB;
    if (sample() != bytes || calls != 9) return false;
    s.invalidate();
    try {
        s.sample([]() -> std::uint64_t { throw std::bad_alloc{}; }, now);
        return false;
    } catch (const std::bad_alloc &) {}
    if (sample() != bytes || calls != 10) return false;

    // Un aggiornamento concorrente non deve essere perso alla pubblicazione.
    s.invalidate();
    auto racing = [&] {
        std::thread pressure([&] { s.invalidate(); });
        pressure.join();
        return 7 * GiB;
    };
    if (s.sample(racing, now) != 7 * GiB || sample() != bytes || calls != 11) return false;
    s.invalidate();
    auto slow = [&] { time += milliseconds(101); return 5 * GiB; };
    if (s.sample(slow, now) != 5 * GiB || sample() != bytes || calls != 12) return false;

    // Otto lettori, un campione per intervallo, nessuna attesa temporizzata.
    std::atomic<unsigned> probes{0}, errors{0};
    for (unsigned round = 0; round < 4; ++round) {
        s.invalidate();
        std::thread workers[8];
        for (auto &worker : workers) worker = std::thread([&] {
            for (int i = 0; i < 128; ++i) {
                if (s.sample([&] { ++probes; return bytes; }, now) != bytes) ++errors;
            }
        });
        for (auto &worker : workers) worker.join();
        if (probes != round + 1 || errors) return false;
    }
    if (!projectionMemoryBytes()) return false;
    std::cout << "PASS campionamento RAM proiezioni, pressione, scadenze e 8 thread\n";
    return true;
}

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
    if (!heapRecovery()) return 9;
    if (!meshBatches()) return 8;
    if (!projectionSampling()) return 7;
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

#include "cad_memory.h"
#include "cad_mesh_heap.h"
#include "cad_projection_memory.h"
#include "cad_mesh_page_policy.h"
#include <chrono>
#include <mutex>
#include <new>
#include <cstdlib>
#include <fstream>
#include <string>
#include <algorithm>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <malloc/malloc.h>
#include <sys/mman.h>
#elif defined(__linux__)
#include <sys/mman.h>
#if defined(__GLIBC__)
#include <malloc.h>
#endif
#endif

namespace ForgeCad {
namespace {
using Clock = std::chrono::steady_clock;
struct PageState {
    std::mutex mutex;
    NativeMemory::MeshPagePolicy policy;
    NativeMemory::MeshPageStats stats;
    std::size_t newPageBytes = 0;
    Clock::time_point nextSample = Clock::time_point::min();
};

// Il gestore precede le cache di anteprime create al primo utilizzo.
// La loro distruzione può ancora restituire pagine al sistema.
PageState pageState;
NativeMemory::ProjectionMemorySampler projectionSampler;

std::int64_t milliseconds(Clock::time_point t) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(t.time_since_epoch()).count();
}

void *mapPages(std::size_t bytes) noexcept {
    if (!bytes) return nullptr;
#if defined(_WIN32)
    return VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#elif defined(__APPLE__) || defined(__linux__)
#if defined(__APPLE__)
    constexpr int anonymous = MAP_ANON;
#else
    constexpr int anonymous = MAP_ANONYMOUS;
#endif
    void *p = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | anonymous, -1, 0);
    if (p == MAP_FAILED) return nullptr;
    if (!p) ::munmap(p, bytes);
    return p;
#else
    return nullptr;
#endif
}

} // namespace

std::size_t NativeMemory::meshPageThreshold(std::size_t bytes) noexcept {
    auto &state = pageState;
    std::lock_guard<std::mutex> lock(state.mutex);
    const auto now = Clock::now();
    if (now >= state.nextSample) {
        try {
            state.policy.sample(availableMemoryBytes());
        } catch (const std::bad_alloc &) {
            state.policy.sample(1);
        }
        state.nextSample = now + std::chrono::milliseconds(500);
    }
    const auto limit = state.policy.threshold(bytes, milliseconds(now));
    if (limit == MeshPagePolicy::lowThreshold) ++state.stats.smallDecisions;
    else if (limit == MeshPagePolicy::reuseThreshold) ++state.stats.largeDecisions;
    else ++state.stats.normalDecisions;
    return limit;
}

NativeMemory::MeshPageStats NativeMemory::meshPageStats() noexcept {
    auto &state = pageState;
    std::lock_guard<std::mutex> lock(state.mutex);
    auto result = state.stats;
    result.liveBytes = state.policy.liveBytes();
    return result;
}

void *NativeMemory::allocateMeshPages(std::size_t bytes) noexcept {
    const auto start = Clock::now();
    void *p = mapPages(bytes);
    if (!p) projectionSampler.invalidate();
    if (p) {
        const auto cost = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start);
        auto &state = pageState;
        std::lock_guard<std::mutex> lock(state.mutex);
        state.policy.acquired(bytes, cost.count());
        // Anche molti blocchi piccoli possono ridurre il margine fra due letture.
        constexpr std::size_t refreshBytes = 8u * 1024 * 1024;
        if (bytes >= refreshBytes - state.newPageBytes) {
            state.newPageBytes = 0;
            projectionSampler.invalidate();
        } else state.newPageBytes += bytes;
    }
    return p;
}

void NativeMemory::freeMeshPages(void *address, std::size_t bytes) noexcept {
    if (!address) return;
    const auto start = Clock::now();
#if defined(_WIN32)
    if (!VirtualFree(address, 0, MEM_RELEASE)) return;
#elif defined(__APPLE__) || defined(__linux__)
    if (::munmap(address, bytes) != 0) return;
#else
    return;
#endif
    const auto end = Clock::now();
    const auto cost = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start);
    auto &state = pageState;
    std::lock_guard<std::mutex> lock(state.mutex);
    state.policy.released(bytes, milliseconds(Clock::now()), cost.count());
}

static std::uint64_t readSystemMemory() {
#if defined(_WIN32)
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (!GlobalMemoryStatusEx(&status)) return 0;
    // Anche con RAM fisica libera il processo può esaurire il commit.
    return std::max<std::uint64_t>(1, std::min({status.ullAvailPhys, status.ullAvailPageFile,
                                                status.ullAvailVirtual}));
#elif defined(__linux__)
    std::ifstream info("/proc/meminfo");
    std::string key,line;
    std::uint64_t available=0;
    while(info>>key){
        if(key=="MemAvailable:"){info>>available;available=std::max<std::uint64_t>(1,available*1024);break;}
        std::getline(info,line);
    }
    // I limiti del contenitore prevalgono sulla memoria libera dell'host.
    std::ifstream groups("/proc/self/cgroup");
    while(std::getline(groups,line))if(line.rfind("0::",0)==0){
        const auto path=std::string("/sys/fs/cgroup")+line.substr(3);
        std::uint64_t maximum=0,used=0;
        std::ifstream maxFile(path+"/memory.max"),usedFile(path+"/memory.current");
        if((maxFile>>maximum)&&(usedFile>>used))available=std::min(available,maximum>used?maximum-used:1);
    }
    return available;
#elif defined(__APPLE__)
    const auto host=mach_host_self();vm_size_t page=0;vm_statistics64_data_t stats{};
    mach_msg_type_number_t count=HOST_VM_INFO64_COUNT;
    const bool ok=host_page_size(host,&page)==KERN_SUCCESS
        &&host_statistics64(host,HOST_VM_INFO64,reinterpret_cast<host_info64_t>(&stats),&count)==KERN_SUCCESS;
    mach_port_deallocate(mach_task_self(),host);
    if (!ok || !page) return 0;
    return std::max<std::uint64_t>(1, (std::uint64_t(stats.free_count) + stats.inactive_count) * page);
#else
    return 0;
#endif
}

std::uint64_t availableMemoryBytes() {
    // Conserva il contratto della lettura puntuale (zero se sconosciuta).
    // Anche un errore invalida la stima delle proiezioni successive.
    struct Invalidate {
        ~Invalidate() { projectionSampler.invalidate(); }
    } invalidate;
    return readSystemMemory();
}

std::uint64_t NativeMemory::projectionMemoryBytes() {
    return projectionSampler.sample(readSystemMemory, [] { return Clock::now(); });
}

ProcessMemory processMemory() {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS counters{};
    counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)))
        return {counters.WorkingSetSize, counters.PeakWorkingSetSize};
#elif defined(__APPLE__)
    mach_task_basic_info_data_t info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS)
        return {info.resident_size, info.resident_size_max};
#elif defined(__linux__)
    std::ifstream status("/proc/self/status");
    std::string key, line;
    ProcessMemory memory;
    std::uint64_t kib;
    while (status >> key) {
        if (key == "VmRSS:" && status >> kib) memory.residentBytes = kib * 1024;
        if (key == "VmHWM:" && status >> kib) memory.peakBytes = kib * 1024;
        std::getline(status, line);
    }
    return memory;
#endif
    return {};
}

NativeMemory::HeapSample NativeMemory::heapSample() noexcept {
#if defined(__linux__) && defined(__GLIBC__)
#if __GLIBC_PREREQ(2, 33)
    const auto heap = mallinfo2();
    return {heap.arena, heap.fordblks};
#endif
#elif defined(__APPLE__)
    malloc_statistics_t stats{};
    malloc_zone_statistics(malloc_default_zone(), &stats);
    if (stats.size_allocated >= stats.size_in_use)
        return {stats.size_allocated, stats.size_allocated - stats.size_in_use};
#endif
    // Su Windows evitare di bloccare ed enumerare gli heap del processo.
    return {};
}

void NativeMemory::MeshHeapPolicy::publish(std::uint64_t &published, bool last, std::uint64_t available) noexcept {
    if (!due(published, last, available)) return;
    const auto heap = last ? HeapSample{} : heapSample();
    if (!useful(heap, last, available)) {
        observe(0, 0);
        return;
    }
    const auto resident = [] {
        try { return processMemory().residentBytes; }
        catch (const std::bad_alloc &) { return std::uint64_t(0); }
    };
    const auto before = last ? 0 : resident();
    releaseUnusedHeapMemory();
    published = 0;
    if (!last) observe(before, resident(), heap);
}

void NativeMemory::MeshHeapPolicy::reduced(std::uint64_t drop) noexcept {
    if (drop < 16 * MiB) return;
    if (drop > 64 * MiB) {
        releaseUnusedHeapMemory();
        return;
    }
    std::uint64_t available;
    try { available = availableMemoryBytes(); }
    catch (const std::bad_alloc &) { available = 1; }
    if (reclaimReduction(drop, available, heapSample())) releaseUnusedHeapMemory();
}

bool releaseUnusedHeapMemory() {
#if defined(_WIN32)
    // HeapOptimizeResources è disponibile da Windows 8.1. La struttura
    // versione 1 ha due DWORD anche con SDK privi del relativo typedef.
    struct { DWORD Version, Flags; } options{1, 0};
    return HeapSetInformation(GetProcessHeap(), HeapOptimizeResources, &options, sizeof(options)) != FALSE;
#elif defined(__APPLE__)
    return malloc_zone_pressure_relief(malloc_default_zone(), 0) != 0;
#elif defined(__GLIBC__)
    return malloc_trim(0) != 0;
#else
    return false;
#endif
}
}

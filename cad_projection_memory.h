#pragma once

#include "cad_memory.h"
#include <atomic>
#include <chrono>
#include <mutex>

namespace ForgeCad::NativeMemory {

// Solo per il budget facoltativo di RayBatch. I lettori che devono conoscere
// la disponibilità attuale (documenti, GPU, lotti grandi) restano diretti.
class ProjectionMemorySampler {
public:
    using Clock = std::chrono::steady_clock;

    // Un altro lettore ha interrogato il sistema o rilevato pressione.
    // Nessuna attesa sul mutex delle proiezioni, anche dal gestore pagine.
    void invalidate() noexcept { generation_.fetch_add(1, std::memory_order_release); }

    template<class Read, class Now>
    std::uint64_t sample(Read read, Now now) {
        // Un solo campionamento per i piccoli lotti concorrenti. Il lettore
        // nativo non acquisisce lock del kernel né del gestore delle pagine.
        std::lock_guard<std::mutex> lock(mutex_);
        const auto start = now();
        const auto generation = generation_.load(std::memory_order_acquire);
        if (generation == recorded_ && start < expires_) return available_;

        // Non riutilizzare il valore precedente dopo un errore. Un'invalidazione
        // durante la lettura rende il risultato valido solo per questa richiesta.
        expires_ = Clock::time_point::min();
        const auto bytes = read();
        constexpr std::uint64_t GiB = 1024ull * 1024 * 1024;
        if (bytes >= 2 * GiB) {
            available_ = bytes;
            recorded_ = generation;
            expires_ = start + std::chrono::milliseconds(bytes >= 4 * GiB ? 100 : 16);
        }
        // Una lettura assente non deve riaprire i budget al loro massimo.
        return bytes ? bytes : 1;
    }

private:
    std::mutex mutex_;
    std::atomic<std::uint64_t> generation_{0};
    std::uint64_t recorded_ = 0, available_ = 0;
    Clock::time_point expires_ = Clock::time_point::min();
};

std::uint64_t projectionMemoryBytes();

using MemoryProbe = std::uint64_t (*)();
inline MemoryProbe projectionMemoryProbe(std::size_t curves, std::size_t faces) {
    return curves && curves <= 8 && faces && faces <= 2048
        ? &projectionMemoryBytes : &availableMemoryBytes;
}

} // namespace ForgeCad::NativeMemory

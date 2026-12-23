#pragma once

#include <cstdint>

namespace ForgeCad::NativeMemory {

// Spazio libero nelle arene, anche su pagine gia' restituite al sistema.
// La quota libera segnala la dispersione potenziale, non la RAM recuperabile.
struct HeapSample {
    std::uint64_t arena = 0, free = 0;
    bool valid() const { return arena && free <= arena; }
};
HeapSample heapSample() noexcept;

// Un piano per transizione, usato solo dal chiamante dopo il join dei worker.
// I campioni RSS riguardano il processo intero: guidano solo il prossimo lotto.
class MeshHeapPolicy {
    static constexpr std::uint64_t MiB = 1024 * 1024;
    std::uint64_t threshold_ = 256 * MiB;
    bool fragmented_ = false;
public:
    bool due(std::uint64_t published, bool last, std::uint64_t available) const {
        if (available && available < 1024 * MiB) return published >= 16 * MiB;
        return published >= (last ? 64 * MiB : threshold_);
    }

    static bool useful(HeapSample heap, bool last, std::uint64_t available) {
        return last || (available && available < 1024 * MiB) || !heap.valid() || heap.free >= 32 * MiB;
    }

    void observe(std::uint64_t before, std::uint64_t after, HeapSample heap = {}) {
        if (!before || !after) {
            threshold_ = 256 * MiB;
            fragmented_ = false;
            return;
        }
        const auto recovered = before > after ? before - after : 0;
        threshold_ = recovered < 16 * MiB ? 512 * MiB : recovered >= 128 * MiB ? 128 * MiB : 256 * MiB;
        // Isteresi: con arene note richiedere anche una quota libera alta.
        // Senza contatori dell'allocatore usare il calo RSS misurato.
        if (recovered < 64 * MiB || (heap.valid() && heap.free < heap.arena / 4))
            fragmented_ = false;
        else if (recovered >= 256 * MiB && (!heap.valid() || heap.free >= heap.arena / 3))
            fragmented_ = true;
    }

    std::uint64_t batchLimit(std::uint64_t budget, std::uint64_t published) const {
        if (!fragmented_ || published < budget || budget < 512 * MiB) return budget;
        return budget / 2;
    }

    // Per le riduzioni intermedie evitare una scansione dell'heap ad
    // ogni modifica. Il rilascio dopo grandi riduzioni resta incondizionato.
    static bool reclaimReduction(std::uint64_t drop, std::uint64_t available, HeapSample heap) {
        return drop > 64 * MiB || (drop >= 16 * MiB &&
            ((available && available < 1024 * MiB) ||
             (heap.valid() && heap.free >= 128 * MiB && heap.free >= heap.arena / 3)));
    }
    static void reduced(std::uint64_t drop) noexcept;
    void publish(std::uint64_t &published, bool last, std::uint64_t available) noexcept;
};

}

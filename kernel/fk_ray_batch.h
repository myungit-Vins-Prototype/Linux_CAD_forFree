#ifndef FORGECAD_FK_RAY_BATCH_H
#define FORGECAD_FK_RAY_BATCH_H

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>

#include "fk_classify.h"

namespace ForgeCad::Kernel {

enum class RayFilter { Automatic, Linear, Bvh };

struct RayBatchOptions {
    RayFilter filter = RayFilter::Automatic;
    // Solo dati aggiuntivi del BVH. Zero impone la scansione anche in modo Bvh.
    std::size_t maxTreeBytes = 16u * 1024 * 1024;
    // Una sola stima condivisa da BVH e classificatori per operazione. Zero restituito = stima non disponibile.
    std::uint64_t (*availableMemory)() = nullptr;
    bool collectStatistics = false;
    // Nodi della tabella e dati preparati, zero mantiene il calcolo diretto.
    std::size_t maxClassifierBytes = 4u * 1024 * 1024;
};

struct RayBatchStatistics {
    std::size_t linear = 0, bvh = 0, rejected = 0;
    std::size_t treeBytes = 0, leaves = 0;
    std::size_t classifiers = 0, classifierHits = 0, classifierBytes = 0;
};

// Un lotto con corpo e indice immutabili, entrambi vivi fino all'ultimo
// worker. L'ordine originale dell'indice risolve le parita' di distanza.
// I filtri cambiano solo i box visitati, mai il calcolo geometrico.
class RayBatch {
public:
    RayBatch(const Body &body, const RayFaceIndex &index, std::size_t expectedRays,
             RayBatchOptions options = {});
    ~RayBatch();
    RayBatch(const RayBatch &) = delete;
    RayBatch &operator=(const RayBatch &) = delete;

    bool firstHit(const Vec3 &origin, const Vec3 &direction, double tolerance, double &t,
                  FaceId *face = nullptr, const Interval *window = nullptr);
    // Utilizzabile anche per le continuazioni sulla stessa faccia.
    PointLocation classify(FaceId face, const Vec3 &point, double tolerance);
    static std::size_t reservedClassifierBytes();
    const Box &bounds() const { return index_.bounds; }
    RayBatchStatistics statistics() const;
    static std::size_t reservedTreeBytes();

private:
    enum class State { Linear, Sampling, Building, Ready };
    struct ClassifierCache;
    std::unique_ptr<ClassifierCache> cache_;
    std::atomic<bool> cacheReady_{false};
    std::once_flag startCache_, memoryProbe_;
    std::uint64_t available_ = 0;
    std::size_t memoryLimit(std::size_t maximum, std::size_t divisor);
    bool build();
    void partition(std::size_t node, std::size_t begin, std::size_t end);
    const Body &body_;
    const RayFaceIndex &index_;
    const RayBatchOptions options_;
    std::atomic<State> state_{State::Linear};
    const std::size_t expected_;
    std::atomic<std::size_t> sampled_{0};
    std::atomic<unsigned> sparse_{0};
    std::array<std::atomic<signed char>, 12> scores_{};
    std::atomic<std::size_t> linear_{0}, bvh_{0}, rejected_{0};
    // Albero completo. Gli intervalli e gli indici dei figli sono impliciti.
    std::unique_ptr<Box[]> boxes_;
    std::unique_ptr<std::uint32_t[]> order_;
    std::size_t leaves_ = 0, bytes_ = 0;
};

} // namespace ForgeCad::Kernel

#endif

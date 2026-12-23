#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace ForgeCad::MeshBatch {

constexpr std::uint64_t MiB = 1024 * 1024;

// Ordine di grandezza dei temporanei in double, non una prenotazione.
// Una crescita di due livelli puo' moltiplicare per circa 64 i triangoli.
// Sul 2550 il kernel usa circa 64 byte per triangolo nella mesh intermedia.
inline std::uint64_t estimate(std::uint64_t triangles, int previous, int quality) {
    const std::uint64_t bytes = previous >= 0 && quality - previous == 1 ? 512 : 4096;
    if (triangles > std::numeric_limits<std::uint64_t>::max() / bytes)
        return std::numeric_limits<std::uint64_t>::max();
    return std::max<std::uint64_t>(128 * 1024, triangles * bytes);
}

struct Plan {
    std::size_t count = 0;
    unsigned workers = 1;
    std::uint64_t bytes = 0;
};

inline std::uint64_t byteBudget(std::uint64_t available) {
    return available ? std::min(1536 * MiB, available / 6) : 128 * MiB;
}

inline unsigned workerBudget(unsigned cores, std::uint64_t available) {
    const auto limit = available ? std::max<std::uint64_t>(1, available / (256 * MiB)) : 4;
    return unsigned(std::min<std::uint64_t>(std::max(1u, cores), limit));
}

struct WorkSplit {
    unsigned bodies;
    unsigned leading = 0;
    unsigned faces = 1;

    unsigned total() const { return bodies + leading * (faces - 1); }
};

// Il worker del corpo elabora anche le facce. Riservare soltanto gli altri.
// Il prefisso e' in ordine decrescente di costo e ogni indice parte una volta.
template<class Estimate>
WorkSplit split(const Plan &batch, unsigned cores, std::uint64_t available,
                bool assembly, Estimate cost) {
    const auto workers = batch.workers;
    if (!available || workers < 2) return {workers};
    const auto budget = workerBudget(cores, available);
    if (assembly && workers == batch.count && workers <= budget / 2)
        return {workers, workers, budget / workers};

    // Nei lotti numerosi lasciare almeno tre quarti dei worker ai corpi.
    // Evitare altri temporanei per faccia se il lotto e' gia' vicino al limite.
    if (batch.count < 2ull * workers || batch.bytes > byteBudget(available) / 2)
        return {workers};
    const auto threshold = std::max(4 * MiB, batch.bytes / workers);
    unsigned leading = 0;
    while (leading < workers / 4 && cost(leading) > threshold) ++leading;
    return {workers - leading, leading, 2};
}

// Un corpo fuori budget avanza da solo. Si rivaluta la RAM dopo il join.
// Il tetto sui worker limita i picchi simultanei anche per stime piccole.
template<class Estimate>
Plan plan(std::size_t remaining, unsigned cores, std::uint64_t available, Estimate cost,
          std::uint64_t ceiling = std::numeric_limits<std::uint64_t>::max()) {
    const auto target = std::min(ceiling, byteBudget(available));
    const auto workers = workerBudget(cores, available);
    const auto limit = std::min<std::uint64_t>(remaining, 16ull * workers);
    Plan result;
    while (result.count < limit) {
        const auto bytes = cost(result.count);
        if (result.count && (result.bytes >= target || bytes > target - result.bytes)) break;
        result.bytes += bytes;
        ++result.count;
    }
    result.workers = unsigned(std::max<std::uint64_t>(1, std::min<std::uint64_t>(result.count, workers)));
    return result;
}

} // namespace ForgeCad::MeshBatch

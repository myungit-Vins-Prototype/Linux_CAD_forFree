#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace ForgeCad::NativeMemory {

// Stato per processo, aggiornato sotto lock dal gestore delle pagine.
// Tempi monotoni e RAM sono parametri per riprodurre le decisioni nei test.
class MeshPagePolicy {
public:
    static constexpr std::size_t lowThreshold = 64 * 1024;
    static constexpr std::size_t baseThreshold = 128 * 1024;
    static constexpr std::size_t reuseThreshold = 256 * 1024;

    void sample(std::uint64_t available) noexcept {
        available_ = available;
        // Un campione mancante non annulla una pressione già rilevata.
        if (available) pressure_ = available < (pressure_ ? 1536 : 1024) * MiB;
    }

    void acquired(std::size_t bytes, std::int64_t elapsedNs) noexcept {
        if (bytes >= baseThreshold && bytes < reuseThreshold) {
            auto &mean = mappingNs_[index(bytes)];
            const auto sample = elapsedNs > 16000 ? 16000 : elapsedNs;
            mean = mean ? (3 * mean + sample) / 4 : sample;
        }
        live_ += bytes;
        if (live_ >= 512 * MiB) bulk_ = true;
    }

    void released(std::size_t bytes, std::int64_t nowMs, std::int64_t elapsedNs) noexcept {
        live_ -= bytes;
        if (live_ <= 256 * MiB) bulk_ = false;
        if (bytes < baseThreshold || bytes >= reuseThreshold) return;
        auto &bin = history(bytes, nowMs);
        // Costo medio di prenotazione nella classe più il rilascio corrente.
        // Limita il peso di una singola sospensione del thread.
        if (bin.releases < 64) {
            ++bin.releases;
            bin.costNs += mappingNs_[index(bytes)] + (elapsedNs > 16000 ? 16000 : elapsedNs);
        }
    }

    std::size_t threshold(std::size_t bytes, std::int64_t nowMs) noexcept {
        if (pressure_ || bulk_) return lowThreshold;
        if (available_ < 4096 * MiB || bytes < baseThreshold || bytes >= reuseThreshold) return baseThreshold;
        auto &bin = history(bytes, nowMs);
        // Ogni rilascio può giustificare al più una richiesta di riuso.
        if (bin.matches < bin.releases) ++bin.matches;
        return bin.matches >= 4 && bin.costNs >= 2000 * bin.releases ? reuseThreshold : baseThreshold;
    }

    std::uint64_t liveBytes() const noexcept { return live_; }

private:
    static constexpr std::uint64_t MiB = 1024 * 1024;
    struct History {
        std::int64_t startMs = 0, costNs = 0;
        unsigned releases = 0, matches = 0;
    };
    static std::size_t index(std::size_t bytes) noexcept {
        return (bytes - baseThreshold) / (32 * 1024);
    }
    History &history(std::size_t bytes, std::int64_t nowMs) noexcept {
        auto &bin = bins_[index(bytes)];
        if (!bin.releases || nowMs - bin.startMs >= 2000) bin = History{nowMs};
        return bin;
    }
    std::array<std::int64_t, 4> mappingNs_{};
    std::array<History, 4> bins_{};
    std::uint64_t available_ = 0, live_ = 0;
    bool pressure_ = false, bulk_ = false;
};

struct MeshPageStats {
    std::uint64_t liveBytes = 0, smallDecisions = 0, normalDecisions = 0, largeDecisions = 0;
};
MeshPageStats meshPageStats() noexcept;
std::size_t meshPageThreshold(std::size_t bytes) noexcept;

}

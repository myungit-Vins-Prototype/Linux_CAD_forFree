#pragma once

#include "cad_render_metrics.h"
#include <algorithm>
#include <optional>

namespace ForgeCad {

// Spazio per staging, framebuffer, altri processi e rilasci asincroni.
// La stima del driver può cambiare anche durante un singolo frame.
inline std::uint64_t meshUploadAllowance(const GraphicsMemoryBudget &memory) {
    constexpr std::uint64_t minimum = 256ull * 1024 * 1024;
    const auto reserve = std::max(minimum, memory.budgetBytes / 10);
    if (memory.usedBytes >= memory.budgetBytes) return 0;
    const auto free = memory.budgetBytes - memory.usedBytes;
    auto allowance = free > reserve ? free - reserve : 0;
    if (memory.availableSystemBytes && (memory.kind == GraphicsMemoryBudget::Kind::MetalUnified
                                      || memory.kind == GraphicsMemoryBudget::Kind::D3D11Unified)) {
        // CPU e GPU competono per le stesse pagine. Lascia margine ai
        // temporanei di conversione e al resto del processo.
        const auto available = memory.availableSystemBytes;
        allowance = std::min(allowance, available > minimum ? (available - minimum) / 2 : 0);
    }
    return allowance;
}

// Una finestra per tutti i buffer mancanti dello stesso draw. Il ritiro di
// una mesh autorizza a ricontrollare il driver, non a spendere subito i byte.
class MeshUploadWindow {
public:
    static constexpr unsigned maxRetries = 5;

    void retired(std::uint64_t bytes) { retired_ = bytes; }

    template<class Query, class Advance>
    bool reserve(std::uint64_t bytes, const Query &query, const Advance &advance) {
        constexpr std::uint64_t batch = 128ull * 1024 * 1024;
        if (!checked_ || sinceCheck_ >= batch) {
            // Su memoria condivisa evita di accodare in RAM una seconda
            // copia dell'intera scena prima di avviare i trasferimenti.
            if (unified_) advance();
            if (const auto device = query()) refresh(*device, unified_);
            sinceCheck_ = 0;
            checked_ = true;
        }
        // Solo una sostituzione può avere vecchi buffer in attesa di rilascio.
        // Limite condiviso fra le richieste, anche per pagine molto piccole.
        while (bytes > remaining_) {
            if (bytes - remaining_ > retired_ || retries_ >= maxRetries) return false;
            ++retries_;
            advance();
            const auto device = query();
            if (!device) continue;
            refresh(*device, true);
            sinceCheck_ = 0;
        }
        remaining_ -= bytes;
        reserved_ += bytes;
        sinceCheck_ += bytes;
        return true;
    }

private:
    void refresh(const GraphicsMemoryBudget &memory, bool reopen) {
        using Kind = GraphicsMemoryBudget::Kind;
        const auto available = meshUploadAllowance(memory);
        if (!initialUsage_) initialUsage_ = memory.usedBytes;
        unified_ = memory.kind == Kind::MetalUnified || memory.kind == Kind::D3D11Unified;
        if (!reopen || (unified_ && !memory.availableSystemBytes)) {
            remaining_ = std::min(remaining_, available);
            return;
        }
        // Una lettura invariata non può rinnovare il credito. Per i lotti su
        // memoria unificata conta solo la crescita netta osservata dal driver.
        // Le pagine non ancora visibili restano a carico del nuovo margine.
        const auto visible = unified_ && memory.usedBytes > *initialUsage_
            ? std::min(reserved_, memory.usedBytes - *initialUsage_) : 0;
        const auto outstanding = reserved_ - visible;
        remaining_ = available > outstanding ? available - outstanding : 0;
    }

    std::optional<std::uint64_t> initialUsage_;
    bool unified_ = false;
    std::uint64_t retired_ = 0, reserved_ = 0, sinceCheck_ = 0;
    std::uint64_t remaining_ = UINT64_MAX;
    unsigned retries_ = 0;
    bool checked_ = false;
};

}

#include "fk_cache_budget.h"

#include <algorithm>
#include <cassert>
#include <mutex>

namespace ForgeCad::Kernel {
namespace {
constexpr std::size_t MiB = 1024 * 1024;
std::mutex budgetMutex;
CacheUsage usage;
}

void updateCacheMemory(std::uint64_t availableBytes) {
    if (!availableBytes) return;
    // Margine per il lavoro obbligatorio. Riduzione immediata, ripresa
    // con isteresi per non ripopolare le cache a ogni piccola oscillazione.
    constexpr auto margin = 64 * MiB;
    const auto target = availableBytes <= margin ? 0u :
        std::min<std::uint64_t>(CacheUsage{}.limit, (availableBytes - margin) / 32);
    std::lock_guard lock(budgetMutex);
    if (target <= usage.limit || target == CacheUsage{}.limit ||
        target - usage.limit >= std::max(MiB, usage.limit / 4))
        usage.limit = static_cast<std::size_t>(target);
}

CacheUsage cacheUsage() {
    std::lock_guard lock(budgetMutex);
    return usage;
}

bool detail::reserveCache(CacheKind kind, std::size_t bytes, std::size_t familyLimit) {
    std::lock_guard lock(budgetMutex);
    const auto fits = [bytes](std::size_t used, std::size_t cap) {
        return used <= cap && bytes <= cap - used;
    };
    if (kind >= CacheKind::Count || !fits(usage.used, usage.limit) || !fits(usage.forKind(kind), familyLimit)) return false;
    // Un quarto del budget resta accessibile al kernel anche con molte viste.
    if ((kind == CacheKind::ViewPreview || kind == CacheKind::PreparedPreview) &&
        !fits(usage.previews(), usage.previewLimit())) return false;
    usage.used += bytes;
    usage.bytes[static_cast<std::size_t>(kind)] += bytes;
    return true;
}

void detail::releaseCache(CacheKind kind, std::size_t bytes) {
    std::lock_guard lock(budgetMutex);
    assert(kind < CacheKind::Count && bytes <= usage.forKind(kind));
    usage.used -= bytes;
    usage.bytes[static_cast<std::size_t>(kind)] -= bytes;
}
} // namespace ForgeCad::Kernel

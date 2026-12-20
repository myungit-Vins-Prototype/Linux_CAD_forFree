#ifndef FORGECAD_FK_CACHE_BUDGET_H
#define FORGECAD_FK_CACHE_BUDGET_H

#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

namespace ForgeCad::Kernel {

enum class CacheKind { Tree, Classifier, Adjacency, PreparedPreview, ViewPreview, Count };
struct CacheUsage {
    std::size_t limit = 128u * 1024 * 1024;
    std::size_t used = 0;
    std::size_t bytes[static_cast<std::size_t>(CacheKind::Count)]{};
    std::size_t forKind(CacheKind kind) const { return bytes[static_cast<std::size_t>(kind)]; }
    std::size_t previews() const {
        return forKind(CacheKind::PreparedPreview) + forKind(CacheKind::ViewPreview);
    }
    std::size_t previewLimit() const { return limit - limit / 4; }
    bool trimPreviews() const { return previews() > previewLimit() || used > limit; }
};

// Budget di processo dei soli dati ricostruibili. Zero segnala una misura
// assente. Le prenotazioni vive si rilasciano solo al termine del loro uso.
void updateCacheMemory(std::uint64_t availableBytes);
CacheUsage cacheUsage();

namespace detail {
// Il limite della singola famiglia e quello complessivo sono verificati
// insieme, prima di allocare. Nessuna callback viene eseguita sotto lock.
bool reserveCache(CacheKind kind, std::size_t bytes,
                  std::size_t familyLimit = std::numeric_limits<std::size_t>::max());
void releaseCache(CacheKind kind, std::size_t bytes);

class CacheLease {
public:
    CacheLease() = default;
    CacheLease(const CacheLease &) = delete;
    CacheLease &operator=(const CacheLease &) = delete;
    CacheLease(CacheLease &&other) noexcept
        : kind_(other.kind_), bytes_(std::exchange(other.bytes_, 0)) {}
    CacheLease &operator=(CacheLease &&other) noexcept {
        if (this != &other) {
            if (bytes_) releaseCache(kind_, bytes_);
            kind_ = other.kind_;
            bytes_ = std::exchange(other.bytes_, 0);
        }
        return *this;
    }
    ~CacheLease() { if (bytes_) releaseCache(kind_, bytes_); }
    bool acquire(CacheKind kind, std::size_t bytes) {
        if (bytes_ || !reserveCache(kind, bytes)) return false;
        kind_ = kind;
        bytes_ = bytes;
        return true;
    }
    std::size_t size() const { return bytes_; }
private:
    CacheKind kind_ = CacheKind::Tree;
    std::size_t bytes_ = 0;
};
} // namespace detail
} // namespace ForgeCad::Kernel
#endif

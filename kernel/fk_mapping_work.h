#ifndef FORGECAD_FK_MAPPING_WORK_H
#define FORGECAD_FK_MAPPING_WORK_H

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <exception>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "fk_parallel_ranges.h"

// Parallelismo interno della deformazione di un corpo. I corpi si dividono gia'
// i core; quando non ne restano di nuovi, i worker liberi aiutano qui dentro.
namespace ForgeCad::Kernel::detail {

struct MappingWork {
    RangeTeam *team = nullptr;  // nullo: tutto in sequenza sul chiamante
    std::size_t owner = 0;

    // task(i) per i in [0, count), con lo stesso errore dell'esecuzione in
    // sequenza: vince l'indice piu' basso, e gli indici oltre un errore gia'
    // noto si saltano. Un annullamento passa subito.
    template <class Task>
    void share(std::size_t count, std::size_t grain, const Task &task) const {
        if (!team || count < 2) {
            for (std::size_t i = 0; i < count; ++i) {
                cancellationPoint();
                task(i);
            }
            return;
        }
        std::atomic<std::size_t> lowest{count};
        std::mutex mutex;
        std::exception_ptr failure;
        team->share(owner, count, grain, [&](std::size_t i, std::size_t) {
            if (i > lowest.load(std::memory_order_acquire)) return;
            try { task(i); }
            catch (const OperationCancelled &) { throw; }
            catch (...) {
                std::lock_guard<std::mutex> lock(mutex);
                if (i < lowest.load(std::memory_order_relaxed)) {
                    failure = std::current_exception();
                    lowest.store(i, std::memory_order_release);
                }
            }
        });
        if (failure) std::rethrow_exception(failure);
    }
};

// Memoria dei valori gia' calcolati, condivisa dai worker dello stesso corpo.
// Vale solo per funzioni pure: due thread possono calcolare lo stesso valore,
// ma ottengono gli stessi bit, quindi il risultato non dipende dall'ordine.
template <std::size_t N, class Value>
class SharedMemo {
public:
    using Key = std::array<double, N>;
    explicit SharedMemo(std::size_t capacity) : perShard_(std::max<std::size_t>(1, capacity / kShards)) {}

    bool find(const Key &key, Value &value) {
        Shard &shard = shardOf(key);
        std::lock_guard<std::mutex> lock(shard.mutex);
        const auto it = shard.items.find(key);
        if (it == shard.items.end()) return false;
        value = it->second;
        return true;
    }
    void store(const Key &key, const Value &value) {
        Shard &shard = shardOf(key);
        std::lock_guard<std::mutex> lock(shard.mutex);
        // Limite della memoria, non un vincolo sulla geometria.
        if (shard.items.size() >= perShard_) shard.items.clear();
        shard.items.emplace(key, value);
    }

private:
    static constexpr std::size_t kShards = 32;
    struct Hash {
        std::size_t operator()(const Key &key) const {
            std::uint64_t h = 0x9e3779b97f4a7c15ull;
            for (double x : key) {
                x += 0.0;  // -0 e +0 sono la stessa chiave
                std::uint64_t bits;
                std::memcpy(&bits, &x, sizeof(bits));
                h = (h ^ bits) * 0xff51afd7ed558ccdull;
                h ^= h >> 32;
            }
            return std::size_t(h);
        }
    };
    struct alignas(64) Shard {
        std::mutex mutex;
        std::unordered_map<Key, Value, Hash> items;
    };
    Shard &shardOf(const Key &key) { return shards_[(Hash{}(key) >> 20) % kShards]; }

    std::size_t perShard_;
    std::array<Shard, kShards> shards_;
};

}

#endif

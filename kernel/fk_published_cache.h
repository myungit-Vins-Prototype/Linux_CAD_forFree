#ifndef FORGECAD_FK_PUBLISHED_CACHE_H
#define FORGECAD_FK_PUBLISHED_CACHE_H

#include <atomic>
#include <utility>

// Valore derivato da un oggetto immutabile, calcolato una volta e poi solo
// letto (C++17 puro).
namespace ForgeCad::Kernel::detail {

// Le funzioni libere atomiche su shared_ptr passano da pochi mutex globali: con
// molti thread che interrogano la stessa curva la lettura diventava una coda.
// Qui il lettore fa una sola lettura atomica. Il valore pubblicato non cambia
// piu' e vive quanto il proprietario; le copie lo condividono con un conteggio.
// Copia e lettura possono concorrere con la pubblicazione. Assegnazione, move
// e distruzione richiedono accesso esclusivo, come per l'oggetto che la contiene.
template <class T>
class PublishedCache {
public:
    PublishedCache() = default;
    PublishedCache(const PublishedCache &other) : item_(other.retained()) {}
    PublishedCache(PublishedCache &&other) noexcept : item_(other.item_.exchange(nullptr, std::memory_order_acq_rel)) {}
    PublishedCache &operator=(PublishedCache other) noexcept {
        const Item *mine = item_.load(std::memory_order_relaxed);
        item_.store(other.item_.exchange(mine, std::memory_order_acq_rel), std::memory_order_release);
        return *this;
    }
    ~PublishedCache() { release(item_.load(std::memory_order_acquire)); }

    const T *get() const {
        const Item *item = item_.load(std::memory_order_acquire);
        return item ? &item->value : nullptr;
    }
    // Se un altro thread ha gia' pubblicato, resta il suo valore.
    const T *publish(T value) const {
        const Item *fresh = new Item(std::move(value)), *expected = nullptr;
        if (item_.compare_exchange_strong(expected, fresh, std::memory_order_acq_rel, std::memory_order_acquire))
            return &fresh->value;
        delete fresh;
        return &expected->value;
    }

private:
    struct Item {
        explicit Item(T v) : value(std::move(v)) {}
        T value;
        mutable std::atomic<long> owners{1};
    };
    const Item *retained() const {
        const Item *item = item_.load(std::memory_order_acquire);
        if (item) item->owners.fetch_add(1, std::memory_order_relaxed);
        return item;
    }
    static void release(const Item *item) {
        if (item && item->owners.fetch_sub(1, std::memory_order_acq_rel) == 1) delete item;
    }

    mutable std::atomic<const Item *> item_{nullptr};
};

}

#endif

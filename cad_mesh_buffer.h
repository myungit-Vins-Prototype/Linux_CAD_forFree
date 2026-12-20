#pragma once

#include "cad_memory.h"
#include "cad_mesh_page_policy.h"
#include <QVector>
#include <limits>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>
#include <variant>

namespace ForgeCad {

// Buffer costruito con un limite noto e poi condiviso in sola lettura.
// La durata delle pagine segue l'ultima copia, anche fuori dal worker di origine.
template<class T>
class MeshBuffer {
    static_assert(std::is_trivially_destructible_v<T> && std::is_nothrow_default_constructible_v<T>);
    struct Block {
        std::shared_ptr<T[]> data;
        qsizetype count, capacity;
        bool native;
    };
    std::variant<QVector<T>, Block> storage_;
    const Block *block() const { return std::get_if<Block>(&storage_); }
    // Solo DisplayVectors può condividere un blocco già pubblicato.
    friend class DisplayVectors;
    MeshBuffer(const MeshBuffer &) = default;
    MeshBuffer &operator=(const MeshBuffer &) = default;
public:
    using value_type = T;
    MeshBuffer() = default;
    MeshBuffer(MeshBuffer &&) = default;
    MeshBuffer &operator=(MeshBuffer &&) = default;
    MeshBuffer(QVector<T> values) : storage_(std::move(values)) {}

    // Solo sui blocchi nuovi di una mesh indicizzata. Un insuccesso o una
    // piattaforma senza il percorso dedicato mantengono l'allocazione Qt.
    void prepare(qsizetype count, bool allowPages = true) {
        Q_ASSERT(size() == 0 && !block());
        if (count < 0 || std::size_t(count) > std::size_t(std::numeric_limits<qsizetype>::max()) / sizeof(T))
            throw std::bad_array_new_length();
        const auto bytes = std::size_t(count) * sizeof(T);
        if (allowPages && bytes >= NativeMemory::MeshPagePolicy::lowThreshold) {
            const auto threshold = NativeMemory::meshPageThreshold(bytes);
            if (bytes < threshold && threshold == NativeMemory::MeshPagePolicy::reuseThreshold) {
                // Con riuso frequente affidiamo all'heap il riciclo dei blocchi.
                // La scrittura resta lineare senza controlli di distacco per elemento.
                storage_ = Block{std::shared_ptr<T[]>(new T[count]), 0, count, false};
                return;
            }
            void *p = bytes >= threshold ? NativeMemory::allocateMeshPages(bytes) : nullptr;
            if (p) {
                // Inizio della vita degli elementi C++17. Il deleter viene
                // chiamato anche se fallisce la creazione del blocco condiviso.
                T *data = ::new (p) T[count];
                std::shared_ptr<T[]> owner(data, [bytes](T *address) { NativeMemory::freeMeshPages(address, bytes); });
                storage_ = Block{std::move(owner), 0, count, true};
                return;
            }
        }
        direct().reserve(count);
    }
    bool mapped() const { const auto *p = block(); return p && p->native; }
    qsizetype size() const { const auto *p = block(); return p ? p->count : direct().size(); }
    qsizetype capacity() const { const auto *p = block(); return p ? p->capacity : direct().capacity(); }
    bool isEmpty() const { return size() == 0; }
    const T *constData() const { const auto *p = block(); return p ? p->data.get() : direct().constData(); }
    const T &at(qsizetype i) const {
        Q_ASSERT(i >= 0 && i < size());
        return constData()[i];
    }
    void append(const T &v) {
        if (auto *p = std::get_if<Block>(&storage_)) {
            if (p->count == p->capacity) throw std::bad_array_new_length();
            Q_ASSERT(p->data.use_count() == 1);
            p->data[p->count++] = v;
        } else direct().append(v);
    }
    void squeeze() {
        if (const auto *p = block()) {
            if (p->count == p->capacity) return;
            MeshBuffer compact;
            compact.prepare(p->count);
            for (qsizetype i = 0; i < p->count; ++i) compact.append(p->data[i]);
            *this = std::move(compact);
        } else direct().squeeze();
    }
    QVector<T> &direct() { return std::get<QVector<T>>(storage_); }
    const QVector<T> &direct() const { return std::get<QVector<T>>(storage_); }
};

}

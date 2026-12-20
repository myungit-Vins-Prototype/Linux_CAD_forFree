#pragma once

#include "cad_mesh_buffer.h"
#include <QDataStream>
#include <QVector>
#include <QVector3D>
#include <iterator>
#include <limits>
#include <memory>
#include <utility>

namespace ForgeCad {

// Un solo ordine dei vertici per posizioni e normali. Pubblicato immutabile.
// Le facce restano separate anche dove i punti coincidono (spigoli vivi).
class DisplayIndices {
public:
    static int widthFor(quint64 points) { return points <= 65536 ? 2 : 4; }
    static bool worthwhile(quint64 points, quint64 corners) {
        if (corners < 256 || points >= corners || points > std::numeric_limits<quint32>::max()) return false;
        constexpr auto pairBytes = 2 * sizeof(QVector3D);
        return points * pairBytes + corners * widthFor(points) <= corners * (pairBytes * 7 / 8);
    }

    // A qualità ordinaria i blocchi di dimensioni medie riusano anche
    // le aree di lavoro appena liberate dalla tassellazione. Isolare i
    // canali quando si raffina al massimo o il corpo è già molto grande.
    static bool usePages(int quality, quint64 points, quint64 corners) {
        constexpr quint64 largeBody = 8ull * 1024 * 1024;
        return quality >= 2 || points * (2 * sizeof(QVector3D)) + corners * widthFor(points) >= largeBody;
    }

    DisplayIndices(qsizetype points, qsizetype corners, bool allowPages = true) : count_(points) {
        if (widthFor(points) == 2) small_.prepare(corners, allowPages);
        else wide_.prepare(corners, allowPages);
    }
    DisplayIndices(const DisplayIndices &) = delete;
    DisplayIndices(DisplayIndices &&) = default;
    void append(qsizetype index) {
        Q_ASSERT(index >= 0 && index < count_);
        if (widthFor(count_) == 2) small_.append(quint16(index));
        else wide_.append(quint32(index));
    }
    qsizetype size() const { return small_.size() + wide_.size(); }
    qsizetype at(qsizetype i) const { return small_.isEmpty() ? wide_.at(i) : small_.at(i); }
    qsizetype bytes() const { return small_.capacity()*sizeof(quint16) + wide_.capacity()*sizeof(quint32); }
    void squeeze() { small_.squeeze(); wide_.squeeze(); }
    template<class Visitor> void visit(const Visitor &visit) const {
        if (!small_.isEmpty()) visit(small_);
        if (!wide_.isEmpty()) visit(wide_);
    }
private:
    qsizetype count_;
    MeshBuffer<quint16> small_;
    MeshBuffer<quint32> wide_;
};

// Vista logica in ordine di triangolo. Nessuna espansione implicita nelle
// letture const. Le modifiche per singolo angolo separano solo il canale scritto.
class DisplayVectors {
public:
    DisplayVectors() = default;
    DisplayVectors(std::initializer_list<QVector3D> values) : values_(QVector<QVector3D>(values)) {}
    DisplayVectors(QVector<QVector3D> values) : values_(std::move(values)) {}
    DisplayVectors(MeshBuffer<QVector3D> &&values, std::shared_ptr<const DisplayIndices> indices)
        : values_(std::move(values)), indices_(std::move(indices)) {
        if (!values_.block()) values_.direct().detach(); // una chiave diversa per ogni nuova mappatura
    }

    qsizetype size() const { return indices_ ? indices_->size() : values_.size(); }
    bool isEmpty() const { return size() == 0; }
    bool empty() const { return isEmpty(); }
    const QVector3D &at(qsizetype i) const { return values_.at(indices_ ? indices_->at(i) : i); }
    const QVector3D &operator[](qsizetype i) const { return at(i); }
    const QVector3D &first() const { return at(0); }
    QVector3D value(qsizetype i) const { return i >= 0 && i < size() ? at(i) : QVector3D(); }
    // Solo identità per le cache, non un puntatore alla sequenza logica.
    const QVector3D *storageKey() const { return values_.constData(); }
    const DisplayIndices *indices() const { return indices_.get(); }
    qsizetype valueBytes() const { return values_.capacity() * sizeof(QVector3D); }
    template<class Visitor> void visitStorage(const Visitor &visit) const {
        visit(values_);
        if (indices_) indices_->visit(visit);
    }

    struct const_iterator {
        using iterator_category = std::forward_iterator_tag;
        using value_type = QVector3D;
        using difference_type = qsizetype;
        using pointer = const QVector3D *;
        using reference = const QVector3D &;
        const DisplayVectors *owner = nullptr;
        qsizetype i = 0;
        reference operator*() const { return owner->at(i); }
        pointer operator->() const { return &owner->at(i); }
        const_iterator &operator++() { ++i; return *this; }
        const_iterator operator++(int) { auto old = *this; ++i; return old; }
        bool operator==(const_iterator other) const { return owner == other.owner && i == other.i; }
        bool operator!=(const_iterator other) const { return !(*this == other); }
    };
    const_iterator begin() const { return {this, 0}; }
    const_iterator end() const { return {this, size()}; }

    QVector<QVector3D> expanded() const {
        if (!indices_) return values_.direct();
        QVector<QVector3D> flat;
        flat.reserve(size());
        for (const auto &point : *this) flat.append(point);
        return flat;
    }
    QVector<QVector3D> &writable() {
        if (indices_) {
            values_ = expanded();
            indices_.reset();
        }
        return values_.direct();
    }
    auto begin() { return writable().begin(); }
    auto end() { return writable().end(); }
    QVector3D &operator[](qsizetype i) { return writable()[i]; }
    QVector3D *data() { return writable().data(); }
    void clear() { indices_.reset(); values_ = MeshBuffer<QVector3D>(); }
    void append(const QVector3D &v) { writable().append(v); }
    void reserve(qsizetype n) { writable().reserve(n); }
    void fill(const QVector3D &v, qsizetype n) { clear(); values_.direct().fill(v,n); }
    DisplayVectors mid(qsizetype i, qsizetype n) const { return expanded().mid(i,n); }
    bool operator==(const DisplayVectors &other) const {
        if (size() != other.size()) return false;
        for (qsizetype i = 0; i < size(); ++i) if (at(i) != other.at(i)) return false;
        return true;
    }
    bool operator!=(const DisplayVectors &other) const { return !(*this == other); }
    friend QDataStream &operator<<(QDataStream &out, const DisplayVectors &v) { return out << v.expanded(); }
    friend QDataStream &operator>>(QDataStream &in, DisplayVectors &v) { return in >> v.writable(); }
private:
    MeshBuffer<QVector3D> values_;
    std::shared_ptr<const DisplayIndices> indices_;
};

}

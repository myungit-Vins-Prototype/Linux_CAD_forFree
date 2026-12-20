#ifndef FORGECAD_FK_VERTEX_EDGES_H
#define FORGECAD_FK_VERTEX_EDGES_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "fk_topology.h"
#include "fk_cache_budget.h"

namespace ForgeCad::Kernel::detail {

// Risultato in ordine di EdgeId. La scansione diretta possiede i dati,
// la vista indicizzata rimane valida per la vita di VertexEdges.
class IncidentEdges {
    friend class VertexEdges;
    std::array<EdgeId, 4> local_{};
    std::vector<EdgeId> extra_;
    const EdgeId *view_ = nullptr;
    std::size_t count_ = 0;

    void append(EdgeId e);
public:
    const EdgeId *begin() const {
        return view_ ? view_ : (extra_.empty() ? local_.data() : extra_.data());
    }
    const EdgeId *end() const { return begin() + count_; }
    std::size_t size() const { return count_; }
    EdgeId operator[](std::size_t i) const { return begin()[i]; }
};

// Una sola fase di lettura su un corpo vivo e immutabile. Ciascun
// chiamante concorrente usa il proprio oggetto, mai condiviso fra revisioni.
class VertexEdges {
public:
    explicit VertexEdges(const Body &body, std::size_t maxBytes = 4u * 1024 * 1024)
        : body_(body), limit_(maxBytes) {}
    VertexEdges(Body &&, std::size_t = 0) = delete;
    VertexEdges(const VertexEdges &) = delete;
    VertexEdges &operator=(const VertexEdges &) = delete;

    const Body &body() const { return body_; }
    IncidentEdges at(VertexId v) &;
    std::size_t indexBytes() const {
        return offsets_.capacity() * sizeof(std::uint32_t) + ids_.capacity() * sizeof(EdgeId);
    }

private:
    const Body &body_;
    const std::size_t limit_;
    unsigned scans_ = 0;
    std::size_t vertices_ = 0, incidences_ = 0;
    VertexId last_;
    IncidentEdges recent_;
    CacheLease lease_;
    std::vector<std::uint32_t> offsets_;
    std::vector<EdgeId> ids_;

    void prepare(std::size_t vertices, std::size_t incidences);
};

} // namespace ForgeCad::Kernel::detail
#endif

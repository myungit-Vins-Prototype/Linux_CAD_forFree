#ifndef FORGECAD_FK_REFINEMENT_SCRATCH_H
#define FORGECAD_FK_REFINEMENT_SCRATCH_H

#include "fk_math.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace ForgeCad::Kernel {

// La quota limita solo la capacita' trattenuta tra due facce, non lo
// spazio necessario per triangolare una singola faccia. Nessuna cache
// globale: il chiamante pubblica sul thread solo il limite del lotto.
class RefinementBudget {
    inline static thread_local std::size_t current_ = 0;
    std::size_t previous_ = current_;
public:
    static constexpr std::size_t allowance(std::uint64_t available, unsigned workers) {
        // Al massimo 1/2048 della RAM disponibile per l'intero lotto.
        // Con RAM ignota o esaurita rinunciare al riuso facoltativo.
        return workers ? std::size_t(std::min<std::uint64_t>(512 * 1024, available / workers / 2048)) : 0;
    }
    explicit RefinementBudget(std::size_t bytes) { current_ = bytes; }
    ~RefinementBudget() { current_ = previous_; }
    RefinementBudget(const RefinementBudget &) = delete;
    RefinementBudget &operator=(const RefinementBudget &) = delete;
    static std::size_t current() { return current_; }
};

namespace detail {

// Vettori di lavoro privati di una tassellazione. Nessuna coordinata o
// incidenza puo' passare da una faccia alla successiva.
struct RefinementScratch {
    struct Candidate {
        double length;
        std::pair<int, int> edge;
        std::size_t sample;
    };
    std::vector<std::pair<int, int>> fresh, pending;
    std::vector<std::uint8_t> visited;
    std::vector<Candidate> candidates;
    std::vector<Vec2> samples;
    std::vector<Vec3> evaluated, evaluatedNormals;

    std::size_t bytes() const {
        return (fresh.capacity() + pending.capacity()) * sizeof(std::pair<int, int>) +
            visited.capacity() + candidates.capacity() * sizeof(Candidate) +
            samples.capacity() * sizeof(Vec2) + (evaluated.capacity() + evaluatedNormals.capacity()) * sizeof(Vec3);
    }

    void recycle(std::size_t limit) {
        if (!limit || bytes() > limit) {
            *this = {};
            return;
        }
        // Anche il vettore dei marcatori deve ripartire da zero: il numero
        // di giro e la numerazione delle adiacenze sono locali alla faccia.
        fresh.clear();
        pending.clear();
        visited.clear();
        candidates.clear();
        samples.clear();
        evaluated.clear();
        evaluatedNormals.clear();
    }
};

} // namespace detail
} // namespace ForgeCad::Kernel
#endif

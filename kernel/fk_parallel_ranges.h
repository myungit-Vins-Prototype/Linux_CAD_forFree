#ifndef FORGECAD_FK_PARALLEL_RANGES_H
#define FORGECAD_FK_PARALLEL_RANGES_H

#include "fk_parallel.h"

#include <condition_variable>
#include <functional>

namespace ForgeCad::Kernel::detail {

// Gruppo locale a un'operazione. I worker preferiscono una nuova faccia.
// Esaurite le facce (o gli slot per i fit simultanei) aiutano sui blocchi
// delle facce attive. Il proprietario partecipa sempre e non ha bisogno di
// un altro thread per terminare, anche se il lancio viene interrotto.
class RangeTeam {
    struct Range {
        std::function<void(std::size_t, std::size_t)> task;
        std::size_t count, grain, next = 0, pending = 0;
        std::exception_ptr error{};
    };
    std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<Range *> ranges_;
    std::size_t active_ = 0, next_ = 0;
    bool stopped_ = false;

    // Con il lock all'ingresso e all'uscita. pending protegge la durata
    // delle catture, anche quando il proprietario ha finito la propria parte.
    void take(std::unique_lock<std::mutex> &lock, Range &r, std::size_t worker) {
        const auto first = r.next;
        r.next += std::min(r.grain, r.count - first);
        const auto end = r.next;
        ++r.pending;
        lock.unlock();
        std::exception_ptr error;
        try {
            for (auto i = first; i < end; ++i) {
                cancellationPoint();
                r.task(i, worker);
            }
        } catch (...) { error = std::current_exception(); }
        lock.lock();
        if (error) {
            if (!r.error) r.error = error;
            r.next = r.count;
        }
        if (--r.pending == 0 && r.next == r.count) changed_.notify_all();
    }

public:
    // Oltre dodici worker le tabelle di quadratura e le griglie concorrenti
    // costano piu' CPU e memoria a parita' di latenza sul modello di prova.
    static constexpr unsigned maxWorkers = 12;

    // Un solo livello di condivisione. Gli aiutanti eseguono esclusivamente
    // task foglia; nessuna coda persistente ne' pool annidato.
    template<class Task>
    void share(std::size_t worker, std::size_t count, std::size_t grain, const Task &task) {
        Range range{std::cref(task), count, std::max<std::size_t>(1, grain)};
        std::unique_lock<std::mutex> lock(mutex_);
        ranges_.push_back(&range);
        changed_.notify_all();
        while (range.next < count) take(lock, range, worker);
        ranges_.erase(std::find(ranges_.begin(), ranges_.end(), &range));
        changed_.wait(lock, [&] { return range.pending == 0; });
        if (range.error) std::rethrow_exception(range.error);
    }

    template<class Task>
    static void run(std::size_t count, unsigned threads, unsigned owners, const Task &task, unsigned reserved = 1) {
        if (!count) return;
        // Il gruppo deve contare solo i worker che parallelFor potrà
        // avviare: i task in attesa di aiuto occupano a loro volta uno slot.
        if (parallelDepth) threads = parallelDepth == 1 ? std::min(threads, reserved) : 1;
        if (threads < 2) {
            for (std::size_t i = 0; i < count; ++i) {
                cancellationPoint();
                task(i, nullptr, 0);
            }
            return;
        }
        RangeTeam team;
        owners = std::max(1u, std::min(threads, owners));
        team.ranges_.reserve(owners);
        parallelFor(threads, threads, [&](std::size_t worker) {
            std::unique_lock<std::mutex> lock(team.mutex_);
            while (!team.stopped_) {
                if (team.next_ < count && team.active_ < owners) {
                    const auto i = team.next_++;
                    ++team.active_;
                    lock.unlock();
                    try {
                        cancellationPoint();
                        task(i, &team, worker);
                    } catch (...) {
                        lock.lock();
                        team.stopped_ = true;
                        team.changed_.notify_all();
                        throw;
                    }
                    lock.lock();
                    --team.active_;
                    team.changed_.notify_all();
                } else if (!team.active_) {
                    return;
                } else {
                    Range *largest = nullptr;
                    for (auto *r : team.ranges_)
                        if (r->next < r->count && (!largest || r->count - r->next > largest->count - largest->next))
                            largest = r;
                    if (largest) team.take(lock, *largest, worker);
                    else team.changed_.wait(lock);
                }
            }
        }, reserved);
    }
};

}
#endif

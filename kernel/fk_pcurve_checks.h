#ifndef FORGECAD_FK_PCURVE_CHECKS_H
#define FORGECAD_FK_PCURVE_CHECKS_H

#include <map>
#include <mutex>
#include <optional>
#include "fk_body_check.h"

namespace ForgeCad::Kernel::detail {

// Un estremo raggiunge un lato collassato della superficie.
bool touchesDegenerateSide(const Surface &surface, const Edge &edge);

// Misure a 64 (assemblaggio) e 8 suddivisioni (controllo), solo durante una
// rigenerazione. Le geometrie rimangono di proprietà delle lavorazioni.
// I worker non trattengono corpi. Le misure campionate e i limiti
// certificati su tutto il bordo non sono intercambiabili.
struct AssemblyGaps {
    struct Entry {
        std::weak_ptr<const Surface> surface;
        std::weak_ptr<const Curve<3>> edge;
        std::weak_ptr<const Curve<2>> trim;
        Interval range;
        double gap;
    };
    std::mutex mutex;
    std::map<const Curve<2> *, Entry> entries;
    std::map<const Curve<2> *, Entry> trimBounds;
    std::map<const Curve<2> *, Entry> checks;

    std::optional<double> measured64(const SurfacePtr &surface, const Edge &edge, const CurvePtr<2> &trim) {
        return lookup(entries, surface, edge, trim);
    }
    std::optional<double> measured8(const SurfacePtr &surface, const Edge &edge, const CurvePtr<2> &trim) {
        return lookup(checks, surface, edge, trim);
    }

private:
    std::optional<double> lookup(const std::map<const Curve<2> *, Entry> &table,
                                 const SurfacePtr &surface, const Edge &edge, const CurvePtr<2> &trim) {
        std::lock_guard<std::mutex> guard(mutex);
        const auto it = table.find(trim.get());
        if (it == table.end()) return {};
        const auto &v = it->second;
        if (v.trim.lock() != trim || v.edge.lock() != edge.curve || v.surface.lock() != surface ||
            edge.range.lo != v.range.lo || edge.range.hi != v.range.hi) return {};
        return v.gap;
    }
};

class RebuildScope {
    inline static thread_local RebuildScope *active_ = nullptr;
    RebuildScope *previous_ = active_;
    AssemblyGaps *gaps_;
    unsigned workers_;
public:
    RebuildScope(AssemblyGaps &gaps, unsigned workers) : gaps_(&gaps), workers_(workers) { active_ = this; }
    ~RebuildScope() { active_ = previous_; }
    RebuildScope(const RebuildScope &) = delete;
    RebuildScope &operator=(const RebuildScope &) = delete;
    static unsigned reserved() { return active_ ? active_->workers_ : 1u; }
    static AssemblyGaps *gaps() { return active_ ? active_->gaps_ : nullptr; }
};

class RangeTeam;
double measurePCurve(const Surface &surface, const Curve<3> &curve, const Curve<2> &pcurve,
                     const Interval &range, int samples, RangeTeam *team, std::size_t owner);

// Solo fra il fit e il controllo del medesimo corpo. Le geometrie
// immutabili restano vive fino al controllo, anche se la fin viene sostituita.
// Nessuna fiducia nelle tolleranze lette da file o nelle SP-curve preesistenti.
class PCurveChecks {
public:
    static constexpr int fitSamples = 16;
    static constexpr int checkSamples = 8;
    static_assert(fitSamples == 2 * checkSamples);

    static int compute(Body &body, double tolerance, PCurveChecks *checks);
    static int computeForFaces(Body &body, double tolerance, PCurveChecks *checks, const std::vector<FaceId> *faces);
    bool covers(const Body &body, FinId id) const;
    std::vector<CheckIssue> check(const Body &body, const CheckOptions &options) const;

private:
    struct Fit {
        SurfacePtr surface;
        CurvePtr<3> curve;
        CurvePtr<2> pcurve;
        Interval range;
        double deviation;
        bool faceSense, finSense;
    };
    const Body *source_ = nullptr;
    double precision_ = 0.;
    std::map<int, Fit> fits_;
};

} // namespace ForgeCad::Kernel::detail
#endif

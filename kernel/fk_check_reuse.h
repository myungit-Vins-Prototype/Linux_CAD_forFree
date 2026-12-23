#pragma once

#include "fk_topology.h"
#include "fk_precision.h"
#include <map>
#include <mutex>

namespace ForgeCad::Kernel::detail {

// Una sequenza di tagli sullo stesso corpo conserva gran parte delle
// SP-curve. Ricorda distanze e inversioni, mai l'esito di un controllo.
// I riferimenti forti garantiscono l'identità delle geometrie immutabili.
// Il chiamante attiva il contesto per i soli utensili del raccordo. I worker
// leggono la tabella precedente e sincronizzano gli accessi alle tracce UV.
struct CheckReuse {
    struct Entry {
        SurfacePtr surface;
        CurvePtr<3> curve;
        CurvePtr<2> pcurve;
        Interval range;
        double gap;
    };
    using Table = std::map<const Curve<2> *, Entry>;
    Table previous;
    struct Trace {
        SurfacePtr surface;
        CurvePtr<3> curve;
        CurvePtr<2> pcurve;
        Interval range;
        bool forward;
        double scale, accept;
        std::vector<Vec2> uv;
    };
    std::mutex mutex;
    std::map<const Curve<2> *, Trace> traces;
    const double accuracy = linearResolution();
    inline static thread_local CheckReuse *active = nullptr;
    CheckReuse *outer = active;
    explicit CheckReuse(bool enabled) { if (enabled) active = this; }
    ~CheckReuse() { active = outer; }
    CheckReuse(const CheckReuse &) = delete;
    CheckReuse &operator=(const CheckReuse &) = delete;
};

} // namespace ForgeCad::Kernel::detail

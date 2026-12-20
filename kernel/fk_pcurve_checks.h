#ifndef FORGECAD_FK_PCURVE_CHECKS_H
#define FORGECAD_FK_PCURVE_CHECKS_H

#include <map>
#include "fk_body_check.h"

namespace ForgeCad::Kernel::detail {

// Solo fra il fit e il controllo del medesimo raccordo. Le geometrie
// immutabili restano vive fino al controllo, anche se la fin viene sostituita.
// Nessuna fiducia nelle tolleranze lette da file o nelle SP-curve preesistenti.
class PCurveChecks {
public:
    static constexpr int fitSamples = 16;
    static constexpr int checkSamples = 8;
    static_assert(fitSamples == 2 * checkSamples);

    static int compute(Body &body, double tolerance, PCurveChecks *checks);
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

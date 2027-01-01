#include "fk_plane_fairing.h"
#include "fk_cancel.h"
#include "fk_classify.h"
#include "fk_section_comb.h"
#include "fk_sew.h"
#include "fk_sheet.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace ForgeCad::Kernel::detail {

PlaneFairingReport PlaneControl::measure(FairingPlane plane,size_t index,bool collect) {
    PlaneFairingReport r;
    r.plane=plane;
    BooleanOptions options;
    options.threads=1;
    Vec3 normal{};
    normal[plane.axis]=1;
    PlaneFairingReport display;
    for (const auto &piece:bodySectionCurvesWithOrigins(cutters[index],sheet,options)) {
        cancellationPoint();
        if (piece.coincident || piece.tangent || !piece.curve || !(piece.range.length()>0))
            throw std::domain_error("Taglio tangente o coincidente con la faccia da regolarizzare.");
        const auto sample=[&](int count,PlaneFairingReport &profile) {
            auto params=sectionStations(piece,count);
            if (params.size()!=size_t(count+1))
                throw std::domain_error("Tratto di sezione non misurabile.");
            std::vector<SectionTooth> path;
            for (double t:params) {
                cancellationPoint();
                const auto p=piece.curve->point(t);
                SectionTooth tooth;
                if (std::abs(p[plane.axis]-plane.coordinate)>options.tolerance ||
                    !sectionTooth(*sheet.face(piece.secondFace).surface,p,normal,options.tolerance,tooth))
                    throw std::domain_error("Curvatura indeterminata sul piano di sezione.");
                if (!path.empty()) {
                    const double ds=distance(p,path.back().point);
                    const double dk=tooth.curvature-path.back().curvature;
                    if (!(ds>0)) throw std::domain_error("Sezione con stazioni coincidenti.");
                    profile.after+=dk*dk/ds;
                }
                profile.peakAfter=std::max(profile.peakAfter,std::abs(tooth.curvature));
                path.push_back(tooth);
                if (collect && count==200) stations[index].push_back(tooth.uv);
            }
            markSectionChanges(path,profile.turnsAfter,profile.flipsAfter);
        };
        sample(100,display);
        sample(200,r);
        ++r.pieces;
    }
    if (!r.pieces || !std::isfinite(r.after))
        throw std::domain_error("Il piano scelto non taglia la faccia da regolarizzare in una sezione valida.");
    // Protegge anche il pettine alla densità predefinita del pannello.
    if (!std::isfinite(display.after)) throw std::domain_error("Pettine non misurabile.");
    if (collect) preview.push_back(display);
    else {
        const auto &base=preview[index];
        if (display.after>base.after || display.peakAfter>base.peakAfter ||
            display.turnsAfter>base.turnsAfter || display.flipsAfter>base.flipsAfter)
            throw std::domain_error("Peggioramento della sezione alla densità di anteprima.");
    }
    return r;
}

PlaneControl::PlaneControl(const Body &source,FaceId face,const BSplineSurfacePtr &surface,
                           const FairingPlanes &planes,FairingReport &report,double tolerance) {
    if (planes.size()>maxFairingPlanes) throw std::domain_error("Troppi piani di regolarizzazione.");
    stations.resize(planes.size());
    sheet=facesAsSheet(source,{face});
    // Il Match o l'editing esplicito può aver cambiato i bordi. Ricostruirli
    // una sola volta, prima delle prove che intervengono solo sull'interno.
    if (source.face(face).surface!=surface)
        sheet=editSheetPoles(sheet,{},tolerance,nullptr,surface);
    const auto box=faceBox(sheet,sheet.faces().front());
    for (auto plane:planes) {
        const int axis=plane.axis;
        if (axis<0 || axis>2 || !std::isfinite(plane.coordinate) || std::abs(plane.coordinate)>1e9)
            throw std::domain_error("Piano di regolarizzazione non valido.");
        for (const auto &r:report.planes)
            if (r.plane.axis==axis && r.plane.coordinate==plane.coordinate)
                throw std::domain_error("Piano di regolarizzazione duplicato.");
        Vec3 normal{},along{},origin=.5*(box.lo+box.hi);
        origin[axis]=plane.coordinate;
        normal[axis]=1;
        along[(axis+1)%3]=1;
        cutters.push_back(makePlaneSheet(Frame3(origin,normal,along),2*std::max(1.,box.diagonal())));
        auto r=measure(plane,cutters.size()-1,true);
        r.before=r.after;
        r.peakBefore=r.peakAfter;
        r.turnsBefore=r.turnsAfter;
        r.flipsBefore=r.flipsAfter;
        report.planes.push_back(r);
    }
}

bool PlaneControl::target(bool reverse,Interval along,Interval across,double &q,int focus) const {
    int count=0;
    q=0;
    for (size_t i=0;i<stations.size();++i) {
        if (focus>=0 && int(i)!=focus) continue;
        for (const auto &uv:stations[i]) {
            const double a=uv[reverse?1:0], b=uv[reverse?0:1];
            if (a>=along.lo && a<=along.hi && b>across.lo && b<across.hi) q+=(b-q)/++count;
        }
    }
    return count>0;
}

bool PlaneControl::improves(const BSplineSurfacePtr &candidate,FairingReport &report) {
    sheet.face(sheet.faces().front()).surface=candidate;
    double gain=0;
    for (size_t i=0;i<cutters.size();++i) {
        auto &base=report.planes[i];
        PlaneFairingReport trial;
        try {
            trial=measure(base.plane,i,false);
        } catch (const std::domain_error &) {
            return false;
        }
        if (trial.pieces!=base.pieces || trial.after>base.before || trial.peakAfter>base.peakBefore ||
            trial.turnsAfter>base.turnsBefore || trial.flipsAfter>base.flipsBefore) return false;
        if (base.before>0) gain+=(base.before-trial.after)/base.before;
        base.after=trial.after;
        base.peakAfter=trial.peakAfter;
        base.turnsAfter=trial.turnsAfter;
        base.flipsAfter=trial.flipsAfter;
    }
    if (!(gain>best)) return false;
    best=gain;
    return true;
}
} // namespace ForgeCad::Kernel::detail

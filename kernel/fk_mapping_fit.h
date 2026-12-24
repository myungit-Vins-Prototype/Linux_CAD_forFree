#pragma once
#include "fk_surface.h"
#include "fk_history.h"
#include "fk_topology.h"
#include "fk_mapping_work.h"
#include <functional>
namespace ForgeCad::Kernel::detail {
struct MappingJet {
    Vec3 p, pu, pv, puv;
};
using MappingJetFunction = std::function<MappingJet(double, double, int, int)>;
// Avvisa delle coordinate v che il giro seguente valutera': chi ha dati per
// ogni v li prepara insieme. Un avviso incompleto costa tempo, non precisione.
using MappingPrepareFunction = std::function<void(const std::vector<double> &)>;
// Fit Hermite cubico/quintico adattivo; budget geometrico fissato prima della costruzione.
// Con un gruppo in `work` nodi e celle si dividono fra i worker: value e jet
// devono essere funzioni pure, richiamabili insieme. Stessi poli in ogni caso.
SurfacePtr fitMappingSurface(std::vector<double> us, std::vector<double> vs,
    const std::function<Vec3(double, double)> &value, const MappingJetFunction &jet, double tolerance,
    double &deviation, double derivativeFraction = .001, int degree = 3,
    double uPeriod = 0., double vPeriod = 0., const MappingWork &work = {},
    const MappingPrepareFunction &prepareV = {});
// Una faccia che cade esattamente su un carrier puo' conservarlo,
// trasferendo le SP-curve mediante l'inversa nota della mappa.
struct MappingFaceImage {
    SurfacePtr surface;
    std::function<Vec2(const Vec3 &)> parameters;
    bool sense = true;
};
using MappingFaceFunction = std::function<MappingFaceImage(FaceId)>;
// Con un gruppo in `work` map, carrierMap e faceImage devono essere funzioni pure.
Body mapBodyByFunction(const Body &source, const std::function<Vec3(const Vec3 &)> &map,
    const std::function<Vec3(const Vec3 &)> &carrierMap, double tolerance, BodyHistory *history, double *deviation,
    const std::vector<Plane> &cuts = { }, double derivativeFraction = .001, int degree = 3, const MappingFaceFunction &faceImage = {},
    const MappingWork &work = {});
}

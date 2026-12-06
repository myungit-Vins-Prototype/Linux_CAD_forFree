#ifndef FORGECAD_SPATIAL_SKETCH_H
#define FORGECAD_SPATIAL_SKETCH_H
#include "cad_types.h"
#include "fk_sweep.h"
#include <QHash>
namespace ForgeCad {
// Marcatura degli ID delle entita' spaziali nei riferimenti curva esistenti.
inline constexpr int kSpatialCurveReference = 0x533344;
inline constexpr int kMissingSpatialNode = -2;
struct SpatialBridgeSource {
    ForgeCurve curve;
    QVector<SpatialPoint> nodes;
};
using SpatialBridgeSources = QHash<int, SpatialBridgeSource>;
struct SpatialBridgeHandle {
    Kernel::Vec3 base, tip;
};

bool spatialBridgeUsesCurve(const SpatialBridgeEnd &end);
bool validSpatialBridgeEnd(const SpatialBridgeEnd &end);
bool spatialBridgePath(const SpatialBridgeEnd &end, int owner, const QVector<SketchObject> &sketches,
                       const QVector<ExtrusionObject> &bodies, const SpatialBridgeSources &local,
                       std::vector<Kernel::PathSegment> &path, QString *error = nullptr);
bool spatialBridgeJet(const SpatialBridgeEnd &end, int owner, const QVector<SketchObject> &sketches,
                      const QVector<ExtrusionObject> &bodies, const SpatialBridgeSources &local,
                      std::array<Kernel::Vec3, 3> &jet, QString *error = nullptr);
ForgeCurve buildSpatialBridge(const SpatialBridge &bridge, int owner, const QVector<SketchObject> &sketches,
                              const QVector<ExtrusionObject> &bodies, const SpatialBridgeSources &local,
                              QString *error = nullptr, std::array<SpatialBridgeHandle, 2> *handles = nullptr);
QVector<ForgeCurve> buildSpatialSketch(const SpatialSketchParameters &sketch, QString *error, int owner = -1,
    const QVector<SketchObject> &sketches = {}, const QVector<ExtrusionObject> &bodies = {},
    SpatialBridgeSources *sources = nullptr);
}
#endif

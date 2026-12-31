#pragma once
#include "cad_types.h"
#include "fk_topology.h"
#include "fk_match_surface.h"
namespace ForgeCad {
// In selezione del bordo sono ammessi solo spigoli del B-rep, anche
// se nel punto del clic passano uno schizzo, un asse o una curva 3D.
inline constexpr int kSurfaceEdgeRole = 1 << 14;
// Mode0 estensione ai surfaceTool.targets (extentRef per i file precedenti),
// mode1 rete ruledFirst/Second,
// mode2 poli relativi di facce NURBS, mode6 Match Surface (faccia e bordo per lato). I riferimenti restano quelli standard.
void buildSurfaceTool(ExtrusionObject &body, int index, const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies);
// Risoluzione dei poli per nome univoco o identita esplicita nello stesso stadio;
// mai proiezioni o riassegnazioni alla faccia piu vicina.
Kernel::FaceId resolveSurfacePoleFace(const Kernel::Body &body, const EdgePoint &reference);
// Il bordo fisso o mobile non si riaggancia per sola prossimità.
Kernel::MatchBoundary resolveMatchBoundary(const Kernel::Body &body, const QVector<GeometryRef> &side,
                                           const QVector<GeometryRef> &opposite);
QByteArray surfaceBasisHash(const ForgeBody &body);
QByteArray surfaceBasisHash(const ForgeBody &body, Kernel::FaceId face);
QByteArray surfaceToolsExtras(const QVector<ExtrusionObject> &bodies);
QString applySurfaceToolsExtras(const QByteArray &bytes, QVector<ExtrusionObject> &bodies);
} // namespace ForgeCad

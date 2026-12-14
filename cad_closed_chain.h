#pragma once
#include "cad_types.h"
#include "fk_math.h"

namespace ForgeCad {
inline constexpr int kChainPinRole = 1 << 9;

struct ClosedChainSolution {
    QVector<int> links;
    QVector<Kernel::Transform3> poses;
    QVector<Kernel::Vec3> pins;
    bool tangent = false;
};

// Gli assi delle cerniere sono normali al piano. Ogni posa agisce sul
// B-rep di ingresso della propria asta, senza dipendenze cicliche di storia.
QString solveClosedChain(const AssemblyMate &chain, int owner, const QVector<SketchObject> &sketches,
                         const QVector<ExtrusionObject> &bodies, ClosedChainSolution &result);
}

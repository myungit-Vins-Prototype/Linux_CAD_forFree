#pragma once
#include "cad_types.h"
#include "fk_math.h"

namespace ForgeCad {
// Una copia senza asse né spostamento è un riferimento al padre.
// La posa è una funzione successiva, con vincoli propri e modificabili.
inline bool assemblyInstance(const ExtrusionObject &body) {
    const auto &m = body.move;
    return body.operation < 0 && body.feature == BodyFeature::Transform && !body.suppressed &&
           m.copy && m.mate.kind == MateKind::None && m.axis.kind < 0 && m.angle == 0 &&
           m.translation[0] == 0 && m.translation[1] == 0 && m.translation[2] == 0;
}

// Risale soltanto trasformazioni rigide. Una lavorazione crea una nuova mesh.
inline int instanceSource(const ExtrusionObject &body, int index, const QVector<ExtrusionObject> &bodies) {
    const auto *stage = &body;
    while (stage->firstBody >= 0 && stage->firstBody < index && stage->firstBody < bodies.size()) {
        if (assemblyInstance(*stage)) return stage->firstBody;
        if (stage->operation >= 0 || stage->feature != BodyFeature::Transform || stage->move.copy ||
            stage->move.mate.kind == MateKind::None || stage->move.mate.kind == MateKind::ClosedChain) break;
        index = stage->firstBody;
        stage = &bodies.at(index);
    }
    return -1;
}

// La posa esatta è associata alla coppia di B-rep immutabili. Non viene
// ricavata da matrici float né ricalcolata durante il salvataggio.
void registerInstancePose(const ForgeBody &result,const ForgeBody &parent,const Kernel::Transform3 &pose);
bool instancePose(const ForgeBody &result,const ForgeBody &parent,Kernel::Transform3 &pose);

bool reuseInstanceMesh(ExtrusionObject &body, int index, const QVector<SketchObject> &sketches,
                       const QVector<ExtrusionObject> &bodies, int quality);
}

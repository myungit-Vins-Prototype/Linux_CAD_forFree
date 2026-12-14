#pragma once

#include "cad_datum.h"

namespace ForgeCad {
inline constexpr int kAssemblyPickRole=1<<10;
struct MateMode {
    QString name;
    QStringList labels;
    QVector<int> roles;
    QString hint;
};

const MateMode &mateMode(MateKind kind);
QVector<AssemblyMate> suggestedMates(const GeometryRef &first,const GeometryRef &second,
                                     const QVector<SketchObject> &sketches,const QVector<ExtrusionObject> &bodies);
struct AssemblyFreedom {
    int translations = 3;
    int rotations = 3;
    int redundant = 0;
    int count = 0;
    QString text() const;
};

struct AssemblyMotion {
    Kernel::Vec3 translation; // spostamento nel piano di vista
    Kernel::Vec3 rotation;    // vettore di rotazione in radianti
    double driverDegrees = 0;
};

// Se motion è presente, aggiorna soltanto la copia da usare in anteprima.
// La posa restituita è relativa allo stadio mobile, come per forgeMoveBody.
bool solveAssembly(AssemblyMate &mate, int mobile, int owner, const QVector<SketchObject> &sketches,
                   const QVector<ExtrusionObject> &bodies, Kernel::Transform3 &pose, QString *error,
                   AssemblyFreedom &freedom, const AssemblyMotion *motion = nullptr);
bool assemblyPlacement(const AssemblyMate &mate, int mobile, int owner, const QVector<SketchObject> &sketches,
                       const QVector<ExtrusionObject> &bodies, Kernel::Transform3 &pose, QString *error);
}

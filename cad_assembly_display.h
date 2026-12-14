#pragma once
#include "cad_types.h"
#include "fk_math.h"

namespace ForgeCad {
// Anteprime e istanze rigide. La geometria CAD resta in doppia precisione.
inline BodyDisplay assemblyDisplay(BodyDisplay display, const Kernel::Transform3 &pose,
                                   QVector<QMatrix4x4> *models = nullptr) {
    // Conserva gli array Qt condivisi che identificano la mesh nella cache.
    // Le pose degli assiemi sono rigide, anche per le normali.
    if (models) {
        QMatrix4x4 model;
        for (int row=0; row<3; ++row) {
            for (int col=0; col<3; ++col) model(row,col)=float(pose.matrix(row,col));
            model(row,3)=float(pose.translationPart()[row]);
        }
        models->append(model);
        return display;
    }
    display.instancedBase.reset();
    display.instanceTransforms.clear();
    display.rayIndex.reset();
    const auto map = [&](QVector3D &v, bool direction = false) {
        const ForgeCad::Kernel::Vec3 p(v.x(),v.y(),v.z());
        const auto q = direction ? pose.applyToVector(p) : pose.applyToPoint(p);
        v = QVector3D(float(q.x()),float(q.y()),float(q.z()));
    };
    for (auto &p : display.vertices) map(p);
    bool rotated=false;
    for (int i=0;i<3;++i) for (int j=0;j<3;++j)
        rotated |= pose.matrix(i,j)!=(i==j ? 1.0 : 0.0);
    if (rotated) for (auto &n : display.normals) map(n,true);
    for (auto &edge : display.edges) for (auto &p : edge) map(p);
    for (auto &p : display.faceLabelPoints) map(p);
    for (auto &curve : display.constructionCurves) for (auto &p : curve) map(p);
    return display;
}
}

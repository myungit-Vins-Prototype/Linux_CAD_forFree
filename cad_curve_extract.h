#ifndef FORGECAD_CURVE_EXTRACT_H
#define FORGECAD_CURVE_EXTRACT_H
#include "cad_types.h"
namespace ForgeCad {
// Estrazione associativa, senza proiezione della geometria risultante.
// Un segmento usa cutHint e keepStart. Più segmenti delimitano i tratti e
// retainedHint individua quello conservato. L'anteprima può richiedere gli scarti.
QVector<ForgeCurve> extractCurves3D(const CurveExtractionParameters &parameters, int owner,
    const QVector<SketchObject> &sketches, const QVector<ExtrusionObject> &bodies,
    QString *error, QVector<double> *cuts = nullptr, QVector<ForgeCurve> *discarded = nullptr);
}
#endif

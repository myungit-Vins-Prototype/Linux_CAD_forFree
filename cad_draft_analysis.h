#ifndef FORGECAD_DRAFT_ANALYSIS_H
#define FORGECAD_DRAFT_ANALYSIS_H

#include "cad_shape_analysis.h"
#include <array>

namespace ForgeCad {

inline constexpr int kDraftAnalysisMode = 6;

struct DraftAnalysisOptions {
    Kernel::Vec3 direction{0, 0, 1};
    double minimumAngle = 2.0;
    double neutralTolerance = 0.1;
};

struct DraftLegendEntry {
    QString label;
    QVector4D color;
};

const std::array<DraftLegendEntry, 6> &draftAnalysisLegend();
// Angoli locali firmati nel riferimento mondo, con la normale B-rep orientata.
// Per i solidi si verifica l'accesso delle due metà dello stampo lungo ±direzione.
ShapeAnalysis analyzeDraft(const ExtrusionObject &object, const DraftAnalysisOptions &options);

}

class CadViewport;
class QMainWindow;
void draftAnalysisDialog(QMainWindow *window, CadViewport *viewport);

#endif

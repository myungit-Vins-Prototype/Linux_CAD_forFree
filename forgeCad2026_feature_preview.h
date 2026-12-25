#ifndef FORGECAD2026_FEATURE_PREVIEW_H
#define FORGECAD2026_FEATURE_PREVIEW_H
#include "cad_types.h"
#include <optional>
namespace ForgeCad::Gui {
// Calcolo su snapshot immutabili: nessun widget, documento o callback GUI.
class FeaturePreviewBuilder {
public:
    struct PreviewInputs {
        ExtrusionObject definition;
        int index = 0;  // posizione del corpo (gli operandi hanno indice minore)
        QVector<SketchObject> sketches;
        QVector<ExtrusionObject> bodies;  // solo gli operandi, copiati
        int quality = 1;
        double calculationAccuracy = 1.0e-7;
        // Modifica invariata: risultati della scena, comprese tutte le
        // componenti esposte della ripetizione. Il worker prepara soltanto
        // le visualizzazioni mancanti; non ricostruisce la geometria.
        bool reuse = false;
        QVector<ExtrusionObject> existingResults;
    };
    struct ResolvedExtrusion {
        double distance;
        int plane;
        QVector<int> nextBodies;
        QVector<TopologyReferenceResolution> referenceResolutions;
    };
    // Fusione automatica: operazione applicata e solidi effettivamente coinvolti.
    struct ResolvedMerge {
        int operation = 0;
        QVector<int> bodies;
    };
    static qsizetype previewDisplayCost(const BodyDisplay &display);
    static void trimPreparedPreviews();
    static QString previewKey(const ExtrusionObject &d, int index);
    static bool localMergePreview(const ExtrusionObject &body);
    struct PreparedDisplay {
        BodyDisplay display;  // solo la griglia quando la mesh è già nel risultato di scena
        BodyDisplay retained;
        bool sceneResult;
    };
    static bool localFeaturePreview(const ExtrusionObject &body);
    static bool fullPreviewGrid(const ExtrusionObject &body);
    static std::optional<PreparedDisplay> cachedPreparedPreview(const ExtrusionObject &feature,
        const QVector<ExtrusionObject> &bodies, int quality, double accuracy);
    static bool computePreview(const PreviewInputs &in, BodyDisplay &display, BodyDisplay &retainedDisplay,
                               BodyDisplay &resultDisplay, ForgeBody &geometry, QString &error, BuildDiagnostic &diagnostic,
                               std::optional<ResolvedExtrusion> &resolvedExtrusion, ResolvedMerge *merged = nullptr,
                               QString *notice = nullptr, QVector<BodyDisplay> *additionalDisplays = nullptr,
                               bool *sceneResult = nullptr);
};
}
#endif

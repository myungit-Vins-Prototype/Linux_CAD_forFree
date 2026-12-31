#ifndef FORGECAD_SHAPE_ANALYSIS_H
#define FORGECAD_SHAPE_ANALYSIS_H
#include "cad_types.h"
#include "cad_overlay_renderer.h"
#include "fk_surface.h"
#include <QStringList>
#include <optional>
namespace ForgeCad {
struct SurfaceCurvature {
    Kernel::Vec3 normal;
    double minimum = 0, maximum = 0;
    double tensor[3][3] = {};
};
// Forma di curvatura in coordinate mondo; false nei punti singolari.
bool surfaceCurvature(const Kernel::Surface &, double u, double v, SurfaceCurvature &);
bool curveCurvature(const Kernel::Curve<3> &, double t, Kernel::Vec3 &point, Kernel::Vec3 &curvature);
// Il confronto conserva soltanto profilo e inviluppo grafici. La sezione
// successiva usa la stessa coordinata mondo e la stessa scala in double.
struct SectionTrace {
    double coordinate = 0, scale = 0;
    QVector<OverlayVertex> outline;
};
using SectionTracePtr = std::shared_ptr<const SectionTrace>;
struct ShapeAnalysis {
    SectionTracePtr section;
    QVector<OverlayVertex> triangles, lines, grid;
    struct Border { QVector<QVector3D> points; QVector4D color; };
    QVector<Border> borders;
    QStringList report;
};
// Opzioni di sola visualizzazione della lavorazione in costruzione.
struct PreviewInspectionOptions {
    enum class Lines { None, Principal, Combs, SectionX, SectionY, SectionZ, Joints };
    bool zebra = false, through = false;
    float frequency = 12, angle = 0;
    Lines lines = Lines::None;
    int density = 5;
    int sectionPercent = 50;
    SectionTracePtr reference;
    std::optional<double> sectionCoordinate; // mm mondo, altrimenti posizione relativa
    bool section() const { return lines >= Lines::SectionX && lines <= Lines::SectionZ; }
    double scale = 0;
    bool enabled() const { return zebra || lines != Lines::None; }
};
// Curvatura orientata nel piano di sezione, limitata ai tratti interni delle facce.
ShapeAnalysis analyzeSectionComb(const ExtrusionObject &, const PreviewInspectionOptions &,
                                 const QVector<int> &visibleFaces = {});
struct SurfaceCombOptions {
    QVector<int> visibleFaces; // facce della sola anteprima locale, vuoto = intero corpo
    int faceId = -1; // -1: tutte le facce del corpo
    int uLines = 6; // U costante (ciano), V variabile
    int vLines = 6; // V costante (magenta), U variabile
    int samples = 32; // densita indicativa per isoparametrica intera
    bool normalOnly = true;
};
// Vettore curvatura della isoparametrica, oppure sua componente normale alla superficie.
bool surfaceIsoCurvature(const Kernel::Surface &, double u, double v, bool varyU, bool normalOnly,
                         Kernel::Vec3 &point, Kernel::Vec3 &curvature);
BodyDisplay analysisFaceDisplay(const BodyDisplay &, int faceId);
ShapeAnalysis analyzeSurfaceComb(const ExtrusionObject &, double scale, const SurfaceCombOptions & = {});
// Direzioni principali integrate nel dominio rifilato, escluse le zone ombelicali.
ShapeAnalysis analyzePrincipalLines(const ExtrusionObject &, int density, const QVector<int> &visibleFaces = {});
// In anteprima sono evidenziati i bordi fra facce, senza scansione dei nodi interni.
ShapeAnalysis analyzePreviewJoints(const ExtrusionObject &, const QVector<int> &visibleFaces = {});
// variation: confronta anche dκ/ds nella sezione normale trasversale dei giunti entro soglia G2.
ShapeAnalysis analyzeJoints(const ExtrusionObject &, double angleTolerance, double curvatureTolerance,
                            int faceId = -1, bool variation = false);
// scale=0: scala automatica del pettine; altrimenti mm² (pettine) o mm⁻¹ (mappa).
// mode 1: mappa |k|max; 2: segno gaussiano; 3: giunzioni; 4: pettine.
ShapeAnalysis analyzeShape(const ExtrusionObject &, int mode, double scale, double angleTolerance, double curvatureTolerance, int faceId = -1);
}
#endif

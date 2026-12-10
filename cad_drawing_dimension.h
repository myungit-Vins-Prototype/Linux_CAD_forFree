#pragma once
#include "cad_drawing.h"
#include <functional>
#include <optional>
namespace ForgeCad {
struct DrawingPrimitive {
    enum class Kind { Other, Line, Conic } kind=Kind::Other;
    Kernel::Vec2 center{},firstAxis{},secondAxis{};
    bool circular=false,linearProjection=false,sourceCircular=false;
    double sourceRadius=0;
    Kernel::Vec2 lineFirst{},lineSecond{};
};
DrawingPrimitive drawingPrimitive(const DrawingView &view,const DrawingCurve &curve);
struct DrawingProfileRadius {double radius;Kernel::Vec2 center;};
// Raggio del profilo circolare generatore del raccordo, distinto dalla sua sezione obliqua.
std::optional<DrawingProfileRadius> drawingProfileRadius(const DrawingView &view,const DrawingCurve &curve,const DrawingModelSnapshot &model,double parameter);
bool drawingDatum(DrawingPointRole role);
QString validateDrawingAttachments(const DrawingDimension &dimension,const DrawingView &view);
// Crea un aggancio semantico: vertice/bordo di rifilatura, frazione di lunghezza
// o angolo polare nel piano per le coniche. Non salva indici transitori.
DrawingAttachment drawingAttachment(const DrawingView &view,const DrawingCurve &curve,const DrawingModelSnapshot &model,
                                    DrawingPointRole role,double parameter=std::numeric_limits<double>::quiet_NaN());
// Estremo locale di una faccia nella direzione del foglio indicata, con
// identita' della faccia e testimone UV. Il seed grafico avvia il calcolo.
struct DrawingApparentExtremum {
    DrawingAttachment attachment;
    Kernel::Vec3 point;
};
std::optional<DrawingApparentExtremum> drawingApparentExtremum(const DrawingView &view,
    const DrawingSourceBody &source,Kernel::FaceId face,int side,Kernel::Vec2 seed);
struct DrawingResolvedAttachment {
    DrawingDimensionStatus status=DrawingDimensionStatus::Invalid;
    QString message;
    Kernel::Vec2 point{},first{},second{},center{};
    double radius=0;
    bool isPoint=false,isLine=false,isCircle=false,hasCenter=false;
    const DrawingCurve *curve=nullptr;
};
using DrawingAttachmentResolver=std::function<DrawingResolvedAttachment(const DrawingAttachment &)>;
DrawingResolvedAttachment resolveDrawingAttachment(const DrawingView &view,const DrawingModelSnapshot &model,
    const std::vector<DrawingCurve> &curves,const DrawingAttachment &reference,const DrawingAttachmentResolver &axes={});
// Riusa le curve della vista gia' calcolate; nessuna lettura del workspace.
DrawingDimensionResult evaluateDrawingAttachments(const DrawingDimension &dimension,const DrawingView &view,
    const DrawingModelSnapshot &model,const std::vector<DrawingCurve> &curves,const DrawingAttachmentResolver &axes={});
enum class DrawingCircularDistanceMode { Standard, Maximum, Minimum, Center };
inline bool drawingCircularExtremum(DrawingPointRole role) {
    return role==DrawingPointRole::Farthest||role==DrawingPointRole::Closest;
}
DrawingDimension drawingDimensionBetween(const DrawingView &view,const DrawingModelSnapshot &model,const std::vector<DrawingCurve> &curves,
    std::vector<DrawingAttachment> references,DrawingMeasure measure,const Kernel::Vec2 &cursor,bool automatic=false,const DrawingAttachmentResolver &axes={},DrawingCircularDistanceMode circularMode=DrawingCircularDistanceMode::Standard);
// Punti nella stessa vista: catena fra consecutivi oppure ordinate dal primo.
// Fallisce prima di restituire una serie parziale; non modifica il documento.
std::vector<DrawingDimension> drawingDimensionSeries(const DrawingView &view,const DrawingModelSnapshot &model,
    const std::vector<DrawingCurve> &curves,const std::vector<DrawingAttachment> &points,DrawingDimensionSeries kind,
    const DrawingAttachmentResolver &axes={});
int drawingAngleSector(const DrawingDimensionResult &base,const Kernel::Vec2 &cursor);
QString drawingDimensionName(DrawingMeasure measure);
QString drawingDimensionText(const DrawingDimension &dimension,double value);
}

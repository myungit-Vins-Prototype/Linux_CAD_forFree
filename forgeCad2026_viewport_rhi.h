#ifndef FORGECAD2026_VIEWPORT_RHI_H
#define FORGECAD2026_VIEWPORT_RHI_H

#include "forgeCad2026_rhi_glass.h"
#include "cad_render_scene_assets.h"

#include <QRhiWidget>
#include <QHashFunctions>
#include <QMatrix4x4>
#include <QVector4D>
#include <array>
#include <functional>
#include <memory>

namespace ForgeCad { class RenderMetrics; }

namespace ForgeCad::Gui {

// Scene packets use the same world coordinates and camera as picking. Backend
// clip-space and GPU resource lifetime are handled by the widget.
struct RhiViewportFrame {
    enum class Pass {
        Background, GuideFaces, Guides, DepthOnly, Faces, TransparentFaces, AnalysisFaces, HighlightFaces, Edges,
        PreviewDepth, PreviewFaces, PreviewXrayFaces, PreviewEdges, SectionMask, SectionCap,
        AnalysisLines, AnalysisBorders, Overlay, PickHighlight, SketchStrokes, ExtractedEdges, ExtractedOverlay, Count
    };

    enum class Material { Standard, Zebra, Highlight, SectionHatch, RenderSurface, FaceEdge, SketchStroke };

    struct Vertex {
        QVector3D position;
        QVector3D normal;
        QVector4D color;
        float clipped;
        float material = float(Material::Standard);
    };

    // I buffer statici identificano anche lo stile incorporato nei vertici.
    // La funzione di packing trattiene i sorgenti Qt condivisi per tutta la
    // vita della cache, così gli indirizzi non possono essere riutilizzati.
    struct GeometryKey {
        enum class Source { Faces, Polylines, Analysis, FaceEdges };
        Source source;
        std::array<const void *, 3> data;
        QVector4D color;
        bool clipped;
        Material material = Material::Standard;
        int face = -1;
        const void *heightMap = nullptr;
        QVector4D heightProjection{};
        float heightScale = 0.f, heightRepeat = 0.f;
        int heightTriangleBudget = 0;

        bool operator==(const GeometryKey &other) const {
            return source == other.source && data == other.data && color == other.color
                && clipped == other.clipped && material == other.material && face == other.face
                && heightMap == other.heightMap && heightProjection == other.heightProjection
                && heightScale == other.heightScale && heightRepeat == other.heightRepeat
                && heightTriangleBudget == other.heightTriangleBudget;
        }
    };
    struct GeometryHash {
        size_t operator()(const GeometryKey &key) const {
            return qHashMulti(0, key.source, key.data[0], key.data[1], key.data[2],
                              key.color.x(), key.color.y(), key.color.z(), key.color.w(),
                              key.clipped, key.material, key.face, key.heightMap, key.heightProjection.x(),
                              key.heightProjection.y(), key.heightProjection.z(), key.heightProjection.w(),
                              key.heightScale, key.heightRepeat, key.heightTriangleBudget);
        }
    };
    struct Geometry {
        GeometryKey key;
        std::function<QVector<Vertex>()> pack;
        qsizetype triangles = 0;
    };

    struct Lighting {
        QVector4D ambient{1.0f, 1.0f, 1.0f, 1.0f};
        QVector4D specularShininess;
        std::array<QVector4D, 4> positions, colors;
        QVector4D zebraDirectionFrequency;
        std::array<QVector4D, 4> rectangles;
    } lighting;

    struct RenderBodyMaterial {
        QVector3D color;
        float metallic;
        float roughness;
        float opacity;
        bool solid;
        ForgeCad::RenderTexture texture;
    };
    QVector<RenderBodyMaterial> renderMaterials;
    bool renderCadScene = false;
    ForgeCad::RenderSceneAssets renderAssets;
    QVector4D renderTextureProjection;

    QMatrix4x4 viewProjection;
    QMatrix4x4 view;
    QVector4D clipPlane;
    float faceEdgeWidth = 1.0f;  // pixel logici
    std::array<QVector<Vertex>, size_t(Pass::Count)> batches;
    std::array<QVector<Geometry>, size_t(Pass::Count)> geometry;

    void line(Pass pass, const QVector3D &first, const QVector3D &second,
              const QVector4D &color, bool clipped = false);
    void sectionCap(const QVector<QVector3D> &corners);
};

class ViewportRhiRenderer {
public:
    ViewportRhiRenderer();
    ~ViewportRhiRenderer();
    bool initialize(QRhiRenderTarget *target);
    bool render(QRhiCommandBuffer *commands, QRhiRenderTarget *target, const RhiViewportFrame &frame);
    void clearResources();

private:
    struct Resources;
    std::unique_ptr<Resources> resources_;
};

class ViewportRhiWidget final : public QRhiWidget {
public:
    using PrepareFrame = std::function<bool()>;
    using BuildFrame = std::function<RhiViewportFrame()>;
    using ReportDevice = std::function<void(const QString &)>;

    // Run before adding a texture-backed widget to the document window.
    static Api requestedApi(const QByteArray &request);
    static QString apiName(Api api);
    static QList<int> probe(Api api);

    ViewportRhiWidget(Api api, PrepareFrame prepareFrame, BuildFrame buildFrame,
                      ReportDevice reportDevice, QWidget *parent = nullptr, RenderMetrics *metrics = nullptr);
    ~ViewportRhiWidget() override;
    bool ready() const;
    RhiGlassCompositor &glass() { return glass_; }
    const RhiGlassCompositor &glass() const { return glass_; }

protected:
    void paintEvent(QPaintEvent *event) override;
    void initialize(QRhiCommandBuffer *) override;
    void render(QRhiCommandBuffer *commands) override;
    void releaseResources() override;

private:
    PrepareFrame prepareFrame_;
    BuildFrame buildFrame_;
    ReportDevice reportDevice_;
    RenderMetrics *metrics_;
    ViewportRhiRenderer renderer_;
    RhiGlassCompositor glass_;
    QList<int> supportedSamples_;
    bool ready_ = false;
    bool painting_ = false;
};

} // namespace ForgeCad::Gui

#endif

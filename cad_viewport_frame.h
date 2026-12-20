#ifndef FORGECAD_VIEWPORT_FRAME_H
#define FORGECAD_VIEWPORT_FRAME_H

#include "cad_render_scene_assets.h"
#include "cad_gpu_mesh.h"

#include <QHashFunctions>
#include <QMatrix4x4>
#include <QVector4D>
#include <array>
#include <functional>
#include <memory>

namespace ForgeCad::Gui {

// Le coordinate mondo e la camera coincidono con quelle usate dal picking. Il renderer gestisce
// le coordinate di clip e la durata delle risorse GPU.
struct ViewportFrame {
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
        // Solo corpi dell'assieme. L'anteprima mobile non entra nei gruppi statici.
        int assemblyGroup = -1;
        qsizetype assemblyVertices = 0;
        // Indice valido solo nel frame corrente, escluso dalla chiave della mesh.
        int model = -1;
        float edgeBias = 0.f; // Unità mondo, dipende dallo zoom e non dalla chiave del VBO.
        GpuFaceView indexed{}; // Valida finché pack conserva entrambi i canali.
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
        float ior;
        bool solid;
        ForgeCad::RenderTexture texture;
    };
    QVector<RenderBodyMaterial> renderMaterials;
    bool renderCadScene = false;
    ForgeCad::RenderSceneAssets renderAssets;
    QVector4D renderTextureProjection;

    QVector<QMatrix4x4> assemblyModels;
    QMatrix4x4 viewProjection;
    QMatrix4x4 view;
    QVector4D clipPlane;
    bool sketchThroughBodies = false;
    float faceEdgeWidth = 1.0f;  // pixel logici
    std::array<QVector<Vertex>, size_t(Pass::Count)> batches;
    std::array<QVector<Geometry>, size_t(Pass::Count)> geometry;

    void line(Pass pass, const QVector3D &first, const QVector3D &second,
              const QVector4D &color, bool clipped = false) {
        auto &batch = batches[size_t(pass)];
        batch.append({first, {}, color, float(clipped)});
        batch.append({second, {}, color, float(clipped)});
    }

    void sectionCap(const QVector<QVector3D> &corners) {
        auto &batch = batches[size_t(Pass::SectionCap)];
        for (const int index : {0, 1, 2, 0, 2, 3})
            batch.append({corners.at(index), {}, {0.78f, 0.36f, 0.30f, 1.0f}, 0.0f, float(Material::SectionHatch)});
    }
};

} // namespace ForgeCad::Gui

#endif

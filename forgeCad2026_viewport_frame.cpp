#include "forgeCad2026_viewport_internal.h"
#include "cad_mesh_edges.h"
#include "cad_viewport_frame.h"
#ifdef FORGECAD_HAS_BGFX
#include "cad_bgfx_viewport.h"
#include "cad_bgfx_displacement.h"
#endif

namespace {
using ForgeCad::Gui::ViewportFrame;
using Pass = ViewportFrame::Pass;
using Material = ViewportFrame::Material;
using Vertex = ViewportFrame::Vertex;
using GeometryKey = ViewportFrame::GeometryKey;

QVector4D rgba(const QColor &color, float opacity = 1.0f) {
    return {float(color.redF()), float(color.greenF()), float(color.blueF()), opacity};
}

void addBackground(ViewportFrame &frame, const QSize &size, const BackgroundSettings &background) {
    const QVector4D start = rgba(background.startColor);
    const QVector4D end = background.gradient ? rgba(background.endColor) : start;
    const float aspect = float(qMax(1, size.width())) / float(qMax(1, size.height()));
    const float angle = qDegreesToRadians(background.angle);
    const QVector2D direction(std::cos(angle), std::sin(angle));
    const QVector2D across(-direction.y(), direction.x());
    const float extent = qAbs(direction.x()) * aspect + qAbs(direction.y());
    const float middle = extent * (2.0f * qBound(0.0f, background.position, 1.0f) - 1.0f);
    const float span = 2.0f * (aspect + 1.0f);
    const auto vertex = [&](float offset, float side, const QVector4D &color) -> Vertex {
        const auto point = direction * offset + across * (span * side);
        return {{point.x() / aspect, point.y(), 0.0f}, {}, color, -1.0f};
    };
    const Vertex a = vertex(-extent, -1.0f, start), b = vertex(-extent, 1.0f, start);
    const Vertex c = vertex(middle, -1.0f, (start + end) * 0.5f), d = vertex(middle, 1.0f, (start + end) * 0.5f);
    const Vertex e = vertex(extent, -1.0f, end), f = vertex(extent, 1.0f, end);
    frame.batches[size_t(Pass::Background)] = {a, b, c, b, d, c, c, d, e, d, f, e};
}

void addQuad(ViewportFrame &frame, const QVector<QVector3D> &corners, QVector4D color) {
    if (corners.size() != 4) return;
    auto &fill = frame.batches[size_t(Pass::GuideFaces)];
    for (const int index : {0, 1, 2, 0, 2, 3})
        fill.append({corners.at(index), {}, color, 0.0f});
    color.setW(1.0f);
    for (int i = 0; i < 4; ++i)
        frame.line(Pass::Guides, corners.at(i), corners.at((i + 1) % 4), color);
}

void addFaces(ViewportFrame &frame, const BodyDisplay &display, Pass pass, const QVector4D &color, bool clip,
              Material material = Material::Standard, int face = -1, int model = -1) {
    const auto &ids = display.triangleFaces;
    if (display.vertices.isEmpty() || (face >= 0 && ids.isEmpty())) return;
    const GeometryKey key{GeometryKey::Source::Faces,
        {display.vertices.storageKey(), display.normals.storageKey(), face >= 0 ? ids.constData() : nullptr},
        color, clip, material, face};
    frame.geometry[size_t(pass)].append({key, [positions = display.vertices, normals = display.normals,
                                               ids = face >= 0 ? ids : QVector<int>(), color, clip, material, face] {
        QVector<Vertex> vertices;
        if (face < 0) vertices.reserve(positions.size());
        const bool hasNormals = normals.size() == positions.size();
        for (qsizetype i = 0; i + 2 < positions.size(); i += 3) {
            if (face >= 0 && ids.value(i / 3, -1) != face) continue;
            QVector3D normal;
            if (!hasNormals) {
                const auto &first = positions.at(i);
                normal = QVector3D::crossProduct(positions.at(i + 1) - first, positions.at(i + 2) - first).normalized();
            }
            for (qsizetype k = i; k < i + 3; ++k)
                vertices.append({positions.at(k), hasNormals ? normals.at(k) : normal, color, float(clip), float(material)});
        }
        return vertices;
    }, display.vertices.size() / 3});
    auto &mesh = frame.geometry[size_t(pass)].last();
    mesh.model = model;
    if (face < 0) mesh.indexed = ForgeCad::GpuFaceView::from(display.vertices, display.normals);
}

void addEdges(ViewportFrame &frame, const QVector<QVector3D> &edge, Pass pass, const QVector4D &color, bool clip) {
    for (qsizetype j = 1; j < edge.size(); ++j)
        frame.line(pass, edge.at(j - 1), edge.at(j), color, clip);
}

void addPolylines(ViewportFrame &frame, const QVector<QVector<QVector3D>> &lines,
                  Pass pass, const QVector4D &color, bool clip,
                  GeometryKey::Source source = GeometryKey::Source::Polylines, int model = -1) {
    if (lines.isEmpty()) return;
    const GeometryKey key{source, {lines.constData(), nullptr, nullptr}, color, clip};
    frame.geometry[size_t(pass)].append({key, [lines, color, clip] {
        qsizetype count = 0;
        for (const auto &line : lines) count += qMax<qsizetype>(0, line.size() - 1) * 2;
        QVector<Vertex> vertices;
        vertices.reserve(count);
        for (const auto &line : lines) {
            for (qsizetype j = 1; j < line.size(); ++j) {
                vertices.append({line.at(j - 1), {}, color, float(clip)});
                vertices.append({line.at(j), {}, color, float(clip)});
            }
        }
        return vertices;
    }});
    frame.geometry[size_t(pass)].last().model=model;
}

void addAnalysisVertices(ViewportFrame &frame, const QVector<ForgeCad::OverlayVertex> &source, Pass pass, bool clip) {
    if (source.isEmpty()) return;
    const GeometryKey key{GeometryKey::Source::Analysis, {source.constData(), nullptr, nullptr}, {}, clip};
    frame.geometry[size_t(pass)].append({key, [source, clip] {
        QVector<Vertex> vertices;
        vertices.reserve(source.size());
        for (const auto &vertex : source)
            vertices.append({vertex.position, {}, vertex.color, float(clip)});
        return vertices;
    }});
}

void addWideEdge(ViewportFrame &frame, const QVector<QVector3D> &points, Pass pass,
                 const QVector4D &color, float halfWidth, bool clip) {
    auto &batch = frame.batches[size_t(pass)];
    const auto worldFromView = frame.view.transposed();
    for (qsizetype i = 1; i < points.size(); ++i) {
        const auto first = points.at(i - 1), last = points.at(i);
        const auto direction = frame.view.mapVector(last - first);
        const auto offset = worldFromView.mapVector(QVector3D(-direction.y(), direction.x(), 0).normalized()) * halfWidth;
        const QVector3D corners[] = {first + offset, first - offset, last + offset, last - offset};
        for (const int index : {0, 1, 2, 1, 3, 2})
            batch.append({corners[index], {}, color, float(clip)});
    }
}
}

ForgeCad::Gui::ViewportFrame CadViewport::buildViewportFrame() {
    ViewportFrame frame;
    frame.view = sceneModelViewMatrix();
    frame.viewProjection = sceneProjectionMatrix() * frame.view;
    frame.faceEdgeWidth = float(faceEdgeWidth_);
#ifdef FORGECAD_HAS_BGFX
    if ((renderMaterialsActive() || property("bgfxPathTraceScene").toBool())
        && dynamic_cast<const ForgeCad::Gui::BgfxViewport *>(bgfxSurface_)) {
        frame.renderCadScene = true;
        frame.renderAssets = renderAssetDraft_.value_or(renderAssets_);
        QHash<quint64, const ModelBody *> materials;
        for (const auto &model : (renderMaterialDraft_.isEmpty() ? modelBodies_ : renderMaterialDraft_))
            materials.insert(model.id, &model);
        const auto linear = [](float channel) {
            return channel <= .04045f ? channel / 12.92f : std::pow((channel + .055f) / 1.055f, 2.4f);
        };
        if (!frame.renderAssets.lights) frame.renderAssets.lights = copyModelLights();
        for (int index = 0; index < extrusions_.size(); ++index) {
            const auto &body = extrusions_[index];
            if (!isBodyVisibleInScene(index) || body.display.vertices.isEmpty()) continue;
            const auto *model = materials.value(body.modelBodyId);
            const RenderMaterial material = model ? model->renderMaterial : RenderMaterial{};
            const QColor color = material.color.isValid() ? material.color
                : !material.texture.image.isEmpty() ? QColor(Qt::white)
                : model && model->meshColor.isValid() ? model->meshColor
                : body.solid ? QColor(64, 166, 230) : QColor(51, 204, 242);
            addFaces(frame, body.display, Pass::Faces, {1, 1, 1, 1}, false, Material::RenderSurface);
            frame.renderMaterials.append({{linear(color.redF()), linear(color.greenF()), linear(color.blueF())},
                float(material.metallic), float(material.roughness), float(material.opacity), float(material.ior), body.solid, material.texture});
        }
        auto &meshes = frame.geometry[size_t(Pass::Faces)];
        qsizetype triangles = 0, displacedBodies = 0;
        for (qsizetype i = 0; i < meshes.size(); ++i) {
            triangles += meshes[i].triangles;
            if (frame.renderMaterials[i].texture.displaces()) ++displacedBodies;
        }
        if (displacedBodies) {
            updateSceneBounds();
            frame.renderTextureProjection = QVector4D((sceneMin_ + sceneMax_) * .5f,
                                                       qMax(.001f, (sceneMax_ - sceneMin_).length() * .5f));
            constexpr qsizetype extraTriangles = 500000;
            constexpr qsizetype maxPathTriangles = 1500000;
            const qsizetype allowance = qBound<qsizetype>(0, maxPathTriangles - triangles, extraTriangles) / displacedBodies;
            for (qsizetype i = 0; i < meshes.size(); ++i) {
                const auto &texture = frame.renderMaterials[i].texture;
                if (!texture.displaces() || meshes[i].triangles == 0) continue;
                ForgeCad::Gui::applyRenderDisplacement(meshes[i], texture, frame.renderTextureProjection, int(allowance));
            }
        }
        return frame;
    }
#endif
    const auto lighting = sceneLighting(frame.view);
    frame.lighting.zebraDirectionFrequency = {std::cos(zebraAngle_), std::sin(zebraAngle_), zebraFrequency_, 0.0f};
    frame.lighting.ambient = lighting.ambient;
    frame.lighting.specularShininess = QVector4D(lighting.specular.toVector3D(), lighting.shininess);
    for (size_t i = 0; i < frame.lighting.positions.size(); ++i) {
        frame.lighting.positions[i] = lighting.positions[i];
        frame.lighting.rectangles[i] = lighting.rectangles[i];
        if (lighting.enabled[i]) frame.lighting.colors[i] = lighting.colors[i];
    }
    if (section_.enabled)
        frame.clipPlane = QVector4D(-section_.normal, QVector3D::dotProduct(section_.normal, section_.point));

    addBackground(frame, size(), background_);
    const std::array<QVector4D, 3> planeColors{{{0.35f, 0.59f, 0.84f, 0.10f},
                                              {0.35f, 0.71f, 0.53f, 0.10f},
                                              {0.82f, 0.50f, 0.38f, 0.10f}}};
    for (int plane = 0; plane < 3; ++plane)
        if (isPlaneShown(plane)) addQuad(frame, planeCorners(plane), planeColors[plane]);

    for (int index = 0; index < extrusions_.size(); ++index) {
        if (!isDatumShown(index)) continue;
        const auto &body = extrusions_.at(index);
        addQuad(frame, datumCorners(body.datumFrame, body.datum.size), {0.72f, 0.52f, 0.98f, 0.12f});
    }
    if (datumPreviewValid_)
        addQuad(frame, datumCorners(datumPreviewFrame_, datumPreviewSize_), {0.98f, 0.66f, 0.28f, 0.18f});
    if (section_.enabled && section_.showPlane)
        addQuad(frame, sectionQuad(), {0.95f, 0.45f, 0.35f, 0.10f});

    if (gridVisible_) {
        const auto &orientation = camera_.orientation_;
        const auto axis = [](const auto &v) { return QVector3D(float(v[0]), float(v[1]), float(v[2])); };
        const auto right = axis(orientation.right);
        const auto toward = axis(orientation.toward);
        const float step = niceCeiling(qMax(0.25f * planeHalf(), 1e-4f));
        const auto below = -0.05f * step * axis(orientation.up);
        const QVector4D color(0.16f, 0.21f, 0.25f, 1.0f);
        for (int i = -10; i <= 10; ++i) {
            const float distance = float(i) * step;
            frame.line(Pass::Guides, below + right * distance - toward * (10.0f * step),
                       below + right * distance + toward * (10.0f * step), color);
            frame.line(Pass::Guides, below + toward * distance - right * (10.0f * step),
                       below + toward * distance + right * (10.0f * step), color);
        }
    }
    if (axesVisible_) {
        const float length = float(axisDisplayLength());
        auto &heads = frame.batches[size_t(axesOnTop_ ? Pass::PickHighlight : Pass::GuideFaces)];
        for (int axis = 0; axis < 3; ++axis) {
            QVector3D direction, side, up;
            direction[axis] = 1.0f;
            side[(axis + 1) % 3] = 1.0f;
            up[(axis + 2) % 3] = 1.0f;
            const auto tip = length * direction, base = 0.91f * tip;
            const auto color = rgba(axisColor(axis));
            frame.line(axesOnTop_ ? Pass::Overlay : Pass::Guides, {}, base, color);
            constexpr int spokes = 24;
            const auto rim = [&](int spoke) {
                const float angle = float(2.0 * M_PI * spoke / spokes);
                return base + (0.032f * length) * (std::cos(angle) * side + std::sin(angle) * up);
            };
            for (int spoke = 0; spoke < spokes; ++spoke) {
                const auto a = rim(spoke), b = rim(spoke + 1);
                for (const auto &point : {tip, a, b, base, b, a}) heads.append({point, {}, color, 0.0f});
            }
        }
    }

    const bool previewing = (!sketchMode_ || sketchViewUnlocked_) && !preview_.key.isEmpty();
    const bool drawingPreview = previewing && (preview_.valid || previewDragVisible_)
        && !(refPicking_ && refPickOwner_ >= 0 && (refPickRoles_ & ForgeCad::DatumRoleFace));
    const bool translucent = sketchMode_ && sketchBodyOpacity_ < 0.999;
    // La profondità seleziona la prima faccia trasparente, ma non deve
    // nascondere i tratti dello schizzo sotto le annotazioni Qt.
    frame.sketchThroughBodies = translucent;
    const bool clip = section_.enabled;
    const Pass edgePass = hiddenEdgesVisible_ ? Pass::Overlay : Pass::Edges;
#ifdef FORGECAD_HAS_BGFX
    const bool bgfxStrokes = dynamic_cast<const ForgeCad::Gui::BgfxViewport *>(bgfxSurface_) != nullptr;
#else
    constexpr bool bgfxStrokes = false;
#endif
    // bgfx disegna i tratti larghi dopo gli schizzi. Fuori dallo schizzo
    // il test di profondità continua a nasconderli dietro le superfici.
    const Pass extractedPass = sketchMode_ || hiddenEdgesVisible_ ? Pass::ExtractedOverlay : Pass::ExtractedEdges;
    const auto addExtractedEdges = [&](const BodyDisplay &display, const QVector4D &color, float width) {
        const float halfWidth = 0.5f * width * float(pickTolerance(1.0));
        for (const auto &polyline : display.edges)
            addWideEdge(frame, polyline, extractedPass, color, halfWidth, clip);
    };
    const auto addSketchEdges = [&](const QVector<QVector<QVector3D>> &edges, const QVector4D &color) {
        for (const auto &polyline : edges)
            addEdges(frame, polyline, Pass::SketchStrokes, color, clip);
    };
    const auto addFaceContours = [&](const BodyDisplay &display, Pass pass, const QVector4D &color, int model = -1) {
        const auto source = display.vertices.isEmpty() ? GeometryKey::Source::Polylines : GeometryKey::Source::FaceEdges;
        if (display.edges.isEmpty()) return;
        addPolylines(frame, display.edges, pass, color, clip, source, model);
        if (source == GeometryKey::Source::FaceEdges)
            frame.geometry[size_t(pass)].last().edgeBias =
                ForgeCad::Gui::meshEdgeBias(display, pickTolerance(1.0), frame.faceEdgeWidth);
    };
    const auto addBody = [&](const BodyDisplay &display, const QColor &faceColor,
                             const QColor &edgeColor, bool showEdges, bool forceFaces = false,
                             Material material = Material::Standard) {
        if (displayMode_ != 0 || forceFaces) {
            const auto color = rgba(faceColor, translucent ? float(sketchBodyOpacity_) : 1.0f);
            if (translucent) addFaces(frame, display, Pass::DepthOnly, color, clip, material);
            addFaces(frame, display, translucent ? Pass::TransparentFaces : Pass::Faces, color, clip, material);
        } else if (!hiddenEdgesVisible_) {
            addFaces(frame, display, Pass::DepthOnly, {}, clip);
        }
        if (showEdges) addFaceContours(display, edgePass, rgba(edgeColor));
    };
    const bool latticePreview = !latticeTrialDisplay_.vertices.isEmpty()
        && latticeTrialSource_ >= 0 && latticeTrialSource_ < extrusions_.size();
    const auto edgeColor = [&](const QColor &mesh) {
        return ForgeCad::Gui::meshEdgeColor(mesh, displayMode_ == 0);
    };
    QHash<quint64, const ModelBody *> modelsById;
    if (historyPosition_ < 0) {
        modelsById.reserve(modelBodies_.size());
        for (auto model = modelBodies_.crbegin(); model != modelBodies_.crend(); ++model)
            modelsById.insert(model->id, &*model);
    }
    const auto frameMeshColor = [&](int index) {
        const auto &body = extrusions_.at(index);
        if (const auto *model = modelsById.value(body.modelBodyId)) {
            if (model->meshColor.isValid()) return model->meshColor;
            if (body.featureId != 0 && model->tipFeatureId == body.featureId)
                return body.solid ? QColor::fromRgbF(0.25, 0.65, 0.90) : QColor::fromRgbF(0.20, 0.80, 0.95);
        }
        // Lo storico e gli operandi di contesto possono mostrare stadi diversi dalla punta.
        return meshColorForFeature(index);
    };
    for (int index = 0; index < extrusions_.size(); ++index) {
        if (!isBodyVisibleInScene(index)) continue;
        if (drawingPreview && preview_.sceneResult && preview_.replaced.contains(index)) continue;
        const auto &body = extrusions_.at(index);
        if (latticePreview) {
            const auto sourceId = extrusions_.at(latticeTrialSource_).modelBodyId;
            if (index == latticeTrialSource_ || (sourceId && sourceId == body.modelBodyId)) continue;
        }
        const SceneSelection object{SceneObjectKind::Extrusion, index, -1};
        const bool selected = selection_ == object || selectedObjects_.contains(object);
        const bool hovered = hover_ == object;
        const bool curve = ForgeCad::isCurveBody(body);
        const auto color = frameMeshColor(index);
        const QColor stroke = selected ? kSelectionColor : hovered ? kHoverColor
            : curve ? QColor(255, 176, 74) : edgeColor(color);
        if (bgfxStrokes && body.feature == BodyFeature::ExtractedCurve) {
            addExtractedEdges(body.display, rgba(stroke), selected || hovered ? 5.0f : 3.5f);
            continue;
        }
        if (bgfxStrokes && body.feature == BodyFeature::SpatialSketch) {
            addSketchEdges(body.display.edges, rgba(stroke));
            continue;
        }
        const bool analyzing = index == shapeAnalysisBody_ && shapeAnalysisMode_ >= 0;
        const bool faceOnly = analyzing && shapeAnalysisFace_ >= 0;
        const bool zebra = analyzing && shapeAnalysisMode_ == 0;
        const bool colorMap = analyzing && !shapeAnalysis_.triangles.isEmpty();
        const bool showEdges = displayMode_ != 1 || selected || hovered || curve;
        const Material material = zebra && !faceOnly ? Material::Zebra : Material::Standard;
        if (clip && section_.caps && body.solid && displayMode_ != 0)
            addFaces(frame, body.display, Pass::SectionMask,
                     rgba(color, translucent ? float(sketchBodyOpacity_) : 1.0f), true, material);
        if (colorMap && !faceOnly) {
            addAnalysisVertices(frame, shapeAnalysis_.triangles, Pass::Faces, clip);
            if (showEdges) addFaceContours(body.display, edgePass, rgba(stroke));
        } else {
            auto &faces=frame.geometry[size_t(displayMode_==0 ? Pass::DepthOnly : Pass::Faces)];
            auto &edges=frame.geometry[size_t(edgePass)];
            const auto beforeFaces=faces.size(),beforeEdges=edges.size();
            const bool instance = assemblyDocument_ && bgfxStrokes && !analyzing && !translucent &&
                                  body.display.instancedBase && body.display.instanceTransforms.size()==1;
            if (instance) {
                const auto &base = *body.display.instancedBase;
                const int model = frame.assemblyModels.size();
                frame.assemblyModels.append(body.display.instanceTransforms.first());
                if (displayMode_ != 0 || !hiddenEdgesVisible_)
                    addFaces(frame,base,displayMode_==0 ? Pass::DepthOnly : Pass::Faces,rgba(color),clip,material,-1,model);
                if (showEdges) addFaceContours(base,edgePass,rgba(stroke),model);
            } else addBody(body.display, color, stroke, showEdges, analyzing, material);
            // Gruppi stabili per intervallo di feature. Se un membro passa in
            // anteprima, le chiavi dei gruppi successivi restano identiche.
            if (!instance && assemblyDocument_ && bgfxStrokes && !sketchMode_ && !analyzing && !curve && extrusions_.size()>=64) {
                if (faces.size()>beforeFaces) {
                    faces.last().assemblyGroup=index/128;
                    faces.last().assemblyVertices=body.display.vertices.size();
                }
                if (edges.size()>beforeEdges && edges.last().key.source==GeometryKey::Source::FaceEdges) {
                    edges.last().assemblyGroup=index/128;
                    qsizetype count=0;
                    for (const auto &line:body.display.edges) count+=6*qMax<qsizetype>(0,line.size()-1);
                    edges.last().assemblyVertices=count;
                }
            }
            if (colorMap)
                addAnalysisVertices(frame, shapeAnalysis_.triangles, Pass::AnalysisFaces, clip);
            else if (zebra && faceOnly)
                addFaces(frame, shapeAnalysisFaceDisplay_, Pass::AnalysisFaces, rgba(color), clip, Material::Zebra);
        }

        if (analyzing || displayMode_ == 0) continue;
        const auto references = referenceFaceColors(index);
        if (!references.empty()) {
            for (const auto &[face, color] : references)
                addFaces(frame, body.display, Pass::HighlightFaces, rgba(color), clip, Material::Highlight, face);
            continue;
        }
        if (translucent) continue;
        const auto highlightColor = rgba(featureHighlightColor_);
        const auto highlightStroke = rgba(featureHighlightColor_.lighter(120));
        if (bodyHighlight_ == index)
            addFaces(frame, body.display, Pass::HighlightFaces, highlightColor, clip, Material::Highlight);
        bool hasFeatureFill = bodyHighlight_ == index;
        for (const auto &highlight : featureHighlights_) {
            if (highlight.body != index) continue;
            addFaces(frame, highlight.display, Pass::HighlightFaces, highlightColor, clip, Material::Highlight);
            addFaceContours(highlight.display, edgePass, highlightStroke);
            hasFeatureFill |= !highlight.display.vertices.isEmpty();
        }
        // La faccia risponde subito al clic mentre il worker risale alla feature.
        if (!hasFeatureFill && !sketchMode_ && !trimPartPickFinished_ && !edgePicking_
            && selectedFace_.body == index && selectedFace_.hit.face >= 0)
            addFaces(frame, body.display, Pass::HighlightFaces, highlightColor, clip,
                     Material::Highlight, selectedFace_.hit.face);
    }
    if (!frame.geometry[size_t(Pass::SectionMask)].isEmpty()) frame.sectionCap(sectionQuad(1.5f));

    if (!trimPartPickDisplays_.isEmpty()) {
        for (int i = 0; i < trimPartPickDisplays_.size(); ++i) {
            if (trimPartFocusBody_ >= 0 && trimPartPickBodies_.at(i) != trimPartFocusBody_) continue;
            const QColor color = i == trimPartHover_ ? kHoverColor
                : trimPartKept_.testBit(i) ? QColor(73, 173, 133) : QColor(196, 99, 80);
            addBody(trimPartPickDisplays_.at(i), color, edgeColor(color), true);
        }
    } else if (drawingPreview) {
        const auto style = previewRenderStyle();
        if (style.zebra)
            frame.lighting.zebraDirectionFrequency = {std::cos(style.zebraAngle), std::sin(style.zebraAngle), style.zebraFrequency, 0.0f};
        const auto &retained = preview_.retainedDisplay;
        if (style.displayMode != 0)
            addFaces(frame, retained, Pass::Faces, rgba(style.retainedColor), clip);
        if (style.displayMode != 1) addFaceContours(retained, Pass::Edges, rgba(edgeColor(style.retainedColor)));

        const Pass facePass = style.xray ? Pass::PreviewXrayFaces
            : style.transparent ? Pass::PreviewFaces : Pass::Faces;
        const Pass linePass = style.xray ? Pass::Overlay : Pass::PreviewEdges;
        int nextModel=frame.assemblyModels.size();
        const bool hasPreviewModels=!previewDragVisible_ && !preview_.assemblyModels.isEmpty();
        if (hasPreviewModels) frame.assemblyModels+=preview_.assemblyModels;
        const auto addPreview = [&](const BodyDisplay &display) {
            const int model=hasPreviewModels ? nextModel++ : -1;
            if (style.displayMode != 0) {
                const QVector4D color(0.95f, 0.66f, 0.28f, style.transparent ? 0.42f : 1.0f);
                if (style.nearestSurface) addFaces(frame, display, Pass::PreviewDepth, color, clip, Material::Standard, -1, model);
                addFaces(frame, display, facePass, color, clip, style.zebra ? Material::Zebra : Material::Standard, -1, model);
            }
            if (style.inspection) return;
            const QVector4D stroke(1.0f, 0.88f, 0.62f, 1.0f);
            if (bgfxStrokes && preview_.definition.feature == BodyFeature::ExtractedCurve)
                addExtractedEdges(display, stroke, 3.5f);
            else if (bgfxStrokes && preview_.definition.feature == BodyFeature::SpatialSketch)
                addSketchEdges(display.edges, stroke);
            else
                addFaceContours(display, linePass, stroke, model);
            if (!display.constructionCurves.isEmpty()) {
                // Il prepass di profondità può coprire i tratti U/V dove la
                // superficie esatta si discosta dai triangoli della mesh.
                const bool onFill = bgfxStrokes && preview_.definition.feature == BodyFeature::FillSurface;
                addPolylines(frame, display.constructionCurves, linePass, {0.30f, 0.95f, 1.0f, 1.0f}, clip,
                             onFill ? GeometryKey::Source::FaceEdges : GeometryKey::Source::Polylines, model);
                if (onFill)
                    frame.geometry[size_t(linePass)].last().edgeBias =
                        ForgeCad::Gui::meshEdgeBias(display, pickTolerance(1.0), frame.faceEdgeWidth);
            }
        };
        addPreview(previewDragVisible_ ? previewDragDisplay_ : preview_.display);
        if (!previewDragVisible_)
            for (const auto &part : preview_.additionalDisplays) addPreview(part);
        if (style.inspection) {
            const Pass pass = previewInspection_.through ? Pass::Overlay : Pass::AnalysisLines;
            auto &segments = frame.geometry[size_t(pass)];
            const auto first = segments.size();
            addAnalysisVertices(frame, previewLines_.grid, pass, clip);
            addAnalysisVertices(frame, previewLines_.lines, pass, clip);
            // Come i bordi esatti, anche le linee possono cadere dietro
            // le corde della mesh. Compensa solo la profondità di disegno.
            if (bgfxStrokes && !previewInspection_.through) {
                for (auto i = first; i < segments.size(); ++i) {
                    segments[i].key.source = GeometryKey::Source::FaceEdges;
                    segments[i].edgeBias = ForgeCad::Gui::meshEdgeBias(preview_.display, pickTolerance(1.), frame.faceEdgeWidth);
                }
            }
        }
    }
    if (latticePreview) {
        const QColor retained = meshColorForFeature(latticeTrialSource_), trial(247, 158, 70);
        addBody(latticeTrialRetained_, retained, edgeColor(retained), displayMode_ != 1, true);
        addBody(latticeTrialDisplay_, trial, edgeColor(trial), displayMode_ != 1, true);
    }
    if (!latticeTrialOutline_.isEmpty()) {
        const auto color = rgba(palette().color(QPalette::Highlight));
        const auto pixelSize = float(pickTolerance(1.0));
        for (qsizetype i = 0; i + 1 < latticeTrialOutline_.size(); i += 2)
            addWideEdge(frame, {latticeTrialOutline_.at(i), latticeTrialOutline_.at(i + 1)},
                        Pass::PickHighlight, color, pixelSize, false);
    }
    if (!exportMeshPreview_.vertices.isEmpty() || !exportMeshPreview_.edges.isEmpty())
        addBody(exportMeshPreview_, QColor(85, 172, 210), QColor(141, 212, 240), true);

    if (edgePicking_) {
        const auto displayFor = [this](int index) -> const BodyDisplay * {
            return index >= 0 && index < extrusions_.size() ? &extrusions_.at(index).display : nullptr;
        };
        const auto *selected = displayFor(edgePickBody_);
        const auto *hovered = displayFor(hoverEdgeBody_);
        const float pixelSize = float(pickTolerance(1.0));
        const auto stroke = [&](const BodyDisplay *body, int edge, Pass pass, const QColor &color, float width) {
            if (body && edge >= 0 && edge < body->edges.size())
                addWideEdge(frame, body->edges.at(edge), pass, rgba(color), 0.5f * width * pixelSize, clip);
        };
        const Pass faceEdgePass = hiddenEdgesVisible_ ? Pass::PickHighlight : Pass::AnalysisBorders;
        for (const int edge : hoverFaceEdges_)
            stroke(hovered, edge, faceEdgePass, featureHighlightColor_, 3.0f);
        // Il picker risolve la visibilità. La conferma resta sopra la base e la patch dell'anteprima.
        if (hoverEdgeBody_ != edgePickBody_ || !pickedEdges_.contains(hoverEdge_))
            stroke(hovered, hoverEdge_, Pass::PickHighlight, featureHighlightColor_, 2.75f);
        for (const int edge : pickedEdges_)
            stroke(selected, edge, Pass::PickHighlight, featureHighlightColor_, 3.25f);
    }
    if (shapeAnalysisMode_ >= 0 && (!sketchMode_ || isBodyDrawn(shapeAnalysisBody_))) {
        const bool through = shapeAnalysisThrough_ && (shapeAnalysisMode_ == 4 || shapeAnalysisMode_ == 5);
        const auto linePass = through ? Pass::Overlay : Pass::AnalysisLines;
        addAnalysisVertices(frame, shapeAnalysis_.grid, linePass, clip);
        addAnalysisVertices(frame, shapeAnalysis_.lines, linePass, clip);
        const float pixelSize = float(pickTolerance(1.0) / devicePixelRatioF());
        for (const auto &border : shapeAnalysis_.borders)
            addWideEdge(frame, border.points, Pass::AnalysisBorders, border.color, 2.0f * pixelSize, clip);
    }

    if (!trimPartPickFinished_ && !edgePicking_ && !sketchMode_ && isBodyVisibleInScene(selectedFace_.body)) {
        const auto &display = extrusions_.at(selectedFace_.body).display;
        for (const int edge : faceDisplayEdges(selectedFace_.body, selectedFace_.hit))
            if (edge >= 0 && edge < display.edges.size())
                addEdges(frame, display.edges.at(edge), edgePass, rgba(kSelectionColor), clip);
    }

    const Pass sketchPass = bgfxStrokes ? Pass::SketchStrokes : sketchMode_ ? Pass::Overlay : Pass::Edges;
    const float marker = float(pickTolerance(4.0));
    const auto addDashed = [&](const QVector<QVector3D> &points, const QVector4D &color,
                               double dash = 7.0, double gap = 5.0) {
        const auto segments = dashedSketchSegments(points, dash, gap);
        for (qsizetype j = 0; j + 1 < segments.size(); j += 2)
            frame.line(sketchPass, segments.at(j), segments.at(j + 1), color);
    };
    const QVector4D normalSketch = bgfxStrokes ? QVector4D(0.20f, 0.84f, 1.0f, 1.0f) : QVector4D(0.52f, 0.82f, 1.0f, 1.0f);
    const QVector4D construction = bgfxStrokes ? QVector4D(0.28f, 0.72f, 0.83f, 1.0f) : QVector4D(0.55f, 0.78f, 0.92f, 1.0f);
    const QVector4D symmetry(0.35f, 0.92f, 0.82f, 1.0f);
    const auto *analysis = sketchMode_ && activeSketchObject() ? &sketchAnalysis() : nullptr;
    const QVector4D defined = bgfxStrokes ? QVector4D(0.46f, 0.96f, 0.76f, 1.0f) : QVector4D(0.94f, 0.96f, 1.0f, 1.0f);
    for (int i = 0; i < sketches_.size(); ++i) {
        if (!isSketchDrawn(i)) continue;
        const auto &sketch = sketches_.at(i);
        const bool active = analysis && i == activeSketch_;
        const auto addMarker = [&](const QPointF &point, const QVector4D &color) {
            for (const QPointF &arm : {QPointF(marker, 0), QPointF(0, marker)})
                frame.line(sketchPass, mapSketchPoint(point - arm, sketch), mapSketchPoint(point + arm, sketch), color);
        };
        for (int j = 0; j < sketch.segments.size(); ++j) {
            if (!isSketchEntityDisplayed(sketch, 0, j)) continue;
            const auto &segment = sketch.segments.at(j);
            const auto &color = sketch.isConstructionSegment(j) ? construction
                : active && analysis->segmentDefined.value(j) ? defined : normalSketch;
            if (pointDistance(segment.first, segment.second) <= ForgeCad::sketchConnectionTolerance())
                addMarker(segment.first, color);
            else {
                const auto a = mapSketchPoint(segment.first, sketch), b = mapSketchPoint(segment.second, sketch);
                if (sketch.symmetryAxes.contains(j)) addDashed({a, b}, symmetry, 11.0, 4.0);
                else if (sketch.isConstructionSegment(j)) addDashed({a, b}, construction);
                else frame.line(sketchPass, a, b, color);
            }
        }
        for (int j = 0; j < sketch.curves.size(); ++j) {
            if (!isSketchEntityDisplayed(sketch, 1, j)) continue;
            const auto &curve = sketch.curves.at(j);
            const auto &color = curve.construction ? construction
                : active && analysis->curveDefined.value(j) ? defined : normalSketch;
            if (curve.tool == DrawingTool::Point && curve.controlPoints.size() == 1) {
                addMarker(curve.controlPoints.first(), color);
                continue;
            }
            if (curve.construction) {
                QVector<QVector3D> points;
                points.reserve(curve.samples.size());
                for (const auto &sample : curve.samples) points.append(mapSketchPoint(sample, sketch));
                addDashed(points, color);
                continue;
            }
            const auto polyline = [&](const QVector<QPointF> &points, const QVector4D &stroke) {
                if (points.size() < 2) return;
                auto previous = mapSketchPoint(points.first(), sketch);
                for (qsizetype i = 1; i < points.size(); ++i) {
                    const auto next = mapSketchPoint(points.at(i), sketch);
                    frame.line(sketchPass, previous, next, stroke);
                    previous = next;
                }
            };
            polyline(curve.samples, color);
            if (sketch.isDivisionPart(1, j) || curve.tool == DrawingTool::Converted
                || curve.tool == DrawingTool::Spline || curve.tool == DrawingTool::Circle || curve.tool == DrawingTool::Arc)
                continue;
            polyline(curve.controlPoints, QVector4D(0.75f, 0.75f, 0.80f, 1.0f));
        }
    }

    ++renderedFrameSerial_;
    return frame;
}

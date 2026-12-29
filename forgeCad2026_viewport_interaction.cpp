#include <QAction>
#include "forgeCad2026_dialogs.h"
#include "cad_assembly_workspace.h"
#include <QNativeGestureEvent>
#include "cad_assembly.h"
#include "cad_assembly_display.h"
#include <QPainter>
#include "forgeCad2026_viewport_internal.h"
#include <QDebug>
#include <QPointingDevice>

namespace {
QPoint renderOrbitDelta(const QKeyEvent &event) {
    if (event.modifiers() & ~Qt::KeypadModifier) return {};
    constexpr int step = 12;
    switch (event.key()) {
    case Qt::Key_Left: case Qt::Key_J: return {-step, 0};
    case Qt::Key_Right: case Qt::Key_L: return {step, 0};
    case Qt::Key_Up: case Qt::Key_I: return {0, -step};
    case Qt::Key_Down: case Qt::Key_K: return {0, step};
    default: return {};
    }
}
} // namespace

void CadViewport::keyPressEvent(QKeyEvent *event) {
    if (assemblyDrag_.index >= 0) {
        if (event->key() == Qt::Key_Escape) cancelAssemblyDrag();
        event->accept();
        return;
    }
    if(spatialUndo_ && event->matches(QKeySequence::Undo)){auto undo=spatialUndo_;undo();return;}
    if(spatialRedo_ && event->matches(QKeySequence::Redo)){auto redo=spatialRedo_;redo();return;}
    if (spatialBridgeDrag_ >= 0 && event->key() == Qt::Key_Escape) {
        dragSpatialBridgeHandle(spatialBridgeDragStart_, true);
        return;
    }
    if(spatialAdd_ && event->key()==Qt::Key_Escape){auto finish=spatialFinish_;if(finish)finish();return;}
    if (planeResizing_ && event->key() == Qt::Key_Escape) { finishPlaneResize(true); return; }
    if (event->key() == panKey_) {
        panKeyHeld_ = true;
        if (!panning_) setCursor(Qt::OpenHandCursor);
        return;
    }
    if (refPicking_ && event->key() == Qt::Key_Escape) {
        cancelReferencePick();
        if (refPickFinished_) {
            const auto finished = refPickFinished_;
            finished(false, {});
        }
        return;
    }
    if (edgePicking_) {
        if (event->key() == Qt::Key_Escape) {
            if (edgePickPanelCancel_) {
                edgePickPanelCancel_();
                return;
            }
            cancelEdgePick();
            return;
        }
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            if (edgePickPanelAccept_) {
                edgePickPanelAccept_();
                return;
            }
            finishEdgePick();
            return;
        }
    }
    if (renderMaterialsActive()) {
        const QPoint delta = renderOrbitDelta(*event);
        if (!delta.isNull()) {
            stopWheelZoom();
            updateSceneBounds();
            camera_.orbitPivot_ = (sceneMin_ + sceneMax_) * 0.5f;
            camera_.orbitPivotValid_ = true;
            camera_.autoFit_ = false;
            orbitView(delta);
            camera_.orbitPivotValid_ = false;
            update();
            event->accept();
            return;
        }
    }
    if ((interactionLocked_ || documentReadOnly_)) {
        if (event->key() == Qt::Key_Plus || event->key() == Qt::Key_Equal) zoomIn();
        else if (event->key() == Qt::Key_Minus) zoomOut();
        else if (event->key() == Qt::Key_0) resetZoom();
        else if (event->key() >= Qt::Key_1 && event->key() <= Qt::Key_6) setViewPreset(event->key() - Qt::Key_1);
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Escape && sketchMode_ && !sketchViewUnlocked_ && preview_.key.isEmpty())
        clearBuildDiagnostic();
    if (event->key() == Qt::Key_Escape && dimensionPlacing_ >= 0) {
        dimensionPlacing_ = -1;  // la quota resta dove e'
        documentChanged();
        return;
    }
    if (sketchMode_ && sketchViewUnlocked_ && event->key() == Qt::Key_Escape) return;  // la finestra della funzione e' aperta
    if (sketchMode_ && drawingTool_ == DrawingTool::Dimension && event->modifiers() == Qt::NoModifier) {
        switch (event->key()) {
        case Qt::Key_A: setDimensionOrientation(0); return;
        case Qt::Key_O: setDimensionOrientation(1); return;
        case Qt::Key_H: setDimensionOrientation(2); return;
        case Qt::Key_V: setDimensionOrientation(3); return;
        case Qt::Key_Escape:
            // Prima si tolgono le entita' scelte, poi si torna alla selezione.
            if (!selectedPoints_.isEmpty() || !sketchSelections_.isEmpty()) {
                selectedPoints_.clear();
                sketchSelections_.clear();
                dimensionPreviewValid_ = false;
                selectionChanged();
                update();
                return;
            }
            break;
        default: break;
        }
    }
    if (event->key() == Qt::Key_Escape && sketchMode_ && blendFirst_ >= 0) {
        blendFirst_ = -1;
        update();
        return;
    }
    if (event->key() == Qt::Key_Escape && sketchMode_) {
        // Prima annulla quello che si sta disegnando, poi torna alla
        // selezione, infine esce dallo schizzo.
        if (hasPendingPoint_ || !curveControlPoints_.isEmpty()) {
            hasPendingPoint_ = false;
            curveControlPoints_.clear();
            update();
        } else if (drawingTool_ != DrawingTool::Select) {
            setDrawingTool(DrawingTool::Select);
        } else if (!selectedConstraints_.isEmpty() || !selectedPoints_.isEmpty() || !sketchSelections_.isEmpty() || !sketchRegions_.isEmpty()) {
            clearSketchRegions();
            selectedConstraints_.clear();
            selectedPoints_.clear();
            sketchSelections_.clear();
            selectionChanged();
            update();
        } else {
            endSketchMode();
        }
        return;
    }
    if (event->key() == Qt::Key_Plus || event->key() == Qt::Key_Equal) {
        zoomIn();
        return;
    }
    if (event->key() == Qt::Key_Minus) {
        zoomOut();
        return;
    }
    if (event->key() == Qt::Key_0) {
        resetZoom();
        return;
    }
    if (sketchMode_) {
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            finalizeCurve();
            return;
        }
        QWidget::keyPressEvent(event);
        return;
    }
    switch (event->key()) {
    case Qt::Key_1: setViewPreset(0); break;
    case Qt::Key_2: setViewPreset(1); break;
    case Qt::Key_3: setViewPreset(2); break;
    case Qt::Key_4: setViewPreset(3); break;
    case Qt::Key_5: setViewPreset(4); break;
    case Qt::Key_6: setViewPreset(5); break;
    default: QWidget::keyPressEvent(event); break;
    }
}

void CadViewport::mousePressEvent(QMouseEvent *event) {
    if (assemblyDrag_.index >= 0) return;
    stopWheelZoom();
    camera_.orbitPivotValid_ = false;
    lastMousePosition_ = event->position().toPoint();
    if (event->button() == Qt::MiddleButton || (event->button() == Qt::LeftButton && panKeyHeld_)) {
        panning_ = true;
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (assemblyBatch_ && event->button()==Qt::LeftButton) return;
    if (event->button()==Qt::LeftButton && sectionHandlesAvailable()) {
        const auto handle=sectionHandleAt(lastMousePosition_,&sectionGizmo_);
        if (handle!=SectionHandle::None) {
            sectionDrag_=sectionHover_=handle;
            sectionPress_=lastMousePosition_;
            if (sectionRotationDragging()) sectionPivot_=sectionGizmo_.pivot;
            else showStatus(QStringLiteral("Tieni premuto Shift per agganciare la geometria."));
            setCursor(sectionRotationDragging() ? Qt::CrossCursor : Qt::SizeAllCursor);
            update();
            return;
        }
    }
    if (event->button()==Qt::LeftButton && assemblyGizmoEnabled_ && assemblyDocument_ && !refPicking_
        && !edgePicking_ && !sketchMode_ && !interactionLocked_ && !documentReadOnly_
        && event->modifiers()==Qt::ControlModifier && !releasingSelection_) {
        if (auto *quick=findChild<QAction *>("assemblyQuickMates")) quick->trigger();
    }
    if (!sectionHandlesAvailable() && !refPicking_ && event->button()==Qt::LeftButton && (assemblyDragMode_ || assemblyGizmoEnabled_)) {
        const int handle=assemblyHandleAt(event->position());
        if ((handle>=0 || assemblyDragMode_) &&
            beginAssemblyDrag(lastMousePosition_,handle>=3 || (handle<0 && (event->modifiers() & Qt::ShiftModifier)),handle)) return;
    }
    if (event->button() == Qt::LeftButton && parameterDimensionPicked_ && !sketchMode_
        && !refPicking_ && !edgePicking_ && event->modifiers() == Qt::NoModifier) {
        const int dimension = parameterDimensionAt(event->position());
        if (dimension >= 0) {
            const auto picked = parameterDimensionPicked_;
            const auto reference = parameterDimensions_.at(dimension);
            picked(reference);
            event->accept();
            return;
        }
    }
    if (event->button() == Qt::LeftButton && beginSpatialBridgeDrag(event->position())) {
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton && beginFilletRadiusDrag(event->position())) {
        event->accept(); return;
    }
    if (event->button() == Qt::LeftButton && featureHandleAt(event->position())) {
        featureHandleDragging_ = true;
        featureHandleDragValue_ = featureHandleValue();
        featureHandleLastMouse_ = event->position();
        featureHandleMouseAngleValid_ = false;
        dragFeatureHandle(event->position());
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    if(spatialAdd_) {
        if(event->button()==Qt::LeftButton){spatialPressed_=true;spatialDragged_=false;spatialPress_=lastMousePosition_;}
        event->accept();return;
    }
    if ((interactionLocked_ || documentReadOnly_) && !refPicking_ && !edgePicking_ && !trimPartPickFinished_
        && !sketchPickCallback_ && !sketchEntityPickCallback_ && !sketchEditSelectionCallback_) {
        if (event->button() == Qt::LeftButton && !releasingSelection_) {
            selectionPress_ = lastMousePosition_;
            selectionPending_ = true;
            selectionDragged_ = false;
        }
        event->accept();
        return;
    }
    // Nello schizzo il tasto destro trascinato ruota la vista (un clic resta il menu / la chiusura della spline).
    if (sketchMode_ && event->button() == Qt::RightButton) {
        rightPressPosition_ = lastMousePosition_;
        rightDragged_ = false;
        contextPending_ = false;
        return;
    }
    if (!sketchMode_ && !edgePicking_ && !refPicking_ && !trimPartPickFinished_ && event->button() == Qt::LeftButton
        && event->modifiers() == Qt::NoModifier) {
        TopologyLabelItem item;
        if (pickTopologyLabel(lastMousePosition_, item)) {
            const bool alreadyHighlighted = topologyHighlightBody_ == item.body
                && (item.edge ? topologyHighlightEdge_ == item.subshape : topologyHighlightFace_ == item.subshape);
            topologyHighlightBody_ = alreadyHighlighted ? -1 : item.body;
            topologyHighlightEdge_ = !alreadyHighlighted && item.edge ? item.subshape : -1;
            topologyHighlightFace_ = !alreadyHighlighted && !item.edge ? item.subshape : -1;
            showStatus(alreadyHighlighted
                ? QStringLiteral("Evidenziazione topologica rimossa")
                : QStringLiteral("%1 evidenziato").arg(QString(item.text).replace(QChar(u'\n'), QStringLiteral(" — "))));
            update();
            return;
        }
    }
    if (!(interactionLocked_ || documentReadOnly_) && !trimPartPickFinished_ && event->button() == Qt::LeftButton && beginPlaneResize(lastMousePosition_)) return;
    if (refPicking_ && bodyBoxPickFinished_ && event->button() == Qt::LeftButton
        && (!sketchMode_ || sketchViewUnlocked_)) {
        armBoxSelection(lastMousePosition_, true);
        event->accept();
        return;
    }
    if (!releasingSelection_ && event->button() == Qt::LeftButton
        && (!sketchMode_ || (sketchViewUnlocked_ && refPicking_))
        && (edgePicking_ || refPicking_ || sketchMode_ || !(event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier)))) {
        selectionPress_ = lastMousePosition_;
        selectionPending_ = true;
        selectionDragged_ = false;
        return;
    }
    if ((!sketchMode_ || sketchViewUnlocked_) && refPicking_ && event->button() == Qt::LeftButton) {
        // Riferimento di un piano di costruzione; lontano da tutto il trascinamento ruota la vista.
        GeometryRef ref;
        if (pickReference(lastMousePosition_, ref, nullptr, nullptr, &pickedThreadCenter_)) {
            cancelReferencePick();
            if (refPickFinished_) {
                const auto finished = refPickFinished_;  // il callback puo' sostituirsi (o togliersi) mentre gira
                finished(true, ref);
            }
        }
        return;
    }
    if (!sketchMode_ && edgePicking_ && event->button() == Qt::LeftButton) {
        // Scelta degli spigoli per raccordo/smusso: il clic li accende o li spegne.
        // Clic su una faccia: tutti i suoi bordi (o nessuno, se c'erano gia' tutti).
        int edgeBody = -1;
        const int edge = pickEdge(lastMousePosition_, &edgeBody);
        if (edge < 0 && edgeBody >= 0) return; // giunzione liscia, niente selezione della faccia
        FaceHit face;
        const int faceBody = edge >= 0 ? -1 : edgePickFaceBody(lastMousePosition_);
        if (edgePickHelix_) {
            // Base dell'elica: il primo clic decide (spigolo o faccia).
            int body = -1, source = 0;
            EdgePoint point;
            if (edge >= 0) {
                const QVector<QVector3D> &polyline = extrusions_.at(edgeBody).display.edges.at(edge);
                const QVector3D p = polyline.size() >= 3 ? polyline.at(polyline.size() / 2) : 0.5f * (polyline.first() + polyline.last());
                body = edgeBody, source = 1;
                const int edgeId = extrusions_.at(edgeBody).display.edgeIds.value(edge, -1);
                point = edgeId >= 0 && extrusions_.at(edgeBody).forgeBody
                    ? ForgeCad::edgeReference(*extrusions_.at(edgeBody).forgeBody, ForgeCad::Kernel::EdgeId(edgeId),
                                              ForgeCad::Kernel::Vec3(p.x(), p.y(), p.z()))
                    : EdgePoint{p.x(), p.y(), p.z()};
            } else if (pickBodyFace(faceBody, lastMousePosition_, face)) {
                QVector3D origin, direction;
                viewRay(lastMousePosition_, origin, direction);
                const QVector3D p = origin + direction.normalized() * float(face.distance);
                body = faceBody, source = 2, point = {p.x(), p.y(), p.z()};
                // Il punto esatto lungo il raggio (in double).
                const double length = double(direction.length());
                point = {double(origin.x()) + double(direction.x()) / length * face.distance, double(origin.y()) + double(direction.y()) / length * face.distance,
                         double(origin.z()) + double(direction.z()) / length * face.distance};
                if (face.face >= 0 && extrusions_.at(faceBody).forgeBody)
                    point = ForgeCad::faceReference(*extrusions_.at(faceBody).forgeBody, ForgeCad::Kernel::FaceId(face.face),
                                                    ForgeCad::Kernel::Vec3(point.x, point.y, point.z));
            }
            if (body < 0) return;
            cancelEdgePick();
            if (helixPickFinished_) helixPickFinished_(body, source, point);
            return;
        }
        if (edge >= 0) {
            // Il primo spigolo sceglie il corpo.
            if (edgeBody != edgePickBody_) {
                edgePickBody_ = edgeBody;
                pickedEdges_.clear();
                pickedFaces_.clear();
            }
            if (pickedEdges_.contains(edge)) pickedEdges_.removeAll(edge);
            else pickedEdges_.append(edge);
        } else if (pickBodyFace(faceBody, lastMousePosition_, face)) {
            if (faceBody != edgePickBody_) {
                edgePickBody_ = faceBody;
                pickedEdges_.clear();
                pickedFaces_.clear();
            }
            const QVector<int> border = edgePickFaceEdges(edgePickBody_, face);
            bool all = !border.isEmpty();
            for (int index : border) all = all && pickedEdges_.contains(index);
            for (int index : border) {
                pickedEdges_.removeAll(index);
                if (!all) pickedEdges_.append(index);
            }
            for (int k = int(pickedFaces_.size()) - 1; k >= 0; --k)
                if (pickedFaces_.at(k).face == face.face) pickedFaces_.removeAt(k);
            if (!all && !border.isEmpty() && face.face >= 0 && !edgePickExtend_) {
                // La faccia stessa, per il punto esatto lungo il raggio.
                QVector3D origin, direction;
                viewRay(lastMousePosition_, origin, direction);
                const double length = double(direction.length());
                const ForgeCad::Kernel::Vec3 point(double(origin.x()) + double(direction.x()) / length * face.distance,
                                                   double(origin.y()) + double(direction.y()) / length * face.distance,
                                                   double(origin.z()) + double(direction.z()) / length * face.distance);
                pickedFaces_.append({face.face, faceBoundaryReference(edgePickBody_, face.face, point), border});
            }
        }
        edgePicked();
        return;
    }
    if (!sketchMode_ && event->button() == Qt::LeftButton && trimPartPickFinished_) {
        // Il clic usa le regioni, anche senza un precedente mouseMove e
        // quando il corpo originale e' nascosto dall'anteprima.
        if (event->modifiers() == Qt::NoModifier) {
            EdgePoint point;
            const int nearest = trimPartAt(lastMousePosition_, &point);
            if (nearest >= 0) {
                const auto finished = trimPartPickFinished_;
                finished(trimPartPickSides_.at(nearest), trimPartPickIndices_.at(nearest), point);
            }
        }
        // Nessuna regione disponibile: non ricadere nella selezione scena.
        return;
    }
    if (!sketchMode_ && event->button() == Qt::LeftButton) {
        // Maiusc o Ctrl: riquadro trascinando, oppure un clic che aggiunge o toglie l'oggetto.
        if (event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier)) {
            armBoxSelection(lastMousePosition_, true);
            return;
        }
        selectedObjects_.clear();
        selection_ = pickSceneObject(lastMousePosition_);
        if (selection_.kind == SceneObjectKind::Plane) selectedPlane_ = selection_.index;
        // Sul corpo si seleziona anche la faccia colpita (bordi evidenziati).
        selectedFace_ = {};
        selectedFeature_ = selection_.kind == SceneObjectKind::Extrusion ? selection_.index : -1;
        if (selection_.kind == SceneObjectKind::Extrusion && pickBodyFace(selection_.index, lastMousePosition_, selectedFace_.hit)) {
            selectedFace_.body = selection_.index;
            rememberAssemblyPivot(selection_.index,lastMousePosition_,selectedFace_.hit);
            // La parte cliccata seleziona la funzione che l'ha creata (nell'albero e per il menu).
            selectedFeature_ = faceOwnerFeature(selection_.index, lastMousePosition_, selectedFace_.hit);
            QStringList edgeIds;
            for (const EdgePoint &edge : selectedFace_.hit.edges)
                if (edge.subshape >= 0) edgeIds.append(QStringLiteral("E%1").arg(edge.subshape));
            showStatus(QStringLiteral("%1: B%2:F%3%4 (%5), creata da %6")
                           .arg(extrusions_.at(selection_.index).name)
                           .arg(selection_.index)
                           .arg(selectedFace_.hit.face)
                           .arg(selectedFace_.hit.planar ? QStringLiteral(" piana") : QString())
                           .arg(edgeIds.isEmpty() ? QStringLiteral("nessun bordo") : edgeIds.join(QStringLiteral(", ")))
                           .arg(extrusions_.at(selectedFeature_).name));
        }
        // La faccia cliccata seleziona la sua feature (anche nell'albero) e se ne
        // colorano le facce; il corpo intero si colora solo dalla storyboard.
        if (selectedFeature_ >= 0 && selectedFace_.body >= 0) setFeatureHighlights({selectedFeature_});
        else clearFeatureHighlights();
        showSelectionBuildFailure();
        if (selectionCallback_)
            selectionCallback_(selectedFeature_ >= 0 ? SceneSelection{SceneObjectKind::Extrusion, selectedFeature_, -1} : selection_);
        if (sketchPickCallback_ && selection_.kind == SceneObjectKind::Sketch) sketchPickCallback_(selection_.index);
        if (sketchEntityPickCallback_ && selection_.kind == SceneObjectKind::Sketch) {
            int sketch = -1, kind = -1, entity = -1;
            if (pickVisibleSketchEntity(lastMousePosition_, sketch, kind, entity)) sketchEntityPickCallback_(sketch, kind, entity);
        }
        update();
        return;
    }
    if (sketchMode_ && event->button() == Qt::LeftButton) {
        // Vista sbloccata (estrusione o rivoluzione in corso): il trascinamento ruota la vista.
        if (sketchViewUnlocked_) return;
        const QPointF rawPoint = screenToSketchPoint(lastMousePosition_);
        if (dimensionPlacing_ >= 0) {
            dimensionPlacing_ = -1;
            documentChanged();
            return;
        }
        if (drawingTool_ == DrawingTool::Dimension) {
            if (selectSketchReferenceAt(lastMousePosition_, event->modifiers() & Qt::ControlModifier, true)) return;
            int kind = -1, index = -1;
            ConstraintRef ref;
            if (!dimensionRefAt(rawPoint, ref) && pickSketchReferencePlaneAxis(lastMousePosition_, kind, index)) {
                selectSketchReference(kind, index);
                return;
            }
            dimensionToolClick(rawPoint);
            return;
        }
        if (drawingTool_ == DrawingTool::ConvertEdges) {
            const QString error = convertReferenceAt(lastMousePosition_);
            showStatus(error.isEmpty() ? QStringLiteral("Riferimento aggiunto allo schizzo.") : error);
            return;
        }
        if (isEditTool()) {
            applyEditTool(rawPoint);
            return;
        }
        if (drawingTool_ == DrawingTool::Select) {
            if (sketchEditSelectionCallback_) {
                // Dividi opera su una sola entità locale. Offset può aggiungere
                // più entità e riferimenti esterni provvisori.
                if (!sketchOffsetOriginal_) {
                    selectSketchElement(rawPoint, false);
                    return;
                }
                const auto hit = findSketchElement(rawPoint);
                if (hit.kind >= 0) selectSketchElement(rawPoint, true);
                else if(!selectOffsetReferenceAt(lastMousePosition_))
                    armBoxSelection(lastMousePosition_, event->modifiers() & Qt::ShiftModifier);
                return;
            }
            // Come al passaggio del mouse, le punte delle maniglie e gli altri
            // punti modificabili precedono anche il corpo sotto lo schizzo.
            QPointF endpoint;
            int editCurve = -1, editControl = -1;
            EditablePointKind editKind = EditablePointKind::Control;
            const bool onEndpoint = segmentEndpointAt(rawPoint, endpoint);
            const bool onEditablePoint = onEndpoint || findCurveEditPoint(rawPoint, editCurve, editControl, editKind);
            // Dentro un'area racchiusa il clic sceglie l'area: della geometria
            // esterna restano proponibili i bordi, non l'interno delle facce.
            const bool control = event->modifiers() & Qt::ControlModifier;
            sketchAreaPress_ = onEditablePoint || control || findSketchElement(rawPoint).kind >= 0 ? -1 : sketchAreaAtPointer(lastMousePosition_);
            if (!onEditablePoint
                && selectSketchReferenceAt(lastMousePosition_, control, false, sketchAreaPress_ < 0)) {
                sketchAreaPress_ = -1;
                return;
            }
            // Ctrl indica in modo esplicito la scelta di un punto per i
            // vincoli. Deve vincere sulle etichette delle quote che
            // possono coprire il centro di cerchi e poligoni.
            if ((event->modifiers() & Qt::ControlModifier) && selectPointWithControl(rawPoint)) return;
            // Un clic sul simbolo di un vincolo lo seleziona (Maiusc aggiunge o toglie).
            const int glyph = onEditablePoint ? -1 : constraintAt(lastMousePosition_);
            if (glyph >= 0) {
                // Una quota si sposta trascinandola.
                if (ForgeCad::isDimension(sketches_.at(activeSketch_).geometricConstraints.at(glyph).type)) {
                    dimensionDrag_ = glyph;
                    dragSnapshot_ = documentState();
                    dragRecorded_ = false;
                }
                if (event->modifiers() & Qt::ShiftModifier) {
                    if (selectedConstraints_.contains(glyph)) selectedConstraints_.removeAll(glyph);
                    else selectedConstraints_.append(glyph);
                } else {
                    selectedConstraints_ = {glyph};
                    sketchSelections_.clear();
                    selectedPoints_.clear();
                }
                selectionChanged();
                update();
                return;
            }
            int referenceKind = -1, referenceIndex = -1;
            if (!onEditablePoint && findSketchElement(rawPoint).kind < 0
                && pickSketchReferencePlaneAxis(lastMousePosition_, referenceKind, referenceIndex)) {
                selectSketchReference(referenceKind, referenceIndex);
                return;
            }
            // Selezione: Ctrl+clic su punti ed elementi come prima, il
            // trascinamento muove i punti delle curve, il clic seleziona
            // (Maiusc aggiunge o toglie).
            // Un estremo di segmento (anche comune a piu' entita') si
            // trascina con tutti i punti coincidenti; l'interno di un
            // segmento lo seleziona e, trascinando, lo sposta.
            if (event->modifiers() & Qt::ControlModifier) {
                selectSketchElement(rawPoint, true);
                if (findSketchElement(rawPoint).kind < 0 && (sketchAreaPress_ = sketchAreaAtPointer(lastMousePosition_)) >= 0)
                    armBoxSelection(lastMousePosition_, true);
            } else if (onEndpoint) {
                pointDragPosition_ = endpoint;
                pointDragActive_ = true;
                dragSnapshot_ = documentState();
                dragRecorded_ = false;
            } else if (onEditablePoint) {
                draggingCurveIndex_ = editCurve;
                draggingControlIndex_ = editControl;
                draggingPointKind_ = editKind;
                draggingControlPoint_ = true;
                dragSnapshot_ = documentState();
                dragRecorded_ = false;
            } else {
                selectSketchElement(rawPoint, event->modifiers() & Qt::ShiftModifier);
                if (!(event->modifiers() & Qt::ShiftModifier)) sketchRegions_.clear();
                const SketchElementSelection hit = findSketchElement(rawPoint);
                // Dal vuoto il trascinamento e' un riquadro di selezione.
                if (hit.kind < 0) armBoxSelection(lastMousePosition_, event->modifiers() & Qt::ShiftModifier);
                if(hit.kind==1 && !isLinkedSketchEntity(sketches_[activeSketch_], 1, hit.index)
                    && sketches_[activeSketch_].curves[hit.index].tool==DrawingTool::Circle){
                    const auto &circle=sketches_[activeSketch_].curves[hit.index];
                    circleRadiusDrag_=hit.index;circleInitialRadius_=pointDistance(circle.controlPoints[0],circle.controlPoints[1]);circlePointerRadius_=pointDistance(rawPoint,circle.controlPoints[0]);dragSnapshot_=documentState();dragRecorded_=false;
                }
                if (hit.kind == 0) {
                    bodyDragSegment_ = hit.index;
                    bodyDragLast_ = rawPoint;
                    bodyDragMoved_ = false;
                    dragSnapshot_ = documentState();
                    dragRecorded_ = false;
                }
            }
            return;
        }
        if (event->modifiers() & Qt::ControlModifier) {
            if (!selectPointWithControl(rawPoint)) selectSketchElement(rawPoint, true);
            return;
        }
        if ((event->modifiers() & Qt::ShiftModifier)
            && (drawingTool_ == DrawingTool::Spline || drawingTool_ == DrawingTool::Nurbs)) {
            addControlPointToCurve(rawPoint);
            return;
        }
        // Con gli strumenti di disegno il clic crea sempre (anche su un
        // punto di un'altra entita', per esempio il centro di un cerchio
        // nell'origine): i punti si trascinano con lo strumento Selezione.
        // Clic su un segmento: lo seleziona, a meno che si stia disegnando
        // (punto in sospeso) o che il punto si agganci a un estremo o a un
        // punto medio (da li' parte il segmento nuovo, collegato).
        if(drawingTool_==DrawingTool::Point) {
            curveControlPoints_={snapPoint(rawPoint)};finalizePrimitive();return;
        }
        const SketchElementSelection hit = findSketchElement(rawPoint);
        if (hit.kind >= 0 && !hasPendingPoint_ && curveControlPoints_.isEmpty()) {
            snapPoint(rawPoint);
            const bool pointSnap = lastSnapKind_ == SnapKind::Intersection || lastSnapKind_ == SnapKind::Endpoint || lastSnapKind_ == SnapKind::Midpoint
                || lastSnapKind_ == SnapKind::Nearest;
            if (!pointSnap) {
                selectSketchElement(rawPoint, false);
                return;
            }
        }
        if(drawingTool_==DrawingTool::Slot) {
            const auto point=snapPoint(rawPoint);
            if(curveControlPoints_.size()==1 && pointDistance(point,curveControlPoints_[0])<=ForgeCad::sketchConnectionTolerance()) {
                showStatus(QStringLiteral("Asola: scegli un secondo centro distinto dal primo"));return;
            }
            curveControlPoints_.append(point);hasPendingPoint_=true;
            if(curveControlPoints_.size()==3)finalizeSlot();
            update();return;
        }
        if (drawingTool_ == DrawingTool::Rectangle || drawingTool_ == DrawingTool::CenterRectangle) {
            QPointF point = snapPoint(rawPoint);
            if (!curveControlPoints_.isEmpty()) point = rectangleCorner(curveControlPoints_.first(), point);
            curveControlPoints_.append(point);
            hasPendingPoint_ = true;
            if (curveControlPoints_.size() >= 2) finalizeRectangle();
            update();
            return;
        }
        if (drawingTool_ == DrawingTool::ThreePointCircle || drawingTool_ == DrawingTool::ThreePointArc || drawingTool_ == DrawingTool::TangentArc) {
            const QPointF point = snapPoint(rawPoint);
            if (drawingTool_ == DrawingTool::TangentArc && curveControlPoints_.isEmpty()) {
                tangentStarts_ = tangentStartsAt(point);
                if (tangentStarts_.isEmpty()) {
                    showStatus(QStringLiteral("Arco tangente: clic sull'estremo di un segmento o di un arco"));
                    return;
                }
            }
            if (!curveControlPoints_.isEmpty()
                && pointDistance(point, curveControlPoints_.last()) <= ForgeCad::sketchConnectionTolerance()) return;
            curveControlPoints_.append(point);
            hasPendingPoint_ = true;
            const int requiredPoints = drawingTool_ == DrawingTool::TangentArc ? 2 : 3;
            if (curveControlPoints_.size() >= requiredPoints) {
                if (drawingTool_==DrawingTool::ThreePointCircle) finalizeThreePointCircle();
                else finalizeDrawnArc();
            }
            update();
            return;
        }
        if (drawingTool_ == DrawingTool::EllipseExtremes) {
            const QPointF point = snapPoint(rawPoint);
            if (curveControlPoints_.size() == 1
                && pointDistance(point, curveControlPoints_.first()) <= ForgeCad::sketchConnectionTolerance()) {
                showStatus(QStringLiteral("Ellisse per estremi: i due estremi del primo asse devono essere distinti"));
                return;
            }
            curveControlPoints_.append(point);
            hasPendingPoint_ = true;
            if (curveControlPoints_.size() >= 3) finalizePrimitive();
            if (curveControlPoints_.isEmpty()) showStatus(QStringLiteral("Ellisse per estremi: scegli il primo estremo del primo asse; Esc per terminare"));
            else if (curveControlPoints_.size() == 1) showStatus(QStringLiteral("Ellisse per estremi: scegli l'estremo opposto del primo asse"));
            else if (curveControlPoints_.size() == 2) showStatus(QStringLiteral("Ellisse per estremi: scegli un estremo del secondo asse fuori dal primo asse"));
            update();
            return;
        }
        if (drawingTool_ == DrawingTool::Circle || drawingTool_ == DrawingTool::Arc
            || drawingTool_ == DrawingTool::Polygon || drawingTool_ == DrawingTool::Ellipse) {
            curveControlPoints_.append(snapPoint(rawPoint));
            hasPendingPoint_ = true;
            const int requiredPoints = drawingTool_ == DrawingTool::Arc || drawingTool_ == DrawingTool::Ellipse ? 3 : 2;
            if (curveControlPoints_.size() >= requiredPoints) finalizePrimitive();
            update();
            return;
        }
        if (drawingTool_ == DrawingTool::Spline || drawingTool_ == DrawingTool::Nurbs) {
            curveControlPoints_.append(snapPoint(rawPoint, false));
            hasPendingPoint_ = true;
            update();
            return;
        }
        const LineInference inference = inferLinePoint(rawPoint);
        currentInference_ = inference;
        if (!hasPendingPoint_) {
            pendingPoint_ = inference.point;
            hasPendingPoint_ = true;
            startReference_ = segmentAt(pendingPoint_);
            update();
            return;
        }
        const int appliedConstraint = inference.constraint >= 0 ? inference.constraint : constraintMode_;
        const QPointF constrainedPoint = inference.point;
        if (pointDistance(constrainedPoint, pendingPoint_) <= ForgeCad::sketchConnectionTolerance()) return;
        bool closedOnPoint = false;
        if (activeSketch_ >= 0 && activeSketch_ < sketches_.size()) {
            const SketchObject before = sketches_.at(activeSketch_);
            recordUndo();
            SketchObject &sketch = sketches_[activeSketch_];
            sketch.segments.append(qMakePair(pendingPoint_, constrainedPoint));
            sketch.constraints.append(-1);
            sketch.segmentLengths.append(0.0);
            sketch.segmentAngles.append(-1.0);
            const int created = sketch.segments.size() - 1;
            if (drawingTool_ == DrawingTool::ConstructionLine) sketch.constructionSegments.append(created);
            // Vincoli del disegno (orizzontale, verticale, perpendicolare o parallelo al
            // segmento di riferimento, quote) come oggetti.
            const auto add = [&](ConstraintType type, const ConstraintRef &second = {}) {
                QVector<ConstraintRef> refs{{0, created, -1}};
                if (second.kind >= 0) refs.append(second);
                sketch.geometricConstraints.append(ForgeCad::makeConstraint(sketch, type, refs));
            };
            if (appliedConstraint == 1) add(ConstraintType::Horizontal);
            else if (appliedConstraint == 2) add(ConstraintType::Vertical);
            else if (appliedConstraint == 3 || appliedConstraint == 4) {
                int reference = inference.reference;
                if (reference <= -2) {
                    const int cachedSegment = -2-reference;
                    const auto &cache = sketchReferenceCache();
                    for (const auto &link : cache.linkedReferences) if (link)
                        for (int k = 0; k < link->entities.size(); ++k) if (link->entities[k] == ConstraintRef{0,cachedSegment,-1}) {
                            QVector<ForgeCad::SketchEntity> entities;
                            if (ForgeCad::appendLinkedSketchReference(sketch,link->source,sketches_,extrusions_,link->contact,
                                link->construction,link->halfLength,&entities).isEmpty() && k < entities.size()) reference = entities[k].index;
                        }
                }
                if (reference >= 0 && reference != created)
                    add(appliedConstraint == 3 ? ConstraintType::Perpendicular : ConstraintType::Parallel, {0, reference, -1});
            }
            if (lineLength_ > 0.0) add(ConstraintType::Distance);
            if (lineAngle_ >= 0.0 && appliedConstraint != 1 && appliedConstraint != 2) add(ConstraintType::Angle, {2, 1, -1});
            const int count = sketch.geometricConstraints.size();
            recordCoincidences(sketch, created);
            // Il secondo estremo e' finito su un punto di un'altra entita' (ora coincidenti)?
            for (int k = count; k < sketch.geometricConstraints.size(); ++k)
                closedOnPoint = closedOnPoint || (sketch.geometricConstraints.at(k).type == ConstraintType::Coincident
                                                  && sketch.geometricConstraints.at(k).first.point == 1);
            startReference_ = created;  // la polilinea prosegue dal segmento, anche se sono state aggiunte cache esterne
            remapSketchReferences(activeSketch_, {}, {}, {}, &before);
            sketchEdited();
        }
        pendingPoint_ = constrainedPoint;
        if (drawingTool_ == DrawingTool::Line || drawingTool_ == DrawingTool::ConstructionLine) {
            hasPendingPoint_ = false;
            // Linea chiusa su un punto esistente: si esce dalla funzione linea
            // (la polilinea invece prosegue da li').
            if (closedOnPoint) setDrawingTool(DrawingTool::Select);
        }
        update();
        return;
    }
}

void CadViewport::mouseDoubleClickEvent(QMouseEvent *event) {
    if (parameterDimensionPicked_ && parameterDimensionAt(event->position()) >= 0) {
        mousePressEvent(event); return;
    }
    if ((interactionLocked_ || documentReadOnly_)) { event->accept(); return; }
    if (sketchMode_ && sketchViewUnlocked_) return;
    // Fuori dallo schizzo, doppio clic su una parte del modello: si modifica
    // la funzione che l'ha creata (come dall'albero).
    if (!sketchMode_ && event->button() == Qt::LeftButton && editBodyCallback_ && !(interactionLocked_ || documentReadOnly_) && !refPicking_ && !edgePicking_ && !trimPartPickFinished_
        && !sketchPickCallback_ && !sketchEntityPickCallback_ && !sketchEditSelectionCallback_) {
        const SceneSelection hit = pickSceneObject(event->pos());
        if (hit.kind == SceneObjectKind::Sketch) {
            // Doppio clic su uno schizzo: lo si apre (come dall'albero).
            event->accept();
            selectSketch(hit.index);
            return;
        }
        if (hit.kind == SceneObjectKind::Extrusion && !ForgeCad::isDatumBody(extrusions_.at(hit.index))) {
            FaceHit face;
            const int feature = pickBodyFace(hit.index, event->pos(), face) ? faceOwnerFeature(hit.index, event->pos(), face) : hit.index;
            event->accept();
            editBodyCallback_(feature);
            return;
        }
    }
    if (sketchMode_ && (isEditTool() || drawingTool_ == DrawingTool::Dimension)) {
        mousePressEvent(event);  // con gli strumenti di modifica il secondo clic e' un clic
        return;
    }
    if (sketchMode_ && event->button() == Qt::LeftButton && drawingTool_ == DrawingTool::Select) {
        // Doppio clic sul simbolo di una quota: il suo valore.
        const int glyph = constraintAt(event->position().toPoint());
        if (glyph >= 0) {
            editConstraintValue(glyph);
            return;
        }
    }
    if (sketchMode_ && event->button() == Qt::LeftButton) {
        const SketchElementSelection hit = findSketchElement(screenToSketchPoint(event->position().toPoint()));
        if (hit.kind == 0) {
            hasPendingPoint_ = false;
            editSegmentDimension(hit.index);
            return;
        }
        if (hit.kind == 1 && hit.index < sketches_.at(activeSketch_).curves.size()) {
            const DrawingTool tool = sketches_.at(activeSketch_).curves.at(hit.index).tool;
            if (tool == DrawingTool::Circle || tool == DrawingTool::Arc || tool == DrawingTool::Polygon || tool == DrawingTool::Ellipse || tool == DrawingTool::EllipseExtremes) {
                hasPendingPoint_ = false;
                curveControlPoints_.clear();
                const QString error = editCurveDimension(hit.index);
                if (!error.isEmpty()) showStatus(error);
                return;
            }
        }
    }
    QWidget::mouseDoubleClickEvent(event);
}

namespace {
QString sketchMenuLabel(const SketchObject &sketch, const ConstraintRef &ref) {
    if (!ref.isPoint() || ref.kind == 2 || isHandlePoint(ref.point)) return ForgeCad::describeRef(sketch, ref);
    const QString name = ForgeCad::describeRef(sketch, {ref.kind, ref.element, -1});
    if (ref.kind == 0) return QStringLiteral("Estremo %1 - %2").arg(ref.point + 1).arg(name);
    const auto tool = sketch.curves.at(ref.element).tool;
    if (tool == DrawingTool::Point) return name;
    if (ref.point == 0 && (tool == DrawingTool::Arc || tool == DrawingTool::Circle ||
                          tool == DrawingTool::Polygon || tool == DrawingTool::Ellipse))
        return QStringLiteral("Centro - %1").arg(name);
    if (tool == DrawingTool::Arc) return QStringLiteral("Estremo %1 - %2").arg(ref.point).arg(name);
    return QStringLiteral("Punto %1 - %2").arg(ref.point + 1).arg(name);
}

// QMenu::exec restituisce solo l'azione. Ctrl può essere premuto anche
// dopo aver aperto il menu, al clic o alla conferma da tastiera.
struct SketchMenuModifiers final : QObject {
    bool additive = false;
    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type() == QEvent::MouseButtonRelease || event->type() == QEvent::KeyPress)
            additive = static_cast<QInputEvent *>(event)->modifiers().testFlag(Qt::ControlModifier);
        return false;
    }
};
}

void CadViewport::editSketchSupport(ForgeCad::SketchEntity source, bool unlink) {
    const auto *active = activeSketchObject();
    if (!active || interactionLocked_ || documentReadOnly_ || sketchEditSelectionCallback_) return;
    QVector<ForgeCad::SketchEntity> selected;
    const double tolerance = ForgeCad::kSketchSupportProposalTolerance;
    if (!unlink) {
        const auto proposals = ForgeCad::sketchSupportCandidates(*active, source, tolerance);
        if (proposals.isEmpty()) return;
        QDialog dialog(this);
        dialog.setObjectName(QStringLiteral("sketchLinkSupportDialog"));
        dialog.setWindowTitle(source.kind ? QStringLiteral("Ricollega archi") : QStringLiteral("Ricollega segmenti"));
        auto *layout = new QVBoxLayout(&dialog);
        const auto name = [&](ForgeCad::SketchEntity e) { return ForgeCad::describeRef(*active, {e.kind, e.index, -1}); };
        const auto number = [](double x) { return QLocale().toString(x, 'g', 8); };
        auto *heading = new QLabel(QStringLiteral("Seleziona i pezzi da collegare a %1. Soglia %2 mm.")
                                  .arg(name(source), number(tolerance)), &dialog);
        layout->addWidget(heading);
        auto *list = new QListWidget(&dialog);
        list->setMouseTracking(true);
        layout->addWidget(list);
        int width = 0;
        for (const auto &candidate : proposals) {
            const QString gaps = source.kind
                ? QStringLiteral("Scarto centro %1 mm · raggio %2 mm").arg(number(candidate.centerGap), number(candidate.radiusGap))
                : QStringLiteral("Scarto dalla retta %1 mm · angolo %2°").arg(number(candidate.lineGap), number(candidate.angleGapDegrees));
            QString groupName;
            int groupId = 0;
            for (int i = 0; i < active->supportGroups.size(); ++i) {
                const auto &group = active->supportGroups.at(i);
                if (group.kind == source.kind && group.members.contains(candidate.entity.index)) {
                    groupId = i + 1;
                    groupName = QStringLiteral(" (gruppo %1)").arg(groupId);
                    break;
                }
            }
            auto *item = new QListWidgetItem(name(candidate.entity) + groupName + QStringLiteral("   ") + gaps, list);
            item->setData(Qt::UserRole, groupId);
            item->setCheckState(Qt::Checked);
            width = std::max(width, list->fontMetrics().horizontalAdvance(item->text()));
        }
        list->setMinimumWidth(width + 72);
        list->setMinimumHeight(std::min(6, int(list->count())) * list->sizeHintForRow(0) + 8);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        auto *confirm = buttons->button(QDialogButtonBox::Ok);
        confirm->setText(QStringLiteral("Ricollega"));
        buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("Annulla"));
        layout->addWidget(buttons);
        dialog.resize(dialog.minimumSizeHint().expandedTo(QSize(0, 150)));
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
        connect(list, &QListWidget::itemChanged, &dialog, [=](QListWidgetItem *item) {
            // Un gruppo già collegato si unisce per intero. Le spunte
            // devono rappresentare tutti i pezzi che la conferma coinvolge.
            const QSignalBlocker blocker(list);
            const int groupId = item->data(Qt::UserRole).toInt();
            if (groupId)
                for (int i = 0; i < list->count(); ++i)
                    if (list->item(i)->data(Qt::UserRole).toInt() == groupId)
                        list->item(i)->setCheckState(item->checkState());
            for (int i = 0; i < list->count(); ++i)
                if (list->item(i)->checkState() == Qt::Checked) { confirm->setEnabled(true); return; }
            confirm->setEnabled(false);
        });
        const auto preview = [&](QListWidgetItem *item) {
            if (!item) return;
            const auto entity = proposals.at(list->row(item)).entity;
            sketchMenuHover_ = {entity.kind, entity.index, -1};
            update();
        };
        connect(list, &QListWidget::itemEntered, &dialog, preview);
        connect(list, &QListWidget::currentItemChanged, &dialog, preview);
        const int result = dialog.exec();
        sketchMenuHover_ = {};
        update();
        if (result != QDialog::Accepted || activeSketchObject() != active) return;
        for (int i = 0; i < list->count(); ++i)
            if (list->item(i)->checkState() == Qt::Checked) selected.append(proposals.at(i).entity);
        if (selected.isEmpty()) return;
    }
    const QString error = applySketchEdit([&](SketchObject &work, QVector<ForgeCad::SketchEntity> *created) {
        created->append(source);
        return unlink ? ForgeCad::unlinkSketchSupport(work, source)
                      : ForgeCad::linkSketchSupport(work, source, selected, tolerance);
    });
    if (!error.isEmpty()) { showStatus(error); return; }
    selectedPoints_.clear();
    selectedConstraints_.clear();
    constraintHover_ = -1;
    selectionChanged();
    update();
}

void CadViewport::contextMenuEvent(QContextMenuEvent *event) {
    // Nello schizzo il tasto destro trascinato ruota la vista: con il mouse
    // il menu si decide al rilascio (se non c'e' stato trascinamento).
    if (sketchMode_ && event->reason() == QContextMenuEvent::Mouse) {
        if (rightDragged_) {
            event->accept();
            return;
        }
        if (QGuiApplication::mouseButtons() & Qt::RightButton) {
            contextPending_ = true;
            event->accept();
            return;
        }
    }
    if (sketchMode_ && (drawingTool_ == DrawingTool::Spline || drawingTool_ == DrawingTool::Nurbs)) {
        finalizeCurve();
        event->accept();
        return;
    }
    if (sketchMode_ && !sketchViewUnlocked_ && !refPicking_
        && (drawingTool_ == DrawingTool::Select || drawingTool_ == DrawingTool::Dimension)) {
        const QPointF point = screenToSketchPoint(event->pos());
        int curveIndex = -1, control = -1;
        EditablePointKind pointKind = EditablePointKind::Control;
        const bool onPoint = findCurveEditPoint(point, curveIndex, control, pointKind);
        if (!onPoint) curveIndex = findNearestFreeCurve(point);
        const auto hit = onPoint ? SketchElementSelection{1, curveIndex} : findSketchElement(point);
        const auto *active = activeSketchObject();
        if (curveIndex >= 0 && active && isHiddenSketchReference(*active, 1, curveIndex)) curveIndex = -1;
        CadMenu menu(this);
        menu.setObjectName(QStringLiteral("sketchContextMenu"));
        const bool dimension = drawingTool_ == DrawingTool::Dimension;
        const auto refs = sketchMenuReferences(point);
        // A centri coincidenti le vecchie azioni sui controlli non devono
        // modificare in silenzio il primo arco incontrato.
        if (active && curveIndex >= 0 && refs.size() > 1) {
            const auto tool = active->curves.at(curveIndex).tool;
            if (tool != DrawingTool::Spline && tool != DrawingTool::Nurbs &&
                std::any_of(refs.cbegin(), refs.cend(), [&](const ConstraintRef &ref) {
                    return ref.isPoint() && (ref.kind != 1 || ref.element != curveIndex);
                })) curveIndex = -1;
        }
        QHash<QAction *, ConstraintRef> targets;
        if (active && refs.size() > 1) {
            for (const auto &ref : refs) {
                const auto icon = ref.kind == 2 ? QStringLiteral("originSnap") : ref.isPoint() ? QStringLiteral("point")
                    : ref.kind == 0 ? QStringLiteral("line") : QStringLiteral("select");
                auto *action = menu.addAction(ForgeCad::commandIcon(icon), sketchMenuLabel(*active, ref).replace("&", "&&"));
                action->setObjectName(QStringLiteral("sketchChooseReference"));
                targets.insert(action, ref);
            }
            menu.addSeparator();
        }
        QAction *unlink = nullptr, *relink = nullptr;
        if (active && !dimension && !interactionLocked_ && !documentReadOnly_ && !sketchEditSelectionCallback_) {
            // Un comando su un supporto ambiguo richiede prima di scegliere
            // il pezzo nel menu. Non decidere in base all'ordine di scansione.
            QVector<SketchElementSelection> owners;
            for (const auto &ref : refs) {
                const SketchElementSelection entity{ref.kind, ref.element};
                if (ref.kind == 2 || (ref.kind == 1 && active->curves.at(ref.element).tool != DrawingTool::Arc)
                    || active->divisionFor(ref.kind, ref.element) || isLinkedSketchEntity(*active, ref.kind, ref.element)
                    || owners.contains(entity)) continue;
                owners.append(entity);
            }
            if (owners.size() > 1 && sketchSelections_.size() + selectedPoints_.size() == 1) {
                const auto ref = constraintSelection().value(0);
                const SketchElementSelection selected{ref.kind, ref.element};
                if (owners.contains(selected)) owners = {selected};
            }
            if (owners.size() == 1) {
                const ForgeCad::SketchEntity source{owners.front().kind, owners.front().index};
                const ConstraintRef target{source.kind, source.index, -1};
                if (ForgeCad::sketchSupportLinked(*active, source)) {
                    unlink = menu.addAction(ForgeCad::commandIcon(QStringLiteral("constraintFree")), QStringLiteral("Scollega dall'originale"));
                    unlink->setObjectName(QStringLiteral("sketchUnlinkSupport"));
                    targets.insert(unlink, target);
                }
                if (!ForgeCad::sketchSupportCandidates(*active, source).isEmpty()) {
                    relink = menu.addAction(ForgeCad::commandIcon(QStringLiteral("constraints")),
                                            source.kind ? QStringLiteral("Ricollega archi…") : QStringLiteral("Ricollega segmenti…"));
                    relink->setObjectName(QStringLiteral("sketchLinkSupport"));
                    targets.insert(relink, target);
                }
                if (unlink || relink) menu.addSeparator();
            }
        }
        const auto runMenu = [&]() -> QAction * {
            if (menu.isEmpty()) return nullptr;
            SketchMenuModifiers modifiers;
            menu.installEventFilter(&modifiers);
            connect(&menu, &QMenu::hovered, &modifiers, [&](QAction *action) {
                sketchMenuHover_ = targets.value(action);
                update();
            });
            sketchHover_ = {};
            dimensionHover_ = {};
            sketchReferenceHoverSource_ = {};
            sketchReferenceHoverLabels_.clear();
            update();
            QAction *chosen = menu.exec(event->globalPos() + (refs.size() > 1 ? QPoint(12, 0) : QPoint()));
            sketchMenuHover_ = {};
            update();
            if (!chosen || activeSketchObject() != active) return nullptr;
            if (!targets.contains(chosen)) return chosen;
            const auto ref = targets.value(chosen);
            if (chosen == unlink || chosen == relink) editSketchSupport({ref.kind, ref.element}, chosen == unlink);
            else selectSketchMenuReference(ref, point, modifiers.additive || event->modifiers().testFlag(Qt::ControlModifier));
            return nullptr;
        };
        if (dimension) {
            runMenu();
            event->accept();
            return;
        }
        const auto *division = active ? active->divisionFor(hit.kind, hit.index) : nullptr;
        const auto addDivisionAction = [&](CadMenu &menu) -> QAction * {
            if (!division || interactionLocked_ || documentReadOnly_ || sketchEditSelectionCallback_) return nullptr;
            return menu.addAction(ForgeCad::commandIcon(QStringLiteral("sketchDivide")),
                                  QStringLiteral("Modifica divisione (%1 parti)…").arg(division->parts.size()));
        };
        const auto editDivision = [&] {
            sketchSelections_ = {hit};
            selectedPoints_.clear();
            selectedConstraints_.clear();
            selectionChanged();
            sketchDivideDialog(window(), this);
        };
        if (division && (hit.kind == 0 || (active->curves.at(hit.index).tool != DrawingTool::Spline
                                           && active->curves.at(hit.index).tool != DrawingTool::Nurbs))) {
            QAction *action = addDivisionAction(menu);
            if (auto *chosen = runMenu(); chosen && chosen == action) editDivision();
            event->accept();
            return;
        }
        if (curveIndex >= 0) {
            CurveObject source = sketches_.at(activeSketch_).curves.at(curveIndex);
            if (source.tool == DrawingTool::Spline && source.tangentHandles.size() != source.controlPoints.size())
                ForgeCad::initializeTangentHandles(source);
            if (source.tool == DrawingTool::Spline) source.tangentLinked.resize(source.controlPoints.size());
            const bool spline = source.tool == DrawingTool::Spline;
            const bool editable = !interactionLocked_ && !documentReadOnly_
                && !isLinkedSketchEntity(sketches_.at(activeSketch_), 1, curveIndex);
            const auto action = [&menu](const char *icon, const QString &label) {
                return menu.addAction(ForgeCad::commandIcon(QLatin1String(icon)), label);
            };
            QAction *divide = addDivisionAction(menu);
            QAction *edit = action("edit", QStringLiteral("Modifica punti e maniglie..."));
            QAction *insert = action("point", QStringLiteral("Aggiungi punto di controllo qui"));
            QAction *remove = onPoint && pointKind == EditablePointKind::Control
                ? action("delete", QStringLiteral("Elimina punto di controllo")) : nullptr;
            QAction *link = nullptr, *dimension = nullptr;
            if (spline && onPoint) {
                link = action("arcTangent", source.tangentLinked.value(control)
                    ? QStringLiteral("Scollega le maniglie")
                    : QStringLiteral("Collega le maniglie (tangenza)"));
                link->setEnabled(editable);
                if (pointKind != EditablePointKind::Control) {
                    dimension = action("dimension", QStringLiteral("Quota lunghezza maniglia..."));
                    dimension->setEnabled(!interactionLocked_ && !documentReadOnly_);
                }
            }
            edit->setEnabled(editable);
            insert->setEnabled(editable && canChangeControlPointCount(source));
            if (remove)
                remove->setEnabled(editable && canChangeControlPointCount(source)
                    && source.controlPoints.size() > (spline ? 2 : 4));
            menu.addSeparator();
            QAction *uniform = nullptr, *relax = nullptr, *limit = nullptr;
            if (spline) {
                uniform = action("splineUniform", QStringLiteral("Uniforma la curvatura (C2)…"));
                relax = action("splineRelax", QStringLiteral("Rilassa la curva…"));
                limit = action("splineLimit", QStringLiteral("Limita le oscillazioni…"));
                for (QAction *option : {uniform, relax, limit}) option->setEnabled(editable);
            }
            QAction *comb = action("curvatureComb", QStringLiteral("Mostra i pettini di curvatura"));
            comb->setCheckable(true);
            comb->setChecked(sketchCombVisible_);
            const QAction *chosen = runMenu();
            // Esc o clic fuori dal menu restituiscono nullptr, come le
            // azioni opzionali non presenti: non sono comandi da eseguire.
            if (!chosen) {
                event->accept();
                return;
            }
            if (chosen == divide) {
                editDivision();
            } else if (chosen == edit || chosen == uniform || chosen == relax || chosen == limit) {
                editFreeCurve(curveIndex, onPoint ? control : -1,
                              {chosen == uniform, chosen == relax, chosen == limit});
            } else if (chosen == comb) {
                sketchCombVisible_ = comb->isChecked();
                update();
            } else if (chosen == insert) {
                QVector<int> origins; for (int k = 0; k < source.controlPoints.size(); ++k) origins.append(k);
                int at = source.controlPoints.size(); double best = std::numeric_limits<double>::max();
                for (int k = 1; k < source.controlPoints.size(); ++k) {
                    const double d = distanceToSegment(point, source.controlPoints.at(k - 1), source.controlPoints.at(k));
                    if (d < best) { best = d; at = k; }
                }
                source.controlPoints.insert(at, point); origins.insert(at, -1);
                if (source.tool == DrawingTool::Nurbs) {
                    if (source.weights.size() != source.controlPoints.size() - 1)
                        source.weights.fill(1.0, source.controlPoints.size() - 1);
                    source.weights.insert(at, 1.0);
                }
                else {
                    source.tangentHandles.insert(at, {point - QPointF(1.0, 0.0), point + QPointF(1.0, 0.0)});
                    source.tangentLinked.insert(at, true);
                }
                commitFreeCurveEdit(curveIndex, source, origins);
            } else if (chosen == remove) {
                QVector<int> origins; for (int k = 0; k < source.controlPoints.size(); ++k) if (k != control) origins.append(k);
                source.controlPoints.removeAt(control);
                if (source.tool == DrawingTool::Nurbs && control < source.weights.size()) source.weights.removeAt(control);
                else if (source.tool == DrawingTool::Spline) { source.tangentHandles.removeAt(control); source.tangentLinked.removeAt(control); }
                commitFreeCurveEdit(curveIndex, source, origins);
            } else if (chosen == link) {
                recordUndo();
                CurveObject &curve = sketches_[activeSketch_].curves[curveIndex];
                curve.tangentLinked.resize(curve.controlPoints.size());
                curve.tangentLinked[control] = !curve.tangentLinked.at(control);
                if (curve.tangentLinked.at(control)) {
                    QPointF d = curve.controlPoints.at(control) - curve.tangentHandles.at(control).first;
                    const double l = pointLength(d), out = pointDistance(curve.controlPoints.at(control), curve.tangentHandles.at(control).second);
                    if (l > 0.0) curve.tangentHandles[control].second = curve.controlPoints.at(control) + d * (out / l);
                }
                ForgeCad::recalculateCurve(curve, tessellationQuality_); sketchEdited();
            } else if (chosen == dimension) {
                const int side = pointKind == EditablePointKind::TangentIn ? 0 : 1;
                selectedPoints_ = {{1, curveIndex, control}, {1, curveIndex, handlePoint(control, side)}};
                sketchSelections_.clear();
                const QString error = beginDimensionTool();
                if (error.isEmpty()) {
                    setDimensionOrientation(1);
                    selectionChanged();
                } else {
                    showStatus(error);
                }
            }
            event->accept();
            return;
        }
        if (!menu.isEmpty()) {
            runMenu();
            event->accept();
            return;
        }
    }
    if (documentReadOnly_ && assemblyGizmoEnabled_ && !interactionLocked_ && !refPicking_ && !sketchMode_) {
        const auto hit = pickSceneObject(event->pos());
        CadMenu menu(this);
        if (hit.kind == SceneObjectKind::Extrusion && ForgeCad::addComponentEditAction(menu, this, hit.index))
            menu.exec(event->globalPos());
        event->accept();
        return;
    }
    if ((interactionLocked_ || documentReadOnly_) || refPicking_) {
        event->accept();
        return;
    }
    if (!sketchMode_) {
        const SceneSelection hit = pickSceneObject(event->pos());
        if (hit.kind == SceneObjectKind::Plane && planeContextCallback_) {
            planeContextCallback_(hit.index);
            event->accept();
            return;
        }
        if ((hit.kind == SceneObjectKind::Sketch || hit.kind == SceneObjectKind::Extrusion)
            && selectedObjects_.size() > 1 && selectedObjects_.contains(hit)) {
            // Piu' oggetti scelti: le operazioni comuni.
            const QVector<SceneSelection> objects = selectedObjects_;
            CadMenu menu(this);
            if (assemblyGizmoEnabled_ && hit.kind == SceneObjectKind::Extrusion)
                ForgeCad::addComponentEditAction(menu, this, hit.index);
            QAction *hide = menu.addAction(ForgeCad::commandIcon(QStringLiteral("visibility")),
                                           QStringLiteral("Nascondi %1 oggetti").arg(objects.size()));
            QAction *remove = menu.addAction(ForgeCad::commandIcon(QStringLiteral("delete")),
                                             QStringLiteral("Elimina %1 oggetti").arg(objects.size()));
            const QAction *chosen = menu.exec(event->globalPos());
            if (chosen && chosen == hide) setObjectsVisible(objects, false);
            else if (chosen && chosen == remove) deleteObjectsOrFeatures(objects);
            event->accept();
            return;
        }
        if (hit.kind == SceneObjectKind::Sketch || hit.kind == SceneObjectKind::Extrusion) {
            CadMenu menu(this);
            const bool datum = hit.kind == SceneObjectKind::Extrusion && ForgeCad::isDatumBody(extrusions_.at(hit.index));
            // Faccia sotto il puntatore: la funzione che l'ha creata (si
            // modifica quella), schizzo sul suo piano, raccordo o smusso dei suoi bordi.
            FaceHit face;
            const bool onFace = hit.kind == SceneObjectKind::Extrusion && !datum && pickBodyFace(hit.index, event->pos(), face);
            const int feature = hit.kind != SceneObjectKind::Extrusion ? -1 : onFace ? faceOwnerFeature(hit.index, event->pos(), face) : hit.index;
            // Il menu e il comando Schizzo sulla faccia selezionata devono
            // riferirsi alla stessa faccia, anche dopo aver chiuso il menu.
            if (onFace && !edgePicking_) {
                selectedObjects_.clear();
                selection_ = hit;
                selectedFace_ = {hit.index, face};
                selectedFeature_ = feature;
                setFeatureHighlights({feature});
                showStatus(QStringLiteral("%1: B%2:F%3%4").arg(extrusions_.at(hit.index).name).arg(hit.index)
                               .arg(face.face).arg(face.planar ? QStringLiteral(" piana") : QString()));
                update();
            }
            if (feature >= 0 && selectionCallback_) selectionCallback_({SceneObjectKind::Extrusion, feature, -1});
            const bool component = assemblyGizmoEnabled_ && hit.kind == SceneObjectKind::Extrusion
                && ForgeCad::addComponentEditAction(menu, this, hit.index);
            QAction *editSketch = hit.kind == SceneObjectKind::Sketch
                ? menu.addAction(QStringLiteral("Modifica schizzo")) : nullptr;
            QAction *editBody = feature >= 0 && editBodyCallback_
                && !(component && extrusions_.at(feature).feature == BodyFeature::Imported)
                ? menu.addAction(QStringLiteral("Modifica \"%1\"...").arg(extrusions_.at(feature).name)) : nullptr;
            if (editSketch) editSketch->setIcon(ForgeCad::commandIcon(QStringLiteral("edit")));
            if (editBody) editBody->setIcon(ForgeCad::commandIcon(featureIconName(extrusions_.at(feature))));
            // La funzione che ha creato la faccia e' fatta da uno schizzo: lo si apre.
            const int featureSketch = feature >= 0 && extrusions_.at(feature).operation < 0 ? extrusions_.at(feature).sketchIndex : -1;
            QAction *editFeatureSketch = featureSketch >= 0 && featureSketch < sketches_.size()
                    && (extrusions_.at(feature).feature == BodyFeature::Extrusion || extrusions_.at(feature).feature == BodyFeature::Revolution
                        || extrusions_.at(feature).feature == BodyFeature::Sweep)
                ? menu.addAction(QStringLiteral("Modifica lo schizzo \"%1\"").arg(sketches_.at(featureSketch).name)) : nullptr;
            QAction *datumSketch = datum ? menu.addAction(QStringLiteral("Nuovo schizzo sul piano")) : nullptr;
            if (editFeatureSketch) editFeatureSketch->setIcon(ForgeCad::commandIcon(QStringLiteral("newSketch")));
            if (datumSketch) datumSketch->setIcon(ForgeCad::commandIcon(QStringLiteral("newSketch")));
            if (datumSketch) datumSketch->setEnabled(extrusions_.at(hit.index).datumValid);
            QAction *faceSketch = nullptr, *faceFillet = nullptr, *faceChamfer = nullptr;
            QVector<EdgePoint> faceBlendEdges;
            if (onFace) {
                menu.addSeparator();
                faceSketch = menu.addAction(QStringLiteral("Nuovo schizzo sulla faccia"));
                faceSketch->setIcon(ForgeCad::commandIcon(QStringLiteral("faceSketch")));
                faceSketch->setEnabled(face.planar);
                if (edgePickFinished_ && !edgePicking_ && !faceDisplayEdges(hit.index, face).isEmpty()) {
                    ForgeCad::Kernel::Vec3 inside;
                    if (faceLabelPoint(hit.index, face.face, inside))
                        faceBlendEdges.append(faceBoundaryReference(hit.index, face.face, inside));
                    else
                        faceBlendEdges = face.edges;
                }
                faceFillet = menu.addAction(QStringLiteral("Raccordo dei bordi della faccia..."));
                faceChamfer = menu.addAction(QStringLiteral("Smusso dei bordi della faccia..."));
                faceFillet->setIcon(ForgeCad::commandIcon(QStringLiteral("fillet")));
                faceChamfer->setIcon(ForgeCad::commandIcon(QStringLiteral("chamfer")));
                faceFillet->setEnabled(!faceBlendEdges.isEmpty());
                faceChamfer->setEnabled(!faceBlendEdges.isEmpty());
                menu.addSeparator();
            }
            QAction *meshColor = hit.kind == SceneObjectKind::Extrusion && modelBodyIndexForFeature(hit.index) >= 0
                ? menu.addAction(ForgeCad::commandIcon(QStringLiteral("meshColor")), QStringLiteral("Colore mesh...")) : nullptr;
            QAction *hide = menu.addAction(ForgeCad::commandIcon(QStringLiteral("visibility")), QStringLiteral("Nascondi"));
            QAction *remove = menu.addAction(ForgeCad::commandIcon(QStringLiteral("delete")), QStringLiteral("Elimina"));
            const QAction *chosen = menu.exec(event->globalPos());
            if (chosen && chosen == editSketch) selectSketch(hit.index);
            else if (chosen && chosen == editBody) editBodyCallback_(feature);
            else if (chosen && chosen == editFeatureSketch) selectSketch(featureSketch);
            else if (chosen && chosen == datumSketch) createDatumSketch(hit.index, QStringLiteral("Schizzo %1").arg(sketches_.size() + 1));
            else if (chosen && chosen == faceSketch)
                createFaceSketch(hit.index, face, QStringLiteral("Schizzo %1").arg(sketches_.size() + 1));
            else if (chosen && (chosen == faceFillet || chosen == faceChamfer))
                edgePickFinished_(hit.index, faceBlendEdges, chosen == faceChamfer);
            else if (chosen && chosen == meshColor) {
                const int model = modelBodyIndexForFeature(hit.index);
                const QColor color = QColorDialog::getColor(modelBodyMeshColor(model), this, QStringLiteral("Colore mesh del corpo"));
                if (color.isValid()) setModelBodyMeshColor(model, color);
            }
            else if (chosen && chosen == remove) deleteObject(hit.kind, hit.index);
            else if (chosen == hide) setObjectVisible(hit.kind, hit.index, false);
            event->accept();
            return;
        }
    }
    QWidget::contextMenuEvent(event);
}

void CadViewport::mouseMoveEvent(QMouseEvent *event) {
    if (assemblyDrag_.index >= 0) {
        if (event->buttons() & Qt::LeftButton) queueAssemblyMove(event->position().toPoint());
        else cancelAssemblyDrag();
        return;
    }
    if (spatialBridgeDrag_ >= 0) {
        if (event->buttons() & Qt::LeftButton)
            dragSpatialBridgeHandle(event->position(), false);
        else
            dragSpatialBridgeHandle(spatialBridgeDragStart_, true);
        event->accept();
        return;
    }
    if (!event->buttons() && !parameterDimensions_.isEmpty()) {
        const int hovered = parameterDimensionAt(event->position());
        if (hovered != parameterDimensionHover_) { parameterDimensionHover_ = hovered; update(); }
        if (hovered >= 0) { setCursor(Qt::PointingHandCursor); event->accept(); return; }
        unsetCursor();
    }
    if (filletRadiusDrag_ >= 0) {
        dragFilletRadius(event->position(), !(event->buttons() & Qt::LeftButton));
        event->accept(); return;
    }
    if (!event->buttons() && filletRadiusHandleAt(event->position()) >= 0) {setCursor(Qt::OpenHandCursor);return;}
    if (featureHandleDragging_) {
        if (!(event->buttons() & Qt::LeftButton)) { featureHandleDragging_ = false; unsetCursor(); update(); return; }
        dragFeatureHandle(event->position());
        event->accept();
        return;
    }
    if (!event->buttons() && featureHandleAt(event->position())) { setCursor(Qt::OpenHandCursor); return; }
    if (areaPickChanged_ && !event->buttons()) hoverSketchArea(sketchAreaAtPointer(event->position().toPoint()));
    if (selectionPending_ && (event->buttons() & Qt::LeftButton)
        && (event->position().toPoint() - selectionPress_).manhattanLength() >= QApplication::startDragDistance())
        selectionDragged_ = true;
    if (selectionPending_ && (event->buttons() & Qt::LeftButton) && !selectionDragged_) return;
    const QPoint currentPosition = event->position().toPoint();
    if (planeResizing_) {
        const double delta = QPointF::dotProduct(QPointF(currentPosition - planeResizeStart_), planeResizeDirection_)
            / QPointF::dotProduct(planeResizeDirection_, planeResizeDirection_);
        const double half = qBound(1e-4, planeResizeHalf_ + delta, 1e8);
        if (planeResizeTarget_.kind == SceneObjectKind::Plane) {
            const double scale = qBound(0.05, planeResizeOriginal_ * half / planeResizeHalf_, 20.0);
            for (double &planeScale : referencePlaneScales_) planeScale = scale;
        } else extrusions_[planeResizeTarget_.index].datum.size = half;
        sceneBoundsDirty_ = true;
        camera_.autoFit_ = false;
        update();
        return;
    }
    if (!trimPartPickFinished_ && !event->buttons() && planeResizeHandleAt(currentPosition) >= 0) {
        setCursor(Qt::SizeFDiagCursor);
        return;
    }
    if (!trimPartPickFinished_ && !event->buttons() && !sketchMode_ && sectionHover_ == SectionHandle::None) unsetCursor();
    if (sectionDrag_ != SectionHandle::None) {
        const QPoint previous = lastMousePosition_;
        lastMousePosition_ = currentPosition;
        moveSectionDrag(currentPosition,previous,event->modifiers().testFlag(Qt::ShiftModifier));
        return;
    }
    if (!event->buttons()) {
        const auto over = sectionHandleAt(currentPosition);
        if (over != sectionHover_) {
            sectionHover_ = over;
            if (over == SectionHandle::None) unsetCursor();
            else setCursor(over >= SectionHandle::RotateX && over <= SectionHandle::RotateZ ? Qt::CrossCursor : Qt::SizeAllCursor);
            update();
        }
    }
    if (panning_) {
        // Un pixel vale 8 * zoom / 8 / altezza unita' della vista.
        const float unit = 8.0f * (camera_.zoom_ / 8.0f) / float(qMax(1, height()));
        const QPoint delta = currentPosition - lastMousePosition_;
        camera_.autoFit_ = false;
        camera_.panX_ += float(delta.x()) * unit;
        camera_.panY_ -= float(delta.y()) * unit;
        lastMousePosition_ = currentPosition;
        update();
        return;
    }
    if(spatialAdd_) {
        if(event->buttons() & (Qt::LeftButton|Qt::RightButton)) {
            if((currentPosition-spatialPress_).manhattanLength()>=QApplication::startDragDistance())spatialDragged_=true;
            if(event->buttons() & Qt::RightButton || spatialDragged_) {
                camera_.autoFit_=false;orbitView(currentPosition-lastMousePosition_);
            }
        }
        lastMousePosition_=currentPosition;
        spatialHoverValid_=spatialPointAt(currentPosition,spatialHover_);
        setCursor(Qt::CrossCursor);update();event->accept();return;
    }
    if ((assemblyBatch_ || interactionLocked_ || documentReadOnly_) && !refPicking_ && !edgePicking_ && !trimPartPickFinished_
        && !sketchPickCallback_ && !sketchEntityPickCallback_ && !sketchEditSelectionCallback_) {
        if (event->buttons() & Qt::LeftButton) {
            camera_.autoFit_ = false;
            orbitView(currentPosition - lastMousePosition_);
        }
        lastMousePosition_ = currentPosition;
        hover_ = {};
        update();
        return;
    }
    if (boxArmed_ && (event->buttons() & Qt::LeftButton)) {
        // Riquadro di selezione (dopo qualche pixel: un clic resta un clic).
        boxEnd_ = currentPosition;
        if (!boxSelecting_ && (boxEnd_ - boxStart_).manhattanLength() >= 5) boxSelecting_ = true;
        lastMousePosition_ = currentPosition;
        if (boxSelecting_) update();
        return;
    }
    if (sketchMode_ && (event->buttons() & Qt::RightButton)) {
        // Rotazione della vista dello schizzo (dopo qualche pixel, per non confondersi con il clic).
        if (!rightDragged_ && (currentPosition - rightPressPosition_).manhattanLength() < 4) return;
        if (!rightDragged_) {
            rightDragged_ = true;
            showStatus(QStringLiteral("Vista ruotata: \"Vista normale allo schizzo\" (Ctrl+8) la rimette perpendicolare al piano"));
        }
        const QPoint delta = currentPosition - lastMousePosition_;
        camera_.autoFit_ = false;
        orbitView(delta);
        if (!sketchViewUnlocked_) sketchViewRotated_ = true;
        lastMousePosition_ = currentPosition;
        update();
        return;
    }
    if (sketchMode_ && sketchViewUnlocked_) {
        // Estrusione o rivoluzione dallo schizzo: si ruota la vista (codice in fondo).
    } else if (sketchMode_ && drawingTool_ == DrawingTool::ConvertEdges) {
        lastMousePosition_ = currentPosition;
        SketchReferenceHit hit;
        pickSketchReference(currentPosition, hit);
        if (hit.body != convertHover_.body || hit.polyline != convertHover_.polyline || hit.sketch != convertHover_.sketch
            || hit.entityKind != convertHover_.entityKind || hit.entity != convertHover_.entity) {
            convertHover_ = hit;
            update();
        }
        return;
    }
    if (sketchMode_ && !sketchViewUnlocked_) {
        lastMousePosition_ = currentPosition;
        hover_ = {};
        const QPointF rawPoint = screenToSketchPoint(currentPosition);
        if (drawingTool_ == DrawingTool::Dimension)
            updateSketchReferenceHover(currentPosition, event->modifiers() & Qt::ControlModifier);
        else {
            // In Selezione non proporre riferimenti: il clic esplicito li
            // risolve comunque, mentre i comandi di disegno usano gli snap.
            sketchReferenceHoverLabels_.clear(); sketchReferenceHoverSource_ = {};
        }
        if (drawingTool_ == DrawingTool::Dimension) {
            // Strumento Quota: al passaggio il punto o l'entita' che si sceglierebbe, e la quota in anteprima.
            ConstraintRef ref;
            dimensionHover_ = dimensionRefAt(rawPoint, ref, &dimensionHoverHandleDirection_) ? ref : ConstraintRef();
            sketchHover_ = dimensionHover_.kind >= 0 && dimensionHover_.point < 0 && dimensionHover_.kind != 2
                               ? SketchElementSelection{dimensionHover_.kind, dimensionHover_.element}
                               : SketchElementSelection();
            refreshDimensionPreview(rawPoint);
            update();
            return;
        }
        if (drawingTool_ == DrawingTool::Line || drawingTool_ == DrawingTool::Polyline || drawingTool_ == DrawingTool::ConstructionLine) {
            // L'inferenza calcola gia' lo snap: non ripeterlo prima o dopo.
            currentInference_ = inferLinePoint(rawPoint);
            cursorSketchPoint_ = currentInference_.point;
        } else {
            currentInference_ = {};
            // L'hover di selezione usa le entita' locali: non crea riferimenti
            // esterni e non cerca intersezioni che poi verrebbero nascoste.
            if (drawingTool_ == DrawingTool::Select && !event->buttons()) {
                cursorSketchPoint_ = rawPoint;
                lastSnapKind_ = SnapKind::None;
            } else {
                cursorSketchPoint_ = snapPoint(rawPoint, drawingTool_ != DrawingTool::Spline
                    && drawingTool_ != DrawingTool::Nurbs);
            }
        }
        if (dimensionDrag_ >= 0 && (event->buttons() & Qt::LeftButton)) {
            SketchObject &sketch = sketches_[activeSketch_];
            if (dimensionDrag_ < sketch.geometricConstraints.size()) {
                if (!dragRecorded_) {
                    history_.record(dragSnapshot_);
                    dragRecorded_ = true;
                }
                // Spostare una quota non ne cambia il tipo: raggio o diametro dall'asse
                // si sceglie mentre la si crea, poi solo nella finestra del valore.
                // Una quota d'angolo passa al settore del puntatore (interno o
                // supplementare: stessa geometria, misura attuale).
                SketchConstraint &dragged = sketch.geometricConstraints[dimensionDrag_];
                dragged.placement = rawPoint;
                dragged.placed = true;
                if (dragged.type == ConstraintType::Angle) ForgeCad::chooseAngleSector(sketch, dragged, rawPoint);
                analysisDirty_ = true;
            }
            update();
            return;
        }
        // Quota dall'asse appena creata: segue il puntatore finche' non si fa clic.
        if (dimensionPlacing_ >= 0) {
            SketchObject &sketch = sketches_[activeSketch_];
            if (dimensionPlacing_ < sketch.geometricConstraints.size()) placeAxisDimension(sketch.geometricConstraints[dimensionPlacing_], rawPoint);
            showStatus(QStringLiteral("Quota dall'asse: dalla parte del punto e' un raggio, oltre l'asse un diametro. Clic per fissarla."));
            update();
            return;
        }
        if(circleRadiusDrag_>=0&&(event->buttons()&Qt::LeftButton)){
            auto &sketch=sketches_[activeSketch_];const auto before=sketch;auto &circle=sketch.curves[circleRadiusDrag_];const auto center=circle.controlPoints[0];
            const double radius=circleInitialRadius_+pointDistance(rawPoint,center)-circlePointerRadius_;const auto d=circle.controlPoints[1]-center;const double length=pointLength(d);
            if(radius>1e-9&&length>1e-15){circle.controlPoints[1]=center+d*(radius/length);solveActiveDrag({{{1,circleRadiusDrag_,1},circle.controlPoints[1]}},before,{{{1,circleRadiusDrag_,0},center}});}
            update();return;
        }
        if (pointDragActive_ && (event->buttons() & Qt::LeftButton)) {
            dragSketchPoint(dragSnapPoint(rawPoint));
            update();
            return;
        }
        if (bodyDragSegment_ >= 0 && (event->buttons() & Qt::LeftButton)) {
            dragSketchSegment(rawPoint);
            update();
            return;
        }
        if (drawingTool_ == DrawingTool::Select && !(event->buttons() & Qt::LeftButton)) {
            const int glyph = constraintAt(currentPosition);
            if (glyph != constraintHover_) constraintHover_ = glyph;
        } else {
            constraintHover_ = -1;
        }
        if (drawingTool_ == DrawingTool::Select && !panKeyHeld_ && !(event->buttons() & Qt::LeftButton)) {
            QPointF unused;
            if (segmentEndpointAt(rawPoint, unused) || findCurveEditPoint(rawPoint, draggingCurveIndex_, draggingControlIndex_, draggingPointKind_))
                setCursor(Qt::SizeAllCursor);
            else {
                const auto hit=findSketchElement(rawPoint);
                if(hit.kind==1&&sketches_[activeSketch_].curves[hit.index].tool==DrawingTool::Circle)setCursor(Qt::SizeHorCursor);
                else unsetCursor();
            }
            draggingCurveIndex_ = -1;
            draggingControlIndex_ = -1;
            draggingPointKind_ = EditablePointKind::Control;
        }
        if (draggingControlPoint_ && draggingCurveIndex_ >= 0) {
            const SketchObject sketchBefore = sketches_[activeSketch_];
            CurveObject &curve = sketches_[activeSketch_].curves[draggingCurveIndex_];
            if (draggingPointKind_ == EditablePointKind::Control) {
                const QPointF before = curve.controlPoints.at(draggingControlIndex_);
                QPointF position = curve.tool == DrawingTool::Spline || curve.tool == DrawingTool::Nurbs ? rawPoint : cursorSketchPoint_;
                // La fine dell'arco sta sul suo cerchio: si trascina solo il suo angolo.
                if (curve.tool == DrawingTool::Arc && draggingControlIndex_ == 2 && curve.controlPoints.size() >= 3) {
                    const QPointF c = curve.controlPoints.at(0), r = position - c;
                    const double radius = pointDistance(c, curve.controlPoints.at(1)), l = pointLength(r);
                    if (l > 0.0) position = c + r * (radius / l);
                }
                if(curve.tool==DrawingTool::Spline||curve.tool==DrawingTool::Nurbs||curve.tool==DrawingTool::Circle)
                    moveSketchPoint(sketches_[activeSketch_],-1,before,position-before,QPointF(qQNaN(),qQNaN()));
                else curve.controlPoints[draggingControlIndex_]=position;
                normalizeEllipse(curve, draggingControlIndex_, before);
                SketchObject &sketch = sketches_[activeSketch_];
                if (!solveActiveDrag(targetsAt(sketch,curve.controlPoints.at(draggingControlIndex_)), sketchBefore)) {
                    showStatus(QStringLiteral("Il punto e' bloccato dai vincoli."));
                    update();
                    return;
                }
                (void)sketch;
            } else {
                // La maniglia passa dal risolutore: i vincoli sulle maniglie (tangenze, quote) restano veri.
                const int side = draggingPointKind_ == EditablePointKind::TangentIn ? 0 : 1;
                moveSplineHandle(curve,draggingControlIndex_,side,rawPoint);
                if (!solveActiveDrag({{{1, draggingCurveIndex_, handlePoint(draggingControlIndex_, side)}, rawPoint}}, sketchBefore)) {
                    showStatus(QStringLiteral("La maniglia e' bloccata dai vincoli."));
                    update();
                    return;
                }
            }
            // solveActive ricampiona gia' le curve. Con gli offset puo'
            // sostituire lo schizzo: il riferimento `curve` non e' piu' valido.
        } else {
            if (drawingTool_ == DrawingTool::Select) lastSnapKind_ = SnapKind::None;
            sketchHover_ = findSketchElement(rawPoint);
            if (drawingTool_ == DrawingTool::Select && !event->buttons()
                && !sketchEditSelectionCallback_ && sketchHover_.kind < 0) {
                int kind = -1, index = -1;
                if (pickSketchReferencePlaneAxis(currentPosition, kind, index) && (kind == 1 || kind == 8)) {
                    int curve = -1, control = -1;
                    EditablePointKind pointKind;
                    if (!findCurveEditPoint(rawPoint, curve, control, pointKind)) {
                        GeometryRef ref;
                        ref.kind = kind;
                        ref.index = index;
                        if (kind == 8) ref.featureId = extrusions_.at(index).featureId;
                        // Il passaggio evidenzia soltanto il piano selezionabile.
                        // La proiezione associativa viene creata al clic.
                        if (allowedSketchReference(ref))
                            hover_ = {kind == 1 ? SceneObjectKind::Plane : SceneObjectKind::Extrusion, index, -1};
                    }
                }
            }
            // L'area si evidenzia solo dove il clic la sceglierebbe.
            if (!event->buttons()) {
                const bool free = drawingTool_ == DrawingTool::Select && sketchHover_.kind < 0 && hover_.kind == SceneObjectKind::None
                    && constraintHover_ < 0 && cursor().shape() != Qt::SizeAllCursor;
                hoverSketchArea(free ? sketchAreaAtPointer(currentPosition) : -1);
            }
            trimPreview_.clear();
            if (drawingTool_ == DrawingTool::Trim && sketchHover_.kind >= 0)
                trimPreview_ = ForgeCad::trimPreview(sketches_.at(activeSketch_), {sketchHover_.kind, sketchHover_.index}, rawPoint);
        }
        update();
        return;
    }
    if (!(event->buttons() & Qt::LeftButton)) {
        // L'evidenziazione al passaggio si calcola una volta per giro del
        // ciclo degli eventi, con l'ultima posizione: i movimenti che
        // arrivano mentre si calcola non si accodano (era il ritardo nel
        // ruotare e zoomare).
        hoverPosition_ = currentPosition;
        if (!hoverScheduled_) {
            hoverScheduled_ = true;
            QTimer::singleShot(0, this, [this] {
                hoverScheduled_ = false;
                updateHover(hoverPosition_);
            });
        }
    }
    if (event->buttons() & Qt::LeftButton) {
        const QPoint delta = currentPosition - lastMousePosition_;
        camera_.autoFit_ = false;
        orbitView(delta);  // la vista inclinata di uno schizzo su faccia si raddrizza ruotando
        update();
    }
    lastMousePosition_ = currentPosition;
}

bool CadViewport::event(QEvent *event) {
    if (event->type()==QEvent::NativeGesture && wheelZoomEnabled_
        && wheelZoom_.nativeGesture(*static_cast<QNativeGestureEvent *>(event))) {
        event->accept();return true;
    }
    if (event->type() == QEvent::ToolTip && topologyIdsVisible_ && !sketchMode_) {
        const auto *help = static_cast<QHelpEvent *>(event);
        TopologyLabelItem label;
        if (pickTopologyLabel(help->pos(), label) && extrusions_.at(label.body).forgeBody) {
            const QString evolution = ForgeCad::entityEvolutionText(*extrusions_.at(label.body).forgeBody,
                label.edge ? ForgeCad::Kernel::EntityKind::Edge : ForgeCad::Kernel::EntityKind::Face, label.subshape);
            QToolTip::showText(help->globalPos(), evolution, this);
        } else QToolTip::hideText();
        event->accept();
        return true;
    }
    if (event->type() == QEvent::ShortcutOverride) {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == panKey_ || (renderMaterialsActive() && !renderOrbitDelta(*key).isNull())) {
            event->accept();
            return true;
        }
    }
    // Le scorciatoie della Quota prevalgono mentre lo strumento è attivo.
    if (event->type() == QEvent::ShortcutOverride && sketchMode_ && drawingTool_ == DrawingTool::Dimension) {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (key->modifiers() == Qt::NoModifier
            && (key->key() == Qt::Key_H || key->key() == Qt::Key_V || key->key() == Qt::Key_O || key->key() == Qt::Key_A)) {
            event->accept();
            return true;
        }
    }
    return QWidget::event(event);
}

void CadViewport::keyReleaseEvent(QKeyEvent *event) {
    if (event->key() == panKey_ && !event->isAutoRepeat()) {
        panKeyHeld_ = false;
        if (!panning_) unsetCursor();
        return;
    }
    QWidget::keyReleaseEvent(event);
}

void CadViewport::focusOutEvent(QFocusEvent *event) {
    cancelAssemblyDrag();
    stopWheelZoom();
    featureHandleDragging_ = false;
    if (sectionDrag_ != SectionHandle::None || sectionHover_ != SectionHandle::None) {
        sectionDrag_ = sectionHover_ = SectionHandle::None;
        sectionSnap_.reset();
        update();
    }
    panKeyHeld_ = false;
    if (std::exchange(panning_, false) && sketchMode_) update();
    unsetCursor();
    QWidget::focusOutEvent(event);
}

void CadViewport::mouseReleaseEvent(QMouseEvent *event) {
    if (assemblyDrag_.index >= 0) {
        if (event->button() == Qt::LeftButton) moveAssemblyDrag(event->position().toPoint(),true);
        return;
    }
    if (spatialBridgeDrag_ >= 0 && event->button() == Qt::LeftButton) {
        dragSpatialBridgeHandle(event->position(), true);
        event->accept();
        return;
    }
    if (filletRadiusDrag_ >= 0 && event->button() == Qt::LeftButton) {
        dragFilletRadius(event->position(), true);event->accept();return;
    }
    if (featureHandleDragging_ && event->button() == Qt::LeftButton) {
        featureHandleDragging_ = false;
        dragFeatureHandle(event->position());
        unsetCursor();
        update();
        event->accept();
        return;
    }
    camera_.orbitPivotValid_ = false;
    if(spatialAdd_ && !panning_) {
        if(event->button()==Qt::LeftButton && spatialPressed_) {
            spatialPressed_=false;
            if(!spatialDragged_ && (event->position().toPoint()-spatialPress_).manhattanLength()<QApplication::startDragDistance()) {
                SpatialPoint point;
                if(spatialPointAt(event->position().toPoint(),point)){auto add=spatialAdd_;add(point);}
                else showStatus(QStringLiteral("Il piano temporaneo e' visto di taglio: ruota la vista o cambia piano."));
            }
        }
        event->accept();return;
    }
    if (selectionPending_ && event->button() == Qt::LeftButton) {
        selectionPending_ = false;
        if (!selectionDragged_
            && (event->position().toPoint() - selectionPress_).manhattanLength() < QApplication::startDragDistance()) {
            QMouseEvent click(QEvent::MouseButtonPress, event->position(), event->globalPosition(),
                              Qt::LeftButton, Qt::LeftButton, event->modifiers());
            if (pickSketchArea(event->position().toPoint())) return;
            releasingSelection_ = true;
            mousePressEvent(&click);
            releasingSelection_ = false;
        }
        return;
    }
    if (planeResizing_ && event->button() == Qt::LeftButton) { finishPlaneResize(false); return; }
    if (sectionDrag_ != SectionHandle::None && event->button() == Qt::LeftButton) {
        const auto position = event->position().toPoint();
        if (position!=lastMousePosition_)
            moveSectionDrag(position,lastMousePosition_,event->modifiers().testFlag(Qt::ShiftModifier));
        sectionDrag_ = SectionHandle::None;
        sectionSnap_.reset();
        sectionHover_ = sectionHandleAt(event->position().toPoint());
        if (sectionHover_ == SectionHandle::None) unsetCursor();
        else setCursor(sectionHover_ >= SectionHandle::RotateX && sectionHover_ <= SectionHandle::RotateZ ? Qt::CrossCursor : Qt::SizeAllCursor);
        update();
        return;
    }
    if (panning_) {
        panning_ = false;
        if (sketchMode_) update();
        if (panKeyHeld_) setCursor(Qt::OpenHandCursor);
        else unsetCursor();
        return;
    }
    if (boxArmed_ && event->button() == Qt::LeftButton) {
        const bool dragged = boxSelecting_;
        boxArmed_ = false;
        boxSelecting_ = false;
        if (dragged) finishBoxSelection();
        else if (refPicking_ && bodyBoxPickFinished_) {
            GeometryRef ref;
            if (pickReference(event->position().toPoint(), ref, nullptr, nullptr, &pickedThreadCenter_)) {
                cancelReferencePick();
                const auto finished = refPickFinished_;
                if (finished) finished(true, ref);
            }
            update();
            return;
        } else if (!sketchMode_) toggleObjectAt(event->position().toPoint());
        else if (sketchAreaPress_ >= 0) selectSketchArea(sketchAreaPress_, boxAdditive_);
        sketchAreaPress_ = -1;
        update();
        if (!sketchMode_ || dragged) return;  // nello schizzo un clic nel vuoto prosegue come prima
    }
    if (sketchMode_ && event->button() == Qt::RightButton) {
        // Un clic destro senza trascinamento: quello che faceva il menu (chiude la spline).
        if (contextPending_ && !rightDragged_ && (drawingTool_ == DrawingTool::Spline || drawingTool_ == DrawingTool::Nurbs)) {
            const int before = activeSketch_ >= 0 && activeSketch_ < sketches_.size() ? sketches_.at(activeSketch_).curves.size() : 0;
            finalizeCurve();
            if (activeSketch_ >= 0 && activeSketch_ < sketches_.size() && sketches_.at(activeSketch_).curves.size() > before)
                editFreeCurve(sketches_.at(activeSketch_).curves.size() - 1);
        }
        else if (contextPending_ && !rightDragged_
                 && (drawingTool_ == DrawingTool::Select || drawingTool_ == DrawingTool::Dimension)) {
            contextPending_ = false;
            QContextMenuEvent menuEvent(QContextMenuEvent::Mouse, lastMousePosition_, mapToGlobal(lastMousePosition_),
                                       event->modifiers());
            contextMenuEvent(&menuEvent);
        }
        contextPending_ = false;
        return;
    }
    if (event->button() == Qt::LeftButton) {
        if (dragRecorded_ && (pointDragActive_ || bodyDragSegment_ >= 0) && activeSketch_ >= 0 && activeSketch_ < sketches_.size()) {
            // Le quote di lunghezza che il trascinamento ha cambiato non valgono piu'.
            SketchObject &sketch = sketches_[activeSketch_];
            for (int index = 0; index < sketch.segments.size() && index < sketch.segmentLengths.size(); ++index)
                if (sketch.segmentLengths.at(index) > 0.0
                    && std::abs(pointDistance(sketch.segments.at(index).first, sketch.segments.at(index).second) - sketch.segmentLengths.at(index)) > 1e-9)
                    sketch.segmentLengths[index] = 0.0;
        }
        if (dimensionDrag_ >= 0 && dragRecorded_) {
            dragRecorded_ = false;
            documentChanged();
        }
        dimensionDrag_ = -1;
        ForgeCad::SolveResult attachmentResult;
        QVector<ForgeCad::PointTarget> snapped;
        if (dragRecorded_ && (lastSnapExternal_ || lastSnapKind_ == SnapKind::Intersection) && geometrySnap_ && activeSketchObject()) {
            auto &sketch = sketches_[activeSketch_]; const auto before = sketch;
            if (pointDragActive_) snapped = targetsAt(sketch,pointDragPosition_);
            else if (draggingControlPoint_ && draggingPointKind_ == EditablePointKind::Control
                && draggingCurveIndex_ >= 0 && draggingControlIndex_ >= 0)
                snapped.append({{1,draggingCurveIndex_,draggingControlIndex_},sketch.curves[draggingCurveIndex_].controlPoints[draggingControlIndex_]});
            QVector<ConstraintRef> excluded;
            for (const auto &target : snapped) excluded.append(target.point);
            const auto &cache = sketchReferenceCache();
            const auto intersection = lastSnapKind_ == SnapKind::Intersection
                ? ForgeCad::snapIntersection(lastSnapPoint_, sketch, cache, ForgeCad::sketchConnectionTolerance(), excluded)
                : ForgeCad::IntersectionSnap();
            for (const auto &target : snapped) if (!isLinkedSketchEntity(sketch,target.point.kind,target.point.element)) {
                // I rami che si muovono insieme non diventano sorgenti dello
                // snap l'uno dell'altro: conservare la coppia ferma di appoggio.
                const auto attachment=ForgeCad::pointAttachment(target.position,sketch,cache,
                    ForgeCad::sketchConnectionTolerance(),originSnap_,excluded);
                if (attachment.priority>=3 && intersection.found && pointDistance(target.position, intersection.point) <= ForgeCad::sketchConnectionTolerance()
                    && ForgeCad::constrainIntersection(sketch, target.point, intersection, cache, sketches_, extrusions_)) continue;
                recordPointCoincidences(sketch,target.point,target.position);
            }
            attachmentResult = ForgeCad::solveSketch(sketch);
            if (!attachmentResult.ok) sketch = before;
        }
        pointDragActive_ = false;
        circleRadiusDrag_=-1;
        bodyDragSegment_ = -1;
        if (dragRecorded_) {
            const QString dragError = buildDiagnosticError_;
            const auto dragDiagnostic = buildDiagnostic_;
            if (activeSketchObject() && activeSketch_ < dragSnapshot_.sketches.size()) {
                const auto &before = dragSnapshot_.sketches.at(activeSketch_);
                remapSketchReferences(activeSketch_, {}, {}, {}, &before);
            }
            sketchEdited();
            if (!attachmentResult.ok && activeSketchObject()) {
                showSketchSolveFailure(*activeSketchObject(), attachmentResult, snapped);
                showStatus(attachmentResult.error);
            } else if (!dragError.isEmpty() && buildDiagnosticError_.isEmpty()) {
                showBuildDiagnostic(dragError, dragDiagnostic);
            }
        }
        dragRecorded_ = false;
        draggingControlPoint_ = false;
        draggingCurveIndex_ = -1;
        draggingControlIndex_ = -1;
        draggingPointKind_ = EditablePointKind::Control;
    }
    QWidget::mouseReleaseEvent(event);
}

void CadViewport::leaveEvent(QEvent *event) {
    hoverSketchArea(-1);
    if (sectionHover_ != SectionHandle::None && sectionDrag_ == SectionHandle::None) {
        sectionHover_ = SectionHandle::None;
        unsetCursor();
        update();
    }
    if (hover_.kind != SceneObjectKind::None || sketchHover_.kind >= 0 || trimPartHover_ >= 0
        || sketchReferenceHoverSource_.kind >= 0 || refHoverValid_ || hoverEdgeFace_ >= 0) {
        if (hoverEdgeFace_ >= 0) {
            hoverEdgeFace_ = -1;
            hoverFaceEdges_.clear();
        }
        refHoverValid_ = false;
        sketchReferenceHoverSource_ = {}; sketchReferenceHoverLabels_.clear();
        hover_ = {};
        sketchHover_ = {};
        trimPartHover_ = -1;
        unsetCursor();
        update();
    }
    QWidget::leaveEvent(event);
}

void CadViewport::wheelEvent(QWheelEvent *event) {
    if (assemblyDrag_.index >= 0) return;
    if (!wheelZoomEnabled_) { event->ignore(); return; }
    const auto at = renderMetrics_.running() ? ForgeCad::RenderMetrics::Clock::now()
                                             : ForgeCad::RenderMetrics::Clock::time_point{};
    if (wheelZoom_.wheel(*event)) {
        if (at != ForgeCad::RenderMetrics::Clock::time_point{}
            && (event->angleDelta().y() || event->pixelDelta().y()))
            renderMetrics_.cameraInput(ForgeCad::CameraInput::Zoom, at);
        camera_.autoFit_ = false;
        event->accept();
    } else event->ignore();
}

void CadViewport::setAssemblyGizmoEnabled(bool enabled) {
    if (!enabled) cancelAssemblyDrag();
    assemblyGizmoEnabled_=enabled;
    assemblyGizmo_={};
    update();
}

void CadViewport::rememberAssemblyPivot(int index,const QPoint &pixel,const FaceHit &hit) {
    if (!assemblyGizmoEnabled_) return;
    QVector3D origin,ray;
    viewRay(pixel,origin,ray);
    assemblyGizmo_.source=extrusions_.at(index).forgeBody;
    assemblyGizmo_.face=hit.face;
    assemblyGizmo_.pivot=origin+ray.normalized()*float(hit.distance);
}

bool CadViewport::layoutAssemblyGizmo() {
    const int i=selection_.index;
    if (selection_.kind!=SceneObjectKind::Extrusion || i<0 || i>=extrusions_.size()) {
        assemblyGizmo_.source.reset();
        return false;
    }
    if (sectionHandlesAvailable() || !assemblyGizmoEnabled_ || !assemblyDocument_ || documentReadOnly_ || sketchMode_ || interactionLocked_
        || refPicking_ || edgePicking_ || previewCallback_ || renderMaterialsActive() || spatialAdd_
        || !selectedObjects_.isEmpty() || !isBodyDrawn(i) || !extrusions_.at(i).forgeBody
        || (!preview_.key.isEmpty() && assemblyDrag_.index<0)) return false;
    auto &g=assemblyGizmo_;
    const auto &body=extrusions_.at(i);
    if (!body.suppressed && body.move.mate.kind==MateKind::Fixed) return false;
    const int face=selectedFace_.body==i ? selectedFace_.hit.face : -1;
    if (g.source!=body.forgeBody || g.face!=face) {
        const auto &mesh=body.display;
        if (mesh.vertices.isEmpty()) return false;
        QVector3D lo=mesh.vertices.first(),hi=lo;
        for (const auto &v:mesh.vertices)
            for (int k=0;k<3;++k) { lo[k]=std::min(lo[k],v[k]); hi[k]=std::max(hi[k],v[k]); }
        g.source=body.forgeBody;
        g.face=face;
        g.pivot=(lo+hi)*.5f;
    }
    if (assemblyDrag_.handle>=0) return true;
    return layoutAxisGizmo(g);
}

bool CadViewport::layoutAxisGizmo(AxisGizmo &g, int primary) const {
    g.center=projectWorldPoint(g.pivot);
    g.scale=surfacePoleDragVector({0,0},{0,80}).length()/80.;
    if (!std::isfinite(g.scale) || g.scale<=0 || !rect().contains(g.center.toPoint())) return false;
    QPointF basis[3];
    g.normalAxis=primary;
    // In caso di sovrapposizione sullo schermo sposta solo le frecce bloccate.
    const std::array<int,3> order = primary<0 ? std::array<int,3>{0,1,2}
        : std::array<int,3>{primary,(primary+1)%3,(primary+2)%3};
    for (int i=0;i<3;++i) {
        const int k=order[i];
        const auto p=projectWorldPoint(g.pivot+float(80*g.scale)*g.axes[k])-g.center;
        basis[k]=p/80.;
        const double length=std::hypot(p.x(),p.y());
        g.unitsPerPixel[k]=g.scale*(length<9 ? 1 : 80/length);
        auto direction=length<9 ? QPointF(.707,-.707) : p/length;
        for (int j=0;j<i;++j) {
            const auto prior=(g.arrows[order[j]]-g.center)/82.;
            if (QPointF::dotProduct(prior,direction)>.97)
                direction=.90*direction+.44*QPointF(-direction.y(),direction.x());
        }
        g.arrows[k]=g.center+82*direction;
    }
    for (int k=0;k<3;++k) {
        auto u=basis[(k+1)%3], v=basis[(k+2)%3];
        // Mantieni afferrabile anche l'anello visto di taglio.
        const double det=u.x()*v.y()-u.y()*v.x();
        if (std::abs(det)<.24) {
            const double offset=(det<0 ? -.24 : .24)-det;
            const auto old=u;
            u+=offset*QPointF(v.y(),-v.x());
            v+=offset*QPointF(-old.y(),old.x());
        }
        auto &ring=g.rings[k];
        ring.resize(65);
        for (int j=0;j<=64;++j) {
            const double t=j*M_PI/32.;
            ring[j]=g.center+(46+3*k)*(std::cos(t)*u+std::sin(t)*v);
        }
    }
    return true;
}

int CadViewport::assemblyHandleAt(const QPointF &point) {
    return layoutAssemblyGizmo() ? assemblyGizmo_.handleAt(point) : -1;
}

int CadViewport::AxisGizmo::handleAt(const QPointF &point,bool translate,bool rotate) const {
    const auto &g=*this;
    int handle=-1;
    double best=7;
    const auto test=[&](QPointF a,QPointF b,int h) {
        const auto d=b-a;
        const double length=QPointF::dotProduct(d,d);
        if (length<1e-8) return;
        const double t=std::clamp(QPointF::dotProduct(point-a,d)/length,0.,1.);
        const auto e=point-a-t*d;
        const double distance=std::hypot(e.x(),e.y());
        if (distance<best) { best=distance; handle=h; }
    };
    if (translate && normalAxis>=0) {
        const auto tip=g.arrows[normalAxis];
        test(g.center+.16*(tip-g.center),tip,normalAxis);
        if (best<=3.) return normalAxis; // Lo stelo attivo è disegnato sopra gli anelli.
    }
    for (int k=0;k<3;++k) {
        if (translate && k!=normalAxis) test(g.center+.16*(g.arrows[k]-g.center),g.arrows[k],k);
        if (!rotate) continue;
        const auto &ring=g.rings[k];
        for (int j=1;j<ring.size();++j) test(ring[j-1],ring[j],3+k);
    }
    return handle;
}

double CadViewport::AxisGizmo::translation(int axis,const QPointF &pixels) const {
    return QPointF::dotProduct(pixels,(arrows[axis]-center)/82.)*unitsPerPixel[axis];
}

double CadViewport::AxisGizmo::rotation(int axis,const QPointF &from,const QPointF &to) const {
    const auto &ring=rings[axis];
    const auto u=ring[0]-center,v=ring[16]-center;
    const auto angle=[&](QPointF p) {
        p-=center;
        return std::atan2(u.x()*p.y()-u.y()*p.x(),p.x()*v.y()-p.y()*v.x());
    };
    return std::remainder(angle(to)-angle(from),2*M_PI);
}

void CadViewport::drawAssemblyGizmo(QPainter &painter) {
    if (!layoutAssemblyGizmo()) return;
    const QPointF offset=assemblyDrag_.handle>=0 && preview_.valid
        ? projectWorldPoint(assemblyDrag_.pivot)-assemblyGizmo_.center : QPointF{};
    assemblyGizmo_.draw(painter,assemblyDrag_.handle,offset);
}

void CadViewport::AxisGizmo::draw(QPainter &painter,int active,QPointF offset) const {
    const auto &g=*this;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(offset);
    const QColor colors[]={QColor("#f05251"),QColor("#38c878"),QColor("#499bff")};
    const QColor outline(16,26,43,200);
    auto color=[&](int h) {
        if (!g.enabled(h)) return QColor("#929ba6");
        return active==h ? QColor("#ffd453") : colors[h%3];
    };
    for (int i=0;i<3;++i) {
        painter.setPen(QPen(outline,4.5));
        painter.drawPolyline(g.rings[i]);
        painter.setPen(QPen(color(i+3),2.5));
        painter.drawPolyline(g.rings[i]);
    }
    auto font=painter.font();
    font.setBold(true);
    font.setPixelSize(11);
    painter.setFont(font);
    for (int i=0;i<3;++i) {
        const auto tip=g.arrows[i],u=(tip-g.center)/82.,v=QPointF(-u.y(),u.x());
        painter.setPen(QPen(outline,6,Qt::SolidLine,Qt::RoundCap));
        painter.drawLine(g.center,tip-6*u);
        painter.setPen(QPen(color(i),3,Qt::SolidLine,Qt::RoundCap));
        painter.drawLine(g.center,tip-6*u);
        painter.setBrush(color(i));
        painter.setPen(QPen(outline,1));
        painter.drawPolygon(QPolygonF{tip,tip-13*u+6*v,tip-13*u-6*v});
        const auto label=tip+11*u;
        painter.setBrush(outline);
        painter.setPen(QPen(color(i),1.5));
        painter.drawEllipse(label,9,9);
        painter.setPen(Qt::white);
        painter.drawText(QRectF(label-QPointF(9,9),QSizeF(18,18)),Qt::AlignCenter,QString("XYZ").mid(i,1));
    }
    painter.setPen(QPen(outline,2));
    painter.setBrush(Qt::white);
    painter.drawEllipse(g.center,5,5);
    painter.restore();
}

// Un solo aggiornamento pendente, sempre con l'ultima posizione del mouse.
void CadViewport::queueAssemblyMove(const QPoint &pixel) {
    auto &drag=assemblyDrag_;
    drag.pending=pixel;
    if (drag.queued) return;
    if (!drag.frame.isValid() || drag.frame.elapsed()>=16) {
        drag.frame.start();
        moveAssemblyDrag(pixel,false);
        return;
    }
    drag.queued=true;
    const auto serial=assemblyMoveSerial_;
    QTimer::singleShot(std::max(0,int(16-drag.frame.elapsed())),this,[this,serial] {
        if (serial!=assemblyMoveSerial_ || assemblyDrag_.index<0 || !assemblyDrag_.queued) return;
        assemblyDrag_.queued=false;
        assemblyDrag_.frame.start();
        moveAssemblyDrag(assemblyDrag_.pending,false);
    });
}

void CadViewport::setAssemblyDragMode(bool active) {
    cancelAssemblyDrag();
    assemblyDragMode_ = active;
    showStatus(active ? QStringLiteral("Assieme · trascina per spostare, Maiusc per ruotare, Esc per annullare.") : QString());
}

void CadViewport::cancelAssemblyDrag() {
    if (assemblyDrag_.index < 0) return;
    assemblyDrag_ = {};
    clearPreview();
    unsetCursor();
    showStatus(QStringLiteral("Spostamento annullato."));
}

bool CadViewport::beginAssemblyDrag(const QPoint &pixel, bool rotate,int handle) {
    if (sketchMode_ || interactionLocked_ || documentReadOnly_ || refPicking_ || edgePicking_ || spatialAdd_
        || previewCallback_ || !preview_.key.isEmpty() || trimPartPickFinished_ || sketchPickCallback_) return false;
    ++assemblyMoveSerial_;
    int index=-1;
    FaceHit hit;
    hit.distance=std::numeric_limits<double>::max();
    if (handle>=0) {
        index=selection_.index;
        hit.face=assemblyGizmo_.face;
    } else {
        for (int i:resultBodiesBefore(-1)) {
            if (!isBodyDrawn(i)) continue;
            FaceHit candidate;
            if (pickBodyFace(i,pixel,candidate) && candidate.distance<hit.distance) {
                index=i;
                hit=candidate;
            }
        }
        if (index<0) return false;
        if (assemblyGizmoEnabled_) {
            selectObject(SceneObjectKind::Extrusion,index);
            selectedFace_={index,hit};
            rememberAssemblyPivot(index,pixel,hit);
        }
    }
    if (extrusions_.at(index).move.mate.kind==MateKind::Fixed && !extrusions_.at(index).suppressed) {
        showStatus("Componente fisso · 0 GDL");
        return true;
    }
    if (hit.face>=0 && beginFlexibleDrag(index,hit.face,pixel,rotate,handle>=0 ? -1. : hit.distance)) {
        if (assemblyDrag_.index>=0) {
            assemblyDrag_.handle=handle;
            assemblyDrag_.pivot=assemblyGizmo_.pivot;
        }
        return true;
    }
    const auto &body = extrusions_.at(index);
    // Gli appoggi sono fissi in questa modalità. Non inserire uno stadio
    // libero dopo un vincolo, altrimenti il nuovo risultato lo ignorerebbe.
    for (int i = 0; i < historyPosition(); ++i) {
        const auto &other = extrusions_.at(i);
        const auto &mate = other.move.mate;
        if (other.suppressed || mate.kind == MateKind::None) continue;
        if (mate.kind == MateKind::ClosedChain && body.move.mate.kind == MateKind::ClosedChain) continue;
        for (int r = 1; r < mate.refs.size(); ++r) {
            const auto &ref = mate.refs[r];
            if (ref.kind >= 3 && ref.kind <= 5 && ref.index >= 0 && ref.index < extrusions_.size()
                && extrusions_.at(ref.index).modelBodyId == body.modelBodyId) {
                showStatus(QStringLiteral("Appoggio fisso di %1 · trascina il componente mobile.").arg(other.name));
                return true;
            }
        }
        if (body.move.mate.kind == MateKind::None && other.modelBodyId == body.modelBodyId) {
            showStatus(QStringLiteral("Modifica il vincolo %1 nella storia del componente.").arg(other.name));
            return true;
        }
    }
    assemblyDrag_ = {index, pixel, body.forgeBody, rotate};
    assemblyDrag_.handle=handle;
    assemblyDrag_.pivot=assemblyGizmo_.pivot;
    assemblyDrag_.independent=withDependentBodies({index}).size()==1;
    if (assemblyDrag_.independent) ensureBodyDisplay(index);
    setCursor(Qt::ClosedHandCursor);
    moveAssemblyDrag(pixel,false);
    update();
    return true;
}

void CadViewport::moveAssemblyDrag(const QPoint &pixel, bool commit) {
    using namespace ForgeCad;
    const auto drag = assemblyDrag_;
    if (drag.index < 0) return;
    if (drag.index >= extrusions_.size() || extrusions_.at(drag.index).forgeBody != drag.source
        || documentReadOnly_ || interactionLocked_ || sketchMode_) return cancelAssemblyDrag();
    const auto &body = extrusions_.at(drag.index);
    const bool constrained = body.move.mate.kind != MateKind::None;
    ExtrusionObject candidate;
    AssemblyFreedom freedom;
    QString error;
    const auto delta = surfacePoleDragVector(drag.start,pixel);
    const auto pixels = pixel - drag.start;
    const bool moved = drag.handle>=0 ? !pixels.isNull() : pixels.manhattanLength() >= QApplication::startDragDistance();
    AssemblyMotion motion;
    if (moved) {
        motion.driverDegrees = pixels.x();
        if (!drag.rotate) motion.translation = {delta.x(),delta.y(),delta.z()};
        else {
            // La componente normale permette anche la rotazione
            // attorno a un asse visto di fronte.
            QVector3D origin, ray;
            viewRay(drag.start,origin,ray);
            const auto axis = surfacePoleDragVector({},QPoint(-pixels.y(),pixels.x())).normalized();
            const auto w = axis * float(std::hypot(pixels.x(),pixels.y())) - ray.normalized()*float(pixels.x());
            motion.rotation = (M_PI/180.) * Kernel::Vec3(w.x(),w.y(),w.z());
        }
    }
    if (moved && drag.handle>=0) {
        const auto &g=assemblyGizmo_;
        const int k=drag.handle%3;
        motion={};
        if (!drag.rotate) {
            motion.translation[k]=g.translation(k,pixels);
        } else {
            const auto radians=g.rotation(k,drag.start,pixel);
            motion.rotation[k]=radians;
            motion.driverDegrees=radians*180./M_PI;
        }
    }
    if (drag.handle>=0) assemblyDrag_.pivot=assemblyGizmo_.pivot;
    if (drag.flexible) return moveFlexibleDrag(motion,moved,commit);
    if (body.move.mate.kind == MateKind::ClosedChain) {
        auto chain = body.move.mate;
        int driver = 0;
        for (int i = 0; i < chain.chainAngles.size(); ++i)
            if (chain.refs.at(2*i+2).index == body.firstBody) driver = i;
        if (chain.chainAngles.isEmpty()) return cancelAssemblyDrag();
        const double degrees = moved ? motion.driverDegrees : 0;
        chain.chainAngles[driver] += degrees;
        if (commit) {
            assemblyDrag_ = {};
            unsetCursor();
        }
        if (degrees) error = positionClosedChain(chain,drag.index,!commit);
        if (!assemblyBatch_ && (!degrees || commit || !error.isEmpty())) clearPreview();
        showStatus(error.isEmpty() ? QStringLiteral("Catena chiusa · %1 GDL · angolo %2 · %3°")
                   .arg(chain.chainAngles.size()).arg(driver+1).arg(chain.chainAngles[driver]) : error);
        return;
    }
    Kernel::Transform3 previewPose;
    if (constrained) {
        candidate = body;
        auto &mate = candidate.move.mate;
        mate.legacyDirect = false;
        if (drag.handle>=3 && mate.kind==MateKind::Cam) motion.rotation={};
        if (!solveAssembly(mate,body.firstBody,drag.index,sketches_,extrusions_,previewPose,&error,freedom,&motion)) {
            if (commit) cancelAssemblyDrag();
            else clearPreview();
            showStatus(error);
            return;
        }
    } else {
        candidate.feature = BodyFeature::Transform;
        candidate.firstBody = drag.index;
        candidate.plane = body.plane;
        candidate.name = QStringLiteral("Posa libera %1").arg(extrusions_.size()+1);
        for (int i = 0; i < 3; ++i) candidate.move.translation[i] = motion.translation[i];
        if (drag.rotate) {
            const int x = std::abs(pixels.x()), y = std::abs(pixels.y());
            candidate.move.axis.index = y > 2*x ? 0 : x > 2*y ? 2 : 1;
            candidate.move.angle = candidate.move.axis.index == 0 ? pixels.y() : pixels.x();
            // Ruota il corpo libero attorno al punto afferrato.
            FaceHit hit;
            if (drag.handle>=3) {
                candidate.move.axis.index=drag.handle-3;
                candidate.move.angle=motion.driverDegrees;
            }
            if (drag.handle>=3 || pickBodyFace(drag.index,drag.start,hit)) {
                QVector3D origin, ray;
                viewRay(drag.start,origin,ray);
                const auto pick = drag.handle>=3 ? assemblyGizmo_.pivot : origin + ray.normalized() * float(hit.distance);
                const Kernel::Vec3 pivot(pick.x(),pick.y(),pick.z());
                Kernel::Vec3 axis;
                axis[candidate.move.axis.index] = 1;
                const auto rotation = Kernel::Transform3::rotation({},axis,candidate.move.angle*M_PI/180.);
                const auto offset = pivot - rotation.applyToVector(pivot);
                for (int i = 0; i < 3; ++i) candidate.move.translation[i] = offset[i];
            }
        }
    }
    QString info = freedom.text();
    const auto &mate = candidate.move.mate;
    if (mate.kind == MateKind::Screw || mate.kind == MateKind::Cam)
        info += QStringLiteral(" · comando orizzontale %1°").arg(mate.angle);
    if (mate.kind == MateKind::Slot) info += QStringLiteral(" · corsa %1%").arg(mate.offset,0,'f',1);
    const bool changed = moved && (norm(motion.translation)>0 || norm(motion.rotation)>0 || motion.driverDegrees!=0) && (!constrained || previewKey(body,drag.index) != previewKey(candidate,drag.index));
    if (commit) {
        assemblyDrag_ = {};
        unsetCursor();
        if (changed && constrained && isVisible() && historyPosition()==extrusions_.size()
            && canRebuildAssembly(documentState(),{drag.index})) {
            queueAssemblyBuild(drag.index,drag.index,[candidate,index=drag.index,quality=tessellationQuality_]
                               (DocumentState &state) -> QString {
                state.extrusions[index]=candidate;
                const auto issue=rebuildAssemblyHistory(state,{index},quality);
                if (!issue.isEmpty()) return issue;
                return state.extrusions.at(index).forgeBody ? QString{} : QStringLiteral("Geometria della posa mancante");
            });
            return;
        }
        if (changed) error = constrained ? updateBody(drag.index,candidate) : createBody(candidate,{drag.index});
        clearPreview();
    } else if (changed && drag.independent && !body.display.vertices.isEmpty()) {
        if (constrained) {
            Kernel::Transform3 initial;
            if (!assemblyPlacement(body.move.mate,body.firstBody,drag.index,sketches_,extrusions_,initial,&error)) {
                clearPreview();
                showStatus(error);
                return;
            }
            previewPose=previewPose*initial.inverted();
        } else {
            const auto &m=candidate.move;
            previewPose=Kernel::Transform3::translation({m.translation[0],m.translation[1],m.translation[2]});
            if (m.angle!=0) {
                Kernel::Vec3 axis;
                axis[m.axis.index]=1;
                previewPose=previewPose*Kernel::Transform3::rotation({},axis,m.angle*M_PI/180.);
            }
        }
        if (drag.handle>=0) {
            const auto &v=assemblyGizmo_.pivot;
            const auto p=previewPose.applyToPoint({v.x(),v.y(),v.z()});
            assemblyDrag_.pivot=QVector3D(p.x(),p.y(),p.z());
        }
        preview_.key="assembly-motion";
        preview_.replaced={drag.index};
        preview_.definition.feature=BodyFeature::Transform;
        preview_.valid=preview_.sceneResult=true;
        preview_.assemblyModels.clear();
        preview_.display=assemblyDisplay(body.display,previewPose,
                                         bgfxSurface_ ? &preview_.assemblyModels : nullptr);
        update();
    } else if (changed) requestPreview(candidate,constrained ? drag.index : -1);
    else clearPreview();
    showStatus(error.isEmpty() ? info : error);
}

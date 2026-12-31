#include "cad_gpu_mesh.h"
#include "cad_sketch_regions.h"
#include "forgeCad2026_viewport_internal.h"
#include "forgeCad2026_ribbon_preview.h"
#include "cad_memory.h"
#include "cad_mesh_heap.h"
#include <QGraphicsDropShadowEffect>
#include <QApplication>


void CadViewport::calculateShapeAnalysis(const std::function<void()> &work) { runWhileResponsive(work); }

void CadViewport::clearShapeAnalysis() { shapeAnalysisBody_ = -1; shapeAnalysisMode_ = -1; shapeAnalysisFace_ = -1; shapeAnalysisFaceDisplay_ = {}; shapeAnalysis_ = {}; update(); }

CadViewport::CadViewport(QWidget *parent) : QWidget(parent) {
    // Un solo campionamento per applicazione, anche con documenti nascosti.
    // Il timer vive sul thread GUI e non tocca gli snapshot dei worker.
    static QPointer<QTimer> pressureTimer;
    if (!pressureTimer) {
        const auto refresh = [] {
            try {
                ForgeCad::Kernel::updateCacheMemory(ForgeCad::availableMemoryBytes());
            } catch (const std::bad_alloc &) {
                ForgeCad::Kernel::updateCacheMemory(1);
            }
            const auto before = ForgeCad::Kernel::cacheUsage();
            ForgeCad::Gui::FeaturePreviewBuilder::trimPreparedPreviews();
            // Al prossimo evento anche le viste nascoste hanno rilasciato le
            // copie. Evita il costo di malloc_trim per piccole oscillazioni.
            constexpr std::size_t threshold = 16u * 1024 * 1024;
            if (before.trimPreviews() && before.previews() >= threshold) {
                QTimer::singleShot(0, qApp, [bytes = before.previews()] {
                    if (ForgeCad::Kernel::cacheUsage().previews() <= bytes - threshold)
                        ForgeCad::releaseUnusedHeapMemory();
                });
            }
        };
        refresh();
        pressureTimer = new QTimer(qApp);
        pressureTimer->setObjectName(QStringLiteral("ForgeCAD.cacheMemory"));
        pressureTimer->callOnTimeout(refresh);
        pressureTimer->start(1000);
    }
    connect(pressureTimer.data(), &QTimer::timeout, this, &CadViewport::trimPreviewCache);
    initializeRenderSurface();
    ForgeCad::setDisplayLengthUnit(lengthUnit_, this);
    wheelZoom_.scale = [this] { return 1.0 / camera_.zoom_; };
    wheelZoom_.limits = [this] {
        float minimum=0,maximum=0;zoomLimits(minimum,maximum);
        return std::pair<double,double>{1.0/maximum,1.0/minimum};
    };
    wheelZoom_.apply = [this](double scale,const QPointF &anchor) {
        camera_.autoFit_=false;applyWheelZoom(1.0/scale,anchor);
    };
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setProperty("planeNormalsOnHover", true); // preferenza di visualizzazione, non del documento

    setMinimumSize(640, 420);
    // I tre piani standard hanno sempre la stessa misura. Per migrare le
    // impostazioni precedenti usa la scala del piano frontale, che era il
    // riferimento visivo principale, quando la nuova chiave non esiste.
    QSettings settings;
    sceneLights_ = ForgeCad::loadSceneLights(settings, lightingPreset_);
    const double sharedPlaneScale = qBound(
        0.05, settings.value(QStringLiteral("view/planeScale"),
                             settings.value(QStringLiteral("view/planeScale0"), 1.0)).toDouble(), 20.0);
    for (double &scale : referencePlaneScales_) scale = sharedPlaneScale;
}

CadViewport::~CadViewport() {
    stopWheelZoom();
    invalidatePreviewLines();
    clearFeatureHandle();
    cancelPreviewJob();
    cancelFeatureHighlightJobs();
    if (pickCacheCancellation_) pickCacheCancellation_->store(true, std::memory_order_relaxed);
    // I pannelli figli si deregistrano dal compositore: devono sparire
    // mentre i membri del viewport esistono ancora, prima della classe base.
    QVector<ForgeCad::RibbonPreview *> ribbons;
    for (QObject *child : children()) if (auto *ribbon = dynamic_cast<ForgeCad::RibbonPreview *>(child)) ribbons.append(ribbon);
    qDeleteAll(ribbons);
    qDeleteAll(findChildren<QDialog *>(QString(), Qt::FindDirectChildrenOnly));
    // I framebuffer vanno distrutti con il loro contesto corrente.
    // Il contesto puo' emettere aboutToBeDestroyed dal distruttore della
    // classe base, quando i nostri membri non esistono piu'.
    if (context()) disconnect(context(), nullptr, this, nullptr);
    makeCurrent();
    displayCache_.clear();
    overlayRenderer_.clear();
    glassCompositor_.clearResources();
    sceneRenderer_.clearResources();
    gpuPicker_.clearResources();
    surfacePoleVisibility_.clearResources();
    doneCurrent();
    delete annotationSurface_;
    delete bgfxSurface_;
    delete glPaintDevice();
}

void CadViewport::setDisplayMode(int mode) { displayMode_ = mode; update(); }

void CadViewport::setHiddenEdgesVisible(bool visible) { hiddenEdgesVisible_ = visible; update(); }

void CadViewport::setTopologyIdsVisible(bool visible) {
    topologyIdsVisible_ = visible;
    if (!visible) {
        topologyHighlightBody_ = topologyHighlightEdge_ = topologyHighlightFace_ = -1;
    }
    update();
}

void CadViewport::setLightingPreset(int preset) {
    lightingPreset_ = qBound(0, preset, 2);
    QSettings settings;
    setSceneLights(ForgeCad::loadSceneLights(settings, lightingPreset_));
}

void CadViewport::setSceneLights(const ForgeCad::SceneLights &lights) {
    sceneLights_ = lights;
    update();
}

void CadViewport::setGeometrySnap(bool enabled) { geometrySnap_ = enabled; update(); }

bool CadViewport::geometrySnap() const { return geometrySnap_; }

void CadViewport::setGridSnap(bool enabled) { gridSnap_ = enabled; update(); }

bool CadViewport::gridSnap() const { return gridSnap_; }

void CadViewport::setConstraintMode(int mode) { constraintMode_ = mode; }

void CadViewport::setLineLength(double length) { lineLength_ = qMax(0.0, length); update(); }

void CadViewport::setLineAngle(double angle) { lineAngle_ = angle; update(); }

void CadViewport::setPolygonSides(int sides) { polygonSides_ = qBound(3, sides, 64); }

void CadViewport::setTessellationQuality(int quality) {
    ScopedWork work(workCallback_, QStringLiteral("Aggiornamento della qualita' della scena..."));
    const int previousQuality=tessellationQuality_;
    struct MeshBytes { quint64 cpu=0, gpu=0; };
    const auto meshBytes=[this] {
        MeshBytes result;
        for(const auto &body:extrusions_) {
            result.cpu+=quint64(body.display.vertexStorageBytes());
            const auto view = ForgeCad::GpuFaceView::from(body.display.vertices, body.display.normals);
            result.gpu += view.indices ? 2 * view.points * sizeof(QVector3D) + view.indexBytes()
                : quint64(body.display.vertices.size()+body.display.normals.size())*sizeof(QVector3D);
        }
        return result;
    };
    const auto previousBytes=meshBytes();
    tessellationQuality_ = qBound(0, quality, 2);
    for (SketchObject &sketch : sketches_) {
        for (CurveObject &curve : sketch.curves) ForgeCad::recalculateCurve(curve, tessellationQuality_);
    }
    QVector<int> requested;
    const bool eager=qEnvironmentVariableIntValue("FORGECAD_EAGER_MESH")==1;
    for (int index=0;index<extrusions_.size();++index)
        if (eager || isBodyDrawn(index)) requested.append(index);
    ensureBodyDisplays(requested);
    if(tessellationQuality_<previousQuality) {
        const auto currentBytes=meshBytes();
        const auto drop=[](quint64 oldBytes,quint64 bytes) { return oldBytes>bytes ? oldBytes-bytes : 0; };
        const auto reduction=std::max(drop(previousBytes.cpu,currentBytes.cpu),drop(previousBytes.gpu,currentBytes.gpu));
        // Anche a vista ferma/nascosta, le vecchie copie CPU non devono
        // restare vive nella cache GL. Gli snapshot Undo restano intatti.
        if(reduction>64ull*1024*1024 && context() && isValid()) {
            makeCurrent();displayCache_.clear();doneCurrent();
        }
        ForgeCad::NativeMemory::MeshHeapPolicy::reduced(reduction);
    }
    update();
}

void CadViewport::setWheelZoomEnabled(bool enabled) {
    wheelZoomEnabled_ = enabled;
    if (!enabled) stopWheelZoom();
}

quint64 CadViewport::renderedFrameSerial() const { return renderedFrameSerial_; }

void CadViewport::setExportMeshPreview(const BodyDisplay &display, bool quadrangular, bool limited) {
    exportMeshPreview_ = display;
    exportMeshPreviewQuadrangular_ = quadrangular;
    exportMeshPreviewLimited_ = limited;
    update();
}

void CadViewport::clearExportMeshPreview() {
    exportMeshPreview_ = {};
    exportMeshPreviewLimited_ = false;
    update();
}

void CadViewport::setLatticeTrialRegion(int source, QVector<QVector3D> outline) {
    if (latticeTrialSource_ != source) {
        latticeTrialDisplay_ = {};
        latticeTrialRetained_ = {};
    }
    latticeTrialSource_ = source;
    latticeTrialOutline_ = std::move(outline);
    update();
}

void CadViewport::setLatticeTrialPreview(BodyDisplay lattice, BodyDisplay retained) {
    latticeTrialDisplay_ = std::move(lattice);
    latticeTrialRetained_ = std::move(retained);
    update();
}

void CadViewport::clearLatticeTrialPreview() {
    latticeTrialDisplay_ = {};
    latticeTrialRetained_ = {};
    setLatticeTrialRegion(-1, {});
}

QImage CadViewport::panelBackdropFrame() {
    if (panelBackdropSerial_ != renderedFrameSerial_ || panelBackdropCache_.isNull()) {
        panelBackdropCache_ = grabFramebuffer();
        // grabFramebuffer puo' provocare un paintGL: registra il seriale
        // dopo la lettura per non considerare la cattura un nuovo frame.
        panelBackdropSerial_ = renderedFrameSerial_;
    }
    return panelBackdropCache_;
}

void CadViewport::zoomIn() { setZoom(camera_.zoom_ * 0.85f); }

void CadViewport::zoomOut() { setZoom(camera_.zoom_ / 0.85f); }

void CadViewport::resetZoom() { fitAll(); }

void CadViewport::fitAll() {
    fitView(sceneGeometryPoints());
    camera_.autoFit_ = true;
}

void CadViewport::setPanKey(int key) { panKey_ = key; panKeyHeld_ = false; }

int CadViewport::panKey() const { return panKey_; }

void CadViewport::setReferencePlanesVisible(bool visible) { referencePlanesVisible_ = visible; update(); }

void CadViewport::setPlaneVisible(int plane, bool visible) {
    if (plane < 0 || plane >= 3) return;
    planeVisible_[plane] = visible;
    update();
}

const BackgroundSettings &CadViewport::background() const { return background_; }

void CadViewport::setBackground(const BackgroundSettings &background) { background_ = background; update(); }

void CadViewport::setStatusCallback(std::function<void(const QString &)> callback) { statusCallback_ = std::move(callback); }

void CadViewport::setGridVisible(bool visible) { gridVisible_ = visible; update(); }

void CadViewport::setSketchConstructionVisible(bool visible) {
    if (sketchConstructionVisible_ == visible) return;
    sketchConstructionVisible_ = visible;
    sceneBoundsDirty_ = true;
    sketchReferenceCacheValid_ = false;
    refHoverValid_ = false;
    hover_ = {};
    sketchHover_ = {};
    dimensionHover_ = {};
    update();
}

bool CadViewport::sketchConstructionVisible() const { return sketchConstructionVisible_; }


void CadViewport::setAxisLength(double length) { axisLength_ = qBound(0.1, length, 100.0); update(); }

double CadViewport::axisLength() const { return axisLength_; }

double CadViewport::axisDisplayLength() const {
    return double(camera_.zoom_) * 0.22 * axisLength_ / kDefaultAxisLength;
}

void CadViewport::setAxesVisible(bool visible) { axesVisible_ = visible; update(); }

bool CadViewport::axesVisible() const { return axesVisible_; }

void CadViewport::setAxesOnTop(bool onTop) { axesOnTop_ = onTop; update(); }

bool CadViewport::axesOnTop() const { return axesOnTop_; }

QColor CadViewport::featureHighlightColor() const { return featureHighlightColor_; }

void CadViewport::setFeatureHighlightColor(const QColor &color) {
    featureHighlightColor_ = color.isValid() ? color : kSelectionColor;
    update();
}

void CadViewport::setFaceEdgeWidth(double width) {
    faceEdgeWidth_ = std::isfinite(width) ? qBound(kMinFaceEdgeWidth, width, kMaxFaceEdgeWidth) : kMinFaceEdgeWidth;
    update();
}

void CadViewport::setSketchBodyOpacity(double opacity) { sketchBodyOpacity_ = qBound(0.05, opacity, 1.0); update(); }

double CadViewport::sketchBodyOpacity() const { return sketchBodyOpacity_; }

void CadViewport::setSketchViewUnlocked(bool unlocked) {
    if (unlocked == sketchViewUnlocked_) return;
    stopWheelZoom();
    if (unlocked) {
        if (!sketchMode_) return;
        sketchCamera_ = {camera_.yaw_, camera_.pitch_, camera_.roll_, camera_.zoom_, camera_.panX_, camera_.panY_, sketchViewRotated_};
        sketchViewUnlocked_ = true;
        hasPendingPoint_ = false;
        curveControlPoints_.clear();
        showStatus(QStringLiteral("Trascina nella vista per ruotarla e vedere da che parte va la funzione; alla chiusura torna la vista dello schizzo"));
    } else {
        sketchViewUnlocked_ = false;
        if (sketchMode_) {
            camera_.yaw_ = sketchCamera_.yaw;
            camera_.pitch_ = sketchCamera_.pitch;
            camera_.roll_ = sketchCamera_.roll;
            camera_.zoom_ = sketchCamera_.zoom;
            camera_.panX_ = sketchCamera_.panX;
            camera_.panY_ = sketchCamera_.panY;
            sketchViewRotated_ = sketchCamera_.rotated;
        }
    }
    update();
}

void CadViewport::alignViewToSketch() {
    const SketchObject *sketch = activeSketchObject();
    if (!sketch) return;
    const QPoint center(width() / 2, height() / 2);
    QPointF middle;
    const bool keep = !sketchViewRotated_ || rayToSketchPlane(center, middle);
    if (!sketchViewRotated_) middle = screenToSketchPoint(center);
    const ForgeCad::Kernel::Frame3 axes = ForgeCad::sketchAxes(*sketch);
    setViewFrame(QVector3D(float(axes.xDir().x()), float(axes.xDir().y()), float(axes.xDir().z())),
                 QVector3D(float(axes.zDir().x()), float(axes.zDir().y()), float(axes.zDir().z())));
    sketchViewRotated_ = false;
    if (keep) {
        // Nella vista allineata il centro dello schermo e' il punto -pan dello schizzo.
        camera_.panX_ = float(-middle.x());
        camera_.panY_ = float(-middle.y());
    } else {
        const QVector<QVector3D> points = sketchGeometryPoints(*sketch);
        fitView(points.isEmpty() ? sceneGeometryPoints() : points);
    }
    update();
}

void CadViewport::setOriginSnap(bool enabled) { originSnap_ = enabled; }

bool CadViewport::originSnap() const { return originSnap_; }

void CadViewport::setSelectionCallback(std::function<void(SceneSelection)> callback) {
    selectionCallback_ = std::move(callback);
}

void CadViewport::setSketchPickCallback(std::function<void(int)> callback) { sketchPickCallback_ = std::move(callback); }

void CadViewport::setSketchEntityPickCallback(std::function<void(int, int, int)> callback) {
    sketchEntityPickCallback_ = std::move(callback);
}

void CadViewport::setDocumentChangedCallback(std::function<void()> callback) {
    if (!callback) documentChangedCallback_ = {};
    else documentChangedCallback_ = [callback = std::move(callback)](DocumentChange) { callback(); };
}

void CadViewport::setDocumentChangeHandler(std::function<void(DocumentChange)> callback) {
    documentChangedCallback_ = std::move(callback);
}

void CadViewport::setPlaneContextCallback(std::function<void(int)> callback) {
    planeContextCallback_ = std::move(callback);
}

void CadViewport::setToolChangedCallback(std::function<void(DrawingTool)> callback) { toolChangedCallback_ = std::move(callback); }

void CadViewport::setSketchModeCallback(std::function<void(bool)> callback) {
    sketchModeCallback_ = std::move(callback);
}

void CadViewport::setRendererCallback(std::function<void(const QString &)> callback) {
    rendererCallback_ = std::move(callback);
}

void CadViewport::setWorkCallback(std::function<void(bool, const QString &, bool)> callback) {
    workCallback_ = std::move(callback);
}

int CadViewport::activeSketchIndex() const { return activeSketch_; }

bool CadViewport::sketchModeActive() const { return sketchMode_; }

void CadViewport::setEditBodyCallback(std::function<void(int)> callback) { editBodyCallback_ = std::move(callback); }

void CadViewport::setSurfacePoleOverlay(const QVector<QVector3D> &points,int u,int v,int selected,const QVector<std::array<int,3>> &grids){surfacePoleGrids_=grids;if(grids.isEmpty()&&u>0&&v>0)surfacePoleGrids_.append({0,u,v});surfacePoleOverlay_=points;surfacePoleU_=u;surfacePoleV_=v;surfacePoleSelected_=selected;if(points.isEmpty()){surfacePoleSelection_.clear();surfacePoleFollowers_.clear();if(context())makeCurrent();surfacePoleVisibility_.clearResources();if(context())doneCurrent();}update();}
QPointF CadViewport::surfacePoleScreen(int index)const{return index>=0&&index<surfacePoleOverlay_.size()?projectWorldPoint(surfacePoleOverlay_[index]):QPointF(-1e6,-1e6);}
QVector3D CadViewport::surfacePoleDragVector(const QPoint &from,const QPoint &to)const{QVector3D a,b,d;camera_.viewRay(from,size(),1,a,d);camera_.viewRay(to,size(),1,b,d);return b-a;}
void CadViewport::setSurfacePoleSelection(const QVector<int> &selected, const std::array<QVector3D,3> &axes, bool local, const QString &label) {
    surfacePoleSelection_.clear();
    surfacePoleGizmoOrigin_ = {};
    for (int i : selected) if (i >= 0 && i < surfacePoleOverlay_.size() && !surfacePoleSelection_.contains(i)) {
        surfacePoleSelection_.insert(i);
        surfacePoleGizmoOrigin_ += surfacePoleOverlay_[i];
    }
    if (!surfacePoleSelection_.isEmpty()) surfacePoleGizmoOrigin_ /= float(surfacePoleSelection_.size());
    surfacePoleAxes_ = axes;
    surfacePoleLocal_ = local;
    surfacePoleLabel_ = label;
    update();
}
QPointF CadViewport::surfacePoleGizmoCenter() const { return projectWorldPoint(surfacePoleGizmoOrigin_); }
QPointF CadViewport::surfacePoleAxisScreen(int axis) const {
    const QPointF center = surfacePoleGizmoCenter();
    if (axis < 0 || axis > 2) return center;
    const double length = std::max(1e-12f, surfacePoleDragVector({0,0},{0,70}).length());
    const auto direction = [&](int i) {
        QPointF d=projectWorldPoint(surfacePoleGizmoOrigin_ + surfacePoleAxes_[i]*float(length))-center;
        // Un asse normale allo schermo resta selezionabile in profondita'.
        if(std::hypot(d.x(),d.y())<10) d=i==1?QPointF(-1,-1):QPointF(1,-1);
        return d/std::hypot(d.x(),d.y());
    };
    const auto d=direction(axis);
    double pixels=70;
    // Se due assi si sovrappongono nella proiezione, distanziare le punte
    // mantiene selezionabile ciascuna freccia senza cambiare il vincolo 3D.
    for(int i=0;i<axis;++i) if(QPointF::dotProduct(d,direction(i))>.97) pixels=70+24*axis;
    return center + d*pixels;
}
int CadViewport::surfacePoleHandleAt(const QPointF &point) const {
    if (surfacePoleSelection_.isEmpty()) return -1;
    const QPointF center = surfacePoleGizmoCenter();
    if (std::hypot(point.x()-center.x(),point.y()-center.y()) <= 9) return 3;
    int best = -1; double nearest = 8;
    for (int axis = 0; axis < 3; ++axis) {
        const auto tip = surfacePoleAxisScreen(axis), d = tip-center;
        const double t = QPointF::dotProduct(point-center,d) / QPointF::dotProduct(d,d);
        if (t < .2 || t > 1.12) continue;
        const auto e = point - (center + std::clamp(t,0.0,1.0)*d);
        const double distance = std::hypot(e.x(),e.y());
        if (distance < nearest) { nearest=distance; best=axis; }
    }
    return best;
}
QVector3D CadViewport::surfacePoleAxisDragVector(int axis, const QPoint &from, const QPoint &to) const {
    if (axis < 0 || axis > 2) return surfacePoleDragVector(from,to);
    const double length = std::max(1e-12f, surfacePoleDragVector({0,0},{0,70}).length());
    const auto center = surfacePoleGizmoCenter();
    const auto projected = projectWorldPoint(surfacePoleGizmoOrigin_ + surfacePoleAxes_[axis]*float(length))-center;
    const double pixels = std::hypot(projected.x(),projected.y());
    const auto d = surfacePoleAxisScreen(axis)-center;
    const double along = QPointF::dotProduct(QPointF(to-from),d) / std::hypot(d.x(),d.y());
    return surfacePoleAxes_[axis]*float(along*length/(pixels<10 ? 70. : pixels));
}

void CadViewport::setReferenceMarks(const QVector<GeometryRef> &marks) {
    refMarks_ = marks;
    update();
}

void CadViewport::setReferenceListHighlight(QObject *owner, const QVector<GeometryRef> &refs) {
    if (refs.isEmpty()) { clearReferenceListHighlight(owner); return; }
    referenceListOwner_ = owner;
    referenceListMarks_ = refs;
    update();
}

void CadViewport::clearReferenceListHighlight(QObject *owner) {
    if (referenceListOwner_ && referenceListOwner_ != owner) return;
    referenceListOwner_.clear();
    referenceListMarks_.clear();
    update();
}

bool CadViewport::referenceListHighlighted(QObject *owner) const { return referenceListOwner_ == owner; }

void CadViewport::setMeasureOverlay(bool valid, const QVector3D &from , const QVector3D &to , const QString &label ) {
    measureValid_ = valid;
    measureFrom_ = from;
    measureTo_ = to;
    measureLabel_ = label;
    update();
}

void CadViewport::setDatumPreview(bool valid, const SketchFrame &frame, double size, int replaced) {
    datumPreviewValid_ = valid;
    datumPreviewFrame_ = frame;
    datumPreviewSize_ = size;
    datumPreviewIndex_ = replaced;
    update();
}

void CadViewport::clearDatumPreview() {
    datumPreviewValid_ = false;
    datumPreviewIndex_ = -1;
    refMarks_.clear();
    update();
}

double CadViewport::suggestedDatumOffset() const { return double(niceCeiling(0.25f * planeHalf())); }

void CadViewport::setInteractionLocked(bool locked) { interactionLocked_ = locked; }

bool CadViewport::interactionLocked() const { return interactionLocked_; }

void CadViewport::setSection(bool enabled, const QVector3D &point, const QVector3D &normal, bool caps,
                             bool showPlane, const QVector3D &tangent, QWidget *angleEditor,
                             int normalAxis, bool flipped) {
    section_.enabled = enabled && normal.lengthSquared() > 0.0f;
    section_.point = point;
    section_.normal = normal.lengthSquared() > 0.0f ? normal.normalized() : QVector3D(0, 0, 1);
    section_.caps = caps;
    section_.showPlane = showPlane;
    if (section_.angleEditor && section_.angleEditor != angleEditor) section_.angleEditor->hide();
    section_.angleEditor = angleEditor;
    if (angleEditor && (!section_.enabled || !showPlane)) angleEditor->hide();
    section_.normalAxis = std::clamp(normalAxis,0,2);
    section_.flipped = flipped;
    const QVector3D n = section_.normal;
    const QVector3D alongPlane = tangent - QVector3D::dotProduct(tangent, n) * n;
    const QVector3D reference = qAbs(n.x()) < 0.9f ? QVector3D(1, 0, 0) : QVector3D(0, 1, 0);
    section_.tangent = alongPlane.lengthSquared() > 1e-6f ? alongPlane.normalized()
        : (reference - QVector3D::dotProduct(reference, n) * n).normalized();
    if (!section_.enabled) resetSectionPivot();
    if (!section_.enabled || !showPlane) {
        if (sectionDrag_ != SectionHandle::None || sectionHover_ != SectionHandle::None) unsetCursor();
        sectionDrag_ = sectionHover_ = SectionHandle::None;
        sectionSnap_.reset();
    }
    update();
}

bool CadViewport::sectionEnabled() const { return section_.enabled; }

void CadViewport::clearFeatureHandle() {
    featureHandleDefinition_ = {};
    featureHandleChanged_ = {};
    featureHandleDragging_ = false;
    featureHandlePath_.clear();
    if (featureHandleBox_) featureHandleBox_->hide();
    unsetCursor();
    update();
}

ForgeCad::ExpressionSpinBox *CadViewport::createHandleEditor(const QString &name, int decimals) {
    auto *box = new ForgeCad::ExpressionSpinBox(this);
    box->hide();
    box->setObjectName(name);
    box->setDecimals(decimals);
    box->setKeyboardTracking(false);
    box->setButtonSymbols(QAbstractSpinBox::NoButtons);
#ifdef Q_OS_MACOS
    // Con NoButtons, bordo e padding QSS riducono a un pixel l'editor
    // interno su macOS. Lascia allo stile Qt la geometria del controllo.
    box->setStyleSheet(QStringLiteral(
        "QDoubleSpinBox, QDoubleSpinBox QLineEdit {"
        " background: #202b38; color: #ffcf86;"
        " selection-background-color: #ffcf86; selection-color: #202b38; }"));
    box->ensurePolished();
    box->adjustSize();
#else
    box->setStyleSheet(QStringLiteral(
        "QDoubleSpinBox { background: #202b38; color: #ffcf86; border: 1px solid #eea048;"
        " border-radius: 10px; padding: 5px 10px; }"
        "QDoubleSpinBox:focus { border-color: #ffcf86; }"));
    auto *shadow = new QGraphicsDropShadowEffect(box);
    shadow->setColor(QColor(0, 0, 0, 135));
    shadow->setBlurRadius(14);
    shadow->setOffset(0, 3);
    box->setGraphicsEffect(shadow);
#endif
    return box;
}

void CadViewport::setFeatureHandle(const ExtrusionObject &definition, std::function<void(double)> changed,
                                   const ForgeCad::DatumHandle *datum) {
    if (datum) {
        const auto display = [](const ForgeCad::Kernel::Vec3 &p) { return QVector3D(p.x(), p.y(), p.z()); };
        featureHandleOrigin_ = display(datum->origin);
        featureHandleAxis_ = display(datum->axis);
        featureHandleRadial_ = display(datum->radial);
    }
    featureHandleDefinition_ = definition;
    featureHandleChanged_ = std::move(changed);
    if (!featureHandleBox_) {
        featureHandleBox_ = createHandleEditor(QStringLiteral("featureHandleValue"), 6);
        featureHandleBox_->setFixedWidth(150);
        featureHandleBox_->onReturn = [this] { commitFeatureHandleValue(); };
        QObject::connect(featureHandleBox_, &QDoubleSpinBox::editingFinished, this, [this] { commitFeatureHandleValue(); });
        QObject::connect(featureHandleBox_, &QDoubleSpinBox::valueChanged, this, [this](double) {
            commitFeatureHandleValue();
        });
    }
    const bool angular = angularFeatureHandle();
    const bool plane = definition.feature == BodyFeature::DatumPlane;
    const bool linked = plane && definition.datum.hasOffsetPoint();
    const QSignalBlocker blocker(featureHandleBox_);
    featureHandleBox_->setReadOnly(linked);
    featureHandleBox_->setRange(angular && !plane ? -360.0 : 0.0, angular ? 360.0 : plane ? qMax(1e6, std::abs(featureHandleValue())) : 100000.0);
    featureHandleBox_->setAbsoluteInput(plane || !angular);
    featureHandleBox_->setLengthMeasurement(!angular);
    if (angular) featureHandleBox_->setSuffix(QStringLiteral(" °"));
    featureHandleBox_->setToolTip(linked
        ? QStringLiteral("Distanza associata. Rimuovi il punto nel pannello per modificare la quota.")
        : plane ? QStringLiteral("Quota assoluta. Trascina la freccia o usa Inverti il verso nel pannello.")
        : angular
        ? QStringLiteral("Quota con segno: un valore negativo inverte il verso. Invio applica il valore all'anteprima.")
        : QStringLiteral("Distanza assoluta. Per cambiare verso trascina la freccia oltre lo schizzo "
                         "o usa Inverti il verso nel pannello."));
    if (plane || !featureHandleBox_->hasFocus()) {
        const double value = featureHandleValue();
        featureHandleBox_->setValue(angular && !plane ? value : std::abs(value));
    }
    update();
}

bool CadViewport::angularFeatureHandle() const {
    return featureHandleDefinition_.feature == BodyFeature::Revolution
        || (featureHandleDefinition_.feature == BodyFeature::DatumPlane && featureHandleDefinition_.datum.mode == 5);
}

double CadViewport::featureHandleValue() const {
    if (featureHandleDefinition_.feature == BodyFeature::DatumPlane)
        return angularFeatureHandle() ? featureHandleDefinition_.datum.angle : featureHandleDefinition_.datum.distance;
    return featureHandleDefinition_.feature == BodyFeature::Revolution
        ? featureHandleDefinition_.revolveAngle : featureHandleDefinition_.distance;
}

void CadViewport::commitFeatureHandleValue() {
    if (!featureHandleChanged_ || !featureHandleBox_ || featureHandleBox_->isReadOnly()) return;
    const double previous = featureHandleValue();
    const double input = featureHandleBox_->value();
    const double value = featureHandleDefinition_.feature != BodyFeature::Revolution
        ? std::copysign(input, previous) : input;
    if (std::abs(value - previous) < 1e-10) return;
    const auto changed = featureHandleChanged_;
    changed(value);
}

QVector3D CadViewport::featureHandleSketchCenter(const ExtrusionObject &definition) const {
    const SketchObject &sketch = sketches_.at(definition.sketchIndex);
    QPointF chosen;
    if (sketchRegionsCenter(definition.sketchIndex, definition.sketchRegions, chosen)) return ForgeCad::sketchToDisplay(chosen, sketch);
    // Centro dell'ingombro del profilo nel suo piano, senza riferimenti
    // di costruzione che possono estendersi molto oltre il profilo.
    QPointF minimum, maximum;
    bool hasPoint = false;
    const auto include = [&](const QPointF &p) {
        if (!hasPoint) { minimum = maximum = p; hasPoint = true; }
        else {
            minimum.setX(qMin(minimum.x(), p.x()));
            minimum.setY(qMin(minimum.y(), p.y()));
            maximum.setX(qMax(maximum.x(), p.x()));
            maximum.setY(qMax(maximum.y(), p.y()));
        }
    };
    for (int i = 0; i < sketch.segments.size(); ++i) {
        if (sketch.isConstructionSegment(i)) continue;
        include(sketch.segments.at(i).first);
        include(sketch.segments.at(i).second);
    }
    for (const auto &curve : sketch.curves) {
        if (curve.construction) continue;
        for (const auto &p : curve.samples) include(p);
    }
    return ForgeCad::sketchToDisplay(hasPoint ? (minimum + maximum) * 0.5 : QPointF(), sketch);
}

bool CadViewport::featureHandleGeometry(QVector3D &origin, QVector3D &axis, QVector3D &radial) const {
    const auto &d = featureHandleDefinition_;
    if (!featureHandleChanged_) return false;
    if (d.feature == BodyFeature::DatumPlane) {
        origin = featureHandleOrigin_;
        axis = featureHandleAxis_;
        radial = featureHandleRadial_;
        return datumPreviewValid_ && !axis.isNull();
    }
    if (d.sketchIndex < 0 || d.sketchIndex >= sketches_.size()) return false;
    const auto &sketch = sketches_.at(d.sketchIndex);
    origin = featureHandleSketchCenter(d);
    const auto display = [](const ForgeCad::Kernel::Vec3 &p) { return QVector3D(p.x(), p.y(), p.z()); };
    if (d.feature == BodyFeature::Extrusion) {
        axis = display(ForgeCad::extrusionVector(sketch, 1.0)).normalized();
        radial = {};
        return true;
    }
    QPointF point, direction;
    QString error;
    if (d.revolveAxis == kRevolveAxisReference) {
        ForgeCad::ResolvedRef reference;
        if (!ForgeCad::resolveGeometryRef(d.revolveAxisRef, extrusions_.size(), sketches_, extrusions_, reference, &error)
            || !reference.hasLine || !ForgeCad::sketchLineFromWorld(sketch, reference.point, reference.direction, point, direction, &error)) return false;
    } else if (!ForgeCad::sketchRevolutionAxis(sketch, d.revolveAxis, point, direction, &error)) return false;
    axis = (ForgeCad::sketchToDisplay(point + direction, sketch) - ForgeCad::sketchToDisplay(point, sketch)).normalized();
    const auto axisPoint = ForgeCad::sketchToDisplay(point, sketch);
    const auto foot = axisPoint + axis * QVector3D::dotProduct(origin - axisPoint, axis);
    radial = origin - foot;
    if (radial.lengthSquared() < 1e-10f) {
        int side = ForgeCad::revolutionAreaSide(sketch, d.sketchRegions, point, direction, &error);
        const QPointF perpendicular(-direction.y(), direction.x());
        radial = (ForgeCad::sketchToDisplay(point + perpendicular, sketch) - axisPoint) * (side < 0 ? -1.0f : 1.0f);
    }
    radial.normalize();
    origin = foot;
    return true;
}

QVector3D CadViewport::featureHandleRadialAt(double degrees) const {
    return QQuaternion::fromAxisAndAngle(featureHandleAxis_, float(degrees)).rotatedVector(featureHandleRadial_);
}

bool CadViewport::featureHandleAt(const QPointF &position) const {
    if (!featureHandleChanged_ || featureHandleBox_->isReadOnly() || refPicking_ || edgePicking_ || documentReadOnly_) return false;
    for (int k = 1; k < featureHandlePath_.size(); ++k)
        if (distanceToSegment(position, featureHandlePath_[k - 1], featureHandlePath_[k]) <= 10) return true;
    return false;
}

void CadViewport::dragFeatureHandle(const QPointF &position) {
    if (!featureHandleChanged_) return;
    const QPointF delta = position - featureHandleLastMouse_;
    double value = featureHandleDragValue_;
    if (angularFeatureHandle()) {
        // Intersezione raggio/piano dell'arco: angolo incrementale senza salto a +/-180.
        QVector3D a, ray;
        viewRay(position.toPoint(), a, ray);
        const double denominator = QVector3D::dotProduct(ray, featureHandleAxis_);
        if (std::abs(denominator) > 0.08) {
            const QVector3D hit = a + ray * (QVector3D::dotProduct(featureHandleOrigin_ - a, featureHandleAxis_) / denominator);
            const QVector3D radial = hit - featureHandleOrigin_;
            if (radial.lengthSquared() > 1e-12f) {
                const double angle = std::atan2(QVector3D::dotProduct(featureHandleAxis_, QVector3D::crossProduct(featureHandleRadial_, radial)),
                                                QVector3D::dotProduct(featureHandleRadial_, radial)) * 180.0 / M_PI;
                if (featureHandleMouseAngleValid_) value += std::remainder(angle - featureHandleMouseAngle_, 360.0);
                featureHandleMouseAngle_ = angle;
                featureHandleMouseAngleValid_ = true;
            }
        } else {
            const QPointF tip = projectWorldPoint(featureHandleOrigin_ + featureHandleRadius_ * featureHandleRadialAt(value));
            QPointF tangent = projectWorldPoint(featureHandleOrigin_ + featureHandleRadius_ * featureHandleRadialAt(value + 1)) - tip;
            const double squared = QPointF::dotProduct(tangent, tangent);
            value += squared > 0.05 ? QPointF::dotProduct(delta, tangent) / squared : -delta.y();
        }
        value = qBound(-360.0, value, 360.0);
    } else {
        const float length = 90.0f * camera_.zoom_ / qMax(1, height());
        const QPointF screen = projectWorldPoint(featureHandleOrigin_ + length * featureHandleAxis_) - projectWorldPoint(featureHandleOrigin_);
        const double squared = QPointF::dotProduct(screen, screen);
        const double movement = squared > 144.0 ? QPointF::dotProduct(delta, screen) * length / squared
                                               : -delta.y() * camera_.zoom_ / qMax(1, height());
        value += movement * (featureHandleDefinition_.extrudeSides == 1 ? 2 : 1);
        if (featureHandleDefinition_.extrudeSides == 1) {
            // La simmetrica non ha un verso da invertire.
            const double sign = std::copysign(1.0, featureHandleValue());
            value = sign * qBound(0.0, sign * value, 100000.0);
        } else {
            const double limit = featureHandleBox_->maximum();
            value = qBound(-limit, value, limit);
        }
    }
    featureHandleLastMouse_ = position;
    featureHandleDragValue_ = value;
    const auto changed = featureHandleChanged_;
    changed(value);
}

void CadViewport::setSectionDragCallback(std::function<void(double)> callback) { sectionDragged_ = std::move(callback); }

void CadViewport::setSectionRotationCallback(
    std::function<void(const QVector3D &, const QVector3D &, double)> callback) {
    sectionRotated_ = std::move(callback);
}

bool CadViewport::sectionHandlesAvailable() const {
    return section_.enabled && section_.showPlane && !sketchMode_ && !refPicking_ && !edgePicking_
        && !trimPartPickFinished_ && (sectionDragged_ || sectionRotated_);
}

bool CadViewport::sectionRotationDragging() const {
    return sectionDrag_>=SectionHandle::RotateX && sectionDrag_<=SectionHandle::RotateZ;
}

QVector3D CadViewport::sectionCenter() const {
    updateSceneBounds();
    const auto anchor=sectionPivot_.value_or(0.5f*(sceneMin_+sceneMax_));
    return anchor - QVector3D::dotProduct(anchor-section_.point,section_.normal)*section_.normal;
}

bool CadViewport::layoutSectionGizmo(AxisGizmo &g) const {
    // Terna solidale al piano: invertire il lato tagliato non inverte il verso della quota.
    const auto n = section_.flipped ? -section_.normal : section_.normal;
    const auto t = section_.tangent;
    const auto b = QVector3D::crossProduct(n,t).normalized();
    // Riporta la terna locale nelle etichette XYZ del piano di partenza.
    switch (section_.normalAxis) {
    case 0: g.axes = {n,b,-t}; break; // YZ
    case 1: g.axes = {t,n,-b}; break; // XZ
    default: g.axes = {t,b,n}; break; // XY o faccia scelta
    }
    g.pivot=sectionCenter();
    return layoutAxisGizmo(g,section_.normalAxis);
}

CadViewport::SectionHandle CadViewport::sectionHandleAt(const QPoint &position,AxisGizmo *layout) const {
    if (!sectionHandlesAvailable() || interactionLocked_ || documentReadOnly_) return SectionHandle::None;
    AxisGizmo temporary;
    auto &g=layout ? *layout : temporary;
    if (layoutSectionGizmo(g)) {
        const int hit=g.handleAt(position,bool(sectionDragged_),bool(sectionRotated_));
        // Una maniglia bloccata copre anche il bordo eventualmente sottostante.
        if (hit>=0) return g.enabled(hit) ? SectionHandle(hit) : SectionHandle::None;
    }
    // Dal bordo resta disponibile la traslazione lungo la normale del piano.
    if (sectionDragged_) {
        const auto quad=sectionQuad();
        for (int i=0;i<quad.size();++i)
            if (distanceToSegment(position,projectWorldPoint(quad[i]),projectWorldPoint(quad[(i+1)%quad.size()]))<=6.)
                return SectionHandle::Border;
    }
    return SectionHandle::None;
}

void CadViewport::moveSectionDrag(const QPoint &current,const QPoint &previous,bool snap) {
    auto &g=sectionGizmo_;
    if (sectionDrag_==SectionHandle::None || !g.enabled(int(sectionDrag_))) return;
    if (sectionRotationDragging()) {
        const int k=int(sectionDrag_)-3;
        const double degrees=g.rotation(k,previous,current)*180./M_PI;
        if (sectionRotated_ && std::isfinite(degrees) && degrees!=0.)
            sectionRotated_(g.axes[k],g.pivot,degrees);
        return;
    }
    if (!sectionDragged_) return;
    const auto oldSnap=sectionSnap_;
    sectionSnap_=snap ? sectionSnapAt(current) : std::nullopt;
    double delta=0;
    if (snap) {
        if (sectionSnap_) delta=QVector3D::dotProduct(*sectionSnap_-section_.point,section_.normal);
    } else if (sectionDrag_==SectionHandle::Border) {
        const double unit=double(camera_.zoom_)/qMax(1,height());
        const auto screen=projectWorldPoint(g.pivot+float(80*unit)*section_.normal)-projectWorldPoint(g.pivot);
        const double length2=QPointF::dotProduct(screen,screen);
        delta=length2<100 ? (previous.y()-current.y())*unit
                          : QPointF::dotProduct(screen,current-previous)*80*unit/length2;
    } else {
        const int k=int(sectionDrag_);
        delta=QVector3D::dotProduct(g.pivot-section_.point,section_.normal)
            +QVector3D::dotProduct(section_.normal,g.axes[k])*g.translation(k,current-sectionPress_);
    }
    if (std::isfinite(delta) && delta!=0.) sectionDragged_(delta);
    if (snap) {
        g.pivot=sectionCenter();
        sectionPress_=current;
    }
    if (sectionSnap_!=oldSnap || !snap) update();
}

void CadViewport::setSectionRefreshCallback(std::function<void()> callback) { sectionRefresh_ = std::move(callback); }

void CadViewport::sceneRangeAlong(const QVector3D &point, const QVector3D &normal, double &lo, double &hi) const {
    updateSceneBounds();
    lo = std::numeric_limits<double>::max();
    hi = -lo;
    const QVector3D n = normal.normalized();
    for (int k = 0; k < 8; ++k) {
        const QVector3D corner(k & 1 ? sceneMax_.x() : sceneMin_.x(), k & 2 ? sceneMax_.y() : sceneMin_.y(), k & 4 ? sceneMax_.z() : sceneMin_.z());
        const double d = double(QVector3D::dotProduct(corner - point, n));
        lo = std::min(lo, d);
        hi = std::max(hi, d);
    }
}

QVector<QPointF> CadViewport::projectSketchPolyline(const QVector<QPointF> &points, const SketchObject &sketch) const {
    QVector<QPointF> projected;
    projected.reserve(points.size());
    for (const QPointF &point : points) projected.append(projectWorldPoint(mapSketchPoint(point, sketch)));
    return projected;
}

bool CadViewport::isSketchDrawn(int index) const {
    if (sketches_.at(index).historyRebuildPending) return false;
    if (panelEditOwner_ >= 0 && !panelEditSketches_.contains(index)) return false;
    if(sketchMode_ && index==activeSketch_)return true;
    if(sketchMode_ && sketchContextEnd_>=0 && (index>=sketchContextSketches_.size() || !sketchContextSketches_.at(index)))return false;
    if (storyPosition_ >= 0 && storyboardIndex(true, index) >= storyPosition_) return false;
    return sketches_.at(index).visible;
}

QVector<QVector3D> CadViewport::sectionQuad(float scale ) const {
    const QVector3D u = section_.tangent, v = QVector3D::crossProduct(section_.normal, u);
    auto center = sectionCenter();
    // La campitura deve coprire il modello anche con il perno spostato lateralmente.
    if (scale>1.f) {
        const auto middle=0.5f*(sceneMin_+sceneMax_);
        center=middle-QVector3D::dotProduct(middle-section_.point,section_.normal)*section_.normal;
    }
    const float half = scale * qMax(0.6f * (sceneMax_ - sceneMin_).length(), 1.0f);
    return {center - half * u - half * v, center + half * u - half * v, center + half * u + half * v, center - half * u + half * v};
}

void CadViewport::enableSectionClip() {
    QVector4D plane;
    if (section_.enabled) {
        const QVector3D n = section_.normal;
        plane = QVector4D(-n.x(), -n.y(), -n.z(), QVector3D::dotProduct(n, section_.point));
    }
    sceneRenderer_.setSectionClip(displayCache_, overlayRenderer_, plane, section_.enabled);
}

void CadViewport::disableSectionClip() {
    sceneRenderer_.setSectionClip(displayCache_, overlayRenderer_, QVector4D(), false);
}

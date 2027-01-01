#include "cad_assembly_instance.h"
#include "cad_surface_mapping.h"
#include "forgeCad2026_viewport_internal.h"
#include "cad_loft_diagnostics.h"


void CadViewport::invalidatePreviewLines() {
    if (previewLinesCancel_) previewLinesCancel_->store(true, std::memory_order_relaxed);
    previewLinesCancel_.reset();
    previewLines_ = {};
}

void CadViewport::setPreviewInspection(const ForgeCad::PreviewInspectionOptions &options,
                                       std::function<void(const QString &, ForgeCad::SectionTracePtr)> feedback) {
    const bool recalculate = options.lines != previewInspection_.lines ||
        options.density != previewInspection_.density || options.scale != previewInspection_.scale ||
        (previewInspection_.reference && !options.reference) ||
        options.verifySectionPeak != previewInspection_.verifySectionPeak ||
        options.verifySectionInflections != previewInspection_.verifySectionInflections ||
        options.azimuth != previewInspection_.azimuth || options.elevation != previewInspection_.elevation ||
        options.sectionPercent != previewInspection_.sectionPercent ||
        options.sectionCoordinate != previewInspection_.sectionCoordinate;
    previewInspection_ = options;
    previewInspectionFeedback_ = std::move(feedback);
    if (recalculate) refreshPreviewLines();
    update();
}

void CadViewport::refreshPreviewLines() {
    using Lines = ForgeCad::PreviewInspectionOptions::Lines;
    invalidatePreviewLines();
    if (previewInspection_.lines == Lines::None) {
        if (previewInspectionFeedback_) previewInspectionFeedback_({},{});
        return;
    }
    if (!preview_.valid || !preview_.geometry) {
        if (previewInspectionFeedback_) previewInspectionFeedback_(QStringLiteral("In attesa della superficie"),{});
        return;
    }
    if (previewInspectionFeedback_) previewInspectionFeedback_(QStringLiteral("Calcolo delle linee…"),{});
    const auto cancel = std::make_shared<std::atomic<bool>>(false);
    previewLinesCancel_ = cancel;
    // Un cambio di densità o una nuova forma annullano anche le richieste
    // accodate. Il timer non trattiene né mesh né B-rep durante il gesto.
    QTimer::singleShot(65, this, [this, cancel] {
        if (cancel != previewLinesCancel_ || !preview_.valid || !preview_.geometry) return;
        const QPointer<CadViewport> guard(this);
        const auto generation = preview_.generation;
        const auto settings = previewInspection_;
        auto ids = preview_.display.triangleFaces;
        const auto accuracy = calculationAccuracy_;
        QThreadPool::globalInstance()->start([this, guard, generation, settings, cancel, accuracy,
                                              geometry = preview_.geometry, ids = std::move(ids)] {
            ForgeCad::ShapeAnalysis result;
            try {
                ForgeCad::Kernel::CancellationScope scope(cancel);
                ForgeCad::Kernel::PrecisionScope precision(accuracy);
                ForgeCad::Kernel::cancellationPoint();
                ExtrusionObject body;
                body.forgeBody = geometry;
                // Un'unione o un taglio possono visualizzare solo le nuove facce.
                QSet<int> visible;
                for (int id : ids) if (geometry->contains(ForgeCad::Kernel::FaceId(id))) visible.insert(id);
                const auto faces = visible.size() == qsizetype(geometry->faces().size())
                    ? QVector<int>() : visible.values();
                if (settings.lines == Lines::Principal) {
                    result = ForgeCad::analyzePrincipalLines(body, settings.density, faces);
                } else if (settings.lines == Lines::Joints) {
                    result = ForgeCad::analyzePreviewJoints(body, faces);
                } else if (settings.section()) {
                    result = ForgeCad::analyzeSectionComb(body, settings, faces);
                } else {
                    ForgeCad::SurfaceCombOptions options;
                    options.visibleFaces = faces;
                    options.uLines = options.vLines = settings.density;
                    result = ForgeCad::analyzeSurfaceComb(body, settings.scale, options);
                }
            } catch (const ForgeCad::Kernel::OperationCancelled &) {
                return;
            } catch (const std::exception &error) {
                result.report << QString::fromUtf8(error.what());
            } catch (...) {
                result.report << QStringLiteral("Linee di curvatura non disponibili.");
            }
            if (cancel->load(std::memory_order_relaxed)) return;
            deliverResult(guard, [this, cancel, generation, result = std::move(result)]() mutable {
                if (generation != preview_.generation || cancel != previewLinesCancel_) return;
                previewLinesCancel_.reset();
                previewLines_ = std::move(result);
                if (previewInspectionFeedback_) previewInspectionFeedback_(previewLines_.report.join(' '), previewLines_.section);
                update();
            });
        });
    });
}

bool CadViewport::preparePreviewCacheContext() {
    const bool changed = previewCacheContextValid_
        && (previewCacheSketches_.constData()!=sketches_.constData()
            || previewCacheBodies_.constData()!=extrusions_.constData()
            || previewCacheQuality_!=tessellationQuality_);
    if (!previewCacheContextValid_ || changed) {
        previewCache_.clear();
        previewCacheSketches_=sketches_;
        previewCacheBodies_=extrusions_;
        previewCacheQuality_=tessellationQuality_;
        previewCacheContextValid_=true;
    }
    return changed;
}

void CadViewport::refreshPreviewDragSource() {
    if (preview_.valid && preview_.definition.feature==BodyFeature::Extrusion
        && preview_.definition.mergeOperation==0 && preview_.definition.extent==0) {
        previewDragSource_=std::make_shared<BodyDisplay>(preview_.display);
        previewDragDefinition_=preview_.definition;
        previewDragKey_=preview_.key;
    } else previewDragSource_.reset();
}

void CadViewport::trimPreviewCache() {
    // Solo copie LRU. La preview visibile e il contesto di invalidazione
    // restano validi anche se si deve svuotare del tutto lo storico locale.
    while (!previewCache_.empty() && ForgeCad::Kernel::cacheUsage().trimPreviews())
        previewCache_.erase(previewCache_.begin());
}

void CadViewport::rememberPreview() {
    using ForgeCad::Gui::FeaturePreviewBuilder;
    using ForgeCad::Kernel::CacheKind;
    if (!preview_.valid || !preview_.geometry) return;
    const auto bytes = &FeaturePreviewBuilder::previewDisplayCost;
    std::size_t cost = sizeof(CachedPreview) + bytes(preview_.display)
        + bytes(preview_.retainedDisplay) + bytes(preview_.resultDisplay);
    for (const auto &display : preview_.additionalDisplays) cost += bytes(display);
    constexpr std::size_t budget = 64u * 1024 * 1024;
    trimPreviewCache();
    if (cost > budget || cost > ForgeCad::Kernel::cacheUsage().previewLimit()) return;
    previewCache_.erase(std::remove_if(previewCache_.begin(), previewCache_.end(),
        [&](const auto &entry) { return entry->value.key == preview_.key; }), previewCache_.end());
    std::size_t total = 0;
    for (const auto &entry : previewCache_) total += entry->lease.size();
    ForgeCad::Kernel::detail::CacheLease lease;
    while (previewCache_.size() >= 4 || total > budget - cost ||
           !lease.acquire(CacheKind::ViewPreview, cost)) {
        if (previewCache_.empty()) return;
        total -= previewCache_.front()->lease.size();
        previewCache_.erase(previewCache_.begin());
    }
    try {
        auto entry = std::make_unique<CachedPreview>();
        entry->lease = std::move(lease);
        entry->value = preview_;
        previewCache_.push_back(std::move(entry));
    } catch (const std::bad_alloc &) {
        // La preview attiva e' gia' completa.
    }
}

void CadViewport::updateDragPreview(const ExtrusionObject &definition, int index) {
    if (!featureHandleDragging_) return;
    if (preview_.valid) {
        previewDragDisplay_ = preview_.display;
        previewDragVisible_ = true;
    }
    if (!previewDragSource_ || definition.feature != BodyFeature::Extrusion
        || definition.operation >= 0 || definition.extent != 0
        || definition.mergeOperation != 0 || definition.extrudeSides == 2
        || definition.sketchIndex < 0 || definition.sketchIndex >= sketches_.size()
        || std::abs(definition.distance) < 1e-7
        || std::abs(previewDragDefinition_.distance) < 1e-7) return;
    auto same = definition;
    same.distance = previewDragDefinition_.distance;
    if (previewKey(same, index) != previewDragKey_) return;
    const auto &sketch = sketches_.at(definition.sketchIndex);
    const auto base = ForgeCad::sketchToDisplay(QPointF(), sketch);
    const auto vector = ForgeCad::extrusionVector(sketch, 1.0);
    const QVector3D axis = QVector3D(vector.x(), vector.y(), vector.z()).normalized();
    const float ratio = float(definition.distance / previewDragDefinition_.distance);
    previewDragDisplay_ = *previewDragSource_;
    const auto transform = [&](QVector3D &point) {
        point += axis * (QVector3D::dotProduct(point - base, axis) * (ratio - 1));
    };
    for (auto &point : previewDragDisplay_.vertices) transform(point);
    for (auto &line : previewDragDisplay_.edges) for (auto &point : line) transform(point);
    for (auto &point : previewDragDisplay_.faceLabelPoints) transform(point);
    for (auto &normal : previewDragDisplay_.normals)
        normal = (normal + axis * (QVector3D::dotProduct(normal, axis) * (1 / ratio - 1))).normalized();
    if (ratio < 0) {
        for (int i = 0; i + 2 < previewDragDisplay_.vertices.size(); i += 3) {
            qSwap(previewDragDisplay_.vertices[i+1], previewDragDisplay_.vertices[i+2]);
            if (i + 2 < previewDragDisplay_.normals.size())
                qSwap(previewDragDisplay_.normals[i+1], previewDragDisplay_.normals[i+2]);
        }
    }
    for (auto &line : previewDragDisplay_.constructionCurves) for (auto &point : line) transform(point);
    previewDragDisplay_.rayIndex.reset();
    previewDragVisible_ = true;
    update();
}

void CadViewport::updateOffsetDirection(const ExtrusionObject &definition, int index) {
    using namespace ForgeCad::Kernel;
    if (offsetDirection_) update();
    offsetDirection_.reset();
    const bool thicken = definition.feature == BodyFeature::Thicken;
    if (definition.operation >= 0 || (!thicken && definition.feature != BodyFeature::SurfaceOffset)
        || !std::isfinite(definition.distance) || definition.distance == 0.0) return;
    const int base = definition.firstBody;
    if (base < 0 || base >= extrusions_.size()) return;
    const auto &source = extrusions_.at(base);
    if (!source.forgeBody) return;
    const Body &shape = *source.forgeBody;
    try {
        PrecisionScope precision(calculationAccuracy_);
        FaceId face;
        Vec3 pick;
        if (!definition.offsetFaces.isEmpty()) {
            const EdgePoint &last = definition.offsetFaces.last();
            Box bounds;
            for (VertexId vertex : shape.vertices()) bounds.add(shape.vertex(vertex).point);
            face = ForgeCad::resolveFaceReference(shape, last, 1e-3 * std::max(1.0, bounds.diagonal()));
            if (!shape.contains(face)) return;
            pick = Vec3(last.x, last.y, last.z);
        } else {
            // Per tutto il corpo preferisci una faccia in vista, verso l'osservatore.
            const auto &display = source.display;
            const auto camera = camera_.modelViewMatrix();
            bool inView = false;
            float depth = -std::numeric_limits<float>::infinity();
            for (qsizetype i = 0; i < std::min(display.faceIds.size(), display.faceLabelPoints.size()); ++i) {
                const FaceId candidate{display.faceIds.at(i)};
                if (!shape.contains(candidate)) continue;
                const auto &point = display.faceLabelPoints.at(i);
                const bool visible = QRectF(rect()).contains(projectWorldPoint(point));
                const float z = camera.map(point).z();
                if (!face.valid() || (visible && !inView) || (visible == inView && z > depth)) {
                    face = candidate;
                    depth = z;
                    inView = visible;
                }
            }
            if (!face.valid()) {
                const auto faces = shape.faces();
                if (faces.empty()) return;
                face = faces.front();
            }
            if (!faceLabelPoint(base, face.index, pick)) return;
        }
        const Face &data = shape.face(face);
        if (!data.surface) return;
        auto on = projectPoint(*data.surface, pick);
        // Un vecchio riferimento può essere ancora valido per nome dopo il rifilo.
        if (!definition.offsetFaces.isEmpty()
            && classifyPointOnFace(shape, face, on.point, linearResolution()) == PointLocation::Outside) {
            if (!faceLabelPoint(base, face.index, pick)) return;
            on = projectPoint(*data.surface, pick);
        }
        Vec3 axis;
        if (thicken && definition.thickenDirection.kind >= 0) {
            ForgeCad::ResolvedRef ref;
            if (!ForgeCad::resolveGeometryRef(definition.thickenDirection, index < 0 ? int(extrusions_.size()) : index,
                                               sketches_, extrusions_, ref, nullptr) || !(ref.hasLine || ref.hasPlane)) return;
            axis = ref.direction;
        } else {
            axis = normalAt(*data.surface, on.u, on.v) * (data.sense ? 1.0 : -1.0);
        }
        if (thicken ? definition.thickenSide == 1 : definition.distance < 0.0) axis = -axis;
        const QVector3D origin(on.point.x(), on.point.y(), on.point.z()), direction(axis.x(), axis.y(), axis.z());
        if (!qIsFinite(origin.lengthSquared()) || !qIsFinite(direction.lengthSquared()) || direction.isNull()) return;
        offsetDirection_ = OffsetDirection{origin, direction.normalized(), thicken && definition.thickenSide == 2};
        update();
    } catch (const std::exception &) {
        // Un riferimento perso o singolare resta gestito dalla diagnostica della funzione.
    }
}

namespace {
// Le intersezioni fra guide e sezioni possono richiedere un fit di curve
// implicite. Per le nuove anteprime le risolviamo sullo snapshot del worker.
bool deferredTangencies(const ExtrusionObject &d) {
    return d.operation < 0 && ((d.feature == BodyFeature::Loft &&
        (!d.loftGuides.isEmpty() || !d.loftGuidePaths.isEmpty() || !d.loftEdgeGuides.isEmpty())) ||
        (d.feature == BodyFeature::FillSurface && d.planarRefs.size() > 16));
}
}

void CadViewport::requestPreview(const ExtrusionObject &definition, int index ) {
    updateOffsetDirection(definition, index);
    const bool contextChanged=preparePreviewCacheContext();
    if (contextChanged) { previewDragSource_.reset();previewDragVisible_=false; }
    updateDragPreview(definition, index);
    const bool firstRequest=preview_.key.isEmpty();
    const QString key = previewKey(definition, index);
    if (!contextChanged && key == preview_.key) {
        previewHandlePending_ = false;
        if (!preview_.error.isEmpty()) preparePreviewError(preview_.error);
        else clearBuildFeedback();
        if ((preview_.valid || !preview_.error.isEmpty()) && previewCallback_) previewCallback_(previewError());
        return;
    }
    clearBuildFeedback();
    // Durante il drag lascia finire il fotogramma in corso: cancellarlo
    // a ogni movimento impedirebbe di vedere qualunque risultato.
    if (!contextChanged && (featureHandleDragging_ || filletRadiusDrag_ >= 0 || assemblyDrag_.index >= 0) && previewRunning_) {
        previewHandlePending_ = true;
        previewHandleDefinition_ = definition;
        previewHandleIndex_ = index;
        return;
    }
    previewHandlePending_ = false;
    cancelPreviewJob();
    surfaceTangencies_.clear();
    const auto prepareTangencies = [&] {
        ForgeCad::Kernel::PrecisionScope precision(calculationAccuracy_);
        surfaceTangencies_ = ForgeCad::surfaceTangencies(definition, index, sketches_, extrusions_);
    };
    preview_.key = key;
    preview_.notice.clear();
    preview_.definition = definition;
    preview_.index = index;
    preview_.replaced.clear();
    preview_.later.clear();
    preview_.restored.clear();
    // In Taglia e Raccordo la scena è già limitata agli ingressi del pannello.
    // Una cucitura successiva può consumare anche corpi creati dopo il taglio.
    if (index >= 0 && index < extrusions_.size() && index != panelEditOwner_) {
        preview_.later = withDependentBodies({index});
        preview_.later.remove(index);
        for (int body : preview_.later)
            for (int operand : ForgeCad::bodyOperands(extrusions_.at(body)))
                if (operand != index && !preview_.later.contains(operand) && operand >= 0 && operand < historyPosition()
                    && !extrusions_.at(operand).suppressed)
                    preview_.restored.insert(operand);
    }
    // Le mesh delle regioni restano disponibili al picker. Il corpo intero
    // deve sparire quando è visibile il risultato, per evitare doppie facce.
    if (definition.operation < 0 && definition.feature == BodyFeature::SheetTrim)
        preview_.replaced = ForgeCad::hiddenOperands(definition, extrusions_);
    else if (ForgeCad::isCurveBody(definition) || ForgeCad::isDatumBody(definition)) preview_.replaced.clear();  // la base dell'elica resta
    else if (definition.operation < 0 && definition.feature == BodyFeature::Blend) preview_.replaced.clear(); // la base opaca resta sotto la patch
    else if (definition.operation < 0 && definition.feature == BodyFeature::SurfaceOffset) preview_.replaced.clear();  // il corpo di partenza resta
    else if (definition.operation < 0 && (definition.feature == BodyFeature::Loft || definition.feature == BodyFeature::Ruled || definition.feature == BodyFeature::PlanarSurface
                                          || definition.feature == BodyFeature::BoundarySurface
                                          || definition.feature == BodyFeature::FillSurface))
        preview_.replaced.clear();  // curve e bordi scelti restano visibili
    else if (definition.operation < 0 && definition.feature == BodyFeature::SurfaceTools) {
        if (definition.surfaceTool.mode == 3 || definition.surfaceTool.mode == 4)
            preview_.replaced = ForgeCad::hiddenOperands(definition);
        else preview_.replaced = definition.surfaceTool.mode == 1 ? QVector<int>{} : QVector<int>{definition.firstBody};
    }
    else if (definition.mergeProbe) preview_.replaced.clear();  // i corpi fusi si sanno a calcolo finito
    else if (definition.feature == BodyFeature::Transform && definition.move.mate.kind != MateKind::None)
        preview_.replaced = {definition.firstBody};
    else preview_.replaced = ForgeCad::bodyOperands(definition);
    // Nell'unione la base resta opaca sotto la patch aggiunta. Nella
    // sottrazione viene invece sostituita dalle facce conservate del
    // risultato, gia' forate/tagliate, mentre la superficie di taglio e'
    // la sola patch trasparente.
    if (localMergePreview(definition)) {
        preview_.replaced.clear();
        if (!definition.mergeProbe) {
            if (definition.mergeOperation == 2) preview_.replaced = definition.mergeBodies;
            else if (definition.mergeOperation == 1 && definition.feature != BodyFeature::Revolution)
                for (int body : definition.mergeBodies) preview_.restored.insert(body);
        }
    }
    preview_.valid = false;
    refreshPreviewLines();
    preview_.sceneResult = false;
    preview_.additionalDisplays.clear();
    preview_.assemblyModels.clear();
    preview_.error.clear();
    preview_.diagnostic = {};
    preview_.geometry.reset();
    preview_.resolvedExtrusion.reset();
    if (!previewDragVisible_) preview_.retainedDisplay = {};
    preview_.resultDisplay = {};
    ++preview_.generation;
    const auto existing = existingPreviewResults(definition, index);
    using Builder = ForgeCad::Gui::FeaturePreviewBuilder;
    auto cachedDisplay = existing.isEmpty() ? std::nullopt : Builder::cachedPreparedPreview(
        existing.first(), extrusions_, tessellationQuality_, calculationAccuracy_);
    const bool patchReady = cachedDisplay && !cachedDisplay->sceneResult;
    // Il worker può aggiungere la griglia senza ricostruire il B-rep o la mesh.
    const bool presentationReady = !existing.isEmpty() && (cachedDisplay
        || (!Builder::localFeaturePreview(existing.first()) && (!Builder::fullPreviewGrid(existing.first())
            || !existing.first().display.constructionCurves.isEmpty())));
    const bool ready = presentationReady && std::all_of(existing.begin(), existing.end(), [&](const auto &body) {
        return body.display.quality == tessellationQuality_
            && (!body.display.vertices.isEmpty() || !body.display.edges.isEmpty());
    });
    if (ready || patchReady) {
        prepareTangencies();
        preview_.geometry = existing.first().forgeBody;
        preview_.display = patchReady ? std::move(cachedDisplay->display) : existing.first().display;
        if (cachedDisplay && !patchReady)
            preview_.display.constructionCurves = std::move(cachedDisplay->display.constructionCurves);
        if (patchReady) {
            preview_.retainedDisplay = std::move(cachedDisplay->retained);
            if (localMergePreview(definition)) {
                const auto &targets = existing.first().mergeBodies;
                if (definition.mergeOperation == 2) {
                    preview_.replaced = targets;
                    for (int target : targets) preview_.restored.remove(target);
                } else {
                    for (int target : targets) preview_.restored.insert(target);
                }
            }
        }
        preview_.notice = existing.first().notice;
        for (int i = 1; i < existing.size(); ++i) preview_.additionalDisplays.append(existing.at(i).display);
        preview_.valid = true;
        if (!patchReady) useExistingPreviewResults();
        refreshPreviewLines();
        previewDragVisible_ = false;
        refreshPreviewDragSource();
        if (previewTimer_) previewTimer_->stop();
        previewRerun_ = false;
        if (previewCallback_) previewCallback_({});
        update();
        return;
    }
    const auto cached=std::find_if(previewCache_.begin(),previewCache_.end(),
        [&](const auto &entry){return entry->value.key==key;});
    if(cached!=previewCache_.end()) {
        prepareTangencies();
        const quint64 generation=preview_.generation;
        Preview result=(*cached)->value;
        std::rotate(cached, std::next(cached), previewCache_.end());
        preview_=std::move(result);preview_.generation=generation;
        refreshPreviewLines();
        previewDragVisible_=false;refreshPreviewDragSource();
        if(previewTimer_)previewTimer_->stop();
        if(previewCallback_)previewCallback_(preview_.error);
        update();return;
    }
    if (!deferredTangencies(definition)) prepareTangencies();
    if (!previewTimer_) {
        previewTimer_ = new QTimer(this);
        previewTimer_->setSingleShot(true);
        previewTimer_->setInterval(120);
        previewTimer_->callOnTimeout([this] { startPreviewJob(); });
    }
    // Il timer scandisce il movimento: non rimandarlo a ogni evento mouse.
    if (assemblyDrag_.index >= 0) {
        if (!previewTimer_->isActive()) previewTimer_->start(0);
    } else if ((!featureHandleDragging_ && filletRadiusDrag_ < 0) || !previewTimer_->isActive()) previewTimer_->start(firstRequest?0:120);
    update();
}

QSet<int> CadViewport::sketchesBefore(int owner) const {
    QSet<int> sketches;
    const auto steps = storyboard();
    const int end = owner >= 0 ? storyboardIndex(false, owner) : storyboardPosition();
    for (int i = 0; i < end; ++i)
        if (steps.at(i).sketch) sketches.insert(steps.at(i).index);
    return sketches;
}

void CadViewport::setPanelEditContext(int owner, const QSet<int> &sketches) {
    // Invalida anche un’evidenziazione della storia ancora in calcolo.
    clearFeatureHighlights();
    panelEditOwner_ = owner;
    panelEditSketches_ = sketches;
    panelEditBodies_.clear();
    if (owner >= 0) {
        QSet<quint64> hidden;
        for (const auto &body : modelBodies_) if (!body.visible) hidden.insert(body.id);
        for (int index : resultBodiesBefore(owner))
            if (!hidden.contains(extrusions_.at(index).modelBodyId)) panelEditBodies_.insert(index);
    } else {
        // La conferma può finire mentre il pannello mostra ancora la base.
        // Prepara anche il risultato appena tornato visibile, prima del paint.
        ensureVisibleBodyDisplays();
    }
    sceneBoundsDirty_ = true;
    update();
}

void CadViewport::showTrimPreview(const ExtrusionObject &definition, const ForgeCad::ForgeBody &geometry,
                         const BodyDisplay &display, int index, const QString &error) {
    requestPreview(definition, index);
    if (previewTimer_) previewTimer_->stop();
    ++preview_.generation;
    preview_.valid = bool(geometry);
    preview_.sceneResult = false;
    preview_.replaced = ForgeCad::hiddenOperands(definition, extrusions_);
    preview_.diagnostic = {};
    clearBuildFeedback();
    preview_.error = geometry ? QString() : error.isEmpty() ? QStringLiteral("Nessuna regione selezionata.") : error;
    preview_.geometry = geometry;
    preview_.display = display;
    preview_.retainedDisplay = {};
    preview_.resultDisplay = {};
    refreshPreviewLines();
    if (previewCallback_ && (geometry || !error.isEmpty())) previewCallback_(preview_.error);
    update();
}

void CadViewport::stageVolumeStructureResult(const ExtrusionObject &definition, const ForgeCad::ForgeBody &geometry,
                                             const BodyDisplay &display, int editIndex) {
    requestPreview(definition, editIndex);
    if (previewTimer_) previewTimer_->stop();
    ++preview_.generation;
    preview_.valid = true;
    preview_.sceneResult = false;
    preview_.error.clear();
    preview_.diagnostic = {};
    preview_.geometry = geometry;
    preview_.display = display;
    preview_.resultDisplay = display;
}

void CadViewport::requestBlendPreview(int base, const QVector<EdgePoint> &edges, double size, bool chamfer, int hidden , const ChamferSpec &spec ) {
    if (base < 0 || base >= extrusions_.size() || edges.isEmpty() || !(size > 0.0)) {
        clearPreview();
        return;
    }
    ExtrusionObject blend = hidden >= 0 && hidden < extrusions_.size() ? extrusions_.at(hidden) : ExtrusionObject();
    blend.operation = -1;
    blend.feature = BodyFeature::Blend;
    blend.firstBody = base;
    blend.blendEdges = edges;
    blend.blendSize = size;
    blend.blendChamfer = chamfer;
    blend.chamferSpec = spec;
    requestPreview(blend, hidden);
}

void CadViewport::clearPreview() { resetPreview(true); }

void CadViewport::closeFunctionPreview() {
    previewInspection_ = {};
    previewInspectionFeedback_ = {};
    resetPreview(!buildDiagnosticFromHistory_);
}

void CadViewport::resetPreview(bool clearDiagnostic) {
    offsetDirection_.reset();
    surfaceTangencies_.clear();
    // Il risultato viene invalidato subito; il worker esce al prossimo
    // checkpoint e solo allora libera previewRunning_ e la barra di lavoro.
    if (previewTimer_) previewTimer_->stop();
    cancelPreviewJob();
    previewRerun_ = false;
    previewHandlePending_ = false;
    previewCache_.clear();previewCacheSketches_.clear();previewCacheBodies_.clear();previewCacheContextValid_=false;
    previewDragVisible_ = false;
    previewDragSource_.reset();
    previewDragDisplay_ = {};
    previewDragKey_.clear();
    ++preview_.generation;
    preview_.key.clear();
    preview_.index = -1;
    preview_.replaced.clear();
    preview_.later.clear();
    preview_.restored.clear();
    preview_.valid = false;
    refreshPreviewLines();
    preview_.sceneResult = false;
    preview_.additionalDisplays.clear();
    preview_.assemblyModels.clear();
    preview_.error.clear();
    preview_.diagnostic = {};
    preview_.geometry.reset();
    preview_.resolvedExtrusion.reset();
    preview_.definition = {};
    previewHandleDefinition_ = {};
    previewDragDefinition_ = {};
    if (clearDiagnostic) clearBuildFeedback();
    preview_.display = {};
    preview_.retainedDisplay = {};
    preview_.resultDisplay = {};
    update();
}

void CadViewport::clearBlendPreview() { clearPreview(); }

QString CadViewport::previewError() const { return ForgeCad::visibleLoftError(preview_.error); }
int CadViewport::previewMergeOperation() const {
    return preview_.key.isEmpty() || previewPending() ? -1 : preview_.definition.mergeOperation;
}
bool CadViewport::previewPending() const { return !preview_.key.isEmpty() && !preview_.valid && preview_.error.isEmpty(); }

void CadViewport::setPreviewCallback(std::function<void(const QString &)> callback) { previewCallback_ = std::move(callback); }

const QString &CadViewport::previewNotice() const { return preview_.notice; }

bool CadViewport::takePreviewResult(ExtrusionObject &body, int previewIndex, QString *error) {
    if (preview_.key.isEmpty() || preview_.key != previewKey(body, previewIndex)) return false;
    const bool associative = body.operation < 0 && body.feature == BodyFeature::Extrusion && body.extent != 0;
    // Un limite geometrico si puo' pubblicare solo insieme ai dati risolti.
    // Senza un risultato pronto, la conferma segue il normale calcolo.
    if (associative && (!preview_.valid || !preview_.geometry || !preview_.resolvedExtrusion
        || body.suppressed || preview_.definition.suppressed || body.cachedGeometry
        || body.featureId != preview_.definition.featureId)) return false;
    if (!preview_.valid && preview_.error.isEmpty()) {
        const quint64 generation = preview_.generation;
        // La conferma è esplicita: il ritardo usato durante l'editing non serve più.
        if (previewTimer_ && previewTimer_->isActive()) {
            previewTimer_->stop();
            startPreviewJob();
        }
        ScopedWork work(workCallback_, QStringLiteral("Completamento dell'anteprima per la conferma…"));
        while (preview_.generation == generation && !preview_.valid && preview_.error.isEmpty())
            QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents | QEventLoop::ExcludeUserInputEvents, 50);
        if (preview_.generation != generation) return false;
    }
    // Durante l'attesa un operando o la qualità di tessellazione possono cambiare.
    if (preparePreviewCacheContext()) {
        clearPreview();
        return false;
    }
    if (!preview_.valid || !preview_.geometry) {
        if (preview_.error.isEmpty()) return false;
        body.buildDiagnostic = preview_.diagnostic;
        const QString message = presentBuildFailure(body, previewIndex, preview_.error, body.buildDiagnostic);
        if (error) *error = message;
        return true;
    }
    if (associative) {
        const auto &resolved = *preview_.resolvedExtrusion;
        body.distance = resolved.distance;
        body.plane = resolved.plane;
        if (body.extent == 4) body.booleanTools = resolved.nextBodies;
        body.referenceResolutions = resolved.referenceResolutions;
        // Lo snapshot contiene solo gli operandi. Nel documento completo
        // l'audit identifica il primo stadio che condivide lo stesso B-rep.
        for (auto &resolution : body.referenceResolutions) {
            if (resolution.sourceIndex <= 0 || resolution.sourceIndex >= extrusions_.size()) continue;
            const auto &source = extrusions_.at(resolution.sourceIndex).forgeBody;
            const auto first = extrusions_.cbegin();
            const auto end = first + resolution.sourceIndex;
            const auto owner = std::find_if(first, end, [&](const auto &feature) { return feature.forgeBody == source; });
            if (owner == end) continue;
            resolution.sourceIndex = int(owner - first);
            resolution.sourceFeatureId = owner->featureId;
        }
    }
    if (body.mergeProbe) {
        body.mergeOperation = preview_.definition.mergeOperation;
        body.mergeBodies = preview_.definition.mergeBodies;
    }
    body.forgeBody = preview_.geometry;
    body.solid = !preview_.geometry->isSheet();
    if (body.operation < 0 && body.feature == BodyFeature::Revolution && !body.solid) {
        body.mergeOperation = 0;
        body.mergeBodies.clear();
    }
    const bool completeDisplay = !preview_.resultDisplay.vertices.isEmpty() || !preview_.resultDisplay.edges.isEmpty();
    const bool localDisplay = !preview_.sceneResult && ((body.operation < 0 && body.feature == BodyFeature::Blend)
        || (localMergePreview(body) && body.mergeOperation != 0));
    // La patch appartiene all'anteprima. La scena prepara la mesh solo dopo
    // aver risolto quali stadi restano visibili nel modello aggiornato.
    if (completeDisplay) body.display = preview_.resultDisplay;
    else if (localDisplay) body.display = {};
    else body.display = preview_.display;
    if (assemblyDocument_)
        ForgeCad::reuseInstanceMesh(body,previewIndex<0 ? int(extrusions_.size()) : previewIndex,
                                    sketches_,extrusions_,tessellationQuality_);
    body.display.constructionCurves.clear();
    body.error.clear();
    body.buildDiagnostic = {};
    body.notice = preview_.notice;
    if (previewIndex < 0) {
        ForgeCad::assignCreationFeatureId(body, extrusions_);
        ForgeCad::registerFeatureGenealogy(body, int(extrusions_.size()), sketches_, extrusions_);
    }
    return true;
}

void CadViewport::requestExtendPreview(int base, const QVector<EdgePoint> &edges, double distance, bool linear, int hidden ) {
    if (base < 0 || base >= extrusions_.size() || edges.isEmpty() || !(distance > 0.0)) {
        clearPreview();
        return;
    }
    ExtrusionObject body = hidden >= 0 && hidden < extrusions_.size() ? extrusions_.at(hidden) : ExtrusionObject();
    body.operation = -1;
    body.feature = BodyFeature::SheetExtend;
    body.firstBody = base;
    body.blendEdges = edges;
    body.blendSize = distance;
    body.extendLinear = linear;
    requestPreview(body, hidden);
}

bool CadViewport::localMergePreview(const ExtrusionObject &body) {
    return ForgeCad::Gui::FeaturePreviewBuilder::localMergePreview(body);
}

QString CadViewport::previewKey(const ExtrusionObject &d, int index) {
    return ForgeCad::Gui::FeaturePreviewBuilder::previewKey(d, index);
}

QVector<ExtrusionObject> CadViewport::existingPreviewResults(const ExtrusionObject &definition, int index) const {
    if (!unchangedFeature(definition, index) || ForgeCad::isDatumBody(definition)) return {};
    QVector<ExtrusionObject> results{extrusions_.at(index)};
    if (definition.operation < 0 && definition.feature == BodyFeature::Pattern
        && definition.patternComponent < 0 && extrusions_.at(index).patternComponent == 0) {
        for (int i = index + 1; i < extrusions_.size(); ++i) {
            const auto &body = extrusions_.at(i);
            if (body.feature != BodyFeature::Pattern || body.patternComponent <= 0 || body.firstBody != index
                || body.suppressed) continue;
            if (!body.error.isEmpty() || !ForgeCad::hasGeometry(body)) return {};
            results.append(body);
        }
    }
    return results;
}

void CadViewport::useExistingPreviewResults() {
    preview_.sceneResult = true;
    // L'intero risultato pronto sostituisce gli operandi, anche quando
    // il renderer presenta il loft semitrasparente o mostra le isoparametriche.
    const auto &existing = extrusions_.at(preview_.index);
    preview_.replaced = ForgeCad::hiddenOperands(existing, extrusions_);
    // I modificatori continuano lo stesso corpo logico: la scena nasconde
    // implicitamente lo stadio precedente, anche se non e' un operando
    // consumato esplicito. Un risultato completo deve sostituire anche
    // questi stadi, altrimenti raccordo e base si sovrappongono.
    for (int operand : ForgeCad::bodyOperands(existing))
        if (operand >= 0 && operand < preview_.index && existing.modelBodyId
            && extrusions_.at(operand).modelBodyId == existing.modelBodyId
            && !preview_.replaced.contains(operand)) preview_.replaced.append(operand);
    for (int body : preview_.replaced) preview_.restored.remove(body);
}

void CadViewport::cancelPreviewJob() {
    if (previewCancellation_) previewCancellation_->store(true, std::memory_order_relaxed);
    previewJobInputs_.reset();
}

void CadViewport::startPreviewJob() {
    if (preview_.key.isEmpty() || preview_.valid || !preview_.error.isEmpty()) return;
    if (previewRunning_) {
        previewRerun_ = true;
        return;
    }
    PreviewInputs in;
    in.definition = preview_.definition;
    in.definition.forgeBody.reset();
    in.definition.curve.reset();
    in.definition.display = {};
    in.quality = tessellationQuality_;
    in.calculationAccuracy = calculationAccuracy_;
    in.index = preview_.index >= 0 ? preview_.index : int(extrusions_.size());
    in.sketches = sketches_;
    in.bodies.resize(in.index);
    in.existingResults = existingPreviewResults(preview_.definition, preview_.index);
    in.reuse = !in.existingResults.isEmpty();
    const ExtrusionObject &d = in.definition;
    QString invalid;
    // Operandi: i body e le curve del kernel sono immutabili, si condividono.
    QVector<int> operands = ForgeCad::bodyOperands(in.reuse ? in.existingResults.first() : d);
    // solveAssembly rilegge i vincoli del mobile nelle geometrie di origine.
    // Includi anche gli appoggi di quegli stadi, senza nasconderli nella vista.
    const auto &mate = d.move.mate;
    if (!in.reuse && d.operation < 0 && d.feature == BodyFeature::Transform &&
        mate.kind != MateKind::None && mate.kind != MateKind::Fixed &&
        mate.kind != MateKind::ClosedChain && !mate.legacyDirect) {
        for (int i = d.firstBody; i >= 0 && i < in.index;) {
            const auto &stage = extrusions_.at(i);
            if (stage.operation >= 0 || stage.feature != BodyFeature::Transform ||
                stage.move.copy || stage.move.mate.kind == MateKind::None || stage.firstBody >= i) break;
            if (stage.suppressed) {
                if (!operands.contains(stage.firstBody)) operands.append(stage.firstBody);
            } else {
                for (int source : ForgeCad::bodyOperands(stage))
                    if (!operands.contains(source)) operands.append(source);
                if (stage.move.mate.legacyDirect) break;
            }
            i = stage.firstBody;
        }
    }
    // La mappa collegata conserva il piano dell'appiattimento come
    // dipendenza indiretta: lo snapshot del worker deve contenerlo.
    if(d.operation<0&&d.feature==BodyFeature::SurfaceTools&&d.surfaceTool.mode==4&&
        d.surfaceTool.targets.size()>1&&d.surfaceTool.targets[1].kind==11) {
        auto mapping=d.surfaceTool;GeometryRef plane;
        if(!ForgeCad::resolveFlattenedMapping(mapping,in.index,extrusions_,plane,&invalid)) {
            preview_.error = presentBuildFailure(d, preview_.index, invalid);
            if(previewCallback_)previewCallback_(preview_.error);
            update();return;
        }
        if(ForgeCad::isBodyRef(plane)&&!operands.contains(plane.index))operands.append(plane.index);
    }
    // Ripetizione della funzione: servono anche gli operandi della booleana.
    if (d.operation < 0 && d.feature == BodyFeature::Pattern && d.pattern.featureOnly && d.firstBody >= 0 && d.firstBody < extrusions_.size())
        operands += ForgeCad::bodyOperands(extrusions_.at(d.firstBody));
    for (int body : operands) {
        if (body < 0 || body >= in.index || !ForgeCad::hasGeometry(extrusions_.at(body))) {
            invalid = QStringLiteral("operandi non validi");
            break;
        }
        // La definizione intera (la ripetizione di un'estrusione che si fonde la
        // ricostruisce), senza la tassellazione.
        ExtrusionObject &copy = in.bodies[body];
        copy = extrusions_.at(body);
        copy.display = {};
    }
    // Le copie con variazioni possono rigenerare gli antenati della
    // sorgente, inclusi appoggi e operandi risolti per identità persistente.
    if (invalid.isEmpty() && d.operation < 0 && d.feature == BodyFeature::Pattern
        && !d.pattern.variations.isEmpty() && !in.reuse) {
        in.bodies = extrusions_.mid(0, in.index);
        for (auto &body : in.bodies) body.display = {};
    }
    if (d.operation >= 0 && d.firstBody == d.secondBody) invalid = QStringLiteral("scegli due oggetti diversi");
    if (d.operation < 0 && d.feature == BodyFeature::SheetTrim && d.firstBody == d.secondBody)
        invalid = QStringLiteral("scegli uno strumento diverso dalla superficie");
    for (int sketch : ForgeCad::sketchesOf(d))
        if (sketch < 0 || sketch >= sketches_.size()) invalid = QStringLiteral("nessuno schizzo");
    const quint64 generation = preview_.generation;
    if (!invalid.isEmpty() && !in.reuse) {
        preview_.error = presentBuildFailure(d, preview_.index, invalid);
        if (edgePicking_ && edgePickStatus_) edgePickStatus_(edgePickMessage());
        if (previewCallback_) previewCallback_(preview_.error);
        update();
        return;
    }
    const QPointer<CadViewport> guard(this);
    previewRunning_ = true;
    const auto cancellation = std::make_shared<std::atomic<bool>>(false);
    previewCancellation_ = cancellation;
    const bool reuse = in.reuse;
    const bool probe = in.definition.mergeProbe;
    const QString workText = reuse ? QStringLiteral("Preparazione della visualizzazione...") : QStringLiteral("Calcolo dell'anteprima...");
    // Solo un lavoro già avviato può tenere vivi i dati dopo l'annullamento.
    previewJobInputs_ = std::make_shared<const PreviewInputs>(std::move(in));
    const std::weak_ptr<const PreviewInputs> queuedInputs = previewJobInputs_;
    if (workCallback_) workCallback_(true, workText, true);
    QThreadPool::globalInstance()->start([this, guard, generation, queuedInputs, probe, workText, cancellation] {
        ForgeCad::Kernel::CancellationScope cancellationScope(cancellation);
        BodyDisplay display;
        BodyDisplay retainedDisplay;
        BodyDisplay resultDisplay;
        QVector<BodyDisplay> additionalDisplays;
        ForgeCad::ForgeBody geometry;
        std::optional<ResolvedExtrusion> resolvedExtrusion;
        QString error, notice;
        ForgeCad::BuildDiagnostic diagnostic;
        bool ok = false;
        bool sceneResult = false;
        ForgeCad::Gui::FeaturePreviewBuilder::ResolvedMerge merged;
        try {
            ForgeCad::Kernel::cancellationPoint();
            if (const auto inputs = queuedInputs.lock()) {
                ForgeCad::Kernel::cancellationPoint();
                if (deferredTangencies(inputs->definition)) {
                    ForgeCad::Kernel::PrecisionScope precision(inputs->calculationAccuracy);
                    auto arrows = ForgeCad::surfaceTangencies(inputs->definition, inputs->index, inputs->sketches, inputs->bodies);
                    deliverResult(guard, [this, generation, arrows = std::move(arrows)]() mutable {
                        if (generation == preview_.generation) setSurfaceTangencies(std::move(arrows));
                    });
                }
                ok = ForgeCad::Gui::FeaturePreviewBuilder::computePreview(
                    *inputs, display, retainedDisplay, resultDisplay, geometry, error, diagnostic,
                    resolvedExtrusion, &merged, &notice, &additionalDisplays, &sceneResult);
                ForgeCad::Kernel::cancellationPoint();
            }
        } catch (const ForgeCad::Kernel::OperationCancelled &) {
            ok = false;
        } catch (const std::exception &failure) {
            error = QString::fromUtf8(failure.what());
        } catch (...) {
            error = QStringLiteral("errore imprevisto");
        }
        if (!ok && error.isEmpty()) error = QStringLiteral("costruzione non riuscita");
        deliverResult(guard, [this, generation, ok, error, notice, probe, merged, workText, sceneResult,
                                             diagnostic = std::move(diagnostic),
                                             additionalDisplays = std::move(additionalDisplays), geometry = std::move(geometry), display = std::move(display),
                                             resolvedExtrusion = std::move(resolvedExtrusion),
                                             retainedDisplay = std::move(retainedDisplay),
                                             resultDisplay = std::move(resultDisplay)]() mutable {
            previewRunning_ = false;
            previewCancellation_.reset();
            previewJobInputs_.reset();
            if (workCallback_) workCallback_(false, workText, true);
            if (generation == preview_.generation && (ok || !previewHandlePending_)) {
                // L'operazione automatica si conosce solo a calcolo finito. La
                // chiave resta quella della richiesta.
                if (probe && (ok || merged.operation != 0)) {
                    preview_.definition.mergeOperation = merged.operation;
                    preview_.definition.mergeBodies = merged.bodies;
                }
                const auto &definition = preview_.definition;
                if (ok && geometry && definition.operation < 0 && definition.feature == BodyFeature::Revolution
                    && geometry->isSheet()) {
                    preview_.replaced.clear();
                } else if (probe) {
                    const bool localExtrusion = localMergePreview(preview_.definition)
                        && preview_.definition.mergeOperation != 0;
                    if (localExtrusion) {
                        if (preview_.definition.mergeOperation == 2) {
                            preview_.replaced = ok ? merged.bodies : QVector<int>();
                            for (int body : merged.bodies) preview_.restored.remove(body);
                        } else {
                            preview_.replaced.clear();
                            if (ok)
                                for (int body : merged.bodies) preview_.restored.insert(body);
                        }
                    } else {
                        preview_.replaced = ok ? merged.bodies : QVector<int>();
                    }
                } else if (ok && definition.operation < 0 && definition.feature == BodyFeature::Revolution
                           && definition.mergeOperation == 1) {
                    for (int body : definition.mergeBodies) preview_.restored.insert(body);
                }
                preview_.valid = ok;
                preview_.diagnostic = std::move(diagnostic);
                preview_.error = ok ? QString() : error;
                if (ok) clearBuildFeedback();
                else preparePreviewError(error);
                preview_.notice = ok ? notice : QString();
                preview_.geometry = std::move(geometry);
                preview_.resolvedExtrusion = ok ? std::move(resolvedExtrusion) : std::nullopt;
                preview_.display = std::move(display);
                previewDragVisible_ = false;
                refreshPreviewDragSource();
                preview_.retainedDisplay = std::move(retainedDisplay);
                preview_.resultDisplay = std::move(resultDisplay);
                preview_.additionalDisplays = std::move(additionalDisplays);
                if (ok && sceneResult) useExistingPreviewResults();
                rememberPreview();
                refreshPreviewLines();
                if (edgePicking_ && edgePickStatus_) edgePickStatus_(edgePickMessage());
                if (previewCallback_) previewCallback_(previewError());
                update();
                previewRerun_ = false;
            } else if (!previewHandlePending_ && previewPending()) {
                previewRerun_ = false;
                startPreviewJob();
            }
            if (previewHandlePending_) {
                const auto pending = previewHandleDefinition_;
                const int index = previewHandleIndex_;
                previewHandlePending_ = false;
                requestPreview(pending, index);
            }
        });
    });
}

QString CadViewport::preparePreviewError(QString error) {
    return presentBuildFailure(preview_.definition, preview_.index, std::move(error), preview_.diagnostic);
}

void CadViewport::showPanelBuildFailure(QObject *panel, const QString &error, quint64 revisionBeforeApply) {
    if (!panel || error.isEmpty()) return;
    if (revisionBeforeApply == buildDiagnosticRevision_ || error != buildDiagnosticError_) {
        clearBuildFeedback();
        showBuildDiagnostic(error, {});
    }
    buildDiagnosticPanel_ = panel;
}

void CadViewport::clearPanelBuildFailure(QObject *panel) {
    if (panel && buildDiagnosticPanel_ == panel) clearBuildFeedback();
}

void CadViewport::clearBuildFeedback() {
    clearBuildDiagnostic();
    if (previewErrorSketch_ >= 0 || !previewLoftErrors_.isEmpty()) {
        previewErrorSketch_ = -1;
        previewLoftErrors_.clear();
        update();
    }
}

QString CadViewport::presentBuildFailure(const ExtrusionObject &definition, int index, QString error,
                                         ForgeCad::BuildDiagnostic diagnostic) {
    prepareLoftDiagnostics(error, definition, index);
    previewErrorSketch_ = -1;
    const int section = ForgeCad::loftFailure(error).section;
    if (section >= 0) {
        if (!definition.loftSections.isEmpty()) {
            if (section < definition.loftSections.size() && definition.loftSections.at(section).kind == 7)
                previewErrorSketch_ = definition.loftSections.at(section).index;
        } else if (section < definition.loftSketches.size())
            previewErrorSketch_ = definition.loftSketches.at(section);
    }
    error = ForgeCad::visibleLoftError(error);
    if (diagnostic.paths.isEmpty() && diagnostic.context.isEmpty())
        diagnostic = ForgeCad::featureDiagnosticContext(definition, sketches_, extrusions_);
    showBuildDiagnostic(error, diagnostic);
    return error;
}

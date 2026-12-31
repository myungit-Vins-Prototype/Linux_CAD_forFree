#include "cad_assembly_instance.h"
#include "cad_memory.h"
#include "cad_mesh_heap.h"
#include "cad_mesh_batch.h"
#include <new>
#include "cad_assembly_workspace.h"
#include "forgeCad2026_viewport_internal.h"
#include "cad_geometry_refs.h"
#include "cad_feature_build.h"
#include "cad_history_chain.h"
#include "cad_loft_diagnostics.h"
#include "cad_sketch_reference_usage.h"
#include "cad_spatial_sketch.h"
#include "cad_topology_ref.h"
#include "fk_precision.h"
#include "fk_pcurve_checks.h"
#include "fk_tessellate.h"
#include "fk_refinement_scratch.h"

#include <utility>


namespace {
quint64 firstFreeBodyId(const QVector<ExtrusionObject> &features, const QVector<ModelBody> &models) {
    quint64 next = 1;
    for (const auto &feature : features) next = qMax(next, feature.modelBodyId + 1);
    for (const auto &model : models) next = qMax(next, model.id + 1);
    return next;
}

// Salti di circa un angolo aureo tra corpi consecutivi. Varia anche
// luminosità e saturazione per distinguere tinte vicine nei grandi assiemi.
QColor stepBodyColor(quint64 index) {
    const int hue = int((207 + index * 137) % 360);
    const int saturation = 105 + int((index * 47 + index / 360) % 128);
    const int value = 184 + int((index * 29 + index / (360 * 128)) % 64);
    return QColor::fromHsv(hue, saturation, value).toRgb();
}

void deferHistoryFeature(ExtrusionObject &feature) {
    feature.historyRebuildPending = true;
    feature.deferredGeometry = false;
    feature.cachedGeometry = false;
    feature.forgeBody.reset();
    feature.curve.reset();
    feature.curves.clear();
    feature.curveReferenceKeys.clear();
    feature.patternResults.clear();
    feature.display = {};
    feature.datumValid = false;
    feature.solid = false;
    feature.error.clear();
    feature.buildDiagnostic = {};
    feature.notice.clear();
    feature.referenceResolutions.clear();
}

QString sketchPositionError(const CadViewport &view, const ExtrusionObject &feature, int position = -1) {
    if (position < 0) position = view.storyboardPosition();
    for (int sketch : ForgeCad::sketchesOf(feature)) if (sketch >= 0 && sketch < view.sketches().size()
        && view.storyboardIndex(true, sketch) >= position)
        return QStringLiteral("Lo schizzo %1 deve precedere la lavorazione: sposta il cursore o riordina lo schizzo.").arg(view.sketches().at(sketch).name);
    return {};
}
}

DocumentState CadViewport::currentDocument() const { return documentState(); }

DocumentState CadViewport::evaluatedDocument() {
    // An explicit full-model consumer needs current derived sketches and
    // bodies even when the scene is rolled back. Keep editing snapshots cheap.
    if (deferredSketches_.isEmpty() &&
        (std::any_of(extrusions_.cbegin(), extrusions_.cend(), [](const auto &f) { return f.historyRebuildPending; }) ||
         std::any_of(sketches_.cbegin(), sketches_.cend(), [](const auto &s) { return s.historyRebuildPending; }))) {
        rebuildPendingHistory(true);
        applyHistoryPosition();
    }
    return documentState();
}

DocumentState CadViewport::recoveryDocument() const { return documentState(false); }

bool CadViewport::recoverySnapshotReady() const {
    return !interactionLocked_ && !responsiveWork_ && !pointDragActive_ && !draggingControlPoint_
        && bodyDragSegment_<0 && circleRadiusDrag_<0 && !featureHandleDragging_ && !planeResizing_;
}

bool CadViewport::hasPendingSketchChanges() const { return !deferredSketches_.isEmpty(); }

void CadViewport::adoptDocumentIdentity(const ForgeCad::DocumentVersion &identity, const QUuid &base) {
    documentVersion_ = identity; documentBaseCheckinId_ = base;
}

int CadViewport::rebuildAllFeatures() {
    if(documentReadOnly_)return -1;
    if (extrusions_.isEmpty()) return 0;
    recordUndo();
    // Rigenerare non cambia il contratto dei risultati storici: le feature
    // successive possono riferirsi a facce/bordi dell'intero aggregato.
    // Solo le ripetizioni create nel nuovo formato espongono componenti.
    for (ExtrusionObject &body : extrusions_) {
        body.cachedGeometry = false;
        body.buildNanoseconds = -1;
        body.suppressedBodyCache.reset();
    }
    regenerateAll();
    documentChanged();
    int failed = 0;
    for (const ExtrusionObject &body : extrusions_) failed += !body.suppressed && !body.error.isEmpty() ? 1 : 0;
    return failed;
}

LengthUnit CadViewport::lengthUnit() const { return lengthUnit_; }

void CadViewport::setLengthUnit(LengthUnit unit) {
    if(documentReadOnly_)return;
    if (unit == lengthUnit_) return;
    lengthUnit_ = unit;
    ForgeCad::setDisplayLengthUnit(unit, this);
    documentChanged();
}

void CadViewport::loadDocument(DocumentState state,
                      const std::function<void(int, int, const QString &)> &progress ) {
    ForgeCad::pruneUnusedSketchReferences(state);
    ScopedWork work(workCallback_, QStringLiteral("Caricamento e rigenerazione del documento..."));
    // Ripristino dello stesso assieme: il primo aggancio ricontrolla comunque
    // identità, file annidati e contenuto binario prima di usare la mappa.
    auto source=state.assemblyDocument && state.version.documentId==documentVersion_.documentId
        ? flexibleSource_ : nullptr;
    resetDocumentForLoad();
    flexibleSource_=std::move(source);
    calculationAccuracy_ = state.calculationAccuracy;
    renderAssets_ = std::move(state.renderAssets);
    deferredSketches_.clear();
    if(!state.pendingSketchChanges.isEmpty())for(auto &body:state.extrusions)body.cachedGeometry=false;
    activeSketch_ = -1;
    selection_ = {};
    assemblyDocument_ = state.assemblyDocument;
    adoptDocumentIdentity(state.version, state.baseCheckinId);
    if (state.orientationSet) camera_.orientation_ = state.orientation;
    lengthUnit_ = state.lengthUnitSet ? state.lengthUnit : LengthUnit::Millimeter;
    ForgeCad::setDisplayLengthUnit(lengthUnit_, this);
    ForgeCad::normalizePatternResultOrder(state.sketches, state.extrusions);
    ForgeCad::normalizeModelHistory(state);
    const auto reconnected = ForgeCad::reconnectMergedHistory(state.extrusions);
    ForgeCad::invalidateHistoryCaches(state, reconnected);
    // Registra la genealogia dell'intero snapshot prima di ricostruire i
    // risultati runtime delle ripetizioni. Altrimenti un operando sostituito
    // rompe le dichiarazioni dei B-rep salvati a valle e puo' far risolvere
    // due riferimenti simmetrici sullo stesso bordo.
    for(int i=0;i<state.extrusions.size();++i)
        if(state.extrusions.at(i).cachedGeometry&&state.extrusions.at(i).forgeBody)
            ForgeCad::registerFeatureGenealogy(state.extrusions.at(i),i,state.sketches,state.extrusions);
    ForgeCad::migrateLegacySheetReferences(state);
    // Con la cache completa il primo atto può essere la modifica di una
    // quota. Registrare prima il contorno che ha prodotto la presa.
    for (auto &f : state.extrusions)
        if (f.cachedGeometry) ForgeCad::refreshEdgeWitnesses(f,state.extrusions);
    for (auto &sketch : state.sketches) ForgeCad::refreshEdgeWitnesses(sketch,state.extrusions);
    sketches_ = std::move(state.sketches);
    storyPosition_ = -1;
    insertionSketchSourceSize_ = -1;
    historyPosition_ = -1;
    insertionSourceSize_ = -1;
    extrusions_ = std::move(state.extrusions);
    modelBodies_ = std::move(state.modelBodies);
    if (!geometryOnly_ && assemblyDocument_ && !flexibleSource_) ForgeCad::primeFlexibleSource(*this);
    std::vector<CurveObject *> curveJobs;
    for (SketchObject &sketch : sketches_) {
        CurveObject *curves = sketch.curves.data();  // detach dei QVector prima dei worker
        for (int i = 0; i < sketch.curves.size(); ++i) curveJobs.push_back(curves + i);
    }
    ForgeCad::Kernel::parallelFor(curveJobs.size(), ForgeCad::Kernel::threadCount(0), [&](std::size_t i) {
        ForgeCad::recalculateCurve(*curveJobs[i], tessellationQuality_);
    });
    const int totalBodies = qMax(1, int(extrusions_.size()));
    if (progress) progress(0, totalBodies, QStringLiteral("Preparazione degli schizzi..."));
    const bool compact = reconnected.isEmpty() && state.pendingSketchChanges.isEmpty()
        && std::any_of(extrusions_.cbegin(), extrusions_.cend(), [](const auto &f) { return f.deferredGeometry; })
        && std::all_of(extrusions_.cbegin(), extrusions_.cend(), [](const auto &f) {
            return f.deferredGeometry || f.suppressed || (f.cachedGeometry && f.forgeBody)
                || ForgeCad::isCurveBody(f) || ForgeCad::isDatumBody(f);
        });
    if (compact) {
        // Gli schizzi salvati includono il piano risolto. Seguirne ora gli
        // appoggi costringerebbe a ricreare gli stadi che li hanno generati.
        QVector<int> references;
        for (int i = 0; i < extrusions_.size(); ++i) {
            auto &f = extrusions_[i];
            if (!f.suppressed && !f.forgeBody && (ForgeCad::isCurveBody(f) || ForgeCad::isDatumBody(f))) {
                // Le curve estratte nascoste possono dipendere da un'intera catena.
                f.deferredGeometry = true;
                if (f.visible) references.append(i);
            }
            if (f.operation < 0 && (f.feature == BodyFeature::Extrusion || f.feature == BodyFeature::Revolution)
                && f.sketchIndex >= 0 && f.sketchIndex < sketches_.size()) f.plane = sketches_.at(f.sketchIndex).plane;
            f.cachedGeometry = false;
        }
        materializeHistory(references);
        if (progress) progress(totalBodies, totalBodies, QStringLiteral("Risultati caricati"));
    } else regenerateAll(progress);
    if (progress && extrusions_.isEmpty()) progress(1, 1, QStringLiteral("Preparazione della scena..."));
    restoreDocument(documentState());
    if (geometryOnly_) return;
    fitAll();
    if (renderMaterialsActive()) initializeRenderLighting();
    releaseReplacedDocumentMemory();
}

void CadViewport::loadPreviewDocument(DocumentState state) {
    resetDocumentForLoad();
    calculationAccuracy_ = state.calculationAccuracy;
    renderAssets_ = std::move(state.renderAssets);
    activeSketch_ = -1;
    selection_ = {};
    assemblyDocument_ = state.assemblyDocument;
    adoptDocumentIdentity(state.version, state.baseCheckinId);
    if (state.orientationSet) camera_.orientation_ = state.orientation;
    lengthUnit_ = state.lengthUnitSet ? state.lengthUnit : LengthUnit::Millimeter;
    ForgeCad::setDisplayLengthUnit(lengthUnit_, this);
    ForgeCad::normalizePatternResultOrder(state.sketches, state.extrusions);
    ForgeCad::normalizeModelHistory(state);
    sketches_ = std::move(state.sketches);
    storyPosition_ = -1;
    insertionSketchSourceSize_ = -1;
    historyPosition_ = -1;
    insertionSourceSize_ = -1;
    extrusions_ = std::move(state.extrusions);
    modelBodies_ = std::move(state.modelBodies);
    for (SketchObject &sketch : sketches_)
        for (CurveObject &curve : sketch.curves) ForgeCad::recalculateCurve(curve, 0);
    for (ExtrusionObject &body : extrusions_) {
        if (body.forgeBody) {
            body.solid = !body.forgeBody->isSheet();
            if (body.display.quality != 0) ForgeCad::tessellateForScene(body, 0, body.display);
        } else {
            body.display = {};
        }
    }
    sceneBoundsDirty_ = true;
    setViewPreset(4);
    fitAll();
    update();
    releaseReplacedDocumentMemory();
}

QVector<ForgeCad::ExportBody> CadViewport::exportableBodies() const {
    QVector<ForgeCad::ExportBody> result;
    for (int index = 0; index < extrusions_.size(); ++index) {
        const ExtrusionObject &body = extrusions_.at(index);
        if (body.visible && body.error.isEmpty() && (body.forgeBody || body.curve))
            result.append({body.name, body.forgeBody, body.curve, meshColorForFeature(index)});
        // Curve proiettate: le curve oltre la prima come voci a parte.
        for (int k = 1; body.visible && body.error.isEmpty() && k < body.curves.size(); ++k)
            result.append({QStringLiteral("%1 (%2)").arg(body.name).arg(k + 1), nullptr, body.curves.at(k), meshColorForFeature(index)});
    }
    return result;
}

ForgeCad::StlExportOptions CadViewport::suggestedStlOptions() const {
    return ForgeCad::suggestedStlOptions(exportableBodies());
}

int CadViewport::displayMode() const { return displayMode_; }

bool CadViewport::hiddenEdgesVisible() const { return hiddenEdgesVisible_; }

int CadViewport::lightingPreset() const { return lightingPreset_; }

int CadViewport::tessellationQuality() const { return tessellationQuality_; }

bool CadViewport::wheelZoomEnabled() const { return wheelZoomEnabled_; }

bool CadViewport::referencePlanesVisible() const { return referencePlanesVisible_; }

bool CadViewport::gridVisible() const { return gridVisible_; }

const QVector<SketchObject> &CadViewport::sketches() const { return sketches_; }

const QVector<ExtrusionObject> &CadViewport::extrusions() const { return extrusions_; }

const QVector<ModelBody> &CadViewport::modelBodies() const { return modelBodies_; }

int CadViewport::historyPosition() const { return historyPosition_ < 0 ? int(extrusions_.size()) : historyPosition_; }

bool CadViewport::isBodyDrawn(int index, bool includeSketchResults) const {
    if (index < 0 || index >= extrusions_.size() || extrusions_.at(index).historyRebuildPending) return false;
    // Il cursore limita la scena dei riferimenti senza sovrascrivere la
    // preferenza Mostra/Nascondi del piano, che deve sopravvivere al rollback.
    int referenceEnd = historyPosition();
    if (refPicking_ && refPickOwner_ >= 0) referenceEnd = refPickOwner_;
    if (sketchMode_ && sketchContextEnd_ >= 0) referenceEnd = sketchContextEnd_;
    if (!extrusions_.at(index).modelBodyId && index >= referenceEnd) return false;
    bool drawn = extrusions_.at(index).visible;
    if (panelEditOwner_ >= 0) {
        if (index >= panelEditOwner_) return false;
        if (extrusions_.at(index).modelBodyId) drawn = panelEditBodies_.contains(index);
    }
    // La scelta in modifica usa la scena prima della feature, anche dopo
    // Azzera/anteprima fallita. Non altera i flag salvati del documento.
    if (refPicking_ && ForgeCad::isShapeBody(extrusions_.at(index))) {
        if (refPickOwner_ >= 0) drawn = refPickContextBodies_.contains(index);
        else if (!sketchMode_ && pickBodies_.contains(index)) drawn = true;
        // La scena storica può riattivare uno stadio consumato, ma
        // Nascondi sul corpo logico vale per tutti i suoi stadi. Leggere
        // il flag anche se cambia mentre il pannello attende il clic.
        if (drawn && !extrusions_.at(index).visible) {
            const int model = modelBodyIndexForFeature(index);
            if (model >= 0 && !modelBodies_.at(model).visible) return false;
        }
    }
    if(sketchMode_ && sketchContextEnd_>=0) {
        const auto &bodies = includeSketchResults ? sketchDisplayBodies_ : sketchContextBodies_;
        drawn = index<bodies.size() && bodies.at(index);
    }
    return drawn;
}

// Le mesh richieste vengono calcolate su copie separate; solo il thread GUI
// pubblica le cache. La vista e gli snapshot restano leggibili durante i worker.
void CadViewport::ensureBodyDisplay(int index) const {
    ensureBodyDisplays({index});
}

void CadViewport::ensureVisibleBodyDisplays() const {
    if (geometryOnly_) return;
    QVector<int> requested;
    for (int index=0;index<extrusions_.size();++index)
        if (isBodyDrawn(index)) requested.append(index);
    ensureBodyDisplays(requested);
}

void CadViewport::ensureBodyDisplays(const QVector<int> &indices) const {
    auto *self=const_cast<CadViewport *>(this);
    // Un paint durante il worker usa la scena precedente senza avviare altro lavoro.
    if (self->responsiveWork_ || geometryOnly_) return;
    QSet<int> requested;
    const auto collect = [&](auto &&visit, int index) -> void {
        if (index<0 || index>=extrusions_.size() || requested.contains(index)) return;
        const auto &body=extrusions_.at(index);
        if (body.display.quality==tessellationQuality_ || (!body.forgeBody && !body.curve)) return;
        requested.insert(index);
        const int parent = ForgeCad::instanceSource(body,index,extrusions_);
        if (parent >= 0) visit(visit,parent);
        // Le ripetizioni possono usare la mesh della base anche quando e' nascosta.
        if (body.feature==BodyFeature::Pattern && body.firstBody>=0 && body.firstBody<index)
            visit(visit,body.firstBody);
    };
    for (int index:indices) collect(collect,index);
    if (requested.isEmpty()) return;
    auto ordered=requested.values();
    std::sort(ordered.begin(),ordered.end());
    struct MeshWork {
        int index;
        ExtrusionObject source;
        BodyDisplay display;
        bool instance=false;
        int translatedFrom=-1;
        QVector3D offset{};
        std::uint64_t estimate=0;
    };
    std::vector<MeshWork> pending;
    pending.reserve(ordered.size());
    bool replacesDisplay=false, increasing=false;
    for (int index:ordered) {
        const auto &old=extrusions_.at(index).display;
        replacesDisplay=replacesDisplay || !old.vertices.isEmpty() || !old.edges.isEmpty() || bool(old.instancedBase);
        pending.push_back({index,extrusions_.at(index),{}});
        // Non trattenere una seconda copia delle vecchie mesh fino alla fine del gruppo.
        pending.back().source.display={};
        increasing = increasing || (old.quality >= 0 && old.quality < tessellationQuality_);
        pending.back().estimate=ForgeCad::MeshBatch::estimate(
            std::uint64_t(old.vertices.size()/3),old.quality,tessellationQuality_);
        pending.back().instance=ForgeCad::instanceSource(pending.back().source,index,extrusions_)>=0;
    }
    const int quality=tessellationQuality_;
    const auto cancellation=ForgeCad::Kernel::currentCancellation;
    const auto cores=std::max(1u,ForgeCad::Kernel::threadCount(0));
    // Le mesh nuove sono memoria finale della scena: coda continua per non
    // attendere il corpo piu' lento a ogni gruppo. Nel cambio qualita' i gruppi
    // limitano invece la sovrapposizione delle vecchie cache con le nuove.
    // Per le copie FBR4 i confini determinano il prototipo condiviso.
    // Mantenerli come prima, anche per incrementi di qualita'.
    const std::size_t wave=replacesDisplay ? std::size_t(cores)*4 : pending.size();
    const bool smallAssembly=assemblyDocument_ && pending.size()>1 && pending.size()<=cores/2;
    const bool adaptive=increasing && replacesDisplay && (pending.size()>=32 || smallAssembly);
    DeferredWork work(self,QStringLiteral("Preparazione di %1 mesh...").arg(pending.size()));
    QElapsedTimer timer;timer.start();
    // Il piano vive quanto la transizione. Campiona le arene solo dopo
    // il join, senza bloccare i worker durante il raffinamento.
    ForgeCad::NativeMemory::MeshHeapPolicy heap;
    std::uint64_t newBytes = 0, publishedBytes = 0;
    const bool profile=qEnvironmentVariableIsSet("FORGECAD_PROFILE");
    unsigned peakWorkers=0;
    for (std::size_t offset=0;offset<pending.size();) {
        auto count=std::min(wave,pending.size()-offset);
        ForgeCad::MeshBatch::WorkSplit split{count>=cores ? cores : 1u};
        std::vector<std::size_t> order;
        std::uint64_t available=0;
        if (adaptive) {
            try { available=ForgeCad::availableMemoryBytes(); }
            catch (const std::bad_alloc &) { available=1; }
            // Le copie FBR4 conservano gli stessi confini di condivisione.
            const auto budget=ForgeCad::MeshBatch::byteBudget(available);
            const auto limit=assemblyDocument_ ? budget : heap.batchLimit(budget,publishedBytes);
            const auto plan=ForgeCad::MeshBatch::plan(assemblyDocument_ ? count : pending.size()-offset,cores,available,
                [&](std::size_t k) { return pending[offset+k].estimate; },limit);
            if (!assemblyDocument_) count=plan.count;
            split.bodies=plan.workers;
            // Il lavoro piu' lungo parte prima. L'ordine di pubblicazione
            // e l'indice della base delle istanze rimangono invariati.
            if (plan.workers>1) {
                try {
                    order.reserve(count);
                    for (std::size_t k=0;k<count;++k) order.push_back(offset+k);
                    std::sort(order.begin(),order.end(),[&](std::size_t a,std::size_t b) {
                        const auto x=pending[a].estimate, y=pending[b].estimate;
                        return x!=y ? x>y : a<b;
                    });
                } catch (const std::bad_alloc &) {
                    order.clear(); // L'ordine originale e' sempre valido.
                }
            }
            // Se il prefisso non copre tutte le copie FBR4 o l'ordinamento
            // non e' disponibile, conservare il solo parallelismo esterno.
            if (!order.empty() && plan.count==count)
                split=ForgeCad::MeshBatch::split(plan,cores,available,assemblyDocument_,
                    [&](unsigned k) { return pending[order[k]].estimate; });
            // Oltre il budget di un intero lotto gia' pubblicato, lasciare
            // margine ai temporanei dei corpi piu' costosi. Conservare i
            // piani con parallelismo interno e i limiti gia' piu' stretti.
            if (!split.leading && available && publishedBytes >= budget)
                split.bodies=std::min(split.bodies,std::max(2u,cores*3/4));
            if (profile)
                std::fprintf(stderr,"PROFILO lotto mesh: %zu corpi, %u worker, prefisso %zu, %llu byte stimati, %u esterni, %u corpi con %u thread\n",
                             count,split.total(),plan.count,static_cast<unsigned long long>(plan.bytes),
                             split.bodies,split.leading,split.faces);
        }
        const auto scratchBytes=ForgeCad::Kernel::RefinementBudget::allowance(available,split.total());
        const unsigned threads=split.bodies;
        peakWorkers=std::max(peakWorkers,split.total());
        // Nello stesso lotto, una copia FBR4 con il medesimo payload Qt e
        // una sola traslazione ha la stessa triangolazione della prima.
        QHash<const char *,int> prototypes;
        std::vector<std::size_t> copies;
        if (assemblyDocument_ && count>1) for (std::size_t k=offset;k<offset+count;++k) {
            auto &item=pending[k];
            const auto &body=item.source;
            if (body.feature!=BodyFeature::Transform || !body.forgeBody || body.suppressed ||
                body.move.mate.kind!=MateKind::None || body.move.angle!=0 ||
                body.firstBody<0 || body.firstBody>=item.index) continue;
            const auto &base=extrusions_.at(body.firstBody);
            if (base.feature!=BodyFeature::Imported || base.suppressed || !base.forgeBody ||
                !base.importData.startsWith("FBR4")) continue;
            const auto key=base.importData.constData();
            const int first=prototypes.value(key,-1);
            if (first<0) { prototypes.insert(key,int(k)); continue; }
            const auto &ref=pending[first].source;
            if (extrusions_.at(ref.firstBody).importData.size()!=base.importData.size()) continue;
            item.translatedFrom=first;
            for (int j=0;j<3;++j) item.offset[j]=float(body.move.translation[j]-ref.move.translation[j]);
            copies.push_back(k);
        }

        self->runWhileResponsive([&] {
            ForgeCad::Kernel::CancellationScope scope(cancellation);
            // Con un solo worker per scarsita' di memoria evitare che
            // parallelFor riattivi tutti i core sulle facce interne.
            struct SerialScope {
                unsigned saved=ForgeCad::Kernel::parallelDepth;
                explicit SerialScope(bool serial) { if (serial) ++ForgeCad::Kernel::parallelDepth; }
                ~SerialScope() { ForgeCad::Kernel::parallelDepth=saved; }
            } serial(adaptive && threads==1);
            ForgeCad::Kernel::parallelFor(count,threads,[&](std::size_t k) {
                auto &item=pending[order.empty() ? offset+k : order[k]];
                if (item.translatedFrom<0 && !item.instance) {
                    ForgeCad::Kernel::RefinementBudget scratch(scratchBytes);
                    ForgeCad::Kernel::FaceWorkerScope budget(k<split.leading ? split.faces : 1u);
                    ForgeCad::tessellateForScene(item.source,quality,item.display);
                }
            });
            if (!copies.empty()) ForgeCad::Kernel::parallelFor(copies.size(),adaptive ? threads : cores,[&](std::size_t k) {
                auto &item=pending[copies[k]];
                auto &display=item.display;
                display=pending[item.translatedFrom].display;
                for (auto &point:display.vertices) point+=item.offset;
                for (auto &edge:display.edges) for (auto &point:edge) point+=item.offset;
                for (auto &point:display.faceLabelPoints) point+=item.offset;
                for (auto &curve:display.constructionCurves) for (auto &point:curve) point+=item.offset;
                // Con la base non disponibile la copia ne riporta lo stesso esito.
                if (display.failure.isEmpty())
                    display.rayIndex=std::make_shared<ForgeCad::Kernel::RayFaceIndex>(*item.source.forgeBody);
            });
        });
        if (self->tessellationQuality_!=quality) return;
        // Pubblicare le mesh stacca il vettore condiviso con la cache,
        // anche quando il documento geometrico è ancora lo stesso.
        const bool currentPreviewBodies = self->previewCacheContextValid_
            && self->previewCacheBodies_.constData() == self->extrusions_.constData();
        // La base di una ripetizione ha indice minore: pubblicarla per prima.
        for (std::size_t k=0;k<count;++k) {
            auto &item=pending[offset+k];
            if (item.index>=self->extrusions_.size()) continue;
            const auto &current=self->extrusions_.at(item.index);
            if (current.featureId!=item.source.featureId || current.forgeBody!=item.source.forgeBody
                || current.curve!=item.source.curve || current.curves!=item.source.curves) continue;
            if (item.instance) {
                if (ForgeCad::reuseInstanceMesh(item.source,item.index,self->sketches_,self->extrusions_,quality)) {
                    self->extrusions_[item.index].display=std::move(item.source.display);
                    continue;
                }
                ForgeCad::tessellateForScene(item.source,quality,item.display);
            }
            if (current.display.quality >= 0 && current.display.quality < quality) {
                const auto bytes=quint64(item.display.vertexStorageBytes());
                newBytes += bytes;
                publishedBytes += bytes;
            }
            auto &shown=self->extrusions_[item.index].display;
            if (!item.display.failure.isEmpty() && shown.quality>=0) {
                // Lo stesso B-rep ha gia' una mesh a un'altra qualita': resta in vista.
                shown.quality=quality;
                shown.failure=std::move(item.display.failure);
                continue;
            }
            shown=std::move(item.display);
            ForgeCad::configurePatternInstances(self->extrusions_[item.index],item.index,self->sketches_,self->extrusions_);
        }
        if (currentPreviewBodies) self->previewCacheBodies_ = self->extrusions_;
        heap.publish(newBytes,offset + count == pending.size(),available);
        offset+=count;
    }
    if (profile)
        std::fprintf(stderr,"PROFILO mesh richieste: %zu corpi, %u worker, %lld ms\n",pending.size(),peakWorkers,static_cast<long long>(timer.elapsed()));
    self->reportDisplayIssues();
}

// Un solo avviso per situazione. Gli errori di costruzione hanno la precedenza;
// l'albero mantiene comunque il segnale sul corpo.
void CadViewport::reportDisplayIssues() {
    QStringList lines;
    int hidden = 0;
    for (int index = 0; index < extrusions_.size(); ++index) {
        const auto &body = extrusions_.at(index);
        const QString issue = ForgeCad::displayIssue(body.display);
        if (issue.isEmpty() || !isBodyDrawn(index)) continue;
        if (lines.size() < 3) lines.append(QStringLiteral("%1: %2.").arg(body.name, issue));
        else ++hidden;
    }
    if (hidden) lines.append(QStringLiteral("Altri %1 corpi con lo stesso problema.").arg(hidden));
    QString message;
    if (!lines.isEmpty())
        message = QStringLiteral("Vista incompleta. La geometria esatta non è cambiata.\n") + lines.join(QLatin1Char('\n'));
    if (message == displayIssueReported_) return;
    const bool ownPanel = !displayIssueReported_.isEmpty() && buildDiagnosticError_ == displayIssueReported_;
    if (!ownPanel && !buildDiagnosticError_.isEmpty()) return;
    displayIssueReported_ = message;
    showBuildDiagnostic(message, {});
}

void CadViewport::refreshSketchContext() {
    sketchReferenceCacheValid_ = false;
    sketchContextEnd_=-1;sketchContextBodies_.clear();sketchContextSketches_.clear();sketchDisplayBodies_.clear();
    if(!sketchMode_ || activeSketch_<0 || activeSketch_>=sketches_.size())return;
    const auto steps = storyboard();
    const int stop = std::min(storyboardPosition(), storyboardIndex(true, activeSketch_));
    const int end = ForgeCad::storyFeatureLimit(extrusions_, steps, stop);
    sketchContextSketches_.fill(false, sketches_.size());
    sketchContextSketches_[activeSketch_] = true;
    for (int p = 0; p < stop; ++p) {
        if (steps.at(p).sketch) sketchContextSketches_[steps.at(p).index] = true;
    }
    sketchContextEnd_ = end;
    sketchContextBodies_.fill(false, extrusions_.size());
    for (int i = 0; i < end; ++i) {
        const auto &feature = extrusions_.at(i);
        if (!ForgeCad::isShapeBody(feature)) sketchContextBodies_[i] = feature.visible && !feature.suppressed && feature.error.isEmpty();
    }
    // Gli stadi precedenti esistono gia nel kernel: ripristinare solo la loro
    // visibilita di scena, senza spostare il cursore o modificare preferenze/undo.
    for(int i:resultBodiesBefore(end)) {
        bool visible=true;
        for(const auto &body:modelBodies_)if(body.id==extrusions_.at(i).modelBodyId){visible=body.visible;break;}
        sketchContextBodies_[i]=visible;
    }
    sketchDisplayBodies_ = sketchContextBodies_;
    if (!sketchSessionFeatures_.isEmpty()) {
        // Le conferme della sessione sostituiscono gli stadi di base; le
        // altre lavorazioni future restano escluse, anche dopo Undo/Redo.
        for (const auto &feature : extrusions_)
            if (sketchSessionFeatures_.contains(feature.featureId)
                && !ForgeCad::sketchesOf(feature).contains(activeSketch_))
                sketchSessionFeatures_.remove(feature.featureId);
        for (int i=0;i<extrusions_.size();++i)
            if (ForgeCad::isShapeBody(extrusions_.at(i))) sketchDisplayBodies_[i]=false;
        for (int i : resultBodiesBefore(end, sketchSessionFeatures_)) {
            bool visible=true;
            for (const auto &body : modelBodies_) if (body.id==extrusions_.at(i).modelBodyId) {visible=body.visible;break;}
            sketchDisplayBodies_[i]=visible;
        }
    }
    ensureVisibleBodyDisplays();
}

void CadViewport::applyHistoryPosition() {
    if (historyPosition_ >= 0) {
        QVector<ExtrusionObject> prefix = extrusions_.mid(0, historyPosition());
        QVector<ModelBody> bodies = modelBodies_;
        ForgeCad::normalizeModelHistory(prefix, bodies);
        for (int i = 0; i < extrusions_.size(); ++i)
            if (extrusions_.at(i).modelBodyId) extrusions_[i].visible = i < prefix.size() && prefix.at(i).visible;
    }
    // Un operando consumato resta nella storia, ma non e' un corpo
    // indipendente nella posizione corrente. Nasconderlo anche se l'utente
    // lo aveva mostrato durante il rollback, senza perdere la preferenza.
    for (int i = 0; i < historyPosition(); ++i)
        if (ForgeCad::isExposedPatternAggregate(i, extrusions_, historyPosition())) extrusions_[i].visible = false;
    const auto roots = storyboardRoots();
    QVector<int> requested;
    QSet<quint64> seen;
    for (int i = historyPosition() - 1; i >= 0; --i) {
        const auto &f = extrusions_.at(i);
        const auto id = f.modelBodyId;
        if (!id && f.visible && f.deferredGeometry && !f.suppressed) requested.append(i);
        if (!id || seen.contains(id) || f.suppressed || !f.error.isEmpty() || f.historyRebuildPending
            || roots.value(id, id) != id) continue;
        seen.insert(id);
        if (f.deferredGeometry) requested.append(i);
    }
    materializeHistory(requested);
    consumedBodies_.clear();
    for (ExtrusionObject &feature : extrusions_)
        if (feature.modelBodyId && roots.value(feature.modelBodyId, feature.modelBodyId) != feature.modelBodyId) {
            consumedBodies_.insert(feature.modelBodyId);
            feature.visible = false;
        }
}

void CadViewport::setHistoryPosition(int position) {
    const auto steps = storyboard();
    int p = steps.size();
    for (int i = 0; i < steps.size(); ++i) if (!steps.at(i).sketch && steps.at(i).index >= position) {
        p = i;
        while (p > 0 && steps.at(p-1).sketch) --p;
        break;
    }
    setStoryboardPosition(position >= extrusions_.size() ? steps.size() : p);
}

QVector<StoryStep> CadViewport::storyboard() const { return ForgeCad::modelStory(sketches_, extrusions_); }

int CadViewport::storyboardPosition() const { return storyPosition_ < 0 ? storyboard().size() : storyPosition_; }

int CadViewport::storyboardIndex(bool sketch, int index) const {
    if (!sketch) index = ForgeCad::patternSourceIndex(extrusions_, index);
    const auto steps = storyboard();
    for (int p = 0; p < steps.size(); ++p) if (steps.at(p).sketch == sketch && steps.at(p).index == index) return p;
    return -1;
}

void CadViewport::setStoryboardPosition(int position) {
    clearPreview();
    const auto steps = storyboard();
    storyPosition_ = position >= steps.size() ? -1 : qBound(0, position, int(steps.size()));
    historyPosition_ = -1;
    if (storyPosition_ >= 0) historyPosition_ = ForgeCad::storyFeatureLimit(extrusions_, steps, storyPosition_);
    for (ExtrusionObject &feature : extrusions_) for (const ModelBody &body : modelBodies_)
        if (feature.modelBodyId == body.id) feature.visible = feature.featureId == body.tipFeatureId && body.visible;
    selection_ = {};
    documentChanged(false);
}

int CadViewport::prepareStoryboardEdit(bool sketch, int index) {
    if (index < 0 || index >= (sketch ? sketches_.size() : extrusions_.size())) return -1;
    const int position = storyboardIndex(sketch, index);
    if (position < 0) return index;
    if (sketch) materializeHistory({}, {index});
    else {
        auto needed = ForgeCad::bodyOperands(extrusions_.at(index));
        needed.append(index);
        materializeHistory(needed);
    }
    if (position < storyboardPosition()) return index;
    if (sketch) {
        if (rebuildPendingHistoryThrough(position + 1)) applyHistoryPosition();
        return index;
    }
    const quint64 id = extrusions_.at(index).featureId;
    if (!rebuildPendingHistoryThrough(position + 1)) return index;
    applyHistoryPosition();
    for (int current = 0; current < extrusions_.size(); ++current)
        if (extrusions_.at(current).featureId == id) return current;
    return -1;
}

QString CadViewport::moveStoryboardStep(int from, int to) {
    if (documentReadOnly_) return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    if (sketchMode_) return QStringLiteral("Termina la modifica dello schizzo prima di riordinare la storia.");
    auto steps = storyboard();
    QVector<int> previousFeatures;
    for (const auto &step : steps) if (!step.sketch) previousFeatures.append(step.index);
    if (from < 0 || to < 0 || from >= steps.size() || to >= steps.size()) return QStringLiteral("Posizione della storia non valida.");
    if (from == to) return {};
    const StoryStep moved = steps.takeAt(from);
    steps.insert(to, moved);
    const QString error = ForgeCad::storySketchDependencyError(sketches_, extrusions_, steps);
    if (!error.isEmpty()) return error;
    if (!moved.sketch) {
        QVector<int> featureOrder;
        for (const auto &step : steps) if (!step.sketch) featureOrder.append(step.index);
        const int destination = featureOrder.indexOf(moved.index);
        const int original = previousFeatures.indexOf(moved.index);
        if (destination != original) {
            const int target = featureOrder.at(destination < original ? destination + 1 : destination - 1);
            return reorderFeatureTo(moved.index, target, steps);
        }
    }
    recordUndo();
    ForgeCad::placeStorySketches(sketches_, extrusions_, steps);
    selection_ = {moved.sketch ? SceneObjectKind::Sketch : SceneObjectKind::Extrusion, moved.index, -1};
    documentChanged();
    return {};
}

QString CadViewport::changeSketchSupport(int index, GeometryRef reference) {
    if (documentReadOnly_) return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    if (sketchMode_) return QStringLiteral("Termina la modifica dello schizzo prima di sostituire il piano.");
    if (index < 0 || index >= sketches_.size() || (reference.kind != 1 && reference.kind != 5 && reference.kind != 8))
        return QStringLiteral("Scegli un piano di origine, un piano di costruzione o una faccia piana.");
    if (ForgeCad::isBodyRef(reference)) {
        if (reference.index < 0 || reference.index >= extrusions_.size()) return QStringLiteral("Riferimento non valido.");
        reference.featureId = extrusions_.at(reference.index).featureId;
        if (storyboardIndex(false, reference.index) >= storyboardIndex(true, index))
            return QStringLiteral("Il piano di riferimento deve precedere lo schizzo nella storia.");
    }
    ForgeCad::ResolvedRef resolved;
    QString error;
    if (!ForgeCad::resolveSketchSupport(reference, extrusions_.size(), sketches_, extrusions_, resolved, &error) || !resolved.hasPlane)
        return error.isEmpty() ? QStringLiteral("Il riferimento non e' un piano valido.") : error;
    SketchObject next = sketches_.at(index);
    next.plane = reference.kind == 1 ? reference.index : kFacePlane;
    next.datumPlane = reference.kind == 8 ? reference.index : -1;
    next.support = reference.kind != 1 ? std::make_shared<GeometryRef>(reference) : nullptr;
    next.supportError.clear();
    next.customFrame = true;
    if (reference.kind == 1) next.frame = ForgeCad::referenceSketchFrame(reference.index, camera_.orientation_);
    else {
        SketchFrame plane;
        for (int k = 0; k < 3; ++k) { plane.origin[k] = resolved.point[k]; plane.normal[k] = resolved.direction[k]; }
        if (reference.kind == 8) plane = extrusions_.at(reference.index).datumFrame;
        else plane = ForgeCad::faceSketchFrame(resolved.point, resolved.direction, ForgeCad::Kernel::Vec3(0,0,1));
        next.frame = datumSketchFrame(plane, &next.frame);
    }
    next.faceSource = reference.kind == 1 ? QString() : extrusions_.at(reference.index).name;
    recordUndo();
    sketches_[index] = std::move(next);
    regenerateFrom(0, {}, QSet<int>{index});
    selection_ = {SceneObjectKind::Sketch, index, -1};
    documentChanged();
    return {};
}

QVector<int> CadViewport::resultBodiesBefore(int position, const QSet<quint64> &extraFeatures) const {
    const int end = position < 0 || position >= extrusions_.size() || !extraFeatures.isEmpty()
        ? historyPosition() : position;
    QHash<quint64, int> last;
    QSet<quint64> consumed;
    for (int index = 0; index < end; ++index) {
        const ExtrusionObject &feature = extrusions_.at(index);
        if (position >= 0 && index >= position && !extraFeatures.contains(feature.featureId)) continue;
        if (!feature.modelBodyId || feature.historyRebuildPending || feature.suppressed || !feature.error.isEmpty()
            || (!feature.forgeBody && !feature.deferredGeometry)) continue;
        for (int operand : ForgeCad::hiddenOperands(feature, extrusions_))
            if (operand >= 0 && operand < extrusions_.size() && extrusions_.at(operand).modelBodyId != feature.modelBodyId)
                consumed.insert(extrusions_.at(operand).modelBodyId);
        last.insert(feature.modelBodyId, index);
    }
    QVector<int> result;
    for (auto it = last.cbegin(); it != last.cend(); ++it)
        if (!consumed.contains(it.key()) && !ForgeCad::isExposedPatternAggregate(it.value(), extrusions_, end)
            && extrusions_.at(it.value()).forgeBody && ForgeCad::isShapeBody(extrusions_.at(it.value())))
            result.append(it.value());
    std::sort(result.begin(), result.end());
    return result;
}

QHash<quint64, quint64> CadViewport::storyboardRoots() const {
    QHash<quint64, quint64> parent;
    for (int index = 0; index < historyPosition(); ++index) {
        const ExtrusionObject &feature = extrusions_.at(index);
        if (!feature.modelBodyId || feature.suppressed || !feature.error.isEmpty()
            || (!feature.forgeBody && !feature.deferredGeometry)) continue;
        for (int operand : ForgeCad::hiddenOperands(feature, extrusions_)) {
            if (operand < 0 || operand >= extrusions_.size()) continue;
            const quint64 consumed = extrusions_.at(operand).modelBodyId;
            if (consumed && consumed != feature.modelBodyId && !parent.contains(consumed)) parent.insert(consumed, feature.modelBodyId);
        }
    }
    QHash<quint64, quint64> roots;
    for (const ModelBody &body : modelBodies_) {
        quint64 root = body.id;
        for (int guard = 0; parent.contains(root) && guard <= modelBodies_.size(); ++guard) root = parent.value(root);
        roots.insert(body.id, root);
    }
    return roots;
}

QVector<int> CadViewport::storyboardBodyIndices(const QHash<quint64, quint64> &roots) const {
    const bool rollback = historyPosition() < extrusions_.size();
    QVector<int> indices;
    for (int index = 0; index < modelBodies_.size(); ++index) {
        const auto id = modelBodies_.at(index).id;
        if (roots.value(id, id) == id && (!rollback || modelBodyTip(index) >= 0))
            indices.append(index);
    }
    return indices;
}

QVector<int> CadViewport::featureSketches(int index) const {
    return index >= 0 && index < extrusions_.size() ? ForgeCad::sketchesOf(extrusions_.at(index)) : QVector<int>();
}

void CadViewport::setModelBodyVisible(int index, bool visible) {
    if(documentReadOnly_)return;
    if (index < 0 || index >= modelBodies_.size() || modelBodies_.at(index).visible == visible) return;
    recordUndo();
    ModelBody &model = modelBodies_[index];
    model.visible = visible;
    for (ExtrusionObject &feature : extrusions_)
        if (feature.modelBodyId == model.id) feature.visible = feature.featureId == model.tipFeatureId && visible;
    if (!visible && selection_.kind == SceneObjectKind::Extrusion
        && selection_.index >= 0 && selection_.index < extrusions_.size()
        && extrusions_.at(selection_.index).modelBodyId == model.id) selection_ = {};
    documentChanged();
}

QColor CadViewport::modelBodyMeshColor(int index) const {
    if (index < 0 || index >= modelBodies_.size()) return QColor();
    const ModelBody &model = modelBodies_.at(index);
    if (model.meshColor.isValid()) return model.meshColor;
    const int tip = modelBodyTip(index);
    return tip >= 0 && !extrusions_.at(tip).solid ? QColor::fromRgbF(0.20, 0.80, 0.95)
                                                  : QColor::fromRgbF(0.25, 0.65, 0.90);
}

void CadViewport::setModelBodyMeshColor(int index, const QColor &color) {
    if(documentReadOnly_)return;
    if (index < 0 || index >= modelBodies_.size() || !color.isValid()) return;
    const QColor opaque(color.red(), color.green(), color.blue());
    if (modelBodies_.at(index).meshColor == opaque) return;
    recordUndo();
    modelBodies_[index].meshColor = opaque;
    documentChanged();
}

void CadViewport::setRenderAssets(const ForgeCad::RenderSceneAssets &assets) {
    if (documentReadOnly_ || !assets.valid() || assets == renderAssets_) return;
    recordUndo();
    renderAssets_ = assets;
    documentChanged();
}

void CadViewport::previewRenderAssets(std::optional<ForgeCad::RenderSceneAssets> assets) {
    renderAssetDraft_ = std::move(assets);
    update();
}

void CadViewport::previewRenderMaterials(QVector<ModelBody> bodies) {
    renderMaterialDraft_ = std::move(bodies);
    update();
}

QString CadViewport::setRenderMaterials(const QVector<ModelBody> &bodies) {
    if (documentReadOnly_) return QStringLiteral("Documento in sola lettura.");
    if (bodies.size() != modelBodies_.size()) return QStringLiteral("È cambiato l’elenco dei corpi.");
    bool changed = false;
    for (qsizetype i = 0; i < bodies.size(); ++i) {
        if (bodies[i].id != modelBodies_[i].id || !bodies[i].renderMaterial.valid())
            return QStringLiteral("Materiale o corpo non valido.");
        changed |= !(bodies[i].renderMaterial == modelBodies_[i].renderMaterial);
    }
    if (changed) {
        recordUndo();
        for (qsizetype i = 0; i < bodies.size(); ++i) modelBodies_[i].renderMaterial = bodies[i].renderMaterial;
        documentChanged();
    }
    return {};
}

int CadViewport::modelBodyIndexForFeature(int feature) const {
    if (feature < 0 || feature >= extrusions_.size()) return -1;
    const quint64 id = extrusions_.at(feature).modelBodyId;
    for (int index = 0; index < modelBodies_.size(); ++index)
        if (modelBodies_.at(index).id == id) return index;
    return -1;
}

QColor CadViewport::meshColorForFeature(int feature) const {
    const int model = modelBodyIndexForFeature(feature);
    if (model >= 0) return modelBodyMeshColor(model);
    return feature >= 0 && feature < extrusions_.size() && !extrusions_.at(feature).solid
        ? QColor::fromRgbF(0.20, 0.80, 0.95) : QColor::fromRgbF(0.25, 0.65, 0.90);
}

QString CadViewport::renameModelBody(int index, const QString &name) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    const QString clean = name.trimmed();
    if (index < 0 || index >= modelBodies_.size()) return QStringLiteral("Corpo non valido.");
    if (clean.isEmpty()) return QStringLiteral("Il nome non puo' essere vuoto.");
    if (modelBodies_.at(index).name == clean) return {};
    recordUndo();
    modelBodies_[index].name = clean;
    documentChanged();
    return {};
}

int CadViewport::modelBodyTip(int index) const {
    if (index < 0 || index >= modelBodies_.size()) return -1;
    if (historyPosition_ >= 0) {
        const quint64 bodyId = modelBodies_.at(index).id;
        for (int feature = historyPosition() - 1; feature >= 0; --feature) {
            const ExtrusionObject &stage = extrusions_.at(feature);
            if (stage.modelBodyId == bodyId && !stage.suppressed && stage.error.isEmpty() && stage.forgeBody) return feature;
        }
        return -1;
    }
    const quint64 featureId = modelBodies_.at(index).tipFeatureId;
    for (int feature = 0; feature < extrusions_.size(); ++feature)
        if (extrusions_.at(feature).featureId == featureId) return feature;
    return -1;
}

void CadViewport::deleteModelBody(int index) {
    if (index < 0 || index >= modelBodies_.size()) return;
    const quint64 id = modelBodies_.at(index).id;
    QVector<SceneSelection> features;
    for (int feature = 0; feature < extrusions_.size(); ++feature)
        if (extrusions_.at(feature).modelBodyId == id) features.append({SceneObjectKind::Extrusion, feature, -1});
    deleteObjects(features);
}

QString CadViewport::setFeatureSuppressed(int index, bool suppressed) {
    if (index < 0 || index >= extrusions_.size()) return QStringLiteral("Feature non valida.");
    if (!extrusions_.at(index).modelBodyId) return QStringLiteral("Questa geometria di riferimento non appartiene a una storyboard.");
    return setFeaturesSuppressed({index}, suppressed);
}

QString CadViewport::setFeaturesSuppressed(const QVector<int> &indices, bool suppressed) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    QVector<int> list;
    for (int selected : indices) {
        const int root = ForgeCad::patternSourceIndex(extrusions_, selected);
        for (int index = 0; index < extrusions_.size(); ++index)
            if (ForgeCad::patternSourceIndex(extrusions_, index) == root && extrusions_.at(index).modelBodyId
                && extrusions_.at(index).suppressed != suppressed && !list.contains(index)) list.append(index);
    }
    if (list.isEmpty()) return {};
    std::sort(list.begin(), list.end());
    QHash<quint64, bool> bodyVisible;
    for (int index : list) {
        const quint64 bodyId = extrusions_.at(index).modelBodyId;
        bool visible = true;
        for (const ModelBody &body : modelBodies_)
            if (body.id == bodyId) { visible = body.visible; break; }
        bodyVisible.insert(bodyId, visible);
    }
    recordUndo();
    for (int index : list) {
        ExtrusionObject &feature = extrusions_[index];
        const quint64 bodyId = feature.modelBodyId;
        const QVector<int> consumed = ForgeCad::hiddenOperands(feature, extrusions_);
        if (suppressed) ForgeCad::rememberSuppressedBody(feature, index, extrusions_, calculationAccuracy_);
        feature.suppressed = suppressed;
        for (int operand : consumed) {
            if (operand < 0 || operand >= extrusions_.size() || extrusions_.at(operand).modelBodyId == bodyId) continue;
            bool consumedElsewhere = false;
            if (suppressed) {
                for (int other = 0; other < extrusions_.size() && !consumedElsewhere; ++other)
                    consumedElsewhere = other != index && !extrusions_.at(other).suppressed
                                     && ForgeCad::hiddenOperands(extrusions_.at(other), extrusions_).contains(operand);
            }
            extrusions_[operand].visible = suppressed && !consumedElsewhere;
            // La soppressione rilascia questo corpo: il vecchio filtro di
            // consumo non deve ripristinare la visibilita' precedente
            // durante la normalizzazione della rigenerazione successiva.
            if (extrusions_.at(operand).visible)
                consumedBodies_.remove(extrusions_.at(operand).modelBodyId);
        }
    }
    QVector<bool> dirty(extrusions_.size(), false);
    for (int index : list) dirty[index] = true;
    regenerateFrom(list.first(), std::move(dirty), {});
    int lastTip = -1;
    for (auto it = bodyVisible.cbegin(); it != bodyVisible.cend(); ++it) {
        int tip = -1;
        for (int candidate = extrusions_.size() - 1; candidate >= 0; --candidate)
            if (extrusions_.at(candidate).modelBodyId == it.key() && !extrusions_.at(candidate).suppressed) { tip = candidate; break; }
        for (int candidate = 0; candidate < extrusions_.size(); ++candidate)
            if (extrusions_.at(candidate).modelBodyId == it.key()) extrusions_[candidate].visible = candidate == tip && it.value();
        if (tip >= 0) lastTip = tip;
    }
    selection_ = lastTip >= 0 ? SceneSelection{SceneObjectKind::Extrusion, lastTip, -1} : SceneSelection{};
    documentChanged();
    return {};
}

void CadViewport::deleteFeature(int index) { deleteFeatures({index}); }

void CadViewport::deleteFeatures(const QVector<int> &indices) {
    if(documentReadOnly_)return;
    QVector<int> list;
    for (int selected : indices) {
        const int root = ForgeCad::patternSourceIndex(extrusions_, selected);
        for (int index = 0; index < extrusions_.size(); ++index)
            if (ForgeCad::patternSourceIndex(extrusions_, index) == root && extrusions_.at(index).modelBodyId
                && !list.contains(index)) list.append(index);
    }
    if (list.isEmpty()) return;
    QHash<quint64, bool> bodyVisible;
    for (int index : list) {
        const quint64 bodyId = extrusions_.at(index).modelBodyId;
        bool visible = true;
        for (const ModelBody &body : modelBodies_)
            if (body.id == bodyId) { visible = body.visible; break; }
        bodyVisible.insert(bodyId, visible);
    }
    recordUndo();
    const QSet<int> removed(list.cbegin(),list.cend());
    QSet<quint64> invalidated;
    // Conservare i consumatori PRIMA di ricollegare la catena allo stadio
    // precedente: dopo la rimappatura la dipendenza eliminata non esiste piu'.
    for(int i=0;i<extrusions_.size();++i)if(!removed.contains(i))
        for(int operand:ForgeCad::bodyOperands(extrusions_.at(i)))
            if(removed.contains(operand))invalidated.insert(extrusions_.at(i).featureId);
    // Rimuove il gruppo in un'unica rimappatura. Fra due rimozioni separate
    // l'aggiornamento degli schizzi associativi potrebbe rigenerare le copie
    // appena tolte, lasciando un derivato orfano quando si elimina la madre.
    const auto previousStage = [&](int index, quint64 bodyId) {
        for (int candidate=index-1; candidate>=0; --candidate)
            if (!removed.contains(candidate) && extrusions_.at(candidate).modelBodyId==bodyId) return candidate;
        return -1;
    };
    for (int index=0; index<extrusions_.size(); ++index) {
        if (removed.contains(index)) continue;
        auto &dependent=extrusions_[index];
        const quint64 bodyId=dependent.modelBodyId;
        if (dependent.operation<0 && dependent.feature==BodyFeature::Pattern && dependent.pattern.featureOnly
            && dependent.patternComponent<=0) {
            if (removed.contains(dependent.secondBody) && extrusions_.at(dependent.secondBody).modelBodyId==bodyId) {
                const int previous=previousStage(dependent.secondBody,bodyId);
                dependent.secondBody=previous>dependent.firstBody?previous:-1;
            }
        } else if (removed.contains(dependent.firstBody) && extrusions_.at(dependent.firstBody).modelBodyId==bodyId)
            dependent.firstBody=previousStage(dependent.firstBody,bodyId);
        for (int &merged:dependent.mergeBodies)
            if (removed.contains(merged) && extrusions_.at(merged).modelBodyId==bodyId) merged=previousStage(merged,bodyId);
    }
    removeBodies(removed, invalidated);
    for (auto it = bodyVisible.cbegin(); it != bodyVisible.cend(); ++it) {
        int tip = -1;
        for (int candidate = extrusions_.size() - 1; candidate >= 0; --candidate)
            if (extrusions_.at(candidate).modelBodyId == it.key() && !extrusions_.at(candidate).suppressed) { tip = candidate; break; }
        for (int candidate = 0; candidate < extrusions_.size(); ++candidate)
            if (extrusions_.at(candidate).modelBodyId == it.key()) extrusions_[candidate].visible = candidate == tip && it.value();
    }
    selection_ = {};
    documentChanged();
}

QString CadViewport::moveFeature(int index, int direction) {
    index = ForgeCad::patternSourceIndex(extrusions_, index);
    QVector<int> features;
    for (int f = 0; f < extrusions_.size(); ++f)
        if ((extrusions_.at(f).modelBodyId || extrusions_.at(f).feature == BodyFeature::DatumPlane) && ForgeCad::patternSourceIndex(extrusions_, f) == f) features.append(f);
    const int from = features.indexOf(index), to = from + (direction < 0 ? -1 : 1);
    if (from < 0 || to < 0 || to >= features.size()) return QStringLiteral("Non ci sono altre feature in quella direzione.");
    return moveFeatureTo(index, features.at(to));
}

QString CadViewport::moveFeatureTo(int index, int target) {
    return moveStoryboardStep(storyboardIndex(false, index), storyboardIndex(false, target));
}

QString CadViewport::reorderFeatureTo(int index, int target, const QVector<StoryStep> &steps) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    // La storia e' una sola sequenza: il bersaglio puo' essere una feature
    // di un altro corpo, conta solo che le dipendenze restino prima.
    if (index < 0 || index >= extrusions_.size() || target < 0 || target >= extrusions_.size()
        || (!extrusions_.at(index).modelBodyId && extrusions_.at(index).feature != BodyFeature::DatumPlane))
        return QStringLiteral("Feature non valida.");
    if (index == target) return {};
    const quint64 bodyId = extrusions_.at(index).modelBodyId;
    int first = -1;
    for (int candidate = 0; candidate < extrusions_.size(); ++candidate)
        if (bodyId && extrusions_.at(candidate).modelBodyId == bodyId) { first = candidate; break; }
    // Un corpo con un solo stadio puo' cambiare posizione rispetto agli
    // altri corpi: restano obbligatori gli stessi controlli di dipendenza.
    // Con piu' stadi il creatore resta ancorato alla propria catena.
    if (bodyId && index == first)
        for (int candidate = first + 1; candidate < extrusions_.size(); ++candidate)
            if (extrusions_.at(candidate).modelBodyId == bodyId)
                return QStringLiteral("La feature che crea il corpo non si sposta: sposta le feature che la seguono.");
    bool bodyVisible = true;
    for (const ModelBody &body : modelBodies_)
        if (body.id == bodyId) { bodyVisible = body.visible; break; }

    QVector<int> order;
    order.reserve(extrusions_.size());
    QVector<int> group;
    for (int old = 0; old < extrusions_.size(); ++old)
        if (ForgeCad::patternSourceIndex(extrusions_, old) == index) group.append(old);
        else order.append(old);
    // `target` e' una feature, non una posizione nel vettore: gli stadi
    // di corpi diversi possono essere intercalati. Salendo si inserisce
    // prima del bersaglio, scendendo dopo, come indica il drag nell'albero.
    int insertion = order.indexOf(target);
    if (insertion < 0) return QStringLiteral("La feature di destinazione non esiste piu'.");
    if (index < target) {
        ++insertion;
        while (insertion < order.size() && ForgeCad::patternSourceIndex(extrusions_, order.at(insertion)) == target) ++insertion;
    }
    for (int part : group) order.insert(insertion++, part);
    QVector<int> map(extrusions_.size(), -1);
    QVector<ExtrusionObject> reordered;
    reordered.reserve(extrusions_.size());
    for (int old : order) {
        map[old] = reordered.size();
        reordered.append(extrusions_.at(old));
    }
    const auto mapped = [&](int old) { return old >= 0 ? map.value(old, -1) : old; };
    ForgeCad::remapFeatureBodies(reordered, mapped);

    for (const ExtrusionObject &feature : reordered)
        if (bodyId && feature.modelBodyId == bodyId) {
            if (feature.featureId != extrusions_.at(first).featureId)
                return QStringLiteral("Spostamento non consentito: \"%1\" verrebbe prima di \"%2\", che crea il suo corpo.")
                    .arg(extrusions_.at(index).name, extrusions_.at(first).name);
            break;
        }
    // Le basi interne del corpo sono implicite nella storyboard: dopo il
    // riordino ogni modificatore prende lo stadio immediatamente precedente.
    int previous = -1;
    for (int current = 0; current < reordered.size(); ++current) {
        ExtrusionObject &feature = reordered[current];
        if (!bodyId || feature.modelBodyId != bodyId) continue;
        if (previous >= 0) {
            if (feature.operation < 0 && feature.feature == BodyFeature::Pattern && feature.pattern.featureOnly
                && feature.patternComponent <= 0) {
                feature.secondBody = previous > feature.firstBody ? previous : -1;
            } else if (feature.operation >= 0 || feature.feature == BodyFeature::Blend || feature.feature == BodyFeature::SheetTrim
                || feature.feature == BodyFeature::SheetExtend || (feature.feature==BodyFeature::SurfaceTools&&(feature.surfaceTool.mode==0||feature.surfaceTool.mode==2||feature.surfaceTool.mode==6||(feature.surfaceTool.mode==4&&!feature.surfaceTool.mappingCopy&&feature.surfaceTool.sources.isEmpty()))) || feature.feature == BodyFeature::Scale
                || (feature.feature == BodyFeature::Transform && !feature.move.copy) || feature.feature == BodyFeature::Pattern
                || feature.feature == BodyFeature::Sew || feature.feature == BodyFeature::DeleteFace
                || feature.feature == BodyFeature::Draft || feature.feature == BodyFeature::Shell || feature.feature == BodyFeature::Thread
                || (feature.feature == BodyFeature::Thicken && feature.offsetFaces.isEmpty())) {
                feature.firstBody = previous;
            } else if (ForgeCad::mergingFeature(feature) && feature.mergeOperation != 0) {
                bool replaced = false;
                for (int &merged : feature.mergeBodies)
                    if (merged >= 0 && reordered.at(merged).modelBodyId == bodyId) { merged = previous; replaced = true; break; }
                if (!replaced) feature.mergeBodies.prepend(previous);
            }
        }
        previous = current;
    }
    QVector<bool> dirty(reordered.size(), false);
    for (int current = 0; current < reordered.size(); ++current) {
        const auto operands = ForgeCad::bodyOperands(reordered.at(current));
        for (int operand : operands)
            if (operand >= current)
                return QStringLiteral("Spostamento non consentito: \"%1\" deve restare dopo una feature da cui dipende.")
                    .arg(reordered.at(current).name);
        const int old = order.at(current);
        if (old != current) {
            dirty[current] = true;
            continue;
        }
        // Anche uno stadio fermo puo' avere una nuova base implicita.
        auto previousOperands = ForgeCad::bodyOperands(extrusions_.at(old));
        for (int &operand : previousOperands) operand = mapped(operand);
        dirty[current] = operands != previousOperands;
    }

    clearPreview();
    recordUndo();
    ForgeCad::placeStorySketches(sketches_, extrusions_, steps);
    extrusions_ = std::move(reordered);
    int tip = -1;
    for (int candidate = extrusions_.size() - 1; candidate >= 0; --candidate)
        if (bodyId && extrusions_.at(candidate).modelBodyId == bodyId && !extrusions_.at(candidate).suppressed) { tip = candidate; break; }
    for (int candidate = 0; candidate < extrusions_.size(); ++candidate)
        if (bodyId && extrusions_.at(candidate).modelBodyId == bodyId) extrusions_[candidate].visible = candidate == tip && bodyVisible;
    ForgeCad::remapSketchSupports(sketches_, mapped);
    if (storyPosition_ >= 0)
        historyPosition_ = ForgeCad::storyFeatureLimit(extrusions_, storyboard(), storyPosition_);
    selection_ = {SceneObjectKind::Extrusion, mapped(index), -1};
    regenerateFrom(0, std::move(dirty), {});
    documentChanged();
    return {};
}

bool CadViewport::canUndo() const { return !documentReadOnly_&&history_.canUndo(); }

bool CadViewport::canRedo() const { return !documentReadOnly_&&history_.canRedo(); }

void CadViewport::undo() {
    if(documentReadOnly_)return;
    ScopedWork work(workCallback_, QStringLiteral("Ripristino dello stato precedente..."));
    DocumentState state = documentState();
    if (history_.undo(state)) {state.version=documentVersion_;state.baseCheckinId=documentBaseCheckinId_;restoreDocument(std::move(state));}
}

void CadViewport::redo() {
    if(documentReadOnly_)return;
    ScopedWork work(workCallback_, QStringLiteral("Ripristino dello stato successivo..."));
    DocumentState state = documentState();
    if (history_.redo(state)) {state.version=documentVersion_;state.baseCheckinId=documentBaseCheckinId_;restoreDocument(std::move(state));}
}

bool CadViewport::isObjectVisible(SceneObjectKind kind, int index) const {
    if (kind == SceneObjectKind::Sketch && index >= 0 && index < sketches_.size())
        return sketches_.at(index).visible;
    if (kind == SceneObjectKind::Extrusion && index >= 0 && index < extrusions_.size())
        return extrusions_.at(index).visible;
    return false;
}

void CadViewport::setObjectVisible(SceneObjectKind kind, int index, bool visible) {
    if(documentReadOnly_)return;
    if (isObjectVisible(kind, index) == visible) return;
    if (kind != SceneObjectKind::Sketch && kind != SceneObjectKind::Extrusion) return;
    if ((kind == SceneObjectKind::Sketch && (index < 0 || index >= sketches_.size()))
        || (kind == SceneObjectKind::Extrusion && (index < 0 || index >= extrusions_.size()))) return;
    recordUndo();
    if (kind == SceneObjectKind::Sketch) sketches_[index].visible = visible;
    else extrusions_[index].visible = visible;
    if (!visible) {
        if (selection_ == SceneSelection{kind, index, -1}) selection_ = {};
        if (hover_ == SceneSelection{kind, index, -1}) hover_ = {};
    }
    documentChanged();
}

void CadViewport::setObjectsVisible(const QVector<SceneSelection> &objects, bool visible) {
    if(documentReadOnly_)return;
    QVector<SceneSelection> changed;
    for (const SceneSelection &object : objects)
        if ((object.kind == SceneObjectKind::Sketch && object.index >= 0 && object.index < sketches_.size())
            || (object.kind == SceneObjectKind::Extrusion && object.index >= 0 && object.index < extrusions_.size()))
            if (isObjectVisible(object.kind, object.index) != visible) changed.append(object);
    if (changed.isEmpty()) return;
    recordUndo();
    for (const SceneSelection &object : changed) {
        if (object.kind == SceneObjectKind::Sketch) sketches_[object.index].visible = visible;
        else extrusions_[object.index].visible = visible;
    }
    if (!visible) {
        if (changed.contains(selection_)) selection_ = {};
        if (changed.contains(hover_)) hover_ = {};
    }
    documentChanged();
}

void CadViewport::showAllObjects() {
    if(documentReadOnly_)return;
    bool anyHidden = false;
    for (const SketchObject &sketch : sketches_) anyHidden = anyHidden || !sketch.visible;
    for (const ExtrusionObject &extrusion : extrusions_) anyHidden = anyHidden || !extrusion.visible;
    if (!anyHidden) return;
    recordUndo();
    for (SketchObject &sketch : sketches_) sketch.visible = true;
    for (ExtrusionObject &extrusion : extrusions_) extrusion.visible = true;
    documentChanged();
}

QString CadViewport::createBoolean(BooleanOperation operation, int firstIndex, const QVector<int> &tools, const QString &name) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    ExtrusionObject result;
    result.name = name;
    result.operation = int(operation);
    result.firstBody = firstIndex;
    result.secondBody = tools.isEmpty() ? -1 : tools.first();
    result.booleanTools = tools.mid(1);
    const auto fail = [&](const QString &error) { return presentBuildFailure(result, -1, error); };
    if (firstIndex < 0 || firstIndex >= extrusions_.size() || tools.isEmpty())
        return fail(QStringLiteral("Scegli il primo oggetto e almeno uno strumento."));
    for (int tool : tools) {
        if (tool < 0 || tool >= extrusions_.size()) return fail(QStringLiteral("Oggetti non validi."));
        if (tool == firstIndex) return fail(QStringLiteral("Il primo oggetto non puo' essere anche uno strumento."));
        if (tools.count(tool) > 1) return fail(QStringLiteral("Uno strumento e' scelto due volte."));
    }
    const ExtrusionObject &first = extrusions_.at(firstIndex);
    result.plane = first.plane;
    for (int tool : tools) {
        const QString invalid = booleanOperandsError(operation, first, extrusions_.at(tool));
        if (!invalid.isEmpty()) return fail(invalid);
    }
    QString previewError;
    if (takePreviewResult(result, -1, &previewError)) {
        if (!previewError.isEmpty()) return previewError;
    } else {
        rebuildBody(result, int(extrusions_.size()));
    }
    if (!ForgeCad::hasGeometry(result)) return result.error;
    recordUndo();
    extrusions_[firstIndex].visible = false;
    for (int tool : tools) extrusions_[tool].visible = false;
    extrusions_.append(result);
    selection_ = {SceneObjectKind::Extrusion, int(extrusions_.size()) - 1, -1};
    hover_ = {};
    documentChanged();
    return {};
}

QVector<int> CadViewport::mergeCandidates(int index) const {
    QSet<quint64> hidden;
    for (const ModelBody &model : modelBodies_)
        if (!model.visible) hidden.insert(model.id);
    QVector<int> candidates;
    for (int body : resultBodiesBefore(index)) {
        const ExtrusionObject &other = extrusions_.at(body);
        if (!other.solid) continue;
        if (other.modelBodyId ? hidden.contains(other.modelBodyId) : !other.visible) continue;
        candidates.append(body);
    }
    return candidates;
}

ExtrusionObject CadViewport::withMergeCandidates(ExtrusionObject definition, int index) const {
    definition.mergeProbe = false;
    if (definition.operation < 0 && definition.feature == BodyFeature::Extrusion && definition.extent == 4)
        definition.booleanTools = ForgeCad::nextExtrusionCandidates(
            index >= 0 && index < extrusions_.size() ? index : historyPosition(), extrusions_);
    const bool automaticCut = std::exchange(definition.mergeCutOnOverlap, false)
        && ForgeCad::mergingFeature(definition) && !definition.extrudeSurface;
    if (automaticCut) definition.mergeAuto = true;
    if (ForgeCad::mergingFeature(definition) && (automaticCut || definition.mergeOperation != 0) && definition.mergeAuto) {
        // Una modifica della sola distanza mantiene i corpi risolti
        // all'inserimento, anche quando il risultato era un corpo separato.
        // Fino al prossimo corpo richiede sempre una nuova ricerca.
        if (!automaticCut && definition.feature == BodyFeature::Extrusion && definition.extent != 4 &&
            definition.mergeOperation == 1 && index >= 0 && index < extrusions_.size()) {
            const auto &existing = extrusions_.at(index);
            auto original = definition;
            original.distance = existing.distance;
            if (definition.distance != existing.distance && existing.mergeAuto && existing.mergeOperation == 1 &&
                unchangedFeature(original,index)) {
                definition.mergeBodies = existing.mergeBodies;
                return definition;
            }
        }
        definition.mergeBodies = mergeCandidates(index);
        // Senza solidi un corpo nuovo resta il normale corpo nuovo.
        definition.mergeCutOnOverlap = automaticCut && !definition.mergeBodies.isEmpty();
        definition.mergeProbe = definition.mergeOperation != 0 || definition.mergeCutOnOverlap;
    }
    return definition;
}

bool CadViewport::unchangedFeature(const ExtrusionObject &definition, int index) const {
    if (index < 0 || index >= extrusions_.size()) return false;
    const ExtrusionObject &existing = extrusions_.at(index);
    if (existing.suppressed || !existing.error.isEmpty() || !ForgeCad::hasGeometry(existing))
        return false;
    // L'operazione automatica si decide solo sulla geometria.
    if (definition.mergeCutOnOverlap) return false;
    // Le vecchie unioni automatiche fino al prossimo corpo potevano salvare
    // il solo prisma: il contatto sul cap veniva scartato e mergeBodies
    // restava vuoto. Se un limite e' ancora candidato alla fusione, la
    // conferma deve riprovare il calcolo invece di perpetuare quella cache.
    // Dopo la fusione il target persistito riabilita il normale riuso.
    if (existing.operation < 0 && existing.feature == BodyFeature::Extrusion && existing.extent == 4
        && existing.mergeOperation == 1 && existing.mergeAuto && existing.mergeBodies.isEmpty()) {
        const QVector<int> candidates = definition.mergeProbe ? definition.mergeBodies : mergeCandidates(index);
        for (int candidate : candidates)
            if (existing.booleanTools.contains(candidate)) return false;
    }
    ExtrusionObject normalized = definition;
    if (normalized.mergeProbe) normalized.mergeBodies = existing.mergeBodies;
    normalized.mergeProbe = false;
    ExtrusionObject reference = existing;
    reference.mergeProbe = false;
    // L'editor chiede tutte le istanze (-1), la madre conserva la prima
    // componente (0): cambia la presentazione, non la funzione.
    if (reference.operation < 0 && reference.feature == BodyFeature::Pattern
        && reference.patternComponent <= 0 && normalized.patternComponent <= 0)
        normalized.patternComponent = reference.patternComponent;
    if (previewKey(normalized, index) == previewKey(reference, index)) return true;
    // Raccordi: gli spigoli scelti di nuovo nella vista hanno punti diversi
    // da quelli salvati anche quando sono gli stessi spigoli; conta lo
    // spigolo (e la faccia) che indicano sulla base.
    if (definition.operation >= 0 || definition.feature != BodyFeature::Blend || existing.feature != BodyFeature::Blend) return false;
    // Tra facce i clic scelgono le regioni da tenere. A parità di facce
    // e raggio, cambiare lobo deve rigenerare anche il rifilo.
    if (definition.chamferSpec.fillet.mode == 3 && !existing.solid) return false;
    normalized.blendEdges.clear();
    reference.blendEdges.clear();
    if (previewKey(normalized, index) != previewKey(reference, index)) return false;
    return sameBlendEdges(definition.blendEdges, existing);
}

bool CadViewport::sameBlendEdges(const QVector<EdgePoint> &edges, const ExtrusionObject &blend) const {
    if (blend.firstBody < 0 || blend.firstBody >= extrusions_.size() || !extrusions_.at(blend.firstBody).forgeBody) return false;
    const ExtrusionObject &base = extrusions_.at(blend.firstBody);
    ForgeCad::Kernel::Box box;
    for (ForgeCad::Kernel::VertexId v : base.forgeBody->vertices()) box.add(base.forgeBody->vertex(v).point);
    const double reach = 1e-3 * std::max(1.0, box.diagonal());
    const bool sameState = blend.blendBaseFeature != 0 && blend.blendBaseFeature == base.featureId;
    std::vector<ForgeCad::Kernel::EdgeId> picked, stored;
    if (!ForgeCad::resolveBlendEdges(*base.forgeBody, edges, reach, picked, ForgeCad::ReferenceState::Same)
        || !ForgeCad::resolveBlendEdges(*base.forgeBody, blend.blendEdges, reach, stored,
                                        sameState ? ForgeCad::ReferenceState::Same : ForgeCad::ReferenceState::Other))
        return false;
    const auto indices = [](const std::vector<ForgeCad::Kernel::EdgeId> &ids) {
        std::set<int> result;
        for (ForgeCad::Kernel::EdgeId id : ids) result.insert(id.index);
        return result;
    };
    return !picked.empty() && indices(picked) == indices(stored);
}

QString CadViewport::booleanOperandsError(BooleanOperation operation, const ExtrusionObject &first, const ExtrusionObject &second) {
    if (first.solid && second.solid) return {};
    if (!first.solid && !second.solid) return QStringLiteral("Serve almeno un solido chiuso: tra due superfici non si fanno booleane.");
    if (operation == BooleanOperation::Union) return QStringLiteral("L'unione richiede due solidi chiusi.");
    if (operation == BooleanOperation::Difference && first.solid)
        return QStringLiteral("Da un solido si puo' sottrarre solo un solido (una superficie non ha volume).");
    return {};
}

// Ogni riga originale ha un solo esito: rimossa (-1) oppure un nodo
// distinto della stessa entità. Verifica prima di muovere il cursore o
// registrare l'Undo, anche per mappe che nessun ponte usa ancora.
static bool validSpatialNodeMaps(const ExtrusionObject &before, const ExtrusionObject &after,
                                 const QHash<int, QVector<int>> &maps) {
    if (maps.isEmpty()) return true;
    if (before.feature != BodyFeature::SpatialSketch || after.feature != BodyFeature::SpatialSketch)
        return false;
    QHash<int, int> previous, current;
    for (const auto &entity : before.spatialSketch.entities)
        previous.insert(entity.id, int(entity.points.size()));
    for (const auto &entity : after.spatialSketch.entities)
        current.insert(entity.id, int(entity.points.size()));
    for (auto it = maps.cbegin(); it != maps.cend(); ++it) {
        if (it->size() != previous.value(it.key(), -1)) return false;
        const int count = current.value(it.key(), 0);
        QSet<int> assigned;
        for (int node : it.value()) {
            if (node == -1) continue;
            if (node < 0 || node >= count || assigned.contains(node)) return false;
            assigned.insert(node);
        }
    }
    return true;
}

QString CadViewport::updateBody(int index, const ExtrusionObject &input,
                                const QHash<int, QVector<int>> &spatialNodeMaps) {
    if (documentReadOnly_) return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    if (index < 0 || index >= extrusions_.size()) return QStringLiteral("Corpo non valido.");
    if (!validSpatialNodeMaps(extrusions_.at(index), input, spatialNodeMaps))
        return QStringLiteral("Corrispondenza dei nodi dello schizzo 3D non valida.");
    ExtrusionObject definition = input;
    const int position = storyboardIndex(false, index);
    if (position >= storyboardPosition()) {
        const auto previous = extrusions_;
        if (rebuildPendingHistoryThrough(position)) {
            applyHistoryPosition();
            QHash<quint64, int> featureIndices;
            for (int current = 0; current < extrusions_.size(); ++current)
                featureIndices.insert(extrusions_.at(current).featureId, current);
            const auto mapped = [&](int old) {
                return old < 0 ? old : (old < previous.size() ? featureIndices.value(previous.at(old).featureId, -1) : -1);
            };
            index = mapped(index);
            if (index < 0) return QStringLiteral("La lavorazione non è più disponibile dopo l'aggiornamento dei suoi riferimenti.");
            QVector<ExtrusionObject> definitions{std::move(definition)};
            ForgeCad::remapFeatureBodies(definitions, mapped);
            definition = std::move(definitions.front());
        }
    }
    materializeHistory(ForgeCad::bodyOperands(definition));
    definition.deferredGeometry = false;
    const auto fail = [&](const QString &error) { return presentBuildFailure(definition, index, error); };
    const QString positionError = sketchPositionError(*this, definition, storyboardIndex(false, index));
    if (!positionError.isEmpty()) return fail(positionError);
    if (definition.operation >= 0) {
        if (definition.firstBody < 0 || definition.secondBody < 0 || definition.firstBody >= index || definition.secondBody >= index)
            return fail(QStringLiteral("Operandi della booleana non validi."));
        for (int tool : QVector<int>{definition.secondBody} + definition.booleanTools) {
            if (tool < 0 || tool >= index || tool == definition.firstBody) return fail(QStringLiteral("Operandi della booleana non validi."));
            const QString invalid = booleanOperandsError(BooleanOperation(definition.operation), extrusions_.at(definition.firstBody), extrusions_.at(tool));
            if (!invalid.isEmpty()) return fail(invalid);
        }
    }
    // Un risultato derivato si modifica attraverso la sua ripetizione madre.
    if (extrusions_.at(index).feature == BodyFeature::Pattern && extrusions_.at(index).patternComponent > 0) {
        const int source = extrusions_.at(index).firstBody;
        if (source < 0 || source >= index) return fail(QStringLiteral("Ripetizione madre non valida."));
        ExtrusionObject changed = extrusions_.at(source);
        changed.pattern = definition.pattern;
        return updateBody(source, changed);
    }
    ExtrusionObject candidate = withMergeCandidates(definition, index);
    if (candidate.feature == BodyFeature::Pattern && candidate.operation < 0)
        candidate.patternComponent = extrusions_.at(index).patternComponent < 0 ? -1 : 0;
    candidate.visible = extrusions_.at(index).visible;
    const bool unchanged = !extrusions_.at(index).deferredGeometry && unchangedFeature(candidate, index);
    if (unchanged) {
        // Nessun valore cambiato: il corpo e quelli che ne dipendono restano come sono.
        const ExtrusionObject &existing = extrusions_.at(index);
        candidate.mergeBodies = existing.mergeBodies;
        candidate.forgeBody = existing.forgeBody;
        candidate.curve = existing.curve;
        candidate.curves = existing.curves;
        candidate.datumValid = existing.datumValid;
        candidate.datumFrame = existing.datumFrame;
        candidate.patternResults = existing.patternResults;
        candidate.notice = existing.notice;
        candidate.solid = existing.solid;
        candidate.display = existing.display;
        candidate.error.clear();
        candidate.buildDiagnostic = {};
    } else {
        QString previewError;
        if (candidate.feature != BodyFeature::Pattern && takePreviewResult(candidate, index, &previewError)) {
            if (!previewError.isEmpty()) return previewError;
        } else {
            QApplication::setOverrideCursor(Qt::WaitCursor);
            rebuildBody(candidate, index);
            QApplication::restoreOverrideCursor();
        }
    }
    candidate.mergeProbe = candidate.mergeCutOnOverlap = false;
    candidate.historyRebuildPending = false;
    if (!ForgeCad::hasGeometry(candidate))
        return candidate.error.isEmpty() ? QStringLiteral("La lavorazione non ha prodotto geometria.")
                                         : ForgeCad::visibleLoftError(candidate.error);
    const quint64 editedId = extrusions_.at(index).featureId;
    recordUndo();
    // Gli operandi che la funzione non usa piu' tornano visibili, quelli nuovi si nascondono.
    const QVector<int> before = ForgeCad::hiddenOperands(extrusions_.at(index), extrusions_), after = ForgeCad::hiddenOperands(candidate, extrusions_);
    for (int body : before)
        if (!after.contains(body) && body >= 0 && body < extrusions_.size()) extrusions_[body].visible = true;
    for (int body : after)
        if (!before.contains(body) && body >= 0 && body < index) extrusions_[body].visible = false;
    // La modifica stacca la feature dal corpo di cui era uno stadio (una
    // sweep o un'estrusione che non si fonde piu', una cucitura con
    // un'altra prima superficie): il corpo logico si riassegna, altrimenti
    // il corpo di prima resterebbe nascosto come stadio intermedio.
    {
        const quint64 before = ForgeCad::inheritedModelBody(extrusions_, extrusions_.at(index));
        if (before != 0 && before != ForgeCad::inheritedModelBody(extrusions_, candidate)) candidate.modelBodyId = 0;
    }
    const bool remapSpatialNodes = candidate.feature == BodyFeature::SpatialSketch && !spatialNodeMaps.isEmpty();
    const auto previousEntities = remapSpatialNodes ? extrusions_.at(index).spatialSketch.entities : QVector<SpatialCurve3D>{};
    extrusions_[index] = candidate;
    if (remapSpatialNodes) {
        const auto fromEditedSketch = [&](const GeometryRef &ref) {
            return ref.point.geometry == ForgeCad::kSpatialCurveReference
                && (ref.featureId ? ref.featureId == editedId : ref.index == index);
        };
        const auto remapNode = [&](GeometryRef &ref, auto, int) {
            if (ref.kind != 10 || ref.element.element < 0 || !fromEditedSketch(ref)) return;
            const auto map = spatialNodeMaps.constFind(ref.point.subshape);
            if (map == spatialNodeMaps.cend()) return;
            ref.index = index;
            ref.element.element = map->value(ref.element.element, ForgeCad::kMissingSpatialNode);
            if (ref.element.element == -1) ref.element.element = ForgeCad::kMissingSpatialNode;
        };
        const auto &updatedEntities = candidate.spatialSketch.entities;
        const auto findEntity = [](const auto &entities, int id) {
            return std::find_if(entities.cbegin(), entities.cend(), [id](const auto &entity) { return entity.id == id; });
        };
        for (auto &sketch : sketches_) ForgeCad::visitSketchGeometryRefs(sketch, remapNode);
        for (auto &body : extrusions_) ForgeCad::visitGeometryRefs(body, [&](GeometryRef &ref, auto family, int slot) {
            remapNode(ref, family, slot);
            if (family != ForgeCad::GeometryRefFamily::SpatialBridgeSources || ref.kind != 9 || !fromEditedSketch(ref))
                return;
            const int id = ref.point.subshape;
            const auto map = spatialNodeMaps.constFind(id);
            if (map == spatialNodeMaps.cend()) return;
            auto &end = body.spatialSketch.entities[slot / 2].bridge->at(slot % 2);
            const auto previous = findEntity(previousEntities, id);
            const auto updated = findEntity(updatedEntities, id);
            if (previous != previousEntities.cend() && updated != updatedEntities.cend())
                ForgeCad::remapSpatialBridgeCurveEnd(end, *previous, *updated, *map);
            else end.piece = std::numeric_limits<int>::max();
            ref.index = index;
        });
    }
    // Una funzione gia' inserita puo' diventare una fusione/sottrazione di
    // un corpo precedente. Aggiornare l'owner da solo lascia i suoi successori
    // sul vecchio stadio, scavalcando la nuova lavorazione nella storyboard.
    // Il rollback nasconde i tip futuri nella scena: quei flag non sono
    // una nuova preferenza Nascondi da salvare durante la normalizzazione.
    if (historyPosition_ >= 0)
        for (auto &feature : extrusions_) for (const auto &model : modelBodies_)
            if (feature.modelBodyId == model.id && feature.featureId == model.tipFeatureId) feature.visible = model.visible;
    ForgeCad::normalizeModelHistory(extrusions_, modelBodies_);
    const auto reconnected = ForgeCad::reconnectMergedHistory(extrusions_, {extrusions_.at(index).modelBodyId});
    if (!unchanged || remapSpatialNodes || !reconnected.isEmpty()) {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        QVector<bool> dirty(extrusions_.size(), false);
        dirty[index] = true;
        for (int changed : reconnected) dirty[changed] = true;
        const int from = reconnected.isEmpty() || reconnected.first() > index ? index + 1 : reconnected.first();
        regenerateFrom(from, std::move(dirty), {});
        QApplication::restoreOverrideCursor();
    } else {
        synchronizePatternResults();
    }
    selection_ = {};
    for (int current = 0; current < extrusions_.size(); ++current)
        if (extrusions_.at(current).featureId == editedId) {
            selection_ = {SceneObjectKind::Extrusion, current, -1};
            break;
        }
    documentChanged();
    return {};
}

QSet<int> CadViewport::withDependentBodies(QSet<int> removed) const {
    for (int index = 0; index < extrusions_.size(); ++index) {
        const ExtrusionObject &body = extrusions_.at(index);
        bool depends = false;
        for (int operand : ForgeCad::bodyOperands(body)) depends = depends || removed.contains(operand);
        if (depends) removed.insert(index);
    }
    return removed;
}

void CadViewport::deleteSelection() {
    if(documentReadOnly_)return;
    if (sketchMode_) {
        if (!selectedConstraints_.isEmpty()) deleteConstraints(selectedConstraints_);
        else deleteSketchElements();
        return;
    }
    // Piu' oggetti scelti con il riquadro (o Maiusc/Ctrl+clic): tutti insieme.
    if (selectedObjects_.size() > 1) {
        deleteObjectsOrFeatures(selectedObjects_);
        return;
    }
    if (selection_.kind == SceneObjectKind::Sketch || selection_.kind == SceneObjectKind::Extrusion)
        deleteObject(selection_.kind, selection_.index);
}

void CadViewport::deleteObjectsOrFeatures(const QVector<SceneSelection> &objects) {
    if(documentReadOnly_)return;
    QVector<int> features;
    bool allFeatures = !objects.isEmpty();
    for (const SceneSelection &object : objects) {
        if (object.kind == SceneObjectKind::Extrusion && object.index >= 0 && object.index < extrusions_.size()
            && extrusions_.at(object.index).modelBodyId != 0)
            features.append(object.index);
        else allFeatures = false;
    }
    if (allFeatures) deleteFeatures(features);
    else deleteObjects(objects);
}

void CadViewport::deleteObject(SceneObjectKind kind, int index) {
    if (kind == SceneObjectKind::Extrusion && index >= 0 && index < extrusions_.size()
        && extrusions_.at(index).modelBodyId != 0) {
        deleteFeature(index);
        return;
    }
    deleteObjects({{kind, index, -1}});
}

void CadViewport::deleteObjects(const QVector<SceneSelection> &objects) {
    if(documentReadOnly_)return;
    QSet<int> sketchSet, chosenBodies;
    QStringList chosenNames;
    for (const SceneSelection &object : objects) {
        if (object.kind == SceneObjectKind::Sketch && object.index >= 0 && object.index < sketches_.size()) {
            if (!sketchSet.contains(object.index)) chosenNames.append(sketches_.at(object.index).name);
            sketchSet.insert(object.index);
        } else if (object.kind == SceneObjectKind::Extrusion && object.index >= 0 && object.index < extrusions_.size()) {
            if (!chosenBodies.contains(object.index)) chosenNames.append(extrusions_.at(object.index).name);
            chosenBodies.insert(object.index);
        }
    }
    if (sketchSet.isEmpty() && chosenBodies.isEmpty()) return;
    QSet<int> bodies = chosenBodies;
    for (int body = 0; body < extrusions_.size(); ++body)
        for (int sketch : ForgeCad::sketchesOf(extrusions_.at(body)))
            if (sketchSet.contains(sketch)) bodies.insert(body);
    bodies = withDependentBodies(bodies);
    QSet<int> dependents = bodies;
    for (int body : chosenBodies) dependents.remove(body);
    if (!dependents.isEmpty()) {
        QList<int> sorted(dependents.begin(), dependents.end());
        std::sort(sorted.begin(), sorted.end());
        QStringList names;
        for (int body : sorted) names.append(QStringLiteral("  \u2022 ") + extrusions_.at(body).name);
        const QString what = chosenNames.size() == 1 ? QStringLiteral("\"%1\"").arg(chosenNames.first())
                                                     : QStringLiteral("%1 oggetti scelti").arg(chosenNames.size());
        const auto answer = QMessageBox::question(this, QStringLiteral("Elimina"),
            QStringLiteral("Da %1 dipendono:\n%2\n\nEliminare anche questi?").arg(what, names.join(QLatin1Char('\n'))),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer != QMessageBox::Yes) return;
    }
    if (sketchMode_ && sketchSet.contains(activeSketch_)) {
        newSketchStoryId_=0; // questa eliminazione esplicita gestisce gia' gli indici
        endSketchMode();
    }
    recordUndo();
    removeBodies(bodies);
    // Gli schizzi dall'ultimo: gli indici di quelli prima non cambiano.
    QList<int> sketchList(sketchSet.begin(), sketchSet.end());
    std::sort(sketchList.begin(), sketchList.end(), std::greater<int>());
    for (int index : sketchList) removeSketchAt(index);
    selection_ = {};
    selectedObjects_.clear();
    hover_ = {};
    documentChanged();
}

void CadViewport::removeSketchAt(int index) {
    if (storyPosition_ >= 0) {
        const int position = storyboardIndex(true, index);
        if (position >= 0 && position < storyPosition_) --storyPosition_;
    }
    sketches_.removeAt(index);
    const auto renumber = [index](int &sketch) {
        if (sketch > index) --sketch;
        else if (sketch == index) sketch = -1;
    };
    for (ExtrusionObject &body : extrusions_) {
        renumber(body.sketchIndex);
        renumber(body.pathSketch);
        for (int &section : body.loftSketches) renumber(section);
        for (int &guide : body.loftGuides) renumber(guide);
        for (SketchPathRef &guide : body.loftGuidePaths) renumber(guide.sketch);
        ForgeCad::visitGeometryRefs(body, [&](GeometryRef &ref, ForgeCad::GeometryRefFamily, int) {
            if (ForgeCad::isSketchRef(ref)) renumber(ref.index);
        });
    }
    if (activeSketch_ == index) activeSketch_ = -1;
    else if (activeSketch_ > index) --activeSketch_;
}

QString CadViewport::createExtrusion(double distance, const QString &name) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    ExtrusionObject extrusion;
    extrusion.distance = distance;
    extrusion.sketchIndex = activeSketch_;
    return createExtrusion(extrusion, name);
}

QString CadViewport::createExtrusion(const ExtrusionObject &definition, const QString &name) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    const int sketch = definition.sketchIndex >= 0 ? definition.sketchIndex : activeSketch_;
    if (sketch < 0 || sketch >= sketches_.size())
        return QStringLiteral("Nessuno schizzo attivo.");
    ExtrusionObject extrusion = withMergeCandidates(definition, int(extrusions_.size()));
    extrusion.operation = -1;
    extrusion.feature = BodyFeature::Extrusion;
    extrusion.name = name;
    extrusion.sketchIndex = sketch;
    const QString positionError = sketchPositionError(*this, extrusion);
    if (!positionError.isEmpty()) return presentBuildFailure(extrusion, -1, positionError);
    extrusion.plane = sketches_.at(sketch).plane;
    const bool reuse = !extrusion.suppressed
        && extrusion.featureId == 0 && !extrusion.cachedGeometry && preview_.valid && preview_.geometry
        && !preview_.definition.suppressed && preview_.definition.featureId == 0
        && takePreviewResult(extrusion, -1, nullptr);
    if (reuse) {
        extrusion.patternResults.clear();
        extrusion.curve.reset();
        extrusion.curves.clear();
        extrusion.curveReferenceKeys.clear();
        extrusion.datumValid = false;
        if (extrusion.extent == 0) extrusion.referenceResolutions.clear();
    } else {
        rebuildBody(extrusion, int(extrusions_.size()));
    }
    extrusion.mergeProbe = extrusion.mergeCutOnOverlap = false;
    if (!ForgeCad::hasGeometry(extrusion)) return extrusion.error;
    recordUndo();
    for (int body : ForgeCad::hiddenOperands(extrusion, extrusions_))
        if (body >= 0 && body < extrusions_.size()) extrusions_[body].visible = false;
    extrusions_.append(extrusion);
    selection_ = {SceneObjectKind::Extrusion, int(extrusions_.size()) - 1, -1};
    documentChanged();
    return {};
}

QString CadViewport::createRevolution(int sketchIndex, int axis, double angle, const QString &name) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    if (sketchIndex < 0 || sketchIndex >= sketches_.size()) return QStringLiteral("Nessuno schizzo scelto.");
    ExtrusionObject revolution;
    revolution.name = name;
    revolution.feature = BodyFeature::Revolution;
    revolution.sketchIndex = sketchIndex;
    const QString positionError = sketchPositionError(*this, revolution);
    if (!positionError.isEmpty()) return presentBuildFailure(revolution, -1, positionError);
    revolution.plane = sketches_.at(sketchIndex).plane;
    revolution.revolveAxis = axis;
    revolution.revolveAngle = angle;
    rebuildBody(revolution, int(extrusions_.size()));
    if (!ForgeCad::hasGeometry(revolution)) return revolution.error;
    recordUndo();
    extrusions_.append(revolution);
    selection_ = {SceneObjectKind::Extrusion, int(extrusions_.size()) - 1, -1};
    documentChanged();
    return {};
}

QString CadViewport::createPrimitive(const PrimitiveParameters &parameters, const QString &name) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    ExtrusionObject primitive;
    primitive.name = name;
    primitive.feature = BodyFeature::Primitive;
    primitive.plane = parameters.plane;
    primitive.primitive = parameters;
    QString previewError;
    if (takePreviewResult(primitive, -1, &previewError)) {
        if (!previewError.isEmpty()) return previewError;
    } else {
        rebuildBody(primitive, int(extrusions_.size()));
    }
    if (!ForgeCad::hasGeometry(primitive)) return primitive.error;
    recordUndo();
    extrusions_.append(primitive);
    selection_ = {SceneObjectKind::Extrusion, int(extrusions_.size()) - 1, -1};
    documentChanged();
    return {};
}

QString CadViewport::createBlend(int baseIndex, const QVector<EdgePoint> &edges, double size, bool chamfer, const QString &name, const ChamferSpec &spec ) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    if (baseIndex < 0 || baseIndex >= extrusions_.size()) return QStringLiteral("Corpo non valido.");
    ExtrusionObject blend;
    blend.name = name;
    blend.feature = BodyFeature::Blend;
    blend.plane = extrusions_.at(baseIndex).plane;
    blend.firstBody = baseIndex;
    blend.blendChamfer = chamfer;
    blend.blendSize = size;
    blend.blendEdges = edges;
    blend.blendBaseFeature = extrusions_.at(baseIndex).featureId;
    blend.chamferSpec = spec;
    // La stessa definizione e' gia' stata costruita dall'anteprima: il
    // B-rep immutabile si promuove direttamente. L'anteprima usa la
    // patch locale; documentChanged prepara la mesh dello stadio visibile.
    QString previewError;
    if (takePreviewResult(blend, -1, &previewError)) {
        if (!previewError.isEmpty()) return previewError;
    } else {
        rebuildBody(blend, int(extrusions_.size()));
        if (!ForgeCad::hasGeometry(blend)) return blend.error;
    }
    recordUndo();
    extrusions_[baseIndex].visible = false;
    extrusions_.append(blend);
    selection_ = {SceneObjectKind::Extrusion, int(extrusions_.size()) - 1, -1};
    hover_ = {};
    documentChanged();
    return {};
}

QString CadViewport::createSheetTrim(int sheet, int tool, int plane, const EdgePoint &keep, const QString &name, int sketch ,
                            bool both , const EdgePoint &toolKeep ) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    ExtrusionObject definition;
    definition.firstBody = sheet;
    definition.secondBody = tool;
    definition.trimPlane = plane;
    definition.sketchIndex = sketch;
    definition.trimKeep = keep;
    definition.trimBoth = both;
    definition.trimToolKeep = toolKeep;
    return createSheetTrim(definition, name);
}

QString CadViewport::createSheetTrim(const ExtrusionObject &definition, const QString &name) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    const QString positionError = sketchPositionError(*this, definition);
    if (!positionError.isEmpty()) return presentBuildFailure(definition, -1, positionError);
    const int sheet = definition.firstBody, tool = definition.secondBody;
    const bool both = definition.trimBoth;
    if (sheet < 0 || sheet >= extrusions_.size() || tool >= extrusions_.size() || tool == sheet)
        return QStringLiteral("Corpo da tagliare o strumento non validi.");
    ExtrusionObject body;
    body.name = name;
    body.feature = BodyFeature::SheetTrim;
    body.plane = extrusions_.at(sheet).plane;
    body.firstBody = sheet;
    body.secondBody = tool;
    body.trimPlane = definition.trimPlane;
    body.sketchIndex = definition.sketchIndex;
    body.trimKeep = definition.trimKeep;
    body.trimBoth = both;
    body.trimKeepAll = definition.trimKeepAll;
    body.trimSharedTool = definition.trimSharedTool;
    body.trimRemove = definition.trimRemove;
    body.trimToolKeep = definition.trimToolKeep;
    body.trimRegions = definition.trimRegions;
    body.booleanTools = definition.booleanTools;
    body.trimProject = definition.trimProject && tool < 0 && definition.sketchIndex >= 0;
    body.projectionMode = body.trimKeepAll && body.trimProject ? 2 : definition.projectionMode;
    body.projectionReverse = definition.projectionReverse;
    if (!ForgeCad::validTrimRemoval(body)) return QStringLiteral("Controlla le parti da eliminare.");
    if (body.trimSharedTool && !ForgeCad::validSharedTrim(body))
        return QStringLiteral("Controlla i corpi, lo strumento e le parti da conservare.");
    QString previewError;
    if (takePreviewResult(body, -1, &previewError)) {
        if (!previewError.isEmpty()) return previewError;
    } else {
        rebuildBody(body, int(extrusions_.size()));
    }
    if (!ForgeCad::hasGeometry(body)) return body.error;
    clearPreview();
    recordUndo();
    for (int index : ForgeCad::hiddenOperands(body))
        if (index >= 0 && index < extrusions_.size()) extrusions_[index].visible = false;
    extrusions_.append(body);
    selection_ = {SceneObjectKind::Extrusion, int(extrusions_.size()) - 1, -1};
    hover_ = {};
    documentChanged();
    return {};
}

QVector<SheetPiece> CadViewport::sheetPieces(int sheet, int tool, int plane, int sketch, QString *error) const {
    ScopedWork work(workCallback_, QStringLiteral("Calcolo delle parti della superficie..."));
    const ForgeCad::Kernel::PrecisionScope precision(calculationAccuracy_);
    if (sheet < 0 || sheet >= extrusions_.size() || tool >= extrusions_.size() || tool == sheet) {
        if (error) *error = QStringLiteral("Superficie o strumento non validi.");
        return {};
    }
    const ExtrusionObject &target = extrusions_.at(sheet);
    const ExtrusionObject *cutter = tool >= 0 ? &extrusions_.at(tool) : nullptr;
    ForgeCad::ForgeBody geometry;
    if (cutter && cutter->forgeBody) geometry = cutter->forgeBody;
    else if (cutter && cutter->feature == BodyFeature::DatumPlane && cutter->datumValid) {
        const SketchFrame &f = cutter->datumFrame;
        const ForgeCad::Kernel::Frame3 frame(
            ForgeCad::Kernel::Vec3(f.origin[0], f.origin[1], f.origin[2]),
            ForgeCad::Kernel::Vec3(f.normal[0], f.normal[1], f.normal[2]),
            ForgeCad::Kernel::Vec3(f.xAxis[0], f.xAxis[1], f.xAxis[2]));
        geometry = ForgeCad::forgeTrimPlaneTool(target.forgeBody, frame, error);
    }
    else if (sketch >= 0 && sketch < sketches_.size())
        geometry = ForgeCad::forgeTrimSketchTool(target.forgeBody, sketches_.at(sketch), error);
    if ((cutter || sketch >= 0) && !geometry) return {};
    return ForgeCad::forgeSheetPieces(target.forgeBody, geometry, plane, error);
}

QString CadViewport::createSheetExtend(int sheet, const QVector<EdgePoint> &edges, double distance, bool linear, const QString &name) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    if (sheet < 0 || sheet >= extrusions_.size()) return QStringLiteral("Superficie non valida.");
    ExtrusionObject body;
    body.name = name;
    body.feature = BodyFeature::SheetExtend;
    body.plane = extrusions_.at(sheet).plane;
    body.firstBody = sheet;
    body.blendEdges = edges;
    body.blendSize = distance;
    body.extendLinear = linear;
    QString previewError;
    if (takePreviewResult(body, -1, &previewError)) {
        if (!previewError.isEmpty()) return previewError;
        if (body.display.vertices.isEmpty() && body.display.edges.isEmpty())
            ForgeCad::tessellateForScene(body, tessellationQuality_, body.display);
    } else {
        rebuildBody(body, int(extrusions_.size()));
    }
    if (!ForgeCad::hasGeometry(body)) return body.error;
    recordUndo();
    extrusions_[sheet].visible = false;
    extrusions_.append(body);
    selection_ = {SceneObjectKind::Extrusion, int(extrusions_.size()) - 1, -1};
    hover_ = {};
    documentChanged();
    return {};
}

QString CadViewport::createScale(int base, double factor, int mode, const EdgePoint &center, const QString &name) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    if (base < 0 || base >= extrusions_.size()) return QStringLiteral("Corpo non valido.");
    ExtrusionObject body;
    body.name = name;
    body.feature = BodyFeature::Scale;
    body.plane = extrusions_.at(base).plane;
    body.firstBody = base;
    body.scaleFactor = factor;
    body.scaleCenterMode = mode;
    body.scaleCenter = center;
    QString previewError;
    if (takePreviewResult(body, -1, &previewError)) {
        if (!previewError.isEmpty()) return previewError;
    } else {
        rebuildBody(body, int(extrusions_.size()));
    }
    if (!ForgeCad::hasGeometry(body)) return body.error;
    recordUndo();
    extrusions_[base].visible = false;
    extrusions_.append(body);
    selection_ = {SceneObjectKind::Extrusion, int(extrusions_.size()) - 1, -1};
    hover_ = {};
    documentChanged();
    return {};
}

QString CadViewport::createBody(ExtrusionObject body, const QVector<int> &hide ) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    const QString positionError = sketchPositionError(*this, body);
    if (!positionError.isEmpty()) return presentBuildFailure(body, -1, positionError);
    body = withMergeCandidates(body, int(extrusions_.size()));
    if (body.feature == BodyFeature::Pattern && body.operation < 0) body.patternComponent = 0;
    QString previewError;
    if (body.feature != BodyFeature::Pattern && takePreviewResult(body, -1, &previewError)) {
        if (!previewError.isEmpty()) return previewError;
    } else {
        rebuildBody(body, int(extrusions_.size()));
    }
    body.mergeProbe = body.mergeCutOnOverlap = false;
    if (!ForgeCad::hasGeometry(body)) return ForgeCad::visibleLoftError(body.error);
    QVector<ForgeCad::ForgeBody> parts;
    if (body.feature==BodyFeature::Draft && body.deleteComponent<0 && body.solid && body.forgeBody
            && body.forgeBody->shells().size()>1) {
        try {
            parts=ForgeCad::draftComponents(body,extrusions_.size(),extrusions_);
        } catch (const std::exception &error) {
            return presentBuildFailure(body,-1,QString::fromUtf8(error.what()));
        }
    }
    recordUndo();
    QVector<int> hidden = hide + ForgeCad::hiddenOperands(body, extrusions_);
    for (int index : hidden)
        if (index >= 0 && index < extrusions_.size()) extrusions_[index].visible = false;
    const int created = extrusions_.size();
    if (parts.isEmpty()) extrusions_.append(body);
    else {
        quint64 next=firstFreeBodyId(extrusions_,modelBodies_);
        const quint64 inherited=extrusions_.at(body.firstBody).modelBodyId;
        for (int i=0;i<parts.size();++i) {
            ExtrusionObject part=body;
            part.forgeBody=parts.at(i);
            part.deleteComponent=i;
            part.cachedGeometry=false;
            part.featureId=0;
            part.modelBodyId=i==0 && inherited ? inherited : next++;
            part.name=QStringLiteral("%1 (%2)").arg(body.name).arg(i+1);
            ForgeCad::assignCreationFeatureId(part,extrusions_);
            ForgeCad::registerFeatureGenealogy(part,extrusions_.size(),sketches_,extrusions_);
            tessellateBody(part,extrusions_.size());
            extrusions_.append(std::move(part));
        }
    }
    synchronizePatternResults();
    selection_ = {SceneObjectKind::Extrusion, created, -1};
    hover_ = {};
    documentChanged();
    return {};
}

// Espone ogni componente come corpo selezionabile. Le dipendenze dei risultati
// derivati puntano alla madre: una sola booleana e nessun ricalcolo per copia.
void CadViewport::synchronizePatternResults() {
    const auto previousStory = storyboard();
    const int previousPosition = storyboardPosition();
    QVector<QPair<bool, quint64>> following;
    if (storyPosition_ >= 0) for (int p = previousPosition; p < previousStory.size(); ++p) {
        const auto &step = previousStory.at(p);
        following.append({step.sketch, step.sketch ? quint64(step.index) : extrusions_.at(step.index).featureId});
    }
    bool existingGroupGrew = false;
    QVector<ExtrusionObject> additions;
    QSet<int> removed;
    quint64 nextBody = 1;
    for (const auto &body : extrusions_) nextBody = qMax(nextBody, body.modelBodyId + 1);
    for (const auto &body : modelBodies_) nextBody = qMax(nextBody, body.id + 1);
    for (int root = 0; root < extrusions_.size(); ++root) {
        const auto source = extrusions_.at(root);
        if (source.historyRebuildPending || source.feature != BodyFeature::Pattern || source.patternComponent > 0
            || (source.patternComponent < 0 && !ForgeCad::hasDerivedPatternResults(root, extrusions_))
            || source.suppressed || !source.error.isEmpty() || source.patternResults.isEmpty()) continue;
        QSet<int> present;
        for (int i = root + 1; i < extrusions_.size(); ++i) {
            const auto &part = extrusions_.at(i);
            if (part.feature != BodyFeature::Pattern || part.patternComponent <= 0 || part.firstBody != root) continue;
            const int slot = part.patternComponent - 1;
            if (slot < source.patternResults.size() && source.patternResults.at(slot)
                && (source.patternComponent < 0 || source.patternResults.at(slot) != source.forgeBody)) { present.insert(slot); continue; }
            bool referenced = false;
            for (int j = i + 1; j < extrusions_.size(); ++j)
                if (ForgeCad::bodyOperands(extrusions_.at(j)).contains(i)) referenced = true;
            for (const auto &sketch : sketches_) {
                if (sketch.datumPlane == i) referenced = true;
                ForgeCad::visitSketchGeometryRefs(sketch, [&](const GeometryRef &ref, ForgeCad::SketchGeometryRefFamily, int) {
                    if (ForgeCad::isBodyRef(ref)
                        && (ref.featureId ? ref.featureId == part.featureId : ref.index == i)) referenced = true;
                });
            }
            // Mantiene un errore esplicito se una lavorazione usa una componente
            // scomparsa; nessun riferimento viene riassegnato a un'altra copia.
            if (!referenced) removed.insert(i);
        }
        for (int component = 0; component < source.patternResults.size(); ++component) {
            if (!source.patternResults.at(component) || (source.patternComponent == 0 && source.patternResults.at(component) == source.forgeBody) || present.contains(component)) continue;
            ExtrusionObject part;
            part.feature = BodyFeature::Pattern;
            part.patternComponent = component + 1;
            part.firstBody = root;
            // Il primo risultato visibile prosegue lo stesso corpo logico;
            // la madre legacy rimane l'operando aggregato dei consumatori.
            const int first = int(std::find_if(source.patternResults.begin(), source.patternResults.end(),
                [](const auto &value) { return bool(value); }) - source.patternResults.begin());
            part.modelBodyId = source.patternComponent < 0 && component == first ? source.modelBodyId : nextBody++;
            part.name = QStringLiteral("%1 — corpo %2").arg(source.name).arg(component + 1);
            part.forgeBody = source.patternResults.at(component);
            part.solid = !part.forgeBody->isSheet();
            tessellateBody(part, extrusions_.size() + additions.size());
            additions.append(std::move(part));
            existingGroupGrew = existingGroupGrew || (insertionSourceSize_ >= 0 && root < insertionSourceSize_);
        }
    }
    extrusions_ += additions;
    if (!removed.isEmpty()) removeBodies(removed);
    // I derivati consumati a valle sono nascosti nella scena, non nelle
    // preferenze del corpo. Ripristinare il tip prima di normalizzare:
    // altrimenti una seconda rigenerazione li nasconde anche nel rollback.
    // Lo stesso vale per tutti i tip futuri nascosti dal cursore: durante
    // una creazione/modifica non cambiano le preferenze del corpo.
    for (auto &feature : extrusions_) if (historyPosition_ >= 0
        || (feature.feature == BodyFeature::Pattern && feature.patternComponent > 0
            && consumedBodies_.contains(feature.modelBodyId)))
        for (const auto &model : modelBodies_)
            if (feature.modelBodyId == model.id && feature.featureId == model.tipFeatureId) feature.visible = model.visible;
    ForgeCad::normalizeModelHistory(extrusions_, modelBodies_);
    // Un unico riordino condiviso rimappa anche riferimenti e appoggi degli
    // schizzi; i derivati non diventano eventi aggiuntivi nella storyboard.
    const auto map = ForgeCad::normalizePatternResultOrder(sketches_, extrusions_);
    if (!map.isEmpty() && selection_.kind == SceneObjectKind::Extrusion)
        selection_.index = map.value(selection_.index, -1);
    // La crescita di un gruppo gia' esistente non e' un'inserzione di nuove
    // operazioni al cursore: documentChanged non deve spostarne la coda.
    if (existingGroupGrew) insertionSourceSize_ = insertionSketchSourceSize_ = -1;
    if (storyPosition_ >= 0) {
        const auto steps = storyboard();
        int boundary = steps.size();
        for (const auto &anchor : following) {
            for (int p = 0; p < steps.size(); ++p) {
                const auto &step = steps.at(p);
                if (step.sketch == anchor.first && (step.sketch ? quint64(step.index) : extrusions_.at(step.index).featureId) == anchor.second) {
                    boundary = p; break;
                }
            }
            if (boundary < steps.size()) break;
        }
        storyPosition_ = boundary >= steps.size() ? -1 : boundary;
        historyPosition_ = -1;
        if (storyPosition_ >= 0)
            historyPosition_ = ForgeCad::storyFeatureLimit(extrusions_, steps, storyPosition_);
    }
    for (int i = 0; i < extrusions_.size(); ++i)
        if (!extrusions_.at(i).historyRebuildPending && extrusions_.at(i).feature == BodyFeature::Pattern && extrusions_.at(i).patternComponent > 0)
            ForgeCad::registerFeatureGenealogy(extrusions_.at(i), i, sketches_, extrusions_);
}

QString CadViewport::createDeleteFaces(ExtrusionObject definition) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    if (definition.firstBody < 0 || definition.firstBody >= extrusions_.size()
        || !extrusions_.at(definition.firstBody).forgeBody)
        return QStringLiteral("Il corpo di partenza non ha geometria.");
    QString error;
    const QVector<ForgeCad::ForgeBody> components = ForgeCad::forgeDeleteFacesSeparated(
        extrusions_.at(definition.firstBody).forgeBody, definition.offsetFaces, &error);
    if (components.isEmpty()) return presentBuildFailure(definition, -1, error);

    recordUndo();
    quint64 nextBodyId = firstFreeBodyId(extrusions_, modelBodies_);
    const quint64 inherited = extrusions_.at(definition.firstBody).modelBodyId;
    const QString commonName = definition.name;
    const int firstNew = extrusions_.size();
    for (int component = 0; component < components.size(); ++component) {
        ExtrusionObject result = definition;
        result.deleteComponent = components.size() > 1 ? component : -1;
        result.forgeBody = components.at(component);
        result.solid = false;
        result.error.clear();
        result.buildDiagnostic = {};
        result.cachedGeometry = false;
        result.featureId = 0;
        result.modelBodyId = component == 0 && inherited ? inherited : nextBodyId++;
        if (components.size() > 1) result.name = QStringLiteral("%1 (%2)").arg(commonName).arg(component + 1);
        tessellateBody(result, extrusions_.size());
        extrusions_.append(std::move(result));
    }
    selection_ = {SceneObjectKind::Extrusion, firstNew, -1};
    hover_ = {};
    documentChanged();
    return {};
}

bool CadViewport::documentReadOnly() const { return documentReadOnly_; }

const ForgeCad::DocumentVersion &CadViewport::documentVersion() const { return documentVersion_; }

const QUuid &CadViewport::documentBaseCheckinId() const { return documentBaseCheckinId_; }

void CadViewport::setDocumentReadOnly(bool readOnly) {
    if(documentReadOnly_==readOnly)return;
    if(readOnly&&sketchMode_)endSketchMode();
    documentReadOnly_=readOnly;update();
}

bool CadViewport::previewDatum(const DatumParameters &parameters, int index, SketchFrame &frame, QString *error,
                               ForgeCad::DatumHandle *handle) const {
    if (!handle && index >= 0 && index < extrusions_.size() && ForgeCad::isDatumBody(extrusions_.at(index))) {
        auto definition = extrusions_.at(index);
        definition.datum = parameters;
        if (unchangedFeature(definition, index)) {
            frame = extrusions_.at(index).datumFrame;
            if (error) error->clear();
            return true;
        }
    }
    return ForgeCad::computeDatum(parameters, index < 0 ? int(extrusions_.size()) : index, sketches_, extrusions_, frame, error, handle);
}

int CadViewport::createDatumSketch(int body, const QString &name) {
    if(documentReadOnly_)return -1;
    if (body < 0 || body >= historyPosition() || body >= extrusions_.size() || !ForgeCad::isDatumBody(extrusions_.at(body)) || !extrusions_.at(body).datumValid) return -1;
    if (sketchMode_) endSketchMode();
    if (edgePicking_) cancelEdgePick();
    SketchObject sketch;
    sketch.name = name;
    sketch.plane = kFacePlane;
    sketch.frame = datumSketchFrame(extrusions_.at(body).datumFrame, nullptr);
    sketch.faceSource = extrusions_.at(body).name;
    sketch.datumPlane = body;
    recordUndo();
    sketches_.append(sketch);
    activeSketch_ = sketches_.size() - 1;
    selection_ = {};
    documentChanged();
    newSketchStoryId_ = sketches_.at(activeSketch_).storyId;
    beginSketchMode(kFacePlane);
    return activeSketch_;
}

QString CadViewport::readImportFile(const QString &path, QVector<ForgeCad::ImportedPart> &parts, QStringList &notes) {
    QString error;
    runWhileResponsive([&] { error = ForgeCad::importCadFile(path, parts, &notes); });
    return error;
}

QStringList CadViewport::importParts(const QVector<ForgeCad::ImportedPart> &parts, const QString &source,
                            const std::function<void(int, int)> &progress ) {
    if(documentReadOnly_)return {QStringLiteral("Documento in sola lettura: eseguire il check-out.")};
    ScopedWork work(workCallback_, QStringLiteral("Preparazione dei corpi importati..."));
    QStringList failures;
    if (parts.isEmpty()) return failures;
    QVector<ExtrusionObject> prepared;
    prepared.reserve(parts.size());
    const int quality = tessellationQuality_;
    const auto featureIds = ForgeCad::allocateFeatureIds(extrusions_, parts.size());
    std::atomic<int> completed{0};
    QTimer reporter;
    if (progress) {
        progress(0, int(parts.size()));
        QObject::connect(&reporter, &QTimer::timeout, this, [&] { progress(completed.load(), int(parts.size())); });
        reporter.start(100);
    }
    runWhileResponsive([&] {
        for (const ForgeCad::ImportedPart &part : parts) {
            ExtrusionObject body;
            body.name = part.name;
            body.feature = BodyFeature::Imported;
            body.featureId = featureIds.at(prepared.size());
            body.importData = part.data;
            body.importSource = source;
            body.forgeBody = part.body;
            body.solid = part.solid;
            if (!body.forgeBody) body.error = QStringLiteral("Il corpo non ha geometria.");
            else {
                // Un secondo inserimento delle stesse parti deve avere
                // nomi propri; la registrazione dei B-rep e' immutabile.
                if(ForgeCad::featureHistoryOf(*body.forgeBody))
                    body.forgeBody=std::make_shared<const ForgeCad::Kernel::Body>(*body.forgeBody);
                ForgeCad::registerImportedHistory(body.forgeBody);
                ForgeCad::registerFeatureGenealogy(body,int(extrusions_.size()+prepared.size()),sketches_,extrusions_);
            }
            ForgeCad::tessellateForScene(body, quality, body.display);
            prepared.append(std::move(body));
            ++completed;
        }
    });
    reporter.stop();
    if (progress) progress(int(parts.size()), int(parts.size()));
    recordUndo();
    // Imposta il colore del corpo logico nello stesso passo di annullamento
    // dell'importazione, senza un aggiornamento della scena per ogni parte.
    const bool colorStep = prepared.size() > 1 &&
        (source.endsWith(QStringLiteral(".step"), Qt::CaseInsensitive) ||
         source.endsWith(QStringLiteral(".stp"), Qt::CaseInsensitive));
    quint64 nextId = 0, paletteIndex = 0;
    QSet<QRgb> used;
    if (colorStep) {
        nextId = firstFreeBodyId(extrusions_, modelBodies_);
        for (const auto &model : std::as_const(modelBodies_))
            if (model.meshColor.isValid()) used.insert(model.meshColor.rgb());
        modelBodies_.reserve(modelBodies_.size() + prepared.size());
    }
    for (ExtrusionObject &body : prepared) {
        if (colorStep) {
            ModelBody model;
            model.id = body.modelBodyId = nextId++;
            model.tipFeatureId = body.featureId;
            do {
                model.meshColor = stepBodyColor(paletteIndex++);
            } while (used.contains(model.meshColor.rgb()) && paletteIndex < 360 * 128 * 64);
            used.insert(model.meshColor.rgb());
            modelBodies_.append(std::move(model));
        }
        if (!body.error.isEmpty()) failures.append(QStringLiteral("%1: %2").arg(body.name, body.error));
        extrusions_.append(std::move(body));
    }
    selection_ = {SceneObjectKind::Extrusion, int(extrusions_.size()) - 1, -1};
    hover_ = {};
    documentChanged();
    fitAll();
    return failures;
}

ForgeCad::MassReport CadViewport::massReport(int index) const {
    ScopedWork work(workCallback_, QStringLiteral("Calcolo delle proprieta' di massa..."));
    ForgeCad::MassReport report;
    if (index < 0 || index >= extrusions_.size() || !ForgeCad::hasGeometry(extrusions_.at(index))) {
        report.error = QStringLiteral("il corpo non ha geometria");
        return report;
    }
    const ExtrusionObject &body = extrusions_.at(index);
    if (ForgeCad::isDatumBody(body)) {
        report.error = QStringLiteral("e' un piano di costruzione");
        return report;
    }
    if (body.curve) return ForgeCad::curveMassProperties(*body.curve);
    return ForgeCad::forgeMassProperties(*body.forgeBody);
}

QPair<int, int> CadViewport::bodyComponents(int index) const {
    if (index < 0 || index >= extrusions_.size() || !ForgeCad::isShapeBody(extrusions_.at(index))) return {0, 0};
    const ForgeCad::ForgeBody &body = extrusions_.at(index).forgeBody;
    const auto found = componentCache_.find(body.get());
    if (found != componentCache_.end() && found->second.first.lock() == body) return found->second.second;
    int solids = 0, sheets = 0;
    ForgeCad::forgeComponentCounts(body, solids, sheets);
    if (componentCache_.size() > 512) componentCache_.clear();
    componentCache_[body.get()] = {body, {solids, sheets}};
    return {solids, sheets};
}

QString CadViewport::renameObject(SceneObjectKind kind, int index, const QString &name) {
    if(documentReadOnly_)return QStringLiteral("Documento in sola lettura: eseguire il check-out.");
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) return QStringLiteral("Il nome non puo' essere vuoto.");
    if (kind == SceneObjectKind::Sketch && index >= 0 && index < sketches_.size()) {
        if (sketches_.at(index).name == trimmed) return {};
        recordUndo();
        sketches_[index].name = trimmed;
    } else if (kind == SceneObjectKind::Extrusion && index >= 0 && index < extrusions_.size()) {
        if (extrusions_.at(index).name == trimmed) return {};
        recordUndo();
        extrusions_[index].name = trimmed;
    } else {
        return QStringLiteral("Oggetto non valido.");
    }
    documentChanged();
    return {};
}

DocumentState CadViewport::documentState(bool normalizeVisibility ) const {
    DocumentState state(documentVersion_, documentBaseCheckinId_);
    state.assemblyDocument = assemblyDocument_;
    state.sketches = sketches_;
    state.extrusions = extrusions_;
    state.modelBodies = modelBodies_;
    state.pendingSketchChanges=deferredSketches_.values();
    state.undoStoryPosition = storyPosition_;
    // La visibilita' del documento conserva la preferenza del corpo;
    // il filtro dei corpi consumati riguarda soltanto la scena corrente.
    if (normalizeVisibility) {
        // Snapshot e undo condividono la storia finché la visibilità è già normalizzata.
        QHash<quint64,const ModelBody *> byId;
        byId.reserve(modelBodies_.size());
        for (const auto &body:modelBodies_) byId.insert(body.id,&body);
        for (int i=0;i<extrusions_.size();++i) {
            const auto &feature=extrusions_.at(i);
            if (const auto *body=byId.value(feature.modelBodyId)) {
                const bool visible=feature.featureId==body->tipFeatureId && body->visible;
                if (visible!=feature.visible) state.extrusions[i].visible=visible;
            }
        }
    }
    state.orientation = camera_.orientation_;
    state.orientationSet = true;
    state.lengthUnit = lengthUnit_;
    state.lengthUnitSet = true;
    state.calculationAccuracy = calculationAccuracy_;
    state.renderAssets = renderAssets_;
    ForgeCad::pruneUnusedSketchReferences(state);
    return state;
}

void CadViewport::selectionChanged() {
    sketchReferenceHoverLabels_.clear(); sketchReferenceHoverSource_ = {};
    pruneActiveSketchReferences(true);
    if (sketchEditSelectionCallback_) sketchEditSelectionCallback_();
    if (constraintPanelCallback_) constraintPanelCallback_();
}

void CadViewport::recordUndo() {
    insertionSourceSize_ = extrusions_.size();
    insertionSketchSourceSize_ = sketches_.size();
    history_.record(documentState());
}

void CadViewport::documentChanged(bool showHistoryBuildFailure) {
    assemblyBatch_.reset(); // Un altro comando invalida la copia in lavorazione.
    if (preview_.key.isEmpty()) clearBuildFeedback();
    else clearPreview();
    sketchReferenceCacheValid_ = false;
    sketchReferenceHoverKey_.clear(); sketchReferenceHoverSource_ = {}; sketchReferenceHoverLabels_.clear();
    const int insertionPosition = storyPosition_;
    const int addedFeatures = insertionSourceSize_ < 0 ? 0 : int(extrusions_.size()) - insertionSourceSize_;
    const int addedSketches = insertionSketchSourceSize_ < 0 ? 0 : int(sketches_.size()) - insertionSketchSourceSize_;
    QSet<quint64> newFeatureIds;
    if (addedFeatures > 0) {
        ForgeCad::normalizeModelHistory(extrusions_, modelBodies_);
        for (int i = insertionSourceSize_; i < extrusions_.size(); ++i) newFeatureIds.insert(extrusions_.at(i).featureId);
    }

    for (ExtrusionObject &feature : extrusions_)
        if (historyPosition_ >= 0 || (consumedBodies_.contains(feature.modelBodyId) && !feature.visible))
            for (const ModelBody &body : modelBodies_)
                if (feature.modelBodyId == body.id && feature.featureId == body.tipFeatureId) feature.visible = body.visible;
    // Creation paths append their results. Insert that entire batch at the
    // rollback cursor, preserving persistent IDs and remapping vector indices.
    bool addedOperation = false;
    if (addedFeatures > 0)
        for (int i = insertionSourceSize_; i < extrusions_.size(); ++i)
            if (ForgeCad::patternSourceIndex(extrusions_, i) == i) addedOperation = true;
    if (historyPosition_ >= 0 && insertionSourceSize_ >= 0 && addedOperation) {
        const int start = qMin(historyPosition_, insertionSourceSize_);
        const int added = extrusions_.size() - insertionSourceSize_;
        ForgeCad::normalizeModelHistory(extrusions_, modelBodies_);
        QVector<int> order;
        for (int i = 0; i < start; ++i) order.append(i);
        for (int i = insertionSourceSize_; i < extrusions_.size(); ++i) order.append(i);
        for (int i = start; i < insertionSourceSize_; ++i) order.append(i);
        QVector<int> map(extrusions_.size(), -1);
        QVector<ExtrusionObject> reordered;
        for (int old : order) { map[old] = reordered.size(); reordered.append(extrusions_.at(old)); }
        const auto mapped = [&](int old) { return old >= 0 ? map.value(old, -1) : old; };
        ForgeCad::remapFeatureBodies(reordered, mapped);
        QSet<quint64> changedBodies;
        for (int i = start; i < start + added; ++i) changedBodies.insert(reordered.at(i).modelBodyId);
        for (quint64 bodyId : changedBodies) {
            if (!bodyId) continue;
            int previous = -1;
            for (int current = 0; current < reordered.size(); ++current) {
                ExtrusionObject &feature = reordered[current];
                if (feature.modelBodyId != bodyId) continue;
                if (previous >= 0) {
                    if (feature.operation < 0 && feature.feature == BodyFeature::Pattern && feature.pattern.featureOnly
                        && feature.patternComponent <= 0) {
                        feature.secondBody = previous > feature.firstBody ? previous : -1;
                    } else if (feature.operation >= 0 || feature.feature == BodyFeature::Blend || feature.feature == BodyFeature::SheetTrim
                        || feature.feature == BodyFeature::SheetExtend || (feature.feature==BodyFeature::SurfaceTools&&(feature.surfaceTool.mode==0||feature.surfaceTool.mode==2||feature.surfaceTool.mode==6||(feature.surfaceTool.mode==4&&!feature.surfaceTool.mappingCopy&&feature.surfaceTool.sources.isEmpty()))) || feature.feature == BodyFeature::Scale
                        || (feature.feature == BodyFeature::Transform && !feature.move.copy) || feature.feature == BodyFeature::Pattern
                        || feature.feature == BodyFeature::Sew || feature.feature == BodyFeature::DeleteFace
                        || feature.feature == BodyFeature::Draft || feature.feature == BodyFeature::Shell || feature.feature == BodyFeature::Thread
                        || (feature.feature == BodyFeature::Thicken && feature.offsetFaces.isEmpty())) {
                        feature.firstBody = previous;
                    } else if (ForgeCad::mergingFeature(feature) && feature.mergeOperation != 0) {
                        bool replaced = false;
                        for (int &merged : feature.mergeBodies)
                            if (merged >= 0 && reordered.at(merged).modelBodyId == bodyId) { merged = previous; replaced = true; break; }
                        if (!replaced) feature.mergeBodies.prepend(previous);
                    }
                }
                previous = current;
            }
        }
        ForgeCad::remapSketchSupports(sketches_, mapped);
        if (selection_.kind == SceneObjectKind::Extrusion) selection_.index = mapped(selection_.index);
        extrusions_ = std::move(reordered);
        historyPosition_ = start + added;
        QVector<bool> dirty(extrusions_.size(), false);
        for (int index = start; index < extrusions_.size(); ++index) {
            const auto &feature = extrusions_.at(index);
            if (index < start + added || (feature.modelBodyId && changedBodies.contains(feature.modelBodyId)))
                dirty[index] = true;
        }
        const auto affected = ForgeCad::historyDependents(sketches_, extrusions_, dirty, {});
        for (int index = historyPosition_; index < extrusions_.size(); ++index)
            if (affected.features.at(index)) deferHistoryFeature(extrusions_[index]);
        for (int sketch : affected.sketches) sketches_[sketch].historyRebuildPending = true;
    }
    insertionSourceSize_ = -1;
    const auto outputMap = ForgeCad::normalizePatternResultOrder(sketches_, extrusions_);
    if (!outputMap.isEmpty() && selection_.kind == SceneObjectKind::Extrusion)
        selection_.index = outputMap.value(selection_.index, -1);
    if (historyPosition_ > extrusions_.size()) historyPosition_ = extrusions_.size();
    ForgeCad::normalizeModelHistory(extrusions_, modelBodies_);
    ForgeCad::normalizeSketchHistory(sketches_, extrusions_);
    if (addedFeatures > 0 || addedSketches > 0) {
        auto steps = storyboard();
        QVector<StoryStep> old, added;
        for (const auto &step : steps) {
            const bool fresh = step.sketch ? addedSketches > 0 && step.index >= insertionSketchSourceSize_
                                           : newFeatureIds.contains(extrusions_.at(step.index).featureId);
            (fresh ? added : old).append(step);
        }
        int at = insertionPosition < 0 ? int(old.size()) : qBound(0, insertionPosition, int(old.size()));
        for (const auto &step : added) old.insert(at++, step);
        ForgeCad::placeStorySketches(sketches_, extrusions_, old);
        if (insertionPosition >= 0) {
            storyPosition_ = at;
            historyPosition_ = ForgeCad::storyFeatureLimit(extrusions_, old, at);
        }
    }
    insertionSketchSourceSize_ = -1;
    const auto currentStory = storyboard();
    if (storyPosition_ >= currentStory.size()) storyPosition_ = historyPosition_ = -1;
    else if (storyPosition_ >= 0) {
        // Anche eliminazioni e riordini possono cambiare quanti corpi
        // precedono il cursore: il prefisso geometrico deriva dalla storia.
        historyPosition_ = ForgeCad::storyFeatureLimit(extrusions_, currentStory, storyPosition_);
    }
    rebuildPendingHistory();
    applyHistoryPosition();
    if (sketchMode_ && activeSketch_>=0 && activeSketch_<sketches_.size())
        for (const auto &feature : extrusions_)
            if (newFeatureIds.contains(feature.featureId) && ForgeCad::isShapeBody(feature)
                && ForgeCad::sketchesOf(feature).contains(activeSketch_))
                sketchSessionFeatures_.insert(feature.featureId);
    refreshSketchContext();
    ensureVisibleBodyDisplays();
    notifyDocumentChange(DocumentChange::General, showHistoryBuildFailure);
}

void CadViewport::notifyDocumentChange(DocumentChange change, bool showHistoryBuildFailure) {
    sceneBoundsDirty_ = true;
    raySelectionCache_.clear();
    projectedEdges_.clear();
    if (sectionRefresh_) sectionRefresh_();
    analysisDirty_ = true;
    if (constraintPanelCallback_) constraintPanelCallback_();
    selectedFace_ = {};  // la geometria (e la numerazione delle facce) puo' essere cambiata
    selectedObjects_.clear();  // gli indici possono essere cambiati
    clearFeatureHighlights();
    // Riporta il primo errore della rigenerazione nel prefisso attivo:
    // una lavorazione indipendente riuscita più avanti non lo nasconde.
    if (std::exchange(historyBuildFeedbackPending_, false) && showHistoryBuildFailure) {
        for (int index = 0; index < historyPosition(); ++index) {
            const auto &feature = extrusions_.at(index);
            if (feature.suppressed || feature.historyRebuildPending || feature.error.isEmpty()) continue;
            presentBuildFailure(feature, index, feature.error, feature.buildDiagnostic);
            buildDiagnosticFromHistory_ = true;
            break;
        }
    }
    if (!geometryOnly_) {
        reportDisplayIssues();
        warmPickCaches();
    }
    if (documentChangedCallback_) documentChangedCallback_(change);
    update();
}

void CadViewport::regenerateDependents(int sketchIndex) {
    if (sketchIndex < 0 || sketchIndex >= sketches_.size()) return;
    regenerateFrom(0, QVector<bool>(extrusions_.size(), false), {sketchIndex});
}

// Calcolo condiviso fra la storia interattiva e le copie private dei worker.
static QString solveHistoryReferences(int index,QVector<SketchObject> &sketches_,
                                      const QVector<ExtrusionObject> &extrusions_,
                                      int tessellationQuality_,bool &remap) {
    SketchObject work = sketches_.at(index);
    bool touched = std::any_of(work.linkedReferences.cbegin(), work.linkedReferences.cend(),
                               [](const auto &link) { return bool(link); });
    if (touched) ForgeCad::refreshLinkedSketchReferences(work, sketches_, extrusions_);
    for (auto &constraint : work.geometricConstraints) {
        if (constraint.type != ConstraintType::Pierce || !constraint.pierce) continue;
        touched = true;
        GeometryRef ref = constraint.pierce->surface;
        int owner=ref.index;
        if (ref.featureId) {
            owner=-1;
            for (int i=0;i<extrusions_.size();++i)
                if (extrusions_.at(i).featureId==ref.featureId) { owner=i; break; }
        }
        if (owner>=extrusions_.size()) owner=-1;
        if (owner < 0 || (ref.kind == 9 ? !extrusions_.at(owner).curve : !extrusions_.at(owner).forgeBody)) {
            auto data = std::make_shared<SketchPierceData>(*constraint.pierce);
            data->segments.clear();
            data->curves.clear();
            data->error = QStringLiteral("La superficie del vincolo Pierce non e' disponibile.");
            constraint.pierce = std::move(data);
            continue;
        }
        ref.index = owner;
        if (ref.kind == 9) ForgeCad::refreshCurvePierce(work, constraint, ref, sketches_, extrusions_);
        else ForgeCad::refreshSurfacePierce(work, constraint, *extrusions_.at(owner).forgeBody, ref, extrusions_.at(owner).name);
    }
    if (!touched && work.divisions.isEmpty() && work.supportGroups.isEmpty()) return {};
    const auto solved = ForgeCad::solveSketch(work);
    if (!solved.ok) {
        if (!work.linkedReferences.isEmpty() && work.referenceError.isEmpty()) work.referenceError = solved.error;
    }
    // Il solver puo' sostituire curve o spostarne i controlli esatti.
    for (auto &curve : work.curves) ForgeCad::recalculateCurve(curve, tessellationQuality_);
    const SketchObject before = sketches_.at(index);
    sketches_[index] = std::move(work);
    // Al caricamento la cache delle proiezioni procedurali viene ricreata qui.
    // Un percorso prima della ricostruzione può contenere solo una parte del profilo.
    remap=solved.ok && sketches_.at(index).referenceError.isEmpty()
        && std::none_of(before.curves.cbegin(), before.curves.cend(), [](const CurveObject &curve) {
            return !curve.construction && curve.tool == DrawingTool::Converted && curve.degree == 0 && !curve.referenceCurve;
        });
    return solved.ok ? QString{} : solved.error;
}

void CadViewport::refreshHistorySketchReferences(int index) {
    const auto before=sketches_.at(index);
    bool remap=false;
    const auto error=solveHistoryReferences(index,sketches_,extrusions_,tessellationQuality_,remap);
    if (!error.isEmpty()) showStatus(error);
    if (remap) remapSketchReferences(index, {}, {}, {}, &before);
    analysisDirty_ = true;
}

// Recuperare una geometria valida non invalida i risultati a valle. Chiude
// il grafo a ritroso fino ai primi B-rep residenti, poi usa l'ordine di storia.
void CadViewport::materializeHistory(const QVector<int> &features, const QSet<int> &sketches) {
    if (features.isEmpty() && sketches.isEmpty()) return;
    QVector<int> queue = features;
    QSet<int> visitedSketches;
    const auto includeSketch = [&](int index) {
        if (index < 0 || index >= sketches_.size() || visitedSketches.contains(index)) return;
        visitedSketches.insert(index);
        const auto &sketch = sketches_.at(index);
        queue.append(sketch.datumPlane);
        ForgeCad::visitSketchGeometryRefs(sketch, [&](const GeometryRef &ref, ForgeCad::SketchGeometryRefFamily, int) {
            if (ForgeCad::isBodyRef(ref)) queue.append(ForgeCad::sketchReferenceSourceIndex(ref, sketches_, extrusions_));
        });
    };
    for (int index : sketches) includeSketch(index);
    QSet<int> needed;
    QHash<int, ExtrusionObject> patternRoots;
    while (!queue.isEmpty()) {
        const int index = queue.takeLast();
        if (index < 0 || index >= extrusions_.size() || needed.contains(index)) continue;
        const auto &f = extrusions_.at(index);
        if (f.historyRebuildPending) continue;
        if (!f.deferredGeometry && !patternRoots.contains(index)) {
            // La B-rep distesa può essere già residente mentre il piano
            // nascosto, necessario per la mappa inversa, è ancora differito.
            if (f.feature == BodyFeature::SurfaceTools && f.surfaceTool.mode == 3
                && f.surfaceTool.mappingQuilt && f.surfaceTool.targets.size() == 2) {
                const auto &plane = f.surfaceTool.targets.at(1);
                if (plane.kind == 8) {
                    const int support = ForgeCad::sketchReferenceSourceIndex(plane, sketches_, extrusions_);
                    if (support >= 0 && support < index && extrusions_.at(support).deferredGeometry)
                        queue.append(support);
                }
            }
            continue;
        }
        // La madre può essere un risultato esatto residente anche se una
        // singola copia è stata consumata a valle. Le copie usano la tabella
        // prodotta dalla madre, assente nella cache dei soli risultati.
        if (f.feature == BodyFeature::Pattern && f.patternComponent > 0 && f.firstBody >= 0 && f.firstBody < index) {
            const auto &root = extrusions_.at(f.firstBody);
            if (root.forgeBody && root.patternResults.isEmpty() && !root.historyRebuildPending)
                patternRoots.insert(f.firstBody, root);
        }
        needed.insert(index);
        queue += ForgeCad::bodyOperands(f);
        for (int sketch : ForgeCad::sketchesOf(f)) includeSketch(sketch);
    }
    if (needed.isEmpty()) return;
    auto indices = needed.values();
    std::sort(indices.begin(), indices.end());
    rebuildParallel(indices);
    // Il calcolo delle copie non deve sostituire la B-rep salvata della madre.
    for (auto it = patternRoots.begin(); it != patternRoots.end(); ++it) {
        auto &root = extrusions_[it.key()];
        auto parts = std::move(root.patternResults);
        if (root.patternComponent == 0 && root.forgeBody)
            for (auto &part : parts) if (part == root.forgeBody) part = it.value().forgeBody;
        root = std::move(it.value());
        root.patternResults = std::move(parts);
    }
}

void CadViewport::rebuildPendingHistory(bool throughEnd) {
    rebuildPendingHistoryThrough(throughEnd ? std::numeric_limits<int>::max() : storyPosition_);
}

bool CadViewport::rebuildPendingHistoryThrough(int position) {
    const auto steps = storyboard();
    const int featureLimit = ForgeCad::storyFeatureLimit(extrusions_, steps, position);
    for (int index = 0; index < featureLimit; ++index)
        if (extrusions_.at(index).historyRebuildPending) {
            regenerateFrom(0, {}, {}, false, {}, position);
            return true;
        }
    const int storyLimit = position < 0 ? int(steps.size()) : qMin(position, int(steps.size()));
    for (int step = 0; step < storyLimit; ++step) {
        const auto &item = steps.at(step);
        if (item.sketch && sketches_.at(item.index).historyRebuildPending) {
            regenerateFrom(0, {}, {}, false, {}, position);
            return true;
        }
    }
    return false;
}

void CadViewport::regenerateFrom(int from, QVector<bool> dirty, QSet<int> dirtySketches, bool all,
                                 const std::function<void(int, int, const QString &)> &progress, int throughPosition) {
    dirty.resize(extrusions_.size());
    QVector<bool> changed = dirty;
    for (int index = 0; index < extrusions_.size(); ++index)
        changed[index] = all || changed.at(index) || extrusions_.at(index).historyRebuildPending;

    const auto supportOwner = [&](int index) {
        const auto &sketch = sketches_.at(index);
        return sketch.support ? ForgeCad::sketchReferenceSourceIndex(*sketch.support, sketches_, extrusions_)
                              : sketch.datumPlane;
    };
    for (int index = 0; index < sketches_.size(); ++index) {
        const auto &sketch = sketches_.at(index);
        if (all || sketch.historyRebuildPending || (sketch.support && supportOwner(index) < 0))
            dirtySketches.insert(index);
        ForgeCad::visitSketchGeometryRefs(sketch, [&](const GeometryRef &ref, ForgeCad::SketchGeometryRefFamily, int) {
            if ((ForgeCad::isBodyRef(ref) || ForgeCad::isSketchRef(ref))
                && ForgeCad::sketchReferenceSourceIndex(ref, sketches_, extrusions_) < 0)
                dirtySketches.insert(index);
        });
    }
    const auto affected = ForgeCad::historyDependents(sketches_, extrusions_, changed, dirtySketches);
    const auto steps = storyboard();
    const int position = throughPosition < 0 ? storyPosition_ : throughPosition;
    const int featureLimit = ForgeCad::storyFeatureLimit(extrusions_, steps, position);
    const int storyLimit = position < 0 ? int(steps.size()) : qMin(position, int(steps.size()));

    for (int index = 0; index < extrusions_.size(); ++index) {
        if (!affected.features.at(index) || (index < from && dirty.at(index))) continue;
        if (index < featureLimit) {
            extrusions_[index].historyRebuildPending = true;
            extrusions_[index].deferredGeometry = false;
        }
        else deferHistoryFeature(extrusions_[index]);
    }
    for (int sketch : affected.sketches) sketches_[sketch].historyRebuildPending = true;
    if (!all) {
        QVector<int> operands;
        QSet<int> supports;
        for (int i = 0; i < featureLimit; ++i)
            if (extrusions_.at(i).historyRebuildPending) operands += ForgeCad::bodyOperands(extrusions_.at(i));
        for (int step = 0; step < storyLimit; ++step) {
            const auto &item = steps.at(step);
            if (item.sketch && affected.sketches.contains(item.index)) supports.insert(item.index);
        }
        materializeHistory(operands, supports);
    }

    int completed = 0;
    const int total = qMax(1, featureLimit);
    const auto advanced = [&](int count, const QString &name) {
        completed += count;
        if (progress) progress(completed, total, name);
    };
    QVector<int> pending;
    const auto flush = [&] {
        rebuildParallel(pending, progress ? advanced : std::function<void(int, const QString &)>());
        pending.clear();
    };
    const auto refreshSketch = [&](int index) {
        if (!sketches_.at(index).historyRebuildPending) return;
        flush();
        const int owner = supportOwner(index);
        if (owner >= 0) {
            followDatum(owner, index);
        } else if (const auto &ref = sketches_.at(index).support) {
            auto &sketch = sketches_[index];
            sketch.supportError = QStringLiteral("Faccia F%1 di %2 [ID %3]: la lavorazione di appoggio e' stata eliminata.")
                .arg(ref->point.subshape).arg(sketch.faceSource).arg(ref->featureId);
        }
        refreshHistorySketchReferences(index);
        sketches_[index].historyRebuildPending = false;
    };

    int step = 0;
    for (int index = 0; index < featureLimit; ++index) {
        while (ForgeCad::patternSourceIndex(extrusions_, index) == index && step < storyLimit
               && (steps.at(step).sketch || steps.at(step).index <= index)) {
            const auto item = steps.at(step++);
            if (item.sketch) refreshSketch(item.index);
            else if (item.index == index) break;
        }
        if (!extrusions_.at(index).historyRebuildPending) continue;
        if (!all) extrusions_[index].cachedGeometry = false;
        const auto &body = extrusions_.at(index);
        if (body.operation < 0 && body.feature == BodyFeature::Extrusion && body.extent == 4) {
            flush();
            const auto candidates = ForgeCad::nextExtrusionCandidates(index, extrusions_);
            if (extrusions_.at(index).booleanTools != candidates) extrusions_[index].cachedGeometry = false;
            extrusions_[index].booleanTools = candidates;
        }
        pending.append(index);
    }
    while (step < storyLimit) {
        const auto item = steps.at(step++);
        if (item.sketch) refreshSketch(item.index);
    }
    flush();
    synchronizePatternResults();
}

void CadViewport::rebuildParallel(const QVector<int> &indices,
                         const std::function<void(int, const QString &)> &advanced ) {
    if (indices.isEmpty()) return;
    historyBuildFeedbackPending_ = true;
    const QString &first = extrusions_.at(indices.first()).name;
    const QString &last = extrusions_.at(indices.last()).name;
    DeferredWork work(this, indices.size() > 1
        ? QStringLiteral("Rigenerazione di %1 lavorazioni (%2 → %3)…").arg(indices.size()).arg(first, last)
        : QStringLiteral("Rigenerazione di %1…").arg(first));
    if (indices.size() <= 1) {
        for (int index : indices) {
            auto result=extrusions_.at(index);
            const auto sketches=sketches_;
            const auto bodies=extrusions_;
            const bool eager=!geometryOnly_ && qEnvironmentVariableIntValue("FORGECAD_EAGER_MESH")==1;
            runWhileResponsive([&] { ForgeCad::buildBody(result,index,sketches,bodies,tessellationQuality_,eager); });
            result.historyRebuildPending = false;
            extrusions_[index]=std::move(result);
            if (advanced) advanced(1, extrusions_.at(index).name);
        }
        return;
    }
    QHash<int, int> level;
    int levels = 0;
    for (int index : indices) {
        int l = 0;
        const auto &feature = extrusions_.at(index);
        for (int operand : ForgeCad::bodyOperands(feature))
            if (level.contains(operand)) l = qMax(l, level.value(operand) + 1);
        if (feature.suppressed)
            for (int previous = index - 1; previous >= 0; --previous)
                if (extrusions_.at(previous).modelBodyId == feature.modelBodyId) {
                    l = qMax(l, level.value(previous, -1) + 1);
                    break;
                }
        level.insert(index, l);
        levels = qMax(levels, l + 1);
    }
    // Copia di lavoro: i thread scrivono qui (separata qui, prima dei
    // thread), la vista intanto disegna i corpi di prima; alla fine i corpi
    // rifatti tornano nel documento.
    QVector<ExtrusionObject> next = extrusions_;
    ExtrusionObject *bodies = next.data();
    const QVector<SketchObject> sketches = sketches_;
    const QVector<ExtrusionObject> &all = next;
    const int quality = tessellationQuality_;
    const bool eager=qEnvironmentVariableIntValue("FORGECAD_EAGER_MESH")==1;
    QVector<bool> requested(extrusions_.size(),false);
    for (int index : indices)
        requested[index] = index < historyPosition() && extrusions_.at(index).visible
            && extrusions_.at(index).feature != BodyFeature::Pattern;
    const auto cores=ForgeCad::Kernel::threadCount(0);
    ForgeCad::Kernel::detail::AssemblyGaps gaps;
    for (int l = 0; l < levels; ++l) {
        std::vector<int> batch;
        for (int index : indices)
            if (level.value(index) == l) batch.push_back(index);
        const std::size_t wave = advanced ? std::max<std::size_t>(1, ForgeCad::Kernel::threadCount(0)) : batch.size();
        for (std::size_t offset = 0; offset < batch.size(); offset += wave) {
            const std::size_t count = std::min(wave, batch.size() - offset);
            runWhileResponsive([&] {
                // Un piano di riferimento non deve occupare un livello
                // parallelo e serializzare la booleana dell'unico solido.
                const auto modelJobs = std::count_if(batch.begin() + offset, batch.begin() + offset + count,
                    [&](int i) { return all.at(i).feature != BodyFeature::DatumPlane; });
                ForgeCad::Kernel::parallelFor(count, modelJobs == 1 ? 1u : cores, [&](std::size_t k) {
                    const int index = batch[offset + k];
                    const unsigned quota = count < cores ? cores / unsigned(count) : 1u;
                    ForgeCad::Kernel::detail::RebuildScope workers(gaps, quota);
                    // Nei gruppi grandi la mesh gia' richiesta usa lo stesso
                    // worker della geometria: nessuna barriera globale B-rep/mesh.
                    // Le ripetizioni aspettano la coda che prepara anche le basi.
                    const bool display=!geometryOnly_ && (eager || (count>=cores && requested.at(index) &&
                        ForgeCad::instanceSource(bodies[index],index,all)<0));
                    ForgeCad::buildBody(bodies[index], index, sketches, all, quality, display);
                });
            });
            if (advanced) advanced(int(count), next.at(batch[offset + count - 1]).name);
        }
    }
    for (int index : indices) {
        next[index].historyRebuildPending = false;
        extrusions_[index] = std::move(next[index]);
    }
}

static SketchFrame alignedDatumFrame(const SketchFrame &datum,const SketchFrame *previous);
static void followSupport(int index,int sketchIndex,QVector<SketchObject> &sketches_,
                          const QVector<ExtrusionObject> &extrusions_) {
    if (index < 0 || index >= extrusions_.size()) return;
    auto &sketch = sketches_[sketchIndex];
    if (sketch.plane != kFacePlane) return;

    SketchFrame plane;
    QString error;
    const auto &feature = extrusions_.at(index);
    const bool datum = sketch.support ? sketch.support->kind == 8 : sketch.datumPlane == index;
    if (datum) {
        if (!feature.datumValid || !feature.error.isEmpty()) error = QStringLiteral("Piano di costruzione non valido.");
        else plane = feature.datumFrame;
    } else if (sketch.support) {
        ForgeCad::ResolvedRef resolved;
        if (!ForgeCad::resolveSketchSupport(*sketch.support, extrusions_.size(), sketches_, extrusions_, resolved, &error, &sketch.frame) || !resolved.hasPlane)
            error = error.isEmpty() ? QStringLiteral("La faccia di appoggio non e' piu' un piano risolvibile.") : error;
        else plane = ForgeCad::faceSketchFrame(resolved.point, resolved.direction, ForgeCad::Kernel::Vec3(0,0,1));
    }
    if (!error.isEmpty() && sketch.support)
        error = QStringLiteral("Faccia F%1 di %2 [ID %3]: %4").arg(sketch.support->point.subshape)
            .arg(sketch.faceSource).arg(sketch.support->featureId).arg(error);
    sketch.supportError = error;
    if (error.isEmpty()) sketch.frame = alignedDatumFrame(plane, &sketch.frame);
}

void CadViewport::followDatum(int index,int sketchIndex) {
    followSupport(index,sketchIndex,sketches_,extrusions_);
}

SketchFrame CadViewport::datumSketchFrame(const SketchFrame &datum, const SketchFrame *previous) {
    return alignedDatumFrame(datum,previous);
}

static SketchFrame alignedDatumFrame(const SketchFrame &datum, const SketchFrame *previous) {
    SketchFrame frame;
    double n[3], c[3];
    for (int k = 0; k < 3; ++k) n[k] = datum.normal[k], c[k] = datum.origin[k];
    const auto dot3 = [](const double *a, const double *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    double x[3] = {datum.xAxis[0], datum.xAxis[1], datum.xAxis[2]};
    double o[3] = {0.0, 0.0, 0.0};
    if (previous) {
        const double along = dot3(previous->xAxis, n);
        double projected[3], length = 0.0;
        for (int k = 0; k < 3; ++k) projected[k] = previous->xAxis[k] - along * n[k], length += projected[k] * projected[k];
        length = std::sqrt(length);
        if (length > 1e-3)
            for (int k = 0; k < 3; ++k) x[k] = projected[k] / length;
        for (int k = 0; k < 3; ++k) o[k] = previous->origin[k];
    }
    // Origine: il punto di partenza (origine precedente o del modello) proiettato sul piano.
    double offset[3];
    for (int k = 0; k < 3; ++k) offset[k] = o[k] - c[k];
    const double h = dot3(offset, n);
    for (int k = 0; k < 3; ++k) {
        frame.origin[k] = o[k] - h * n[k];
        frame.xAxis[k] = x[k];
        frame.normal[k] = n[k];
    }
    return frame;
}

namespace ForgeCad {
namespace {
HistoryDependents assemblyDependents(const DocumentState &state,const QVector<int> &changed) {
    QVector<bool> seeds(state.extrusions.size(),false);
    for (int i:changed) seeds[i]=true;
    return historyDependents(state.sketches,state.extrusions,seeds,{});
}
}

bool canRebuildAssembly(const DocumentState &state,const QVector<int> &changed) {
    if (!state.pendingSketchChanges.isEmpty() || state.undoStoryPosition>=0) return false;
    const auto affected=assemblyDependents(state,changed);
    for (int i=0;i<state.extrusions.size();++i) {
        const auto &body=state.extrusions.at(i);
        if (!affected.features.at(i)) continue;
        // I risultati multipli possono inserire o rimuovere righe. I ponti
        // su percorsi di schizzo richiedono la rimappatura del percorso intero.
        if (body.historyRebuildPending || body.feature==BodyFeature::Pattern ||
            (body.feature==BodyFeature::SpatialSketch && !affected.sketches.isEmpty())) return false;
    }
    return true;
}

QString rebuildAssemblyHistory(DocumentState &state,const QVector<int> &changed,int quality,int deferredDisplay) {
    Kernel::PrecisionScope precision(state.calculationAccuracy);
    const auto affected=assemblyDependents(state,changed);
    auto &bodies=state.extrusions;
    auto &sketches=state.sketches;
    // Un sottoassieme intermedio richiede solo geometria esatta. La mesh
    // del componente selezionato può essere riusata dopo il controllo topologico.
    const int level=quality<0 ? 1 : quality;
    const auto steps=modelStory(sketches,bodies);
    for (const auto &step:steps) {
        const int i=step.index;
        if (step.sketch) {
            if (!affected.sketches.contains(i)) continue;
            const auto &sketch=sketches.at(i);
            const int owner=sketch.support ? sketchReferenceSourceIndex(*sketch.support,sketches,bodies) : sketch.datumPlane;
            if (owner<0 && sketch.support) return QStringLiteral("Appoggio dello schizzo non disponibile");
            if (owner>=0) followSupport(owner,i,sketches,bodies);
            if (!sketches.at(i).supportError.isEmpty()) return sketches.at(i).supportError;
            bool remap=false;
            const auto issue=solveHistoryReferences(i,sketches,bodies,level,remap);
            if (!issue.isEmpty()) return issue;
            if (!sketches.at(i).referenceError.isEmpty()) return sketches.at(i).referenceError;
            sketches[i].historyRebuildPending=false;
            continue;
        }
        if (!affected.features.at(i)) continue;
        auto body=bodies.at(i);
        // replaceInstances ha già composto la base ed assegnato la genealogia.
        if (body.feature==BodyFeature::Imported && changed.contains(i)) continue;
        if (body.operation<0 && body.feature==BodyFeature::Extrusion && body.extent==4)
            body.booleanTools=nextExtrusionCandidates(i,bodies);
        body.cachedGeometry=false;
        buildBody(body,i,sketches,bodies,level,quality>=0 && body.visible && i!=deferredDisplay);
        if (!body.suppressed && !body.error.isEmpty()) return body.name+" · "+body.error;
        body.historyRebuildPending=false;
        bodies[i]=std::move(body);
    }
    return {};
}
}

void CadViewport::removeBodies(const QSet<int> &removed, const QSet<quint64> &invalidated) {
    if(removed.isEmpty())return;
    QSet<quint64> affected = invalidated;
    bool removedSolidCandidate = false;
    QHash<quint64, int> previousStage;
    for (int i = 0; i < extrusions_.size(); ++i) {
        const auto &feature = extrusions_.at(i);
        const int previous = previousStage.value(feature.modelBodyId, -1);
        previousStage.insert(feature.modelBodyId, i);
        if (removed.contains(i)) {
            removedSolidCandidate = removedSolidCandidate || (!ForgeCad::isCurveBody(feature) && !ForgeCad::isDatumBody(feature));
            continue;
        }
        if (feature.suppressed && removed.contains(previous)) affected.insert(feature.featureId);
        if (removedSolidCandidate && feature.operation < 0 && feature.feature == BodyFeature::Extrusion && feature.extent == 4)
            affected.insert(feature.featureId);
        for (int operand : ForgeCad::bodyOperands(feature))
            if (removed.contains(operand)) affected.insert(feature.featureId);
    }
    // La rigenerazione puo' ridisegnare la vista prima di documentChanged().
    // Gli indici della scelta spigoli appartengono ancora alla vecchia lista:
    // annullarla prima di eliminare o rinumerare i corpi, anche se la base
    // selezionata sopravvive con un indice diverso.
    if (!removed.isEmpty() && edgePicking_) cancelEdgePick();
    // Eliminare il passo seguente non deve trascinare lo schizzo alla fine:
    // conserva il suo intervallo e l'ordine rispetto agli altri schizzi.
    const auto previousStory = storyboard();
    for (int p = 0; p < previousStory.size(); ++p)
        if (previousStory.at(p).sketch) sketches_[previousStory.at(p).index].storyOrder = p;
    if (storyPosition_ >= 0) {
        int kept = 0;
        for (int p = 0; p < storyPosition_ && p < previousStory.size(); ++p) {
            const auto &step = previousStory.at(p);
            kept += step.sketch || !removed.contains(step.index);
        }
        storyPosition_ = kept;
    }
    QHash<quint64, quint64> successors;
    quint64 nextFeature = 0;
    for (int f = extrusions_.size()-1; f >= 0; --f) {
        if (removed.contains(f)) successors.insert(extrusions_.at(f).featureId, nextFeature);
        else nextFeature = extrusions_.at(f).featureId;
    }
    for (auto &sketch : sketches_)
        if (successors.contains(sketch.beforeFeatureId)) sketch.beforeFeatureId = successors.value(sketch.beforeFeatureId);
    QVector<int> map(extrusions_.size(), -1);
    QVector<ExtrusionObject> kept;
    for (int index = 0; index < extrusions_.size(); ++index) {
        if (removed.contains(index)) {
            const ExtrusionObject &body = extrusions_.at(index);
            auto hidden = ForgeCad::hiddenOperands(body, extrusions_);
            if (body.feature != BodyFeature::SheetTrim || (!body.trimSharedTool && body.trimRegions.isEmpty())) {
                hidden += QVector<int>{body.firstBody, body.secondBody};
                if (!(body.operation < 0 && body.feature == BodyFeature::Extrusion && body.extent == 4)) hidden += body.booleanTools;
            }
            for (int operand : hidden)
                if (operand >= 0 && operand < extrusions_.size() && !removed.contains(operand)) extrusions_[operand].visible = true;
            continue;
        }
        map[index] = kept.size();
        kept.append(extrusions_.at(index));
    }
    for (ExtrusionObject &body : kept) {
        if (body.firstBody >= 0) body.firstBody = map.value(body.firstBody, -1);
        if (body.secondBody >= 0) body.secondBody = map.value(body.secondBody, -1);
        // La stessa enumerazione di riordino e dipendenze comprende anche
        // le sorgenti multiple delle curve estratte e le famiglie future.
        ForgeCad::visitGeometryRefs(body, [&](GeometryRef &ref, ForgeCad::GeometryRefFamily, int) {
            if (ForgeCad::isBodyRef(ref)) ref.index = map.value(ref.index, -1);
        });
        // Strumenti e corpi fusi eliminati: escono dall'elenco.
        for (QVector<int> *list : {&body.booleanTools, &body.mergeBodies}) {
            QVector<int> kept2;
            for (int other : *list)
                if (map.value(other, -1) >= 0) kept2.append(map.value(other, -1));
            *list = kept2;
        }
    }
    // Gli schizzi su un piano di costruzione eliminato restano dove sono (piano fisso).
    ForgeCad::remapSketchSupports(sketches_, [&](int old) { return old < 0 ? old : map.value(old, -1); });
    extrusions_ = std::move(kept);
    historyPosition_ = storyPosition_ < 0 ? -1 : ForgeCad::storyFeatureLimit(extrusions_, storyboard(), storyPosition_);
    QVector<bool> dirty(extrusions_.size(),false);
    for(int i=0;i<extrusions_.size();++i)dirty[i]=affected.contains(extrusions_.at(i).featureId);
    // regenerateFrom verifica anche appoggi e riferimenti rimasti senza
    // sorgente; gli altri schizzi e B-rep restano invariati.
    regenerateFrom(0,std::move(dirty),{});
}

void CadViewport::regenerateAfter(int changed) {
    QVector<bool> dirty(extrusions_.size(), false);
    if (changed >= 0 && changed < dirty.size()) dirty[changed] = true;
    regenerateFrom(changed + 1, std::move(dirty), {});
}

void CadViewport::regenerateAll(const std::function<void(int, int, const QString &)> &progress ) {
    regenerateFrom(0, {}, {}, true, progress, std::numeric_limits<int>::max());
}

void CadViewport::rebuildBody(ExtrusionObject &body, int index) {
    clearPreview();
    DeferredWork work(this, body.name.isEmpty() ? QStringLiteral("Calcolo della geometria...")
                                                 : QStringLiteral("Calcolo di %1...").arg(body.name));
    ExtrusionObject result = body;
    const QVector<SketchObject> sketches = sketches_;
    const QVector<ExtrusionObject> bodies = extrusions_;
    const int quality = tessellationQuality_;
    runWhileResponsive([&] { ForgeCad::buildBody(result, index, sketches, bodies, quality); });
    if (!ForgeCad::hasGeometry(result) && !result.suppressed) {
        if (result.error.isEmpty()) result.error = QStringLiteral("La lavorazione non ha prodotto geometria.");
        presentBuildFailure(result, index, result.error, result.buildDiagnostic);
    }
    body = std::move(result);
}

void CadViewport::runWhileResponsive(const std::function<void()> &task) {
    const double accuracy = calculationAccuracy_;
    if (!qApp || QThread::currentThread() != qApp->thread() || !window() || !window()->isVisible()) {
        ForgeCad::Kernel::PrecisionScope precision(accuracy);
        task();
        return;
    }
    ++responsiveWork_;
    QEventLoop loop;
    // La finestra di avanzamento compare solo se il calcolo dura: i
    // ricalcoli brevi (rilascio di un trascinamento) non lampeggiano.
    QTimer reveal;
    reveal.setSingleShot(true);
    QObject::connect(&reveal, &QTimer::timeout, &loop, [this] {
        for (DeferredWork *work = deferredWork_; work; work = work->outer)
            if (!work->shown && workCallback_) {
                work->shown = true;
                workCallback_(true, work->message, false);
                break;
            }
    });
    if (deferredWork_ && !deferredWork_->shown) reveal.start(kDeferredWorkDelayMs);
    std::exception_ptr failure;
    std::thread worker([&] {
        try {
            ForgeCad::Kernel::PrecisionScope precision(accuracy);
            task();
        } catch (...) {
            failure = std::current_exception();
        }
        QMetaObject::invokeMethod(&loop, "quit", Qt::QueuedConnection);
    });
    loop.exec(QEventLoop::ExcludeUserInputEvents);
    reveal.stop();
    worker.join();
    --responsiveWork_;
    if (failure) std::rethrow_exception(failure);
}

void CadViewport::tessellateBody(ExtrusionObject &body, int index ) const {
    ForgeCad::tessellateForScene(body, tessellationQuality_, body.display);
    if (index >= 0) ForgeCad::configurePatternInstances(body, index, sketches_, extrusions_);
}

void CadViewport::restoreDocument(DocumentState state) {
    calculationAccuracy_ = state.calculationAccuracy;
    renderAssets_ = std::move(state.renderAssets);
    if (state.lengthUnitSet) lengthUnit_ = state.lengthUnit;
    ForgeCad::setDisplayLengthUnit(lengthUnit_, this);
    deferredSketches_.clear();for(int index:state.pendingSketchChanges)if(index>=0&&index<state.sketches.size())deferredSketches_.insert(index);
    adoptDocumentIdentity(state.version, state.baseCheckinId);
    dimensionPlacing_ = -1;
    ForgeCad::normalizePatternResultOrder(state.sketches, state.extrusions);
    ForgeCad::normalizeModelHistory(state);
    sketches_ = std::move(state.sketches);
    storyPosition_ = -1;
    insertionSketchSourceSize_ = -1;
    historyPosition_ = -1;
    insertionSourceSize_ = -1;
    extrusions_ = std::move(state.extrusions);
    modelBodies_ = std::move(state.modelBodies);
    const auto steps = storyboard();
    if (state.undoStoryPosition >= 0 && state.undoStoryPosition < steps.size()) {
        storyPosition_ = state.undoStoryPosition;
        historyPosition_ = ForgeCad::storyFeatureLimit(extrusions_, steps, storyPosition_);
    }
    for (SketchObject &sketch : sketches_) {
        for (CurveObject &curve : sketch.curves) ForgeCad::recalculateCurve(curve, tessellationQuality_);
    }
    if(qEnvironmentVariableIntValue("FORGECAD_EAGER_MESH")==1) {
        QVector<int> requested;
        for (int index=0;index<extrusions_.size();++index) requested.append(index);
        ensureBodyDisplays(requested);
    }
    hasPendingPoint_ = false;
    curveControlPoints_.clear();
    sketchSelections_.clear();
    selectedPoints_.clear();
    clearSketchRegions();
    selectedConstraints_.clear();
    constraintHover_ = -1;
    sketchHover_ = {};
    hover_ = {};
    draggingControlPoint_ = false;
    circleRadiusDrag_=-1;
    dragRecorded_ = false;
    if (edgePicking_) cancelEdgePick();
    clearBlendPreview();
    if (selection_.kind == SceneObjectKind::Sketch || selection_.kind == SceneObjectKind::Extrusion)
        selection_ = {};
    if (activeSketch_ >= sketches_.size()) {
        activeSketch_ = -1;
        if (sketchMode_) endSketchMode();
    }
    if(!sketchMode_&&!deferredSketches_.isEmpty()){
        const auto changed=deferredSketches_;deferredSketches_.clear();
        regenerateFrom(0,QVector<bool>(extrusions_.size(),false),changed);
    }
    documentChanged(false);
}

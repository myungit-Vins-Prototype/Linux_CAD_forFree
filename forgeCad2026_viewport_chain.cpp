#include "cad_assembly_workspace.h"
#include "forgeCad2026_viewport.h"
#include "cad_closed_chain.h"
#include "cad_feature_build.h"
#include "cad_model_history.h"
#include "cad_feature_dependencies.h"

#include "cad_assembly_display.h"

QString CadViewport::positionClosedChain(const AssemblyMate &chain, int edited, bool preview) {
    using namespace ForgeCad;
    if (documentReadOnly_ || sketchMode_) return QStringLiteral("Il documento non è modificabile in questo momento.");
    if (historyPosition() != extrusions_.size()) return QStringLiteral("Riporta il cursore alla fine della storia.");
    if (edited >= extrusions_.size()) return QStringLiteral("Catena non disponibile.");
    ClosedChainSolution result;
    const auto error = solveClosedChain(chain,int(extrusions_.size()),sketches_,extrusions_,result);
    if (!error.isEmpty()) return error;
    const auto tips = resultBodiesBefore(-1);
    QVector<int> outputs;
    const int ground = chain.refs[0].index;
    if (!tips.contains(ground)) return QStringLiteral("Il telaio deve essere un componente corrente.");
    for (int source : result.links) {
        int output = source;
        if (edited >= 0) {
            output = -1;
            for (int tip : tips) {
                const auto &body = extrusions_.at(tip);
                const auto &other = body.move.mate;
                if (body.firstBody != source || other.kind != MateKind::ClosedChain || other.refs.size() != chain.refs.size()) continue;
                bool same = true;
                for (int k = 0; k < chain.refs.size(); ++k)
                    if (other.refs[k].index != chain.refs[k].index) same = false;
                if (same) output = tip;
            }
            if (output < 0 || output <= source || output <= ground)
                return QStringLiteral("Catena incompleta o con lavorazioni successive. Ripristina tutte le aste.");
        } else {
            if (!tips.contains(source)) return QStringLiteral("Seleziona le aste correnti.");
            for (const auto &feature : std::as_const(extrusions_)) {
                if (feature.suppressed || feature.move.mate.kind == MateKind::None) continue;
                if (feature.modelBodyId == extrusions_.at(source).modelBodyId)
                    return QStringLiteral("Usa aste libere, senza altri vincoli di assieme.");
                for (const auto &ref : feature.move.mate.refs)
                    if (isBodyRef(ref) && ref.index == source)
                        return QStringLiteral("L’asta è già un appoggio di un altro vincolo.");
            }
        }
        outputs.append(output);
    }
    if (edited >= 0) {
        const QSet<int> group(outputs.begin(),outputs.end());
        if (!group.contains(edited) || withDependentBodies(group) != group)
            return QStringLiteral("La catena ha altri utilizzatori. Rimuovi le dipendenze prima di spostarla.");
    }
    if (preview) {
        ensureBodyDisplays(result.links);
        clearPreview();
        preview_.key = QStringLiteral("closed-chain");
        preview_.replaced = outputs;
        preview_.definition.feature = BodyFeature::Transform;
        preview_.sceneResult = true;
        preview_.valid = true;
        for (int i = 0; i < result.links.size(); ++i) {
            auto display = assemblyDisplay(extrusions_.at(result.links[i]).display,result.poses[i],
                                           bgfxSurface_ ? &preview_.assemblyModels : nullptr);
            if (i == 0) preview_.display = std::move(display);
            else preview_.additionalDisplays.append(std::move(display));
        }
        update();
        return {};
    }
    if (edited>=0 && isVisible() && preview_.key=="closed-chain" &&
        canRebuildAssembly(documentState(),outputs)) {
        queueAssemblyBuild(edited,edited,[chain,outputs,quality=tessellationQuality_](DocumentState &state) {
            for (int index:outputs) state.extrusions[index].move.mate=chain;
            return rebuildAssemblyHistory(state,outputs,quality);
        });
        return {};
    }
    auto next = extrusions_;
    const auto ids = allocateFeatureIds(next,result.links.size());
    for (int i = 0; i < result.links.size(); ++i) {
        const int base = result.links[i], index = edited < 0 ? int(next.size()) : outputs[i];
        ExtrusionObject body;
        if (edited < 0) {
            body.name = QStringLiteral("Catena · asta %1").arg(i+1);
            body.feature = BodyFeature::Transform;
            body.firstBody = base;
            body.featureId = ids[i];
            body.plane = next.at(base).plane;
        } else body = next.at(index);
        body.move.mate = chain;
        body.cachedGeometry = false;
        buildBody(body,index,sketches_,next,tessellationQuality_);
        if (!body.forgeBody || !body.error.isEmpty())
            return body.error.isEmpty() ? QStringLiteral("Costruzione dell’asta non riuscita.") : body.error;
        if (edited < 0) {
            next[base].visible = false;
            next.append(std::move(body));
        } else next[index] = std::move(body);
    }
    clearPreview();
    recordUndo();
    extrusions_ = std::move(next);
    selection_ = {SceneObjectKind::Extrusion,edited < 0 ? int(extrusions_.size())-1 : edited,-1};
    documentChanged();
    return {};
}

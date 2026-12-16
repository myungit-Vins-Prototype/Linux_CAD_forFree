#include <QWidgetAction>
#include "cad_assembly_instance.h"
#include <QScopeGuard>
#include "cad_feature_build.h"
#include "fk_precision.h"
#include <QThreadPool>
#include <QPromise>
#include <QFutureWatcher>
#include <QProcess>
#include <QCryptographicHash>
#include "cad_icons.h"
#include "cad_flexible.h"
#include "fk_transform.h"
#include <QComboBox>
#include "cad_assembly_workspace.h"
#include "cad_document_tabs.h"
#include "forgeCad2026_gui.h"
#include "cad_assembly.h"
#include "cad_assembly_display.h"
#include "cad_closed_chain.h"
#include "cad_document_io.h"
#include "cad_expression.h"
#include "cad_menu.h"
#include "fk_body_io.h"
#include "forgeCad2026_dialogs.h"
#include "toolbar_editor.h"

#include "cad_forge.h"
#include <QScopedValueRollback>
#include "cad_linked_topology.h"
#include "cad_feature_dependencies.h"
#include "cad_history_chain.h"
#include <QFileSystemWatcher>
#include <QDateTime>
#include <QTimer>
#ifdef Q_OS_LINUX
#include <sys/stat.h>
#endif

namespace ForgeCad {
struct FlexibleParent {
    int imported;
    DocumentState state;
    QVector<int> tips;
    Flexible::Configuration config;
};

struct FlexibleDrag {
    QVector<FlexibleParent> parents;
    int base=-1, member=-1;
    Kernel::Transform3 inverse;
    Kernel::Vec3 pivot;
    QMap<int,BodyDisplay> pieces;
    QVector<bool> movingFaces, movingEdges;
    bool exactSource=false;
    QMap<int,Kernel::Transform3> initialInverse;
    DocumentState source;
    QVector<int> tips;
    Flexible::Configuration config;
};

// Le viste di lavoro risolvono B-rep e vincoli senza generare mesh intermedie.
struct AssemblyLoader {
    static QString copy(CadViewport &view,AssemblyMate mate);
    static void prime(CadViewport &view);
    static bool current(const CadViewport &view,const QString &path);
    static bool waiting(const CadViewport &view,const QString &path);
    static void remember(CadViewport &view,const std::shared_ptr<FlexibleSourceCache> &source);
    static void load(CadViewport &view,DocumentState state) {
        view.geometryOnly_=true;
        for (auto &body:state.extrusions) body.display={};
        view.loadDocument(std::move(state));
    }
    // Cache nativa completa, senza geometria procedurale o collegamenti
    // da valutare. La verifica binaria e topologica avviene al prelievo.
    static bool cachedMotion(DocumentState &state) {
        if (!state.assemblyDocument || !state.sketches.isEmpty() || !state.pendingSketchChanges.isEmpty()
            || state.extrusions.isEmpty() || state.undoStoryPosition>=0) return false;
        for (const auto &body:std::as_const(state.extrusions))
            if (!body.cachedGeometry || !body.forgeBody || !body.featureId || !body.modelBodyId ||
                body.historyRebuildPending || body.suppressed || !body.error.isEmpty() ||
                (body.feature!=BodyFeature::Transform && body.feature!=BodyFeature::Imported) ||
                LinkedPart::linked(body.importData)) return false;
        for (int i=0;i<state.extrusions.size();++i) {
            auto &body=state.extrusions[i];
            body.display={};
            body.solid=!body.forgeBody->isSheet();
            registerFeatureGenealogy(body,i,state.sketches,state.extrusions);
        }
        return true;
    }
    static void update(CadViewport &view,DocumentState state,const QVector<int> &changed) {
        view.geometryOnly_=true;
        view.setAssemblyDocument(true);
        QVector<bool> dirty(state.extrusions.size(),false);
        for (int i:changed) dirty[i]=true;
        view.restoreDocument(std::move(state));
        view.regenerateFrom(0,std::move(dirty),{});
    }
};

struct Subassembly {
    DocumentState state;
    QVector<int> tips;
};

// Una sola sorgente per viewport. Validare anche le parti annidate prima del riuso.
struct FlexibleSourceCache {
    QString root;
    QUuid owner;
    QHash<QString,Subassembly> models;
    QHash<QString,QByteArray> stamps;
    QByteArray verifiedImport;
    std::shared_ptr<const Kernel::BodyHistory> history;
    quint64 generation=0;
    bool pending=false;
    static QByteArray stamp(const QString &path) {
#ifdef Q_OS_LINUX
        struct stat st{};
        if (::stat(QFile::encodeName(path).constData(),&st) || !S_ISREG(st.st_mode)) return {};
        return QByteArray::number(qulonglong(st.st_dev))+'/'+QByteArray::number(qulonglong(st.st_ino))+'/'+
               QByteArray::number(st.st_size)+'/'+QByteArray::number(st.st_mtim.tv_sec)+'/'+
               QByteArray::number(st.st_mtim.tv_nsec)+'/'+QByteArray::number(st.st_ctim.tv_sec)+'/'+
               QByteArray::number(st.st_ctim.tv_nsec);
#else
        QFileInfo file(path);
        if (!file.isFile()) return {};
        return file.canonicalFilePath().toUtf8()+'/'+QByteArray::number(file.size())+'/'+
               QByteArray::number(file.lastModified().toMSecsSinceEpoch())+'/'+
               QByteArray::number(file.metadataChangeTime().toMSecsSinceEpoch());
#endif
    }
    bool valid() const {
        for (auto it=stamps.cbegin();it!=stamps.cend();++it)
            if (it.value().isEmpty() || stamp(it.key())!=it.value()) return false;
        return !stamps.isEmpty();
    }
};

void AssemblyLoader::remember(CadViewport &view,const std::shared_ptr<FlexibleSourceCache> &source) {
    view.flexibleSource_=source;
    const auto generation=++source->generation;
    QTimer::singleShot(30000,&view,[&view,generation,weak=std::weak_ptr<FlexibleSourceCache>(source)] {
        if (auto held=weak.lock(); held && held==view.flexibleSource_ && generation==held->generation)
            view.flexibleSource_.reset();
    });
}

namespace {
bool sameChain(const AssemblyMate &a,const AssemblyMate &b) {
    if (a.kind!=MateKind::ClosedChain || b.kind!=a.kind || a.refs.size()!=b.refs.size()
        || a.chainAngles.size()!=b.chainAngles.size()) return false;
    for (int k=0;k<a.refs.size();++k)
        if (a.refs.at(k).index!=b.refs.at(k).index) return false;
    return true;
}

// La topologia della selezione resta invariata durante il gesto. Separiamo
// una sola volta i triangoli mobili dalla parte statica della stessa mesh.
struct PickLevel {
    std::shared_ptr<const Kernel::BodyHistory> history;
    int operand;
};

bool prepareMotionPreview(FlexibleDrag &drag,const QVector<PickLevel> &levels,
                          const QVector<ExtrusionObject> &outer,int tip,const BodyDisplay &mesh) {
    using namespace Kernel;
    if (mesh.vertices.isEmpty() || mesh.vertices.size()!=mesh.triangleFaces.size()*3 ||
        mesh.normals.size()!=mesh.vertices.size() || mesh.edges.size()!=mesh.edgeIds.size()) return false;
    const auto &bodies=drag.source.extrusions;
    const auto &mate=bodies.at(drag.member).move.mate;
    QSet<int> moving{drag.member};
    if (mate.kind==MateKind::ClosedChain) {
        for (int i:drag.tips) if (sameChain(mate,bodies.at(i).move.mate)) moving.insert(i);
        if (moving.size()!=mate.chainAngles.size()+2) return false;
    }
    for (int i=0;i<bodies.size();++i) {
        if (moving.contains(i) || bodies.at(i).suppressed) continue;
        for (int op:bodyOperands(bodies.at(i))) if (moving.contains(op)) return false;
    }
    // -1 statico, -2 identità non disponibile (si usa il percorso completo).
    const auto owner=[&](EntityKind kind,int id,int start=0) {
        for (int k=start;k<levels.size();++k) {
            const auto &level=levels.at(k);
            if (id<0 || id>=level.history->resultSize(kind)) return -2;
            const auto &links=level.history->origins(kind,id);
            if (links.size()!=1) return -2;
            const int operand=links.front().operand;
            if (k+1==levels.size()) {
                const int index=drag.tips.value(operand,-2);
                return moving.contains(index) ? index : -1;
            }
            if (operand!=level.operand) return -1;
            id=links.front().index;
        }
        return -2;
    };
    // Una posa esterna è costante solo se i suoi riferimenti mobili
    // appartengono alla parte ferma. Altri utilizzatori richiedono il solver completo.
    for (int k=0;k<levels.size();++k) {
        const auto &all=k==0 ? outer : drag.parents.at(k-1).state.extrusions;
        const int base=k==0 ? drag.base : drag.parents.at(k-1).imported;
        QSet<int> stages{base};
        for (int i=tip;i!=base;i=all.at(i).firstBody) {
            if (i<0 || i>=all.size() || all.at(i).feature!=BodyFeature::Transform) return false;
            stages.insert(i);
            const auto &move=all.at(i).move;
            if (move.mate.kind==MateKind::ClosedChain || (move.angle!=0 && move.axis.kind!=2)) return false;
            for (const auto &ref:move.mate.refs) {
                if (ref.kind<3 || ref.kind>5 || LinkedTopology::baseOf(all,ref.index)!=base) continue;
                if (owner(EntityKind(ref.kind-3),ref.point.subshape,k)!=-1) return false;
            }
        }
        for (int i=base+1;i<all.size();++i) {
            if (stages.contains(i) || all.at(i).suppressed) continue;
            for (int op:bodyOperands(all.at(i))) if (stages.contains(op)) return false;
        }
        tip=(k<drag.parents.size() ? drag.parents.at(k).tips : drag.tips).at(levels.at(k).operand);
    }
    QMap<int,BodyDisplay> groups;
    QVector<int> faces(levels.first().history->resultSize(EntityKind::Face),-2);
    for (int i=0;i<faces.size();++i) faces[i]=owner(EntityKind::Face,i);
    for (int t=0;t<mesh.triangleFaces.size();++t) {
        const int index=faces.value(mesh.triangleFaces.at(t),-2);
        if (index==-2) return false;
        auto &part=groups[index];
        for (int j=3*t;j<3*t+3;++j) {
            part.vertices.append(mesh.vertices.at(j));
            part.normals.append(mesh.normals.at(j));
        }
    }
    for (int e=0;e<mesh.edges.size();++e) {
        const int index=owner(EntityKind::Edge,mesh.edgeIds.at(e));
        if (index==-2) return false;
        groups[index].edges.append(mesh.edges.at(e));
    }
    for (int i:moving) {
        if (!groups.contains(i)) return false;
        const auto &body=bodies.at(i);
        Transform3 initial;
        if (mate.kind!=MateKind::None && !assemblyPlacement(body.move.mate,body.firstBody,i,
                drag.source.sketches,bodies,initial,nullptr)) return false;
        drag.initialInverse.insert(i,initial.inverted());
    }
    if (drag.exactSource && moving.size()==1 && mate.kind!=MateKind::ClosedChain) {
        drag.movingFaces.resize(faces.size());
        for (int i=0;i<faces.size();++i) drag.movingFaces[i]=faces.at(i)==drag.member;
        drag.movingEdges.resize(mesh.edges.size());
        for (int i=0;i<mesh.edges.size();++i)
            drag.movingEdges[i]=owner(EntityKind::Edge,mesh.edgeIds.at(i))==drag.member;
    }
    drag.pieces=std::move(groups);
    return true;
}

// Solo visualizzazione: la B-rep e la genealogia sono già state rigenerate.
// Gli indici topologici restano quelli della raccolta di partenza.
void reuseRigidDisplay(const FlexibleDrag &drag,const Kernel::Transform3 &motion,
                       const ExtrusionObject &previous,ExtrusionObject &result) {
    const auto &mesh=previous.display;
    if (drag.movingFaces.isEmpty() || !previous.forgeBody || !result.forgeBody ||
        mesh.instancedBase || !mesh.constructionCurves.isEmpty() ||
        mesh.faceIds.size()!=mesh.faceLabelPoints.size() || mesh.edges.size()!=drag.movingEdges.size() ||
        mesh.vertices.size()!=mesh.triangleFaces.size()*3 || mesh.normals.size()!=mesh.vertices.size()) return;
    auto display=mesh;
    auto *points=display.vertices.data();
    auto *normals=display.normals.data();
    const auto transform=[&](QVector3D &v,bool normal=false) {
        const Kernel::Vec3 p(v.x(),v.y(),v.z());
        const auto q=normal ? motion.applyToVector(p) : motion.applyToPoint(p);
        v=QVector3D(float(q.x()),float(q.y()),float(q.z()));
    };
    for (qsizetype t=0;t<mesh.triangleFaces.size();++t) {
        if (!drag.movingFaces.value(mesh.triangleFaces.at(t))) continue;
        for (int k=0;k<3;++k) {
            transform(points[3*t+k]);
            transform(normals[3*t+k],true);
        }
    }
    for (qsizetype i=0;i<mesh.edges.size();++i)
        if (drag.movingEdges.at(i)) for (auto &point:display.edges[i]) transform(point);
    for (qsizetype i=0;i<mesh.faceIds.size();++i)
        if (drag.movingFaces.value(mesh.faceIds.at(i))) transform(display.faceLabelPoints[i]);
    display.rayIndex=std::make_shared<Kernel::RayFaceIndex>(*result.forgeBody);
    result.display=std::move(display);
}

QString freeMemberError(const QVector<ExtrusionObject> &bodies,int index) {
    const auto model=bodies.at(index).modelBodyId;
    for (const auto &other:bodies) {
        const auto &m=other.move.mate;
        if (other.suppressed || m.kind==MateKind::None) continue;
        if (other.modelBodyId==model) return QStringLiteral("Componente già vincolato nella storia.");
        for (int r=m.kind==MateKind::ClosedChain ? 0 : 1;r<m.refs.size();++r) {
            const auto &ref=m.refs.at(r);
            if (ref.kind>=3 && ref.kind<=5 && ref.index>=0 && ref.index<bodies.size()
                && bodies.at(ref.index).modelBodyId==model)
                return QStringLiteral("Appoggio fisso di %1.").arg(other.name);
        }
    }
    return {};
}

// Ogni istanza riparte dal documento risolto, senza alterare la cache condivisa.
QString evaluateInstance(DocumentState &state,const QVector<int> &tips,const Flexible::Configuration &config,
                         QVector<int> changed={},bool worker=false) {
    if (changed.isEmpty() && config.poses.isEmpty()) return {};
    int found=0;
    for (int i:tips) {
        auto &body=state.extrusions[i];
        const auto it=config.poses.constFind(body.featureId);
        if (it==config.poses.cend()) continue;
        ++found;
        auto &mate=body.move.mate;
        if (body.modelBodyId!=it->model || mate.kind!=it->kind || mate.chainAngles.size()!=it->angles.size())
            return QStringLiteral("Vincolo interno cambiato · %1").arg(body.name);
        if (mate.kind==MateKind::None) {
            const auto error=freeMemberError(state.extrusions,i);
            if (!error.isEmpty()) return error;
        } else {
            it->apply(mate);
            changed.append(i);
        }
    }
    // Tutte le aste devono restare presenti anche dopo una modifica del file.
    for (int i:changed) {
        const auto &chain=state.extrusions.at(i).move.mate;
        if (chain.kind!=MateKind::ClosedChain) continue;
        QSet<int> links;
        for (int j:changed) {
            const auto &other=state.extrusions.at(j).move.mate;
            if (sameChain(chain,other) && other.chainAngles==chain.chainAngles)
                links.insert(state.extrusions.at(j).firstBody);
        }
        if (links.size()!=chain.chainAngles.size()+2)
            return QStringLiteral("Catena interna incompleta. Ripristina tutte le aste.");
    }
    if (found!=config.poses.size()) return QStringLiteral("Componente interno rimosso o sostituito.");
    if (!changed.isEmpty()) {
        if (worker) return rebuildAssemblyHistory(state,changed);
        CadViewport regenerated;
        AssemblyLoader::update(regenerated,std::move(state),changed);
        for (const auto &body:regenerated.extrusions())
            if (!body.suppressed && !body.error.isEmpty()) return body.name+" · "+body.error;
        state=regenerated.currentDocument();
    }
    return {};
}

ImportedPart collectInstance(const QString &name,const DocumentState &state,const QVector<int> &tips,
                             const Flexible::Configuration &config,Kernel::BodyHistory &history,bool picking=false) {
    std::vector<const Kernel::Body *> solids;
    QVector<ForgeBody> moved;
    for (int i:tips) {
        const auto &body=state.extrusions.at(i);
        if (!body.forgeBody) throw std::invalid_argument("Geometria interna mancante.");
        const auto pose=config.poses.constFind(body.featureId);
        if (pose!=config.poses.cend() && pose->kind==MateKind::None) {
            moved.append(std::make_shared<const Kernel::Body>(Kernel::transformBody(*body.forgeBody,pose->freePose)));
            solids.push_back(moved.last().get());
        } else solids.push_back(body.forgeBody.get());
    }
    auto shape=std::make_shared<const Kernel::Body>(Kernel::Body::collect(solids,&history));
    const auto records=LinkedTopology::records(state.extrusions,tips,*shape,&history);
    auto data=LinkedPart{state.version.documentId,0}.header(records);
    const bool configured=config.enabled || !config.poses.isEmpty() || !config.nested.isEmpty();
    if (configured) data[3]='4';
    if (!picking) {
        // Il formato FBR4 precede la B-rep con la configurazione. Evita di
        // copiare la geometria più volte per inserire questo prefisso.
        if (configured) {
            const auto pose=config.encode();
            if (pose.isEmpty() || pose.size()>16777216) throw std::invalid_argument("Configurazione non valida.");
            const auto size=qToBigEndian(quint32(pose.size()));
            data.append(reinterpret_cast<const char *>(&size),sizeof(size));
            data+=pose;
        }
        const auto binary=Kernel::writeBodyBinary(*shape);
        data.append(binary.data(),qsizetype(binary.size()));
    }
    return {name,shape,true,data};
}

struct LinkTraversal {
    QSet<QUuid> ancestors;
    QSet<QString> *dependencies = nullptr;
    QHash<QString,QVector<ImportedPart>> cache;
    QHash<QString,Subassembly> models{};
    FlexibleSourceCache *loading=nullptr;
};

QString replaceInstances(DocumentState &next,const QString &path,const QVector<ImportedPart> &parts,
                         QVector<int> &changed,const LinkTraversal &traversal,int only=-1);

// Ricostruzione dal basso. Le pose annidate restano locali al documento
// principale e si applicano solo al percorso di istanze che le ha prodotte.
QString resolveInstance(Subassembly &model,const Flexible::Configuration &config,
                        const LinkTraversal &traversal,int depth=1) {
    if (depth>=32) return QStringLiteral("Troppi livelli di sottoassiemi.");
    QVector<int> changed;
    int found=0;
    for (int i=0;i<model.state.extrusions.size() && found<config.nested.size();++i) {
        const auto &body=model.state.extrusions.at(i);
        const auto it=config.nested.constFind(body.featureId);
        if (it==config.nested.cend()) continue;
        ++found;
        const auto key=LinkedPart::read(body.importData);
        auto child=traversal.models.value(body.importSource);
        if (body.feature!=BodyFeature::Imported || body.suppressed || key.body ||
            key.document!=it->document || child.state.version.documentId!=key.document || child.tips.isEmpty())
            return QStringLiteral("Sottoassieme annidato sostituito o non disponibile · %1").arg(body.name);
        auto local=Flexible::Configuration::decode(it->config);
        // Il file intermedio può aver bloccato il gruppo dopo l'ultimo gesto.
        local.enabled=Flexible::Configuration::read(body.importData).enabled;
        auto error=resolveInstance(child,local,traversal,depth+1);
        if (!error.isEmpty()) return body.name+" · "+error;
        Kernel::BodyHistory history;
        const auto part=collectInstance(body.name,child.state,child.tips,local,history);
        const auto path=body.importSource;
        error=replaceInstances(model.state,path,{part},changed,traversal,i);
        if (!error.isEmpty()) return error;
    }
    if (found!=config.nested.size()) return QStringLiteral("Istanza annidata rimossa o sostituita.");
    return evaluateInstance(model.state,model.tips,config,changed);
}

QString readSolids(const QString &path, LinkTraversal &traversal, QVector<ImportedPart> &parts,bool modelOnly=false) {
    if (traversal.dependencies) traversal.dependencies->insert(path);
    const QFileInfo file(path);
    const bool assembly=file.suffix().compare(kAssemblySuffix,Qt::CaseInsensitive)==0;
    if (!file.isAbsolute() || !file.isFile() || (!assembly && file.suffix().compare(kDocumentSuffix,Qt::CaseInsensitive)!=0))
        return QStringLiteral("Sorgente non disponibile · %1").arg(path);
    if (traversal.cache.contains(path)) {
        parts=traversal.cache.value(path);
        return {};
    }
    if (traversal.loading) traversal.loading->stamps.insert(path,FlexibleSourceCache::stamp(path));
    DocumentState state;
    QString error = loadDocumentFile(path,state,documentOpenReadLimits());
    if (!error.isEmpty()) return error;
    if (assembly!=state.assemblyDocument) return QStringLiteral("Tipo del documento incompatibile con l’estensione.");
    const auto identity=state.version.documentId;
    if (identity.isNull() || traversal.ancestors.contains(identity))
        return QStringLiteral("Collegamento circolare o identità mancante · %1").arg(file.fileName());
    if (traversal.ancestors.size()>=32) return QStringLiteral("Troppi livelli di sottoassiemi.");
    QScopedValueRollback<QSet<QUuid>> scope(traversal.ancestors);
    traversal.ancestors.insert(identity);
    CadViewport source;
    AssemblyLoader::load(source,std::move(state));
    if (assembly) {
        auto prepared=source.currentDocument();
        QSet<QString> children;
        for (const auto &body:std::as_const(prepared.extrusions))
            if (body.feature==BodyFeature::Imported && LinkedPart::linked(body.importData))
                children.insert(body.importSource);
        QVector<int> changed;
        for (const auto &child:children) {
            QVector<ImportedPart> inner;
            error=readSolids(child,traversal,inner);
            if (error.isEmpty()) error=replaceInstances(prepared,child,inner,changed,traversal);
            if (!error.isEmpty()) return file.fileName()+" · "+error;
        }
        if (!changed.isEmpty()) {
            AssemblyLoader::update(source,std::move(prepared),changed);
        }
    }
    const auto &bodies=source.extrusions();
    for (const auto &body:bodies)
        if (!body.suppressed && !body.error.isEmpty())
            return QStringLiteral("Rigenerazione non riuscita per %1 · %2").arg(body.name,body.error);
    QVector<int> tips;
    for (int i:source.resultBodiesBefore(-1)) {
        const auto &body=bodies.at(i);
        if (!body.solid || !body.forgeBody) continue;
        if (!body.modelBodyId) return QStringLiteral("Identità del corpo mancante.");
        if (assembly) {
            tips.append(i);
        } else {
            const int model=source.modelBodyIndexForFeature(i);
            const auto name=model<0 ? body.name : source.modelBodies().at(model).name;
            const auto records=LinkedTopology::records(bodies,{i},*body.forgeBody,nullptr);
            auto data=LinkedPart{identity,body.modelBodyId}.header(records);
            data+=QByteArray::fromStdString(Kernel::writeBodyBinary(*body.forgeBody));
            parts.append(ImportedPart{name,body.forgeBody,true,data});
        }
    }
    if (!tips.isEmpty()) {
        Kernel::BodyHistory history;
        Subassembly model{source.currentDocument(),tips};
        if (!modelOnly) {
            parts.append(collectInstance(file.completeBaseName(),model.state,tips,{},history));
            if (traversal.loading && traversal.loading->root==path) {
                traversal.loading->history=std::make_shared<Kernel::BodyHistory>(std::move(history));
                traversal.loading->verifiedImport=parts.last().data;
            }
        }
        traversal.models.insert(path,std::move(model));
        if (modelOnly) return {};
    }
    if (parts.isEmpty()) return QStringLiteral("Nessun solido da inserire.");
    traversal.cache.insert(path,parts);
    return {};
}

// Un corpo importato usa indici topologici locali. Prima di riutilizzare i
// riferimenti controlliamo anche l'incidenza, non solo il numero di entità.
bool sameTopology(const Kernel::Body &a, const Kernel::Body &b) {
    if (a.vertices()!=b.vertices() || a.edges()!=b.edges() || a.faces()!=b.faces()
        || a.loops()!=b.loops() || a.fins()!=b.fins()) return false;
    for (auto f : a.faces()) {
        const auto &x=a.face(f), &y=b.face(f);
        if (x.loops!=y.loops || x.sense!=y.sense || !x.surface || !y.surface
            || x.surface->type()!=y.surface->type()) return false;
    }
    for (auto f : a.fins()) {
        const auto &x=a.fin(f), &y=b.fin(f);
        if (x.vertex!=y.vertex || x.edge!=y.edge || x.next!=y.next || x.loop!=y.loop
            || x.sense!=y.sense || a.finFace(f)!=b.finFace(f)) return false;
    }
    return true;
}
QString replaceInstances(DocumentState &next,const QString &path,const QVector<ImportedPart> &parts,
                         QVector<int> &changed,const LinkTraversal &traversal,int only) {
    QHash<quint64,int> solids;
    for (int i=0;i<parts.size();++i) solids.insert(LinkedPart::read(parts.at(i).data).body,i);
    const auto identity=LinkedPart::read(parts.first().data).document;
    auto &bodies=next.extrusions;
    for (int i=0;i<bodies.size();++i) {
        if (only>=0 && only!=i) continue;
        auto &body=bodies[i];
        if (body.feature!=BodyFeature::Imported || body.importSource!=path || !LinkedPart::linked(body.importData)) continue;
        const auto key=LinkedPart::read(body.importData);
        if (key.document!=identity) return QStringLiteral("Il file è stato sostituito da un documento diverso.");
        if (!solids.contains(key.body)) return QStringLiteral("Corpo sorgente rimosso · %1").arg(body.name);
        auto part=parts.at(solids.value(key.body));
        if (only<0 && !key.body && body.importData.startsWith("FBR4")) {
            const auto config=Flexible::Configuration::read(body.importData);
            auto model=traversal.models.value(path);
            const auto error=resolveInstance(model,config,traversal);
            if (!error.isEmpty()) return body.name+" · "+error;
            Kernel::BodyHistory history;
            part=collectInstance(part.name,model.state,model.tips,config,history);
        }
        if (part.data==body.importData) continue;
        const auto old=body.forgeBody ? body.forgeBody : forgeImported(body.importData,nullptr);
        if (!old) return QStringLiteral("Geometria precedente mancante · %1").arg(body.name);
        std::optional<LinkedTopology::Table> oldKeys,newKeys;
        const bool same=sameTopology(*old,*part.body);
        // I nomi locali usano l'ID della feature nell'assieme, distinto per ogni istanza.
        ExtrusionObject imported=body;
        // Una raccolta appena prodotta per la singola istanza è già esatta
        // e privata. I collegamenti condivisi mantengono genealogie separate.
        if (only>=0 && part.body) {
            imported.forgeBody=part.body;
            registerImportedHistory(imported.forgeBody);
        } else imported.forgeBody=forgeImported(part.data,nullptr);
        imported.cachedGeometry=false;
        if (!imported.forgeBody) return QStringLiteral("Geometria collegata non valida.");
        registerFeatureGenealogy(imported,i,next.sketches,bodies);
        for (int j=i+1;j<bodies.size();++j) {
            auto &dependent=bodies[j];
            if (!same && dependent.feature!=BodyFeature::Transform) {
                for (int operand:bodyOperands(dependent))
                    if (LinkedTopology::baseOf(bodies,operand)==i)
                        return QStringLiteral("Verifica la lavorazione dipendente %1.").arg(dependent.name);
            }
            for (auto &ref:dependent.move.mate.refs) {
                if (ref.kind<3 || ref.kind>5 || ref.index<0 || ref.index>=j || LinkedTopology::baseOf(bodies,ref.index)!=i) continue;
                if (!oldKeys) {
                    oldKeys=LinkedTopology::table(body.importData);
                    newKeys=LinkedTopology::table(part.data);
                }
                const auto &picked=bodies.at(ref.index).forgeBody;
                if (!picked || !LinkedTopology::rebind(ref,*picked,*old,*imported.forgeBody,*oldKeys,*newKeys,same)) {
                    const auto kind=ref.kind==3 ? "vertice" : ref.kind==4 ? "spigolo" : "faccia";
                    return QStringLiteral("%1 · %2 · %3 %4 mancante o ambiguo.").arg(body.name,dependent.name,QString::fromLatin1(kind)).arg(ref.point.subshape);
                }
            }
        }
        if (only>=0) {
            body.forgeBody=imported.forgeBody;
            body.cachedGeometry=false;
            body.display={};
            body.error.clear();
            body.solid=true;
        }
        body.importData=part.data;
        body.suppressedBodyCache.reset();
        changed.append(i);
    }
    return {};
}

}

// Il segnaposto appartiene alla GUI. Il worker scrive una cache separata
// e non tocca la vista né il monitor dei collegamenti.
bool AssemblyLoader::current(const CadViewport &view,const QString &path) {
    const auto &cache=view.flexibleSource_;
    if (!cache || !cache->history || cache->root!=path || cache->stamps.size()!=1 ||
        cache->owner!=view.documentVersion().documentId || !cache->valid()) return false;
    for (const auto &body:view.extrusions())
        if (body.importSource==path && body.importData!=cache->verifiedImport) return false;
    return true;
}

bool AssemblyLoader::waiting(const CadViewport &view,const QString &path) {
    return view.flexibleSource_ && view.flexibleSource_->pending && view.flexibleSource_->root==path;
}

void AssemblyLoader::prime(CadViewport &view) {
    if (view.flexibleSource_) return;
    for (const auto &body:view.extrusions()) {
        if (body.feature!=BodyFeature::Imported || !body.importData.startsWith("FBR4")) continue;
        Flexible::Configuration config;
        try { config=Flexible::Configuration::read(body.importData); }
        catch (const std::exception &) { continue; }
        if (!config.enabled || !config.poses.isEmpty() || !config.nested.isEmpty()) continue;
        const auto path=body.importSource;
        const auto stamp=FlexibleSourceCache::stamp(path);
        if (stamp.isEmpty() || !QFileInfo(path).isAbsolute()) continue;
        auto token=std::make_shared<FlexibleSourceCache>();
        token->root=path;
        token->pending=true;
        view.flexibleSource_=token;
        auto cache=std::make_shared<FlexibleSourceCache>();
        cache->root=path;
        cache->owner=view.documentVersion().documentId;
        cache->stamps.insert(path,stamp);
        auto *watcher=new QFutureWatcher<void>(&view);
        QObject::connect(watcher,&QFutureWatcher<void>::finished,&view,[&view,watcher,token,cache] {
            watcher->deleteLater();
            if (view.flexibleSource_!=token) return;
            view.flexibleSource_.reset();
            if (cache->owner==view.documentVersion().documentId && cache->history && cache->valid())
                remember(view,cache);
        });
        auto done=std::make_shared<QPromise<void>>();
        watcher->setFuture(done->future());
        QThreadPool::globalInstance()->start([cache,done,data=body.importData,config] {
            done->start();
            const auto finish=qScopeGuard([&]{done->finish();});
            try {
                DocumentState state;
                if (!loadDocumentFile(cache->root,state,documentOpenReadLimits()).isEmpty() ||
                    state.version.documentId==cache->owner || state.version.documentId!=LinkedPart::read(data).document ||
                    !cache->valid()) return;
                Kernel::PrecisionScope scope(state.calculationAccuracy);
                if (!cachedMotion(state)) return;
                // Sole importazioni e pose senza soppressioni: l'ultimo stadio
                // solido di ogni corpo non consumato costituisce un operando.
                QHash<quint64,int> last;
                QSet<quint64> consumed;
                const auto &bodies=std::as_const(state.extrusions);
                for (int i=0;i<bodies.size();++i) {
                    const auto &b=bodies.at(i);
                    for (int j:hiddenOperands(b,bodies))
                        if (j>=0 && j<i && bodies.at(j).modelBodyId!=b.modelBodyId)
                            consumed.insert(bodies.at(j).modelBodyId);
                    last[b.modelBodyId]=i;
                }
                QVector<int> tips;
                for (int i:last) if (!consumed.contains(bodies.at(i).modelBodyId) && bodies.at(i).solid)
                    tips.append(i);
                if (tips.isEmpty()) return;
                std::sort(tips.begin(),tips.end());
                auto history=std::make_shared<Kernel::BodyHistory>();
                const auto part=collectInstance({},state,tips,config,*history);
                if (part.data!=data) return;
                cache->models.insert(cache->root,Subassembly{std::move(state),tips});
                cache->verifiedImport=data;
                cache->history=std::move(history);
            } catch (...) { /* Il percorso ordinario produrrà la diagnostica. */ }
        });
        return;
    }
}

void primeFlexibleSource(CadViewport &view) { AssemblyLoader::prime(view); }

QString insertAssemblyPart(CadViewport *view, const QString &path) {
    if (!view->assemblyDocument()) return QStringLiteral("Apri un documento assieme.");
    if (!view->canRefreshLinkedParts()) return QStringLiteral("Concludi la modifica prima di inserire un componente.");
    try {
        LinkTraversal traversal{{view->documentVersion().documentId},nullptr,{}};
        QVector<ImportedPart> parts;
        auto cache=std::make_shared<FlexibleSourceCache>();
        cache->root=QFileInfo(path).absoluteFilePath();
        cache->owner=view->documentVersion().documentId;
        traversal.loading=cache.get();
        const auto error = readSolids(cache->root,traversal,parts);
        if (!error.isEmpty()) return error;
        const auto issue=view->importParts(parts,cache->root).join('\n');
        if (issue.isEmpty() && cache->history && cache->valid()) {
            cache->models=std::move(traversal.models);
            AssemblyLoader::remember(*view,cache);
        }
        return issue;
    } catch (const std::exception &e) {
        return QStringLiteral("Inserimento non riuscito · %1").arg(QString::fromUtf8(e.what()));
    }
}
}

bool CadViewport::setSubassemblyFlexible(int index,bool enabled) {
    using namespace ForgeCad;
    if (!canRefreshLinkedParts() || index<0 || index>=extrusions_.size()) return false;
    auto &body=extrusions_[index];
    if (body.feature!=BodyFeature::Imported || !LinkedPart::linked(body.importData)
        || LinkedPart::read(body.importData).body!=0) return false;
    try {
        auto config=Flexible::Configuration::read(body.importData);
        if (config.enabled==enabled) return true;
        config.enabled=enabled;
        const auto data=LinkedPart::withConfiguration(body.importData,config.encode());
        recordUndo();
        // Il cambio di modalità modifica solo il prefisso FBR4.
        if (flexibleSource_ && flexibleSource_->verifiedImport==body.importData)
            flexibleSource_->verifiedImport=data;
        extrusions_[index].importData=data;
        documentChanged();
        return true;
    } catch (const std::exception &e) {
        showStatus(QString::fromUtf8(e.what()));
        return false;
    }
}

bool CadViewport::beginFlexibleDrag(int index,int face,const QPoint &pixel,bool rotate,double distance) {
    using namespace ForgeCad;
    // La configurazione flessibile appartiene al padre, il gizmo della
    // copia può modificare soltanto la sua posa esterna.
    if (instanceSource(extrusions_.at(index),index,extrusions_)>=0) return false;
    const int base=LinkedTopology::baseOf(extrusions_,index);
    const auto &root=extrusions_.at(base);
    if (!assemblyDocument_ || root.feature!=BodyFeature::Imported || !root.importData.startsWith("FBR4")) return false;
    try {
        auto d=std::make_shared<FlexibleDrag>();
        d->config=Flexible::Configuration::read(root.importData);
        if (!d->config.enabled) return false;
        if (!canRefreshLinkedParts()) { showStatus("Concludi la modifica prima di trascinare."); return true; }
        d->base=base;
        LinkTraversal traversal;
        traversal.ancestors.insert(documentVersion().documentId);
        QString error;
        if (!flexibleSource_ || flexibleSource_->root!=root.importSource ||
            flexibleSource_->owner!=documentVersion().documentId || !flexibleSource_->valid()) {
            flexibleSource_.reset();
            auto cache=std::make_shared<FlexibleSourceCache>();
            cache->root=root.importSource;
            cache->owner=documentVersion().documentId;
            traversal.loading=cache.get();
            QVector<ImportedPart> parts;
            error=readSolids(cache->root,traversal,parts,true);
            traversal.loading=nullptr;
            if (!error.isEmpty()) { showStatus(error); return true; }
            if (!cache->valid()) { showStatus("Sorgente cambiata durante il caricamento. Riprova."); return true; }
            cache->models=std::move(traversal.models);
            traversal.cache.clear();
            flexibleSource_=std::move(cache);
        }
        const auto source=flexibleSource_;
        AssemblyLoader::remember(*this,source);
        traversal.models=source->models;
        Kernel::Transform3 placement;
        const auto appendPlacement=[&](const auto &bodies,const auto &sketches,int tip,int imported) {
            for (int i=tip;i!=imported;i=bodies.at(i).firstBody) {
                const auto &body=bodies.at(i);
                const auto &move=body.move;
                Kernel::Transform3 step;
                if (move.mate.kind!=MateKind::None) {
                    if (!assemblyPlacement(move.mate,body.firstBody,i,sketches,bodies,step,&error)) {
                        return false;
                    }
                } else {
                    step=Kernel::Transform3::translation({move.translation[0],move.translation[1],move.translation[2]});
                    if (std::abs(move.angle)>1e-12) {
                        ResolvedRef axis;
                        if (!resolveGeometryRef(move.axis,i,sketches,bodies,axis,&error) || !axis.hasLine)
                            throw std::invalid_argument("Asse della posa esterna non valido.");
                        step=step*Kernel::Transform3::rotation(axis.point,axis.direction,move.angle*M_PI/180.);
                    }
                }
                placement=placement*step;
            }
            return true;
        };
        if (!appendPlacement(extrusions_,sketches_,index,base)) { showStatus(error); return true; }
        // La storia di collect rimappa la faccia nell'operando a ogni livello.
        // Conserviamo i documenti già risolti per risalire senza rileggere i file.
        auto current=root;
        QStringList path;
        QVector<PickLevel> levels;
        while (true) {
            if (d->parents.size()>=31) throw std::invalid_argument("Troppi livelli di sottoassiemi.");
            auto model=traversal.models.value(current.importSource);
            if (model.state.version.documentId!=LinkedPart::read(current.importData).document || model.tips.isEmpty())
                throw std::invalid_argument("Sottoassieme sostituito.");
            error=resolveInstance(model,d->config,traversal);
            if (!error.isEmpty()) { showStatus(error); return true; }
            // Le copie con lo stesso payload verificato condividono la mappa
            // delle entità. La posa esterna e il punto di presa restano locali.
            std::shared_ptr<const Kernel::BodyHistory> history;
            if (levels.isEmpty() && current.forgeBody && source->history && source->verifiedImport==current.importData) {
                history=source->history;
                d->exactSource=true;
            } else {
                auto built=std::make_shared<Kernel::BodyHistory>();
                auto part=collectInstance(current.name,model.state,model.tips,d->config,*built,true);
                if (!current.forgeBody || !sameTopology(*current.forgeBody,*part.body)
                    || QByteArrayView(current.importData).first(LinkedPart::recordsEnd(current.importData))!=QByteArrayView(part.data))
                    throw std::invalid_argument("Aggiorna il collegamento prima di trascinare.");
                history=std::move(built);
                if (levels.isEmpty()) {
                    const auto bytes=Kernel::writeBodyBinary(*part.body);
                    const auto payload=QByteArrayView(current.importData).sliced(LinkedPart::geometryOffset(current.importData));
                    if (payload==QByteArrayView(bytes.data(),qsizetype(bytes.size()))) {
                        source->verifiedImport=current.importData;
                        source->history=history;
                        d->exactSource=true;
                    }
                }
            }
            const auto &origins=history->origins(Kernel::EntityKind::Face,face);
            if (origins.size()!=1) throw std::invalid_argument("Faccia interna ambigua.");
            const auto origin=origins.front();
            levels.append(PickLevel{std::move(history),origin.operand});
            const int tip=model.tips.at(origin.operand);
            const auto &bodies=model.state.extrusions;
            const auto &member=bodies.at(tip);
            const int imported=LinkedTopology::baseOf(bodies,tip);
            const auto &link=bodies.at(imported);
            if (member.move.mate.kind==MateKind::Fixed && !member.suppressed) {
                showStatus("Componente interno fisso · 0 GDL");
                return true;
            }
            path.append(member.name);
            auto inner=Flexible::Configuration::read(link.importData);
            if (instanceSource(member,tip,bodies)>=0 || link.feature!=BodyFeature::Imported || LinkedPart::read(link.importData).body || !inner.enabled) {
                if (member.move.mate.kind==MateKind::None) {
                    error=freeMemberError(bodies,tip);
                    if (!error.isEmpty()) { showStatus(error); return true; }
                }
                d->member=tip;
                d->tips=model.tips;
                d->source=std::move(model.state);
                break;
            }
            const auto pose=d->config.poses.constFind(member.featureId);
            if (pose!=d->config.poses.cend() && pose->kind==MateKind::None)
                placement=placement*pose->freePose;
            if (!appendPlacement(bodies,model.state.sketches,tip,imported)) { showStatus(error); return true; }
            face=origin.index;
            current=link;
            d->parents.append(FlexibleParent{imported,std::move(model.state),model.tips,std::move(d->config)});
            d->config=std::move(inner);
        }
        d->inverse=placement.inverted();
        QVector3D origin,ray;
        viewRay(pixel,origin,ray);
        const auto pick=distance<0 ? assemblyGizmo_.pivot : origin+ray.normalized()*float(distance);
        d->pivot=d->inverse.applyToPoint({pick.x(),pick.y(),pick.z()});
        ensureBodyDisplay(index);
        prepareMotionPreview(*d,levels,extrusions_,index,extrusions_.at(index).display);
        assemblyDrag_={index,pixel,extrusions_.at(index).forgeBody,rotate,d};
        setCursor(Qt::ClosedHandCursor);
        showStatus("Flessibile · "+path.join(" → "));
    } catch (const std::exception &e) { showStatus(QString::fromUtf8(e.what())); }
    return true;
}

// I job contengono solo dati di modello. Il watcher, di proprietà della vista,
// consegna un solo risultato anche se le istanze finiscono in ordine diverso.
struct CadViewport::AssemblyBatch {
    struct Job {
        int selected,base;
        std::function<QString(DocumentState &)> build;
        std::optional<QVector3D> pivot;
        DocumentState state;
        QString error;
        ForgeCad::HistoryDependents affected;
    };
    std::vector<Job> jobs;
    DocumentState result;
    int quality;
    QVector3D origin,direction;
    FaceHit hit;
    bool pick=false;
};

void CadViewport::queueAssemblyBuild(int selected,int base,std::function<QString(DocumentState &)> build,
                                     std::optional<QVector3D> pivot) {
    if (!assemblyBatch_) {
        assemblyBatch_=std::make_shared<AssemblyBatch>();
        assemblyBatch_->quality=tessellationQuality_;
        QTimer::singleShot(0,this,[this,batch=assemblyBatch_] {
            if (batch==assemblyBatch_) startAssemblyBuild();
        });
        showStatus("Rigenerazione in corso · vista 3D disponibile");
    }
    assemblyBatch_->jobs.push_back({selected,base,std::move(build),pivot,{},{},{}});
}

void CadViewport::startAssemblyBuild() {
    const auto batch=assemblyBatch_;
    batch->result=documentState();
    for (auto &job:batch->jobs) {
        job.state=batch->result;
        if (batch->jobs.size()>1) {
            QVector<bool> seeds(batch->result.extrusions.size(),false);
            seeds[job.base]=true;
            job.affected=ForgeCad::historyDependents(batch->result.sketches,batch->result.extrusions,seeds,{});
        }
    }
    // Il raggio è quello del rilascio, anche se la camera si muove nel frattempo.
    if (const auto &pivot=batch->jobs.back().pivot) {
        viewRay(projectWorldPoint(*pivot).toPoint(),batch->origin,batch->direction);
        double skipped=0;
        batch->pick=sectionRay(batch->origin,batch->direction,skipped);
    }
    auto *watcher=new QFutureWatcher<void>(this);
    connect(watcher,&QFutureWatcher<void>::finished,this,[this,batch,watcher] {
        watcher->deleteLater();
        if (assemblyBatch_!=batch) return;
        assemblyBatch_.reset();
        clearPreview();
        if (documentReadOnly_ || interactionLocked_ || sketchMode_ || batch->quality!=tessellationQuality_
            || batch->result.version.checkinId!=documentVersion_.checkinId
            || batch->result.undoStoryPosition!=storyPosition_) {
            showStatus("Conferma annullata · stato della vista cambiato");
            return;
        }
        QSet<int> changed,sketches;
        for (auto &job:batch->jobs) {
            if (!job.error.isEmpty()) { showStatus(job.error); return; }
            if (batch->jobs.size()==1) {
                batch->result=std::move(job.state);
                break;
            }
            // Includere anche i consumatori fuori dalla catena firstBody.
            // Due risultati indipendenti non possono sovrascrivere lo stesso stadio.
            for (int i=0;i<job.affected.features.size();++i) {
                if (!job.affected.features.at(i)) continue;
                if (changed.contains(i)) { showStatus("Conferma annullata · dipendenze condivise"); return; }
                changed.insert(i);
                batch->result.extrusions[i]=std::move(job.state.extrusions[i]);
            }
            for (int i:std::as_const(job.affected.sketches)) {
                if (sketches.contains(i)) { showStatus("Conferma annullata · schizzo condiviso"); return; }
                sketches.insert(i);
                batch->result.sketches[i]=std::move(job.state.sketches[i]);
            }
        }
        recordUndo();
        restoreDocument(std::move(batch->result));
        const auto &last=batch->jobs.back();
        if (last.pivot && isBodyDrawn(last.selected)) {
            const auto &hit=batch->hit;
            if (batch->pick && hit.face==assemblyGizmo_.face && !sectionRemoves(*last.pivot)) {
                selectObject(SceneObjectKind::Extrusion,last.selected);
                selectedFace_={last.selected,hit};
                assemblyGizmo_.source=extrusions_.at(last.selected).forgeBody;
                assemblyGizmo_.pivot=*last.pivot;
            }
        }
        showStatus("Posizione confermata");
    });
    auto done=std::make_shared<QPromise<void>>();
    watcher->setFuture(done->future());
    QThreadPool::globalInstance()->start([batch,done] {
        done->start();
        // Due raccolte simultanee limitano il picco di B-rep e mesh temporanee.
        QThreadPool pool;
        pool.setMaxThreadCount(2);
        for (auto &job:batch->jobs) pool.start([&job] {
            try {
                ForgeCad::Kernel::PrecisionScope scope(job.state.calculationAccuracy);
                job.error=job.build(job.state);
            } catch (const std::exception &e) { job.error=QString::fromUtf8(e.what()); }
            catch (...) { job.error="Rigenerazione non riuscita"; }
        });
        pool.waitForDone();
        const auto &last=batch->jobs.back();
        if (batch->pick && last.error.isEmpty()) {
            const auto &body=last.state.extrusions.at(last.selected);
            try {
                ForgeCad::Kernel::PrecisionScope scope(last.state.calculationAccuracy);
                batch->pick=body.forgeBody && ForgeCad::forgePickFace(*body.forgeBody,batch->origin,
                    batch->direction,batch->hit,body.display.rayIndex.get());
            } catch (...) { batch->pick=false; } // La selezione è facoltativa.
        }
        done->finish();
    });
}

void CadViewport::moveFlexibleDrag(ForgeCad::AssemblyMotion motion,bool moved,bool commit) {
    using namespace ForgeCad;
    const int handle=assemblyDrag_.handle;
    const int selected=assemblyDrag_.index;
    const auto d=assemblyDrag_.flexible;
    if (commit) { assemblyDrag_={}; unsetCursor(); }
    if (!commit) clearPreview();
    const auto cleanup=qScopeGuard([&]{ if (commit && !assemblyBatch_) clearPreview(); });
    if (!moved || (motion.driverDegrees==0 && norm(motion.translation)==0 && norm(motion.rotation)==0)) return;
    try {
        auto child=d->source;
        auto config=d->config;
        const bool fast=!commit && !d->pieces.isEmpty();
        auto body=child.extrusions.at(d->member);
        Kernel::Transform3 delta;
        auto &mate=body.move.mate;
        motion.translation=d->inverse.applyToVector(motion.translation);
        motion.rotation=d->inverse.applyToVector(motion.rotation);
        QString error,status=body.name;
        if (mate.kind==MateKind::None) {
            auto &pose=config.poses[body.featureId];
            pose.capture(body);
            delta=Kernel::Transform3::translation(motion.translation);
            const double angle=norm(motion.rotation);
            if (angle>1e-12) delta=Kernel::Transform3::rotation(d->pivot,motion.rotation/angle,angle);
            pose.freePose=delta*pose.freePose;
            status+=" · 6 GDL";
        } else if (mate.kind==MateKind::ClosedChain) {
            if (mate.chainAngles.isEmpty() || !motion.driverDegrees) return;
            int driver=0;
            for (int k=0;k<mate.chainAngles.size();++k)
                if (mate.refs.at(2*k+2).index==body.firstBody) driver=k;
            const double angle=mate.chainAngles.at(driver)+motion.driverDegrees;
            mate.chainAngles[driver]=angle;
            if (!fast) for (int i:d->tips) {
                auto link=child.extrusions.at(i);
                auto &other=link.move.mate;
                if (!sameChain(mate,other)) continue;
                other.chainAngles[driver]=angle;
                config.poses[link.featureId].capture(link);
            }
            status+=QStringLiteral(" · %1 GDL · %2°").arg(mate.chainAngles.size()).arg(angle);
        } else {
            AssemblyFreedom freedom;
            Kernel::Transform3 pose;
            mate.legacyDirect=false;
            if (handle>=3 && mate.kind==MateKind::Cam) motion.rotation={};
            if (!solveAssembly(mate,body.firstBody,d->member,child.sketches,child.extrusions,pose,&error,freedom,&motion)) {
                showStatus(error);
                return;
            }
            if (!d->pieces.isEmpty()) delta=pose*d->initialInverse.value(d->member);
            status+=" · "+freedom.text();
            Flexible::Pose before,after;
            before.capture(d->source.extrusions.at(d->member));
            after.capture(body);
            if (before.slide==after.slide && before.spin==after.spin && before.driver==after.driver) {
                showStatus(status);
                return;
            }
            config.poses[body.featureId]=after;
        }
        if (fast) {
            ClosedChainSolution chain;
            if (mate.kind==MateKind::ClosedChain) {
                error=solveClosedChain(mate,d->member,child.sketches,child.extrusions,chain);
                if (!error.isEmpty()) { showStatus(error); return; }
            }
            const auto world=d->inverse.inverted();
            QVector<BodyDisplay> displays;
            auto *models=bgfxSurface_ ? &preview_.assemblyModels : nullptr;
            for (auto it=d->pieces.cbegin();it!=d->pieces.cend();++it) {
                if (it.key()<0) {
                    displays.append(it.value());
                    if (models) models->append(QMatrix4x4());
                    continue;
                }
                if (mate.kind==MateKind::ClosedChain) {
                    const int slot=chain.links.indexOf(child.extrusions.at(it.key()).firstBody);
                    if (slot<0) { showStatus("Asta non disponibile."); return; }
                    delta=chain.poses.at(slot)*d->initialInverse.value(it.key());
                }
                if (handle>=0 && it.key()==d->member) {
                    const auto p=world.applyToPoint(delta.applyToPoint(d->pivot));
                    assemblyDrag_.pivot=QVector3D(p.x(),p.y(),p.z());
                }
                displays.append(assemblyDisplay(it.value(),world*delta*d->inverse,models));
            }
            preview_.key="flexible-motion";
            preview_.replaced={assemblyDrag_.index};
            preview_.definition.feature=BodyFeature::Transform;
            preview_.valid=preview_.sceneResult=true;
            preview_.display=displays.takeFirst();
            preview_.additionalDisplays=std::move(displays);
            showStatus(status);
            update();
            return;
        }
        auto compose=[d,child,config](DocumentState &next,QVector<int> &changed,bool worker) mutable -> QString {
            auto error=evaluateInstance(child,d->tips,config,{},worker);
            if (!error.isEmpty()) return error;
            const auto &root=next.extrusions.at(d->base);
            Kernel::BodyHistory history;
            auto part=collectInstance(root.name,child,d->tips,config,history);
            // Nessuna mutazione del documento attivo prima del successo dell'intera risalita.
            for (auto it=d->parents.crbegin();it!=d->parents.crend();++it) {
                auto parent=it->state;
                auto outer=it->config;
                const auto &link=it->state.extrusions.at(it->imported);
                outer.nested.insert(link.featureId,{LinkedPart::read(link.importData).document,config.encode()});
                QVector<int> updated;
                error=replaceInstances(parent,link.importSource,{part},updated,{},it->imported);
                if (error.isEmpty()) error=evaluateInstance(parent,it->tips,outer,updated,worker);
                if (!error.isEmpty()) return link.name+" · "+error;
                LinkedTopology::updateAnchors(parent.extrusions,updated);
                Kernel::BodyHistory nestedHistory;
                part=collectInstance(link.name,parent,it->tips,outer,nestedHistory);
                config=std::move(outer);
            }
            error=replaceInstances(next,root.importSource,{part},changed,{},d->base);
            return error;
        };
        auto next=documentState();
        const auto eligible=[](const DocumentState &state,const QVector<int> &tips,
                               const Flexible::Configuration &poses,QVector<int> seeds) {
            for (int i:tips) {
                const auto &b=state.extrusions.at(i);
                if (poses.poses.contains(b.featureId) && b.move.mate.kind!=MateKind::None) seeds.append(i);
            }
            return canRebuildAssembly(state,seeds);
        };
        if (commit && isVisible() && canRebuildAssembly(next,{d->base})
            && eligible(child,d->tips,config,{}) && std::all_of(d->parents.cbegin(),d->parents.cend(),
                [&](const auto &parent){return eligible(parent.state,parent.tips,parent.config,{parent.imported});})) {
            const auto world=d->inverse.inverted();
            const auto point=world.applyToPoint(delta.applyToPoint(d->pivot));
            std::optional<QVector3D> pivot;
            if (handle>=0 && !d->pieces.isEmpty() && mate.kind!=MateKind::ClosedChain) pivot=QVector3D(point.x(),point.y(),point.z());
            queueAssemblyBuild(selected,d->base,[compose,d,selected,delta,world,quality=tessellationQuality_]
                               (DocumentState &state) mutable -> QString {
                const auto previous=state.extrusions.at(selected);
                QVector<int> changed;
                auto issue=compose(state,changed,true);
                if (!issue.isEmpty() || changed.isEmpty()) return issue.isEmpty() ? QStringLiteral("Posa invariata") : issue;
                issue=rebuildAssemblyHistory(state,changed,quality,selected);
                if (!issue.isEmpty()) return issue;
                LinkedTopology::updateAnchors(state.extrusions,changed);
                auto &tip=state.extrusions[selected];
                if (!d->movingFaces.isEmpty() && d->parents.isEmpty() && previous.forgeBody && tip.forgeBody
                    && sameTopology(*previous.forgeBody,*tip.forgeBody))
                    reuseRigidDisplay(*d,world*delta*d->inverse,previous,tip);
                if (tip.display.vertices.isEmpty()) tessellateGeometry(tip,quality,tip.display);
                return {};
            },pivot);
            return;
        }
        QVector<int> changed;
        error=compose(next,changed,false);
        if (!error.isEmpty() || changed.isEmpty()) { showStatus(error); return; }
        // next deriva dalla storia attiva già risolta. Ricalcolare l'intero
        // documento duplicherebbe B-rep e mesh di tutti i fratelli per ogni undo.
        QVector<bool> dirty(next.extrusions.size(),false);
        for (int i:changed) dirty[i]=true;
        CadViewport staged;
        staged.tessellationQuality_=tessellationQuality_;
        staged.geometryOnly_=true;
        staged.setAssemblyDocument(true);
        staged.restoreDocument(std::move(next));
        // La base importata è appena stata composta e registrata. Propaga
        // le dipendenze senza rileggere il suo stesso payload binario.
        staged.regenerateFrom(d->base+1,std::move(dirty),{});
        for (const auto &out:staged.extrusions())
            if (!out.suppressed && !out.error.isEmpty()) {
                showStatus(out.name+" · "+out.error);
                return;
            }
        if (commit) {
            auto result=staged.currentDocument();
            LinkedTopology::updateAnchors(result.extrusions,changed);
            if (!d->movingFaces.isEmpty() && d->parents.isEmpty() && selected>=0 &&
                selected<result.extrusions.size() && selected<extrusions_.size() &&
                extrusions_.at(selected).forgeBody && result.extrusions.at(selected).forgeBody &&
                sameTopology(*extrusions_.at(selected).forgeBody,*result.extrusions.at(selected).forgeBody)) {
                reuseRigidDisplay(*d,d->inverse.inverted()*delta*d->inverse,
                                  extrusions_.at(selected),result.extrusions[selected]);
            }
            // Mantieni l'origine sulla faccia scelta solo se il percorso è rimasto stabile.
            const bool follow=handle>=0 && !d->pieces.isEmpty() && mate.kind!=MateKind::ClosedChain;
            recordUndo();
            restoreDocument(std::move(result));
            if (follow && selected<extrusions_.size() && isBodyDrawn(selected)) {
                const auto p=d->inverse.inverted().applyToPoint(delta.applyToPoint(d->pivot));
                const auto pivot=QVector3D(p.x(),p.y(),p.z());
                FaceHit hit;
                if (pickBodyFace(selected,projectWorldPoint(pivot).toPoint(),hit) && hit.face==assemblyGizmo_.face) {
                    selectObject(SceneObjectKind::Extrusion,selected);
                    selectedFace_={selected,hit};
                    assemblyGizmo_.source=extrusions_.at(selected).forgeBody;
                    assemblyGizmo_.pivot=pivot;
                }
            }
        } else {
            const auto impacted=withDependentBodies({d->base});
            QVector<int> visible;
            for (int i:resultBodiesBefore(-1))
                if (impacted.contains(i) && isBodyDrawn(i)) visible.append(i);
            if (visible.isEmpty()) return;
            staged.geometryOnly_=false;
            staged.ensureBodyDisplays(visible);
            preview_.key="flexible";
            preview_.replaced=visible;
            preview_.definition.feature=BodyFeature::Transform;
            preview_.sceneResult=true;
            preview_.valid=true;
            preview_.display=staged.extrusions().at(visible.first()).display;
            for (int i:visible.mid(1)) preview_.additionalDisplays.append(staged.extrusions().at(i).display);
            update();
        }
        showStatus(status);
    } catch (const std::exception &e) { showStatus(QString::fromUtf8(e.what())); }
}

bool CadViewport::canRefreshLinkedParts() const {
    return !assemblyBatch_ && assemblyDocument_ && !documentReadOnly_ && !sketchMode_ && recoverySnapshotReady()
        && assemblyDrag_.index < 0 && !refPicking_ && !edgePicking_ && preview_.key.isEmpty()
        && !hasPendingSketchChanges() && historyPosition()==extrusions_.size();
}

QString CadViewport::refreshLinkedPart(const QString &path, int &updated, QSet<QString> *dependencies) {
    using namespace ForgeCad;
    updated = 0;
    if (flexibleSource_ && !flexibleSource_->pending &&
        (flexibleSource_->stamps.contains(path) || !flexibleSource_->valid())) flexibleSource_.reset();
    if (!canRefreshLinkedParts()) return QStringLiteral("Aggiornamento sospeso durante la modifica o in sola lettura.");
    try {
        LinkTraversal traversal{{documentVersion().documentId},dependencies,{}};
        QVector<ImportedPart> parts;
        auto cache=std::make_shared<FlexibleSourceCache>();
        cache->root=path;
        cache->owner=documentVersion().documentId;
        traversal.loading=cache.get();
        auto error=readSolids(path,traversal,parts);
        if (!error.isEmpty()) return error;
        auto next=documentState();
        QVector<int> changed;
        error=replaceInstances(next,path,parts,changed,traversal);
        if (!error.isEmpty()) return error;
        if (cache->history && cache->valid()) {
            cache->models=std::move(traversal.models);
            for (const auto &body:std::as_const(next.extrusions)) {
                if (body.importSource!=path || !body.importData.startsWith("FBR4")) continue;
                const auto config=Flexible::Configuration::read(body.importData);
                if (config.poses.isEmpty() && config.nested.isEmpty()) {
                    cache->verifiedImport=body.importData;
                    break;
                }
            }
            AssemblyLoader::remember(*this,cache);
        }
        if (changed.isEmpty()) return {};
        // Rigenera una sola volta per file. Nessuna modifica al documento
        // attivo se anche un solo vincolo non si risolve.
        invalidateHistoryCaches(next,changed);
        CadViewport staged;
        staged.tessellationQuality_ = tessellationQuality_;
        staged.loadDocument(std::move(next));
        for (const auto &body : staged.extrusions())
            if (!body.suppressed && !body.error.isEmpty())
                return QStringLiteral("%1 · %2").arg(body.name,body.error);
        auto result = staged.currentDocument();
        LinkedTopology::updateAnchors(result.extrusions,changed);
        recordUndo();
        restoreDocument(std::move(result));
        updated = int(changed.size());
        return {};
    } catch (const std::exception &e) {
        return QString::fromUtf8(e.what());
    }
}

namespace ForgeCad {
// Il lettore completo usa una vista di lavoro Qt e non può vivere su un
// thread del pool. Un processo senza finestre restituisce solo le impronte
// delle geometrie risolte, comprese le identità e le tabelle topologiche.
int inspectLinkedPart(const QString &path) {
    try {
        LinkTraversal traversal{};
        QVector<ImportedPart> parts;
        if (!readSolids(path,traversal,parts).isEmpty()) return 1;
        QTextStream out(stdout);
        for (const auto &part:parts)
            out<<QCryptographicHash::hash(part.data,QCryptographicHash::Sha256).toHex()<<Qt::endl;
        return 0;
    } catch (...) { return 1; }
}

namespace {
// Un salvataggio atomico sostituisce il file osservato. Riarmare il watcher
// e controllare anche la data permette di rilevare ripristini e rinomine.
class PartMonitor final : public QObject {
    QMainWindow *window;
    CadViewport *view;
    QLabel *notice;
    QFileSystemWatcher watcher;
    QTimer timer;
    QHash<QString,QPair<QDateTime,qint64>> checked;
    QHash<QString,QSet<QString>> sources;
    QMap<QString,QString> failures;
    QUuid document;
    bool busy = false;
    QProcess inspector;
    QSet<QString> reload;

    void inspect(const QString &path) {
        const auto id=document;
        const auto stamp=FlexibleSourceCache::stamp(path);
        if (!watcher.files().contains(path)) watcher.addPath(path);
        busy=true;
        const auto finish=[this,id,path,stamp](bool success) {
            inspector.disconnect(this);
            busy=false;
            const auto hashes=inspector.readAllStandardOutput().split('\n');
            if (id!=view->documentVersion().documentId || stamp!=FlexibleSourceCache::stamp(path)) return;
            for (const auto &body:view->extrusions()) {
                if (body.importSource!=path || !LinkedPart::linked(body.importData)) continue;
                if (!success || !hashes.contains(QCryptographicHash::hash(body.importData,QCryptographicHash::Sha256).toHex())) {
                    // File realmente modificato o non leggibile: il percorso
                    // ordinario mantiene diagnostica e riassociazione dei vincoli.
                    reload.insert(path);
                    return;
                }
            }
            sources[path]={path};
            QFileInfo file(path);
            checked[path]={file.lastModified(),file.size()};
        };
        connect(&inspector,&QProcess::finished,this,[finish](int code,QProcess::ExitStatus status){
            finish(code==0 && status==QProcess::NormalExit);
        });
        connect(&inspector,&QProcess::errorOccurred,this,[finish](QProcess::ProcessError e){
            if (e==QProcess::FailedToStart) finish(false);
        });
        auto env=QProcessEnvironment::systemEnvironment();
        env.insert("QT_QPA_PLATFORM","offscreen");
        inspector.setProcessEnvironment(env);
        inspector.start(QCoreApplication::applicationFilePath(),{"--inspect-linked-part",path});
    }
public:
    PartMonitor(QMainWindow *w, CadViewport *v, QLabel *label, QAction *manual)
        : QObject(w), window(w), view(v), notice(label) {
        connect(&watcher,&QFileSystemWatcher::fileChanged,this,[this](const QString &file){ checked.remove(file); });
        connect(&timer,&QTimer::timeout,this,[this]{ check(false); });
        connect(manual,&QAction::triggered,this,[this]{ check(true); });
        timer.start(900);
    }

    void check(bool force) {
        if (busy || (!view->assemblyDocument() && document.isNull())) return;
        if (document!=view->documentVersion().documentId || !view->assemblyDocument()) {
            document=view->assemblyDocument() ? view->documentVersion().documentId : QUuid{};
            checked.clear();
            reload.clear();
            sources.clear();
            failures.clear();
            if (!watcher.files().isEmpty()) watcher.removePaths(watcher.files());
            notice->hide();
        }
        if (!view->canRefreshLinkedParts() || QApplication::activeModalWidget()) {
            if (force) window->statusBar()->showMessage("Aggiornamento sospeso. Verifica accesso e posizione nella storia.",6000);
            return;
        }
        QScopedValueRollback<bool> guard(busy,true);
        QSet<QString> paths;
        for (const auto &body : view->extrusions())
            if (body.feature==BodyFeature::Imported && LinkedPart::linked(body.importData))
                paths.insert(body.importSource);
        for (const auto &path:sources.keys()) if (!paths.contains(path)) {
            sources.remove(path);
            failures.remove(path);
        }
        // Un file foglia può contribuire a più sottoassiemi. Calcolare prima
        // l'insieme dei file cambiati, poi notificare tutte le radici.
        const auto stamp=[](const QString &path) {
            const QFileInfo file(path);
            return qMakePair(file.lastModified(),file.size());
        };
        QSet<QString> dirty;
        for (const auto &files:std::as_const(sources)) for (const auto &file:files)
            if (!checked.contains(file) || checked.value(file)!=stamp(file)) dirty.insert(file);
        QString pending;
        int total=0;
        for (const auto &path:paths) {
            if (!force && AssemblyLoader::waiting(*view,path)) continue;
            if (!force && !sources.contains(path) && AssemblyLoader::current(*view,path)) {
                sources[path]={path};
                continue;
            }
            if (!force && qApp->property("linkedPartInspector").toBool() && !sources.contains(path) && !reload.contains(path)
                && QFileInfo(path).suffix().compare(kDocumentSuffix,Qt::CaseInsensitive)==0) {
                if (pending.isEmpty()) pending=path;
                continue;
            }
            reload.remove(path);
            if (!force && sources.contains(path) && !sources.value(path).intersects(dirty)) continue;
            QSet<QString> files{path};
            int updated=0;
            const auto error=view->refreshLinkedPart(path,updated,&files);
            if (error.isEmpty()) failures.remove(path);
            else failures[path]=QFileInfo(path).fileName()+" · "+error;
            sources[path]=files;
            total+=updated;
        }
        QSet<QString> active;
        for (const auto &files:std::as_const(sources)) active.unite(files);
        for (const auto &file:watcher.files()) if (!active.contains(file)) watcher.removePath(file);
        for (const auto &file:checked.keys()) if (!active.contains(file)) checked.remove(file);
        for (const auto &file:active) if (dirty.contains(file) || !checked.contains(file)) {
            checked.insert(file,stamp(file));
            if (QFileInfo(file).isFile() && !watcher.files().contains(file)) watcher.addPath(file);
        }
        if (!pending.isEmpty()) {
            inspect(pending);
            guard.commit();
        }
        notice->setVisible(!failures.isEmpty());
        if (!failures.isEmpty())
            notice->setText(QStringLiteral("Conservata l’ultima geometria valida.\n")+failures.values().join('\n'));
        if (total || force) window->statusBar()->showMessage(
            QStringLiteral("Istanze aggiornate · %1    File con errori · %2").arg(total).arg(failures.size()),7000);
    }
};
}

void closedChainDialog(QMainWindow *window, CadViewport *view, int edited) {
    const bool create = edited < 0;
    const auto available = view->resultBodiesBefore(-1);
    if (create && available.size() < 4) {
        QMessageBox::information(window,"Catena chiusa","Inserisci almeno quattro solidi, un telaio e tre aste.");
        return;
    }
    AssemblyMate chain;
    if (create) {
        chain.kind = MateKind::ClosedChain;
        chain.refs.resize(8);
        chain.chainAngles = {45};
    } else chain = view->extrusions().at(edited).move.mate;
    FunctionDialogPanel dialog(window);
    dialog.setWindowTitle("Catena chiusa · cerniere piane");
    dialog.setSizeIdentity("closedChain");
    auto *form = dialog.createScrollableForm();
    auto *hint = new QLabel(create ? "Scegli i due perni sul telaio, poi ingresso e uscita di ogni asta in ordine. Usa vertici o assi di fori."
                                    : "Gli angoli sono misurati rispetto alla linea tra i perni del telaio.", &dialog);
    hint->setWordWrap(true);
    form->addRow(hint);
    auto *count = new QSpinBox(&dialog);
    count->setRange(3,12);
    count->setValue(int(chain.chainAngles.size())+2);
    count->setEnabled(create);
    form->addRow("Aste mobili",count);
    auto *plane = new QComboBox(&dialog);
    plane->addItems({"XY","XZ","YZ"});
    plane->setCurrentIndex(chain.chainPlane);
    form->addRow("Piano del moto",plane);
    auto *pins = new QListWidget(&dialog);
    pins->setObjectName("chainPins");
    pins->setMinimumSize(260,145);
    form->addRow(pins);
    auto *pick = new QPushButton("Seleziona perno",&dialog);
    pick->setIcon(commandIcon("matePoints"));
    pick->setVisible(create);
    if (create) form->addRow(pick);
    auto *flip = new QCheckBox("Altra configurazione di chiusura",&dialog);
    flip->setChecked(chain.reverse);
    form->addRow(flip);
    QVector<ExpressionSpinBox *> angles;
    for (int i = 0; i < 10; ++i) {
        auto *angle = new ExpressionSpinBox(&dialog);
        angle->setRange(-1e6,1e6);
        angle->setDecimals(6);
        angle->setLengthMeasurement(false);
        angle->setSuffix(" °");
        angle->setValue(chain.chainAngles.value(i));
        form->addRow(QStringLiteral("Angolo asta %1").arg(i+1),angle);
        form->setRowVisible(angle,i < chain.chainAngles.size());
        angles.append(angle);
    }
    auto *status = new FunctionMessage(&dialog);
    form->addRow(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,&dialog);
    form->addRow(buttons);
    int picking = -1;
    const auto refresh = [&] {
        view->clearPreview();
        const int row = pins->currentRow();
        pins->clear();
        QVector<GeometryRef> marks;
        for (int i = 0; i < chain.refs.size(); ++i) {
            const auto &r = chain.refs[i];
            QString label = i < 2 ? QStringLiteral("Telaio") : QStringLiteral("Asta %1").arg(i/2);
            label += i%2 ? " B · " : " A · ";
            if (r.kind >= 0) marks.append(r);
            pins->addItem(label + (r.kind < 0 ? "Seleziona…" : geometryRefText(r,view->sketches(),view->extrusions())));
        }
        pins->setCurrentRow(picking >= 0 ? picking : qBound(0,row,pins->count()-1));
        view->setReferenceMarks(marks);
        QString error;
        if (picking >= 0) error = pins->currentItem()->text();
        else if (marks.size() < chain.refs.size()) error = "Completa i perni mancanti.";
        else error = view->positionClosedChain(chain,edited,true);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(error.isEmpty());
        status->setText(error.isEmpty() ? QStringLiteral("Catena chiusa · %1 GDL · anteprima pronta").arg(chain.chainAngles.size()) : error);
    };
    const auto start = [&](int row) {
        if (!create || row < 0 || row >= chain.refs.size()) return;
        view->cancelReferencePick();
        const auto error = view->beginReferencePick(DatumRolePoint | DatumRoleFace | kChainPinRole,-1);
        picking = error.isEmpty() ? row : -1;
        refresh();
        if (!error.isEmpty()) status->setText(error);
    };
    QObject::connect(count,&QSpinBox::valueChanged,&dialog,[&](int n) {
        chain.refs.resize(2*n+2);
        chain.chainAngles.resize(n-2);
        for (int i = 0; i < angles.size(); ++i) {
            form->setRowVisible(angles[i],i < n-2);
            if (i < n-2) chain.chainAngles[i] = angles[i]->value();
        }
        if (picking >= chain.refs.size()) { view->cancelReferencePick(); picking = -1; }
        refresh();
    });
    QObject::connect(plane,&QComboBox::currentIndexChanged,&dialog,[&](int i) { chain.chainPlane = i; refresh(); });
    QObject::connect(flip,&QCheckBox::toggled,&dialog,[&](bool on) { chain.reverse = on; refresh(); });
    for (int i = 0; i < angles.size(); ++i)
        QObject::connect(angles[i],&QDoubleSpinBox::valueChanged,&dialog,[&,i](double a) {
            if (i < chain.chainAngles.size()) { chain.chainAngles[i] = a; refresh(); }
        });
    QObject::connect(pick,&QPushButton::clicked,&dialog,[&] { start(pins->currentRow()); });
    QObject::connect(pins,&QListWidget::itemDoubleClicked,&dialog,[&](QListWidgetItem *item) { start(pins->row(item)); });
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    runFunctionPanel(window,view,dialog,form,buttons,[&] { return view->positionClosedChain(chain,edited,false); },[&] {
        view->setReferencePickCallback([&](bool picked, GeometryRef r) {
            const int slot = picking;
            picking = -1;
            if (slot < 0 || !picked) return refresh();
            ResolvedRef resolved;
            QString why;
            if ((r.kind != 3 && r.kind != 5) || !available.contains(r.index) || !view->extrusions().at(r.index).solid
                || !resolveGeometryRef(r,int(view->extrusions().size()),view->sketches(),view->extrusions(),resolved,&why)
                || (!resolved.hasPoint && !resolved.hasLine)) {
                start(slot);
                status->setText("Seleziona il vertice di un solido o una faccia cilindrica.");
                return;
            }
            if (slot%2 && chain.refs[slot-1].kind >= 0 && chain.refs[slot-1].index != r.index) {
                start(slot);
                status->setText("Scegli il secondo perno sullo stesso componente.");
                return;
            }
            chain.refs[slot] = r;
            for (int i = 0; i < chain.refs.size(); ++i) if (chain.refs.at(i).kind < 0) return start(i);
            refresh();
        });
        if (create) start(0); else refresh();
    });
    view->cancelReferencePick();
    view->setReferencePickCallback(nullptr);
    view->setReferenceMarks({});
    view->clearPreview();
}

static QIcon mateIcon(MateKind kind) {
    static const char *names[]={"","matePlanes","matePoints","matePointPlane","mateCoaxial",
                                "mateScrew","mateSlot","mateCam","mateChain","mateCoincident","mateFixed"};
    return commandIcon(names[int(kind)]);
}

static void openMate(QMainWindow *window,CadViewport *view,AssemblyMate mate) {
    if (!view->assemblyDocument() || view->documentReadOnly()) return;
    ExtrusionObject definition;
    definition.feature=BodyFeature::Transform;
    definition.name=mateMode(mate.kind).name+" "+QString::number(view->extrusions().size()+1);
    if (!mate.refs.isEmpty()) {
        const auto first=mate.refs.first();
        const auto tips=view->resultBodiesBefore(-1);
        for (const auto &ref:std::as_const(mate.refs))
            if (!tips.contains(ref.index) || view->extrusions().at(ref.index).featureId!=ref.featureId) {
                window->statusBar()->showMessage("Selezione cambiata. Ripeti la scelta dei riferimenti.",5000);
                return;
            }
        definition.firstBody=first.index;
        definition.plane=view->extrusions().at(first.index).plane;
    }
    definition.move.mate=std::move(mate);
    transformDialog(window,view,definition.name,-1,definition,[view](const ExtrusionObject &body) {
        return view->createBody(body,{body.firstBody});
    });
}

// Il primo riferimento è sempre del padre. Il solver deve partire con i sei
// gradi liberi della nuova istanza, anche se il padre è fissato o vincolato.
static QVector<AssemblyMate> copyOptions(const GeometryRef &first,const GeometryRef &target,
                                         const QVector<ExtrusionObject> &bodies) {
    if (first.index<0 || first.index>=bodies.size() || target.index<0 || target.index>=bodies.size() ||
        !bodies.at(first.index).solid || !bodies.at(target.index).solid) return {};
    QVector<ExtrusionObject> pair(2);
    auto a=first,b=target;
    a.index=0;
    b.index=1;
    for (int i=0;i<2;++i) {
        const auto &source=bodies.at(i ? target.index : first.index);
        pair[i].forgeBody=source.forgeBody;
        pair[i].featureId=source.featureId;
        pair[i].modelBodyId=i+1;
    }
    QVector<AssemblyMate> result;
    for (auto option:suggestedMates(a,b,{},pair)) {
        if (option.refs.first().index!=0 || mateMode(option.kind).roles.size()!=2) continue;
        option.refs={first,target};
        result.append(option);
    }
    return result;
}

QString AssemblyLoader::copy(CadViewport &view,AssemblyMate mate) {
    if (!view.canRefreshLinkedParts() || mate.refs.size()!=2) return "Copia non disponibile in questo stato.";
    const auto tips=view.resultBodiesBefore(-1);
    for (const auto &ref:std::as_const(mate.refs))
        if (!tips.contains(ref.index) || view.extrusions_.at(ref.index).featureId!=ref.featureId)
            return "Selezione cambiata. Ripeti la scelta dei riferimenti.";
    const int source=mate.refs.first().index;
    view.ensureBodyDisplay(source);
    const auto &parent=view.extrusions_.at(source);
    if (!parent.solid || !parent.forgeBody) return "Seleziona un solido da copiare.";
    const int index=view.extrusions_.size();
    ExtrusionObject instance;
    instance.name=QStringLiteral("Copia %1 · %2").arg(index+1).arg(parent.name);
    instance.feature=BodyFeature::Transform;
    instance.firstBody=source;
    instance.plane=parent.plane;
    instance.move.copy=true;
    instance.move.axis={};
    instance.visible=false;
    assignCreationFeatureId(instance,view.extrusions_);
    instance.forgeBody=parent.forgeBody;
    instance.solid=true;
    instance.display=parent.display;
    mate.refs[0].index=index;
    mate.refs[0].featureId=instance.featureId;
    ExtrusionObject placed;
    placed.feature=BodyFeature::Transform;
    placed.name=mateMode(mate.kind).name+" "+QString::number(index+2);
    placed.firstBody=index;
    placed.plane=parent.plane;
    placed.move.mate=std::move(mate);
    const auto version=view.documentVersion();
    const auto *revision=view.extrusions_.constData();
    auto bodies=view.extrusions_;
    bodies.append(instance);
    const auto sketches=view.sketches_;
    const int quality=view.tessellationQuality_;
    view.runWhileResponsive([&] { buildBody(placed,index+1,sketches,bodies,quality); });
    if (!view.canRefreshLinkedParts() || view.documentVersion().documentId!=version.documentId ||
        view.extrusions_.constData()!=revision || view.tessellationQuality_!=quality)
        return "Documento cambiato durante la copia. Ripeti la selezione.";
    if (!placed.forgeBody) return placed.error.isEmpty() ? QStringLiteral("Posizionamento non riuscito.") : placed.error;
    // Pubblica entrambi gli stadi con un solo Annulla, senza nascondere il padre.
    view.recordUndo();
    bodies.append(std::move(placed));
    view.extrusions_=std::move(bodies);
    view.selection_={SceneObjectKind::Extrusion,index+1,-1};
    view.hover_={};
    view.documentChanged();
    return {};
}

static void quickMatePick(QMainWindow *window,CadViewport *view,GeometryRef first={},bool copy=false,
                          bool repeat=false,double previousOffset=0,bool previousFlip=false) {
    const auto id=view->documentVersion().documentId;
    const auto error=view->beginReferencePick(kAssemblyPickRole | DatumRolePoint | DatumRoleLine | DatumRoleFace,-1);
    if (!error.isEmpty()) {window->statusBar()->showMessage(error,5000);return;}
    view->setProperty("quickMatePicking",true);
    window->statusBar()->showMessage(first.kind<0 ? "Scegli una faccia, un bordo o un vertice del componente mobile."
                                                   : "Scegli un elemento del secondo componente. Esc annulla.");
    if (copy) window->statusBar()->showMessage(first.kind<0
        ? "Copia rapida · scegli una faccia, un bordo o un vertice del componente da copiare."
        : "Copia rapida · scegli la destinazione. Esc per terminare.");
    view->setReferencePickCallback([=](bool picked,GeometryRef ref) {
        view->setProperty("quickMatePicking",false);
        view->setReferencePickCallback(nullptr);
        view->setReferenceMarks({});
        window->statusBar()->clearMessage();
        if (!picked || !view->assemblyDocument() || view->documentReadOnly() || id!=view->documentVersion().documentId) return;
        if (first.kind<0) {
            view->setReferenceMarks({ref});
            quickMatePick(window,view,ref,copy);
            return;
        }
        const auto options=copy ? copyOptions(first,ref,view->extrusions())
                                : suggestedMates(first,ref,view->sketches(),view->extrusions());
        if (options.isEmpty()) {
            view->setReferenceMarks({first});
            quickMatePick(window,view,first,copy,repeat,previousOffset,previousFlip);
            window->statusBar()->showMessage(copy ? "Coppia incompatibile. Scegli un altro appoggio per la copia." : "Coppia incompatibile. Scegli un altro elemento su un componente diverso.");
            return;
        }
        view->setReferenceMarks({first,ref});
        auto *popup=new CadMenu(view);
        popup->setObjectName(copy ? "quickCopyMenu" : "quickMateMenu");
        popup->setAttribute(Qt::WA_DeleteOnClose);
        QObject::connect(popup,&QMenu::aboutToHide,view,[view]{view->setReferenceMarks({});});
        ExpressionSpinBox *distance=nullptr;
        QCheckBox *flip=nullptr,*again=nullptr;
        if (copy) {
            auto *settings=new QWidgetAction(popup);
            auto *panel=new QWidget(popup);
            setDisplayLengthUnit(view->lengthUnit(),panel);
            auto *form=new QFormLayout(panel);
            form->setContentsMargins(10,6,10,6);
            const auto kind=options.first().kind;
            if (kind==MateKind::Coincident || kind==MateKind::PointPlane) {
                distance=new ExpressionSpinBox(panel);
                distance->setObjectName("copyDistance");
                distance->setRange(-1e6,1e6);
                distance->setDecimals(6);
                distance->setValue(previousOffset);
                form->addRow("Distanza",distance);
            }
            if (kind==MateKind::Coincident || kind==MateKind::Coaxial) {
                flip=new QCheckBox(kind==MateKind::Coincident ? "Normali opposte" : "Assi opposti",panel);
                flip->setChecked(repeat ? previousFlip : options.first().reverse);
                form->addRow(flip);
            }
            again=new QCheckBox("Ripeti sulla prossima destinazione",panel);
            again->setObjectName("repeatCopy");
            again->setChecked(repeat);
            form->addRow(again);
            settings->setDefaultWidget(panel);
            popup->addAction(settings);
            popup->addSeparator();
        }
        for (const auto &mate:options) {
            QString label=mateMode(mate.kind).name;
            if (mate.refs.first().index!=first.index) label+=" · muovi il secondo";
            if (mateMode(mate.kind).roles.size()>2) label+=" · scegli il terzo riferimento";
            auto *action=popup->addAction(mateIcon(mate.kind),copy ? "Copia · "+label : label+"…");
            action->setData(int(mate.kind));
            QObject::connect(action,&QAction::triggered,popup,[=] {
                auto selected=mate;
                if (distance) { distance->interpretText(); selected.offset=distance->value(); }
                if (flip) selected.reverse=flip->isChecked();
                const bool more=again && again->isChecked();
                QTimer::singleShot(0,view,[=] {
                    if (view->documentVersion().documentId!=id || !window->property("assemblyWorkspace").toBool()) return;
                    if (!copy) return openMate(window,view,selected);
                    const auto error=AssemblyLoader::copy(*view,selected);
                    if (!error.isEmpty()) window->statusBar()->showMessage(error,6000);
                    else if (more && view->canRefreshLinkedParts()) {
                        view->setReferenceMarks({first});
                        quickMatePick(window,view,first,true,true,selected.offset,selected.reverse);
                    }
                });
            });
        }
        popup->popup(QCursor::pos()+QPoint(12,12));
    });
}

static void toggleFixed(QMainWindow *window,CadViewport *view) {
    if (!view->canRefreshLinkedParts()) return;
    const auto selection=view->selection();
    const int i=selection.index;
    if (selection.kind!=SceneObjectKind::Extrusion || !view->resultBodiesBefore(-1).contains(i)) {
        window->statusBar()->showMessage("Seleziona il componente da fissare o sbloccare.",5000);
        return;
    }
    const auto &body=view->extrusions().at(i);
    QString error;
    if (body.move.mate.kind==MateKind::Fixed) {
        error=view->setFeatureSuppressed(i,!body.suppressed);
    } else if (body.move.mate.kind==MateKind::ClosedChain) {
        error="La catena chiusa governa questa asta. Fissa il telaio.";
    } else {
        ExtrusionObject lock;
        lock.name="Fisso · "+body.name;
        lock.feature=BodyFeature::Transform;
        lock.firstBody=i;
        lock.plane=body.plane;
        lock.move.mate.kind=MateKind::Fixed;
        error=view->createBody(lock,{i});
    }
    if (!error.isEmpty()) window->statusBar()->showMessage(error,6000);
}

void refreshAssemblyTree(QMainWindow *window, CadViewport *view) {
    if (!window->property("assemblyWorkspace").toBool()) return;
    auto *tree = window->findChild<QTreeWidget *>("assemblyComponents");
    if (!tree) return;
    QSignalBlocker block(tree);
    tree->clear();
    tree->setColumnCount(2);
    const auto &bodies = view->extrusions();
    QHash<quint64,QTreeWidgetItem *> roots;
    for (int tip : view->resultBodiesBefore(-1)) {
        const auto &body = bodies[tip];
        if (!body.solid) continue;
        const int index = view->modelBodyIndexForFeature(tip);
        const auto name = index >= 0 ? view->modelBodies().at(index).name : body.name;
        auto *root = new QTreeWidgetItem(tree,{name});
        root->setIcon(0,commandIcon("box"));
        root->setToolTip(0,body.name);
        root->setData(0,Qt::UserRole,tip);
        roots.insert(body.modelBodyId,root);
    }
    for (int i = 0; i < bodies.size(); ++i) {
        const auto &body = bodies[i];
        const auto &mate = body.move.mate;
        auto *root = roots.value(body.modelBodyId);
        if (root && assemblyInstance(body) && body.firstBody>=0 && body.firstBody<i) {
            root->setIcon(0,commandIcon("assemblyCopy"));
            root->setToolTip(0,"Copia collegata a "+bodies.at(body.firstBody).name);
        }
        if (root && body.feature==BodyFeature::Imported && LinkedPart::linked(body.importData)) {
            root->setToolTip(0,body.importSource);
            const auto file=QFileInfo(body.importSource).fileName();
            if (LinkedPart::read(body.importData).body==0) {
                root->setIcon(0,commandIcon("assembly"));
                auto *mode=new QComboBox(tree);
                mode->setObjectName("subassemblyMode");
                mode->addItems({"Rigido","Flessibile"});
                mode->setEnabled(!view->documentReadOnly());
                try {
                    const auto config=LinkedPart::configuration(body.importData);
                    mode->setCurrentIndex(!config.isEmpty() && config.at(0)==1 ? 1 : 0);
                    mode->setToolTip("Trascina attraverso i livelli flessibili fino al primo gruppo rigido. Rigido conserva la posa.");
                } catch (const std::exception &e) {
                    mode->setEnabled(false);
                    mode->setToolTip(QString::fromUtf8(e.what()));
                }
                tree->setItemWidget(root,1,mode);
                QObject::connect(mode,&QComboBox::currentIndexChanged,mode,[view,i,mode,id=body.featureId](int value) {
                    if (i>=view->extrusions().size() || view->extrusions().at(i).featureId!=id ||
                        !view->setSubassemblyFlexible(i,value==1)) {
                        QSignalBlocker block(mode);
                        mode->setCurrentIndex(1-value);
                    }
                });
                root->setText(0,root->text(0)+QStringLiteral(" · ")+file);
            } else root->setText(0,root->text(0)+" · "+file);
        }
        if (!root || mate.kind == MateKind::None || body.historyRebuildPending) continue;
        QString label = mateMode(mate.kind).name;
        if (body.suppressed) label += " · sospeso";
        else if (!body.error.isEmpty()) label += " · errore";
        else if (mate.kind == MateKind::ClosedChain) label += QStringLiteral(" · %1 GDL").arg(mate.chainAngles.size());
        auto *item = new QTreeWidgetItem(root,{label});
        item->setIcon(0,mateIcon(mate.kind));
        item->setData(0,Qt::UserRole,i);
        item->setToolTip(0,body.error.isEmpty() ? body.name : body.error);
    }
    tree->expandAll();
    tree->setHeaderLabels({QStringLiteral("Componenti · %1").arg(roots.size()),"Movimento"});
    tree->resizeColumnToContents(1);
}

QAction *addComponentEditAction(QMenu &menu, CadViewport *view, int tip) {
    auto *owner = view->parentWidget();
    while (owner && !dynamic_cast<PdfWindow *>(owner)) owner = owner->parentWidget();
    auto *window = dynamic_cast<PdfWindow *>(owner);
    const auto &bodies = view->extrusions();
    if (!window || !window->property("assemblyWorkspace").toBool() || !view->assemblyDocument()
        || tip < 0 || tip >= bodies.size() || !bodies.at(tip).solid || view->interactionLocked()) return nullptr;

    // Un vincolo è uno stadio del corpo. Per le copie si risale al padre
    // senza seguire i riferimenti di appoggio, che appartengono ad altri pezzi.
    auto id = bodies.at(tip).modelBodyId;
    QString path;
    for (int i = tip; i >= 0 && id; --i) {
        const auto &stage = bodies.at(i);
        if (stage.modelBodyId != id) continue;
        if (stage.feature == BodyFeature::Imported && LinkedPart::linked(stage.importData)) {
            path = stage.importSource;
            break;
        }
        if (assemblyInstance(stage) && stage.firstBody >= 0 && stage.firstBody < i)
            id = bodies.at(stage.firstBody).modelBodyId;
    }
    if (path.isEmpty() && view->documentReadOnly()) return nullptr;
    auto *action = menu.addAction(commandIcon("edit"), QStringLiteral("Apri in modifica"));
    action->setObjectName("assemblyOpenComponent");
    action->setStatusTip(path.isEmpty() ? QStringLiteral("Seleziona il corpo nell’ambiente Modello") : path);
    QObject::connect(action, &QAction::triggered, window, [window, view, tip, path, feature=bodies.at(tip).featureId] {
        if (view->interactionLocked() || tip >= view->extrusions().size() ||
            view->extrusions().at(tip).featureId != feature) return;
        if (path.isEmpty()) {
            setAssemblyWorkspace(window, false);
            view->selectObject(SceneObjectKind::Extrusion, tip, true);
            return;
        }
        if (auto *tabs = documentTabsWindow(window)) {
            tabs->openPath(path);
            return;
        }
        // Anche senza contenitore a schede l'assieme deve restare aperto.
        auto *part = new PdfWindow;
        if (part->openDocumentPathInPlace(path)) showDocumentWorkspace(part, window, false);
        else delete part;
    });
    return action;
}

void setAssemblyWorkspace(QMainWindow *window, bool enabled) {
    auto *action = window->findChild<QAction *>(enabled ? "assemblyEnvironment" : "modelEnvironment");
    if (action) action->setChecked(true);
}

void installAssemblyWorkspace(QMainWindow *window, CadViewport *view, QMenu *functions, QMenu *primitive,
                              QAction *importAction, const std::function<void(int)> &edit) {
    if (auto *create=window->findChild<QAction *>("newAssemblyAction"))
        create->setIcon(commandIcon("assemblyNew"));
    auto *bar = window->menuBar();
    auto *environment = new CadMenu("Ambiente",bar);
    bar->insertMenu(functions->menuAction(),environment);
    auto *group = new QActionGroup(window);
    auto *model = environment->addAction("Modello");
    model->setIcon(commandIcon("box"));
    auto *assembly = environment->addAction("Assieme");
    assembly->setIcon(commandIcon("assembly"));
    model->setObjectName("modelEnvironment");
    assembly->setObjectName("assemblyEnvironment");
    for (auto *action : {model,assembly}) {
        action->setCheckable(true);
        group->addAction(action);
    }
    model->setChecked(true);
    auto *menu = new CadMenu("Assieme",bar);
    menu->setObjectName("assemblyMenu");
    bar->insertMenu(functions->menuAction(),menu);
    menu->menuAction()->setVisible(false);
    auto *insert = menu->addAction("Inserisci solidi da file…");
    insert->setIcon(commandIcon("assemblyInsert"));
    insert->setToolTip("Collega una parte .prt o un sottoassieme .asm rigido o flessibile.");
    insert->setObjectName("insertAssemblyPart");
    QObject::connect(insert,&QAction::triggered,window,[=] {
        if (!assembly->isChecked() || view->documentReadOnly()) return;
        const auto path = QFileDialog::getOpenFileName(window,"Inserisci solidi",{},
            "Parti e assiemi ForgeCAD (*.prt *.PRT *.asm *.ASM)");
        if (path.isEmpty()) return;
        const auto error = insertAssemblyPart(view,path);
        if (!error.isEmpty()) QMessageBox::warning(window,"Inserisci solidi",error);
        else window->statusBar()->showMessage(
            (QFileInfo(path).suffix().compare(kDocumentSuffix,Qt::CaseInsensitive)==0
                ? QStringLiteral("Collegata parte ") : QStringLiteral("Collegato sottoassieme ")) + QFileInfo(path).fileName(),6000);
    });
    auto *refresh = menu->addAction("Aggiorna collegamenti");
    refresh->setIcon(commandIcon("assemblyRefresh"));
    refresh->setObjectName("refreshLinkedParts");
    menu->addAction(importAction);
    auto *solids = addCadMenu(menu,"Crea solido");
    solids->setIcon(commandIcon("box"));
    solids->addActions(primitive->actions());
    menu->addSeparator();
    auto *drag = menu->addAction("Trascina componenti");
    drag->setIcon(commandIcon("assemblyDrag"));
    drag->setObjectName("assemblyDragMode");
    drag->setCheckable(true);
    QObject::connect(drag,&QAction::toggled,view,&CadViewport::setAssemblyDragMode);
    auto *chain = menu->addAction("Catena chiusa…");
    chain->setIcon(commandIcon("mateChain"));
    chain->setObjectName("closedChainAction");
    QObject::connect(chain,&QAction::triggered,window,[=] {
        if (!assembly->isChecked() || view->documentReadOnly()) return;
        drag->setChecked(false);
        closedChainDialog(window,view);
    });
    auto *mates = addCadMenu(menu,"Vincoli di posizionamento");
    mates->setIcon(commandIcon("assemblyMates"));
    auto *mechanics = addCadMenu(menu,"Vincoli meccanici");
    mechanics->setIcon(commandIcon("assemblyMechanical"));
    auto *copy=new QAction(commandIcon("assemblyCopy"),"Copia rapida",view);
    copy->setObjectName("assemblyQuickCopy");
    copy->setToolTip("Seleziona un riferimento del padre e la destinazione. Scegli il vincolo al puntatore.");
    menu->addAction(copy);
    QObject::connect(copy,&QAction::triggered,window,[=] {
        if (!assembly->isChecked() || !view->canRefreshLinkedParts()) return;
        drag->setChecked(false);
        quickMatePick(window,view,{},true);
    });
    auto *quick=new QAction(commandIcon("mateQuick"),"Vincoli rapidi",view);
    quick->setObjectName("assemblyQuickMates");
    quick->setToolTip("Ctrl+clic sul primo elemento, poi clic sul secondo. Esc annulla.");
    menu->addAction(quick);
    QObject::connect(quick,&QAction::triggered,window,[=] {
        if (!assembly->isChecked() || !view->canRefreshLinkedParts()) return;
        drag->setChecked(false);
        quickMatePick(window,view);
    });
    auto *fixed=mates->addAction(mateIcon(MateKind::Fixed),"Fissa / Sblocca componente");
    fixed->setObjectName("assemblyFixed");
    fixed->setToolTip(mateMode(MateKind::Fixed).hint);
    QObject::connect(fixed,&QAction::triggered,window,[=] {
        if (assembly->isChecked()) { drag->setChecked(false); toggleFixed(window,view); }
    });
    for (const auto kind:{MateKind::Coincident,MateKind::Planes,MateKind::Points,MateKind::PointPlane,
                         MateKind::Coaxial,MateKind::Screw,MateKind::Slot,MateKind::Cam}) {
        const auto &mode=mateMode(kind);
        auto *category=kind>=MateKind::Screw && kind<=MateKind::Cam ? mechanics : mates;
        auto *action=category->addAction(mateIcon(kind),mode.name+"…");
        if (kind==MateKind::Coincident) action->setObjectName("assemblyCoincidentFaces");
        action->setToolTip(mode.hint);
        QObject::connect(action,&QAction::triggered,window,[=] {
            if (!assembly->isChecked() || view->documentReadOnly()) return;
            drag->setChecked(false);
            AssemblyMate mate;
            mate.kind=kind;
            mate.reverse=kind==MateKind::Planes || kind==MateKind::Coincident;
            if (kind==MateKind::Cam) mate.offset=10;
            if (kind==MateKind::Slot) mate.offset=50;
            openMate(window,view,mate);
        });
    }
    menu->addSeparator();
    auto *exit = menu->addAction("Torna al modello");
    exit->setIcon(commandIcon("viewIso"));
    QObject::connect(exit,&QAction::triggered,window,[=] { model->setChecked(true); });
    auto *dock = new QDockWidget("Assieme",window);
    dock->setObjectName("assemblyDock");
    dock->setWindowIcon(commandIcon("assembly"));
    dock->setFeatures(QDockWidget::DockWidgetMovable);
    auto *panel = new QWidget(dock);
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(8,8,8,8);
    const auto button = [&](QAction *action,QMenu *popup = nullptr) {
        auto *tool = new QToolButton(panel);
        tool->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
        tool->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        tool->setDefaultAction(action);
        tool->setIconSize(QSize(22,22));
        if (popup) {
            tool->setMenu(popup);
            tool->setPopupMode(QToolButton::InstantPopup);
        }
        layout->addWidget(tool);
    };
    button(insert);
    button(refresh);
    auto *notice = new QLabel(panel);
    notice->setObjectName("linkedPartWarning");
    notice->setTextFormat(Qt::PlainText);
    notice->setWordWrap(true);
    notice->hide();
    layout->addWidget(notice);
    new PartMonitor(window,view,notice,refresh);
    button(importAction);
    button(solids->menuAction(),solids);
    auto *tree = new QTreeWidget(panel);
    tree->setObjectName("assemblyComponents");
    tree->setMinimumWidth(210);
    tree->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(tree, &QTreeWidget::customContextMenuRequested, view, [tree, view](const QPoint &pos) {
        auto *item = tree->itemAt(pos);
        if (!item) return;
        auto *root = item->parent() ? item->parent() : item;
        CadMenu context(tree);
        if (addComponentEditAction(context, view, root->data(0,Qt::UserRole).toInt()))
            context.exec(tree->viewport()->mapToGlobal(pos));
    });
    layout->addWidget(tree,1);
    QObject::connect(tree,&QTreeWidget::itemClicked,view,[view](QTreeWidgetItem *item,int) {
        view->selectObject(SceneObjectKind::Extrusion,item->data(0,Qt::UserRole).toInt());
    });
    QObject::connect(tree,&QTreeWidget::itemDoubleClicked,window,[edit,drag](QTreeWidgetItem *item,int) {
        if (item->parent()) { drag->setChecked(false); edit(item->data(0,Qt::UserRole).toInt()); }
    });
    button(copy);
    button(quick);
    button(mates->menuAction(),mates);
    button(mechanics->menuAction(),mechanics);
    button(chain);
    button(drag);
    auto *note = new QLabel("Ctrl+clic e poi clic sul secondo componente per i vincoli. Maiusc per la selezione multipla. Trascina frecce e anelli per muovere il componente.",panel);
    note->setWordWrap(true);
    layout->addWidget(note);
    button(exit);
    dock->setWidget(panel);
    window->addDockWidget(Qt::LeftDockWidgetArea,dock);
    dock->hide();
    QObject::connect(assembly,&QAction::triggered,window,[=] {
        if (!view->assemblyDocument()) {
            if (auto *create=window->findChild<QAction *>("newAssemblyAction")) create->trigger();
        }
    });
    QObject::connect(assembly,&QAction::toggled,window,[=](bool enabled) {
        if (enabled && !view->assemblyDocument()) {
            model->setChecked(true);
            return;
        }
        if (!enabled && !window->property("assemblyWorkspace").toBool()) return;
        if (enabled && view->sketchModeActive()) view->endSketchMode();
        window->setProperty("assemblyWorkspace",enabled);
        if (!enabled && view->property("quickMatePicking").toBool()) {
            view->setProperty("quickMatePicking",false);
            view->cancelReferencePick();
            view->setReferencePickCallback(nullptr);
            view->setReferenceMarks({});
        }
        view->setAssemblyGizmoEnabled(enabled);
        drag->setChecked(false);
        menu->menuAction()->setVisible(enabled);
        functions->menuAction()->setVisible(!enabled);
        if (auto *treeDock = window->findChild<QDockWidget *>("modelDock")) {
            if (enabled) {
                treeDock->setProperty("beforeAssembly",!treeDock->isHidden());
                treeDock->hide();
            } else treeDock->setVisible(treeDock->property("beforeAssembly").toBool());
        }
        dock->setVisible(enabled);
        if (enabled) refreshAssemblyTree(window,view);
        for (const auto &name : {"modelingIconBar","surfaceIconBar"})
            if (auto *tools = window->findChild<QToolBar *>(name)) {
                tools->setProperty("toolbarModeHidden",enabled || view->sketchModeActive());
                ToolbarEditor::refreshVisibility(tools);
            }
    });
}
}

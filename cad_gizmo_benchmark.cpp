#include "cad_kernel.h"
#include "cad_performance_benchmark.h"
#include "cad_performance_inspector.h"
#include "cad_assembly_workspace.h"
#include "cad_flexible.h"
#include "cad_topology_ref.h"
#include "forgeCad2026_viewport.h"
#include <QApplication>
#include <QFile>
#include <QFileInfo>
#include "fk_history.h"
#include <QMouseEvent>
#include <QTemporaryDir>
#include <QThread>
#include <QTextStream>
#include <algorithm>
#include <cmath>
#include <limits>

namespace ForgeCad {
namespace {
qint64 processKiB(const QByteArray &field) {
    QFile status("/proc/self/status");
    if (status.open(QIODevice::ReadOnly))
        for (const auto &line:status.readAll().split('\n'))
            if (line.startsWith(field)) return line.simplified().split(' ').value(1).toLongLong();
    return -1;
}

void pump(int ms) {
    QElapsedTimer timer;
    timer.start();
    do {
        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents,2);
        QThread::msleep(1);
    } while (timer.elapsed()<ms);
}

QString placeModules(CadViewport &view,const QString &path,int count,int side,double pitch) {
    view.setAssemblyDocument(true);
    auto error=insertAssemblyPart(&view,path);
    if (!error.isEmpty()) return error;
    if (!view.setSubassemblyFlexible(0,true)) return QStringLiteral("Istanza non flessibile.");
    auto state=view.currentDocument();
    const auto part=state.extrusions.first();
    state.extrusions.clear();
    state.modelBodies.clear();
    for (int i=0;i<count;++i) {
        auto body=part;
        body.featureId=2*i+1;
        body.modelBodyId=i+1;
        body.visible=false;
        ExtrusionObject placement;
        placement.name=QStringLiteral("Modulo %1").arg(i+1);
        placement.feature=BodyFeature::Transform;
        placement.firstBody=2*i;
        placement.featureId=2*i+2;
        placement.modelBodyId=i+1;
        placement.move.translation[0]=pitch*(i%side);
        placement.move.translation[1]=13*(i/side);
        placement.visible=true;
        ModelBody model;
        model.id=body.modelBodyId;
        model.tipFeatureId=placement.featureId;
        model.name=placement.name;
        state.modelBodies.append(model);
        state.extrusions.append(body);
        state.extrusions.append(placement);
    }
    state.undoStoryPosition=-1;
    if (qEnvironmentVariableIntValue("FORGECAD_GIZMO_REOPEN")==1) {
        // Documento diverso prima del ricaricamento per non ereditare la cache di inserimento.
        view.loadDocument(DocumentState{});
    }
    view.loadDocument(std::move(state));
    if (view.resultBodiesBefore(-1).size()!=count) return QStringLiteral("Griglia incompleta.");
    for (const auto &body:view.extrusions()) if (!body.error.isEmpty()) return body.error;
    return {};
}

// Griglia di istanze distinte della stessa guida. Ogni slitta conserva il
// proprio accoppiamento piano e la trasformazione esterna di posizionamento.
QString makeGrid(CadViewport &view,const QString &path,int side) {
    CadViewport source;
    source.setAssemblyDocument(true);
    PrimitiveParameters box;
    box.size[0]=10; box.size[1]=7; box.size[2]=4;
    auto error=source.createPrimitive(box,"Slitta");
    if (!error.isEmpty()) return error;
    GeometryRef moving,plane;
    moving.kind=5; moving.index=0;
    plane.kind=1; plane.index=0;
    const auto &shape=*source.extrusions()[0].forgeBody;
    for (auto id:shape.faces()) {
        moving.point=faceReference(shape,id,{5,3,4});
        ResolvedRef resolved;
        if (resolveGeometryRef(moving,1,{},source.extrusions(),resolved,nullptr)
            && resolved.hasPlane && resolved.direction.z()>.999) break;
    }
    ExtrusionObject constraint;
    constraint.name="Guida";
    constraint.feature=BodyFeature::Transform;
    constraint.firstBody=0;
    constraint.move.mate.kind=MateKind::Planes;
    constraint.move.mate.offset=4;
    constraint.move.mate.refs={moving,plane};
    error=source.createBody(constraint,{0});
    if (!error.isEmpty()) return error;
    box.origin[0]=13;
    box.size[0]=5;
    error=source.createPrimitive(box,"Supporto");
    if (!error.isEmpty()) return error;
    error=saveDocumentFile(path,source.currentDocument(),true);
    if (!error.isEmpty()) return error;
    return placeModules(view,path,side*side,side,22);
}
}

// Banco su file reale. Ogni istanza ha la sua selezione, il suo solver e
// la propria anteprima. Le anteprime confluiscono in un solo frame Qt.
class AssemblyGizmoBenchmark {
    struct Actor {
        CadViewport::AssemblyDrag drag;
        CadViewport::AssemblyGizmo gizmo;
        CadViewport::SelectedFace face;
    };
    QVector<Actor> actors;
    int member=-1,face=-1;
    quint64 memberId=0;
    QVector3D center;
    double pitch=0;
    double initialSlide=0;
    bool direct=false;
    std::optional<double> supportZ;
public:
    double worstError=0;
    QString prepare(CadViewport &view,const QString &path,int count) {
        DocumentState state;
        auto error=loadDocumentFile(path,state,documentOpenReadLimits());
        if (!error.isEmpty()) return error;
        if (!state.assemblyDocument) return QStringLiteral("Serve un file assieme.");
        direct=count==1;
        CadViewport source;
        auto &model=direct ? view : source;
        model.loadDocument(std::move(state));
        model.ensureVisibleBodyDisplays();
        std::vector<const Kernel::Body *> solids;
        int operand=-1;
        float xmin=std::numeric_limits<float>::max(),xmax=-xmin;
        for (int i:model.resultBodiesBefore(-1)) {
            const auto &body=model.extrusions().at(i);
            if (!body.forgeBody || !body.solid) continue;
            const auto &m=body.move.mate;
            if (member<0 && body.visible && m.kind==MateKind::Coaxial && m.refs.size()>=2 && !body.display.vertices.isEmpty()) {
                ResolvedRef axis;
                if (resolveGeometryRef(m.refs.at(1),i,model.sketches(),model.extrusions(),axis,nullptr)
                    && axis.hasLine && std::abs(axis.direction.z())>.999999
                    && model.withDependentBodies({i}).size()==1) {
                    member=i;
                    memberId=body.featureId;
                    initialSlide=m.slide[2];
                    operand=int(solids.size());
                    QVector3D lo=body.display.vertices.first(),hi=lo;
                    for (const auto &v:body.display.vertices)
                        for (int k=0;k<3;++k) {lo[k]=std::min(lo[k],v[k]);hi[k]=std::max(hi[k],v[k]);}
                    center=(lo+hi)*.5f;
                }
            }
            for (const auto &v:body.display.vertices) {xmin=std::min(xmin,v.x());xmax=std::max(xmax,v.x());}
            solids.push_back(body.forgeBody.get());
        }
        if (member<0) return QStringLiteral("Nessuna guida coassiale Z disponibile.");
        // Copia in memoria: una faccia piana della guida coassiale deve
        // trascinare il piano dello schizzo della stessa quantità in Z.
        if (direct && qEnvironmentVariableIntValue("FORGECAD_GIZMO_SUPPORT")==1) {
            const auto &moving=model.extrusions().at(member);
            for (auto id:moving.forgeBody->faces()) {
                if (moving.forgeBody->face(id).surface->type()!=Kernel::SurfaceType::Plane) continue;
                GeometryRef ref;
                ref.kind=5;
                ref.index=member;
                ref.featureId=moving.featureId;
                ref.point=faceReference(*moving.forgeBody,id,{center.x(),center.y(),center.z()});
                ResolvedRef plane;
                if (!resolveGeometryRef(ref,model.extrusions().size(),model.sketches(),model.extrusions(),plane,nullptr)
                    || !plane.hasPlane || std::abs(plane.direction.z())<.999999) continue;
                SketchObject sketch;
                sketch.name="Verifica piano mobile";
                sketch.plane=kFacePlane;
                sketch.visible=false;
                sketch.support=std::make_shared<GeometryRef>(ref);
                sketch.frame=faceSketchFrame(plane.point,plane.direction);
                supportZ=sketch.frame.origin[2];
                model.sketches_.append(sketch);
                model.documentChanged();
                break;
            }
            if (!supportZ) return "Nessuna faccia per la prova dello schizzo dipendente.";
        }
        if (direct) return {};
        Kernel::BodyHistory history;
        const auto shape=Kernel::Body::collect(solids,&history);
        for (auto id:shape.faces()) {
            const auto &links=history.origins(Kernel::EntityKind::Face,id.index);
            if (links.size()==1 && links.front().operand==operand) { face=id.index;break; }
        }
        if (face<0) return QStringLiteral("Membro interno senza faccia.");
        pitch=1.35*(xmax-xmin);
        return placeModules(view,path,count,count,pitch);
    }

    bool arm(CadViewport &view,int count) {
        view.ensureVisibleBodyDisplays();
        if (qEnvironmentVariableIntValue("FORGECAD_GIZMO_COLD")==1) view.flexibleSource_.reset();
        for (int i=0;i<count;++i) {
            const int index=direct ? member : 2*i+1;
            view.selectObject(SceneObjectKind::Extrusion,index);
            if (!direct) {
                view.selectedFace_.body=index;
                view.selectedFace_.hit.face=face;
                view.assemblyGizmo_.source=view.extrusions().at(index).forgeBody;
                view.assemblyGizmo_.face=face;
                view.assemblyGizmo_.pivot=center+QVector3D(float(pitch*i),0,0);
            }
            if (!view.layoutAssemblyGizmo()) return false;
            const auto start=view.assemblyGizmo_.arrows[2].toPoint();
            const auto handle=view.assemblyHandleAt(start);
            if (handle!=2 || !view.beginAssemblyDrag(start,false,handle) || view.assemblyDrag_.index!=index ||
                (!direct && !view.assemblyDrag_.flexible)) return false;
            actors.append(Actor{view.assemblyDrag_,view.assemblyGizmo_,view.selectedFace_});
            view.assemblyDrag_={};
        }
        return true;
    }

    bool pending(const CadViewport &view) const { return bool(view.assemblyBatch_); }
    QPointF probe(const CadViewport &view) const { return view.projectWorldPoint(center+QVector3D(20,25,30)); }
    bool verify(CadViewport &view,int pixels) {
        for (int i=0;i<actors.size();++i) {
            const double expected=-(i%2 ? -1 : 1)*pixels*actors.at(i).gizmo.scale;
            double position=0;
            if (direct) position=view.extrusions().at(member).move.mate.slide[2];
            else {
                const auto config=Flexible::Configuration::read(view.extrusions().at(2*i).importData);
                if (!config.poses.contains(memberId)) return false;
                position=config.poses.value(memberId).slide[2];
            }
            if (supportZ) {
                if (view.sketches().isEmpty() || !view.sketches().last().supportError.isEmpty()) return false;
                const auto shift=view.sketches().last().frame.origin[2]-*supportZ;
                worstError=std::max(worstError,std::abs(shift-expected));
            }
            worstError=std::max(worstError,std::abs(position-initialSlide-expected));
        }
        return worstError<1.e-3;
    }

    bool move(CadViewport &view,int pixels,bool commit) {
        QVector<int> replaced;
        QVector<BodyDisplay> parts;
        QVector<QMatrix4x4> models;
        for (int i=0;i<actors.size();++i) {
            const auto &actor=actors.at(i);
            view.assemblyGizmo_=actor.gizmo;
            view.assemblyDrag_=actor.drag;
            view.selectedFace_=actor.face;
            const int dy=(i%2 ? -1 : 1)*pixels;
            view.moveAssemblyDrag(actor.drag.start+QPoint(0,dy),commit);
            const double expected=-dy*actor.gizmo.scale;
            if (!commit) {
                if (!view.preview_.valid || view.preview_.key!=(direct ? "assembly-motion" : "flexible-motion")) return false;
                const auto shift=view.assemblyDrag_.pivot-actor.gizmo.pivot;
                worstError=std::max(worstError,std::hypot(shift.x(),shift.y(),shift.z()-expected));
                replaced+=view.preview_.replaced;
                parts.append(view.preview_.display);
                parts+=view.preview_.additionalDisplays;
                if (view.bgfxSurface_) {
                    const auto &poses=view.preview_.assemblyModels;
                    if (poses.size()!=1+view.preview_.additionalDisplays.size()) return false;
                    int moving=0;
                    for (const auto &pose:poses) {
                        if (pose.isIdentity()) continue;
                        const auto displacement=pose.map(actor.gizmo.pivot)-actor.gizmo.pivot;
                        worstError=std::max(worstError,double((displacement-shift).length()));
                        ++moving;
                    }
                    if (moving!=1) return false;
                    models+=poses;
                }
            }
        }
        if (!commit) {
            view.preview_.replaced=std::move(replaced);
            view.preview_.display=parts.takeFirst();
            view.preview_.additionalDisplays=std::move(parts);
            view.preview_.assemblyModels=std::move(models);
            view.update();
        }
        return worstError<1.e-3;
    }
};

int runGizmoBenchmark(const QStringList &args) {
    QTextStream log(stderr);
    const int side=args.value(3,"22").toInt();
    const int seconds=args.value(4,"5").toInt();
    const bool real=args.size()==6;
    if (args.size()<3 || args.size()>6 || side<(real ? 1 : 3) || side>(real ? 6 : 64) || seconds<2 || seconds>60 ||
        (real && (!args[2].endsWith(".csv",Qt::CaseInsensitive) || QFileInfo(args[2])==QFileInfo(args[5])))) {
        log<<"Uso: forgecad --benchmark-gizmo file.csv [lato 3..64] [secondi 2..60] oppure file.csv istanze(1..6) secondi modello.asm"<<Qt::endl;
        return 2;
    }
    QTemporaryDir dir;
    QString renderer;
    bool resourceError=false;
    CadViewport view;
    view.setWindowTitle("ForgeCAD · Prova GPU assiemi");
    view.resize(1280,800);
    view.setRendererCallback([&](const QString &name){renderer=name; resourceError|=name.startsWith("bgfx:");});
    const auto before=processKiB("VmRSS:");
    AssemblyGizmoBenchmark rig;
    if (real && qEnvironmentVariableIntValue("FORGECAD_GIZMO_FINE")==1) view.setTessellationQuality(2);
    QElapsedTimer load;
    load.start();
    const auto error=real ? rig.prepare(view,QFileInfo(args[5]).absoluteFilePath(),side)
                          : makeGrid(view,dir.filePath("guida.asm"),side);
    if (!error.isEmpty()) { log<<error<<Qt::endl; return 2; }
    const auto loadMs=load.elapsed();
    view.setAssemblyGizmoEnabled(true);
    view.show();
    pump(550);
    if (real) view.setViewFrame({1,0,0},{0,-1,0});
    else view.setViewNormal(0);
    view.fitAll();
    pump(500);
    const auto mouse=[&](QEvent::Type type,QPointF p) {
        QMouseEvent event(type,p,view.mapToGlobal(p),type==QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                          type==QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(&view,&event);
    };
    const int mid=side/2;
    const auto pick=view.loftControlScreen({float(22*mid+5),float(13*mid+3),4}).toPoint();
    if (!real) {
        mouse(QEvent::MouseButtonPress,pick);
        mouse(QEvent::MouseButtonRelease,pick);
    }
    pump(300);
    const auto start=pick+QPoint(79,0);
    const auto loaded=processKiB("VmRSS:");
    const auto initialMemory=view.renderMemory();
    QElapsedTimer arm;
    arm.start();
    if (real) {
        if (!rig.arm(view,side) || !rig.move(view,1,false)) {
            log<<"Avvio coassiale fallito. Errore mm "<<rig.worstError<<Qt::endl;
            return 3;
        }
    } else {
        mouse(QEvent::MouseButtonPress,start);
        mouse(QEvent::MouseMove,start+QPoint(18,0));
    }
    const auto armMs=arm.elapsed();
    pump(350);
    auto &metrics=view.renderMetrics();
    metrics.setEnabled(true);
    QElapsedTimer clock;
    clock.start();
    int inputs=0;
    qint64 next=0;
    while (clock.elapsed()<seconds*1000) {
        const auto us=clock.nsecsElapsed()/1000;
        if (us>=next) {
            if (real) {
                if (!rig.move(view,42+qRound(41*std::sin(us*0.000006)),false)) {
                    log<<"Traiettoria non valida, errore mm "<<rig.worstError<<Qt::endl;
                    return 3;
                }
            } else mouse(QEvent::MouseMove,start+QPoint(36+qRound(20*std::sin(us*0.000007)),0));
            ++inputs;
            next=us+(real ? 16000 : 8000);
        }
        pump(1);
    }
    const double measuredSeconds=clock.nsecsElapsed()/1.e9;
    metrics.pause();
    const auto samples=metrics.snapshot();
    const auto memory=view.renderMemory();
    const auto dragging=processKiB("VmRSS:");
    const auto context=performanceContext(view,renderer,real ? QStringLiteral("Coassiale Z x%1").arg(side) : QStringLiteral("Gizmo %1x%1").arg(side));
    QElapsedTimer confirmation;
    confirmation.start();
    if (real) {
        if (!rig.move(view,30,true)) {log<<"Conferma non valida, errore mm "<<rig.worstError<<Qt::endl;return 3;}
    } else mouse(QEvent::MouseButtonRelease,start+QPoint(30,0));
    const auto dispatchMs=confirmation.elapsed();
    int orbits=0;
    qint64 last=dispatchMs,maxGap=0;
    if (rig.pending(view)) {
        const QPoint origin(620,380);
        mouse(QEvent::MouseButtonPress,origin);
        int x=0;
        while (rig.pending(view)) {
            if (confirmation.elapsed()>120000) return 6;
            if (confirmation.elapsed()>=last+16) {
                last=confirmation.elapsed();
                const auto beforeOrbit=rig.probe(view);
                x+=((last/400)%2) ? -1 : 1;
                mouse(QEvent::MouseMove,origin+QPoint(x,0));
                orbits+=beforeOrbit!=rig.probe(view);
            }
            const auto tick=confirmation.elapsed();
            pump(1);
            maxGap=qMax(maxGap,confirmation.elapsed()-tick);
        }
        mouse(QEvent::MouseButtonRelease,origin+QPoint(x,0));
    }
    const auto releaseMs=confirmation.elapsed();
    log<<"dispatch_ms="<<dispatchMs<<" orbit_moves="<<orbits<<" max_pump_ms="<<maxGap<<Qt::endl;
    if (real && !rig.verify(view,30)) {log<<"Posa finale errata "<<rig.worstError<<Qt::endl;return 3;}
    pump(400);
    int changed=0;
    for (const auto &body:view.extrusions()) if (body.feature==BodyFeature::Imported &&
        !Flexible::Configuration::read(body.importData).poses.isEmpty()) ++changed;
    if (resourceError || samples.size()<2 || (!real && changed!=1) || (real && side>1 && changed!=side)) {
        log<<"Gesto non valido. Frame "<<samples.size()<<", istanze mosse "<<changed<<", renderer "<<renderer<<Qt::endl;
        return 3;
    }
    if (!savePerformanceTrace(args[2],context,samples,metrics.overwrittenSamples())) return 4;
    QVector<qint64> intervals;
    double draws=0;
    for (const auto &sample:samples) {
        if (sample.intervalUs>0) intervals.append(sample.intervalUs);
        draws+=sample.counters.drawCalls;
    }
    std::sort(intervals.begin(),intervals.end());
    if (intervals.isEmpty()) return 3;
    log<<"renderer="<<renderer<<" size="<<context.width<<"x"<<context.height<<" modules="<<(real ? side : side*side)<<" load_ms="<<loadMs<<" arm_ms="<<armMs<<" error_mm="<<rig.worstError
       <<" release_ms="<<releaseMs<<" inputs="<<inputs<<" frames="<<samples.size()<<" fps="<<samples.size()/measuredSeconds
       <<" p50_ms="<<intervals.at(intervals.size()/2)/1000.<<" p95_ms="<<intervals.at(intervals.size()*95/100)/1000.
       <<" max_ms="<<intervals.last()/1000.<<" draws="<<draws/samples.size()<<Qt::endl;
    log<<"rss_KiB before="<<before<<" ready="<<loaded<<" drag="<<dragging<<" after="<<processKiB("VmRSS:")
       <<" peak="<<processKiB("VmHWM:")<<Qt::endl;
    if (memory) {
        log<<"gpu_bytes mesh_ready="<<(initialMemory ? initialMemory->meshBytes : 0)
           <<" mesh_drag="<<memory->meshBytes<<" scene="<<memory->sceneBytes<<" composition="<<memory->compositionBytes;
        if (memory->device) log<<" device_used="<<memory->device->usedBytes<<" budget="<<memory->device->budgetBytes;
        log<<Qt::endl;
    }
    if (real && side>1 && qEnvironmentVariableIntValue("FORGECAD_GIZMO_UNDO")==1) {
        // Verifica separata, fuori dalle misure del trascinamento e del rilascio.
        QVector<QByteArray> poses;
        for (int i=0;i<side;++i) poses.append(LinkedPart::configuration(view.extrusions().at(2*i).importData));
        const auto check=[&](int moved) {
            for (int i=0;i<side;++i) {
                const auto &base=view.extrusions().at(2*i);
                const auto &tip=view.extrusions().at(2*i+1);
                if (!base.forgeBody || !tip.forgeBody || tip.display.vertices.isEmpty()) return false;
                if (i<moved ? LinkedPart::configuration(base.importData)!=poses.at(i)
                            : !Flexible::Configuration::read(base.importData).poses.isEmpty()) return false;
            }
            return true;
        };
        QElapsedTimer restore;
        restore.start();
        view.undo();
        if (!check(0)) return 5;
        const auto undoMs=restore.restart();
        view.redo();
        if (!check(side)) return 5;
        log<<"undo_ms="<<undoMs<<" redo_ms="<<restore.elapsed()<<" restored="<<side<<Qt::endl;
    }
    return 0;
}
}

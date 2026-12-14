#pragma once
#include <QMenu>
#include <QComboBox>
#include "../cad_flexible.h"
#include <QFile>
#include "../cad_topology_ref.h"
#include "../cad_assembly_workspace.h"
#include "../cad_closed_chain.h"
#include "../forgeCad2026_gui.h"
#include <QDockWidget>
#include <QMenuBar>
#include <QTemporaryDir>
#include <QTreeWidget>

#include "../cad_document_tabs.h"
#include <QTabWidget>
#include <QElapsedTimer>
#include <QThread>

static void linkedPartTests() {
    using namespace ForgeCad;
    QTemporaryDir dir;
    DocumentTabsWindow host;
    auto *model=host.newModel();
    auto *original=model->findChild<CadViewport *>();
    PrimitiveParameters box;
    box.size[0]=4;
    CadViewport author;
    require(author.createPrimitive(box,"Parte").isEmpty(),"parte sorgente");
    const auto modelPath=dir.filePath("modello.prt");
    require(saveDocumentFile(modelPath,author.currentDocument(),true).isEmpty()
        && model->openDocumentPathInPlace(modelPath),"apertura modello .prt");
    const auto path=dir.filePath("parte.prt");
    const auto save=[&](double length) {
        auto body=author.extrusions().first();
        body.primitive.size[0]=length;
        require(author.updateBody(0,body).isEmpty(),"modifica parte");
        require(saveDocumentFile(path,author.currentDocument(),false).isEmpty(),"salva parte");
    };
    save(4);
    model->findChild<QAction *>("assemblyEnvironment")->trigger();
    auto *page=dynamic_cast<PdfWindow *>(host.documentTabs()->currentWidget());
    require(page && page!=model && model->documentFilePath()==QFileInfo(modelPath).canonicalFilePath() && host.documentTabs()->count()==2 && !original->assemblyDocument()
        && !model->property("assemblyWorkspace").toBool() && original->extrusions().size()==1,
        "Ambiente Assieme apre un documento distinto");
    require(model->findChild<QAction *>("modelEnvironment")->isChecked()
            && !model->findChild<QMenu *>("assemblyMenu")->menuAction()->isVisible(),
            "menu e stato del modello conservati");
    auto *view=page->findChild<CadViewport *>();
    require(view->assemblyDocument() && view->extrusions().isEmpty() && page->property("assemblyWorkspace").toBool(),
        "nuovo assieme vuoto");
    require(!insertAssemblyPart(original,path).isEmpty(),"nessun inserimento su una parte");
    for(int i=0;i<2;++i) require(insertAssemblyPart(view,path).isEmpty(),"istanza collegata");
    for(int i=0;i<2;++i) {
        GeometryRef point,origin;
        point.kind=3;
        point.index=i;
        point.featureId=view->extrusions().at(i).featureId;
        for(const auto &v:vertexReferences(*view->extrusions().at(i).forgeBody))
            if (v.x==4 && v.y==0 && v.z==0) point.point=v;
        origin.kind=0;
        ExtrusionObject move;
        move.feature=BodyFeature::Transform;
        move.firstBody=i;
        move.move.mate.kind=MateKind::Points;
        move.move.mate.refs={point,origin};
        require(view->createBody(move,{i}).isEmpty(),"vincolo punto istanza");
    }
    const auto matches=[](CadViewport *v,double length) {
        if (v->extrusions().size()!=4) return false;
        for(int i=0;i<2;++i) {
            const auto &out=v->extrusions().at(2+i);
            if (!out.forgeBody || out.firstBody!=i || out.move.mate.kind!=MateKind::Points || !out.error.isEmpty()) return false;
            double lo=1e9,hi=-1e9;
            for (const auto &p:vertexReferences(*out.forgeBody)) { lo=std::min(lo,p.x); hi=std::max(hi,p.x); }
            if (std::abs(hi)>1e-6 || std::abs(lo+length)>1e-6) return false;
        }
        return true;
    };
    const auto waitFor=[&](CadViewport *v,double length) {
        QElapsedTimer elapsed;
        elapsed.start();
        while (!matches(v,length) && elapsed.elapsed()<4500) {
            QApplication::processEvents();
            QThread::msleep(10);
        }
        return matches(v,length);
    };
    require(matches(view,4),"due vertici di estremità vincolati all'origine");
    // Un secondo appoggio impone una distanza di 4 mm fra i vertici.
    // Una parte da 2 mm non può soddisfarla. Anche l'altra istanza deve restare intatta.
    CadViewport blocked;
    blocked.loadDocument(view->currentDocument());
    GeometryRef left,plane;
    left.kind=3;
    left.index=2;
    left.featureId=blocked.extrusions().at(2).featureId;
    for (const auto &v:vertexReferences(*blocked.extrusions().at(2).forgeBody))
        if (std::abs(v.x+4)<1e-8 && v.y==0 && v.z==0) left.point=v;
    plane.kind=1;
    plane.index=2;
    ExtrusionObject extra;
    extra.feature=BodyFeature::Transform;
    extra.firstBody=2;
    extra.move.mate.kind=MateKind::PointPlane;
    extra.move.mate.refs={left,plane};
    extra.move.mate.offset=-4;
    require(blocked.createBody(extra,{2}).isEmpty(),"secondo vincolo istanza");
    const auto previous=blocked.extrusions();
    save(2);
    int changed=0;
    require(!blocked.refreshLinkedPart(path,changed).isEmpty() && changed==0
        && previous.at(0).importData==blocked.extrusions().at(0).importData
        && previous.at(1).importData==blocked.extrusions().at(1).importData,"rifiuta modifiche incompatibili");
    save(8);
    require(waitFor(view,8),"aggiornamento automatico di due istanze vincolate");
    view->undo(); require(matches(view,4),"singolo annulla aggiornamento");
    view->redo(); require(matches(view,8),"ripristina aggiornamento");
    const auto assembly=dir.filePath("istanze.asm");
    require(saveDocumentFile(assembly,view->currentDocument(),false).isEmpty(),"persistenza collegamenti senza cache");
    save(12);
    PdfWindow reopened;
    require(reopened.openDocumentPathInPlace(assembly),"riapre assieme collegato");
    auto *other=reopened.findChild<CadViewport *>();
    require(waitFor(other,12) && waitFor(view,12),"aggiorna alla riapertura e al salvataggio successivo");
    const auto multiPath=dir.filePath("multipla.prt");
    box.size[0]=23;
    require(author.createPrimitive(box,"Secondo").isEmpty()
        && saveDocumentFile(multiPath,author.currentDocument(),true).isEmpty(),"parte multicorpo");
    CadViewport multi;
    multi.setAssemblyDocument(true);
    require(insertAssemblyPart(&multi,multiPath).isEmpty() && insertAssemblyPart(&multi,multiPath).isEmpty()
        && multi.extrusions().size()==4,"due inserimenti multicorpo");
    const auto first=multi.extrusions().at(0).importData;
    auto second=author.extrusions().at(1);
    second.primitive.size[0]=17;
    require(author.updateBody(1,second).isEmpty() && saveDocumentFile(multiPath,author.currentDocument(),true).isEmpty()
        && multi.refreshLinkedPart(multiPath,changed).isEmpty() && changed==2
        && multi.extrusions().at(0).importData==first && multi.extrusions().at(2).importData==first
        && multi.extrusions().at(1).importData==multi.extrusions().at(3).importData,"identità dei solidi sorgenti");
    require(QFile::rename(path,path+".bak"),"sposta sorgente");
    int count=0;
    require(!other->refreshLinkedPart(path,count).isEmpty() && matches(other,12),"ultimo risultato se manca il file");
    auto replacement=author.currentDocument();
    replacement.version.documentId=QUuid::createUuid();
    require(saveDocumentFile(path,replacement,false).isEmpty() && !other->refreshLinkedPart(path,count).isEmpty()
            && matches(other,12),"non sostituisce la parte con un file omonimo");
}

static void subassemblyTests() {
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;
    QTemporaryDir dir;
    const auto partPath=dir.filePath("piastra.prt"), subPath=dir.filePath("gruppo.asm");
    const auto topPath=dir.filePath("macchina.asm");
    CadViewport part,sub;
    sub.setAssemblyDocument(true);
    PrimitiveParameters box;
    box.size[0]=box.size[1]=10;
    box.size[2]=4;
    require(part.createPrimitive(box,"Piastra").isEmpty() && saveDocumentFile(partPath,part.currentDocument(),false).isEmpty(),"piastra esterna");
    require(insertAssemblyPart(&sub,partPath).isEmpty(),"parte nel sottoassieme");
    box.origin[0]=35;
    require(sub.createPrimitive(box,"Supporto").isEmpty() && saveDocumentFile(subPath,sub.currentDocument(),true).isEmpty(),"due solidi nel gruppo");
    require(!insertAssemblyPart(&sub,subPath).isEmpty(),"blocca auto-inserimento");
    PdfWindow window;
    auto *parent=window.findChild<CadViewport *>();
    parent->setAssemblyDocument(true);
    setAssemblyWorkspace(&window,true);
    const auto attach=[&](CadViewport *v,double x) {
        v->setAssemblyDocument(true);
        require(insertAssemblyPart(v,subPath).isEmpty() && v->extrusions().size()==1,"gruppo rigido");
        auto &shape=*v->extrusions().first().forgeBody;
        require(shape.faces().size()==12,"nessuna fusione fra i membri");
        GeometryRef moving,plane;
        moving.kind=5; moving.index=0;
        moving.featureId=v->extrusions().first().featureId;
        plane.kind=1; plane.index=0;
        for (auto id:shape.faces()) {
            moving.point=faceReference(shape,id,{x,5,4});
            ResolvedRef resolved;
            if (resolveGeometryRef(moving,1,{},v->extrusions(),resolved,nullptr) && resolved.hasPlane && resolved.direction.z()>.999) break;
        }
        ExtrusionObject mate;
        mate.name="Appoggio";
        mate.feature=BodyFeature::Transform;
        mate.firstBody=0;
        mate.move.mate.kind=MateKind::Planes;
        mate.move.mate.offset=20;
        mate.move.mate.refs={moving,plane};
        require(v->createBody(mate,{0}).isEmpty(),"appoggio del gruppo");
    };
    attach(parent,2);
    refreshAssemblyTree(&window,parent);
    auto *mode=window.findChild<QComboBox *>("subassemblyMode");
    require(mode && mode->currentText()=="Rigido","istanza rigida iniziale");
    mode->setCurrentIndex(1);
    require(Flexible::Configuration::read(parent->extrusions()[0].importData).enabled,"selettore per istanza");
    parent->resize(800,600);
    parent->setViewNormal(0);
    parent->fitAll();
    parent->setAssemblyDragMode(true);
    const QPointF a=parent->loftControlScreen({40,5,20}), b=a+QPointF(30,0);
    QMouseEvent down(QEvent::MouseButtonPress,a,a,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QMouseEvent up(QEvent::MouseButtonRelease,b,b,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(parent,&down);
    QApplication::sendEvent(parent,&up);
    parent->setAssemblyDragMode(false);
    const auto moved=Flexible::Configuration::read(parent->extrusions()[0].importData);
    require(moved.poses.size()==1 && moved.poses.contains(sub.extrusions()[1].featureId)
            && parent->extrusions()[1].error.isEmpty(),"trascina solo il supporto con vincolo esterno");
    parent->undo();
    parent->undo();
    require(!Flexible::Configuration::read(parent->extrusions()[0].importData).enabled,"annulla posa e modalità");
    // Il secondo corpo cambia indici quando il primo acquista nuovi elementi.
    CadViewport pin;
    pin.setAssemblyDocument(true);
    require(insertAssemblyPart(&pin,subPath).isEmpty(),"sottoassieme per perno");
    GeometryRef vertex,origin;
    origin.kind=0;
    vertex.kind=3;
    vertex.index=0;
    const auto &combined=*pin.extrusions().first().forgeBody;
    for (auto pt:vertexReferences(combined)) if (pt.x==45 && pt.y==0 && pt.z==0) vertex.point=pt;
    ExtrusionObject joint;
    joint.feature=BodyFeature::Transform;
    joint.firstBody=0;
    joint.move.mate.kind=MateKind::Points;
    joint.move.mate.refs={vertex,origin};
    require(pin.createBody(joint,{0}).isEmpty(),"vincolo su vertice secondo membro");
    CadViewport missing;
    attach(&missing,5);
    require(saveDocumentFile(topPath,parent->currentDocument(),false).isEmpty(),"salva padre");
    require(!insertAssemblyPart(&sub,topPath).isEmpty(),"blocca ciclo indiretto");
    CadViewport machine;
    machine.setAssemblyDocument(true);
    require(insertAssemblyPart(&machine,topPath).isEmpty() && machine.setSubassemblyFlexible(0,true),
            "sottoassieme con accoppiamento piano");
    machine.resize(800,600);
    machine.setViewNormal(0);
    machine.fitAll();
    machine.setAssemblyDragMode(true);
    const QPointF from=machine.loftControlScreen({40,5,20}),to=from+QPointF(35,0);
    QMouseEvent press(QEvent::MouseButtonPress,from,from,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QMouseEvent move(QEvent::MouseMove,to,to,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease,to,to,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(&machine,&press);
    QApplication::sendEvent(&machine,&move);
    QKeyEvent esc(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
    QApplication::sendEvent(&machine,&esc);
    require(Flexible::Configuration::read(machine.extrusions()[0].importData).poses.isEmpty(),"Esc annulla posa");
    QApplication::sendEvent(&machine,&press);
    QApplication::sendEvent(&machine,&release);
    machine.setAssemblyDragMode(false);
    const auto planePose=Flexible::Configuration::read(machine.extrusions()[0].importData);
    require(planePose.poses.size()==1 && planePose.poses.first().kind==MateKind::Planes &&
            std::abs(planePose.poses.first().slide[0])>0.01,"scorrimento sul piano");
    const auto onSupport=[&] {
        int count=0;
        for (auto v:vertexReferences(*machine.extrusions()[0].forgeBody))
            if (std::abs(v.z-20)<1e-7) ++count;
        return count>=8;
    };
    require(onSupport(),"quota di appoggio rispettata");
    const auto checkPose=[](CadViewport *v,int faces) {
        const auto &out=v->extrusions().at(1);
        if (!out.error.isEmpty() || !out.forgeBody || int(out.forgeBody->faces().size())!=faces) return false;
        int onPlane=0;
        for(auto pt:vertexReferences(*out.forgeBody)) if (std::abs(pt.z-20)<1e-7) ++onPlane;
        return onPlane>=8 && out.move.mate.offset==20;
    };
    require(checkPose(parent,12),"traslazione rigida");
    window.findChild<QAction *>("refreshLinkedParts")->trigger();
    box.origin[0]=4; box.origin[1]=-1; box.origin[2]=2;
    box.size[0]=2; box.size[1]=12; box.size[2]=3;
    require(part.createPrimitive(box,"Utensile").isEmpty()
        && part.createBoolean(::BooleanOperation::Difference,0,{1},"Scanalatura").isEmpty(),"divide faccia di appoggio");
    const int faces=int(part.extrusions().last().forgeBody->faces().size())+6;
    require(faces>12 && saveDocumentFile(partPath,part.currentDocument(),false).isEmpty(),"salva scanalatura");
    QElapsedTimer timer;
    timer.start();
    while (!checkPose(parent,faces) && timer.elapsed()<4000) {
        QApplication::processEvents();
        QThread::msleep(10);
    }
    require(checkPose(parent,faces),"propagazione parte annidata e faccia divisa");
    int updated=0;
    require(!missing.refreshLinkedPart(subPath,updated).isEmpty() && updated==0 && checkPose(&missing,12),"nessuna scelta se punto rimosso fra due frammenti");
    require(machine.refreshLinkedPart(topPath,updated).isEmpty() && updated==1 && onSupport() &&
            Flexible::Configuration::read(machine.extrusions()[0].importData).encode()==planePose.encode(),
            "topologia parte modificata, posa e vincolo interno conservati");
    require(pin.refreshLinkedPart(subPath,updated).isEmpty() && updated==1,"aggiorna perno su secondo corpo");
    const auto &pinOut=pin.extrusions().last();
    const auto newId=pinOut.move.mate.refs.first().point.subshape;
    require(newId!=vertex.point.subshape && norm(pinOut.forgeBody->vertex(VertexId(newId)).point)<1e-8,
            "vertice rinumerato resta all'origine");
    parent->undo(); require(checkPose(parent,12),"annulla gruppo");
    parent->redo(); require(checkPose(parent,faces),"ripristina gruppo");
    CadViewport reopened;
    DocumentState saved;
    require(saveDocumentFile(topPath,parent->currentDocument(),false).isEmpty() && loadDocumentFile(topPath,saved).isEmpty(),"salva riferimenti rimappati");
    reopened.loadDocument(std::move(saved));
    require(checkPose(&reopened,faces),"riapre riferimenti rimappati");
    box.origin[0]=80;
    require(sub.createPrimitive(box,"Nuovo componente").isEmpty() && saveDocumentFile(subPath,sub.currentDocument(),false).isEmpty(),
            "aggiunta di un componente nel sottoassieme");
    require(reopened.refreshLinkedPart(subPath,updated).isEmpty() && updated==1 && checkPose(&reopened,faces+6),
            "nuovo membro acquisito senza perdere l'appoggio");
}

static void nestedMechanismTests(const QString &source,bool cache) {
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;
    QTemporaryDir dir;
    const auto mechanism=dir.filePath("meccanismo.asm");
    require(QFile::copy(source,mechanism),"copia meccanismo per test");
    const auto support=dir.filePath("supporto.asm");
    const auto module=dir.filePath("modulo.asm");
    const auto main=dir.filePath("macchina.asm");
    CadViewport base,intermediate,machine;
    const auto attach=[](CadViewport &v,const QString &path) {
        v.setAssemblyDocument(true);
        require(insertAssemblyPart(&v,path).isEmpty() && v.setSubassemblyFlexible(0,true),
                "inserimento livello flessibile");
    };
    attach(base,mechanism);
    GeometryRef fixed,vertex;
    fixed.kind=0;
    vertex.kind=3;
    vertex.index=0;
    vertex.featureId=base.extrusions()[0].featureId;
    for (const auto &v:vertexReferences(*base.extrusions()[0].forgeBody))
        if (std::hypot(v.x,v.y,v.z)<1e-8) { vertex.point=v; break; }
    ExtrusionObject joint;
    joint.feature=BodyFeature::Transform;
    joint.firstBody=0;
    joint.move.mate.kind=MateKind::Points;
    joint.move.mate.refs={vertex,fixed};
    require(base.createBody(joint,{0}).isEmpty() && saveDocumentFile(support,base.currentDocument(),cache).isEmpty(),
            "vincolo nel livello intermedio");
    attach(intermediate,support);
    ExtrusionObject translation;
    translation.feature=BodyFeature::Transform;
    translation.firstBody=0;
    translation.move.translation[0]=15;
    require(intermediate.createBody(translation,{0}).isEmpty() &&
            saveDocumentFile(module,intermediate.currentDocument(),cache).isEmpty(),"modulo traslato");
    attach(machine,module);
    machine.resize(800,600);
    machine.setViewNormal(0);
    machine.fitAll();
    machine.setAssemblyDragMode(true);
    const auto initial=machine.extrusions()[0].importData;
    const QPointF a=machine.loftControlScreen({14.85,2.06,1}),b=a+QPointF(-20,0);
    QMouseEvent down(QEvent::MouseButtonPress,a,a,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QMouseEvent move(QEvent::MouseMove,b,b,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
    QMouseEvent up(QEvent::MouseButtonRelease,b,b,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(&machine,&down);
    QApplication::sendEvent(&machine,&move);
    require(machine.extrusions()[0].importData==initial,"anteprima annidata isolata");
    QApplication::sendEvent(&machine,&up);
    machine.setAssemblyDragMode(false);
    const auto data=machine.extrusions()[0].importData;
    auto config=Flexible::Configuration::read(data);
    for (int i=0;i<2;++i) {
        require(config.poses.isEmpty() && config.nested.size()==1,"il gesto attraversa il gruppo flessibile");
        config=Flexible::Configuration::decode(config.nested.first().config);
    }
    require(config.poses.size()==3,"selezione delle aste al terzo livello");
    for (const auto &pose:config.poses) require(pose.angles==QVector<double>{60},"angolo della catena annidata");
    bool fixedPin=false,movedPin=false;
    for (const auto &v:vertexReferences(*machine.extrusions()[0].forgeBody)) {
        fixedPin|=std::hypot(v.x-15,v.y,v.z)<1e-7;
        movedPin|=std::hypot(v.x-17,v.y-std::sqrt(12.),v.z)<1e-7;
    }
    require(fixedPin && movedPin,"perni effettivi dopo posa, appoggio e traslazione");
    machine.undo();
    require(machine.extrusions()[0].importData==initial,"un solo undo per tre livelli");
    machine.redo();
    require(machine.extrusions()[0].importData==data && insertAssemblyPart(&machine,module).isEmpty(),
            "ripristino e seconda istanza indipendente");
    require(saveDocumentFile(main,machine.currentDocument(),cache).isEmpty(),"salva posa annidata");
    DocumentState saved;
    require(loadDocumentFile(main,saved).isEmpty(),"legge posa annidata");
    CadViewport reopened;
    reopened.loadDocument(std::move(saved));
    int updated=0;
    require(reopened.refreshLinkedPart(module,updated).isEmpty() && reopened.extrusions()[0].importData==data &&
            reopened.extrusions()[1].importData.mid(LinkedPart::geometryOffset(reopened.extrusions()[1].importData))
            ==initial.mid(LinkedPart::geometryOffset(initial)),"rigenera solo il ramo modificato, sorgenti intatte");
    // Bloccare un livello intermedio arresta la discesa, anche con una posa salvata.
    require(base.setSubassemblyFlexible(0,false) && saveDocumentFile(support,base.currentDocument(),cache).isEmpty(),
            "blocca meccanismo nella sorgente");
    require(reopened.refreshLinkedPart(module,updated).isEmpty(),"aggiorna modalità interna");
    reopened.resize(800,600);
    reopened.setViewNormal(0);
    reopened.fitAll();
    reopened.setAssemblyDragMode(true);
    const QPointF c=reopened.loftControlScreen({15.55,1.98,1}),e=c+QPointF(25,0);
    QMouseEvent press(QEvent::MouseButtonPress,c,c,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease,e,e,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(&reopened,&press);
    QApplication::sendEvent(&reopened,&release);
    reopened.setAssemblyDragMode(false);
    require(reopened.extrusions()[0].importData==data,"il vincolo puntuale blocca la traslazione del gruppo rigido");
    // Una sorgente diversa allo stesso percorso non deve ricevere gli angoli precedenti.
    CadViewport replacement;
    replacement.setAssemblyDocument(true);
    PrimitiveParameters box;
    require(replacement.createPrimitive(box,"Sostituzione").isEmpty() &&
            saveDocumentFile(mechanism,replacement.currentDocument(),false).isEmpty(),"sostituzione meccanismo");
    require(!reopened.refreshLinkedPart(module,updated).isEmpty() && updated==0 && reopened.extrusions()[0].importData==data,
            "rifiuta un ramo sostituito senza alterare la posa");
}

static void closedChainTests() {
    subassemblyTests();
    linkedPartTests();
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;
    QTemporaryDir dir;
    require(dir.isValid(),"cartella assiemi");
    PdfWindow window;
    auto *menu = window.findChild<QMenu *>("assemblyMenu");
    auto *dock = window.findChild<QDockWidget *>("assemblyDock");
    auto *view = window.findChild<CadViewport *>();
    require(menu && dock && view && menu->parent() == window.menuBar()
            && !menu->menuAction()->isVisible() && dock->isHidden(), "menu fuori da Funzioni, nascosto in Modello");
    view->setAssemblyDocument(true);
    setAssemblyWorkspace(&window,true);
    const auto distinctIcons=[](QMenu *menu) {
        require(menu && !menu->actions().isEmpty(),"menu con icone");
        QList<QImage> images;
        for (auto *action:menu->actions()) {
            if (action->isSeparator()) continue;
            const auto image=action->icon().pixmap(24,24).toImage();
            require(!image.isNull() && !images.contains(image),"icone distinte per comando");
            images.append(image);
        }
    };
    require(!window.findChild<QAction *>("newAssemblyAction")->icon().isNull(),"icona nuovo assieme");
    distinctIcons(menu);
    for (auto *action:menu->actions()) if (action->menu()) distinctIcons(action->menu());
    distinctIcons(window.findChild<QMenu *>("cadRenderingMenu"));
    require(menu->menuAction()->isVisible() && !dock->isHidden(), "ambiente Assieme");
    AssemblyMate chain;
    chain.kind = MateKind::ClosedChain;
    chain.chainAngles = {60};
    const auto link = [&](int i, double length) {
        PrimitiveParameters p;
        p.size[1] = p.size[2] = 1;
        p.origin[1] = 3*i;
        p.size[0] = length;
        require(view->createPrimitive(p,QStringLiteral("Elemento %1").arg(i)).isEmpty(),"inserimento asta");
        const auto &body = view->extrusions()[i];
        for (double x : {0.,length}) {
            GeometryRef ref;
            ref.kind = 3;
            ref.index = i;
            ref.featureId = body.featureId;
            for (const auto &v : vertexReferences(*body.forgeBody))
                if (std::hypot(v.x-x,v.y-3.*i,v.z) < 1e-8) ref.point = v;
            require(ref.point.subshape >= 0,"vertice perno");
            chain.refs.append(ref);
        }
    };
    link(0,10); link(1,4); link(2,6); link(3,6);
    ClosedChainSolution solution;
    const auto solve = [&](const AssemblyMate &candidate) {
        return solveClosedChain(candidate,4,{},view->extrusions(),solution).isEmpty();
    };
    require(solve(chain) && solution.poses.size() == 3 && solution.pins.size() == 4,"quadrilatero");
    const auto elbow = solution.pins[2];
    chain.reverse = true;
    require(solve(chain) && distance(solution.pins[2],elbow)>1,"ramo opposto");
    chain.reverse = false;
    auto impossible = chain;
    impossible.chainAngles[0] = 180;
    require(!solve(impossible) && !view->positionClosedChain(impossible,-1,false).isEmpty()
            && view->extrusions().size()==4, "chiusura impossibile senza modifiche");
    require(view->positionClosedChain(chain,-1,true).isEmpty() && view->extrusions().size()==4, "anteprima di gruppo");
    require(view->positionClosedChain(chain,-1,false).isEmpty() && view->extrusions().size()==7, "conferma delle tre aste");
    const auto check = [&](CadViewport *v, double angle) {
        require(v->resultBodiesBefore(-1).size()==4,"quattro componenti distinti");
        const auto &bodies = v->extrusions();
        const auto &mate = bodies[4].move.mate;
        require(solveClosedChain(mate,4,{},bodies,solution).isEmpty(), "chiusura dopo modifica");
        for (int i = 0; i < 3; ++i) {
            const auto &out = bodies[4+i];
            require(out.forgeBody && out.move.mate.chainAngles == QVector<double>{angle},"angoli coerenti");
            for (int j = 0; j < 2; ++j) {
                bool found = false;
                for (const auto &p : vertexReferences(*out.forgeBody))
                    if (distance({p.x,p.y,p.z},solution.pins[i+j]) < 1e-7) found = true;
                require(found,"perno sulla B-rep rigenerata");
            }
        }
    };
    check(view,60);
    auto changed = view->extrusions()[5].move.mate;
    changed.chainAngles[0] = 80;
    require(view->positionClosedChain(changed,5,false).isEmpty(),"cambio angolo da biella");
    check(view,80);
    view->undo(); check(view,60);
    view->redo(); check(view,80);
    view->resize(800,600);
    view->setViewNormal(0);
    view->fitAll();
    view->setAssemblyDragMode(true);
    const QPointF a = view->loftControlScreen({-.15,2.06,1}), b = a + QPointF(-20,0);
    QMouseEvent press(QEvent::MouseButtonPress,a,a,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(view,&press);
    QMouseEvent move(QEvent::MouseMove,b,b,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(view,&move);
    check(view,80);
    QMouseEvent release(QEvent::MouseButtonRelease,b,b,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(view,&release);
    check(view,60);
    view->setAssemblyDragMode(false);
    view->undo(); check(view,80);
    refreshAssemblyTree(&window,view);
    require(dock->findChild<QTreeWidget *>("assemblyComponents")->topLevelItemCount()==4,"pannello componenti");
    for (bool cache : {false,true}) {
        const auto path = dir.filePath(cache ? "con.asm" : "senza.asm");
        require(saveDocumentFile(path,view->currentDocument(),cache).isEmpty(),"salva file assieme");
        QFile file(path);
        require(file.open(QIODevice::ReadOnly) && file.read(4)=="FASM","firma FASM");
        file.close();
        PdfWindow reopened;
        require(reopened.openDocumentPathInPlace(path) && reopened.property("assemblyWorkspace").toBool(),
                "riapertura automatica ambiente");
        auto *other = reopened.findChild<CadViewport *>();
        require(other && other->assemblyDocument() && other->rebuildAllFeatures()==0,"rigenera file assieme");
        check(other,80);
        nestedMechanismTests(path,cache);
        CadViewport copy;
        copy.setAssemblyDocument(true);
        require(insertAssemblyPart(&copy,path).isEmpty() && copy.extrusions().size()==1,"sottoassieme rigido");
        require(copy.rebuildAllFeatures()==0 && copy.extrusions().last().solid,"solidi incorporati rigenerabili");
        require(copy.setSubassemblyFlexible(0,true),"attiva sottoassieme flessibile");
        copy.resize(800,600);
        copy.setViewNormal(0);
        copy.fitAll();
        copy.setAssemblyDragMode(true);
        const QPointF start=copy.loftControlScreen({-.15,2.06,1}), end=start+QPointF(-20,0);
        QMouseEvent down(QEvent::MouseButtonPress,start,start,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QMouseEvent drag(QEvent::MouseMove,end,end,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QMouseEvent up(QEvent::MouseButtonRelease,end,end,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        const auto initial=copy.extrusions()[0].importData;
        QApplication::sendEvent(&copy,&down);
        QApplication::sendEvent(&copy,&drag);
        require(copy.extrusions()[0].importData==initial,"anteprima non distruttiva");
        QApplication::sendEvent(&copy,&up);
        copy.setAssemblyDragMode(false);
        const auto posed=copy.extrusions()[0].importData;
        const auto config=Flexible::Configuration::read(posed);
        require(config.enabled && config.poses.size()==3,"tre aste interne mosse insieme");
        for (const auto &pose:config.poses) require(pose.angles==QVector<double>{60},"angolo interno aggiornato");
        require(posed.mid(LinkedPart::geometryOffset(posed))!=initial.mid(LinkedPart::geometryOffset(initial)),
                "geometria del meccanismo aggiornata");
        copy.undo();
        require(copy.extrusions()[0].importData==initial,"un undo per gesto");
        copy.redo();
        require(copy.setSubassemblyFlexible(0,false),"blocca posa");
        const auto locked=copy.extrusions()[0].importData;
        require(locked.mid(LinkedPart::geometryOffset(locked))==posed.mid(LinkedPart::geometryOffset(posed)),
                "rigido conserva posa");
        require(insertAssemblyPart(&copy,path).isEmpty(),"seconda istanza");
        const auto top=dir.filePath("padre.asm");
        require(saveDocumentFile(top,copy.currentDocument(),cache).isEmpty(),"salva posa locale");
        DocumentState state;
        require(loadDocumentFile(top,state,documentOpenReadLimits()).isEmpty(),"riapre posa");
        CadViewport saved;
        saved.loadDocument(std::move(state));
        int updated=0;
        require(saved.refreshLinkedPart(path,updated).isEmpty() && saved.extrusions()[0].importData==locked &&
                !Flexible::Configuration::read(saved.extrusions()[1].importData).enabled &&
                saved.extrusions()[1].importData.mid(LinkedPart::geometryOffset(saved.extrusions()[1].importData))
                ==initial.mid(LinkedPart::geometryOffset(initial)),"due pose indipendenti e sorgente intatta");
    }
    setAssemblyWorkspace(&window,false);
    require(!menu->menuAction()->isVisible() && dock->isHidden(),"ritorno al modello");
}

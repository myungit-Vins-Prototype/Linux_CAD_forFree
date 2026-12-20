static void componentEditTests() {
    using namespace ForgeCad;
    QTemporaryDir directory;
    const auto path=directory.filePath("parte.prt");
    const auto nested=directory.filePath("gruppo.asm");
    CadViewport author;
    PrimitiveParameters box;
    box.size[0]=box.size[1]=box.size[2]=6;
    require(author.createPrimitive(box,"Parte").isEmpty() &&
            saveDocumentFile(path,author.currentDocument()).isEmpty(),"parte per apertura contestuale");
    CadViewport group;
    group.setAssemblyDocument(true);
    require(group.createPrimitive(box,"Interno").isEmpty() &&
            saveDocumentFile(nested,group.currentDocument()).isEmpty(),"gruppo per apertura contestuale");
    DocumentTabsWindow host;
    auto *page=host.newModel();
    auto *view=page->viewport_;
    view->setAssemblyDocument(true);
    setAssemblyWorkspace(page,true);
    view->resize(900,600);
    require(insertAssemblyPart(view,path).isEmpty(),"inserimento prima della modifica");
    view->selectObject(SceneObjectKind::Extrusion,0);
    page->findChild<QAction *>("assemblyFixed")->trigger();
    refreshAssemblyTree(page,view);
    auto *tree=page->findChild<QTreeWidget *>("assemblyComponents");
    require(tree && tree->topLevelItemCount()==1 && tree->topLevelItem(0)->childCount()==1,"vincolo in elenco");
    const auto choose=[&](auto showMenu) {
        QObject guard;
        bool found=false;
        QTimer::singleShot(0,&guard,[&] {
            auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if (!menu) return;
            auto *open=menu->findChild<QAction *>("assemblyOpenComponent");
            menu->close();
            found=open && open->isEnabled();
            if (found) open->trigger();
        });
        showMenu();
        require(found,"Apri in modifica nel menu contestuale");
    };
    const auto fromTree=[&](QTreeWidgetItem *item) {
        const auto pos=tree->visualItemRect(item).center();
        require(tree->itemAt(pos)==item,"riga nel pannello assieme");
        choose([&]{tree->customContextMenuRequested(pos);});
    };
    fromTree(tree->topLevelItem(0)->child(0));
    auto *tabs=host.documentTabs();
    require(tabs->count()==2 && tabs->currentWidget()==host.findDocument(path),"il vincolo apre il PRT in scheda");
    host.activateDocument(page);
    view->setViewNormal(0);
    view->fitAll();
    view->ensureVisibleBodyDisplays();
    const QPoint at=QPointF(view->loftControlScreen({3,3,6})).toPoint();
    choose([&]{
        QContextMenuEvent event(QContextMenuEvent::Mouse,at,view->mapToGlobal(at));
        view->contextMenuEvent(&event);
    });
    require(tabs->count()==2 && tabs->currentWidget()==host.findDocument(path) &&
            view->extrusions().last().move.mate.kind==MateKind::Fixed,"la vista riusa la scheda senza toccare il vincolo");
    host.activateDocument(page);
    require(insertAssemblyPart(view,nested).isEmpty(),"inserimento sottoassieme");
    refreshAssemblyTree(page,view);
    fromTree(tree->topLevelItem(1));
    require(tabs->count()==3 && tabs->currentWidget()==host.findDocument(nested),"apertura ASM dal componente");
    host.activateDocument(page);
    ExtrusionObject copy;
    copy.feature=BodyFeature::Transform;
    copy.name="Copia";
    copy.firstBody=1;
    copy.move.copy=true;
    copy.move.axis={};
    require(view->createBody(copy,{}).isEmpty(),"copia di un componente vincolato");
    refreshAssemblyTree(page,view);
    fromTree(tree->topLevelItem(2));
    require(tabs->currentWidget()==host.findDocument(path) && tabs->count()==3,"copia collegata al PRT padre");
    host.activateDocument(page);
    require(view->createPrimitive(box,"Locale").isEmpty(),"componente locale");
    refreshAssemblyTree(page,view);
    fromTree(tree->topLevelItem(3));
    require(!page->property("assemblyWorkspace").toBool() && view->selection().index==4 &&
            tabs->currentWidget()==page && tabs->count()==3,"modifica locale senza nuova scheda");
}
// Incluso nel friend ViewportInteractionTest.
static void assemblyGizmoTests() {
    componentEditTests();
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;
    {
        PdfWindow window;
        auto *scene=window.findChild<CadViewport *>();
        scene->setAssemblyDocument(true);
        setAssemblyWorkspace(&window,true);
        scene->resize(900,600);
        PrimitiveParameters block;
        block.size[0]=block.size[1]=block.size[2]=6;
        require(scene->createPrimitive(block,"Primo").isEmpty(),"primo componente");
        block.origin[0]=14;
        require(scene->createPrimitive(block,"Secondo").isEmpty(),"secondo componente");
        scene->setViewNormal(0);
        scene->fitAll();
        scene->ensureVisibleBodyDisplays();
        const auto click=[&](QVector3D point,Qt::KeyboardModifiers mods) {
            const auto at=scene->loftControlScreen(point);
            for (auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
                QMouseEvent event(type,at,scene->mapToGlobal(at),Qt::LeftButton,
                    type==QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,mods);
                QApplication::sendEvent(scene,&event);
            }
        };
        auto *copyAction=window.findChild<QAction *>("assemblyQuickCopy");
        require(copyAction && !copyAction->icon().isNull(),"comando di copia rapida");
        copyAction->trigger();
        click({3,3,6},Qt::NoModifier);
        click({17,3,6},Qt::NoModifier);
        auto *copyMenu=scene->findChild<QMenu *>("quickCopyMenu");
        require(copyMenu,"vincoli della copia al puntatore");
        copyMenu->close();
        require(scene->extrusions().size()==2,"annullamento senza copia residua");
        QApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        copyAction->trigger();
        click({3,3,6},Qt::NoModifier);
        click({17,3,6},Qt::NoModifier);
        copyMenu=scene->findChild<QMenu *>("quickCopyMenu");
        require(copyMenu,"riapertura copia");
        auto *offset=copyMenu->findChild<QDoubleSpinBox *>("copyDistance");
        auto *again=copyMenu->findChild<QCheckBox *>("repeatCopy");
        require(offset && again,"distanza e ripetizione della copia");
        offset->setValue(2.5);
        again->setChecked(true);
        QAction *apply=nullptr;
        for (auto *action:copyMenu->actions())
            if (action->data().toInt()==int(MateKind::Coincident)) apply=action;
        require(apply,"copia con coincidenza");
        apply->trigger();
        copyMenu->close();
        QApplication::processEvents();
        const auto &parts=scene->extrusions();
        require(parts.size()==4 && scene->referencePicking(),"ripeti conserva la selezione del padre");
        QKeyEvent stopCopy(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
        QApplication::sendEvent(scene,&stopCopy);
        require(!scene->referencePicking(),"Esc termina la ripetizione");
        require(parts[0].visible && parts[0].forgeBody==parts[2].forgeBody &&
                parts[2].modelBodyId!=parts[0].modelBodyId && parts[3].modelBodyId==parts[2].modelBodyId &&
                parts[3].move.mate.refs[0].index==2 && parts[3].move.mate.refs[1].index==1 &&
                parts[3].move.mate.offset==2.5,"padre condiviso e vincoli locali");
        const auto sharedMesh=[&](const auto &features) {
            const auto &mesh=features.at(3).display;
            return mesh.instancedBase && mesh.instanceTransforms.size()==1 &&
                   mesh.instancedBase->vertices.storageKey()==features.at(0).display.vertices.storageKey() &&
                   mesh.instancedBase->edges.constData()==features.at(0).display.edges.constData() &&
                   (mesh.instanceTransforms.first().map(features.at(0).display.vertices.first())-
                    mesh.vertices.first()).length()<1.e-5;
        };
        require(sharedMesh(parts),"mesh GPU del padre e posa per istanza");
        QByteArray copyBytes;
        DocumentState copyState;
        require(encodeDocument(scene->currentDocument(),copyBytes,true).isEmpty() &&
                decodeDocument(copyBytes,copyState).isEmpty(),"serializza la copia");
        CadViewport reopened;
        reopened.loadDocument(std::move(copyState));
        reopened.ensureVisibleBodyDisplays();
        const auto &restored=reopened.extrusions();
        require(restored.size()==4 && restored[0].forgeBody==restored[2].forgeBody && restored[3].forgeBody &&
                restored[3].move.mate.offset==2.5 && sharedMesh(restored),"riapre la copia condivisa");
        reopened.setTessellationQuality(2);
        require(sharedMesh(restored) && restored[3].display.quality==2,"cambio qualità condiviso");
        auto changed=reopened.currentDocument();
        changed.extrusions[0].primitive.size[0]=12;
        for (auto &feature:changed.extrusions) feature.cachedGeometry=false;
        reopened.loadDocument(std::move(changed));
        reopened.ensureVisibleBodyDisplays();
        require(restored[0].forgeBody==restored[2].forgeBody && sharedMesh(restored) &&
                restored[3].forgeBody && restored[3].error.isEmpty(),"rigenera dal padre con il vincolo locale");
        scene->undo();
        require(scene->extrusions().size()==2,"un solo annulla per copia e vincolo");
        scene->redo();
        require(scene->extrusions().size()==4,"ripristina copia e vincolo");
        scene->undo();
        scene->ensureVisibleBodyDisplays();
        auto *fixed=window.findChild<QAction *>("assemblyFixed");
        require(fixed && window.findChild<QAction *>("assemblyCoincidentFaces"),"azioni assieme visibili");
        click({3,3,6},Qt::ControlModifier);
        require(scene->referencePicking(),"Ctrl+clic avvia la coppia");
        click({17,3,6},Qt::NoModifier);
        auto *popup=scene->findChild<QMenu *>("quickMateMenu");
        require(popup && !popup->actions().isEmpty() && popup->actions().first()->data().toInt()==int(MateKind::Coincident),
                "menu vicino al puntatore dopo seconda faccia");
        popup->close();
        bool pickedFaces=false;
        QTimer::singleShot(20,scene,[&] {
            for (auto *widget:QApplication::allWidgets()) {
                auto *dialog=qobject_cast<QDialog *>(widget);
                if (!dialog || !dialog->windowTitle().contains("Facce coincidenti")) continue;
                auto *spin=dialog->findChild<QDoubleSpinBox *>();
                auto *buttons=dialog->findChild<QDialogButtonBox *>("functionCommitButtons");
                if (spin && buttons && scene->referencePicking() && scene->refPickRoles_==DatumRoleFace) {
                    const bool zero=spin->value()==0;
                    click({3,3,6},Qt::NoModifier);
                    const bool second=scene->referencePicking() && scene->refPickRoles_==DatumRoleFace;
                    click({17,3,6},Qt::NoModifier);
                    spin->setValue(2.5);
                    pickedFaces=zero && second && !scene->referencePicking() && spin->value()==2.5 &&
                        buttons->button(QDialogButtonBox::Ok)->isEnabled();
                }
                dialog->reject();
                break;
            }
        });
        window.findChild<QAction *>("assemblyCoincidentFaces")->trigger();
        require(pickedFaces,"pannello con due selezioni esplicite di faccia e distanza modificabile");
        const auto ref=[&](int i,int kind) {
            const auto &body=scene->extrusions().at(i);
            GeometryRef r;
            r.index=i; r.featureId=body.featureId; r.kind=kind;
            const auto &shape=*body.forgeBody;
            if (kind==3) r.point=vertexReferences(shape).first();
            else if (kind==4) {
                for (auto id:shape.edges()) {
                    const auto &edge=shape.edge(id);
                    r.point=edgeReference(shape,id,edge.curve->point((edge.range.lo+edge.range.hi)*.5));
                    break;
                }
            } else for (auto id:shape.faces()) {
                r.point=faceReference(shape,id,{i ? 17. : 3.,3,6});
                ResolvedRef face;
                if (resolveGeometryRef(r,2,{},scene->extrusions(),face,nullptr) && face.direction.z()>.999) break;
            }
            return r;
        };
        const auto options=[&](int a,int b) {return suggestedMates(ref(0,a),ref(1,b),{},scene->extrusions());};
        const auto points=options(3,3),planes=options(5,5),lines=options(4,4),mixed=options(5,3);
        require(points.size()==2 && points[0].kind==MateKind::Points && points[1].kind==MateKind::Slot,
                "vertici propongono coincidenza e asola");
        require(lines.size()==2 && lines[0].kind==MateKind::Coaxial && lines[1].kind==MateKind::Screw,
                "spigoli propongono coassiale e vite");
        require(mixed.size()==1 && mixed.first().kind==MateKind::PointPlane && mixed.first().refs[0].index==1,
                "punto piano in ordine inverso");
        require(planes.size()==1 && planes.first().kind==MateKind::Coincident,"due facce planari");
        auto mate=planes.first();
        mate.reverse=false;
        AssemblyFreedom freedom;
        Transform3 pose;
        QString error;
        require(solveAssembly(mate,0,2,{},scene->extrusions(),pose,&error,freedom) &&
                freedom.translations==2 && freedom.rotations==1,"coincidenza planare con tre GDL");
        mate.offset=2.5;
        require(solveAssembly(mate,0,2,{},scene->extrusions(),pose,&error,freedom) &&
                std::abs(pose.applyToPoint({3,3,6}).z()-8.5)<1e-6,"distanza modificabile tra facce");
        auto wrong=mate;
        wrong.refs[1].kind=1;
        require(!solveAssembly(wrong,0,2,{},scene->extrusions(),pose,&error,freedom),"richiede faccia esplicita");
        ExtrusionObject joint;
        joint.feature=BodyFeature::Transform;
        joint.firstBody=0;
        joint.move.mate=mate;
        require(scene->createBody(joint,{0}).isEmpty(),"applica vincolo tra facce");
        scene->selectObject(SceneObjectKind::Extrusion,2);
        fixed->trigger();
        require(scene->extrusions().size()==4 && scene->extrusions().last().move.mate.kind==MateKind::Fixed,"fissa selezione");
        auto lock=scene->extrusions().last().move.mate;
        AssemblyMotion motion;
        motion.translation={1,2,3}; motion.rotation={0,0,.2};
        require(solveAssembly(lock,2,3,{},scene->extrusions(),pose,&error,freedom,&motion)
            && !freedom.translations && !freedom.rotations && distance(pose.applyToPoint({4,6,9}),{4,6,9})<1.e-9,
            "fisso non consente rotazione o traslazione");
        scene->selectObject(SceneObjectKind::Extrusion,3);
        require(!scene->layoutAssemblyGizmo(),"gizmo nascosto su componente fisso");
        QByteArray bytes;
        DocumentState state;
        require(encodeDocument(scene->currentDocument(),bytes,false).isEmpty() && decodeDocument(bytes,state).isEmpty()
            && state.extrusions.at(2).move.mate.offset==2.5 && state.extrusions.at(2).move.mate.kind==MateKind::Coincident
            && state.extrusions.last().move.mate.kind==MateKind::Fixed,"salva e riapre coincidenza e fisso");
        fixed->trigger();
        require(scene->extrusions().last().suppressed,"sblocca il componente");
        scene->undo();
        require(!scene->extrusions().last().suppressed,"annulla lo sblocco");
    }
    CadViewport v;
    v.resize(800,600);
    v.setAssemblyDocument(true);
    v.setAssemblyGizmoEnabled(true);
    // Assieme Astina: il punto disegnato cambia a ogni evento. La corsa
    // lungo Z deve dipendere solo dal pixel iniziale e da quello corrente.
    {
        CadViewport guide;
        guide.resize(1280,800);
        guide.setAssemblyDocument(true);
        guide.setAssemblyGizmoEnabled(true);
        PrimitiveParameters pin;
        pin.kind=PrimitiveKind::Cylinder;
        pin.size[0]=4; pin.size[1]=25; pin.size[2]=25;
        require(guide.createPrimitive(pin,"Perno").isEmpty(),"perno per coassiale");
        GeometryRef moving,axis;
        moving.kind=5; moving.index=0;
        axis.kind=2; axis.index=2;
        const auto &shape=*guide.extrusions().first().forgeBody;
        for (auto id:shape.faces()) {
            moving.point=faceReference(shape,id,{4,0,1});
            ResolvedRef ref;
            if (resolveGeometryRef(moving,1,{},guide.extrusions(),ref,nullptr) && ref.hasLine) break;
        }
        ExtrusionObject joint;
        joint.feature=BodyFeature::Transform;
        joint.firstBody=0;
        joint.move.mate.kind=MateKind::Coaxial;
        joint.move.mate.refs={moving,axis};
        require(guide.createBody(joint,{0}).isEmpty(),"vincolo coassiale del perno");
        guide.setViewNormal(1);
        guide.fitAll();
        guide.ensureBodyDisplay(1);
        guide.selectObject(SceneObjectKind::Extrusion,1);
        require(guide.layoutAssemblyGizmo(),"gizmo coassiale");
        const auto g=guide.assemblyGizmo_;
        const auto from=g.arrows[2].toPoint();
        require(guide.beginAssemblyDrag(from,false,2) && guide.assemblyDrag_.index==1,"avvio trascinamento coassiale");
        const QPointF direction=(g.arrows[2]-g.center)/82.;
        const auto check=[&](int dy) {
            guide.moveAssemblyDrag(from+QPoint(0,dy),false);
            const auto shift=guide.assemblyDrag_.pivot-g.pivot;
            require(guide.preview_.valid && std::abs(shift.z()-dy*g.scale*direction.y())<1.e-4 &&
                    std::hypot(shift.x(),shift.y())<1.e-5,"gizmo coassiale continuo e reversibile");
        };
        for (int dy=1;dy<=150;++dy) check(dy);
        for (int dy:{150,70,21,-40,70}) check(dy);
        guide.moveAssemblyDrag(from+QPoint(0,70),true);
        require(std::abs(guide.extrusions().last().move.mate.slide[2]-70*g.scale*direction.y())<1.e-4,
                "conferma coassiale uguale all'anteprima");

        // Assieme_Piastra: la coincidenza deve poter ricalcolare il coassiale
        // sul perno originale, anche se la vista mostra solo lo stadio 1.
        PrimitiveParameters plate;
        plate.size[0]=plate.size[1]=16;
        plate.size[2]=5;
        require(guide.createPrimitive(plate,"Piastra").isEmpty(),"piastra di appoggio");
        const auto planar=[&](int i, double sign) {
            const auto &body=guide.extrusions().at(i);
            GeometryRef face;
            face.kind=5;
            face.index=i;
            face.featureId=body.featureId;
            for (auto id:body.forgeBody->faces()) {
                face.point=faceReference(*body.forgeBody,id,{1,1,0});
                ResolvedRef resolved;
                if (resolveGeometryRef(face,3,{},guide.extrusions(),resolved,nullptr) &&
                    resolved.hasPlane && sign*resolved.direction.z()>.999) return face;
            }
            return GeometryRef{};
        };
        ExtrusionObject seat;
        seat.feature=BodyFeature::Transform;
        seat.firstBody=1;
        seat.move.mate.kind=MateKind::Coincident;
        seat.move.mate.reverse=true;
        seat.move.mate.refs={planar(1,-1),planar(2,1)};
        guide.requestPreview(seat);
        QElapsedTimer timer;
        timer.start();
        while (guide.previewPending() && timer.elapsed()<10000) QApplication::processEvents();
        require(guide.preview_.valid && guide.preview_.geometry,qPrintable(guide.previewError()));
        require(guide.createBody(seat,{1}).isEmpty(),"conferma coincidenza dopo coassiale");
        AssemblyFreedom freedom;
        Transform3 pose;
        QString error;
        require(solveAssembly(seat.move.mate,1,3,{},guide.extrusions(),pose,&error,freedom) &&
                freedom.translations==0 && freedom.rotations==1,"rimane la sola rotazione sul perno");
    }
    PrimitiveParameters box;
    box.size[0]=10; box.size[1]=6; box.size[2]=4;
    require(v.createPrimitive(box,"Slitta").isEmpty(),"solido per gizmo");
    {
        const auto wait=[&] {
            QElapsedTimer timer;
            timer.start();
            while (v.assemblyBatch_ && timer.elapsed()<5000) QApplication::processEvents();
            require(!v.assemblyBatch_,"termine batch asincrono");
        };
        auto rename=[](DocumentState &state) {
            state.extrusions[0].name="Posa provvisoria";
            return QString{};
        };
        v.queueAssemblyBuild(0,0,rename);
        v.queueAssemblyBuild(0,0,[](DocumentState &){return QStringLiteral("Vincolo non risolto");});
        wait();
        require(v.extrusions().first().name=="Slitta","nessuna conferma parziale su errore");
        v.queueAssemblyBuild(0,0,rename);
        v.documentChanged();
        QApplication::processEvents();
        require(!v.assemblyBatch_ && v.extrusions().first().name=="Slitta","scarta conferma obsoleta");
        v.queueAssemblyBuild(0,0,rename);
        require(v.extrusions().first().name=="Slitta","nessuna mutazione prima della conferma");
        wait();
        require(v.extrusions().first().name=="Posa provvisoria","applica conferma asincrona");
        v.undo();
        require(v.extrusions().first().name=="Slitta","annulla conferma asincrona");
    }
    v.setViewNormal(0);
    v.fitAll();
    v.ensureBodyDisplay(0);
    // Due pose sulla stessa mesh, senza separare gli array Qt condivisi.
    {
        const auto &base=v.extrusions().first().display;
        const auto pose=Transform3::translation({3,-5,9})*Transform3::rotation({2,1,0},{1,2,3},.83);
        const auto cpu=assemblyDisplay(base,pose);
        auto &preview=v.preview_;
        preview.valid=preview.sceneResult=true;
        preview.key="assembly-motion";
        preview.definition.feature=BodyFeature::Transform;
        preview.replaced={0};
        preview.display=assemblyDisplay(base,pose,&preview.assemblyModels);
        preview.additionalDisplays.append(assemblyDisplay(base,pose.inverted(),&preview.assemblyModels));
        const auto &model=preview.assemblyModels.first();
        require(!base.vertices.isEmpty() && !base.normals.isEmpty() && !base.edges.isEmpty() &&
                preview.display.vertices.storageKey()==base.vertices.storageKey() &&
                preview.display.normals.storageKey()==base.normals.storageKey() &&
                preview.display.edges.constData()==base.edges.constData(),"mesh e bordi residenti");
        for (int i=0;i<base.vertices.size();++i)
            require((model.map(base.vertices[i])-cpu.vertices[i]).length()<1.e-5f &&
                    (model.mapVector(base.normals[i])-cpu.normals[i]).length()<1.e-5f,
                    "rototraslazione GPU equivalente alla posa CPU");
        const auto frame=v.buildViewportFrame();
        require(frame.assemblyModels.size()==2 && frame.assemblyModels.first()!=frame.assemblyModels.last(),
                "pose distinte per istanza");
        bool faces=false,edges=false;
        for (const auto &pass:frame.geometry) {
            const Gui::ViewportFrame::Geometry *first=nullptr;
            for (const auto &item:pass) {
                if (item.model==0) first=&item;
                if (item.model!=1) continue;
                require(first && item.key==first->key && item.assemblyGroup<0,"chiave indipendente dalla posa");
                faces|=item.key.source==Gui::ViewportFrame::GeometryKey::Source::Faces;
                edges|=item.key.source==Gui::ViewportFrame::GeometryKey::Source::FaceEdges;
            }
        }
        require(faces && edges,"matrici su facce e bordi");
        v.clearPreview();
        require(v.preview_.assemblyModels.isEmpty(),"fine gesto libera le pose");
    }
    v.selectObject(SceneObjectKind::Extrusion,0);
    require(v.layoutAssemblyGizmo(),"gizmo alla selezione senza modalità trascina");
    QImage image(v.size(),QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    { QPainter painter(&image); v.drawAssemblyGizmo(painter); }
    const auto g=v.assemblyGizmo_;
    require(image.pixelColor(g.center.toPoint()).alpha()>0,"centro visibile");
    for (int k=0;k<3;++k) {
        require(v.assemblyHandleAt(g.arrows[k])==k,"freccia selezionabile");
        int hits=0;
        for (auto point:g.rings[k]) if (v.assemblyHandleAt(point)==k+3) ++hits;
        require(hits>20,"anello selezionabile");
    }
    const auto gesture=[](CadViewport &view,QPointF from,QPointF to) {
        QMouseEvent down(QEvent::MouseButtonPress,from,from,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QMouseEvent move(QEvent::MouseMove,to,to,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QMouseEvent up(QEvent::MouseButtonRelease,to,to,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(&view,&down);
        QApplication::sendEvent(&view,&move);
        require(view.preview_.valid,"anteprima del gizmo");
        QApplication::sendEvent(&view,&up);
    };
    gesture(v,g.arrows[0],g.arrows[0]+QPointF(35,21));
    require(v.extrusions().size()==2,"traslazione confermata");
    const auto translation=v.extrusions().last().move;
    require(std::abs(translation.translation[0])>0.01 && translation.translation[1]==0 &&
            translation.translation[2]==0,"spostamento solo X");
    v.undo();
    v.selectObject(SceneObjectKind::Extrusion,0);
    v.ensureBodyDisplay(0);
    require(v.layoutAssemblyGizmo(),"gizmo dopo undo");
    const auto ring=v.assemblyGizmo_.rings[2];
    gesture(v,ring[8],ring[24]);
    require(v.extrusions().size()==2 && v.extrusions().last().move.axis.index==2 &&
            std::abs(v.extrusions().last().move.angle-90)<2,"rotazione Z attorno al centro");
    v.undo();
    GeometryRef moving,plane;
    moving.kind=5; moving.index=0;
    plane.kind=1; plane.index=0;
    const auto &shape=*v.extrusions()[0].forgeBody;
    for (auto id:shape.faces()) {
        moving.point=faceReference(shape,id,{5,3,4});
        ResolvedRef resolved;
        if (resolveGeometryRef(moving,1,{},v.extrusions(),resolved,nullptr) && resolved.hasPlane && resolved.direction.z()>.999) break;
    }
    ExtrusionObject constraint;
    constraint.name="Guida";
    constraint.feature=BodyFeature::Transform;
    constraint.firstBody=0;
    constraint.move.mate.kind=MateKind::Planes;
    constraint.move.mate.offset=4;
    constraint.move.mate.refs={moving,plane};
    require(v.createBody(constraint,{0}).isEmpty(),"vincolo nel gruppo di prova");
    v.selectObject(SceneObjectKind::Extrusion,1);
    v.ensureBodyDisplay(1);
    require(v.layoutAssemblyGizmo(),"gizmo sul vincolo");
    const auto arrow=v.assemblyGizmo_.arrows[0];
    gesture(v,arrow,arrow+QPointF(24,18));
    require(v.extrusions().size()==2 && std::abs(v.extrusions()[1].move.mate.slide[0])>.01 &&
            v.extrusions()[1].move.mate.offset==4,"conserva appoggio durante il trascinamento");
    v.undo();
    {
        CadViewport derived;
        derived.loadDocument(v.currentDocument());
        ExtrusionObject copy;
        copy.name="Copia dipendente";
        copy.feature=BodyFeature::Transform;
        copy.firstBody=1;
        copy.move.copy=true;
        copy.move.translation[1]=12;
        require(derived.createBody(copy,{}).isEmpty(),"copia vincolata");
        ExtrusionObject scale;
        scale.name="Scala dipendente";
        scale.feature=BodyFeature::Scale;
        scale.firstBody=2;
        scale.scaleFactor=1.5;
        require(derived.createBody(scale,{2}).isEmpty(),"scala sulla copia");
        const auto initial=derived.currentDocument();
        const auto old=initial.extrusions.at(3).forgeBody;
        require(canRebuildAssembly(initial,{1}),"dipendenze di modellazione accettate");
        auto build=[](DocumentState &state) {
            state.extrusions[1].move.mate.slide[0]+=5;
            return rebuildAssemblyHistory(state,{1},1);
        };
        derived.queueAssemblyBuild(1,1,build);
        QElapsedTimer timer;
        timer.start();
        while (derived.assemblyBatch_ && timer.elapsed()<5000) QApplication::processEvents();
        require(!derived.assemblyBatch_ && derived.extrusions().at(3).forgeBody!=old &&
                derived.extrusions().at(3).forgeBody && !derived.extrusions().at(3).display.vertices.isEmpty(),
                "rigenerazione asincrona della copia e della scala");
        auto reference=initial;
        reference.extrusions[1].move.mate.slide[0]+=5;
        for (auto &stage:reference.extrusions) stage.cachedGeometry=false;
        CadViewport check;
        check.loadDocument(std::move(reference));
        require(writeBodyBinary(*check.extrusions().at(3).forgeBody)==writeBodyBinary(*derived.extrusions().at(3).forgeBody),
                "geometria dipendente equivalente al rigeneratore ordinario");
        derived.undo();
        require(derived.extrusions().at(3).forgeBody==old,"annulla tutta la catena di dipendenze");
    }
    v.setAssemblyGizmoEnabled(false);
    require(!v.layoutAssemblyGizmo(),"gizmo nascosto fuori ambiente");
    QTemporaryDir directory;
    const auto path=directory.filePath("guida.asm");
    const int copies=std::clamp(qEnvironmentVariableIntValue("FORGECAD_GIZMO_BENCH"),1,500);
    box.origin[0]=18;
    require(v.createPrimitive(box,"Telaio").isEmpty() && saveDocumentFile(path,v.currentDocument(),true).isEmpty(),
            "salva guida flessibile");
    CadViewport top;
    top.resize(800,600);
    top.setAssemblyDocument(true);
    top.setAssemblyGizmoEnabled(true);
    require(insertAssemblyPart(&top,path).isEmpty() && top.setSubassemblyFlexible(0,true),"inserisce guida flessibile");
    if (copies>1) {
        const auto first=top.extrusions().first();
        QVector<ImportedPart> parts(copies-1,ImportedPart{"Guida",first.forgeBody,true,first.importData});
        require(top.importParts(parts,path).isEmpty(),"istanze per benchmark");
    }
    top.setViewNormal(0);
    top.fitAll();
    top.ensureBodyDisplay(0);
    const auto pick=top.loftControlScreen({5,3,4}).toPoint();
    FaceHit hit;
    require(top.pickBodyFace(0,pick,hit),"faccia del componente flessibile");
    top.selectObject(SceneObjectKind::Extrusion,0);
    top.selectedFace_={0,hit};
    top.rememberAssemblyPivot(0,pick,hit);
    require(top.layoutAssemblyGizmo(),"gizmo sulla faccia del sottoassieme");
    const auto from=top.assemblyGizmo_.arrows[0].toPoint();
    QElapsedTimer clock;
    clock.start();
    const auto inserted=top.flexibleSource_;
    require(top.beginAssemblyDrag(from,false,0) && top.assemblyDrag_.flexible,"trascinamento interno dal gizmo");
    require(top.flexibleSource_==inserted && inserted,"riuso sorgente e mappa di inserimento");
    const auto prep=clock.nsecsElapsed();
    const int frames=copies>1 ? 120 : 3;
    QVector<qint64> times;
    for (int i=0;i<frames;++i) {
        clock.restart();
        top.moveAssemblyDrag(from+QPoint(15+i%40,12),false);
        times.append(clock.nsecsElapsed());
        require(top.preview_.key=="flexible-motion" && top.preview_.additionalDisplays.size()==1,
                "anteprima limitata alla mesh della slitta");
    }
    std::sort(times.begin(),times.end());
    clock.restart();
    top.moveAssemblyDrag(from+QPoint(30,0),true);
    const auto confirm=clock.nsecsElapsed();
    if (copies>1) std::cerr<<"istanze="<<copies<<" preparazione_ms="<<prep/1e6
        <<" mediana_ms="<<times.at(frames/2)/1e6<<" p95_ms="<<times.at(frames*95/100)/1e6
        <<" conferma_ms="<<confirm/1e6<<std::endl;
    const auto pose=Flexible::Configuration::read(top.extrusions()[0].importData);
    require(pose.poses.size()==1 && pose.poses.first().kind==MateKind::Planes &&
            std::abs(pose.poses.first().slide[0])>.01,"posa flessibile confermata con vincolo");
    if (copies>1) require(Flexible::Configuration::read(top.extrusions().last().importData).poses.isEmpty(),
                          "altre istanze invariate");
    if (copies==1) {
        const auto saved=top.extrusions().first().importData;
        const auto cache=top.flexibleSource_;
        require(bool(cache),"sorgente risolta in cache");
        History snapshots;
        snapshots.record(top.currentDocument());
        DocumentState state;
        require(snapshots.undo(state) && state.extrusions.first().display.vertices.isEmpty()
                && state.extrusions.first().forgeBody && state.extrusions.first().importData==saved,
                "cronologia flessibile senza mesh, con geometria e posa");
        require(QFile::rename(path,path+".offline"),"isola il collegamento per undo");
        top.undo();
        require(Flexible::Configuration::read(top.extrusions().first().importData).poses.isEmpty()
                && !top.extrusions().first().display.vertices.isEmpty(),"undo flessibile offline");
        top.redo();
        require(top.extrusions().first().importData==saved && !top.extrusions().first().display.vertices.isEmpty(),
                "redo flessibile offline");
        require(top.beginFlexibleDrag(0,hit.face,pick,false,-1) && !top.assemblyDrag_.flexible
                && !top.flexibleSource_,"sorgente mancante invalida la cache");
        require(QFile::rename(path+".offline",path),"ripristina collegamento");
        require(top.beginFlexibleDrag(0,hit.face,pick,false,-1) && top.assemblyDrag_.flexible,
                "riapertura dopo invalidazione");
        const auto refreshed=top.flexibleSource_;
        top.cancelAssemblyDrag();
        require(top.beginFlexibleDrag(0,hit.face,pick,false,-1) && top.assemblyDrag_.flexible
                && top.flexibleSource_==refreshed,"riuso sorgente invariata");
        top.cancelAssemblyDrag();
    }
}

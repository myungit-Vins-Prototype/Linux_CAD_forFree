static void surfaceTools() {
    using namespace ForgeCad;
    using namespace Kernel;
    ExtrusionObject iconFeature; iconFeature.feature=BodyFeature::SurfaceTools; iconFeature.operation=-1;
    QVector<QImage> surfaceIcons;
    for(int mode=0;mode<3;++mode) {
        iconFeature.surfaceTool.mode=mode;
        const auto icon=commandIcon(ForgeCad::Gui::featureIconName(iconFeature));
        require(!icon.isNull(),"icona della funzione superficie disponibile");
        surfaceIcons.append(icon.pixmap(32).toImage());
    }
    require(surfaceIcons[0]!=surfaceIcons[1] && surfaceIcons[1]!=surfaceIcons[2] && surfaceIcons[0]!=surfaceIcons[2],"icone superfici distinte");
    require(surfaceIcons[1]!=commandIcon("loft").pixmap(32).toImage() && surfaceIcons[2]!=commandIcon("spline").pixmap(32).toImage(),"rete e poli hanno icone proprie");
    const auto imported = [](const Body &shape, const QString &name) {
        ExtrusionObject b;
        b.feature = BodyFeature::Imported;
        b.name = name;
        b.importData = QByteArray::fromStdString(writeStep({{name.toStdString(), shape, false, {0, 0, 0}, nullptr, {}}}));
        return b;
    };
    // Due giunti omonimi come in un Loft. Dopo una traslazione il punto
    // salvato cade proprio sull'altro giunto, fra due facce diverse.
    {
        ExtrusionObject stage;
        stage.featureId=3;
        stage.forgeBody=publishBody(surface_fixture::strip());
        const auto &shape=*stage.forgeBody;
        const auto edge=surface_fixture::edgeNear(shape,{10,5,0});
        const auto other=surface_fixture::edgeNear(shape,{20,5,0});
        auto names=std::make_shared<ElementNames>();
        names->body=&shape;
        for (auto f : shape.faces()) {
            names->faces.resize(std::max(names->faces.size(),std::size_t(f.index+1)));
            names->faces[f.index]={"f3:side.S0.P0"};
        }
        names->edges.resize(std::max(edge.index,other.index)+1);
        names->edges[edge.index]=names->edges[other.index]={"E(f3:side.S0.P0|f3:side.S0.P0)"};
        DeclaredHistorySnapshot snapshot;
        snapshot.names=names;
        registerResolvedHistory(stage,{},snapshot);
        const auto side=[&](FinId fin) {
            GeometryRef f,e;
            f.kind=5; e.kind=4;
            f.index=e.index=0;
            f.featureId=e.featureId=stage.featureId;
            f.point=faceReference(shape,shape.finFace(fin),{20,5,0});
            e.point=edgeReference(shape,edge,{20,5,0});
            return QVector<GeometryRef>{f,e};
        };
        const auto moving=side(shape.edge(edge).forward);
        auto fixed=side(shape.edge(edge).backward);
        require(!moving[1].point.name.isEmpty() && resolveMatchBoundary(shape,moving,fixed).edge==edge,
                "il giunto segue la coppia di facce anche oltre un omonimo");
        auto renumbered=moving;
        const auto start=[&](FinId fin) {
            return faceReference(shape,shape.finFace(fin),shape.vertex(shape.fin(fin).vertex).point);
        };
        renumbered[0].point=start(shape.edge(edge).forward);
        fixed[0].point=start(shape.edge(edge).backward);
        renumbered[0].point.subshape=1000;
        const auto recovered=resolveMatchBoundary(shape,renumbered,fixed);
        require(recovered.face==shape.finFace(shape.edge(edge).forward) && recovered.edge==edge,
                "il giunto rinumerato conserva gli estremi orientati");
        fixed[0].point.z+=1.;
        require(!resolveMatchBoundary(shape,renumbered,fixed).edge.valid(),"un solo estremo non identifica il giunto");
        fixed[0]=moving[0];
        require(!resolveMatchBoundary(shape,moving,fixed).edge.valid(),"coppia di facce perduta");
    }
    const auto clickMatch = [](CadViewport &view,const QVector3D &point) {
        const auto pos=view.projectWorldPoint(point).toPoint();
        QMouseEvent press(QEvent::MouseButtonPress,pos,pos,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease,pos,pos,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(&view,&press);
        QApplication::sendEvent(&view,&release);
    };
    // Le due facce adiacenti determinano da sole il bordo. Un nuovo clic
    // sul pulsante della superficie consente di correggere la scelta.
    {
        DocumentState state;
        state.extrusions={imported(surface_fixture::strip(),"Fascia Match")};
        CadViewport view;
        view.loadDocument(state);
        view.resize(1000,700);
        view.setViewNormal(0);
        view.fitAll();
        QMainWindow host;
        host.resize(1200,900);
        ExtrusionObject definition;
        definition.feature=BodyFeature::SurfaceTools;
        definition.name="Match Surface";
        definition.surfaceTool.mode=6;
        definition.surfaceTool.maximum=1.;
        std::exception_ptr failure;
        QTimer::singleShot(0,&host,[&] {
            auto *panel=host.findChild<QDialog *>("surfaceMatchDialog");
            try {
                require(panel && view.referencePicking(),"Match avvia la selezione nella vista");
                auto *mobile=panel->findChild<QPushButton *>("matchMoving");
                auto *fixed=panel->findChild<QPushButton *>("matchFixed");
                auto *ok=panel->findChild<QDialogButtonBox *>("functionCommitButtons")->button(QDialogButtonBox::Ok);
                require(mobile && fixed && mobile->isChecked() && !ok->isEnabled(),"attesa superficie mobile");
                clickMatch(view,{5,5,0});
                require(fixed->isChecked() && view.refMarks_.size()==1 &&
                        view.referenceFaceColors(0).count(view.refMarks_.front().point.subshape),"prima faccia evidenziata");
                clickMatch(view,{5,5,0});
                require(fixed->isChecked() && !ok->isEnabled(),"la stessa faccia non può essere la guida");
                clickMatch(view,{15,5,0});
                require(!view.referencePicking() && ok->isEnabled() && view.refMarks_.size()==4 &&
                        view.refMarks_[1].point.subshape==view.refMarks_[3].point.subshape,
                        "due facce individuano il bordo comune");
                require(view.referenceFaceColors(0).size()==2,"entrambe le facce sono evidenziate");
                const int first=view.refMarks_[1].point.subshape;
                mobile->click();
                require(view.referencePicking() && !ok->isEnabled(),"sostituzione della superficie mobile");
                clickMatch(view,{25,5,0});
                require(ok->isEnabled() && view.refMarks_[1].point.subshape!=first &&
                        view.refMarks_[1].point.subshape==view.refMarks_[3].point.subshape,
                        "sostituzione del bordo comune nella vista");
                fixed->click();
                require(view.referencePicking(),"modifica della guida prima di annullare");
                panel->reject();
            } catch (...) {
                failure=std::current_exception();
                if (panel) panel->reject();
            }
        });
        const bool ok=surfaceToolDialog(&host,&view,definition.name,-1,definition,[](const ExtrusionObject &){return QString();});
        if (failure) std::rethrow_exception(failure);
        require(!ok && !view.referencePicking() && view.refMarks_.isEmpty() && view.pickBodies_.isEmpty() &&
                !view.refPickFinished_,"annullamento Match ripulisce la vista");
    }
    // Due pezze distinte. La quota a monte della guida deve spostare il bordo
    // mobile anche dopo il passaggio attraverso il formato nativo senza cache.
    {
        const auto initialPatch = surface_fixture::patch();
        const auto guide = [&](double z) {
            return imported(transformBody(initialPatch,Transform3::translation({10,0,z})), "Guida Match");
        };
        DocumentState state;
        state.extrusions = {imported(initialPatch,"Mobile Match"),guide(.15)};
        CadViewport model;
        model.loadDocument(state);
        model.resize(1000,700);
        model.setViewNormal(0);
        model.fitAll();
        QMainWindow host;
        host.resize(1200,900);
        ExtrusionObject definition;
        definition.feature=BodyFeature::SurfaceTools;
        definition.name="Match Surface";
        definition.surfaceTool.mode=6;
        definition.surfaceTool.maximum=1.;
        std::exception_ptr failure;
        QTimer::singleShot(0,&host,[&] {
            auto *panel=host.findChild<QDialog *>("surfaceMatchDialog");
            try {
                require(panel && panel->findChild<QCheckBox *>("previewZebra"),"scheda Analisi Match Surface");
                auto *mobile=panel->findChild<QPushButton *>("matchMoving");
                auto *fixed=panel->findChild<QPushButton *>("matchFixed");
                auto *movingEdge=panel->findChild<QPushButton *>("matchMovingEdge");
                auto *fixedEdge=panel->findChild<QPushButton *>("matchFixedEdge");
                auto *order=panel->findChild<QComboBox *>("matchOrder");
                require(mobile && fixed && movingEdge && fixedEdge && order && order->count()==4 && panel->findChild<QCheckBox *>("matchRegularize") &&
                        !panel->findChild<QComboBox *>("matchMoving") && !panel->findChild<QComboBox *>("matchFixed"),
                        "Match senza elenchi di superfici");
                auto *fair=panel->findChild<QCheckBox *>("matchRegularize");
                auto *sections=panel->findChild<QCheckBox *>("matchSectionFairing");
                auto *pin=panel->findChild<QPushButton *>("previewSectionGuide");
                require(pin && !pin->isEnabled() && pin->isHidden(),"Piano attivo solo con pettine calcolato");
                require(sections && sections->isChecked() && !sections->isEnabled(),"Sezioni inattive prima della regolarizzazione");
                fair->click();
                require(sections->isEnabled(),"Guida per sezioni attivabile");
                fair->click();
                clickMatch(model,{5,5,0});
                clickMatch(model,{15,5,.15f});
                require(movingEdge->isChecked() && model.pickBodies_==QVector<int>{0} &&
                        mobile->text()!=fixed->text(),"F0 di corpi distinti riconoscibili e bordo limitato alla sorgente");
                clickMatch(model,{10,5,0});
                require(fixedEdge->isChecked() && model.pickBodies_==QVector<int>{1},"bordo limitato alla guida");
                clickMatch(model,{10,5,.15f});
                require(!model.referencePicking() && model.refMarks_.size()==4,"due bordi sovrapposti nella vista");
                order->setCurrentIndex(2);
                auto *lines=panel->findChild<QComboBox *>("previewCurvature");
                auto *hold=panel->findChild<QCheckBox *>("previewSectionHold");
                auto *fixedCut=panel->findChild<QCheckBox *>("previewSectionFixed");
                auto *coordinate=panel->findChild<QDoubleSpinBox *>("previewSectionCoordinate");
                require(lines && hold && fixedCut && coordinate,"Scelta del piano di sezione");
                fixedCut->setChecked(true);
                coordinate->setValue(4.5);
                lines->setCurrentIndex(int(PreviewInspectionOptions::Lines::SectionY));
                QElapsedTimer wait;
                wait.start();
                while (!pin->isEnabled() && wait.elapsed()<10000) QApplication::processEvents();
                require(pin->isEnabled() && hold->isEnabled(),"Pettine disponibile");
                hold->click();
                require(pin->isEnabled(),"La sezione bloccata resta selezionabile");
                pin->click();
                auto *saved=panel->findChild<QDoubleSpinBox *>("fairingPlaneCoordinate");
                auto *remove=panel->findChild<QPushButton *>("removeFairingPlane");
                require(fair->isChecked() && sections->isChecked() && saved && saved->value()==4.5 &&
                        saved->prefix().startsWith('Y') && remove,"Piano e quota trasferiti nei parametri");
                saved->setValue(6.5);
                remove->click();
                require(remove->parentWidget()->isHidden(),"Piano rimosso");
                fair->click();
                lines->setCurrentIndex(0);
                auto *buttons=panel->findChild<QDialogButtonBox *>("functionCommitButtons");
                require(buttons && buttons->button(QDialogButtonBox::Ok)->isEnabled(),"conferma Match Surface");
                buttons->button(QDialogButtonBox::Ok)->click();
            } catch (...) {
                failure=std::current_exception();
                if (panel) panel->reject();
            }
        });
        const bool ok=surfaceToolDialog(&host,&model,definition.name,-1,definition,[&](const ExtrusionObject &v) {
            definition=v;
            return QString();
        });
        if (failure) std::rethrow_exception(failure);
        require(ok && definition.surfaceTool.matchOrder==2 && definition.surfaceTool.fairingPlanes.empty(),
                "Comando Match Surface G2 senza piani residui");
        clientOk(model.createBody(definition));
        const auto z = [](const CadViewport &v) {
            const auto &shape=v.extrusions().last().forgeBody;
            require(shape && v.extrusions().last().error.isEmpty(),"risultato Match Surface disponibile");
            const auto edge=surface_fixture::edgeNear(*shape,{10,5,0});
            const auto &e=shape->edge(edge);
            return e.curve->point(.5*(e.range.lo+e.range.hi)).z();
        };
        require(std::abs(z(model)-.15)<1e-6,"Match posizionato sulla guida");
        auto data=model.currentDocument();
        QByteArray bytes;
        clientOk(encodeDocument(data,bytes,false));
        DocumentState restored;
        clientOk(decodeDocument(bytes,restored));
        const auto &p=restored.extrusions.last().surfaceTool;
        require(p.mode==6 && p.matchOrder==2 && !p.matchReverse && p.sources.size()==2 && p.targets.size()==2,
                "ordini e riferimenti Match persistenti");
        auto json=QJsonDocument::fromJson(surfaceToolsExtras(data.extrusions)).object();
        require(json["schema"].toInt()==18,"Match schema 18");
        json["schema"]=17;
        auto invalid=data.extrusions;
        require(!applySurfaceToolsExtras(QJsonDocument(json).toJson(),invalid).isEmpty(),"Match rifiuta schema vecchio");
        CadViewport reopened;
        reopened.loadDocument(restored);
        require(reopened.rebuildAllFeatures()==0 && std::abs(z(reopened)-.15)<1e-6,"ricostruzione Match G2");
        auto changed = reopened.extrusions()[1];
        changed.importData = guide(.3).importData;
        clientOk(reopened.updateBody(1,changed));
        require(std::abs(z(reopened)-.3)<1e-6,"Match segue spostamento guida");
        reopened.undo();
        require(std::abs(z(reopened)-.15)<1e-6,"Undo ripristina il giunto");
        reopened.redo();
        require(std::abs(z(reopened)-.3)<1e-6,"Redo ripristina il giunto");
        auto g3=reopened.extrusions().last();
        g3.surfaceTool.matchOrder=3;
        g3.surfaceTool.regularize=true;
        clientOk(reopened.updateBody(2,g3));
        require(std::abs(z(reopened)-.3)<1e-6 && reopened.extrusions().last().notice.contains("G3"),"Passaggio a G3");
        const auto advanced=reopened.currentDocument();
        clientOk(encodeDocument(advanced,bytes,false));
        DocumentState third;
        clientOk(decodeDocument(bytes,third));
        require(third.extrusions.last().surfaceTool.matchOrder==3 && third.extrusions.last().surfaceTool.regularize,
                "G3 e regolarizzazione persistenti");
        auto extras=QJsonDocument::fromJson(surfaceToolsExtras(advanced.extrusions)).object();
        require(extras["schema"].toInt()==19,"Schema Match G3");
        require(!third.extrusions.last().surfaceTool.sectionFairing,"Schema 19 conserva il metodo sulla rete");
        auto guided=advanced.extrusions;
        guided.last().surfaceTool.sectionFairing=true;
        const auto guidedData=surfaceToolsExtras(guided);
        auto decoded=advanced.extrusions;
        clientOk(applySurfaceToolsExtras(guidedData,decoded));
        require(decoded.last().surfaceTool.sectionFairing && decoded.last().surfaceTool.regularize,"Guida per sezioni persistente");
        auto bad=QJsonDocument::fromJson(guidedData).object();
        require(bad["schema"].toInt()==20,"Schema delle sezioni");
        guided.last().surfaceTool.fairingPlanes={{0,-3.50219683},{2,160.}};
        const auto planeData=surfaceToolsExtras(guided);
        auto cuts=QJsonDocument::fromJson(planeData).object();
        require(cuts["schema"].toInt()==21,"Schema dei piani di sezione");
        clientOk(applySurfaceToolsExtras(planeData,decoded));
        const auto &planes=decoded.last().surfaceTool.fairingPlanes;
        require(planes.size()==2 && planes[0].axis==0 && planes[0].coordinate==-3.50219683 &&
                planes[1].axis==2 && planes[1].coordinate==160.,"Piani in coordinate modello persistenti");
        clientOk(applySurfaceToolsExtras(guidedData,decoded));
        require(decoded.last().surfaceTool.fairingPlanes.empty(),"Schema 20 ripristina le sezioni automatiche");
        guided.last().surfaceTool.fairingPlanes={{3,-3,5,0,true},{3,0,5,0}};
        auto linked=QJsonDocument::fromJson(surfaceToolsExtras(guided)).object();
        require(linked["schema"].toInt()==22,"Schema delle fasce oblique");
        clientOk(applySurfaceToolsExtras(QJsonDocument(linked).toJson(),decoded));
        const auto &strip=decoded.last().surfaceTool.fairingPlanes;
        require(strip.size()==2 && strip.front().toNext && !strip.back().toNext &&
                strip.front().axis==3 && strip.front().azimuth==5 && strip.front().parallel(strip.back()),
                "Orientamento e fascia persistenti");
        for (const auto &value:QList<QByteArray>{"[[3,0,0,0,true]]","[[3,0,0,10,true],[3,1,0,11,false]]",
                "[[3,1,45,91,false]]","[[3,1,0,0,1]]","[[3,1,30,0,true],[3,1,30,0,false]]"}) {
            auto record=linked;
            auto records=record["features"].toArray();
            auto last=records.last().toObject();
            last["fairingPlanes"]=QJsonDocument::fromJson(value).array();
            records.replace(records.size()-1,last);
            record["features"]=records;
            require(!applySurfaceToolsExtras(QJsonDocument(record).toJson(),invalid).isEmpty(),"Fascia non valida");
        }
        linked["schema"]=21;
        require(!applySurfaceToolsExtras(QJsonDocument(linked).toJson(),invalid).isEmpty(),"Schema 21 rifiuta le fasce");
        auto malformed=QJsonDocument::fromJson(planeData);
        for (const auto &value:QList<QByteArray>{"[]","[[3,0]]","[[0,1],[0,1]]","[[0.5,0]]","[[2,null]]","[[1,1e15]]"}) {
            auto record=malformed.object();
            auto records=record["features"].toArray();
            auto last=records.last().toObject();
            last["fairingPlanes"]=QJsonDocument::fromJson(value).array();
            records.replace(records.size()-1,last);
            record["features"]=records;
            require(!applySurfaceToolsExtras(QJsonDocument(record).toJson(),invalid).isEmpty(),"Piano corrotto rifiutato");
        }
        cuts["schema"]=20;
        require(!applySurfaceToolsExtras(QJsonDocument(cuts).toJson(),invalid).isEmpty(),"Schema 20 rifiuta i piani");
        bad["schema"]=19;
        require(!applySurfaceToolsExtras(QJsonDocument(bad).toJson(),invalid).isEmpty(),"Schema 19 rifiuta sezioni");
        clientOk(applySurfaceToolsExtras(QJsonDocument(extras).toJson(),decoded));
        require(!decoded.last().surfaceTool.sectionFairing,"Nessun residuo delle sezioni");
        extras["schema"]=18;
        require(!applySurfaceToolsExtras(QJsonDocument(extras).toJson(),invalid).isEmpty(),"Schema 18 rifiuta G3");
        reopened.undo();
        require(reopened.extrusions().last().surfaceTool.matchOrder==2 &&
                !reopened.extrusions().last().surfaceTool.regularize,"Undo del Match G3");
        auto missing=reopened.extrusions().last();
        missing.surfaceTool.targets[1].point.name="E(inesistente)";
        missing.surfaceTool.targets[1].point.subshape=10000;
        require(!reopened.updateBody(2,missing).isEmpty() && std::abs(z(reopened)-.3)<1e-6,
                "guida mancante senza riaggancio né perdita dello stato valido");
    }

    const auto wall = [](double x) { return makePlaneSheet(Frame3(Vec3(x, 5, 0), Vec3(1, 0, 0), Vec3(0, 0, 1)), 20); };
    DocumentState document;
    document.extrusions = {imported(surface_fixture::patch(true), "NURBS con foro"), imported(wall(14), "Riferimento finale")};
    ExtrusionObject grid;
    grid.feature = BodyFeature::SpatialSketch;
    grid.name = "Curve della rete";
    grid.spatialSketch.nextId = 7;
    for (int i = 0; i < 3; ++i) {
        SpatialCurve3D e;
        e.id = i + 1;
        e.points = {{0., 5. * i, 0.}, {10., 5. * i, 1. * i}};
        grid.spatialSketch.entities.append(e);
    }
    for (int j = 0; j < 3; ++j) {
        SpatialCurve3D e;
        e.id = j + 4;
        e.points = {{5. * j, 0., 0.}, {5. * j, 10., 1. * j}};
        grid.spatialSketch.entities.append(e);
    }
    document.extrusions.append(grid);
    CadViewport view;
    view.tessellationQuality_ = 0;
    view.loadDocument(document);
    require(view.extrusions_[0].forgeBody && !surfaceBasisHash(view.extrusions_[0].forgeBody).isEmpty(), "sorgente STEP mantiene NURBS");
    ExtrusionObject network;
    network.feature = BodyFeature::SurfaceTools;
    network.surfaceTool.mode = 1;
    network.name = "Rete 3 x 3";
    for (int i = 0; i < 6; ++i) {
        GeometryRef r;
        r.kind = 9;
        r.index = 2;
        r.featureId = view.extrusions_[2].featureId;
        r.point.subshape = i + 1;
        r.point.geometry = kSpatialCurveReference;
        (i < 3 ? network.ruledFirst : network.ruledSecond).append(r);
    }
    clientOk(view.createBody(network));
    require(view.extrusions_[3].forgeBody->faces().size() == 4, "rete creata con quattro facce");
    require(bodyOperands(view.extrusions_[3]) == QVector<int>{2}, "dipendenza della rete sulle curve spaziali");
    ExtrusionObject extension;
    extension.feature = BodyFeature::SurfaceTools;
    extension.surfaceTool.mode = 0;
    extension.firstBody = 0;
    extension.name = "Estesa fino al piano";
    const auto base = view.extrusions_[0].forgeBody;
    const auto edge = surface_fixture::edgeNear(*base, Vec3(10, 5, 0));
    extension.blendEdges = {edgeReference(*base, edge, Vec3(10, 5, 0))};
    extension.extentRef.kind = 5;
    extension.extentRef.index = 1;
    extension.extentRef.featureId = view.extrusions_[1].featureId;
    const auto target = view.extrusions_[1].forgeBody;
    extension.extentRef.point = faceReference(*target, target->faces().front(), Vec3(14, 5, 0));
    extension.surfaceTool.maximum = 10;
    clientOk(view.createBody(extension));
    require(view.extrusions_[4].forgeBody && bodyOperands(view.extrusions_[4]) == QVector<int>({0, 1}),
            "estensione associativa con base e riferimento");
    require(view.extrusions_[4].modelBodyId == view.extrusions_[0].modelBodyId, "estensione continua lo stesso corpo logico");
    ExtrusionObject poles;
    poles.feature = BodyFeature::SurfaceTools;
    poles.surfaceTool.mode = 2;
    poles.firstBody = 4;
    poles.name = "Poli e pesi";
    poles.surfaceTool.basis = surfaceBasisHash(view.extrusions_[4].forgeBody);
    poles.surfaceTool.edits = {{1, 1, 0, 0, .2, 1.2}};
    clientOk(view.createBody(poles));
    require(view.extrusions_[5].forgeBody && view.extrusions_[5].modelBodyId == view.extrusions_[4].modelBodyId,
            "poli come stadio del corpo");
    const auto changed = writeBodyBinary(*view.extrusions_[5].forgeBody);
    view.undo();
    require(view.extrusions_.size() == 5, "un solo Undo per modifica poli");
    view.redo();
    require(writeBodyBinary(*view.extrusions_[5].forgeBody) == changed, "Redo esatto dei poli");
    auto keyChanged = poles;
    keyChanged.surfaceTool.edits[0].weightFactor = 1.3;
    require(CadViewport::previewKey(poles, 5) != CadViewport::previewKey(keyChanged, 5), "peso invalida anteprima");
    keyChanged = poles;
    keyChanged.surfaceTool.tolerance = 1e-5;
    require(CadViewport::previewKey(poles, 5) != CadViewport::previewKey(keyChanged, 5), "tolleranza invalida anteprima");
    auto invalid = view.extrusions_[5];
    invalid.surfaceTool.edits[0].weightFactor = -1;
    require(!view.updateBody(5, invalid).isEmpty() && writeBodyBinary(*view.extrusions_[5].forgeBody) == changed,
            "peso invalido rifiutato atomicamente");
    invalid = view.extrusions_[5];
    invalid.surfaceTool.basis = QByteArray(32, 'x');
    require(!view.updateBody(5, invalid).isEmpty(), "griglia diversa richiede riselezione esplicita");
    require(!view.moveFeatureTo(3, 0).isEmpty(), "riordino non precede dipendenze della rete");
    clientOk(view.setFeatureSuppressed(5, true));
    require(view.extrusions_[5].suppressed && view.modelBodyTip(view.modelBodyIndexForFeature(4)) == 4,
            "soppressione espone stadio precedente");
    view.undo();
    require(!view.extrusions_[5].suppressed, "Undo della soppressione");
    auto shifted = imported(wall(16), "Riferimento finale");
    clientOk(view.updateBody(1, shifted));
    require(view.extrusions_[4].forgeBody && view.extrusions_[5].forgeBody, "rigenerazione dei poli dopo modifica del riferimento");
    require(view.extrusions_[5].surfaceTool.edits[0].dz == .2, "delta dei poli conservato durante rigenerazione");
    view.undo();
    document = view.currentDocument();
    QByteArray encoded;
    clientOk(encodeDocument(document, encoded, true));
    DocumentState restored;
    clientOk(decodeDocument(encoded, restored));
    require(restored.extrusions[5].surfaceTool.basis == document.extrusions[5].surfaceTool.basis &&
                restored.extrusions[5].surfaceTool.edits[0].weightFactor == 1.2,
            "parametri poli e pesi persistono");
    require(restored.extrusions[4].surfaceTool.maximum == 10 && restored.extrusions[3].surfaceTool.mode == 1,
            "parametri estensione e rete persistono");
    for (auto &b : restored.extrusions)
        b.cachedGeometry = false;
    CadViewport rebuilt;
    rebuilt.tessellationQuality_ = 0;
    rebuilt.loadDocument(restored);
    for (const auto &b : rebuilt.extrusions_)
        require(b.error.isEmpty() && hasGeometry(b), "tutte le feature rigenerano senza cache");
    require(checkBody(*rebuilt.extrusions_[5].forgeBody).empty(), "risultato rigenerato valido");
    QDataStream header(encoded);
    header.skipRawData(7);
    quint32 size = 0;
    header >> size;
    const auto payload = testDocumentUncompress(encoded,11, size);
    const auto tag = QByteArray::fromHex("53524631");
    const int offset = payload.lastIndexOf(tag);
    require(offset > 0, "blocco estensioni presente");
    const auto extras = QJsonDocument::fromJson(surfaceToolsExtras(document.extrusions)).object();
    const auto malformed = [&](const QJsonObject &root) {
        QByteArray suffix;
        QDataStream out(&suffix, QIODevice::WriteOnly);
        out << quint32(0x53524631) << QJsonDocument(root).toJson(QJsonDocument::Compact);
        return nativeFixture(payload.left(offset) + suffix, kDocumentFormatVersion);
    };
    auto bad = extras;
    auto records = bad["features"].toArray();
    auto record = records.last().toObject();
    auto edits = record["edits"].toArray();
    edits.append(edits.first());
    record["edits"] = edits;
    records[records.size() - 1] = record;
    bad["features"] = records;
    const auto retained = restored.version.documentId;
    require(!decodeDocument(malformed(bad), restored).isEmpty() && restored.version.documentId == retained,
            "poli duplicati rifiutati senza stato parziale");
    bad = extras;
    records = bad["features"].toArray();
    records.append(records.first());
    bad["features"] = records;
    require(!decodeDocument(malformed(bad), restored).isEmpty(), "estensioni duplicate rifiutate");
    require(!decodeDocument(nativeFixture(payload.left(offset), kDocumentFormatVersion), restored).isEmpty(), "tipo nuovo senza estensioni rifiutato");
    require(!decodeDocument(nativeFixture(payload, 52), restored).isEmpty(), "declassamento del formato rifiutato");
    QByteArray retainedBytes = "intatto";
    auto invalidDocument = document;
    invalidDocument.extrusions[5].surfaceTool.edits[0].weightFactor = 0;
    require(!encodeDocument(invalidDocument, retainedBytes).isEmpty() && retainedBytes == "intatto",
            "codifica invalida non produce output parziale");
    const auto qa = QStringLiteral("/tmp/forgecad-surface-tools-qa");
    QDir().mkpath(qa);
    QMainWindow window;
    window.resize(1200, 900);
    view.resize(1000, 700);
    view.setViewNormal(0);
    view.fitAll();
    std::exception_ptr failure;
    ExtrusionObject submitted;
    // Tabella XYZ/peso, gabbia, mouse e annullamento sono esercitati sul vero pannello.
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = window.findChild<QDialog *>("surfaceToolDialog");
        try {
            require(dialog, "pannello poli aperto");
            auto *table = dialog->findChild<QTableView *>("surfacePolesTable");
            require(table && table->model()->rowCount() > 0 && view.surfacePoleOverlay_.size() == table->model()->rowCount(), "gabbia e tabella concordano");
            require(!dialog->findChild<QListWidget *>("surfaceToolEdge")->isVisible(), "controlli degli altri modi nascosti");
            const int row = table->model()->rowCount() / 2;
            const auto start = view.surfacePoleScreen(row);
            const double x = QLocale().toDouble(table->model()->index(row,2).data(Qt::EditRole).toString());
            QMouseEvent press(QEvent::MouseButtonPress, start, start, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(&view, &press);
            const auto dragGeneration=view.preview_.generation;
            QMouseEvent move(QEvent::MouseMove, start + QPointF(14, 5), start + QPointF(14, 5), Qt::NoButton, Qt::LeftButton,
                             Qt::NoModifier);
            QApplication::sendEvent(&view, &move);
            QElapsedTimer duringDrag;duringDrag.start();
            while(duringDrag.elapsed()<120)QApplication::processEvents();
            require(view.preview_.generation==dragGeneration,"nessuna ricostruzione dell'anteprima durante il trascinamento");
            require(!dialog->findChild<QDialogButtonBox *>("functionCommitButtons")->button(QDialogButtonBox::Ok)->isEnabled(),"conferma sospesa durante il trascinamento");
            QMouseEvent release(QEvent::MouseButtonRelease, start + QPointF(14, 5), start + QPointF(14, 5), Qt::LeftButton, Qt::NoButton,
                                Qt::NoModifier);
            QApplication::sendEvent(&view, &release);
            require(QLocale().toDouble(table->model()->index(row,2).data(Qt::EditRole).toString()) != x, "trascinamento modifica coordinate");
            require(view.preview_.generation>dragGeneration,"anteprima richiesta al rilascio");
            const auto point=[&](int r) {return QVector3D(QLocale().toDouble(table->model()->index(r,2).data(Qt::EditRole).toString()),QLocale().toDouble(table->model()->index(r,3).data(Qt::EditRole).toString()),QLocale().toDouble(table->model()->index(r,4).data(Qt::EditRole).toString()));};
            const auto send=[&](QEvent::Type type,QPointF p,Qt::KeyboardModifiers mods=Qt::NoModifier) {
                QMouseEvent e(type,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                    type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,mods);QApplication::sendEvent(&view,&e);
            };
            const int other=row+1,untouched=row+2;
            send(QEvent::MouseButtonPress,view.surfacePoleScreen(other),Qt::ControlModifier);
            send(QEvent::MouseButtonRelease,view.surfacePoleScreen(other),Qt::ControlModifier);
            require(view.surfacePoleSelection_.size()==2,"Ctrl aggiunge un polo senza trascinare");
            send(QEvent::MouseButtonPress,view.surfacePoleScreen(other),Qt::ControlModifier);
            send(QEvent::MouseButtonRelease,view.surfacePoleScreen(other),Qt::ControlModifier);
            require(view.surfacePoleSelection_.size()==1,"Ctrl toglie un polo");
            send(QEvent::MouseButtonPress,view.surfacePoleScreen(other),Qt::ShiftModifier);
            send(QEvent::MouseButtonRelease,view.surfacePoleScreen(other),Qt::ShiftModifier);
            require(view.surfacePoleSelection_.size()==2,"Maiusc aggiunge alla selezione");
            auto orientation=dialog->findChild<QComboBox *>("surfacePolesOrientation");
            require(orientation && !view.surfacePoleLocal_,"assi globali predefiniti");
            for(int axis=0;axis<3;++axis) {
                const auto before=point(row),second=point(other),fixed=point(untouched);
                const auto head=view.surfacePoleAxisScreen(axis),center=view.surfacePoleGizmoCenter();
                require(view.surfacePoleHandleAt(head)==axis,"tutti e tre gli assi sono selezionabili anche lungo la vista");
                const auto end=head+(head-center)*.3;
                send(QEvent::MouseButtonPress,head);send(QEvent::MouseMove,end);send(QEvent::MouseButtonRelease,end);
                const auto delta=point(row)-before;
                require(delta.length()>1e-5 && ((point(other)-second)-delta).length()<1e-5,"gli assi spostano tutto il gruppo dello stesso delta");
                for(int k=0;k<3;++k)if(k!=axis)require(std::fabs(delta[k])<1e-5,"vincolo all'asse globale esatto");
                require((point(untouched)-fixed).length()<1e-7,"poli non selezionati fermi");
            }
            table->model()->setData(table->model()->index(other,4),QLocale().toString(double(point(other).z())+2.,'g',17));
            orientation->setCurrentIndex(1);
            const auto local=view.surfacePoleAxes();
            require(view.surfacePoleLocal_ && std::fabs(QVector3D::dotProduct(local[0],local[2]))<1e-6 &&
                QVector3D::dotProduct(QVector3D::crossProduct(local[0],local[1]),local[2])>.999,"assi locali ortonormali e destrorsi");
            require(std::fabs(local[2].z())<.99999,"normale locale segue la superficie deformata");
            const auto localBefore=point(row),localSecond=point(other);
            const auto normalHead=view.surfacePoleAxisScreen(2),normalEnd=normalHead+(normalHead-view.surfacePoleGizmoCenter())*.25;
            send(QEvent::MouseButtonPress,normalHead);send(QEvent::MouseMove,normalEnd);send(QEvent::MouseButtonRelease,normalEnd);
            const auto localDelta=point(row)-localBefore;
            require(localDelta.length()>1e-5 && QVector3D::crossProduct(localDelta,local[2]).length()<1e-5 &&
                ((point(other)-localSecond)-localDelta).length()<1e-5,"gruppo vincolato alla normale locale congelata durante il gesto");
            const auto cancelBefore=point(row),cancelOther=point(other);
            const auto cancelHead=view.surfacePoleAxisScreen(0),cancelEnd=cancelHead+QPointF(15,8);
            send(QEvent::MouseButtonPress,cancelHead);send(QEvent::MouseMove,cancelEnd);
            QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(&view,&escape);
            require((point(row)-cancelBefore).length()<1e-7 && (point(other)-cancelOther).length()<1e-7,"Esc ripristina l'intero gruppo");
            table->model()->setData(table->model()->index(row,5),"0");
            QElapsedTimer validation;
            validation.start();
            while (validation.elapsed() < 2000 && dialog->findChild<QDialogButtonBox *>("functionCommitButtons")->button(QDialogButtonBox::Ok)->isEnabled())
                QApplication::processEvents();
            require(!dialog->findChild<QDialogButtonBox *>("functionCommitButtons")->button(QDialogButtonBox::Ok)->isEnabled(),
                    "peso zero disabilita conferma");
            table->model()->setData(table->model()->index(row,5),QLocale().toString(1.4));
            validation.restart();
            while (validation.elapsed() < 2000 && !dialog->findChild<QDialogButtonBox *>("functionCommitButtons")->button(QDialogButtonBox::Ok)->isEnabled())
                QApplication::processEvents();
            dialog->grab().save(qa + "/poli-pesi.png");
            dialog->findChild<QDialogButtonBox *>("functionCommitButtons")->button(QDialogButtonBox::Ok)->click();
        } catch (...) {
            failure = std::current_exception();
            if (dialog)
                dialog->reject();
        }
    });
    const bool polesAccepted = surfaceToolDialog(&window, &view, "Modifica poli NURBS", 5, view.extrusions_[5],
                              [&](const ExtrusionObject &d) {
                                  submitted = d;
                                  return QString();
                              });
    if (failure)
        std::rethrow_exception(failure);
    require(polesAccepted, "pannello poli confermato");
    require(submitted.surfaceTool.edits.size()>=2 && view.surfacePoleOverlay_.isEmpty() && view.surfacePoleSelection_.isEmpty(), "parametri acquisiti e gabbia rimossa");
    require(writeBodyBinary(*view.extrusions_[5].forgeBody) == changed, "anteprima sola non modifica modello");
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = window.findChild<QDialog *>("surfaceToolDialog");
        dialog->findChild<QDialogButtonBox *>("functionCommitButtons")->button(QDialogButtonBox::Cancel)->click();
    });
    require(!surfaceToolDialog(&window, &view, "Annulla poli", 5, view.extrusions_[5],
                               [&](const ExtrusionObject &) {
                                   throw std::runtime_error("annulla non applica");
                                   return QString();
                               }),
            "annullamento pannello senza applicazione");
    // Picking ordinato nelle due famiglie del pannello rete.
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = window.findChild<QDialog *>("surfaceToolDialog");
        try {
            require(dialog, "pannello rete aperto");
            const auto *poleControls = dialog->findChild<QCheckBox *>("surfacePolesSoft");
            const auto *extensionControls = dialog->findChild<QPushButton *>("surfaceToolPickEdge");
            require((!poleControls || !poleControls->isVisible()) && (!extensionControls || !extensionControls->isVisible()),
                    "i controlli di poli ed estensione non si sovrappongono alla testata della rete");
            auto *u = dialog->findChild<QListWidget *>("surfaceNetworkU"), *v = dialog->findChild<QListWidget *>("surfaceNetworkV");
            require(u && v && u->count() == 3 && v->count() == 3, "famiglie mostrate in ordine");
            dialog->grab().save(qa + "/rete-curve.png");
            dialog->findChild<QDialogButtonBox *>("functionCommitButtons")->button(QDialogButtonBox::Ok)->click();
        } catch (...) {
            failure = std::current_exception();
            if (dialog)
                dialog->reject();
        }
    });
    require(surfaceToolDialog(&window, &view, "Rete di curve", 3, view.extrusions_[3],
                              [&](const ExtrusionObject &d) {
                                  require(d.ruledFirst.size() == 3 && d.ruledSecond.size() == 3, "due famiglie inviate");
                                  return QString();
                              }),
            "pannello rete confermato");
    if (failure)
        std::rethrow_exception(failure);
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = window.findChild<QDialog *>("surfaceToolDialog");
        try {
            require(dialog, "pannello estensione aperto");
            require(dialog->findChild<QListWidget *>("surfaceToolEdge")->count() == 1, "mostra solo il bordo salvato");
            dialog->findChild<QPushButton *>("surfaceToolPickTarget")->click();
            auto callback = view.refPickFinished_;
            require(bool(callback), "picker riferimento attivo");
            callback(true, view.extrusions_[4].extentRef);
            require(dialog->findChild<QListWidget *>("surfaceToolTargets")->count() == 0, "secondo clic toglie il target salvato");
            callback(true, view.extrusions_[4].extentRef);
            dialog->grab().save(qa + "/estendi-riferimento.png");
            dialog->findChild<QDialogButtonBox *>("functionCommitButtons")->button(QDialogButtonBox::Ok)->click();
        } catch (...) {
            failure = std::current_exception();
            if (dialog)
                dialog->reject();
        }
    });
    require(surfaceToolDialog(&window, &view, "Estendi fino a riferimento", 4, view.extrusions_[4],
                              [&](const ExtrusionObject &d) {
                                  require(d.extentRef.kind == 5 && d.extentRef.index == 1, "faccia scelta conserva destinazione");
                                  require(resolveEdgeReference(*view.extrusions_[d.firstBody].forgeBody,d.blendEdges.front(),1e-5)==edge,"pannello mantiene il bordo esatto anche con alias comuni");
                                  return view.updateBody(4,d);
                              }),
            "pannello estensione confermato");
    if (failure)
        std::rethrow_exception(failure);
    // Nuovo comando: niente bordo implicito, picking del bordo seguito dal target.
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = window.findChild<QDialog *>("surfaceToolDialog");
        try {
            require(dialog, "nuova estensione aperta");
            auto *list = dialog->findChild<QListWidget *>("surfaceToolEdge");
            auto *targetBox = dialog->findChild<QComboBox *>("surfaceToolTarget");
            auto *targetPick = dialog->findChild<QPushButton *>("surfaceToolPickTarget");
            auto *ok = dialog->findChild<QDialogButtonBox *>("functionCommitButtons")->button(QDialogButtonBox::Ok);
            require(list->count() == 0 && targetBox->currentIndex() == -1, "nuovo flusso vuoto anche con definizione precompilata");
            require(!ok->isEnabled() && !targetPick->isEnabled(), "target e conferma attendono il bordo");
            require(view.referencePicking() && view.refPickRoles_ == (DatumRoleCurve | DatumRoleLine), "picking bordo attivo automaticamente");
            auto callback = view.refPickFinished_;
            callback(true, view.extrusions_[4].extentRef);
            require(list->count() == 0 && view.referencePicking(), "una faccia non diventa un bordo");
            GeometryRef boundary;
            boundary.kind = 4;
            boundary.index = 0;
            boundary.featureId = view.extrusions_[0].featureId;
            boundary.point = edgeReference(*base, edge, Vec3(10, 5, 0));
            callback(true, boundary);
            require(list->count() == 1 && targetPick->isEnabled() && !ok->isEnabled(), "bordo scelto, target ancora richiesto");
            require(view.referencePicking() && view.refPickRoles_ == (DatumRolePlane | DatumRoleFace), "passaggio automatico al target");
            callback(false, {});
            require(!view.referencePicking() && list->count() == 1 && !ok->isEnabled(), "Esc conserva il bordo senza applicare");
            targetPick->click();
            callback(true, view.extrusions_[4].extentRef);
            GeometryRef plane; plane.kind = 1; plane.index = 0;
            callback(true, plane);
            auto *selected = dialog->findChild<QListWidget *>("surfaceToolTargets");
            require(selected->count() == 2 && view.referencePicking(), "target multipli senza riavviare il picker");
            callback(true, plane);
            require(selected->count() == 1, "secondo clic toglie solo il target indicato");
            callback(true, plane);
            selected->setCurrentRow(1);
            dialog->findChild<QPushButton *>("surfaceToolRemoveTarget")->click();
            require(selected->count() == 1, "rimozione dalla lista dei target");
            callback(false, {});
            require(!view.referencePicking() && selected->count() == 1, "Esc conserva tutti i target scelti");
            dialog->findChild<QPushButton *>("surfaceToolPickEdge")->click();
            callback(true, boundary);
            require(targetBox->currentIndex() == -1 && !ok->isEnabled(), "cambio bordo richiede nuovamente il target");
            callback(true, view.extrusions_[4].extentRef);
            // Il pulsante richiama refresh sincrono prima di applicare.
            QTimer::singleShot(100, dialog, [ok] { ok->click(); });
        } catch (...) {
            failure = std::current_exception();
            if (dialog)
                dialog->reject();
        }
    });
    require(surfaceToolDialog(&window, &view, "Nuova estensione nella vista", -1, view.extrusions_[4],
                              [&](const ExtrusionObject &d) {
                                  require(d.firstBody == 0 && d.blendEdges.size() == 1, "corpo dedotto dal bordo selezionato");
                                  require(resolveEdgeReference(*base, d.blendEdges.front(), 1e-5) == edge, "bordo grafico esatto");
                                  require(d.extentRef.kind == 5 && d.extentRef.index == 1, "target grafico esatto");
                                  return QString();
                              }), "nuova estensione confermata dopo entrambe le selezioni");
    if (failure)
        std::rethrow_exception(failure);
    require(!view.referencePicking() && view.pickBodies_.isEmpty() && !view.refPickFinished_, "picking ripulito alla chiusura");
    // Due facce di corpi distinti formano insieme il riferimento spezzato.
    const std::vector<Vec2> corners{{14, -1}, {16, 5}, {14, 11}};
    std::vector<ProfileSegment> sides;
    for (int i = 1; i < int(corners.size()); ++i)
        sides.push_back({std::make_shared<Line<2>>(corners[i - 1], corners[i] - corners[i - 1]), {0, distance(corners[i - 1], corners[i])}});
    const auto profile = buildProfile(sides, 1e-9);
    const auto folded = makeSheetExtrusion(Frame3(Vec3(0, 0, -2), Vec3(0, 0, 1), Vec3(1, 0, 0)), profile.chains, 4);
    DocumentState multi;
    multi.extrusions = {imported(surface_fixture::patch(), "Base"), imported(facesAsSheet(folded, {folded.faces()[0]}), "Target A"),
                         imported(facesAsSheet(folded, {folded.faces()[1]}), "Target B")};
    CadViewport multiView;
    multiView.tessellationQuality_ = 0;
    multiView.loadDocument(multi);
    auto combined = extension;
    combined.firstBody = 0;
    combined.surfaceTool.maximum = 100;
    const auto multiBase = multiView.extrusions_[0].forgeBody;
    combined.blendEdges = {edgeReference(*multiBase, surface_fixture::edgeNear(*multiBase, Vec3(10, 5, 0)), Vec3(10, 5, 0))};
    for (int i : {1, 2}) {
        GeometryRef ref;
        ref.kind = 5; ref.index = i; ref.featureId = multiView.extrusions_[i].featureId;
        const auto shape = multiView.extrusions_[i].forgeBody;
        Vec3 p; require(faceInteriorPoint(*shape, shape->faces().front(), p), "punto interno target");
        ref.point = faceReference(*shape, shape->faces().front(), p);
        combined.surfaceTool.targets.append(ref);
    }
    combined.extentRef = combined.surfaceTool.targets.front();
    clientOk(multiView.createBody(combined));
    require(bodyOperands(multiView.extrusions_[3]) == QVector<int>({0, 1, 2}), "dipendenze di tutti i target");
    auto incomplete = multiView.extrusions_[3];
    incomplete.surfaceTool.targets.removeLast();
    require(CadViewport::previewKey(incomplete, 3) != CadViewport::previewKey(multiView.extrusions_[3], 3), "anteprima invalida al cambiare dei target");
    const auto retainedMulti = writeBodyBinary(*multiView.extrusions_[3].forgeBody);
    require(!multiView.updateBody(3, incomplete).isEmpty() && writeBodyBinary(*multiView.extrusions_[3].forgeBody) == retainedMulti,
            "target incompleto rifiutato senza perdere il risultato");
    require(!multiView.moveFeatureTo(3, 1).isEmpty(), "estensione non precede nessuno dei target");
    require(!multiView.moveFeatureTo(3, 2).isEmpty(), "estensione non precede il secondo target anche se il primo la precede");
    multi = multiView.currentDocument();
    QByteArray multiBytes;
    clientOk(encodeDocument(multi, multiBytes, false));
    DocumentState multiRestored;
    clientOk(decodeDocument(multiBytes, multiRestored));
    require(multiRestored.extrusions[3].surfaceTool.targets.size() == 2 &&
            multiRestored.extrusions[3].surfaceTool.targets[1].point.name == multi.extrusions[3].surfaceTool.targets[1].point.name,
            "persistono tutti i target e i nomi topologici");
    CadViewport multiRebuilt;
    multiRebuilt.tessellationQuality_ = 0;
    multiRebuilt.loadDocument(multiRestored);
    require(multiRebuilt.extrusions_[3].error.isEmpty() && multiRebuilt.extrusions_[3].forgeBody &&
            checkBody(*multiRebuilt.extrusions_[3].forgeBody, {true, true}).empty(), "riferimento composto rigenerato senza cache");
    auto malformedMulti = multi.extrusions;
    malformedMulti[3].surfaceTool.targets.append(malformedMulti[3].surfaceTool.targets.front());
    const auto beforeMalformed = multiRestored.extrusions[3].surfaceTool.targets.size();
    require(!applySurfaceToolsExtras(surfaceToolsExtras(malformedMulti), multiRestored.extrusions).isEmpty() &&
            multiRestored.extrusions[3].surfaceTool.targets.size() == beforeMalformed, "duplicati rifiutati atomicamente dal codec");
    QTemporaryDir dir;
    auto saved = document;
    const auto path = dir.filePath("superfici.prt");
    clientOk(saveDocumentFile(path, saved));
    clientOk(checkoutWorkspaceDocument(path, saved, "qa"));
    RevisionRecord revision;
    clientOk(checkinWorkspaceDocument(path, saved, {}, "Superfici", revision));
    DocumentState historical;
    WorkspacePaths workspace;
    clientOk(locateDocumentWorkspace(path, workspace));
    RevisionStore store(workspace.revisions);
    clientOk(readNativeRevision(store, revision.version, historical));
    require(historical.extrusions[5].surfaceTool.edits[0].weightFactor == 1.2 && historical.extrusions[3].ruledFirst.size() == 3,
            "revisioni immutabili conservano nuove funzioni");
    PdfWindow shell;
    shell.viewport_->loadDocument(historical);
    shell.refreshDocumentEditAccess();
    for (const char *name : {"surfaceExtendToAction", "surfaceNetworkAction", "surfacePolesAction"}) {
        const auto *action = shell.findChild<QAction *>(name);
        require(action && !action->isEnabled(), "nuovi comandi protetti in consultazione");
    }
    const int count = shell.viewport_->extrusions_.size();
    require(!shell.viewport_->createBody(poles).isEmpty() && shell.viewport_->extrusions_.size() == count,
            "API mutazione protetta readonly");
    individualFillControls();
    std::cout << "PASS superfici: rete/estensione/poli, dipendenze, rigenerazione, Undo/Redo, UI/mouse, formato53, errori atomici, "
                 "revisioni e sola lettura\n";
}

// Griglia reale grande: il corpo 7 di Hook contiene 286219 poli. La fixture
// autonoma riproduce le dimensioni senza distribuire il documento dell'utente.
static void surfacePolesLargeGrid(const QString &path = {}, bool gl = false) {
    using namespace ForgeCad;
    using namespace Kernel;
    DocumentState document;
    if (!path.isEmpty()) clientOk(loadDocumentFile(path, document));
    else {
        constexpr int nu = 193, nv = 1483;
        const auto knots = [](int count) {
            std::vector<double> result{0};
            for (int i=0;i<count;++i) result.push_back(double(i)/(count-1));
            result.push_back(1); return result;
        };
        std::vector<Vec3> points;
        for (int i=0;i<nu;++i) for(int j=0;j<nv;++j)
            points.emplace_back(10.*i/(nu-1),10.*j/(nv-1),0);
        auto shape=surface_fixture::patch(true);
        shape.face(shape.faces().front()).surface=std::make_shared<const BSplineSurface>(1,1,knots(nu),knots(nv),nu,nv,std::move(points));
        ExtrusionObject source; source.feature=BodyFeature::Imported; source.name="Griglia grande con foro";
        source.forgeBody=std::make_shared<const Body>(std::move(shape)); source.cachedGeometry=true;
        source.importData=QByteArray::fromStdString(writeStep({{"Fixture",*source.forgeBody,false,{0,0,0},nullptr,{}}}));
        document.extrusions={source};
    }
    PdfWindow window;
    window.resize(1600,1000);
    auto &view=*window.viewport_;
    view.tessellationQuality_=0;
    view.loadDocument(document);
    int source=-1;
    for(int index:view.resultBodiesBefore(-1)) {
        const auto shape=view.extrusions_[index].forgeBody;
        if(!surfaceBasisHash(shape).isEmpty() && shape->isSheet()) source=index;
    }
    require(source>=0,"sorgente NURBS singola disponibile");
    const auto shape=view.extrusions_[source].forgeBody;
    const auto spline=std::dynamic_pointer_cast<const BSplineSurface>(shape->face(shape->faces().front()).surface);
    require(spline && qint64(spline->uPoleCount())*spline->vPoleCount()>4096,"riproduttore oltre il vecchio limite");
    const auto before=writeBodyBinary(*shape);
    std::cout << "Griglia grande: " << spline->uPoleCount() << " x " << spline->vPoleCount()
              << ", feature=" << view.extrusions_[source].name.toStdString() << ", corpo="
              << logicalBodyLabel(&view,source).toStdString() << std::endl;
    if(gl) {
        window.show(); QApplication::processEvents(); require(view.isValid(),"contesto OpenGL reale");
        view.setReferencePlanesVisible(false);view.setAxesVisible(false);view.setGridVisible(false);
        view.setViewPreset(4);view.fitAll();
    } else view.resize(1000,700);
    ExtrusionObject definition;definition.feature=BodyFeature::SurfaceTools;definition.surfaceTool.mode=2;definition.firstBody=source;
    ExtrusionObject submitted;
    std::exception_ptr failure;
    const int nv=spline->vPoleCount();
    SurfacePolesModel expected;expected.setSurface(spline);
    const auto sampled=expected.cage({});
    int selected=(spline->uPoleCount()/2)*nv+nv/2;
    while(sampled.rows.contains(selected)) ++selected;
    QTimer::singleShot(gl?800:0,&window,[&] {
        auto *dialog=window.findChild<QDialog *>("surfaceToolDialog");
        try {
            require(dialog,"pannello griglia grande aperto");
            auto *table=dialog->findChild<QTableView *>("surfacePolesTable");
            require(table && table->model()->rowCount()==spline->uPoleCount()*nv,"tutti i poli disponibili in tabella virtuale");
            require(!view.surfacePoleOverlay_.isEmpty() && view.surfacePoleOverlay_.size()<=4096,"gabbia grande creata con display limitato");
            require(table->model()->index(selected,0).data().toInt()==selected/nv+1 &&
                table->model()->index(selected,1).data().toInt()==selected%nv+1,"indici originali delle righe oltre 4096");
            table->selectRow(selected);table->scrollTo(table->model()->index(selected,2));
            require(view.surfacePoleSelection_.size()==1,"selezione dalla tabella crea il polo escluso dal campionamento");
            const auto point=spline->pole(selected/nv,selected%nv);
            require((view.surfacePoleGizmoOrigin_-QVector3D(point.x(),point.y(),point.z())).length()<1e-4,"gizmo sul polo reale selezionato");
            require(view.surfacePoleLabel_==QStringLiteral("P(%1,%2)").arg(selected/nv+1).arg(selected%nv+1),"etichetta con indici originali");
            // Esc ripristina anche un polo aggiunto alla gabbia dalla tabella.
            const auto start=view.surfacePoleAxisScreen(0);
            const auto send=[&](QEvent::Type type,QPointF p) {
                QMouseEvent event(type,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                    type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                QApplication::sendEvent(&view,&event);
            };
            const auto old=table->model()->index(selected,2).data(Qt::EditRole).toString();
            send(QEvent::MouseButtonPress,start);send(QEvent::MouseMove,start+QPointF(12,5));
            require(table->model()->index(selected,2).data(Qt::EditRole).toString()!=old,"trascina il polo reale fuori campionamento");
            QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(&view,&escape);
            require(table->model()->index(selected,2).data(Qt::EditRole).toString()==old,"Esc ripristina le coordinate originali");
            // La conferma conserva esattamente l'indice del polo, non quello nel display.
            table->model()->setData(table->model()->index(selected,4),QLocale().toString(point.z()+.001,'g',17));
            if(gl) {
                QApplication::processEvents();
                QDir().mkpath("/tmp/forgecad-poles-large-qa");
                require(window.grab().save("/tmp/forgecad-poles-large-qa/window.png"),"cattura pannello e griglia");
                require(view.grabFramebuffer().save("/tmp/forgecad-poles-large-qa/cage.png"),"cattura OpenGL gabbia");
            }
            auto *buttons=dialog->findChild<QDialogButtonBox *>("functionCommitButtons");
            QElapsedTimer validation;validation.start();
            while(!buttons->button(QDialogButtonBox::Ok)->isEnabled() && validation.elapsed()<3000) QApplication::processEvents();
            require(buttons->button(QDialogButtonBox::Ok)->isEnabled(),"modifica grande valida abilita conferma");
            buttons->button(QDialogButtonBox::Ok)->click();
        } catch(...) { failure=std::current_exception();if(dialog)dialog->reject(); }
    });
    const bool accepted=surfaceToolDialog(&window,&view,"Modifica poli NURBS",-1,definition,[&](const ExtrusionObject &result){submitted=result;return QString();});
    if(failure)std::rethrow_exception(failure);
    require(accepted && submitted.surfaceTool.edits.size()==1,"conferma modifica una sola cella della griglia grande");
    const auto change=submitted.surfaceTool.edits.front();
    require(change.u==selected/nv && change.v==selected%nv && std::abs(change.dz-.001)<1e-10,"delta e indici corretti oltre la riga 4096");
    require(writeBodyBinary(*shape)==before && view.surfacePoleOverlay_.isEmpty(),"documento sorgente immutato e overlay rimosso");
    // Persistenza e applicazione della funzione sulla fixture indipendente.
    if(path.isEmpty()) {
        clientOk(view.createBody(submitted));
        const auto modified=view.extrusions_.back().forgeBody;
        require(modified && modified->faces().size()==shape->faces().size(),"funzione grande applicata mantenendo facce e foro");
        const auto changed=std::dynamic_pointer_cast<const BSplineSurface>(modified->face(modified->faces().front()).surface);
        require(std::abs(changed->pole(change.u,change.v).z()-.001)<1e-12,"kernel applica il polo corretto");
        view.undo();require(view.extrusions_.size()==1,"Undo della modifica grande");
        view.redo();require(view.extrusions_.size()==2,"Redo della modifica grande");
        QByteArray encoded;clientOk(encodeDocument(view.documentState(),encoded));
        DocumentState restored;clientOk(decodeDocument(encoded,restored));
        require(restored.extrusions.back().surfaceTool.edits.front().v==change.v,"round trip dei poli grandi");
    }
    std::cout << "PASS griglia grande: apertura, gabbia, indici, selezione, trascinamento/Esc, conferma e sorgente immutata" << std::endl;
    surfacePolesRefitControls(view,window,source,path.isEmpty(),gl);
}

static void surfacePolesRefitControls(CadViewport &view,QMainWindow &window,int source,bool fixture,bool gl) {
    using namespace ForgeCad;using namespace Kernel;
    const auto original=view.extrusions_[source].forgeBody;
    const auto bytesBefore=writeBodyBinary(*original);
    const int initialCount=view.extrusions_.size();int nu=fixture?6:8,nv=fixture?12:48;
    ExtrusionObject definition;definition.feature=BodyFeature::SurfaceTools;definition.surfaceTool.mode=2;definition.firstBody=source;
    std::exception_ptr failure;
    QTimer::singleShot(gl?400:0,&window,[&]{
        auto *dialog=window.findChild<QDialog *>("surfaceToolDialog");
        try {
            require(dialog,"pannello ricostruzione aperto");
            auto *enabled=dialog->findChild<QCheckBox *>("surfacePolesRefitEnabled");
            auto *u=dialog->findChild<QSpinBox *>("surfacePolesRefitU"),*v=dialog->findChild<QSpinBox *>("surfacePolesRefitV");
            auto *limit=dialog->findChild<QDoubleSpinBox *>("surfacePolesRefitTolerance");
            auto *apply=dialog->findChild<QPushButton *>("surfacePolesRefitApply");
            auto *table=dialog->findChild<QTableView *>("surfacePolesTable");
            auto *ok=dialog->findChild<QDialogButtonBox *>("functionCommitButtons")->button(QDialogButtonBox::Ok);
            require(enabled&&u&&v&&limit&&apply&&table,"controlli U/V e scostamento disponibili");
            enabled->setChecked(true);u->setValue(nu);v->setValue(nv);
            require(!ok->isEnabled(),"nuovi conteggi attendono ricostruzione");
            QElapsedTimer automatic;automatic.start();
            while(table->model()->rowCount()!=nu*nv && automatic.elapsed()<3000)QApplication::processEvents();
            require(table->model()->rowCount()==nu*nv && view.surfacePoleOverlay_.size()==nu*nv,"spinner aggiornano automaticamente la griglia completa");
            if(!fixture) {
                limit->setValue(1e-7);QElapsedTimer wait;wait.start();while(wait.elapsed()<150)QApplication::processEvents();
                require(!ok->isEnabled(),"limite di scostamento troppo stretto impedisce conferma");
                require(!dialog->findChild<QPlainTextEdit *>("surfaceToolStatus")->toPlainText().contains("rilascia"),"errore di scarto non attribuito al rilascio del mouse");
                limit->setValue(.001);
                QElapsedTimer search;search.start();
                auto *automaticFit=dialog->findChild<QPushButton *>("surfacePolesRefitAuto");
                automaticFit->click();
                while((!table->isEnabled() || v->value()<=64) && search.elapsed()<20000)QApplication::processEvents();
                nu=u->value();nv=v->value();
                require(nv>64 && nu<=surfaceRefitMaxPoles && nv<=surfaceRefitMaxPoles && table->isEnabled(),"adattamento automatico oltre 64 poli termina entro il limite richiesto");
                const auto support=std::dynamic_pointer_cast<const BSplineSurface>(original->face(original->faces().front()).surface);
                const auto fitted=refitSurfacePoles(*support,nu,nv);
                require(fitted.sampledDeviation<=.001,"griglia Hook entro lo scostamento vincolante senza cambiare tolleranza");
                std::cout<<"Hook automatico "<<nu<<"x"<<nv<<" scarto="<<fitted.sampledDeviation<<std::endl;
            }
            const int row=(nu/2)*nv+nv/2;
            table->selectRow(row);table->scrollTo(table->model()->index(row,4));
            const double z=QLocale().toDouble(table->model()->index(row,4).data(Qt::EditRole).toString());
            table->model()->setData(table->model()->index(row,4),QLocale().toString(z+.01,'g',17));
            QElapsedTimer wait;wait.start();while(!ok->isEnabled()&&wait.elapsed()<5000)QApplication::processEvents();
            require(ok->isEnabled(),"griglia ridotta modificabile e confermabile");
            if(gl) {
                dialog->resize(620,900);table->scrollTo(table->model()->index(row,4));
                for(auto *area:dialog->findChildren<QScrollArea *>())area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum());
                QApplication::processEvents();
                require(window.grab().save("/tmp/forgecad-poles-large-qa/refit-window.png"),"cattura barre U/V e tabella");
                require(view.grabFramebuffer().save("/tmp/forgecad-poles-large-qa/refit-cage.png"),"cattura gabbia semplificata");
            }
            ok->click();
        }catch(...){failure=std::current_exception();if(dialog)dialog->reject();}
    });
    const bool accepted=surfaceToolDialog(&window,&view,"Modifica poli NURBS",-1,definition,[&](const auto &d){return view.createBody(d);});
    if(failure)std::rethrow_exception(failure);
    require(accepted&&view.extrusions_.size()==initialCount+1,"ricostruzione e modifica applicate in un solo passo");
    const auto result=view.extrusions_.back();
    const auto spline=std::dynamic_pointer_cast<const BSplineSurface>(result.forgeBody->face(result.forgeBody->faces().front()).surface);
    require(spline&&spline->uPoleCount()==nu&&spline->vPoleCount()==nv,"risultato usa davvero i nuovi controlli");
    require(checkBody(*result.forgeBody,{true,true}).empty(),"B-rep ricostruito valido");
    require(result.forgeBody->face(result.forgeBody->faces().front()).loops.size()==original->face(original->faces().front()).loops.size(),"rifilature e fori conservati");
    require(writeBodyBinary(*original)==bytesBefore,"ricostruzione non modifica la sorgente");
    view.undo();require(view.extrusions_.size()==initialCount,"Undo della ricostruzione");
    view.redo();require(view.extrusions_.size()==initialCount+1,"Redo della ricostruzione");
    const auto key=CadViewport::previewKey(result,initialCount);
    auto different=result;different.surfaceTool.refitU++;
    require(CadViewport::previewKey(different,initialCount)!=key,"conteggio poli invalida anteprima");
    different=result;different.surfaceTool.refitTolerance*=2;
    require(CadViewport::previewKey(different,initialCount)!=key,"scarto ammesso invalida anteprima");
    QByteArray encoded;clientOk(encodeDocument(view.documentState(),encoded));
    DocumentState restored;clientOk(decodeDocument(encoded,restored));
    require(restored.extrusions.back().surfaceTool.refitU==nu&&restored.extrusions.back().surfaceTool.refitV==nv,"codec conserva conteggi U/V");
    auto broken=QJsonDocument::fromJson(surfaceToolsExtras(view.extrusions_)).object();
    auto records=broken["features"].toArray();auto record=records.last().toObject();
    record["refit"]=QJsonArray{surfaceRefitMaxPoles+1,nv,.1};records[records.size()-1]=record;broken["features"]=records;
    auto retained=view.extrusions_;require(!applySurfaceToolsExtras(QJsonDocument(broken).toJson(),retained).isEmpty(),"codec rifiuta ricostruzione fuori limite");
    QTimer::singleShot(0,&window,[&]{auto *dialog=window.findChild<QDialog *>("surfaceToolDialog");try{
        require(dialog->findChild<QCheckBox *>("surfacePolesRefitEnabled")->isChecked(),"riapertura ripristina ricostruzione");
        require(dialog->findChild<QTableView *>("surfacePolesTable")->model()->rowCount()==nu*nv,"riapertura ripristina griglia modificata");
    }catch(...){failure=std::current_exception();}dialog->reject();});
    surfaceToolDialog(&window,&view,"Modifica poli NURBS",initialCount,view.extrusions_.back(),[](const auto &){return QString();});
    if(failure)std::rethrow_exception(failure);
    if(fixture) {
        for(auto &body:restored.extrusions){body.forgeBody.reset();body.cachedGeometry=false;body.display={};}
        CadViewport rebuilt;rebuilt.tessellationQuality_=0;rebuilt.loadDocument(restored);
        require(rebuilt.extrusions_.back().error.isEmpty()&&rebuilt.extrusions_.back().forgeBody,"ricostruzione rigenera senza cache");
    }
    std::cout<<"PASS ricostruzione poli: barre U/V, scarto, modifica, B-rep, Undo/Redo, codec, riapertura"<<std::endl;
}

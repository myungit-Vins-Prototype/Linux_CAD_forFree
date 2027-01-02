// Incluso nel friend ViewportInteractionTest: bordi di corpi filettati.
    // Misure facoltative senza soglie assolute o dipendenze da file CAD.
    static void benchmarkThreads() {
        using namespace ForgeCad;
        using namespace ForgeCad::Kernel;
        using Clock = std::chrono::steady_clock;
        for (int test : {0,1,2}) {
            const bool hole = test == 1, drill = test == 2;
            Body input = makeCylinder(Frame3(),hole || drill ? 10 : 5,30);
            if (hole) input = booleanOperation(input,
                makeCylinder(Frame3(Vec3(0,0,-1),Vec3(0,0,1),Vec3(1,0,0)),4.25,32),Kernel::BooleanOperation::Subtract);
            const auto body = publishBody(std::move(input));
            ThreadParameters p;
            p.pitch = 1.5;
            for (auto f : body->faceIds())
                if (body->face(f).surface->type()==SurfaceType::Cylinder && body->face(f).sense!=hole)
                    p.face = faceReference(*body,f,Vec3(hole ? 4.25 : 5,0,15));
            if (drill) {
                p.throughHole = true;
                for (auto f : body->faceIds())
                    if (body->face(f).surface->type()==SurfaceType::Plane &&
                        std::abs(static_cast<const Plane&>(*body->face(f).surface).frame().origin().z()-30)<1e-8)
                        p.face = faceReference(*body,f,Vec3(0,0,30));
            }
            for (int mode = drill ? 2 : 0; mode < (hole || drill ? 3 : 2); ++mode) {
                p.legacySweep = mode==0;
                p.nominalDiameter = mode==2 ? 10 : 0;
                for (int run = 0; run <= 5; ++run) {
                    QString error;
                    const auto t0 = Clock::now();
                    const auto result = forgeThread(body,p,&error);
                    const auto t1 = Clock::now();
                    require(result && error.isEmpty(),"benchmark filettatura");
                    BodyDisplay display;
                    forgeTessellate(*result,1,display);
                    const auto t2 = Clock::now();
                    require(!display.failedFaces && !display.triangleFaces.isEmpty(),"benchmark vista filetto");
                    if (run) std::cout << "thread " << (drill ? "centro" : hole ? "foro" : "albero") << " " << mode << " "
                        << std::chrono::duration<double,std::milli>(t1-t0).count() << " "
                        << std::chrono::duration<double,std::milli>(t2-t1).count() << std::endl;
                }
            }
        }
    }

    static void threadClearanceChecks() {
        using namespace ForgeCad;
        using namespace Kernel;
        ThreadParameters p;
        p.throughHole = true;
        p.nominalDiameter = 6;
        p.pitch = 1;
        QString error, notice;
        const auto disk = makeCylinder(Frame3(),20,20);
        for (double r : {1.,3.}) {
            std::vector<EdgeId> rim;
            for (auto e : disk.edgeIds()) {
                const auto &edge = disk.edge(e);
                if (edge.curve->type() == CurveType::Circle && edge.curve->point(edge.range.lo).z()==20)
                    rim.push_back(e);
            }
            const auto body = publishBody(blendEdges(disk,rim,r,false));
            for (auto f : body->faceIds())
                if (body->face(f).surface->type()==SurfaceType::Plane &&
                    projectPoint(*body->face(f).surface,Vec3(0,0,20)).distance<1e-9)
                    p.face = faceReference(*body,f,{0,0,20});
            const auto result = forgeThread(body,p,&error,nullptr,&notice);
            require(result && checkBody(*result).empty() && notice.isEmpty(),"M6 lontano dal raccordo toroidale");
        }
        const auto box = publishBody(makeBox(Frame3(),40,40,20));
        for (auto f : box->faceIds())
            if (projectPoint(*box->face(f).surface,Vec3(3.01,20,20)).distance<1e-9)
                p.face = faceReference(*box,f,{3.01,20,20});
        require(forgeThread(box,p,&error,nullptr,&notice) && !notice.isEmpty(),"parete da 0,01 mm valida con avviso");
        p.face.x=3.;
        require(!forgeThread(box,p,&error),"contatto con il bordo respinto");
    }

    static void curvedThreadChecks() {
        using namespace ForgeCad;
        using namespace Kernel;
        const Vec3 z(0,0,1), x(1,0,0);
        const auto bar = makeCylinder(Frame3({},Vec3(0,1,0),x),20,40);
        ThreadParameters p;
        p.throughHole = true;
        p.nominalDiameter = 6;
        p.pitch = 1;
        QString error;
        for (int k : {0,1}) {
            const auto body = publishBody(k ? bar : booleanOperation(bar,
                makeBox(Frame3({-30,-10,5},z,x),60,60,40),Kernel::BooleanOperation::Subtract));
            const Vec3 start(0,20,k ? 20 : 5);
            for (auto f : body->faceIds())
                if (projectPoint(*body->face(f).surface,start).distance<1e-9)
                    p.face = faceReference(*body,f,start);
            const auto result = forgeThread(body,p,&error);
            if (!result) std::cerr << error.toStdString() << std::endl;
            require(result && checkBody(*result).empty(),"passante filettato fino al cilindro");
            const double removed = massProperties(*body).volume-massProperties(*result).volume;
            require(k ? (removed>884 && removed<886) : (removed>553 && removed<554),
                    "volume sulla parete curva con profilo assiale M6");
            if (!k) continue;
            const auto bored = publishBody(booleanOperation(bar,
                makeCylinder(Frame3({0,20,-30},z,x),2.5175,60),Kernel::BooleanOperation::Subtract));
            ThreadParameters tap;
            tap.pitch = 1;
            tap.nominalDiameter = 6;
            for (auto f : bored->faceIds())
                if (bored->face(f).surface->type()==SurfaceType::Cylinder && !bored->face(f).sense)
                    tap.face = faceReference(*bored,f,{2.5175,20,0});
            const auto tapped = forgeThread(bored,tap,&error);
            require(tapped && checkBody(*tapped).empty()
                    && std::abs(massProperties(*tapped).volume-massProperties(*result).volume)<.01,
                    "stesso profilo assiale M6 sul preforo e nel passante");
            QMainWindow window;
            CadViewport view(&window);
            ExtrusionObject stock, initial;
            stock.forgeBody = body;
            stock.solid = true;
            view.extrusions_.append(stock);
            initial.firstBody = 0;
            initial.thread.face = p.face;
            QTimer::singleShot(0,&window,[&] {
                auto *pass = window.findChild<QCheckBox*>("threadCrossDrill");
                auto *axis = window.findChild<QComboBox*>("threadDrillDirection");
                require(pass && !pass->isHidden() && axis && axis->isHidden(),"opzione sul cilindro");
                pass->click();
                require(!axis->isHidden(),"direzione visibile sul passante");
                axis->setCurrentIndex(3);
                window.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
            });
            QTimer::singleShot(3000,&window,[&] { for (auto *d : window.findChildren<QDialog*>()) d->reject(); });
            bool applied = false;
            threadDialog(&window,&view,QStringLiteral("Passante"),-1,initial,[&](const auto &d) {
                applied = d.thread.throughHole && d.thread.drillDirection.kind==2 && d.thread.drillDirection.index==2
                       && d.thread.nominalDiameter==6 && d.thread.length==0;
                return QString();
            });
            require(applied,"passante intero lungo Z dal pannello Filettatura");
            ThreadFaceInfo info;
            HelixBase base;
            p.drillDirection = {2,0,{},{}};
            require(!curvedThreadBase(*body,p,info,base,&error,1,{},{}),"asse tangente respinto");
            p.drillDirection = {2,2,{},{}};
            require(curvedThreadBase(*body,p,info,base,&error,1,{},{}) && distance(base.axis,-z)<1e-9,
                    "asse orientato verso il materiale");
            SketchObject sketch;
            sketch.storyId=37;
            p.drillDirection = {7,0,{}, {},37};
            require(curvedThreadBase(*body,p,info,base,&error,1,{sketch},{}) && distance(base.axis,-z)<1e-9,
                    "normale allo schizzo associato");
            require(!curvedThreadBase(*body,p,info,base,&error,1,{},{}),"nessuna sostituzione dello schizzo perso");
            DocumentState state, loaded;
            state.sketches = {sketch};
            ExtrusionObject feature;
            feature.feature = BodyFeature::Thread;
            feature.thread = p;
            feature.firstBody = 0;
            state.extrusions = {ExtrusionObject{},feature};
            QByteArray bytes;
            require(encodeDocument(state,bytes,false).isEmpty() && decodeDocument(bytes,loaded).isEmpty()
                    && loaded.extrusions.at(1).thread.drillDirection.featureId==37,"codec direzione dello schizzo");
        }
    }

    static void threadCenterChecks() {
        using namespace ForgeCad;
        using namespace ForgeCad::Kernel;
        QMainWindow window;
        CadViewport view(&window);
        view.resize(720,720);
        view.setViewFrame(QVector3D(1,0,0),QVector3D(0,0,1));
        PrimitiveParameters block;
        block.size[0] = block.size[1] = 40;
        block.size[2] = 20;
        require(view.createPrimitive(block,QStringLiteral("Piastra")).isEmpty(),"piastra per foro automatico");
        view.camera_.autoFit_ = false;
        view.camera_.zoom_ = 52;
        view.camera_.panX_ = view.camera_.panY_ = -20;
        SketchObject sketch;
        sketch.customFrame = true;
        sketch.frame.origin[2] = 20;
        sketch.segments = {{{5,19},{30,19}},{{18,5},{18,32}}};
        view.sketches_.append(sketch);
        require(view.beginReferencePick(DatumRoleFace | kThreadCenterRole,-1).isEmpty(),"scelta del centro");
        GeometryRef ref;
        const auto cursor = view.projectWorldPoint(QVector3D(18,19,20)).toPoint()+QPoint(4,3);
        require(view.pickReference(cursor,ref) && ref.kind == 5 && ref.element.point == 1
                && std::abs(ref.point.x-18)<1e-8 && std::abs(ref.point.y-19)<1e-8
                && std::abs(ref.point.z-20)<1e-8,"intersezione esatta dei segmenti sul piano");
        GeometryRef endpoint;
        require(view.pickReference(view.projectWorldPoint(QVector3D(30,19,20)).toPoint()+QPoint(3,2),endpoint)
                && std::abs(endpoint.point.x-30)<1e-8 && std::abs(endpoint.point.y-19)<1e-8,"aggancio all'estremo");
        view.cancelReferencePick();
        const auto input = view.extrusions_[0].forgeBody;
        ThreadParameters p;
        p.face = ref.point;
        p.nominalDiameter = 6;
        p.pitch = 1;
        p.holeDepth = 12;
        p.tipAngle = 118;
        p.length = 8;
        QString error;
        ThreadFaceInfo info;
        require(forgeThreadFaceInfo(*input,p.face,info,&error) && info.planar && std::abs(info.length-20)<1e-7,"spessore lungo la normale entrante");
        const double r = threadPilot(6,1,6).diameter/2, d = 3-r;
        for (int k = 0; k < 5; ++k) {
            p.throughHole = k >= 3;
            p.tipAngle = k == 1 ? 180 : k == 2 ? 135 : 118;
            p.leftHanded = k%2;
            p.length = k == 2 ? 12 : k == 4 ? 20 : 8;
            const auto part = forgeThread(input,p,&error);
            if (!part) std::cerr << error.toStdString() << std::endl;
            require(part && checkBody(*part,{true,true}).empty(),"foro automatico cieco o passante chiuso");
            const double tip = p.throughHole ? 0 : r/std::tan(p.tipAngle*kPi/360);
            const double volume = 32000 - kPi*r*r*((p.throughHole ? 20 : 12)+tip/3)
                - kPi*p.length*2*d/std::sqrt(3.)*(r*d+d*d/3);
            require(std::abs(massProperties(*part).volume-volume)<1e-4,"volume del foro, punta e filetto indipendenti");
            BodyDisplay display;
            forgeTessellate(*part,1,display);
            require(!display.failedFaces && display.faceIds.size()==int(part->faceIds().size()),"vista completa foro e punta");
        }
        p.throughHole = false;
        require(!forgeThread(input,p,&error),"filetto oltre il foro respinto");
        p.length = 8;
        p.holeDepth = 19.9;
        require(!forgeThread(input,p,&error),"punta oltre il fondo respinta");
        p.holeDepth = 12;
        ExtrusionObject definition;
        definition.feature = BodyFeature::Thread;
        definition.firstBody = 0;
        definition.thread = p;
        definition.thread.designation = QStringLiteral("M6 x 1");
        bool ui = false;
        QTimer::singleShot(0,&window,[&] {
            auto *hole = window.findChild<QDoubleSpinBox*>("threadHoleDepth");
            auto *tip = window.findChild<QDoubleSpinBox*>("threadTipAngle");
            auto *through = window.findChild<QCheckBox*>("threadThrough");
            auto *diagram = window.findChild<QWidget*>("threadDiagram");
            if (hole && tip && through && diagram) {
                ui = !diagram->isHidden() && !hole->isHidden() && !tip->isHidden() && hole->value()==12 && tip->value()==118;
                const auto before = diagram->grab().toImage();
                through->setChecked(true);
                ui = ui && !hole->isEnabled() && tip->isHidden() && std::abs(hole->value()-20)<1e-6
                    && before != diagram->grab().toImage();
                through->setChecked(false);
                ui = ui && hole->value()==12 && hole->isEnabled() && !tip->isHidden();
            }
            for (auto *dialog : window.findChildren<QDialog*>()) dialog->reject();
        });
        threadDialog(&window,&view,QStringLiteral("Foratura"),-1,definition,[](const auto&){return QString();});
        require(ui,"schema quotato unico e cambio cieco/passante");
        require(view.createBody(definition,{0}).isEmpty(),"creazione completa da centro in un solo passo");
        DocumentState state, loaded;
        state.extrusions = view.extrusions_;
        QByteArray bytes;
        require(encodeDocument(state,bytes,false).isEmpty() && decodeDocument(bytes,loaded).isEmpty()
            && loaded.extrusions.size()==2 && loaded.extrusions[1].thread.holeDepth==12
            && loaded.extrusions[1].thread.tipAngle==118 && loaded.extrusions[1].thread.length==8
            && std::abs(loaded.extrusions[1].thread.face.x-18)<1e-8,"riapertura centro, angolo e profondità");
    }

    static void associativeThreadChecks() {
        using namespace ForgeCad;
        using namespace ForgeCad::Kernel;
        QMainWindow window;
        CadViewport view(&window);
        view.resize(720,720);
        view.setViewFrame(QVector3D(1,0,0),QVector3D(0,0,1));
        PrimitiveParameters block;
        block.size[0] = block.size[1] = 40;
        block.size[2] = 20;
        require(view.createPrimitive(block,QStringLiteral("Piastra")).isEmpty(),"piastra per centri multipli");
        view.camera_.autoFit_ = false;
        view.camera_.zoom_ = 52;
        view.camera_.panX_ = view.camera_.panY_ = -20;
        SketchObject sketch;
        sketch.name = QStringLiteral("Posizioni");
        sketch.storyId = 15;
        sketch.customFrame = true;
        sketch.frame.origin[2] = 20;
        sketch.segments = {{{5,19},{31,19}},{{18,5},{18,32}}};
        CurveObject dot;
        dot.tool = DrawingTool::Point;
        dot.controlPoints = {{30,30}};
        dot.samples = dot.controlPoints;
        dot.numericallyValid = true;
        sketch.curves.append(dot);
        view.sketches_.append(sketch);
        const auto click = [&](int x,int y) {
            QPointF pos = view.projectWorldPoint(QVector3D(x,y,20)).toPoint()+QPoint(3,2);
            QMouseEvent down(QEvent::MouseButtonPress,pos,pos,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
            QMouseEvent up(QEvent::MouseButtonRelease,pos,pos,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(&view,&down);
            QApplication::sendEvent(&view,&up);
        };
        ExtrusionObject definition;
        definition.feature = BodyFeature::Thread;
        bool picked = false;
        QTimer::singleShot(0,&window,[&] {
            auto *list = window.findChild<QListWidget*>("threadCenters");
            require(view.refPicking_ && list,"scelta immediata del centro");
            click(18,19);
            require(list->count()==1 && view.refPicking_,"seconda selezione pronta");
            click(30,30);
            click(30,30);
            require(list->count()==2,"centro duplicato ignorato");
            click(5,19);
            require(list->count()==3,"terzo centro");
            window.findChild<QPushButton*>("threadRemove")->click();
            list->setCurrentRow(1);
            window.findChild<QPushButton*>("threadReplace")->click();
            click(5,19);
            require(list->count()==2 && !view.refPicking_,"sostituzione singola");
            window.findChild<QPushButton*>("threadReplace")->click();
            click(30,30);
            picked = list->count()==2;
            auto *box = window.findChild<QDialogButtonBox*>();
            box->button(QDialogButtonBox::Ok)->click();
        });
        QTimer::singleShot(3000,&window,[&]{ for (auto *dialog : window.findChildren<QDialog*>()) dialog->reject(); });
        const bool done = threadDialog(&window,&view,QStringLiteral("Filettatura"),-1,definition,[&](const auto &d) {
            return view.createBody(d,{d.firstBody});
        });
        require(done && picked && view.extrusions_.size()==2,"una sola funzione per due fori");
        const auto initial = view.extrusions_.last();
        const auto &centers = initial.thread.centers;
        require(centers.size()==2 && centers[0].second.kind==0 && centers[1].source.kind==6
            && centers[1].source.featureId==15 && sketchesOf(initial)==QVector<int>{0},"incrocio sul punto medio e punto autonomo associativi");
        const auto hasHole = [](const ForgeBody &body,double x,double y) {
            if (!body) return false;
            for (auto f : body->faceIds()) {
                const auto &s = *body->face(f).surface;
                if (s.type()!=SurfaceType::Cylinder) continue;
                const auto origin = static_cast<const CylindricalSurface&>(s).frame().origin();
                if (std::hypot(origin.x()-x,origin.y()-y) < 1e-7) return true;
            }
            return false;
        };
        require(hasHole(initial.forgeBody,18,19) && hasHole(initial.forgeBody,30,30),"posizioni esatte di entrambi i fori");
        view.sketches_[0].segments[1] = {{13,5},{13,32}};
        view.sketches_[0].curves[0].controlPoints[0] = {23,9};
        view.regenerateDependents(0);
        const auto moved = view.extrusions_.last();
        require(moved.error.isEmpty() && hasHole(moved.forgeBody,13,19) && hasHole(moved.forgeBody,23,9)
            && !hasHole(moved.forgeBody,18,19) && !hasHole(moved.forgeBody,30,30)
            && checkBody(*moved.forgeBody,{true,true}).empty(),"rigenerazione automatica dopo lo spostamento dei due centri");
        require(std::abs(massProperties(*initial.forgeBody).volume-massProperties(*moved.forgeBody).volume)<1e-5,
                "volume costante dopo spostamento dei filetti");
        DocumentState state, loaded;
        state.sketches = view.sketches_;
        state.extrusions = view.extrusions_;
        QByteArray bytes;
        require(encodeDocument(state,bytes,false).isEmpty() && decodeDocument(bytes,loaded).isEmpty(),"salvataggio centri associativi");
        auto &feature = loaded.extrusions[1];
        buildGeometry(loaded.extrusions[0],0,loaded.sketches,loaded.extrusions);
        loaded.sketches[0].segments[0] = {{5,25},{31,25}};
        feature.thread.throughHole = true;
        buildGeometry(feature,1,loaded.sketches,loaded.extrusions);
        require(feature.error.isEmpty() && hasHole(feature.forgeBody,13,25) && hasHole(feature.forgeBody,23,9),
            "dopo riapertura entrambi i fori passanti seguono lo schizzo");
        loaded.sketches[0].segments[1] = {{13,5},{13,12}};
        buildGeometry(feature,1,loaded.sketches,loaded.extrusions);
        require(!feature.forgeBody && feature.error.contains("Centro 1"),"incrocio perso segnalato senza ripiego su coordinate");
        loaded.sketches[0].segments[1] = {{13,5},{13,32}};
        loaded.sketches[0].curves[0].controlPoints[0] = {14,25};
        buildGeometry(feature,1,loaded.sketches,loaded.extrusions);
        require(!feature.forgeBody && feature.error.contains("Centro 2"),"sovrapposizione respinta senza risultato parziale");
        auto &source = loaded.sketches[0];
        source.curves[0].controlPoints[0] = {23,9};
        source.segments.prepend({{9,7},{33,7}});
        source.segmentSources.ids = {2,0,1};
        source.segmentSources.next = 3;
        buildGeometry(feature,1,loaded.sketches,loaded.extrusions);
        require(feature.error.isEmpty() && hasHole(feature.forgeBody,13,25),"gli indici cambiano, i tratti restano gli stessi");
        source.curveSources.ids = {1};
        source.curveSources.next = 2;
        buildGeometry(feature,1,loaded.sketches,loaded.extrusions);
        require(!feature.forgeBody && feature.error.contains("Centro 2"),"punto eliminato e ricreato allo stesso indice");
        ThreadParameters batch = moved.thread;
        batch.centers.clear();
        for (int j = 0; j < 4; ++j) for (int i = 0; i < 4; ++i) {
            ThreadCenter fixed;
            fixed.source.point = {5.+10*i,5.+10*j,20};
            batch.centers.append(fixed);
        }
        require(resolveThreadCenters(batch,1,{},{}).isEmpty(),"centri liberi");
        QString error;
        const auto start = std::chrono::steady_clock::now();
        const auto plate = forgeThread(state.extrusions[0].forgeBody,batch,&error);
        const auto end = std::chrono::steady_clock::now();
        require(plate && error.isEmpty() && checkBody(*plate,{true,true}).empty(),"16 fori in un’unica costruzione");
        const auto volume = massProperties(*plate).volume;
        require(std::abs(32000-volume-8*(32000-massProperties(*initial.forgeBody).volume))<1e-4,"volume dei sedici filetti");
        BodyDisplay mesh;
        forgeTessellate(*plate,1,mesh);
        require(!mesh.failedFaces && mesh.faceIds.size()==int(plate->faceIds().size()),"mesh completa dei 16 fori");
        if (qEnvironmentVariableIsSet("FORGECAD_THREAD_BENCH"))
            std::cout << "16 centri M6 " << std::chrono::duration<double,std::milli>(end-start).count() << " ms" << std::endl;
    }

    static void wholeThreadChecks() {
        using namespace ForgeCad;
        using namespace ForgeCad::Kernel;
        QMainWindow window;
        CadViewport view(&window);
        view.resize(720,720);
        PrimitiveParameters block;
        block.size[0] = block.size[1] = 50;
        block.size[2] = 20;
        require(view.createPrimitive(block,QStringLiteral("Piastra")).isEmpty(),"piastra per schizzo intero");
        const auto point = [](int x, int y) {
            CurveObject c;
            c.tool = DrawingTool::Point;
            c.controlPoints = {QPointF(x,y)};
            c.samples = c.controlPoints;
            c.numericallyValid = true;
            return c;
        };
        SketchObject sketch;
        sketch.name = QStringLiteral("Centri");
        sketch.storyId = 32;
        sketch.customFrame = true;
        sketch.frame.origin[2] = 20;
        sketch.segments = {{{5,19},{31,19}},{{18,5},{18,32}}};
        sketch.curves = {point(10,10),point(32,32)};
        view.sketches_.append(sketch);
        ExtrusionObject definition;
        definition.feature = BodyFeature::Thread;
        view.selectObject(SceneObjectKind::Sketch,0);
        bool preselected = false;
        QTimer::singleShot(0,&window,[&] {
            auto *choice = window.findChild<QComboBox*>("threadPointSketch");
            auto *list = window.findChild<QListWidget*>("threadCenters");
            preselected = choice && list && choice->currentData().toInt()==0 && list->count()==2 && !view.refPicking_;
            for (auto *dialog : window.findChildren<QDialog*>()) dialog->reject();
        });
        threadDialog(&window,&view,QStringLiteral("Filettatura"),-1,definition,[](const auto&){ return QString(); });
        require(preselected,"preselezione dello schizzo con rilevamento della faccia");
        view.selectObject(SceneObjectKind::None,-1);
        bool picked = false;
        QTimer::singleShot(0,&window,[&] {
            auto *choice = window.findChild<QComboBox*>("threadPointSketch");
            auto *list = window.findChild<QListWidget*>("threadCenters");
            const auto refs = view.storyboardReferences(SceneObjectKind::Sketch,0);
            require(choice && list && refs.size()==1 && refs.first().kind==7
                && refs.first().element.kind==-1,"schizzo intero selezionabile dall’albero");
            require(view.pickStoryboardReference(refs.first()).isEmpty(),"clic sulla riga dello schizzo");
            picked = !view.refPicking_ && choice->currentData().toInt()==0 && list->count()==2
                && window.findChild<QPushButton*>("threadRemove")->parentWidget()->isHidden();
            window.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        QTimer::singleShot(3000,&window,[&]{ for (auto *dialog : window.findChildren<QDialog*>()) dialog->reject(); });
        const bool done = threadDialog(&window,&view,QStringLiteral("Filettatura"),-1,definition,[&](const auto &d) {
            return view.createBody(d,{d.firstBody});
        });
        require(done && picked && view.extrusions_.size()==2,"due soli punti espliciti, tutti i fori in una funzione");
        const auto last = [&]() -> const ExtrusionObject & { return view.extrusions_.constLast(); };
        require(wholeThreadSketch(last().thread) && last().thread.centers.first().source.featureId==32
            && sketchesOf(last())==QVector<int>{0},"lo schizzo resta la sorgente dopo conferma");
        const auto bores = [](const ExtrusionObject &feature) {
            QMap<int,QString> result;
            if (feature.forgeBody) for (auto id : feature.forgeBody->faceIds()) {
                const auto &s = *feature.forgeBody->face(id).surface;
                if (s.type()==SurfaceType::Cylinder) {
                    const auto o = static_cast<const CylindricalSurface&>(s).frame().origin();
                    result.insert(qRound(o.x()),elementName(*feature.forgeBody,EntityKind::Face,id.index));
                }
            }
            return result;
        };
        const auto initial = bores(last());
        require(initial.keys()==QList<int>({10,32}) && !initial.value(32).isEmpty(),"due fori con nomi persistenti");
        view.selectSketch(0);
        view.sketches_[0].curves.append(point(40,8));
        view.sketchEdited();
        view.endSketchMode();
        require(bores(last()).keys()==QList<int>({10,32,40}),"aggiunta automatica di un terzo foro");
        view.selectSketch(0);
        view.sketchSelections_ = {{1,0}};
        view.deleteSketchElements();
        view.endSketchMode();
        require(bores(last()).keys()==QList<int>({32,40}) && bores(last()).value(32)==initial.value(32),
                "rimozione del primo foro senza cambiare il nome del secondo");
        view.selectSketch(0);
        view.sketchSelections_ = {{1,0},{1,1}};
        view.deleteSketchElements();
        view.endSketchMode();
        require(last().error.isEmpty() && wholeThreadSketch(last().thread) && last().forgeBody==view.extrusions_[0].forgeBody,
                "zero punti conserva il solido e la dipendenza");
        DocumentState state, loaded;
        state.sketches = view.sketches_;
        state.extrusions = view.extrusions_;
        QByteArray data;
        require(encodeDocument(state,data,false).isEmpty() && decodeDocument(data,loaded).isEmpty()
            && wholeThreadSketch(loaded.extrusions[1].thread),"salvataggio e riapertura dello schizzo senza punti");
        loaded.sketches[0].curves.append(point(27,22));
        buildGeometry(loaded.extrusions[0],0,loaded.sketches,loaded.extrusions);
        buildGeometry(loaded.extrusions[1],1,loaded.sketches,loaded.extrusions);
        require(bores(loaded.extrusions[1]).keys()==QList<int>({27}),"nuovo foro dopo riapertura del gruppo vuoto");
        loaded.sketches[0].storyId = 33;
        buildGeometry(loaded.extrusions[1],1,loaded.sketches,loaded.extrusions);
        require(!loaded.extrusions[1].error.isEmpty() && !loaded.extrusions[1].forgeBody,"nessuna sostituzione implicita dello schizzo");
    }

    static void existingBlindThreadChecks() {
        using namespace ForgeCad;
        using namespace ForgeCad::Kernel;
        const double radius = 3.4, angle = 59*kPi/180, depth = 12;
        const Frame3 frame(Vec3(2,-7,11),Vec3(0,1,0),Vec3(1,0,0));
        // Il piano della spalla attraversa il box del filetto, ma il suo
        // contorno interno è lontano dal foro. Il fondo ha la punta a 118°.
        const auto blank = [&](double wall, double outside, bool split) {
            const double bottom = -radius/std::tan(angle);
            const Vec2 p[] = {{0,bottom-wall},{11,bottom-wall},{11,6},{outside,6},
                              {outside,depth},{radius,depth},{radius,0},{0,bottom}};
            ProfileRegion region;
            for (int i = 0; i < 8; ++i) {
                const auto dir = p[(i+1)%8]-p[i];
                region.outer.segments.push_back({std::make_shared<Line<2>>(p[i],dir),{0,norm(dir)}});
            }
            auto body = makeRevolution(frame,region);
            if (split) {
                std::vector<EdgeId> edges;
                for (auto e : body.edgeIds()) edges.push_back(e);
                for (auto e : edges) {
                    const auto &edge = body.edge(e);
                    if (edge.curve->type() != CurveType::Circle
                        || std::abs(static_cast<const Circle<3>&>(*edge.curve).radius()-radius)>1e-8) continue;
                    const double t = (edge.range.lo+edge.range.hi)/2;
                    body.semv(e,edge.curve->point(t),t);
                }
                require(!computePCurves(body),"pcurve degli anelli composti da due archi");
            }
            require(checkBody(body).empty(),"solido di partenza con punta");
            return publishBody(std::move(body));
        };
        const auto parameters = [&](const ForgeBody &body) {
            ThreadParameters p;
            p.pitch = 1.25;
            p.nominalDiameter = 8;
            for (auto f : body->faceIds())
                if (body->face(f).surface->type()==SurfaceType::Cylinder && !body->face(f).sense)
                    p.face = faceReference(*body,f,frame.origin()+radius*frame.xDir()+6*frame.zDir());
            return p;
        };
        const auto base = blank(3,9,false);
        const auto original = writeBodyBinary(*base);
        QString error;
        ThreadFaceInfo info;
        require(forgeThreadFaceInfo(*base,parameters(base).face,info,&error),"riconoscimento del foro cieco");
        const auto tip = threadBottom(*base,info);
        require(std::abs(tip.angle-118)<1e-8 && std::abs(info.length-depth)<1e-8,"angolo e tratto cilindrico distinti");
        for (int k = 0; k < 8; ++k) {
            const auto body = k < 4 ? base : blank(3,9,true);
            auto p = parameters(body);
            p.reverse = k&1;
            p.leftHanded = k&4;
            p.length = (k&2) ? 8.5 : depth;
            p.manualPilot = k < 4 ? 0 : 7;
            const auto part = forgeThread(body,p,&error);
            require(part && error.isEmpty() && checkBody(*part,{true,true}).empty(),"filetto sul foro cieco esistente");
            const double r = p.manualPilot ? 3.5 : threadPilot(8,p.pitch,6).diameter/2;
            const double d = 4-r;
            const double groove = kPi*p.length*2*d/std::sqrt(3.)/p.pitch*(r*d+d*d/3);
            const double change = kPi*((r*r-radius*radius)*depth+(r*r*r-radius*radius*radius)/(3*std::tan(angle)));
            require(std::abs(massProperties(*body).volume-massProperties(*part).volume-change-groove)<1e-4,
                    "volume di preforo, filetto e punta ridimensionata");
            bool found = false;
            for (auto f : part->faceIds()) if (part->face(f).surface->type()==SurfaceType::Cone) {
                const auto &cone = static_cast<const ConicalSurface&>(*part->face(f).surface);
                found = std::abs(std::abs(cone.semiAngle())-angle)<1e-8
                    && distance(cone.apex(),frame.origin()-r/std::tan(angle)*frame.zDir())<1e-8;
            }
            require(found,"angolo invariato e quota dell’apice aggiornata");
            BodyDisplay display;
            forgeTessellate(*part,1,display);
            require(!display.failedFaces && display.faceIds.size()==int(part->faceIds().size()),"mesh compresa la punta esistente");
        }
        require(original==writeBodyBinary(*base),"foro di partenza invariato");
        const auto thin = blank(.02,9,false);
        auto pilot = parameters(thin);
        pilot.manualPilot = 7;
        require(!forgeThread(thin,pilot,&error) && !error.isEmpty(),"la nuova punta non può sfondare il fondo");
        const auto narrow = blank(3,3.8,false);
        error.clear();
        require(!forgeThread(narrow,parameters(narrow),&error) && !error.isEmpty(),"parete laterale troppo vicina");

        QMainWindow window;
        CadViewport view(&window);
        ExtrusionObject root, feature;
        root.forgeBody = base;
        root.visible = root.solid = true;
        view.extrusions_ = {root};
        feature.feature = BodyFeature::Thread;
        feature.firstBody = 0;
        feature.thread.face = parameters(base).face;
        QTimer::singleShot(0,&window,[&] {
            auto *reverse = window.findChild<QCheckBox*>("threadReverse");
            auto *length = window.findChild<QDoubleSpinBox*>("threadLength");
            require(reverse && !reverse->isChecked() && reverse->text().contains("fondo") && length,
                    "partenza predefinita dalla bocca del foro cieco");
            length->setValue(8.5);
            window.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        });
        QTimer::singleShot(3000,&window,[&]{ for (auto *dialog : window.findChildren<QDialog*>()) dialog->reject(); });
        const bool ok = threadDialog(&window,&view,QStringLiteral("Filettatura"),-1,feature,[&](const auto &d) {
            require(d.thread.reverse==tip.first && d.thread.nominalDiameter==8 && d.thread.pitch==1.25
                    && d.thread.length==8.5,"M8 × 1,25 automatico dalla bocca");
            QString issue;
            require(bool(forgeThread(base,d.thread,&issue)),"conferma del foro esistente");
            return issue;
        });
        require(ok,"conferma dal pannello con punta conica");
    }

    static void threadPilotChecks() {
        using namespace ForgeCad;
        using namespace ForgeCad::Kernel;
        const auto near = [](double a, double b) { return std::abs(a-b) < 1e-8; };
        const auto limit = threadPilot(10,1.5,6);
        require(near(limit.minimum,8.376) && near(limit.maximum,8.676) && near(limit.diameter,8.526),
                "M10x1,5 6H D1 e centro campo");
        require(near(threadPilot(10,1.5,5).diameter,8.494) && near(threadPilot(10,1.5,7).diameter,8.5635),
                "5H e 7H ricalcolano il preforo");
        require(!threadPilot(1,.25,6).diameter && threadPilot(1,.25,5).diameter > 0
                && !threadPilot(8,.73,6).diameter,"passi e gradi non tabulati");
        for (const auto &choice : threadChoices(0))
            require(threadPilot(choice.diameter, choice.pitch, 5).diameter > 0, "passi metrici coperti");

        const auto ring = publishBody(booleanOperation(makeCylinder(Frame3(),10,12),
            makeCylinder(Frame3(Vec3(0,0,-1),Vec3(0,0,1),Vec3(1,0,0)),4.25,14),Kernel::BooleanOperation::Subtract));
        const auto original = writeBodyBinary(*ring);
        ThreadParameters p;
        p.nominalDiameter = 10;
        p.designation = QStringLiteral("M10 x 1,5");
        for (auto f : ring->faceIds()) if (!ring->face(f).sense && ring->face(f).surface->type()==SurfaceType::Cylinder)
            p.face = faceReference(*ring,f,Vec3(4.25,0,6));
        for (int k = 0; k < 4; ++k) {
            p.reverse = k & 1;
            p.leftHanded = k & 2;
            p.length = k == 0 ? 0 : k == 1 ? 7.3 : k == 2 ? 0.6 : 8;
            p.pilotClass = k == 0 ? 6 : k == 1 ? 5 : 7;
            p.manualPilot = k == 3 ? 8.42 : 0;
            const double d = p.manualPilot ? p.manualPilot : threadPilot(10,1.5,p.pilotClass).diameter;
            QString error;
            const auto part = forgeThread(ring,p,&error);
            require(part && error.isEmpty() && checkBody(*part).empty(), "preforo, verso e lunghezza parziale");
            bool found = false;
            for (auto f : part->faceIds()) {
                const auto &s = *part->face(f).surface;
                if (s.type()==SurfaceType::Cylinder && !part->face(f).sense)
                    found = near(2*static_cast<const CylindricalSurface&>(s).radius(),d);
            }
            require(found,"D1 effettivo sul cilindro interno");
            // Integrale della corona asportata su un passo a profilo triangolare.
            const double r = d/2, depth = 5-r, h = p.length > 0 ? p.length : 12;
            const double removed = kPi*h*(2*depth/std::sqrt(3.)/p.pitch)*(r*depth+depth*depth/3);
            const double expected = 12*kPi*(100-r*r)-removed;
            require(std::abs(massProperties(*part).volume-expected)<1e-4,"volume del filetto, quota e diametro maggiore");
            BodyDisplay display;
            forgeTessellate(*part,1,display);
            for (auto f : part->faceIds()) require(display.triangleFaces.contains(f.index),"vista senza facce mancanti");
            require(checkBody(readBodyBinary(writeBodyBinary(*part))).empty(),"riapertura B-rep del foro");
        }
        require(original == writeBodyBinary(*ring),"il preforo lascia intatto il predecessore");
        ThreadParameters invalid = p;
        QString error;
        for (double d : {10.,10.5,5.}) {
            invalid.manualPilot = d;
            require(!forgeThread(ring,invalid,&error) && !error.isEmpty(),"preforo impossibile respinto");
        }
        DocumentState state, loaded;
        ExtrusionObject root, feature;
        ExchangeBody source;
        source.name = "Foro";
        source.body = *ring;
        root.feature = BodyFeature::Imported;
        root.importSource = QStringLiteral("foro.step");
        root.importData = QByteArray::fromStdString(writeStep({source}));
        feature.feature = BodyFeature::Thread;
        feature.firstBody = 0;
        feature.thread = p;
        state.extrusions = {root,feature};
        QTemporaryDir dir;
        const auto path = dir.filePath(QStringLiteral("preforo.prt"));
        require(saveDocumentFile(path,state,false).isEmpty() && loadDocumentFile(path,loaded).isEmpty()
            && loaded.extrusions.size()==2, "documento con classe del preforo");
        const auto &saved = loaded.extrusions[1].thread;
        require(saved.pilotClass==7 && near(saved.nominalDiameter,10) && near(saved.manualPilot,8.42)
                && !saved.legacySweep,"classe e diametro manuale persistenti");

        QMainWindow window;
        CadViewport view(&window);
        root.forgeBody = ring;
        root.visible = true;
        view.extrusions_ = {root};
        feature.thread = {};
        feature.thread.face = p.face;
        bool ui = false;
        QTimer::singleShot(0,&window,[&] {
            auto *size = window.findChild<QComboBox*>("threadSize");
            auto *grade = window.findChild<QComboBox*>("threadPilotClass");
            auto *manual = window.findChild<QCheckBox*>("threadPilotManual");
            auto *diameter = window.findChild<QDoubleSpinBox*>("threadPilotDiameter");
            if (size && grade && manual && diameter) {
                ui = size->currentText()==p.designation && grade->currentText()=="6H" && near(diameter->value(),8.526);
                grade->setCurrentIndex(grade->findData(5));
                ui = ui && near(diameter->value(),8.494);
                manual->setChecked(true);
                diameter->setValue(8.42);
                grade->setCurrentIndex(grade->findData(7));
                ui = ui && diameter->isEnabled() && near(diameter->value(),8.42);
                manual->setChecked(false);
                ui = ui && !diameter->isEnabled() && near(diameter->value(),8.5635);
                size->setCurrentIndex(size->findText(QStringLiteral("M6 x 1")));
                ui = ui && near(diameter->value(),threadPilot(6,1,7).diameter);
            }
            for (auto *dialog : window.findChildren<QDialog*>()) dialog->reject();
        });
        threadDialog(&window,&view,QStringLiteral("Filettatura"),-1,feature,[](const auto&){return QString();});
        require(ui,"pannello preforo, classe, manuale e ritorno automatico");
    }

    static void threadEdges(bool gl) {
        if (qEnvironmentVariableIsSet("FORGECAD_THREAD_BENCH")) benchmarkThreads();
        threadClearanceChecks();
        curvedThreadChecks();
        threadCenterChecks();
        associativeThreadChecks();
        wholeThreadChecks();
        threadPilotChecks();
        existingBlindThreadChecks();
        using namespace ForgeCad;
        using namespace Kernel;
        const Body cylinder=makeCylinder(Frame3(),5,10);
        const Body box=makeBox(Frame3(Vec3(-10,-7,-3),Vec3(0,0,1),Vec3(1,0,0)),20,14,3);
        auto base=std::make_shared<const Body>(booleanOperation(cylinder,box,Kernel::BooleanOperation::Unite));
        FaceId side;
        for(auto face:base->faces())if(base->face(face).surface->type()==SurfaceType::Cylinder){side=face;break;}
        require(side.valid(),"fixture cilindro e base rettangolare");
        ThreadParameters parameters;parameters.pitch=1.5;parameters.length=3;
        const auto fin=base->loop(base->face(side).loops.front()).first;
        parameters.face=faceReference(*base,side,base->finPoint(fin,.5));
        QString error;const auto threaded=forgeThread(base,parameters,&error);
        require(threaded && error.isEmpty(),"filettatura reale sulla base rettangolare");
        const auto original=writeBodyBinary(*threaded);
        Gui::SceneRenderer renderer;
        BodyDisplay display;
        QVector<int> straight;
        for(int quality=0;quality<3;++quality) {
            forgeTessellate(*threaded,quality,display);
            const auto hidden=renderer.threadSeamEdges(display,threaded);
            require(!hidden.isEmpty(),"cuciture lisce del filetto restano nascoste");
            straight.clear();
            for(int i=0;i<display.edges.size();++i) {
                const auto &edge=threaded->edge(EdgeId(display.edgeIds[i]));
                const auto middle=edge.curve->point((edge.range.lo+edge.range.hi)*.5);
                if(edge.curve->type()==CurveType::Line && (std::abs(middle.x())>7 || std::abs(middle.y())>6)) {
                    straight.append(i);
                    require(!hidden.contains(i),"bordi rettilinei della base conservati dopo filettatura");
                }
                const auto a=edge.curve->point(edge.range.lo), b=edge.curve->point(edge.range.hi);
                if(norm(b-a)>1e-7 && norm(cross(middle-a,b-a))/norm(b-a)>1e-4)
                    require(!hidden.contains(i),"profili curvi del filetto conservati");
            }
            require(straight.size()==12,"tutti i dodici bordi del parallelepipedo presenti");
            const auto *storage=renderer.threadSeamEdges(display,threaded).constData();
            require(renderer.threadSeamEdges(display,threaded).constData()==storage,"classificazione riusata senza ricalcolo");
            auto legacy=display;legacy.edgeIds.clear();
            require(renderer.threadSeamEdges(legacy,threaded).isEmpty() && renderer.threadSeamEdges(display,{}).isEmpty(),
                    "senza topologia o identificativi si conservano tutti i bordi");
        }
        require(writeBodyBinary(*threaded)==original,"il filtro non modifica la geometria esatta");
        // Le facce B-spline possono avere spigoli veri: il tipo da solo non basta.
        Body sharp=box;
        for(auto face:sharp.faces()) {
            const auto plane=sharp.face(face).surface;
            sharp.face(face).surface=std::make_shared<BSplineSurface>(1,1,
                std::vector<double>{-30,-30,30,30},std::vector<double>{-30,-30,30,30},2,2,
                std::vector<Vec3>{plane->point(-30,-30),plane->point(-30,30),plane->point(30,-30),plane->point(30,30)});
        }
        const auto sharpBody=std::make_shared<const Body>(sharp);BodyDisplay sharpDisplay;forgeTessellate(sharp,1,sharpDisplay);
        require(renderer.threadSeamEdges(sharpDisplay,sharpBody).isEmpty(),"spigoli vivi tra facce B-spline conservati");
        const auto sheet=std::make_shared<const Body>(surface_fixture::patch());BodyDisplay sheetDisplay;forgeTessellate(*sheet,1,sheetDisplay);
        require(renderer.threadSeamEdges(sheetDisplay,sheet).isEmpty(),"bordi liberi delle superfici conservati");
        auto restored=std::make_shared<const Body>(readBodyBinary(original));
        // Una nuova voce puo' riallocare il vettore della cache: confronta
        // copie dei risultati, non riferimenti ottenuti in due chiamate.
        const auto savedSeams=renderer.threadSeamEdges(display,threaded);
        const auto restoredSeams=renderer.threadSeamEdges(display,restored);
        require(restoredSeams==savedSeams,
                "classificazione valida anche sulla geometria riaperta da cache");
        auto changed=display;std::reverse(changed.edges.begin(),changed.edges.end());std::reverse(changed.edgeIds.begin(),changed.edgeIds.end());
        const auto reordered=renderer.threadSeamEdges(changed,threaded);
        for(int i:renderer.threadSeamEdges(display,threaded))require(reordered.contains(display.edges.size()-1-i),
                "cache invalidata quando cambiano ordine e identificativi delle polilinee");
        if(gl) {
            CadViewport view;view.resize(720,720);view.show();QApplication::processEvents();view.makeCurrent();
            QOpenGLFramebufferObject fbo(QSize(900,900),QOpenGLFramebufferObject::CombinedDepthStencil);
            require(fbo.isValid(),"framebuffer per regressione bordi filettatura");
            QMatrix4x4 projection;projection.ortho(-18,18,-18,18,-100,100);
            QMatrix4x4 model;model.rotate(55,1,0,0);model.rotate(25,0,0,1);
            view.overlayRenderer_.setMatrices(projection,model);view.displayCache_.setMatrices(projection,model);
            auto lines=display;lines.vertices.clear();lines.normals.clear();
            const auto capture=[&](bool preview,bool filtered,int mode) {
                fbo.bind();glViewport(0,0,900,900);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
                glDisable(GL_DEPTH_TEST);glDisable(GL_BLEND);glDisable(GL_CULL_FACE);
                if(preview) {
                    Gui::SceneRenderer::PreviewStyle style;style.thread=true;style.displayMode=mode;
                    if(filtered)style.threadGeometry=threaded;
                    view.sceneRenderer_.drawFeaturePreview(view.displayCache_,view.overlayRenderer_,lines,{},style);
                } else {
                    Gui::SceneRenderer::BodyEdgeStyle style;style.thread=true;style.displayMode=mode;
                    if(filtered)style.threadGeometry=threaded;
                    view.sceneRenderer_.drawBodyEdges(view.displayCache_,view.overlayRenderer_,lines,style);
                }
                glFinish();const auto result=fbo.toImage();fbo.release();return result;
            };
            const auto all=capture(false,false,2), filtered=capture(false,true,2), preview=capture(true,true,2);
            const auto whiteAt=[&](const QImage &img,int index) {
                const auto &line=display.edges[index];const auto world=(line.first()+line.last())*.5f;
                const auto p=projection*model*QVector4D(world,1);
                const int x=qRound((p.x()/p.w()+1)*450),y=qRound((1-p.y()/p.w())*450);
                for(int a=-2;a<=2;++a)for(int b=-2;b<=2;++b)if(img.rect().contains(x+a,y+b)) {
                    const auto c=img.pixelColor(x+a,y+b);if(c.red()>100 && c.green()>100 && c.blue()>100)return true;
                }
                return false;
            };
            for(int i:straight)require(whiteAt(all,i) && whiteAt(filtered,i) && whiteAt(preview,i),
                    "rendering corpo e anteprima conservano i bordi rettilinei dopo filettatura");
            int suppressed=0;
            for(int i:view.sceneRenderer_.threadSeamEdges(display,threaded))
                if(whiteAt(all,i) && !whiteAt(filtered,i))++suppressed;
            require(suppressed>0 && all!=filtered,"cuciture effettivamente assenti dal framebuffer ombreggiato");
            require(capture(false,true,0)==capture(false,false,0),"wireframe conserva tutte le cuciture per ispezione");
            const auto directory=qEnvironmentVariable("FORGECAD_THREAD_EDGE_QA_DIR");
            if(!directory.isEmpty()){QDir().mkpath(directory);all.save(directory+"/all.png");filtered.save(directory+"/filtered.png");preview.save(directory+"/preview.png");}
            require(glGetError()==GL_NO_ERROR,"disegno bordi senza errori OpenGL");
            // Le cache dei corpi non piu' disegnati si liberano a fine frame.
            view.sceneRenderer_.render(view.size(),[]{});
            require(view.sceneRenderer_.threadEdgeCache_.empty(),"nessuna cache trattenuta da un frame senza corpi filettati");
            view.doneCurrent();view.hide();
        }
        std::cout<<"PASS thread edges: corpo originale, cuciture, spigoli vivi, cache e anteprima"<<std::endl;
    }

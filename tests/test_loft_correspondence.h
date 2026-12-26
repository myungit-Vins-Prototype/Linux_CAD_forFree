// Incluso nella classe friend ViewportInteractionTest.
static void loftGuideChainControls() {
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;
    DocumentState document;
    for (double z : {0.0, 10.0}) {
        SketchObject profile;
        profile.customFrame = true;
        profile.frame.origin[2] = z;
        profile.segments = {{{0, 0}, {10, 0}}};
        document.sketches.append(profile);
    }
    SketchObject guide;
    guide.name = QStringLiteral("Guida con un tratto scollegato");
    guide.plane = 1;
    guide.segments = {{{0, 0}, {0, 5}}, {{5, 4}, {5, 6}}};
    CurveObject curve;
    curve.tool = DrawingTool::Spline;
    curve.controlPoints = {{0, 5}, {0, 10}};
    recalculateCurve(curve);
    guide.curves = {curve};
    document.sketches.append(guide);

    QMainWindow window;
    CadViewport view(&window);
    window.setCentralWidget(&view);
    window.resize(900, 650);
    view.resize(900, 650);
    view.loadDocument(document);
    view.setViewNormal(1);
    view.fitAll();
    ExtrusionObject initial;
    initial.feature = BodyFeature::Loft;
    initial.loftSketches = {0, 1};
    initial.loftSurface = true;
    std::exception_ptr failure;
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = window.findChild<QDialog *>("loftDialog");
        try {
            require(dialog, "pannello Loft aperto per scegliere i tratti");
            auto *pick = dialog->findChild<QPushButton *>("loftPickGuideChain");
            auto *add = dialog->findChild<QPushButton *>("loftAddGuideChain");
            auto *guides = dialog->findChild<QListWidget *>("loftGuides");
            require(pick && add && guides && !add->isEnabled(), "controlli della guida composta disponibili");
            const auto click = [&](const Vec3 &point) {
                const QPoint pixel = view.projectWorldPoint(QVector3D(float(point.x()), float(point.y()), float(point.z()))).toPoint();
                for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
                    QMouseEvent event(type, pixel, view.mapToGlobal(pixel), Qt::LeftButton,
                                      type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
                    QApplication::sendEvent(&view, &event);
                }
            };
            const int count = guides->count();
            pick->click();
            click({0, 0, 2.5});
            require(view.refMarks_.size() == 1 && !add->isEnabled(), "il primo tratto rimane nella selezione in corso");
            click({5, 0, 5});
            require(view.refMarks_.size() == 2 && add->isEnabled(), "distinti i due tratti selezionati");
            add->click();
            require(guides->count() == count && view.referencePicking(), "una catena scollegata resta modificabile e non diventa una guida");
            click({5, 0, 5});
            click({0, 0, 7.5});
            add->click();
            require(guides->count() == count + 1 && !view.referencePicking() && view.refMarks_.isEmpty(),
                    "segmento e spline adiacenti formano una sola guida");
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            if (dialog->isVisible()) dialog->reject();
        } catch (...) {
            failure = std::current_exception();
            if (dialog) dialog->reject();
        }
    });
    const auto accepted = loftDialog(&window, &view, QStringLiteral("Loft con guida composta"), -1, initial,
        [&](const ExtrusionObject &definition) { return view.createBody(definition); });
    if (failure) std::rethrow_exception(failure);
    require(accepted && view.extrusions().size() == 1, "Loft creato con la guida composta");
    const auto &loft = view.extrusions().front();
    const SketchPathRef expected{2, {0}, {0}};
    require(loft.loftGuides.isEmpty() && loft.loftEdgeGuides.isEmpty()
            && loft.loftGuidePaths == QVector<SketchPathRef>{expected}
            && loft.forgeBody && checkBody(*loft.forgeBody).empty(), "un solo riferimento associativo e geometria valida");
    QByteArray bytes;
    DocumentState decoded;
    require(encodeDocument(view.documentState(), bytes, false).isEmpty()
            && decodeDocument(bytes, decoded).isEmpty()
            && decoded.extrusions.front().loftGuidePaths == QVector<SketchPathRef>{expected},
            "il documento conserva la guida composta");
}
static void loftBridgeEndpoint() {
    using namespace ForgeCad;
    using namespace ForgeCad::Kernel;
    LoftSection a, b;
    for (auto *section : {&a, &b}) {
        const double z = section == &a ? 0. : 10.;
        auto curve = std::make_shared<BSplineCurve<3>>(2, std::vector<double>{0,0,0,1,1,1},
            std::vector<Vec3>{{0,0,z}, {4,2,z}, {10,0,z}});
        section->path = {{curve, {0,1}}};
    }
    const auto at = [&](double t) {
        LoftOptions options;
        options.reverseSections = {true, true};
        options.correspondencePoints = {{a.path[0].curve->point(t), {0,0,0}}, {{10,0,10}, {0,0,10}}};
        ExtrusionObject body;
        body.feature = BodyFeature::Loft;
        body.featureId = 852;
        body.loftSurface = true;
        body.forgeBody = std::make_shared<const Body>(loftSheet({a,b}, options));
        registerFeatureGenealogy(body, 0, {}, {body});
        return body;
    };
    const auto whole = at(1.);
    const auto &shape = *whole.forgeBody;
    SpatialBridgeEnd end;
    end.source.kind = 4;
    end.source.index = 0;
    end.source.featureId = whole.featureId;
    const auto mid = a.path[0].curve->point(.5);
    for (auto id : shape.edges()) {
        const auto &e = shape.edge(id);
        if (projectPoint(*e.curve, mid, e.range).distance < 1e-9) end.source.point = edgeReference(shape, id, mid);
    }
    require(!end.source.point.name.isEmpty(), "nome del bordo della Loft aperta");
    const auto trimmed = at(.25);
    std::array<Vec3,3> jet;
    require(spatialBridgeJet(end, 1, {}, {trimmed}, {}, jet) &&
            distance(jet[0], a.path[0].curve->point(.25)) < 1e-9, "ponte solidale al limite mobile della Loft");
    require(spatialBridgeJet(end, 1, {}, {whole}, {}, jet) &&
            distance(jet[0], a.path[0].curve->point(1.)) < 1e-9, "ritorno all'estremo originale");
    end.position = .5;
    require(!spatialBridgeJet(end, 1, {}, {trimmed}, {}, jet), "un punto interno ambiguo non viene riagganciato");
    end.position = 0.;
    end.source.point.context = -1;
    require(!spatialBridgeJet(end, 1, {}, {trimmed}, {}, jet), "nessuna scelta senza il contesto topologico");
}
static void loftCorrespondenceControls(bool native = false) {
    loftBridgeEndpoint();
    loftGuideChainControls();
    using namespace ForgeCad; using namespace ForgeCad::Kernel;
    const auto check=[](bool ok,const char *text){if(!ok)throw std::runtime_error(text);};
    DocumentState doc;
    for(int i=0;i<3;++i){
        SketchObject s;s.name=QStringLiteral("Profilo %1").arg(i+1);s.storyId=501+i;s.beforeFeatureId=601;s.storyOrder=i;
        s.customFrame=true;s.frame.origin[2]=i*10;
        CurveObject c;c.tool=DrawingTool::Circle;c.controlPoints={{0,0},{5.0+i,0}};recalculateCurve(c);
        s.curves={c};doc.sketches.append(s);
    }
    ExtrusionObject loft;loft.name="Loft controllata";loft.feature=BodyFeature::Loft;loft.loftSurface=true;loft.featureId=601;
    for(int i=0;i<3;++i){GeometryRef r;r.kind=7;r.index=i;r.element={-1,-1,-1};loft.loftSections.append(r);}
    QString error;loft.forgeBody=forgeReferencedLoft(loft,0,doc.sketches,{},&error);
    if(!loft.forgeBody)throw std::runtime_error(error.toStdString());
    doc.extrusions={loft};normalizeModelHistory(doc);
    QMainWindow window;
    CadViewport view(native ? &window : nullptr);
    view.resize(1050,780);
    view.loadDocument(doc);
    if (native) {
        window.setCentralWidget(&view);
        window.resize(1050,780);
        window.show();
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed()<500) QApplication::processEvents();
    }
    LoftCorrespondenceEditor editor(&view,0,nullptr);
    editor.synchronize(loft,{11,22,33});
    auto *enable=editor.findChild<QCheckBox*>("loftCorrespondenceEnabled");
    auto *section=editor.findChild<QComboBox*>("loftCorrespondenceSection");
    auto *connector=editor.findChild<QComboBox*>("loftCorrespondenceConnector");
    auto *position=editor.findChild<QDoubleSpinBox*>("loftCorrespondencePosition");
    auto *add=editor.findChild<QPushButton*>("loftCorrespondenceAdd");
    auto *reverse=editor.findChild<QPushButton*>("loftCorrespondenceReverse");
    enable->setChecked(true);check(section->count()==3&&connector->count()==1,"controlli iniziali per tre sezioni chiuse");
    auto edited=loft;editor.copyTo(edited,{11,22,33});
    const double original=edited.loftCorrespondences[1].positions[0];
    section->setCurrentIndex(1);position->setValue(25.0);
    add->click();check(connector->count()==2,"aggiunta di una colonna per tutte le sezioni");
    editor.copyTo(edited,{11,22,33});
    check(std::abs(edited.loftCorrespondences[1].positions[0]-.25)<1e-9,"punto manuale sulla seconda sezione");
    check(edited.loftCorrespondences[0].positions.size()==2&&edited.loftCorrespondences[2].positions.size()==2,"collegamenti completi");
    check(CadViewport::previewKey(edited,0)!=CadViewport::previewKey(loft,0),"anteprima invalida dopo cambio corrispondenza");
    auto reversed=edited;reverse->click();editor.copyTo(reversed,{11,22,33});
    check(reversed.loftCorrespondences[1].reverse,"verso invertito della sola sezione selezionata");reverse->click();
    auto reordered=edited;std::swap(reordered.loftSections[0],reordered.loftSections[2]);
    editor.synchronize(reordered,{33,22,11});editor.copyTo(reordered,{33,22,11});
    check(reordered.loftCorrespondences[1].positions==edited.loftCorrespondences[1].positions
        &&reordered.loftCorrespondences[0].positions==edited.loftCorrespondences[2].positions,"riordino mantiene i dati sulla sezione giusta");
    editor.synchronize(edited,{11,22,33});
    // Una modifica numerica e una costruzione kernel usano gli stessi profili esatti.
    const auto shape=forgeReferencedLoft(edited,0,view.sketches(),{},&error);
    if(!shape)throw std::runtime_error(error.toStdString());
    check(checkBody(*shape).empty(),"loft con controlli produce un B-rep valido");
    const auto applyError=view.updateBody(0,edited);
    if(!applyError.isEmpty())throw std::runtime_error(applyError.toStdString());
    view.undo();check(view.extrusions()[0].loftCorrespondences.isEmpty(),"Undo ripristina allineamento automatico");
    view.redo();check(view.extrusions()[0].loftCorrespondences[1].positions==edited.loftCorrespondences[1].positions,"Redo ripristina controlli");
    QByteArray bytes;DocumentState loaded;
    check(encodeDocument(view.documentState(),bytes,false).isEmpty()&&decodeDocument(bytes,loaded).isEmpty(),"codec64 corrispondenze");
    check(loaded.extrusions.size() == 1
          && loaded.extrusions.first().loftCorrespondences.size() == edited.loftCorrespondences.size(),
          "il codec conserva il numero delle sezioni con corrispondenze");
    check(loaded.extrusions.first().loftCorrespondences.at(1).positions == edited.loftCorrespondences.at(1).positions,
          "posizioni double conservate");
    check(!encodeDocumentDefinition63ForHash(view.documentState(),bytes).isEmpty(),"hash63 non perde silenziosamente controlli64");
    auto invalid=view.documentState();invalid.extrusions[0].loftCorrespondences[1].positions[0]=std::numeric_limits<double>::quiet_NaN();
    check(!encodeDocument(invalid,bytes,false).isEmpty(),"salvataggio rifiuta controlli non finiti");
    check(encodeDocumentDefinition63ForHash(doc,bytes).isEmpty()&&decodeDocument(bytes,loaded).isEmpty()
          &&loaded.extrusions[0].loftCorrespondences.isEmpty(),"documenti63 conservano allineamento automatico");
    // Picking: parte da un punto proiettato e termina sulla curva, senza usare XYZ della mesh.
    const auto sections=resolveLoftSections(edited,0,view.sketches(),{});
    section->setCurrentIndex(1);connector->setCurrentIndex(0);
    const auto pixel=[&](double fraction){const auto p=loftSectionPoint(sections[1],fraction);return view.loftControlScreen(QVector3D(p.x(),p.y(),p.z()));};
    const QPointF from=pixel(.25),to=pixel(.32);
    QImage markers(view.size(), QImage::Format_ARGB32_Premultiplied);
    markers.fill(Qt::transparent);
    {
        QPainter paint(&markers);
        view.drawViewportAnnotations(paint);
    }
    check(markers.rect().contains(from.toPoint()) && markers.pixelColor(from.toPoint()).rgba() == QColor::fromHsv(45, 170, 255).rgba(),
          "i punti di connessione sono disegnati nella passata condivisa delle annotazioni");
    QPointF interior;
    for (int row = 0; row < 3; ++row) {
        const auto world = loftSectionPoint(sections[row], edited.loftCorrespondences[row].positions[1]);
        interior += view.loftControlScreen(QVector3D(world.x(), world.y(), world.z())) / 3;
    }
    QImage connectors(view.size(), QImage::Format_ARGB32_Premultiplied);
    connectors.fill(Qt::transparent);
    {
        QPainter paint(&connectors);
        paint.setBrush(Qt::magenta);
        view.loftCorrespondenceOverlay_(paint);
    }
    check(connectors.rect().contains(interior.toPoint()) && connectors.pixelColor(interior.toPoint()).alpha() == 0,
          "le linee di collegamento non riempiono l'area fra i punti");
    QMouseEvent press(QEvent::MouseButtonPress,from,from,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(&view,&press);
    QMouseEvent move(QEvent::MouseMove,to,to,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(&view,&move);
    QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);QApplication::sendEvent(&view,&escape);
    editor.copyTo(edited,{11,22,33});check(std::abs(edited.loftCorrespondences[1].positions[0]-.25)<1e-8,"Esc annulla solo il trascinamento");
    QApplication::sendEvent(&view,&press);QApplication::sendEvent(&view,&move);
    QMouseEvent release(QEvent::MouseButtonRelease,to,to,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(&view,&release);
    editor.copyTo(edited,{11,22,33});
    check(std::abs(edited.loftCorrespondences[1].positions[0]-.32)<1e-4,"trascinamento vincolato alla sezione esatta");
    if(native){QElapsedTimer timer;timer.start();while(timer.elapsed()<200)QApplication::processEvents();
        check(view.grab().save("/tmp/forgecad-loft-correspondence-native.png"),"immagine dei collegamenti nel viewport");}
    editor.findChild<QPushButton*>("loftCorrespondenceReset")->click();editor.copyTo(edited,{11,22,33});
    check(edited.loftCorrespondences.isEmpty(),"ripristino automatico elimina i controlli manuali");editor.stop();
    check(!view.loftCorrespondenceOverlay_, "la chiusura del pannello rimuove l'overlay");
    auto united=view.extrusions()[0];united.loftMergeTangentFaces=true;
    check(CadViewport::previewKey(united,0)!=CadViewport::previewKey(view.extrusions()[0],0),"opzione unione invalida preview");
    check(view.updateBody(0,united).isEmpty(),"unione facce applicata");
    view.undo();check(!view.extrusions()[0].loftMergeTangentFaces,"Undo unione facce");
    view.redo();check(view.extrusions()[0].loftMergeTangentFaces,"Redo unione facce");
    check(encodeDocument(view.documentState(),bytes,false).isEmpty()&&decodeDocument(bytes,loaded).isEmpty()
          &&loaded.extrusions[0].loftMergeTangentFaces,"codec65 conserva unione facce");
    check(!encodeDocumentDefinition64ForHash(view.documentState(),bytes).isEmpty(),"codec64 non perde opzione65");
    check(encodeDocumentDefinition64ForHash(doc,bytes).isEmpty()&&decodeDocument(bytes,loaded).isEmpty()
          &&!loaded.extrusions[0].loftMergeTangentFaces,"legacy64 conserva separazione facce");
    // Riapertura e Annulla del vero pannello non modificano la feature.
    std::exception_ptr failure;
    if(native){window.resize(1450,1000);view.fitAll();}
    const auto saved=view.extrusions()[0];
    QTimer::singleShot(0,&window,[&]{auto *dialog=window.findChild<QDialog*>("loftDialog");try{
        check(dialog,"pannello loft aperto");
        auto *merge=dialog->findChild<QCheckBox*>("loftMergeTangentFaces");
        check(merge&&merge->isChecked(),"pannello ripristina unione facce");merge->setChecked(false);
        auto *toggle=dialog->findChild<QCheckBox*>("loftCorrespondenceEnabled");
        check(toggle&&toggle->isChecked(),"riapertura conserva controlli attivi");
        dialog->findChild<QDoubleSpinBox*>("loftCorrespondencePosition")->setValue(12.0);
        if(native){QElapsedTimer timer;timer.start();while(timer.elapsed()<500)QApplication::processEvents();
            check(window.grab().save("/tmp/forgecad-loft-correspondence-panel.png"),"pannello con controlli e overlay");}
    }catch(...){failure=std::current_exception();}if(dialog)dialog->reject();});
    loftDialog(&window,&view,QStringLiteral("Corrispondenze"),0,saved,[](const ExtrusionObject&){return QString();});
    if(failure)std::rethrow_exception(failure);
    check(view.extrusions()[0].loftCorrespondences[1].positions==saved.loftCorrespondences[1].positions,"Annulla non modifica il documento");
    check(view.extrusions()[0].loftMergeTangentFaces,"Annulla conserva unione facce precedente");
    // Una sezione a spigoli aggancia il vertice esatto anche se il mouse
    // si ferma alcuni pixel prima. Alt premuto al clic libera il gesto.
    DocumentState corners;
    auto cornerLoft=loft;
    cornerLoft.loftSections.resize(2);
    for (int row=0; row<2; ++row) {
        auto sketch=doc.sketches[row];
        sketch.curves.clear();
        const QVector<QPointF> vertices{{-10,-7},{10,-7},{10,7},{-10,7}};
        for (int i=0; i<vertices.size(); ++i)
            sketch.segments.append({vertices[i],vertices[(i+1)%vertices.size()]});
        corners.sketches.append(sketch);
    }
    cornerLoft.forgeBody=forgeReferencedLoft(cornerLoft,0,corners.sketches,{},&error);
    if(!cornerLoft.forgeBody)throw std::runtime_error(error.toStdString());
    cornerLoft.loftCorrespondences={{false,{0.12}},{false,{0.12}}};
    corners.extrusions={cornerLoft};
    normalizeModelHistory(corners);
    view.loadDocument(corners);
    view.fitAll();
    LoftCorrespondenceEditor cornerEditor(&view,0,nullptr);
    cornerEditor.initialize({11,22},cornerLoft.loftCorrespondences);
    cornerEditor.synchronize(cornerLoft,{11,22});
    const auto vertexSections=resolveLoftSections(cornerLoft,0,view.sketches(),{});
    const auto first=loftSectionPath(vertexSections[0]).front();
    const double vertex=loftSectionFraction(vertexSections[0],first.curve->point(first.range.hi));
    const auto onScreen=[&](double t) {
        const auto p=loftSectionPoint(vertexSections[0],t);
        return view.loftControlScreen(QVector3D(p.x(),p.y(),p.z()));
    };
    const QPointF target=onScreen(vertex)+(onScreen(vertex-0.04)-onScreen(vertex))
        *(5.0/QLineF(onScreen(vertex-0.04),onScreen(vertex)).length());
    const auto drag=[&](double start,Qt::KeyboardModifiers modifiers) {
        const QPointF pick=onScreen(start);
        QMouseEvent begin(QEvent::MouseButtonPress,pick,pick,Qt::LeftButton,Qt::LeftButton,modifiers);
        QMouseEvent mid(QEvent::MouseMove,target,target,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
        QMouseEvent end(QEvent::MouseButtonRelease,target,target,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(&view,&begin);
        QApplication::sendEvent(&view,&mid);
        QApplication::sendEvent(&view,&end);
        cornerEditor.copyTo(cornerLoft,{11,22});
        return cornerLoft.loftCorrespondences[0].positions[0];
    };
    check(view.beginReferencePick(DatumRoleCurve | DatumRoleLine, 0).isEmpty(), "picking continuo delle sezioni");
    check(drag(0.12,Qt::NoModifier)==vertex,"presa del collegamento e aggancio al vertice durante il picking");
    check(view.referencePicking(), "continua la scelta di sezioni fuori dalle maniglie");
    view.cancelReferencePick();
    check(std::abs(drag(vertex,Qt::AltModifier)-vertex)>1e-5,"Alt esclude l'aggancio per tutto il trascinamento");
    cornerEditor.stop();

    // Una sezione da curva estratta ha uno spigolo interno al dominio
    // della NURBS. Il punto intermedio deve agganciarsi anche su un profilo aperto.
    ExtrusionObject extracted;
    extracted.feature = BodyFeature::ExtractedCurve;
    extracted.curve = std::make_shared<BSplineCurve<3>>(1, std::vector<double>{0, 0, 1, 2, 2},
        std::vector<Vec3>{{0, 0, 0}, {8, 0, 0}, {8, 10, 0}});
    extracted.curves = {extracted.curve};
    tessellateGeometry(extracted, 0, extracted.display);
    SketchObject openSketch;
    openSketch.customFrame = true;
    openSketch.frame.origin[2] = 10;
    openSketch.segments = {{{0, 0}, {8, 0}}, {{8, 0}, {8, 10}}};
    view.sketches_ = {openSketch};
    view.extrusions_ = {extracted};
    view.setViewNormal(0);
    view.fitAll();
    ExtrusionObject mixed;
    mixed.feature = BodyFeature::Loft;
    mixed.loftSections.resize(2);
    mixed.loftSections[0].kind = 9;
    mixed.loftSections[0].index = 0;
    mixed.loftSections[1].kind = 7;
    mixed.loftSections[1].index = 0;
    mixed.loftCorrespondences = {{false, {0, .2, 1}}, {false, {0, .2, 1}}};
    LoftCorrespondenceEditor mixedEditor(&view, 1, nullptr);
    mixedEditor.initialize({11, 22}, mixed.loftCorrespondences);
    mixedEditor.synchronize(mixed, {11, 22});
    const auto mixedSections = resolveLoftSections(mixed, 1, view.sketches(), view.extrusions());
    const double extractedCorner = loftSectionFraction(mixedSections[0], {8, 0, 0});
    const auto fromMixed = view.loftControlScreen({3.6f, 0, 0});
    const auto toCorner = view.loftControlScreen({8, 0, 0}) - QPointF(5, 0);
    QMouseEvent mixedPress(QEvent::MouseButtonPress, fromMixed, fromMixed, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent mixedMove(QEvent::MouseMove, toCorner, toCorner, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent mixedRelease(QEvent::MouseButtonRelease, toCorner, toCorner, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&view, &mixedPress);
    QApplication::sendEvent(&view, &mixedMove);
    QApplication::sendEvent(&view, &mixedRelease);
    mixedEditor.copyTo(mixed, {11, 22});
    check(std::abs(mixed.loftCorrespondences[0].positions[1] - extractedCorner) < 1e-8,
          "snap allo spigolo interno di una sezione estratta aperta");
    mixedEditor.stop();

    // S1 C1 al 100% su una curva estratta aperta e invertita. La prima
    // colonna può scorrere fino al vertice, ma non oltre il punto interno.
    auto limited = mixed;
    limited.loftCorrespondences = {{true, {1, .2, 0}}, {true, {1, .2, 0}}};
    LoftCorrespondenceEditor limits(&view, 1, nullptr);
    limits.initialize({11,22}, limited.loftCorrespondences);
    limits.synchronize(limited, {11,22});
    auto *percent = limits.findChild<QDoubleSpinBox *>("loftCorrespondencePosition");
    auto *removeLimit = limits.findChild<QPushButton *>("loftCorrespondenceRemove");
    auto *column = limits.findChild<QComboBox *>("loftCorrespondenceConnector");
    check(percent && percent->isEnabled() && percent->value() == 100 && removeLimit && !removeLimit->isEnabled(),
          "S1 C1 mobile e non eliminabile sul profilo invertito");
    const auto startLimit = view.loftControlScreen({8, 10, 0});
    const auto dragLimit = [&] {
        QMouseEvent down(QEvent::MouseButtonPress, startLimit, startLimit, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent move(QEvent::MouseMove, toCorner, toCorner, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&view, &down);
        QApplication::sendEvent(&view, &move);
    };
    dragLimit();
    check(std::abs(percent->value() - 100 * extractedCorner) < 1e-5, "trascinamento S1 C1 con snap");
    QKeyEvent cancelLimit(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&view, &cancelLimit);
    check(percent->value() == 100, "Esc ripristina S1 C1");
    dragLimit();
    QMouseEvent finishLimit(QEvent::MouseButtonRelease, toCorner, toCorner, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&view, &finishLimit);
    percent->setValue(10.);
    limits.copyTo(limited, {11,22});
    check(std::abs(limited.loftCorrespondences[0].positions[0] - extractedCorner) < 1e-8,
          "il limite non scavalca il collegamento successivo");
    percent->setValue(90.);
    column->setCurrentIndex(2);
    check(percent->isEnabled() && !removeLimit->isEnabled(), "anche l'ultimo limite è mobile");
    percent->setValue(5.);
    limits.copyTo(limited, {11,22});
    check(limited.loftCorrespondences[0].positions == QVector<double>({.9, .2, .05}),
          "percentuali riferite al profilo intero");
    limits.stop();

    // La sezione estratta a z=0 interseca un segmento e lo spigolo verticale
    // del solido. Il segmento a z=10 è sovrapposto solo nella vista XY.
    SketchObject crossing;
    crossing.segments = {{{2, -1}, {2, 1}}};
    view.sketches_.append(crossing);
    crossing.customFrame = true;
    crossing.frame.origin[2] = 10;
    crossing.segments = {{{4, -1}, {4, 1}}};
    view.sketches_.append(crossing);
    ExtrusionObject block;
    block.forgeBody = std::make_shared<const Body>(makeBox(Frame3({5, 0, -1}, {0, 0, 1}, {1, 0, 0}), 2, 1, 2));
    view.extrusions_.append(block);
    view.historyPosition_ = -1;
    view.storyPosition_ = -1;
    LoftCorrespondenceEditor contacts(&view, 2, nullptr);
    contacts.initialize({11,22}, mixed.loftCorrespondences);
    contacts.synchronize(mixed, {11,22});
    const auto dragTo = [&](float x) {
        const auto start = loftSectionPoint(mixedSections[0], mixed.loftCorrespondences[0].positions[1]);
        const QPointF a = view.loftControlScreen({float(start.x()), float(start.y()), float(start.z())});
        const QPointF b = view.loftControlScreen({x, 0, 0}) + QPointF(4, 0);
        QMouseEvent down(QEvent::MouseButtonPress, a, a, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent move(QEvent::MouseMove, b, b, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent up(QEvent::MouseButtonRelease, b, b, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&view, &down);
        QApplication::sendEvent(&view, &move);
        QApplication::sendEvent(&view, &up);
        contacts.copyTo(mixed, {11,22});
        return loftSectionPoint(mixedSections[0], mixed.loftCorrespondences[0].positions[1]).x();
    };
    check(std::abs(dragTo(2) - 2.) < 1e-8, "snap al segmento di un altro schizzo");
    check(std::abs(dragTo(5) - 5.) < 1e-8, "snap allo spigolo del corpo");
    check(std::abs(dragTo(4) - 4.) > 1e-5, "nessuno snap a una falsa intersezione in proiezione");
    view.extrusions_[1].visible = false;
    check(std::abs(dragTo(5) - 5.) > 1e-5, "nessuno snap al corpo nascosto");
    view.sketches_[1].visible = false;
    check(std::abs(dragTo(2) - 2.) > 1e-5, "nessuno snap allo schizzo nascosto");
    contacts.stop();
    std::cout<<"PASS corrispondenze: kernel, UI, riordino, codec, Undo/Redo, drag, annulla"<<std::endl;
    (void)original;
}

static void waitForPreviewFrame(CadViewport &view) {
    QElapsedTimer timeout;
    timeout.start();
    while (!view.isValid() && timeout.elapsed() < 5000) {
        QApplication::processEvents();
        QThread::msleep(2);
    }
    require(view.isValid(), "contesto grafico per l'anteprima riaperta");
}

static void reopenedPreviewGrid(bool gl) {
    using namespace ForgeCad;
    const auto settle = [](CadViewport &view) {
        QElapsedTimer timeout;
        timeout.start();
        while ((view.previewRunning_ || view.previewPending()) && timeout.elapsed() < 15000)
            QApplication::processEvents();
        require(view.preview_.valid && !view.previewRunning_, qPrintable(view.preview_.error));
    };
    QTemporaryDir directory;
    require(directory.isValid(), "cartella per riaprire le anteprime U/V");
    for (const BodyFeature type : {BodyFeature::Extrusion, BodyFeature::Revolution, BodyFeature::Loft, BodyFeature::Sweep}) {
        SketchObject profile;
        profile.segments = {{{2,0},{4,0}},{{4,0},{4,2}},{{4,2},{2,2}},{{2,2},{2,0}}};
        if (type == BodyFeature::Revolution) profile.plane = 1;
        DocumentState state;
        state.sketches = {profile};
        ExtrusionObject definition;
        definition.feature = type;
        definition.sketchIndex = 0;
        definition.distance = 5.;
        definition.revolveAxis = -2;
        definition.revolveAngle = 90.;
        if (type == BodyFeature::Sweep) {
            SketchObject path;
            path.plane = 1;
            path.segments = {{{0,0},{0,6}}};
            state.sketches.append(path);
            definition.pathSketch = 1;
        }
        if (type == BodyFeature::Loft) {
            auto upper = profile;
            upper.customFrame = true;
            upper.frame.origin[2] = 8.;
            upper.frame.normal[2] = 1.;
            upper.frame.xAxis[0] = 1.;
            state.sketches.append(upper);
            definition.loftSketches = {0, 1};
        }
        const auto generated = [&] {
            CadViewport source;
            source.tessellationQuality_ = 1;
            source.loadDocument(state);
            source.requestPreview(definition);
            settle(source);
            require(source.previewRenderStyle().transparent, "anteprima trasparente in creazione");
            const auto expected = source.preview_.display.constructionCurves;
            require(!expected.isEmpty(), "griglia U/V disponibile in creazione");
            require((type == BodyFeature::Extrusion ? source.createExtrusion(definition, "Estrusione")
                                                    : source.createBody(definition)).isEmpty(), "conferma della funzione con griglia");
            return std::pair{source.currentDocument(), expected};
        }();
        const auto &[saved, expected] = generated;

        for (const bool withCache : {false, true}) {
            const QString path = directory.filePath(QStringLiteral("%1-%2.prt").arg(int(type)).arg(withCache));
            DocumentState restored;
            require(saveDocumentFile(path, saved, withCache).isEmpty()
                    && loadDocumentFile(path, restored).isEmpty(), "riapertura PRT con o senza cache");
            CadViewport view;
            view.tessellationQuality_ = 1;
            view.loadDocument(restored);
            view.ensureBodyDisplay(0);
            const auto existing = view.extrusions_.at(0);
            require(existing.forgeBody && !existing.display.vertices.isEmpty()
                    && existing.display.constructionCurves.isEmpty(), "scena riaperta con mesh e B-rep");
            view.requestPreview(existing, 0);
            settle(view);
            require(view.preview_.sceneResult && view.preview_.geometry == existing.forgeBody
                    && view.preview_.display.vertices.storageKey() == existing.display.vertices.storageKey(),
                    "Modifica conserva il B-rep e la mesh della funzione");
            const auto grid = view.preview_.display.constructionCurves;
            require(grid == expected, qPrintable(QStringLiteral("griglia U/V di %1 dopo la riapertura").arg(int(type))));

            using Frame = Gui::ViewportFrame;
            const auto frame = view.buildViewportFrame();
            require(view.previewRenderStyle().transparent && !frame.geometry[size_t(Frame::Pass::PreviewFaces)].empty(),
                    "la modifica emette le facce nel passaggio trasparente");
            const auto &edges = frame.geometry[size_t(Frame::Pass::PreviewEdges)];
            require(std::any_of(edges.begin(), edges.end(), [&](const auto &item) {
                return item.key.source == Frame::GeometryKey::Source::Polylines
                    && item.key.data[0] == grid.constData();
            }), "la scena del viewport emette la griglia U/V sulla funzione riaperta");

            if (gl && withCache) {
                view.setRendererCallback([](const QString &renderer) {
                    std::cout << "UV " << renderer.toStdString() << std::endl;
                });
                view.resize(900, 650);
                view.setViewPreset(4);
                view.fitAll();
                view.show();
                QApplication::processEvents();
                waitForPreviewFrame(view);
                const auto full = view.grabFramebuffer();
                view.preview_.display.constructionCurves.clear();
                const auto bare = view.grabFramebuffer();
                view.preview_.display.constructionCurves = grid;
                require(!full.isNull() && !bare.isNull() && full != bare, "il framebuffer contiene la griglia U/V riaperta");
                view.hide();
            }

            view.clearPreview();
            view.requestPreview(existing, 0);
            require(view.preview_.valid && !view.previewRunning_
                    && view.preview_.display.constructionCurves.constData() == grid.constData(),
                    "la seconda apertura riusa le U/V senza un nuovo worker");
            require(view.extrusions_.at(0).display.constructionCurves.isEmpty(), "la griglia resta nell'anteprima");

            if (!withCache) {
                view.tessellationQuality_ = 2;
                view.requestPreview(existing, 0);
                settle(view);
                require(view.preview_.geometry == existing.forgeBody && view.preview_.display.quality == 2
                        && !view.preview_.display.constructionCurves.isEmpty()
                        && view.preview_.display.constructionCurves != grid, "la qualità invalida la griglia riusata");
            }
        }
    }
}

// Riapertura: riuso della geometria e della presentazione della feature.
static void editPreviewReuse(const QString &path = {}, bool gl = false) {
    if (path.isEmpty()) reopenedPreviewGrid(gl);
    using namespace ForgeCad;
    const auto settle = [&](CadViewport &view) {
        QElapsedTimer timeout; timeout.start();
        while ((view.previewRunning_ || view.previewPending()) && timeout.elapsed() < 15000)
            QApplication::processEvents();
        require(view.preview_.valid && !view.previewRunning_, qPrintable("anteprima: " + view.preview_.error));
    };
    const auto exercise = [&](CadViewport &view) {
        const auto before = view.documentState();
        int started = 0;
        view.setWorkCallback([&](bool active, const QString &, bool) { if (active) ++started; });
        for (int i = 0; i < view.extrusions_.size(); ++i) {
            const auto existing = view.extrusions_.at(i);
            if (existing.suppressed || !existing.error.isEmpty() || !hasGeometry(existing)) continue;
            require(view.unchangedFeature(existing, i), "ogni tipo di funzione riconosce il risultato esistente");
            if (isDatumBody(existing)) {
                SketchFrame frame;
                QString error;
                require(view.previewDatum(existing.datum, i, frame, &error) && error.isEmpty(), "piano esistente riusato");
                for (int k = 0; k < 3; ++k)
                    require(frame.origin[k] == existing.datumFrame.origin[k] && frame.normal[k] == existing.datumFrame.normal[k],
                            "piano invariato conserva esattamente il suo riferimento");
                continue;
            }
            auto definition = existing;
            if (definition.feature == BodyFeature::Pattern && definition.patternComponent == 0)
                definition.patternComponent = -1;
            const bool local = Gui::FeaturePreviewBuilder::localFeaturePreview(existing);
            const bool grid = Gui::FeaturePreviewBuilder::fullPreviewGrid(existing);
            BodyDisplay cachedPatch;
            for (int repeat = 0; repeat < 3; ++repeat) {
                view.clearPreview();
                const int beforeRequest = started;
                view.requestPreview(definition, i);
                if ((local || grid) && repeat == 0) settle(view);
                require(view.preview_.valid && !view.previewRunning_
                        && (!view.previewTimer_ || !view.previewTimer_->isActive()),
                        qPrintable("anteprima pronta: " + existing.name));
                require(view.preview_.geometry == existing.forgeBody, "identita' del B-rep conservata");
                if (local && !view.preview_.sceneResult) {
                    require(!view.preview_.display.vertices.isEmpty(), "patch locale disponibile");
                    if (path.isEmpty()) require(!view.preview_.display.constructionCurves.isEmpty(), "griglia U/V della patch");
                    if (existing.feature == BodyFeature::Blend)
                        require(view.isBodyVisibleInScene(existing.firstBody), "la patch conserva il corpo d'ingresso");
                    if (repeat == 0) cachedPatch = view.preview_.display;
                    else require(view.preview_.display.vertices.storageKey() == cachedPatch.vertices.storageKey()
                                 && view.preview_.display.constructionCurves.constData() == cachedPatch.constructionCurves.constData(),
                                 "riapertura riusa patch e isoparametriche");
                } else {
                    require(view.preview_.sceneResult, "risultato completo per la presentazione della feature");
                    for (int operand : bodyOperands(existing))
                        if (operand >= 0 && operand < i && existing.modelBodyId
                            && view.extrusions_.at(operand).modelBodyId == existing.modelBodyId)
                            require(!view.isBodyVisibleInScene(operand), "risultato completo non sovrappone gli stadi dello stesso corpo");
                    require(view.preview_.display.vertices.storageKey() == existing.display.vertices.storageKey()
                            && view.preview_.display.edges.constData() == existing.display.edges.constData(),
                            "buffer di scena condivisi senza ritassellazione");
                }
                const int expectedJobs = (local || grid) && repeat == 0 ? 1 : 0;
                require(started - beforeRequest <= expectedJobs, "un solo job di visualizzazione alla prima apertura locale");
                if (definition.feature == BodyFeature::Pattern && definition.patternComponent < 0 && existing.patternComponent == 0) {
                    int expected = 0;
                    for (int k = i + 1; k < view.extrusions_.size(); ++k) {
                        const auto &part = view.extrusions_.at(k);
                        if (part.feature == BodyFeature::Pattern && part.patternComponent > 0 && part.firstBody == i && !part.suppressed) {
                            require(expected < view.preview_.additionalDisplays.size(), "ogni istanza presente nell'anteprima");
                            require(view.preview_.additionalDisplays.at(expected).vertices.storageKey() == part.display.vertices.storageKey(),
                                    "istanza disegnata dal buffer esistente");
                            ++expected;
                        }
                    }
                    require(expected == view.preview_.additionalDisplays.size(), "nessuna istanza duplicata o perduta");
                }
                // Anche una chiamata gia' accodata deve lasciare pronta la scena.
                const int afterRequest = started;
                view.startPreviewJob();
                require(!view.previewRunning_ && started == afterRequest, "nessun lavoro avviato per un risultato pronto");
            }
            std::cout << "REUSE " << i << " " << existing.name.toStdString() << " parts="
                      << view.preview_.additionalDisplays.size() + 1 << '\n';
        }
        view.clearPreview(); view.setWorkCallback({});
        for (int i = 0; i < view.extrusions_.size(); ++i)
            require(view.extrusions_.at(i).forgeBody == before.extrusions.at(i).forgeBody
                    && view.extrusions_.at(i).curve == before.extrusions.at(i).curve,
                    "riaperture e annullamento non cambiano il documento");
    };
    DocumentState document;
    if (!path.isEmpty()) {
        require(loadDocumentFile(path, document).isEmpty(), "lettura copia documento reale");
    } else {
        for (const bool automatic : {true, false}) {
            SketchObject sheetSketch;
            sheetSketch.segments = {{{0., -2.}, {0., -1.}}};
            sheetSketch.constructionSegments = {0};
            CurveObject spline;
            spline.tool = DrawingTool::Spline;
            spline.controlPoints = {{0., 0.}, {2., 1.}, {3., 3.}, {4., 5.}};
            sheetSketch.curves = {spline};
            ExtrusionObject base;
            base.feature = BodyFeature::Primitive;
            base.primitive.size[0] = base.primitive.size[1] = base.primitive.size[2] = 8.;
            DocumentState fixture;
            fixture.sketches = {sheetSketch};
            fixture.extrusions = {base};
            CadViewport sheetView;
            sheetView.loadDocument(fixture);
            ExtrusionObject revolution;
            revolution.feature = BodyFeature::Revolution;
            revolution.sketchIndex = 0;
            revolution.revolveAxis = 0;
            revolution.revolveAngle = 360.;
            revolution.mergeOperation = automatic ? 1 : 2;
            revolution.mergeAuto = automatic;
            if (!automatic) revolution.mergeBodies = {0};
            sheetView.requestPreview(sheetView.withMergeCandidates(revolution, 1));
            settle(sheetView);
            require(sheetView.preview_.geometry && sheetView.preview_.geometry->isSheet()
                        && sheetView.preview_.geometry->vertices().size() == 1
                        && !sheetView.preview_.display.vertices.isEmpty()
                        && !sheetView.preview_.display.constructionCurves.isEmpty(),
                    "rivoluzione di spline aperta con un vertice: mesh completa e griglia U/V");
            require(sheetView.preview_.replaced.isEmpty() && sheetView.isBodyVisibleInScene(0),
                    "l'anteprima della lamina conserva il solido");
            require(sheetView.createBody(revolution).isEmpty(), "conferma della rivoluzione aperta");
            const auto &created = sheetView.extrusions_.last();
            require(created.forgeBody && created.forgeBody->isSheet()
                        && created.mergeOperation == 0 && created.mergeBodies.isEmpty()
                        && sheetView.isBodyVisibleInScene(0),
                    "la rivoluzione aperta resta un corpo autonomo");
        }
        SketchObject sketch; sketch.name = "Profilo";
        sketch.segments = {{{2,0},{4,0}},{{4,0},{4,2}},{{4,2},{2,2}},{{2,2},{2,0}}};
        document.sketches = {sketch}; auto xz = sketch; xz.plane = 1; document.sketches.append(xz);
        ExtrusionObject box; box.feature = BodyFeature::Primitive; box.name = "Base";
        box.primitive.size[0] = box.primitive.size[1] = box.primitive.size[2] = 10;
        ExtrusionObject blend; blend.feature = BodyFeature::Blend; blend.name = "Raccordo"; blend.firstBody = 0;
        blend.blendEdges = {{5,0,10}}; blend.blendSize = .5;
        ExtrusionObject extrusion; extrusion.name = "Estrusione"; extrusion.sketchIndex = 0; extrusion.distance = 5;
        ExtrusionObject revolution; revolution.name = "Rivoluzione"; revolution.feature = BodyFeature::Revolution;
        revolution.sketchIndex = 1; revolution.revolveAxis = -2; revolution.revolveAngle = 90;
        ExtrusionObject scale; scale.name = "Scala"; scale.feature = BodyFeature::Scale; scale.firstBody = 2; scale.scaleFactor = 1.1;
        ExtrusionObject planar; planar.name = "Superficie"; planar.feature = BodyFeature::PlanarSurface; planar.sketchIndex = 0;
        ExtrusionObject curve; curve.name = "Curva 3D"; curve.feature = BodyFeature::SpatialSketch;
        SpatialCurve3D line; line.id = 1; line.points = {{0,0,0},{10,0,3}}; curve.spatialSketch.entities = {line}; curve.spatialSketch.nextId = 2;
        ExtrusionObject datum; datum.name = "Piano"; datum.feature = BodyFeature::DatumPlane; datum.datum.refs = {{1,0,{},{}}}; datum.datum.distance = 3;
        document.extrusions = {box,blend,extrusion,revolution,scale,planar,curve,datum};
    }
    CadViewport view; view.tessellationQuality_ = 1; view.loadDocument(document);
    for (int i = 0; i < view.extrusions_.size(); ++i) {
        require(view.extrusions_.at(i).error.isEmpty(), qPrintable(view.extrusions_.at(i).name + ": " + view.extrusions_.at(i).error));
        if (!isDatumBody(view.extrusions_.at(i))) view.ensureBodyDisplay(i);
    }
    exercise(view);
    if(gl) {
        int blend=-1;
        for(int i=0;i<view.extrusions_.size();++i)if(view.extrusions_.at(i).feature==BodyFeature::Blend){blend=i;break;}
        if(blend>=0) {
            view.clearFeatureHighlights();const auto feature=view.extrusions_.at(blend);
            view.ensureBodyDisplay(feature.firstBody);view.requestPreview(feature,blend);
            settle(view);
            require(!view.preview_.sceneResult && view.isBodyVisibleInScene(feature.firstBody),"base originale sotto la patch del raccordo");
            view.resize(1200,900);view.setViewPreset(4);view.fitAll();view.show();QApplication::processEvents();
            waitForPreviewFrame(view);
            const auto clean=view.grabFramebuffer();const auto curves=view.preview_.display.constructionCurves;
            view.preview_.display.constructionCurves.clear();const auto plain=view.grabFramebuffer();view.preview_.display.constructionCurves=curves;
            require(!clean.isNull() && clean!=plain,"le isoparametriche riusate sono disegnate");
            const QString qa=qEnvironmentVariable("FORGECAD_EDIT_PREVIEW_QA");
            if(!qa.isEmpty()){QDir().mkpath(qa);require(clean.save(qa+"/raccordo-riaperto.png"),"cattura raccordo senza sovrapposizione");}
            view.hide();view.clearPreview();
        }
    }
    {
        PdfWindow owner;
        if(gl){owner.resize(1400,950);owner.show();QApplication::processEvents();}
        CadViewport *scene = nullptr;
        for (auto *widget : owner.findChildren<QWidget *>())
            if (auto *candidate = dynamic_cast<CadViewport *>(widget)) { scene = candidate; break; }
        require(scene && scene->editBodyCallback_, "percorso reale Modifica della finestra");
        scene->loadDocument(document);
        for (int i = 0; i < scene->extrusions_.size(); ++i)
            if (!isDatumBody(scene->extrusions_.at(i))) scene->ensureBodyDisplay(i);
        int started = 0;
        scene->setWorkCallback([&](bool active, const QString &, bool) { if (active) ++started; });
        const auto snapshot = scene->documentState();
        for (int i = 0; i < scene->extrusions_.size(); ++i) {
            const auto existing = scene->extrusions_.at(i);
            if (existing.patternComponent > 0 || existing.feature == BodyFeature::Imported) continue;
            const bool local = Gui::FeaturePreviewBuilder::localFeaturePreview(existing);
            if (local || Gui::FeaturePreviewBuilder::fullPreviewGrid(existing)) {
                scene->requestPreview(existing, i);
                settle(*scene);
                scene->clearPreview();
            }
            const int beforeEdit = started;
            bool inspected = false;
            std::exception_ptr failure;
            QTimer watchdog; watchdog.setSingleShot(true); watchdog.setInterval(10000);
            const auto close = [&] { for (auto *panel : owner.findChildren<QDialog *>()) panel->reject(); };
            QObject::connect(&watchdog, &QTimer::timeout, &owner, close); watchdog.start();
            QTimer::singleShot(30, &owner, [&] {
                try {
                    require(started == beforeEdit && !scene->previewRunning_, qPrintable("nessun worker aprendo " + existing.name));
                    if (isDatumBody(existing)) require(scene->datumPreviewValid_, "piano pronto alla riapertura");
                    else {
                        require(scene->preview_.valid && (local || scene->preview_.sceneResult),
                                qPrintable("risultato pronto nel pannello " + existing.name));
                        require(scene->preview_.geometry == existing.forgeBody, "pannello conserva il risultato originale");
                        if(existing.feature==BodyFeature::Blend) {
                            require(scene->edgePicking_ && scene->edgePickEligible(existing.firstBody),"base disponibile per scegliere i bordi nel pannello reale");
                            if(gl) {
                                const auto clean=scene->grabFramebuffer();
                                require(!clean.isNull() && scene->isBodyVisibleInScene(existing.firstBody)
                                        && !scene->preview_.display.constructionCurves.isEmpty(),
                                        "il pannello del raccordo mostra base e isoparametriche");
                                const QString qa=qEnvironmentVariable("FORGECAD_EDIT_PREVIEW_QA");
                                if(!qa.isEmpty()){QDir().mkpath(qa);require(clean.save(qa+"/pannello-raccordo.png"),"cattura pannello reale raccordo");}
                            }
                        }
                    }
                    inspected = true;
                } catch (...) { failure = std::current_exception(); }
                close();
            });
            scene->editBodyCallback_(i);
            if (failure) std::rethrow_exception(failure);
            require(inspected, "editor verificato prima della chiusura");
            std::cout << "PANEL " << existing.name.toStdString() << " no_worker\n";
        }
        scene->setWorkCallback({});
        for (int i = 0; i < scene->extrusions_.size(); ++i)
            require(scene->extrusions_.at(i).forgeBody == snapshot.extrusions.at(i).forgeBody
                    && scene->extrusions_.at(i).curve == snapshot.extrusions.at(i).curve, "Annulla lascia il documento identico");
    }
    if (path.isEmpty()) {
        const auto rectangle = [](double x0, double y0, double x1, double y1) {
            SketchObject sketch;
            sketch.plane = 1;
            sketch.segments = {{{0,-2},{0,-1}},{{x0,y0},{x1,y0}},{{x1,y0},{x1,y1}},
                               {{x1,y1},{x0,y1}},{{x0,y1},{x0,y0}}};
            sketch.constructionSegments = {0};
            return sketch;
        };
        for (const int operation : {1, 2}) {
            DocumentState merged;
            merged.sketches = {rectangle(1,0,4,4), operation == 1 ? rectangle(3,1,5,3) : rectangle(0,0,2,1)};
            ExtrusionObject base;
            base.feature = BodyFeature::Revolution;
            base.sketchIndex = 0;
            base.revolveAxis = 0;
            base.revolveAngle = 360;
            auto tool = base;
            tool.sketchIndex = 1;
            tool.mergeOperation = operation;
            tool.mergeAuto = false;
            tool.mergeBodies = {0};
            merged.extrusions = {base, tool};
            CadViewport combined;
            combined.loadDocument(merged);
            const auto result = combined.extrusions().last();
            require(result.forgeBody && result.error.isEmpty(), "risultato della rivoluzione combinata");
            combined.requestPreview(result, 1);
            settle(combined);
            require(combined.preview_.geometry == result.forgeBody && !combined.preview_.sceneResult
                    && !combined.preview_.display.vertices.isEmpty(), "riuso della patch di unione o sottrazione");
            require(combined.preview_.retainedDisplay.vertices.isEmpty() == (operation == 1),
                    "la sottrazione conserva la mesh del risultato rifilato");
            auto patch = combined.preview_.display;
            combined.clearPreview();
            combined.requestPreview(result, 1);
            require(combined.preview_.valid && !combined.previewRunning_
                    && combined.preview_.display.vertices.storageKey() == patch.vertices.storageKey(),
                    "riapertura della rivoluzione riusa la patch senza worker");
        }
        for (const int operation : {1, 2}) {
            CadViewport combined;
            SketchObject profile, path;
            CurveObject circle;
            circle.tool = DrawingTool::Circle;
            circle.controlPoints = {QPointF(0,0), QPointF(.5,0)};
            recalculateCurve(circle, 1);
            profile.curves.append(circle);
            path.plane = 1;
            path.segments = {{{0,0},{0,3}}};
            combined.sketches_ = {profile, path};
            PrimitiveParameters box;
            box.size[0] = 4;
            box.size[1] = 3;
            box.size[2] = 1;
            box.origin[0] = -2;
            box.origin[1] = -1.5;
            box.origin[2] = .7;
            require(combined.createPrimitive(box, "Base").isEmpty(), "base della sweep combinata");
            ExtrusionObject tool;
            tool.feature = BodyFeature::Sweep;
            tool.sketchIndex = 0;
            tool.pathSketch = 1;
            tool.mergeOperation = operation;
            tool.mergeAuto = false;
            tool.mergeBodies = {0};
            combined.requestPreview(tool);
            settle(combined);
            const auto grid = combined.preview_.display.constructionCurves;
            require(combined.previewRenderStyle().transparent && !grid.isEmpty(), "sweep combinata con griglia in creazione");
            require(combined.createBody(tool).isEmpty(), "conferma della sweep combinata");
            // Una nuova B-Rep evita di misurare soltanto la cache della creazione.
            QTemporaryDir directory;
            const auto file = directory.filePath("sweep.prt");
            DocumentState restored;
            require(saveDocumentFile(file, combined.currentDocument(), true).isEmpty()
                    && loadDocumentFile(file, restored).isEmpty(), "riapertura sweep combinata");
            CadViewport edited;
            edited.loadDocument(restored);
            require(edited.prepareStoryboardEdit(false, 1) == 1, "recupero della base come nel pannello Modifica");
            edited.ensureBodyDisplay(1);
            const auto result = edited.extrusions_.at(1);
            edited.requestPreview(result, 1);
            settle(edited);
            const auto &preview = edited.preview_;
            require(preview.geometry == result.forgeBody && !preview.sceneResult && edited.previewRenderStyle().transparent
                    && preview.display.constructionCurves == grid, "patch trasparente e stesse U/V in modifica");
            require(preview.retainedDisplay.vertices.isEmpty() == (operation == 1),
                    "solo la sottrazione mostra le facce conservate del risultato");
            if (operation == 2)
                require(preview.display.vertices.size() + preview.retainedDisplay.vertices.size() == result.display.vertices.size(),
                        "il taglio ripartisce tutti i triangoli della scena");
            auto patch = preview.display;
            edited.clearPreview();
            edited.requestPreview(result, 1);
            require(edited.preview_.valid && !edited.previewRunning_
                    && edited.preview_.display.vertices.storageKey() == patch.vertices.storageKey(),
                    "riapertura immediata della patch sweep");
        }
        // Corpo nuovo e funzione additiva, compresi risultati multipli/esclusioni.
        for (bool featureOnly : {false,true}) {
            auto state = document; state.extrusions.resize(3);
            if (featureOnly) { state.extrusions[2].mergeOperation = 1; state.extrusions[2].mergeBodies = {0}; }
            view.loadDocument(state);
            ExtrusionObject pattern; pattern.feature = BodyFeature::Pattern; pattern.name = "Ripetizione"; pattern.firstBody = 2;
            pattern.pattern.refs = {{2,0,{},{}}}; pattern.pattern.count = 4; pattern.pattern.spacing = 20.123456789012345;
            pattern.pattern.featureOnly = featureOnly; pattern.pattern.excluded = {2};
            require(view.createBody(pattern).isEmpty(), "ripetizione di prova");
            for (int i = 0; i < view.extrusions_.size(); ++i) view.ensureBodyDisplay(i);
            exercise(view);
        }
    }
    // Cambio reale: parte il worker; tornando ai valori originali si usa
    // subito la scena e il risultato superato non puo' rimpiazzarla.
    int target = -1;
    for (int i = 0; i < view.extrusions_.size(); ++i)
        if (view.extrusions_.at(i).feature == BodyFeature::Extrusion) { target = i; break; }
    if (target >= 0 && view.extrusions_.at(target).extent == 0) {
        const auto original = view.extrusions_.at(target);
        view.requestPreview(original, target);
        settle(view);
        auto changed = original; changed.distance += 1;
        view.requestPreview(changed, target); require(view.previewPending(), "modifica effettiva richiede una nuova anteprima");
        view.startPreviewJob(); require(view.previewRunning_, "worker avviato solo dopo modifica");
        view.requestPreview(original, target);
        require(view.preview_.valid && view.preview_.geometry == original.forgeBody, "ritorno immediato al risultato originale");
        settle(view); require(view.preview_.geometry == original.forgeBody, "worker superato non sostituisce la scena riusata");
    }
    view.clearPreview();
    // Il pannello reale della ripetizione deve raggiungere lo stesso percorso.
    int patternIndex = -1;
    for (int i = 0; i < view.extrusions_.size(); ++i)
        if (view.extrusions_.at(i).feature == BodyFeature::Pattern && view.extrusions_.at(i).patternComponent <= 0) { patternIndex = i; break; }
    if (patternIndex >= 0) {
        QMainWindow owner; owner.resize(1200,900); view.resize(1100,800);
        if (gl) { view.show(); QApplication::processEvents(); view.setViewPreset(4); view.fitAll(); }
        int started = 0; bool inspected = false; std::exception_ptr failure;
        view.setWorkCallback([&](bool active, const QString &, bool) { if (active) ++started; });
        QTimer watchdog; watchdog.setSingleShot(true); watchdog.setInterval(10000);
        QObject::connect(&watchdog, &QTimer::timeout, &owner, [&] { for (auto *panel : owner.findChildren<QDialog *>()) panel->reject(); }); watchdog.start();
        QTimer::singleShot(0, &owner, [&] {
            auto panels = owner.findChildren<QDialog *>();
            try {
                require(!panels.isEmpty(), "pannello modifica aperto");
                require(view.preview_.valid && view.preview_.sceneResult && started == 0 && !view.previewRunning_, "pannello riusa la scena all'apertura");
                if (gl) {
                    const auto all = view.grabFramebuffer();
                    const auto parts = view.preview_.additionalDisplays; view.preview_.additionalDisplays.clear();
                    const auto first = view.grabFramebuffer(); view.preview_.additionalDisplays = parts;
                    require(!all.isNull() && (parts.isEmpty() || all != first), "le istanze esistenti sono visibili nel framebuffer");
                    const auto qa = qEnvironmentVariable("FORGECAD_EDIT_PREVIEW_QA");
                    if (!qa.isEmpty()) { QDir().mkpath(qa); require(all.save(qa + "/ripetizione-riaperta.png"), "cattura anteprima riusata"); }
                }
                inspected = true;
            } catch (...) { failure = std::current_exception(); }
            for (auto *panel : panels) panel->reject();
        });
        const auto existing = view.extrusions_.at(patternIndex);
        patternDialog(&owner, &view, "Modifica ripetizione", patternIndex, existing, [](const ExtrusionObject &) { return QString(); });
        view.setWorkCallback({});
        if (failure) std::rethrow_exception(failure);
        require(inspected && view.preview_.key.isEmpty(), "annullamento pulisce soltanto l'anteprima");
    }
    std::cout << "PASS riuso immediato anteprime in modifica\n";
}

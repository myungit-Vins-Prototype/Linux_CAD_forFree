// Incluso nel friend ViewportInteractionTest.
static void filletSelectionReviewRegressions(bool openGl) {
    using namespace ForgeCad;
    {
        using namespace ForgeCad::Kernel;
        const auto frame = [](double x, double y, double z) {
            return Frame3({x, y, z}, {0, 0, 1}, {1, 0, 0});
        };
        // Quattro archi e quattro pareti rettilinee nella prima tasca.
        // La seconda ha la stessa profondità, ma anelli distinti.
        auto tool = makeBox(frame(3, 3, 3), 13, 12, 5);
        for (double x : {3., 16.}) for (double y : {3., 15.})
            tool = booleanOperation(tool, makeCylinder(frame(x, y, 2), 2., 8.), Kernel::BooleanOperation::Subtract);
        auto box = booleanOperation(makeBox(Frame3(), 30, 18, 6), tool, Kernel::BooleanOperation::Subtract);
        const auto part = std::make_shared<Body>(
            booleanOperation(box, makeBox(frame(19, 3, 3), 8, 12, 5), Kernel::BooleanOperation::Subtract));
        const Vec3 point{5, 15, 4.5};
        const auto seed = edgeReference(*part, nearestEdge(*part, point, 1e-7), point);
        const auto choices = filletEdgeSuggestions(part, {seed}, 0);
        require(choices.size() >= 2 && choices[0].selection.size() == 8 && choices[1].selection.size() == 12,
                "otto spigoli della tasca e dodici paralleli di pari lunghezza sul corpo");
        QSet<int> local;
        for (const auto &edge : choices[0].selection) {
            require(edge.x < 17 && edge.z == 4.5, "la selezione locale esclude la seconda tasca e gli orli");
            local.insert(edge.subshape);
        }
        require(local.size() == 8 && local.contains(seed.subshape), "spigoli distinti incluso quello scelto");
    }
    {
        using namespace ForgeCad::Kernel;
        // Due fori nella stessa estrusione. Lo sformo inclina gli spigoli
        // in direzioni diverse senza cambiare l'appartenenza ai contorni.
        ExtrusionProvenance history;
        const auto plate = std::make_shared<Body>(makePrism(Frame3(), {{0,0},{30,0},{30,18},{0,18}},
            {{{3,4},{11,4},{11,14},{3,14}}, {{18,4},{26,4},{26,14},{18,14}}}, 3., &history));
        QVector<EdgePoint> walls;
        for (const auto &origin : history.faces) {
            if (origin.role != ExtrusionFaceRole::Side || origin.loop == 0) continue;
            Vec3 center;
            for (auto fin : plate->loopFins(plate->face(origin.face).loops.front()))
                center += plate->vertex(plate->fin(fin).vertex).point * .25;
            walls.append(faceReference(*plate, origin.face, center));
        }
        QString error;
        const auto tapered = forgeDraft(plate, walls, {}, {0,0,1}, 5., &error);
        require(tapered && walls.size() == 8, "due fori passanti con fianchi inclinati");
        for (const ForgeBody &part : {ForgeBody(plate), tapered}) {
            QVector<EdgePoint> refs;
            QSet<int> expected;
            for (auto id : part->edges()) {
                const auto a = part->vertex(part->edgeStart(id)).point;
                const auto b = part->vertex(part->edgeEnd(id)).point;
                const auto mid = (a+b)*.5;
                if (std::abs(a.z()-b.z()) < 2. || mid.x() < 1. || mid.x() > 14.) continue;
                refs.append(edgeReference(*part, id, mid));
                expected.insert(id.index);
            }
            require(refs.size() == 4, "quattro spigoli trasversali del primo foro");
            for (int count : {1, 2, 4}) {
                int matches = 0;
                for (const auto &choice : filletEdgeSuggestions(part, refs.mid(0, count), count-1)) {
                    QSet<int> found;
                    for (const auto &ref : choice.selection) found.insert(ref.subshape);
                    if (found != expected) continue;
                    ++matches;
                    require(choice.caption.startsWith("Spigoli del foro") && choice.preview.size() == 4-count
                            && choice.selection.size() == 4, "solo gli spigoli mancanti della stessa apertura");
                }
                require(matches == (count == 4 ? 0 : 1), "nessun duplicato fra foro e paralleli");
            }
        }
    }
    const auto click = [](CadViewport &view, const QPoint &point) {
        QMouseEvent press(QEvent::MouseButtonPress, point, view.mapToGlobal(point), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent release(QEvent::MouseButtonRelease, point, view.mapToGlobal(point), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&view, &press); QApplication::sendEvent(&view, &release);
    };
    {
        PdfWindow window;
        window.resize(1000, 750);
        window.show();
        QApplication::processEvents();
        auto *view = window.findChild<CadViewport *>();
        require(view, "viewport di produzione per il menu dei bordi");
        view->setReferencePlanesVisible(false);
        view->setViewFrame(QVector3D(1, 0, 0), QVector3D(0, 0, 1));
        PrimitiveParameters box;
        box.size[0] = box.size[1] = 10;
        box.size[2] = 4;
        require(view->createPrimitive(box, QStringLiteral("Corpo")).isEmpty(), "corpo per il menu contestuale");
        view->camera_.autoFit_ = false;
        view->camera_.zoom_ = 14;
        view->camera_.panX_ = view->camera_.panY_ = -5;
        const QPoint at = view->projectWorldPoint(QVector3D(5, 5, 4)).toPoint();
        FaceHit face;
        require(view->pickBodyFace(0, at, face), "faccia superiore sotto il menu contestuale");
        for (bool chamfer : {false, true}) {
            require(!view->edgePicking_ && !view->edgePickPanelActive() && view->selectedFace_.body < 0,
                    "menu contestuale senza picker, pannello o faccia preselezionata");
            const QString title = chamfer ? QStringLiteral("Smusso") : QStringLiteral("Raccordo");
            bool enabled = false, panelOpened = false, bordersPicked = false, selectionEditable = false;
            QTimer::singleShot(0, view, [&] {
                auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                if (!menu) return;
                for (auto *action : menu->actions()) {
                    if (action->text() != title + QStringLiteral(" dei bordi della faccia...")) continue;
                    enabled = action->isEnabled();
                    if (!enabled) break;
                    QTimer::singleShot(0, view, [&] {
                        for (auto *panel : window.findChildren<QDialog *>()) {
                            if (!panel->isVisible()) continue;
                            auto *buttons = panel->findChild<QDialogButtonBox *>(QStringLiteral("functionCommitButtons"));
                            panelOpened = buttons && panel->windowTitle() == title;
                            const auto points = view->edgePickPoints();
                            bordersPicked = view->edgePickBody() == 0 && view->pickedEdges_.size() == 4
                                && points.size() == 1 && points.first().role == kEdgePointFaceBoundary
                                && points.first().subshape == face.face;
                            if (panelOpened && bordersPicked) {
                                for (float x : {1.f, 9.f}) {
                                    const QPoint point = view->projectWorldPoint(QVector3D(x, 5, 4)).toPoint();
                                    if (!view->rect().contains(point)
                                        || panel->rect().contains(panel->mapFromGlobal(view->mapToGlobal(point)))) continue;
                                    click(*view, point);
                                    const bool deselected = view->pickedEdges_.isEmpty();
                                    click(*view, point);
                                    selectionEditable = deselected && view->pickedEdges_.size() == 4;
                                    break;
                                }
                            }
                            if (chamfer && panelOpened && selectionEditable)
                                buttons->button(QDialogButtonBox::Ok)->click();
                            if (panel->isVisible()) panel->reject();
                            if (panelOpened) break;
                        }
                    });
                    menu->setActiveAction(action);
                    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
                    QApplication::sendEvent(menu, &enter);
                    return;
                }
                menu->close();
            });
            QContextMenuEvent context(QContextMenuEvent::Mouse, at, view->mapToGlobal(at));
            QApplication::sendEvent(view, &context);
            require(enabled && panelOpened && bordersPicked && selectionEditable,
                    "raccordo/smusso contestuale apre il pannello sui bordi modificabili della faccia");
            require(!view->edgePicking_ && !view->edgePickPanelActive() && view->extrusions().size() == (chamfer ? 2 : 1),
                    "Annulla il raccordo o conferma lo smusso dal menu e chiude il picker");
            if (chamfer)
                require(view->extrusions().last().blendChamfer && view->extrusions().last().firstBody == 0,
                        "lo smusso confermato usa il corpo della faccia sotto il puntatore");
        }

        view->loadDocument(DocumentState{});
        PrimitiveParameters cylinder;
        cylinder.kind = PrimitiveKind::Cylinder;
        cylinder.size[0] = 5;
        cylinder.size[1] = 8;
        require(view->createPrimitive(cylinder, QStringLiteral("Cilindro")).isEmpty(), "cilindro per lo schizzo contestuale");
        view->setViewFrame(QVector3D(0, 1, 0), QVector3D(1, 0, 1).normalized());
        view->camera_.autoFit_ = false;
        view->camera_.zoom_ = 14;
        view->camera_.panX_ = view->camera_.panY_ = 0;
        const QPoint curved = view->projectWorldPoint(QVector3D(4, 3, 4)).toPoint();
        const QPoint planar = view->projectWorldPoint(QVector3D(0, 0, 8)).toPoint();
        FaceHit cap;
        require(view->pickBodyFace(0, planar, cap) && cap.planar, "coperchio piano sotto il menu");
        click(*view, curved);
        require(view->selectedFace_.body == 0 && !view->selectedFace_.hit.planar, "fianco curvo scelto prima del menu");
        QTimer::singleShot(0, view, [] {
            if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) menu->close();
        });
        QContextMenuEvent menuEvent(QContextMenuEvent::Mouse, planar, view->mapToGlobal(planar));
        QApplication::sendEvent(view, &menuEvent);
        require(view->createSketchOnSelectedFace(QStringLiteral("Schizzo sul coperchio")).isEmpty(),
                "chiuso il menu, il comando Schizzo usa la faccia piana contestuale");
        const auto support = view->sketches().last().support;
        require(support && support->kind == 5 && support->index == 0 && support->point.subshape == cap.face,
                "lo schizzo conserva l'appoggio sulla faccia esatta del menu");
        view->endSketchMode();
    }
    QMainWindow window;
    auto *view = new CadViewport(&window); window.setCentralWidget(view);
    view->resize(800, 600); window.resize(800, 600); view->tessellationQuality_ = 0;
    view->setReferencePlanesVisible(false); view->setGridVisible(false); view->setAxesVisible(false);
    if (openGl) { require(QGuiApplication::platformName() != QStringLiteral("offscreen"), "regressione raccordi GL richiede sessione grafica"); window.show(); QApplication::processEvents(); }
    PrimitiveParameters base; base.size[0] = base.size[1] = 10; base.size[2] = 2;
    require(view->createPrimitive(base, QStringLiteral("Base")).isEmpty(), "base della regressione selezione raccordi");
    auto front = base; front.origin[0] = front.origin[1] = 3; front.origin[2] = 4; front.size[0] = front.size[1] = 4;
    require(view->createPrimitive(front, QStringLiteral("Corpo anteriore")).isEmpty(), "corpo opaco davanti alla base");
    const auto setCamera = [&] {
        view->setViewFrame(QVector3D(1, 0, 0), QVector3D(0, 0, 1));
        view->camera_.autoFit_ = false; view->camera_.zoom_ = 14; view->camera_.panX_ = view->camera_.panY_ = -5;
    };
    setCamera();
    const auto shape = view->extrusions_[0].forgeBody;
    const auto edge = Kernel::nearestEdge(*shape, {0, 5, 2}, 1e-7);
    require(edge.valid(), "spigolo della base non coperto dal corpo anteriore");
    const auto reference = edgeReference(*shape, edge, {0, 5, 2});
    const auto covered = view->projectWorldPoint(QVector3D(5, 5, 5)).toPoint();
    const auto exposed = view->projectWorldPoint(QVector3D(1, 5, 2)).toPoint();
    // La preselezione deliberata dei bordi di una faccia resta disponibile.
    click(*view, exposed);
    require(view->selectedFace_.body == 0 && view->beginEdgePick(false, true).isEmpty()
                && view->pickedEdges_.size() == 4 && view->edgePickPoints().size() == 1
                && view->edgePickPoints().first().role == kEdgePointFaceBoundary,
            "faccia preselezionata conserva intenzionalmente i suoi quattro bordi");
    view->endEdgePick();
    using Frame = ForgeCad::Gui::ViewportFrame;
    const QPoint atEdge = view->projectWorldPoint(QVector3D(0, 5, 2)).toPoint();
    for (const QColor &color : {QColor(238, 85, 180), QColor()}) {
        view->setFeatureHighlightColor(color);
        const QColor expected = color.isValid() ? color : ForgeCad::Gui::kSelectionColor;
        const QVector4D rgba(expected.redF(), expected.greenF(), expected.blueF(), 1.f);
        const auto usesColor = [&](Frame::Pass pass) {
            const auto frame = view->buildViewportFrame();
            const auto &strokes = frame.batches[size_t(pass)];
            return !strokes.isEmpty() && std::all_of(strokes.cbegin(), strokes.cend(),
                                                   [&](const Frame::Vertex &v) { return v.color == rgba; });
        };
        view->resumeEdgePick(0, {}, false, true);
        view->updateHover(atEdge);
        require(view->pickedEdges_.isEmpty() && view->hoverEdge_ >= 0 && usesColor(Frame::Pass::PickHighlight),
                "prima del clic lo spigolo sotto il cursore usa il colore delle lavorazioni");
        view->updateHover(exposed);
        require(view->pickedEdges_.isEmpty() && view->hoverFaceEdges_.size() == 4 && usesColor(Frame::Pass::AnalysisBorders),
                "i bordi della faccia sotto il cursore usano il colore delle lavorazioni");
        view->resumeEdgePick(0, {reference}, false, true);
        require(usesColor(Frame::Pass::PickHighlight), "lo spigolo selezionato conserva il colore delle lavorazioni");
    }
    if (openGl) { const auto frame = view->grabFramebuffer(); require(!frame.isNull(), "rendering scena occlusione raccordi"); }
    const auto initialEdges = view->pickedEdges_;
    require(view->pickSceneObject(covered).index == 1 && view->pickEdge(covered) == -1,
            "il clic della regressione colpisce una faccia del corpo anteriore, senza spigoli vicini");
    click(*view, covered);
    require(view->edgePickBody() == 0 && view->pickedEdges_ == initialEdges && view->pickedFaces_.isEmpty(),
            "clic su altro corpo opaco non seleziona i bordi della faccia nascosta dietro");
    click(*view, exposed);
    require(view->pickedEdges_.size() == 4 && view->pickedFaces_.size() == 1,
            "clic sulla faccia effettivamente visibile seleziona i suoi bordi");
    // La scelta X-ray e' esplicita e continua a consentire i bordi occultati.
    view->resumeEdgePick(0, {reference}, false, true); view->setHiddenEdgesVisible(true);
    click(*view, covered);
    require(view->pickedEdges_.size() == 4, "X-ray conserva la scelta esplicita attraverso i corpi");
    view->setHiddenEdgesVisible(false); view->endEdgePick();
    // Modifica di un raccordo: il risultato viene nascosto dall'anteprima,
    // mentre la base consumata e' mostrata. Anche il picker deve usare quella scena.
    DocumentState document; ExtrusionObject root; root.feature = BodyFeature::Primitive; root.primitive = base;
    document.extrusions = {root}; view->loadDocument(document); setCamera();
    const auto originalBase = view->extrusions_[0].forgeBody;
    const auto originalEdge = Kernel::nearestEdge(*originalBase, {0, 5, 2}, 1e-7);
    const auto originalReference = edgeReference(*originalBase, originalEdge, {0, 5, 2});
    require(view->createBlend(0, {originalReference}, .2, false, QStringLiteral("Raccordo")).isEmpty(), "raccordo da modificare");
    require(!view->isBodyDrawn(0) && view->isBodyDrawn(1), "base consumata e risultato visibile prima della modifica");
    const auto initialDocument = view->currentDocument();
    const auto initialGeometry = Kernel::writeBodyBinary(*view->extrusions_[1].forgeBody);
    {
        const auto rounded = view->extrusions_[1].forgeBody;
        const auto seam = Kernel::nearestEdge(*rounded, {.2, 5, 2}, 1e-7);
        const auto side = Kernel::nearestEdge(*rounded, {5, 0, 2}, 1e-7);
        require(seam.valid() && side.valid(), "giunzione del cilindro e bordo vivo della faccia superiore");
        const auto proposals = filletEdgeSuggestions(rounded, {edgeReference(*rounded, side, {5, 0, 2})}, 0);
        require(!proposals.isEmpty(), "proposte sul bordo vivo accanto al raccordo");
        for (const auto &proposal : proposals)
            for (const auto &ref : proposal.selection)
                require(ref.subshape != seam.index, "nessun gruppo aggiunge la giunzione del raccordo");
        require(filletEdgeSuggestions(rounded, {edgeReference(*rounded, seam, {.2, 5, 2})}, 0).isEmpty(),
                "nessuna proposta a partire da una giunzione liscia");
        setCamera();
        view->resumeEdgePick(1, {}, false, true);
        const auto pixel = view->projectWorldPoint(QVector3D(.2f, 5, 2)).toPoint();
        int hit = -1;
        require(view->pickEdge(pixel, &hit) < 0 && hit == 1, "giunzione G1 riconosciuta sotto il puntatore");
        view->updateHover(pixel);
        require(view->hoverEdge_ < 0 && view->hoverFaceEdges_.isEmpty(), "nessuna evidenziazione della giunzione");
        click(*view, pixel);
        require(view->pickedEdges_.isEmpty() && view->pickedFaces_.isEmpty(), "clic sulla giunzione non sceglie la faccia");
        click(*view, exposed);
        require(view->pickedEdges_.size() == 3 && view->pickedFaces_.size() == 1,
                "la faccia sopra il raccordo ha solo tre spigoli vivi");
        const auto face = view->edgePickPoints();
        view->resumeEdgePick(1, face, false, true);
        require(view->pickedEdges_.size() == 3, "il ripristino del riferimento di faccia conserva il filtro");
        view->endEdgePick();
    }
    view->resumeEdgePick(0, {originalReference}, false, true);
    view->requestBlendPreview(0, {originalReference}, .2, false, 1);
    QElapsedTimer previewWait; previewWait.start();
    while ((view->previewPending() || view->previewRunning_) && previewWait.elapsed() < 10000) QApplication::processEvents();
    require(view->preview_.valid && view->isBodyVisibleInScene(0) && !view->isBodyVisibleInScene(1),
            "anteprima modifica mostra la base e nasconde soltanto il risultato editato");
    const auto middle = view->projectWorldPoint(QVector3D(5, 5, 2)).toPoint();
    require(view->pickSceneObject(middle).index == 0 && view->edgePickFaceBody(middle) == 0,
            "picker segue la base effettivamente mostrata durante modifica raccordo");
    if (openGl) {
        const auto frame = view->grabFramebuffer(); require(!frame.isNull(), "scena reale della modifica raccordo");
        view->makeCurrent(); require(view->glGetError() == GL_NO_ERROR, "raccordo e scena di picking senza errori GL"); view->doneCurrent();
        const auto directory = qEnvironmentVariable("FORGECAD_GUI_REVIEW_QA_DIR");
        if (!directory.isEmpty()) require(QDir().mkpath(directory) && frame.save(QDir(directory).filePath(QStringLiteral("fillet-edit-base.png"))), "cattura base in modifica");
    }
    view->endEdgePick();
    require(!view->isBodyVisibleInScene(0) && view->isBodyVisibleInScene(1), "Annulla ripristina la scena finale");
    // Il vero pannello attraversa schede, scelta facce, Esc e tutti i modi
    // di chiusura. L'owner non GL rende queste prove eseguibili anche offscreen.
    // Due contorni di faccia possono essere sostituiti dall’intersezione.
    QVector<EdgePoint> boundaries;
    for (auto fin : {originalBase->edge(originalEdge).forward, originalBase->edge(originalEdge).backward}) {
        const auto id = originalBase->finFace(fin);
        Kernel::Vec3 p;
        require(view->faceLabelPoint(0, id.index, p), "punto della faccia adiacente");
        boundaries.append(view->faceBoundaryReference(0, id.index, p));
    }
    const auto common = filletEdgeSuggestions(originalBase, boundaries, 1);
    require(common.size() == 1 && common.first().selection.size() == 1
        && common.first().selection.first().subshape == originalEdge.index, "solo il bordo comune alle facce");
    QWidget plainOwner;
    for (bool bevel : {false, true}) for (int finish = 0; finish < 4; ++finish) {
        const auto tabsName = bevel ? QStringLiteral("chamferTabs") : QStringLiteral("filletTabs");
        view->selectObject(SceneObjectKind::Extrusion, 1, finish == 1);
        bool inspected = false, applied = false; std::exception_ptr failure;
        QTimer::singleShot(0, &window, [&] {
            QDialog *dialog = nullptr;
            for (auto *widget : QApplication::topLevelWidgets()) {
                if (auto *candidate = qobject_cast<QDialog *>(widget); candidate && candidate->findChild<QTabWidget *>(tabsName)) dialog = candidate;
                for (auto *candidate : widget->findChildren<QDialog *>())
                    if (candidate->findChild<QTabWidget *>(tabsName)) dialog = candidate;
            }
            try {
                require(dialog, "pannello raccordo reale aperto");
                auto *tabs = dialog->findChild<QTabWidget *>(tabsName);
                auto *automatic = dialog->findChild<QCheckBox *>(bevel ? QStringLiteral("chamferAutomaticPreview") : QStringLiteral("filletAutomaticPreview"));
                automatic->setChecked(false);
                auto *list = dialog->findChild<QListWidget *>(QStringLiteral("filletEdges0"));
                require(list && list->count() == 1 && view->pickedEdges_.size() == 1, "modifica riparte dal solo spigolo salvato");
                require(view->bodyHighlight_ < 0 && view->featureHighlights_.isEmpty() && view->featureHighlightJobs_.isEmpty()
                    && view->isBodyVisibleInScene(0) && !view->isBodyVisibleInScene(1),
                    "anteprima manuale senza colore della storia o raccordo precedente");
                if (finish == 0) {
                    const auto groupMenu = [&]() -> FunctionDialogPanel * {
                        for (auto *panel : view->findChildren<QDialog *>())
                            if (panel->property("auxiliaryPanel").toBool()) return dynamic_cast<FunctionDialogPanel *>(panel);
                        return nullptr;
                    };
                    require(!groupMenu(), "nessuna proposta automatica sul bordo già salvato");
                    const auto waitMenu = [&] {
                        QElapsedTimer timer;
                        timer.start();
                        while ((!groupMenu() || groupMenu()->isHidden()) && timer.elapsed() < 5000)
                            QApplication::processEvents();
                        auto *menu = groupMenu();
                        require(menu && menu->isCompact() && menu->isEmbedded() && !menu->isHidden(),
                                "menu Gruppi di bordi aperto nella vista");
                        return menu;
                    };
                    dialog->findChild<QPushButton *>("filletClearEdges0")->click();
                    view->pickReferences(0, {originalReference});
                    view->edgePicked();
                    auto *menu = waitMenu();
                    const auto other = Kernel::nearestEdge(*originalBase, {10, 5, 2}, 1e-7);
                    view->pickReferences(0, {originalReference, edgeReference(*originalBase, other, {10, 5, 2})});
                    view->edgePicked();
                    require(waitMenu() == menu && list->count() == 2, "anche il secondo bordo apre le proposte");
                    auto *label = dialog->findChild<QLabel *>("filletEdgeLabel0");
                    QMouseEvent press(QEvent::MouseButtonPress, QPoint(3, 3), label->mapToGlobal(QPoint(3, 3)),
                                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                    QApplication::sendEvent(label, &press);
                    require(menu->isHidden() && list->count() == 2, "un clic nel pannello chiude solo i gruppi");
                    view->pickReferences(0, {originalReference});
                    view->edgePicked();
                    waitMenu();
                    if (openGl) {
                        require(menu->isVisible() && view->rect().contains(menu->geometry()), "menu nella vista");
                        const auto from = menu->mapToGlobal(QPoint(44, 13));
                        const auto before = menu->pos();
                        menu->beginEmbeddedMove(from);
                        menu->updateEmbeddedMove(from + QPoint(before.x() > 100 ? -50 : 50, 0));
                        menu->endEmbeddedMove();
                        require(before != menu->pos() && menu->dockSide() == 0, "il menu rimane flottante dopo il drag");
                    }
                    const auto contour = [&] {
                        for (auto *card : menu->findChildren<QToolButton *>())
                            if (card->toolTip().startsWith(QStringLiteral("Contorno della faccia"))) return card;
                        return static_cast<QToolButton *>(nullptr);
                    };
                    auto *ring = contour();
                    require(ring && !ring->icon().isNull() && ring->toolButtonStyle() == Qt::ToolButtonIconOnly
                            && ring->text().isEmpty() && ring->toolTip().contains("+3")
                            && ring->accessibleName() == ring->toolTip(), "solo miniatura, nome e conteggio disponibili");
                    auto *page = menu->findChild<QWidget *>("filletGroupList");
                    auto *rows = qobject_cast<QVBoxLayout *>(page->layout());
                    require(rows && rows->count() >= 2, "una colonna di miniature");
                    // Visto dall'alto il contorno laterale del blocco si proietta
                    // tutto a sinistra nella vista intera, al centro nel dettaglio.
                    int contours = 0;
                    for (auto *card : page->findChildren<QToolButton *>()) {
                        if (!card->toolTip().startsWith(QStringLiteral("Contorno della faccia"))) continue;
                        const auto image = card->icon().pixmap(card->iconSize()).toImage();
                        QRect marks;
                        for (int y = 0; y < image.height(); ++y)
                            for (int x = 0; x < image.width(); ++x) {
                                const auto c = image.pixelColor(x, y);
                                // Le linee sottili vengono miscelate con lo sfondo alla scala 1x.
                                // L'ambra ha R > B, il ciano ha G-R molto maggiore della mesh blu (≤61).
                                if (c.red() > c.blue() || c.green() - c.red() > 95)
                                    marks |= QRect(x, y, 1, 1);
                            }
                        require(marks.height() > image.height() / 2
                                && (marks.center() - image.rect().center()).manhattanLength() <= 4,
                                "ogni proposta centra i propri bordi nella miniatura");
                        ++contours;
                    }
                    require(contours == 2, "inquadrati entrambi i contorni");
                    QEnterEvent enter({1,1}, {1,1}, ring->mapToGlobal(QPoint(1,1)));
                    QApplication::sendEvent(ring, &enter);
                    require(view->refMarks_.size() == 3 && list->count() == 1 && view->pickedEdges_.size() == 1,
                        "il passaggio sulla proposta evidenzia soltanto i tre bordi aggiuntivi");
                    menu->findChild<QToolButton *>("functionPanelHeaderClose")->click();
                    require(menu->isHidden() && view->refMarks_.isEmpty() && list->count() == 1,
                            "chiudere il menu non seleziona");
                    dialog->findChild<QPushButton *>("filletExtendEdges0")->click();
                    require(waitMenu() == menu, "riuso del pannello flottante");
                    QKeyEvent dismiss(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
                    QApplication::sendEvent(view, &dismiss);
                    require(menu->isHidden() && dialog->isVisible() && list->count() == 1, "Esc chiude solo i gruppi");
                    dialog->findChild<QPushButton *>("filletExtendEdges0")->click();
                    waitMenu();
                    ring = contour();
                    require(ring, "Estendi riapre lo stesso menu di gruppi");
                    ring->click();
                    require(menu->isHidden() && view->refMarks_.isEmpty(), "scelta pulisce il menu e i colori");
                    require(list->count() == 4 && view->pickedEdges_.size() == 4, "conferma del contorno con quattro bordi");
                    for (int i = 1; i < 4; ++i) list->item(i)->setSelected(true);
                    dialog->findChild<QPushButton *>("filletRemoveEdges0")->click();
                    require(list->count() == 1 && view->pickedEdges_.size() == 1, "rimuove le sole righe scelte");
                }
                list->setCurrentRow(0);
                require(view->referenceListHighlighted(list), "voce scelta evidenziata nella vista");
                tabs->setCurrentIndex(3);
                require(!list->isVisible() && !view->referenceListHighlighted(list) && view->referenceListMarks_.isEmpty(),
                        "cambio scheda rimuove lo spigolo evidenziato dalla lista ora nascosta");
                dialog->findChild<QPushButton *>(QStringLiteral("filletPickFace0"))->click();
                require(view->referencePicking(), "scelta faccia attiva nella scheda dedicata");
                QKeyEvent escapeReference(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
                QApplication::sendEvent(view, &escapeReference);
                require(!view->referencePicking() && dialog->isVisible(), "Esc annulla la sola scelta del riferimento");
                tabs->setCurrentIndex(0);
                require(view->edgePickPoints().size() == 1 && view->edgePickPoints().first().subshape == originalReference.subshape,
                        "ritorno ai bordi non aggiunge spigoli dopo scelta facce annullata");
                inspected = true;
                if (finish == 0) {
                    automatic->setChecked(true);
                    list->setCurrentRow(0);
                    dialog->findChild<QPushButton *>("filletClearEdges0")->click();
                    require(list->count() == 0 && view->pickedEdges_.isEmpty() && view->pickedFaces_.isEmpty()
                        && view->referenceListMarks_.isEmpty() && view->refMarks_.isEmpty()
                        && view->preview_.key.isEmpty() && view->isBodyVisibleInScene(0) && !view->isBodyVisibleInScene(1),
                        "svuota lascia la base e rimuove anche l’anteprima pendente");
                    QKeyEvent escapePanel(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
                    QApplication::sendEvent(view, &escapePanel);
                } else if (finish == 1) {
                    automatic->setChecked(true); // Chiudi anche con una richiesta pendente.
                    dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Cancel)->click();
                } else if (finish == 2) dialog->close();
                else dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            } catch (...) {
                failure = std::current_exception();
                if (dialog) dialog->reject();
            }
        });
        const auto result = blendDialog(openGl ? static_cast<QWidget *>(&window) : &plainOwner, view,
            bevel ? QStringLiteral("Modifica smusso") : QStringLiteral("Modifica raccordo review"),
            0, 1, {originalReference}, .25, bevel, true, ChamferSpec{},
            [&](int body, const QVector<EdgePoint> &edges, double radius, bool chamfer, const ChamferSpec &spec) {
                require(chamfer == bevel && body == 0 && edges.size() == 1 && edges.first().subshape == originalReference.subshape,
                        "conferma usa soltanto lo spigolo intenzionalmente salvato");
                auto changed = view->extrusions_[1]; changed.blendEdges = edges; changed.blendSize = radius;
                changed.blendChamfer = chamfer; changed.chamferSpec = spec;
                const auto error = view->updateBody(1, changed); applied = error.isEmpty(); return error;
            });
        if (failure) std::rethrow_exception(failure);
        require(inspected && result.applied == (finish == 3) && applied == (finish == 3), "esito atteso della chiusura del pannello raccordo");
        QElapsedTimer stopped; stopped.start();
        while (view->previewRunning_ && stopped.elapsed() < 10000) QApplication::processEvents();
        require(view->panelEditOwner_ == -1 && !view->edgePicking_ && !view->referencePicking() && !view->edgePickChanged_ && !view->edgePickPanelAccept_
                    && !view->edgePickPanelCancel_ && !view->refPickFinished_ && !view->previewCallback_
                    && view->preview_.key.isEmpty() && view->referenceListMarks_.isEmpty() && view->pickedEdges_.isEmpty(),
                "chiusura ripulisce spigoli, evidenziazioni, timer e callback anche dopo anteprima pendente");
        if (finish == 3) {
            require(view->extrusions_.size() == 2 && view->extrusions_[1].blendEdges.size() == 1, "conferma non crea bordi o corpi aggiuntivi");
            const auto confirmed = Kernel::writeBodyBinary(*view->extrusions_[1].forgeBody);
            view->undo(); require(Kernel::writeBodyBinary(*view->extrusions_[1].forgeBody) == initialGeometry, "Undo della modifica raggio");
            view->redo(); require(Kernel::writeBodyBinary(*view->extrusions_[1].forgeBody) == confirmed, "Redo della modifica raggio");
            view->undo();
        }
        require(view->extrusions_.size() == initialDocument.extrusions.size(), "numero corpi invariato dopo modifica o annullamento");
        for (int i = 0; i < view->extrusions_.size(); ++i)
            require(view->extrusions_[i].visible == initialDocument.extrusions[i].visible, "visibilita' persistente non alterata da anteprima o chiusura");
        require(!view->isBodyVisibleInScene(0) && view->isBodyVisibleInScene(1), "nessun corpo finale lasciato nascosto dal pannello");
    }
    // Conferma anticipata: il gate rende deterministici timer pendente,
    // worker attivo e sostituzione di una richiesta gia' partita. Si verifica
    // il puntatore pubblicato dal worker, non solo l'equivalenza geometrica.
    auto *pool = QThreadPool::globalInstance();
    require(pool->waitForDone(10000), "pool libero prima della conferma anticipata");
    const int previousLimit = pool->maxThreadCount();
    pool->setMaxThreadCount(1);
    for (bool embedded : {false, true}) for (int scenario = 0; scenario < 4; ++scenario) {
        const bool edit = scenario == 2;
        DocumentState before = initialDocument;
        if (!edit) { before.extrusions.resize(1); before.extrusions[0].visible = true; }
        view->loadDocument(before);
        const auto baseGeometry = view->extrusions_[0].forgeBody;
        const auto savedGeometry = edit ? view->extrusions_[1].forgeBody : ForgeBody{};
        if (edit) view->extrusions_[0].display = {};
        QSemaphore entered, release;
        pool->start([&] { entered.release(); release.acquire(); });
        entered.acquire();
        bool released = false, inspected = false, hiddenWhilePending = false;
        int starts = 0, ends = 0, delivered = 0, applications = 0;
        ForgeBody published;
        std::exception_ptr failure;
        view->workCallback_ = [&](bool active, const QString &, bool background) {
            if (background) (active ? starts : ends)++;
        };
        QTimer::singleShot(0, &window, [&] {
            QDialog *dialog = nullptr;
            for (auto *widget : QApplication::topLevelWidgets()) {
                if (auto *candidate = qobject_cast<QDialog *>(widget); candidate && candidate->findChild<QTabWidget *>("filletTabs")) dialog = candidate;
                for (auto *candidate : widget->findChildren<QDialog *>())
                    if (candidate->findChild<QTabWidget *>("filletTabs")) dialog = candidate;
            }
            try {
                require(dialog && !dialog->isHidden() && (!openGl || dialog->isVisible()) && view->previewPending(),
                        "raccordo aperto con anteprima pendente");
                const auto statusCallback = view->previewCallback_;
                view->setPreviewCallback([&, statusCallback](const QString &error) {
                    published = view->preview_.geometry;
                    ++delivered;
                    if (statusCallback) statusCallback(error);
                });
                if (scenario != 0) {
                    view->startPreviewJob();
                    view->previewTimer_->stop();
                    require(view->previewRunning_, "worker raccordo attivo prima di Conferma");
                }
                if (edit) {
                    // Il risultato superato deve essere scartato, poi la
                    // conferma attende solo la nuova definizione.
                    dialog->findChild<QDoubleSpinBox *>("filletConstantRadius")->setValue(.4);
                }
                QTimer::singleShot(0, dialog, [&, dialog] {
                    hiddenWhilePending = dialog->isHidden() && view->previewPending();
                    // Anche senza paint, la mesh completata mentre si attende
                    // il worker non invalida il risultato della stessa generazione.
                    if (edit) view->ensureBodyDisplay(0);
                    if (!released) { released = true; release.release(); }
                });
                auto *ok = dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
                ok->click();
                require(hiddenWhilePending, "Conferma chiude il pannello prima della fine dell'anteprima");
                if (scenario == 3) {
                    auto *message = dialog->findChild<QPlainTextEdit *>("functionApplyError");
                    require(!dialog->isHidden() && (!openGl || dialog->isVisible()) && message && !message->isHidden()
                                && !view->previewError().isEmpty() && message->toPlainText().contains(view->previewError()),
                            "errore geometrico reale riapre il pannello con il messaggio dell'anteprima");
                    require(view->extrusions_.size() == before.extrusions.size()
                                && view->extrusions_[0].forgeBody == baseGeometry,
                            "anteprima fallita non modifica il documento");
                    dialog->findChild<QDoubleSpinBox *>("filletConstantRadius")->setValue(.35);
                    ok->click();
                }
                require(dialog->result() == QDialog::Accepted, "conferma anticipata completata senza errore di attesa");
                inspected = true;
            } catch (...) {
                failure = std::current_exception();
                if (dialog) dialog->reject();
            }
            if (!released) { released = true; release.release(); }
        });
        const auto result = filletDialog(embedded ? static_cast<QWidget *>(&window) : &plainOwner, view,
            QStringLiteral("Conferma raccordo in calcolo"), 0, edit ? 1 : -1, {originalReference},
            scenario == 3 ? 20. : .35, ChamferSpec{},
            [&](int body, const QVector<EdgePoint> &edges, double radius, bool chamfer, const ChamferSpec &spec) {
                ++applications;
                require(view->previewPending() && view->preview_.key == CadViewport::previewKey(view->preview_.definition, edit ? 1 : -1),
                        "apply entra con la stessa anteprima ancora pendente");
                if (!edit) return view->createBlend(body, edges, radius, chamfer, QStringLiteral("Raccordo anticipato"), spec);
                auto changed = view->extrusions_.at(1);
                changed.blendEdges = edges; changed.blendSize = radius; changed.chamferSpec = spec;
                return view->updateBody(1, changed);
            });
        require(pool->waitForDone(10000), "worker raccordo terminato");
        QApplication::processEvents();
        view->workCallback_ = {};
        if (failure) { pool->setMaxThreadCount(previousLimit); std::rethrow_exception(failure); }
        require(inspected && result.applied && view->extrusions_.size() == 2
                    && published && view->extrusions_[1].forgeBody == published,
                "creazione/modifica acquisisce esattamente il puntatore pubblicato dall'anteprima");
        const int expectedJobs = (edit || scenario == 3) ? 2 : 1;
        require(starts == expectedJobs && ends == starts && delivered == (scenario == 3 ? 2 : 1)
                    && applications == (scenario == 3 ? 2 : 1),
                "nessun secondo calcolo uguale, callback obsolete scartate e lavoro bilanciato");
        require(!view->extrusions_[1].display.vertices.isEmpty() && view->extrusions_[1].display.constructionCurves.isEmpty()
                    && !view->previewPending() && !view->previewRunning_ && view->preview_.key.isEmpty(),
                "risultato completo e pulizia dopo la conferma anticipata");
        view->undo();
        require(view->extrusions_.size() == before.extrusions.size() && view->extrusions_[0].forgeBody == baseGeometry
                    && (!edit || view->extrusions_[1].forgeBody == savedGeometry),
                "un solo Undo ripristina il documento prima della conferma anticipata");
        view->redo();
        require(view->extrusions_.size() == 2 && view->extrusions_[1].forgeBody == published,
                "Redo conserva il puntatore del raccordo confermato");
    }
    pool->setMaxThreadCount(previousLimit);
    std::cout << "PASS raccordi review: occlusione facce, X-ray, scena editata, evidenziazioni, Esc/Annulla/chiusura/conferma e Undo/Redo" << std::endl;
}

static void filletCurrentStageRegression(bool openGl) {
    using namespace ForgeCad;
    QMainWindow window;
    auto *view = new CadViewport(&window);
    window.setCentralWidget(view);
    window.resize(800, 600);
    if (openGl) {
        require(QGuiApplication::platformName() != QStringLiteral("offscreen"), "prova OpenGL richiede una sessione grafica");
        window.show();
        QApplication::processEvents();
    }
    // Dopo una modifica storica la riga editata rimane selezionata. Una
    // nuova funzione deve partire dal risultato ancora attivo al cursore.
    DocumentState chain;
    SketchObject profile;
    const QPointF corners[] = {{0., 0.}, {20., 0.}, {20., 16.}, {0., 16.}};
    for (int i = 0; i < 4; ++i) profile.segments.append({corners[i], corners[(i + 1) % 4]});
    chain.sketches = {profile};
    view->loadDocument(chain);
    ExtrusionObject extrusion;
    extrusion.sketchIndex = 0;
    extrusion.distance = 10.;
    require(view->createExtrusion(extrusion, QStringLiteral("Estrusione")).isEmpty(), "estrusione per la catena dei raccordi");
    const auto references = [&](int bodyIndex, std::initializer_list<Kernel::Vec3> points) {
        QVector<EdgePoint> refs;
        const auto shape = view->extrusions_.at(bodyIndex).forgeBody;
        for (const auto &point : points) {
            const auto edge = Kernel::nearestEdge(*shape, point, 1e-7);
            require(edge.valid(), "spigolo della catena di raccordi");
            refs.append(edgeReference(*shape, edge, point));
        }
        return refs;
    };
    require(view->createBlend(0, references(0, {{0., 0., 5.}, {0., 16., 5.}}), .8, false,
        QStringLiteral("Primo raccordo")).isEmpty(), "primo raccordo su due spigoli");
    require(view->createBlend(1, references(1, {{20., 0., 5.}, {20., 16., 5.}}), .5, false,
        QStringLiteral("Secondo raccordo")).isEmpty(), "secondo raccordo su altri due spigoli");
    const auto secondBefore = view->extrusions_.at(2).forgeBody;
    const int end = view->storyboardPosition();
    auto firstChanged = view->extrusions_.at(1);
    firstChanged.blendSize = 1.;
    view->requestPreview(firstChanged, 1);
    QElapsedTimer firstWait;
    firstWait.start();
    while (view->previewPending() && firstWait.elapsed() < 10000) QApplication::processEvents();
    const auto firstPreview = view->preview_.geometry;
    require(view->preview_.valid && firstPreview && !view->preview_.sceneResult
            && !view->preview_.display.vertices.isEmpty(), "anteprima locale del primo raccordo");
    require(view->updateBody(1, firstChanged).isEmpty() && view->selection().index == 1
            && view->storyboardPosition() == end, "modifica il primo raccordo e lascia la maniglia in fondo");
    require(view->extrusions_.at(1).forgeBody == firstPreview && !view->isBodyDrawn(1)
            && view->extrusions_.at(1).display.quality == -1, "conferma riusa il B-rep e lascia senza mesh lo stadio nascosto");
    const auto secondAfter = view->extrusions_.at(2).forgeBody;
    require(secondAfter && secondAfter != secondBefore && view->extrusions_.at(2).error.isEmpty()
            && view->isBodyDrawn(2) && !view->extrusions_.at(2).display.vertices.isEmpty(),
            "il raccordo dipendente viene rigenerato e lo stadio finale ha la mesh");
    require(view->beginEdgePick(false, true).isEmpty() && view->edgePickBody() == 2
            && view->isBodyVisibleInScene(2) && !view->isBodyVisibleInScene(1)
            && view->preview_.key.isEmpty(), "il nuovo comando apre una sola geometria, allo stadio attivo");
    require(view->selection().index == 1 && view->storyboardPosition() == end,
            "avviare il picker conserva la riga selezionata e la maniglia");
    if (openGl) require(!view->grabFramebuffer().isNull(), "scena Raccordo al terzo stadio");

    const auto thirdEdges = references(2, {{10., 0., 10.}});
    view->pickReferences(view->edgePickBody(), thirdEdges);
    const auto picked = view->edgePickPoints();
    require(picked.size() == 1, "selezione sul secondo raccordo");
    view->requestBlendPreview(view->edgePickBody(), picked, .15, false);
    QElapsedTimer thirdWait;
    thirdWait.start();
    while ((view->previewPending() || view->previewRunning_) && thirdWait.elapsed() < 10000)
        QApplication::processEvents();
    require(view->preview_.valid && view->preview_.definition.firstBody == 2
            && !view->isBodyVisibleInScene(1), "anteprima calcolata sul secondo raccordo rigenerato");
    const auto thirdPreview = view->preview_.geometry;
    require(view->createBlend(view->edgePickBody(), picked, .15, false, QStringLiteral("Terzo raccordo")).isEmpty(),
            "conferma terzo raccordo");
    view->endEdgePick();
    require(thirdPreview && view->extrusions_.at(3).forgeBody == thirdPreview
            && view->extrusions_.at(3).firstBody == 2 && view->extrusions_.at(2).forgeBody == secondAfter,
            "conferma promuove l'anteprima legata al predecessore effettivo");

    const int beforeSecond = view->storyboardIndex(false, 2);
    view->setStoryboardPosition(beforeSecond);
    view->selectObject(SceneObjectKind::Extrusion, 0);
    require(view->beginEdgePick(true, true).isEmpty() && view->edgePickBody() == 1
            && view->storyboardPosition() == beforeSecond && !view->isBodyVisibleInScene(2),
            "lo smusso segue la maniglia anticipata senza riaprire stadi futuri");
    view->endEdgePick();

    view->setStoryboardPosition(view->storyboard().size());
    PrimitiveParameters independent;
    independent.size[0] = independent.size[1] = independent.size[2] = 4.;
    require(view->createPrimitive(independent, QStringLiteral("Corpo indipendente")).isEmpty(),
            "corpo indipendente a valle dei raccordi");
    const auto independentBefore = view->extrusions_.at(4).forgeBody;
    const auto source = view->extrusions_.at(0).forgeBody;
    const auto firstId = view->extrusions_.at(1).featureId;
    const auto secondId = view->extrusions_.at(2).featureId;
    const auto baseVolume = Kernel::massProperties(*source).volume;
    const auto lossSecond = 2. * .5 * .5 * (1. - M_PI / 4.) * 10.;
    // Caratterizza il riordino anche con uno snapshot ancora riutilizzabile.
    // Quello del secondo raccordo comprende la geometria del primo.
    view->extrusions_[2].cachedGeometry = true;
    require(view->moveStoryboardStep(view->storyboardIndex(false, 2), view->storyboardIndex(false, 1)).isEmpty(),
            "sposta il secondo raccordo prima del primo");
    require(view->extrusions_.at(1).featureId == secondId && view->extrusions_.at(1).firstBody == 0
            && view->extrusions_.at(2).featureId == firstId && view->extrusions_.at(2).firstBody == 1,
            "riordino ricollega entrambi i raccordi");
    require(view->extrusions_.at(1).forgeBody && view->extrusions_.at(1).forgeBody != secondAfter
            && std::abs(Kernel::massProperties(*view->extrusions_.at(1).forgeBody).volume
                        - (baseVolume - lossSecond)) < 1e-6,
            "il raccordo spostato si rigenera sull'estrusione, senza lo snapshot dello stadio precedente");
    require(view->extrusions_.at(3).forgeBody && view->extrusions_.at(3).forgeBody != thirdPreview
            && view->extrusions_.at(3).firstBody == 2
            && view->extrusions_.at(4).forgeBody == independentBefore
            && view->extrusions_.at(0).forgeBody == source,
            "ricalcola i discendenti e conserva il creatore e il corpo indipendente");

    const int rollback = view->storyboardIndex(false, 2);
    view->setStoryboardPosition(rollback);
    const auto reorderedSecond = view->extrusions_.at(1).forgeBody;
    require(view->moveFeature(1, 1).isEmpty(), "riporta il secondo raccordo dopo il primo a maniglia anticipata");
    require(view->storyboardPosition() == rollback && view->extrusions_.at(1).featureId == firstId
            && view->extrusions_.at(1).forgeBody && view->isBodyVisibleInScene(1)
            && !view->isBodyVisibleInScene(2), "la maniglia resta al passo scelto e mostra il nuovo risultato");
    require(view->extrusions_.at(2).featureId == secondId && !view->extrusions_.at(2).forgeBody
            && view->extrusions_.at(2).historyRebuildPending && view->extrusions_.at(3).historyRebuildPending,
            "i raccordi oltre la maniglia restano da aggiornare");
    view->setStoryboardPosition(rollback + 1);
    require(view->extrusions_.at(2).forgeBody && view->extrusions_.at(2).forgeBody != reorderedSecond
            && view->extrusions_.at(2).firstBody == 1 && view->isBodyVisibleInScene(2)
            && view->extrusions_.at(3).historyRebuildPending && view->extrusions_.at(4).forgeBody == independentBefore,
            "avanzare la maniglia aggiorna la sola lavorazione raggiunta");
    view->undo();
    require(view->storyboardPosition() == rollback && view->extrusions_.at(1).featureId == secondId
            && view->extrusions_.at(1).forgeBody == reorderedSecond, "undo del riordino con la maniglia anticipata");

    // Il bordo lungo arriva sul fianco cilindrico di un raccordo più piccolo.
    // I due ordini rimuovono quantità di materiale diverse all'intersezione.
    CadViewport adjacent;
    PrimitiveParameters block;
    block.size[0] = 4.; block.size[1] = 3.; block.size[2] = 2.;
    require(adjacent.createPrimitive(block, QStringLiteral("Blocco")).isEmpty(), "blocco per raccordi adiacenti");
    const QVector<EdgePoint> longEdge{{2., 0., 2.}}, upright{{4., 0., 1.}};
    require(adjacent.createBlend(0, longEdge, .55, false, QStringLiteral("Grande")).isEmpty()
            && adjacent.createBlend(1, upright, .3, false, QStringLiteral("Piccolo")).isEmpty(),
            "raccordi adiacenti prima dello spostamento");
    const auto oldTip = adjacent.extrusions().last().forgeBody;
    require(adjacent.moveFeature(1, 1).isEmpty(), "raccordo grande spostato dopo il piccolo");
    const auto &small = adjacent.extrusions().at(1);
    const auto &large = adjacent.extrusions().at(2);
    require(large.firstBody == 1 && small.blendSize == .3 && large.forgeBody && large.error.isEmpty(),
            "il raccordo spostato si costruisce sul piccolo");
    auto selectedOnly = large.chamferSpec;
    selectedOnly.fillet.propagate = false;
    QString blendError;
    const auto clipped = forgeBlend(small.forgeBody, large.blendEdges, .55, false, &blendError, selectedOnly, false);
    const auto volume = [](const ForgeBody &body) { return Kernel::massProperties(*body).volume; };
    require(clipped && std::abs(volume(large.forgeBody) - volume(clipped)) < 1e-8
            && std::abs(volume(large.forgeBody) - volume(oldTip)) > 1e-4
            && large.forgeBody->shells().size() == 1 && Kernel::checkBody(*large.forgeBody).empty(),
            "solido valido, raccordo limitato al bordo selezionato e volume diverso dal vecchio ordine");

    // A x=3,7 finisce il tratto rettilineo. Poco oltre, questo punto
    // era materiale sotto il tappo. È interno al vecchio angolo da 0,3
    // ed esterno al cilindro di raggio 0,55 della nuova lavorazione.
    const Kernel::Vec3 lip(3.75, .05, 1.97);
    require(Kernel::SolidClassifier(*small.forgeBody, 1e-7).classify(lip) == Kernel::PointLocation::Inside
            && Kernel::SolidClassifier(*large.forgeBody, 1e-7).classify(lip) == Kernel::PointLocation::Outside,
            "il raccordo rimuove il materiale anche oltre l'inizio del bordo cilindrico");
    for (Kernel::FaceId id : large.forgeBody->faces()) {
        const auto *plane = dynamic_cast<const Kernel::Plane *>(large.forgeBody->face(id).surface.get());
        if (plane && std::abs(plane->frame().zDir().x()) > 1. - 1e-10)
            require(std::abs(plane->frame().origin().x() - 3.7) > 1e-8, "nessun tappo piano alla sezione di tangenza");
    }

    QTemporaryDir reorderFiles;
    const QString cachedPath = reorderFiles.filePath(QStringLiteral("riordino.prt"));
    require(saveDocumentFile(cachedPath, adjacent.currentDocument(), true).isEmpty(), "salva i raccordi riordinati");
    DocumentState cached;
    require(loadDocumentFile(cachedPath, cached).isEmpty() && cached.extrusions.last().cachedGeometry,
            "il risultato costruito nell'ordine corretto si riusa alla riapertura");
    QFile file(cachedPath);
    require(file.open(QIODevice::ReadOnly), "legge il contenitore del riordino");
    const auto bytes = file.readAll();
    file.close();
    const qsizetype cacheOffset = 11 + qsizetype(qFromBigEndian<quint32>(bytes.constData() + 7));
    QDataStream header(testDocumentUncompress(bytes, cacheOffset));
    header.setVersion(QDataStream::Qt_6_0);
    QByteArray sourceHash, definitionHash;
    quint32 tag = 0;
    header >> sourceHash >> definitionHash >> tag;
    // La cache 20 conservava anche gli intermedi. Cambiare soltanto la
    // versione di una cache compatta lascerebbe record illeggibili in v20.
    QByteArray fullCache;
    QDataStream out(&fullCache, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_6_0);
    out << sourceHash << definitionHash << tag << quint32(20) << quint32(adjacent.extrusions().size());
    SnapshotChunkWriter chunks(out);
    for (const auto &step : adjacent.extrusions()) {
        require(bool(step.forgeBody), "geometria completa per la cache 20");
        const auto body = Kernel::writeBodyBinary(*step.forgeBody);
        out << quint8(1) << step.error;
        chunks.write(QByteArray(body.data(), qsizetype(body.size())));
        out << quint8(0); // senza mesh
        chunks.write({}); // senza genealogia dichiarata
    }
    out << quint32(0); // nessun risultato soppresso
    require(out.status() == QDataStream::Ok, "codifica della cache 20");
    const auto legacyBytes = bytes.left(cacheOffset) + testDocumentCompress(fullCache, bytes);
    require(file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(legacyBytes) == legacyBytes.size(),
            "prepara la cache storica dei raccordi");
    file.close();
    DocumentState legacy;
    require(loadDocumentFile(cachedPath, legacy).isEmpty() && legacy.extrusions[0].cachedGeometry
            && legacy.extrusions[1].cachedGeometry && !legacy.extrusions[2].cachedGeometry,
            "la migrazione rigenera solo il raccordo con un possibile tappo nel bordo");

    std::cout << "PASS raccordo: apertura, anteprima, riuso, riordino e rollback" << std::endl;
}

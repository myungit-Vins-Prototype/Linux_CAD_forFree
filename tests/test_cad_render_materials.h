// Incluso nel friend ViewportInteractionTest.
static void cadRenderMaterials(bool native) {
    using namespace ForgeCad;
    PdfWindow window;
    auto *view = window.viewport_;
    PrimitiveParameters shape;
    shape.kind = PrimitiveKind::Sphere;
    shape.size[0] = 4.0;
    shape.origin[0] = -5.0;
    shape.origin[2] = 4.0;
    require(view->createPrimitive(shape, QStringLiteral("Acciaio")).isEmpty(), "primo corpo CAD");
    shape.origin[0] = 5.0;
    require(view->createPrimitive(shape, QStringLiteral("Alluminio")).isEmpty(), "secondo corpo CAD");
    require(view->modelBodies().size() == 2, "due corpi logici indipendenti");
    auto bodies = view->modelBodies();
    bodies[0].renderMaterial = {QColor(210, 218, 228), .92, .13, 1, RenderMaterial::PolishedSteel};
    bodies[1].renderMaterial = {QColor(228, 213, 184), .76, .46, .71, RenderMaterial::SatinAluminum};
    require(view->setRenderMaterials(bodies).isEmpty(), "applicazione dei due materiali");
    view->undo();
    require(view->modelBodies()[0].renderMaterial == RenderMaterial{}, "Undo ripristina il materiale precedente");
    view->redo();
    require(view->modelBodies()[1].renderMaterial == bodies[1].renderMaterial, "Redo ripristina i parametri");
    RenderSceneAssets scene;
    scene.floor = native;
    scene.floorColor = QColor(164, 119, 88);
    QBuffer imageBuffer(&scene.background);
    require(imageBuffer.open(QIODevice::WriteOnly), "buffer dello sfondo");
    QImage background(32, 16, QImage::Format_RGB32);
    background.fill(QColor(21, 143, 67));
    require(background.save(&imageBuffer, "PNG"), "sfondo PNG di prova");
    bodies[0].renderMaterial.texture = {scene.background, QStringLiteral("Verde.png"), 2.f, .25f};
    require(view->setRenderMaterials(bodies).isEmpty(), "texture distinta per il primo corpo");
    scene.floorOffset = {1, 2, 0};
    scene.floorRotation = {-5, 0, 0};
    scene.backgroundName = QStringLiteral("Studio verde.png");
    scene.environmentName = QStringLiteral("Riflesso rosso.hdr");
    scene.environment = QByteArray("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 4 +X 8\n");
    for (int row = 0; row < 4; ++row) {
        scene.environment.append(QByteArray::fromHex("02020008"));
        scene.environment.append(QByteArray::fromHex("88908805880a8882"));
    }
    const auto exr = qEnvironmentVariable("FORGECAD_TEST_ENVIRONMENT_EXR");
    if (!exr.isEmpty()) {
        QFile file(exr);
        require(file.open(QIODevice::ReadOnly), "HDRI OpenEXR di prova");
        scene.environment = file.readAll();
        scene.environmentName = QStringLiteral("Riflesso rosso.exr");
    }
    scene.environmentIntensity = .65f;
    view->setRenderAssets(scene);
    QTemporaryDir directory;
    const auto path = directory.filePath(QStringLiteral("Materiali.prt"));
    require(saveDocumentFile(path, view->documentState()).isEmpty(), "salvataggio dei materiali nel CAD");
    DocumentState saved;
    require(loadDocumentFile(path, saved).isEmpty() && saved.modelBodies.size() == bodies.size(), "riapertura CAD");
    for (qsizetype i = 0; i < bodies.size(); ++i)
        require(saved.modelBodies[i].id == bodies[i].id && saved.modelBodies[i].renderMaterial == bodies[i].renderMaterial,
                "materiale, texture e displacement seguono l’ID del corpo nel file");
    require(saved.renderAssets == scene, "sfondo, HDRI, intensità e posa del pavimento conservati nel .prt");
    auto lit = saved;
    lit.renderAssets.lights = view->copyModelLights();
    lit.renderAssets.lights->append(view->newRenderLight(true, true));
    lit.renderAssets.lights->last().orientation = QQuaternion::fromEulerAngles(35, 18, 27);
    lit.renderAssets.lights->last().color = QColor(93, 186, 212);
    lit.renderAssets.lights->last().intensity = 4.25f;
    lit.renderAssets.lights->last().enabled = false;
    const auto litPath = directory.filePath(QStringLiteral("Luci.prt"));
    DocumentState reloaded;
    require(saveDocumentFile(litPath, lit).isEmpty() && loadDocumentFile(litPath, reloaded).isEmpty()
            && reloaded.renderAssets == lit.renderAssets, "posizione, posa e parametri di tutte le lampade nel .prt");
    lit.renderAssets.lights->clear();
    require(saveDocumentFile(litPath, lit).isEmpty() && loadDocumentFile(litPath, reloaded).isEmpty()
            && reloaded.renderAssets.lights && reloaded.renderAssets.lights->isEmpty(),
            "un elenco di lampade volutamente vuoto resta vuoto nel .prt");
    auto damaged = bodies;
    damaged[1].renderMaterial.roughness = 1.01;
    require(!view->setRenderMaterials(damaged).isEmpty(), "valori fuori intervallo respinti");
    if (!native) return;

    view->loadDocument(std::move(saved));
    view->setViewPreset(4);
    window.resize(1600, 900);
    window.show();
    view->fitAll();
    auto *render = window.findChild<QAction *>(QStringLiteral("bgfxCadRenderAction"));
    auto *edit = window.findChild<QAction *>(QStringLiteral("bgfxCadMaterialsAction"));
    require(render && render->isEnabled() && edit, "Rendering e Materiali disponibili nel menu bgfx");
    auto *renderMenu = window.findChild<QMenu *>(QStringLiteral("cadRenderingMenu"));
    require(dynamic_cast<CadMenu *>(renderMenu), "Rendering usa il menu personalizzato del tema");
    window.activateWindow();
    QApplication::processEvents();
    const auto press = [&](Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QKeyEvent event(QEvent::KeyPress, key, modifiers);
        QApplication::sendEvent(window.windowHandle(), &event);
    };
    view->setFocus();
    const auto initialView = view->sceneModelViewMatrix();
    press(Qt::Key_Right);
    require(view->sceneModelViewMatrix() == initialView, "le frecce mantengono il comportamento CAD fuori da Vista rendering");
    auto modelingLights = view->sceneLights();
    modelingLights[0].intensity = 1.7f;
    modelingLights[0].color = QColor(235, 190, 163);
    view->setSceneLights(modelingLights);
    const auto initialLights = view->copyModelLights();
    view->clearFocus();
    render->trigger();
    scene.lights = initialLights;
    require(view->renderAssets().lights == scene.lights && initialLights[0].intensity == 1.7f
            && initialLights[0].color == QColor(235, 190, 163), "la prima apertura copia il preset CAD attivo");
    require(render->isChecked() && window.focusWidget() == view, "Vista rendering attiva i comandi da tastiera nel viewport");
    press(Qt::Key_Right);
    const auto yawed = view->sceneModelViewMatrix();
    require(yawed != initialView, "la freccia destra ruota la camera");
    press(Qt::Key_Up, Qt::ShiftModifier);
    require(view->sceneModelViewMatrix() == yawed, "la rotazione non intercetta i tasti con modificatori");
    press(Qt::Key_K);
    const auto pitched = view->sceneModelViewMatrix();
    require(pitched != yawed && view->buildRhiFrame().view == pitched, "IJKL ruota la camera della scena bgfx");
    require(view->buildRhiFrame().renderAssets.lights == scene.lights, "ruotare la camera non sposta le sorgenti salvate");
    view->setViewPreset(4);
    view->fitAll();
    const auto capture = [&] {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 280) {
            QApplication::processEvents();
            QThread::msleep(8);
        }
        const auto image = view->grabFramebuffer();
        require(view->directSurface_ && view->isValid() && !image.isNull(), "frame nativo della scena CAD in bgfx");
        return image;
    };
    const auto renderMeshes = [&] {
        using Pass = ForgeCad::Gui::RhiViewportFrame::Pass;
        return view->buildRhiFrame().geometry[size_t(Pass::Faces)];
    };
    const auto displaced = renderMeshes();
    auto flat = bodies;
    flat[0].renderMaterial.texture.displacement = 0;
    require(view->setRenderMaterials(flat).isEmpty(), "displacement disattivabile");
    const auto original = renderMeshes();
    require(displaced.size() == 2 && original.size() == 2, "due mesh nel pacchetto della scena bgfx");
    const auto displacedMesh = displaced.front().pack();
    const auto originalMesh = original.front().pack();
    require(displaced.front().key.heightMap && !original.front().key.heightMap
            && displacedMesh.size() > originalMesh.size()
            && displacedMesh.front().position != originalMesh.front().position,
            "il rilievo suddivide e sposta i vertici della mesh di rendering");
    require(displaced[1].key == original[1].key, "displacement limitato al materiale del corpo selezionato");
    require(view->setRenderMaterials(bodies).isEmpty(), "ripristino displacement per l’anteprima bgfx");
    const auto withFloor = capture();
    auto plain = bodies;
    plain[0].renderMaterial.texture = {};
    require(view->setRenderMaterials(plain).isEmpty() && capture() != withFloor,
            "la texture del primo corpo compare nella vista bgfx");
    require(view->setRenderMaterials(bodies).isEmpty(), "ripristino della texture");
    const auto backdrop = withFloor.pixelColor(5, 5);
    require(backdrop.green() > 125 && backdrop.red() < 40, "lo sfondo incorporato appare nel frame bgfx");
    auto assets = view->renderAssets();
    assets.floor = false;
    view->setRenderAssets(assets);
    const auto withoutFloor = capture();
    require(withFloor.size() == withoutFloor.size() && withFloor != withoutFloor, "il pavimento riceve ombre sulla foto");
    assets.floor = true;
    assets.environment.clear();
    view->setRenderAssets(assets);
    const auto studio = capture();
    require(studio != withFloor && studio.pixelColor(5, 5) == backdrop,
            "sostituire l’HDRI cambia i riflessi e conserva lo sfondo");
    auto dimmed = scene;
    dimmed.environmentIntensity = .15f;
    view->setRenderAssets(dimmed);
    const auto dimmedFrame = capture();
    require(dimmedFrame != withFloor && dimmedFrame.pixelColor(5, 5) == backdrop,
            "l’intensità HDRI cambia i riflessi e conserva lo sfondo nel viewport");
    view->setRenderAssets(scene);
    auto disabledModel = modelingLights;
    for (auto &light : disabledModel) light.enabled = false;
    view->setSceneLights(disabledModel);
    require(capture() == withFloor, "modificare le luci CAD non cambia il frame di rendering");
    view->setSceneLights(modelingLights);
    auto dark = scene;
    for (auto &light : *dark.lights) light.enabled = false;
    view->setRenderAssets(dark);
    const auto unlit = capture();
    require(unlit != withFloor, "le luci di rendering controllano l’illuminazione bgfx");
    dark.lights->append(view->newRenderLight(true, false));
    dark.lights->last().color = QColor(42, 127, 245);
    dark.lights->last().intensity = 3.f;
    view->setRenderAssets(dark);
    require(capture() != unlit, "una terza lampada raggiunge il materiale PBR nel viewport");
    view->setRenderAssets(scene);

    auto *editLights = window.findChild<QAction *>(QStringLiteral("bgfxRenderSceneLightsAction"));
    require(editLights, "voce Luci di scena nel menu Rendering");
    bool dragged = false, removed = false;
    QTimer::singleShot(0, &window, [&] {
        auto *panel = view->findChild<QDialog *>(QStringLiteral("renderLightsDialog"));
        if (!panel) return;
        auto *selector = panel->findChild<QComboBox *>(QStringLiteral("renderLightSelector"));
        auto *remove = panel->findChild<QPushButton *>(QStringLiteral("removeRenderLight"));
        QAction *fill = nullptr;
        for (auto *action : panel->findChildren<QAction *>()) {
            if (action->text() == QStringLiteral("Luce di riempimento")) fill = action;
        }
        auto *apply = panel->findChild<QDialogButtonBox *>();
        if (selector && remove && fill && apply && selector->count() == 2) {
            remove->click();
            removed = selector->count() == 1 && view->renderAssetDraft_->lights->size() == 1;
            fill->trigger();
            fill->trigger();
            const auto before = view->renderAssetDraft_->lights->last().position;
            const auto handle = view->renderLightHandle(before);
            const auto send = [&](QEvent::Type type, QPointF point, Qt::MouseButton button, Qt::MouseButtons buttons) {
                QMouseEvent event(type, point, view->mapToGlobal(point), button, buttons, Qt::NoModifier);
                QApplication::sendEvent(view, &event);
            };
            const auto drop = handle + QPointF(-32, 24);
            send(QEvent::MouseButtonPress, handle, Qt::LeftButton, Qt::LeftButton);
            send(QEvent::MouseMove, drop, Qt::NoButton, Qt::LeftButton);
            send(QEvent::MouseButtonRelease, drop, Qt::LeftButton, Qt::NoButton);
            const auto moved = view->renderAssetDraft_->lights->last().position;
            dragged = selector->count() == 3 && moved != before && view->renderAssets() == scene
                && QLineF(view->renderLightHandle(moved), drop).length() < 1.;
            apply->button(QDialogButtonBox::Ok)->click();
        } else panel->reject();
    });
    editLights->trigger();
    require(dragged && removed && view->renderAssets().lights->size() == 3 && !view->renderAssetDraft_
            && !view->property("renderLightGuideIndex").isValid(), "aggiunta, rimozione e trascinamento confermati senza lasciare la bozza");
    view->undo();
    require(view->renderAssets() == scene, "Undo ripristina le lampade di rendering");
    assets = scene;
    assets.background.clear();
    view->setRenderAssets(assets);
    const auto coloredFloor = capture();
    assets.floorColor = QColor(37, 89, 180);
    view->setRenderAssets(assets);
    require(capture() != coloredFloor, "il colore del pavimento modifica il frame");
    view->setRenderAssets(scene);
    auto *editFloor = window.findChild<QAction *>(QStringLiteral("bgfxRenderFloorPoseAction"));
    require(editFloor, "posizione e orientamento del pavimento nel menu Rendering");
    bool floorEdited = false;
    QTimer::singleShot(0, &window, [&] {
        auto *panel = view->findChild<QDialog *>(QStringLiteral("renderFloorDialog"));
        if (!panel) return;
        auto *yUp = panel->findChild<QPushButton *>(QStringLiteral("renderFloorYUp"));
        auto *offset = panel->findChild<QDoubleSpinBox *>(QStringLiteral("renderFloorOffsetY"));
        auto *apply = panel->findChild<QDialogButtonBox *>();
        if (yUp && offset && apply) {
            yUp->click();
            offset->setValue(3);
            floorEdited = view->renderAssets() == scene && view->renderAssetDraft_
                && view->renderAssetDraft_->floorOffset.y() == 3 && view->renderAssetDraft_->floorRotation.x() == -90;
            apply->button(QDialogButtonBox::Ok)->click();
        } else panel->reject();
    });
    editFloor->trigger();
    require(floorEdited && view->renderAssets().floorRotation.x() == -90
            && view->renderAssets().floorOffset.y() == 3 && !view->renderAssetDraft_,
            "Y verso l’alto e spostamento confermati senza lasciare la bozza");
    view->setRenderAssets(scene);
    auto *editImages = window.findChild<QAction *>(QStringLiteral("bgfxRenderSceneImagesAction"));
    require(editImages, "voce Sfondo e HDRI nel menu Rendering");
    bool labelsRestored = false;
    QTimer::singleShot(0, &window, [&] {
        auto *panel = view->findChild<QDialog *>(QStringLiteral("renderSceneImagesDialog"));
        if (!panel) return;
        bool backgroundFound = false, environmentFound = false;
        for (const auto *label : panel->findChildren<QLabel *>()) {
            backgroundFound |= label->text() == scene.backgroundName;
            environmentFound |= label->text() == scene.environmentName;
        }
        auto *intensity = panel->findChild<QDoubleSpinBox *>(QStringLiteral("renderHdriIntensity"));
        labelsRestored = backgroundFound && environmentFound && intensity
            && std::abs(intensity->value() - 65.) < .01;
        panel->reject();
    });
    editImages->trigger();
    require(labelsRestored && view->renderAssets() == scene, "il pannello indica le due risorse del documento");
    const auto screenshot = qEnvironmentVariable("FORGECAD_CAD_RENDER_SCREENSHOT");
    if (!screenshot.isEmpty()) require(capture().save(screenshot), "immagine di verifica del rendering CAD");

    std::exception_ptr failure;
    bool edited = false;
    QTimer::singleShot(0, &window, [&] {
        auto *panel = view->findChild<QDialog *>(QStringLiteral("renderMaterialDialog"));
        try {
            require(panel, "pannello materiali dei corpi aperto");
            auto *choice = panel->findChild<QComboBox *>(QStringLiteral("renderMaterialBody"));
            auto *roughness = panel->findChild<QDoubleSpinBox *>(QStringLiteral("renderMaterialRoughness"));
            auto *displacement = panel->findChild<QDoubleSpinBox *>(QStringLiteral("renderMaterialDisplacement"));
            auto *buttons = panel->findChild<QDialogButtonBox *>();
            require(choice && choice->count() == 2 && roughness && displacement && buttons, "controlli per entrambi i corpi");
            choice->setCurrentIndex(0);
            require(displacement->isEnabled() && displacement->value() == .25, "editor ricarica il displacement dal file");
            choice->setCurrentIndex(1);
            require(roughness->value() == 46 && !displacement->isEnabled(), "editor ricarica i valori per corpo");
            roughness->setValue(57);
            require(view->modelBodies()[1].renderMaterial.roughness == .46, "anteprima non scrive prima di Conferma");
            edited = true;
            buttons->button(QDialogButtonBox::Ok)->click();
        } catch (...) {
            failure = std::current_exception();
            if (panel) panel->reject();
        }
    });
    edit->trigger();
    if (failure) std::rethrow_exception(failure);
    require(edited && view->modelBodies()[0].renderMaterial == bodies[0].renderMaterial
            && view->modelBodies()[1].renderMaterial.roughness == .57, "la modifica agisce solo sul corpo selezionato");

    shape.kind = PrimitiveKind::Box;
    shape.size[0] = 18.; shape.size[1] = 9.; shape.size[2] = 6.;
    shape.origin[0] = 15.; shape.origin[1] = 10.; shape.origin[2] = 2.;
    require(view->createPrimitive(shape, QStringLiteral("Provino a spigoli vivi")).isEmpty(), "provino di displacement");
    const auto coarseMeshes = renderMeshes();
    require(coarseMeshes.size() == 3, "tre mesh nel provino bgfx");
    const auto coarse = coarseMeshes.back().pack();
    auto sample = view->modelBodies();
    sample.back().renderMaterial.texture = {scene.background, QStringLiteral("Verde.png"), 4.f, .75f};
    require(view->setRenderMaterials(sample).isEmpty(), "rilievo sul provino a spigoli vivi");
    const auto fineMeshes = renderMeshes();
    require(fineMeshes.size() == 3 && fineMeshes.back().key.heightMap, "mesh del provino con displacement");
    const auto fine = fineMeshes.back().pack();
    const auto longestEdge = [](const auto &mesh) {
        float length = 0;
        for (qsizetype i = 0; i + 2 < mesh.size(); i += 3) for (int j = 0; j < 3; ++j)
            length = std::max(length, (mesh[i + j].position - mesh[i + (j + 1) % 3].position).length());
        return length;
    };
    require(fine.size() > coarse.size() && longestEdge(fine) < .35f * longestEdge(coarse),
            "suddivisione adattiva riduce gli spigoli dei triangoli lunghi");
    QVector3D low = coarse.front().position, high = low;
    for (const auto &v : coarse) for (int axis = 0; axis < 3; ++axis) {
        low[axis] = std::min(low[axis], v.position[axis]);
        high[axis] = std::max(high[axis], v.position[axis]);
    }
    for (int corner = 0; corner < 8; ++corner) {
        const QVector3D position(corner & 1 ? high.x() : low.x(), corner & 2 ? high.y() : low.y(),
                                 corner & 4 ? high.z() : low.z());
        require(std::any_of(fine.cbegin(), fine.cend(), [&](const auto &v) {
            return (v.position - position).lengthSquared() < 1.e-8f;
        }), "gli angoli CAD rimangono esatti col rilievo attivo");
    }
    const auto key = [](const QVector3D &v) {
        return QStringLiteral("%1/%2/%3").arg(qRound64(v.x() * 1.e5)).arg(qRound64(v.y() * 1.e5)).arg(qRound64(v.z() * 1.e5));
    };
    QHash<QString, int> incidences;
    for (qsizetype i = 0; i + 2 < fine.size(); i += 3) for (int j = 0; j < 3; ++j) {
        const auto a = key(fine[i + j].position), b = key(fine[i + (j + 1) % 3].position);
        ++incidences[a < b ? a + '|' + b : b + '|' + a];
    }
    require(std::all_of(incidences.cbegin(), incidences.cend(), [](int count) { return count == 2; }),
            "lo stesso segmento è condiviso dalle facce adiacenti, anche dopo il displacement");

    view->setHistoryPosition(2);
    require(view->storyboardBodyIndices(view->storyboardRoots()) == QVector<int>({0, 1}),
            "Corpi esclude il risultato oltre il cursore della storia");
    view->setHistoryPosition(view->extrusions().size());
    require(view->createBoolean(::BooleanOperation::Union, 1, {2}, QStringLiteral("Unione per i materiali")).isEmpty(),
            "la booleana assorbe il terzo corpo nella storia");
    window.rebuildModelTree();
    const auto groups = window.modelTree_->findItems(QStringLiteral("Corpi"), Qt::MatchExactly);
    require(groups.size() == 1 && groups.front()->childCount() == 2 && view->modelBodies().size() == 3,
            "il corpo consumato resta nel modello, ma sparisce dal gruppo Corpi");
    view->setViewPreset(0);
    view->fitAll();
    view->selectObject(SceneObjectKind::Extrusion, view->modelBodyTip(0), true);
    bool picked = false;
    QTimer::singleShot(0, &window, [&] {
        auto *panel = view->findChild<QDialog *>(QStringLiteral("renderMaterialDialog"));
        try {
            require(panel, "editor materiali dopo l’unione");
            auto *choice = panel->findChild<QComboBox *>(QStringLiteral("renderMaterialBody"));
            auto *pick = panel->findChild<QPushButton *>(QStringLiteral("pickRenderMaterialBody"));
            require(choice && pick && choice->count() == 2 && choice->findData(2) < 0,
                    "l’elenco dei materiali esclude l’operando consumato");
            require(choice->currentData().toInt() == 0, "l’editor riprende il corpo selezionato");
            pick->click();
            require(pick->isChecked() && view->referencePicking(), "Scegli nella vista attiva il picker di facce");
            const QPointF point = view->projectWorldPoint({24, 14.5f, 5});
            GeometryRef face;
            require(view->pickReference(point.toPoint(), face) && face.index == view->modelBodyTip(1),
                    qPrintable(QStringLiteral("Il raggio di prova colpisce il risultato della booleana (%1, %2; faccia %3)")
                               .arg(point.x()).arg(point.y()).arg(face.index)));
            QMouseEvent press(QEvent::MouseButtonPress, point, view->mapToGlobal(point),
                              Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(view, &press);
            QMouseEvent release(QEvent::MouseButtonRelease, point, view->mapToGlobal(point),
                                Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(view, &release);
            require(choice->currentData().toInt() == 1 && !pick->isChecked() && !view->referencePicking(),
                    qPrintable(QStringLiteral("Il clic sceglie il corpo risultato della booleana (%1, picker %2)")
                               .arg(choice->currentData().toInt()).arg(view->referencePicking())));
            pick->click();
            picked = true;
        } catch (...) {
            failure = std::current_exception();
        }
        if (panel) panel->reject();
    });
    edit->trigger();
    if (failure) std::rethrow_exception(failure);
    require(picked && !view->referencePicking() && !view->refPickFinished_,
            "chiudere l’editor durante la scelta disarma il picker");
}

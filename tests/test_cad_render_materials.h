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
    bodies[0].renderMaterial.texture = {scene.background, QStringLiteral("Verde.png"), 2.f};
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
    view->setRenderAssets(scene);
    QTemporaryDir directory;
    const auto path = directory.filePath(QStringLiteral("Materiali.prt"));
    require(saveDocumentFile(path, view->documentState()).isEmpty(), "salvataggio dei materiali nel CAD");
    DocumentState saved;
    require(loadDocumentFile(path, saved).isEmpty() && saved.modelBodies.size() == bodies.size(), "riapertura CAD");
    for (qsizetype i = 0; i < bodies.size(); ++i)
        require(saved.modelBodies[i].id == bodies[i].id && saved.modelBodies[i].renderMaterial == bodies[i].renderMaterial,
                "colore, texture, metallicità, rugosità e trasparenza seguono l'ID del corpo nel file");
    require(saved.renderAssets == scene, "sfondo, HDRI e posa del pavimento conservati nel .prt");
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
    view->clearFocus();
    render->trigger();
    require(render->isChecked() && window.focusWidget() == view, "Vista rendering attiva i comandi da tastiera nel viewport");
    press(Qt::Key_Right);
    const auto yawed = view->sceneModelViewMatrix();
    require(yawed != initialView, "la freccia destra ruota la camera");
    press(Qt::Key_Up, Qt::ShiftModifier);
    require(view->sceneModelViewMatrix() == yawed, "la rotazione non intercetta i tasti con modificatori");
    press(Qt::Key_K);
    const auto pitched = view->sceneModelViewMatrix();
    require(pitched != yawed && view->buildRhiFrame().view == pitched, "IJKL ruota la camera della scena bgfx");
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
    view->setRenderAssets(scene);
    const auto originalLights = view->sceneLights();
    auto disabledLights = originalLights;
    for (auto &light : disabledLights) light.enabled = false;
    view->setSceneLights(disabledLights);
    require(capture() != withFloor, "le luci di scena controllano l’illuminazione nel renderer bgfx");
    auto modifiedLights = originalLights;
    modifiedLights[0].offset.setX(-modifiedLights[0].offset.x() - 0.4f);
    modifiedLights[0].color = QColor(42, 127, 245);
    view->setSceneLights(modifiedLights);
    require(capture() != withFloor, "posizione e colore della lampada arrivano al materiale PBR");
    view->setSceneLights(originalLights);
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
        labelsRestored = backgroundFound && environmentFound;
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
            auto *buttons = panel->findChild<QDialogButtonBox *>();
            require(choice && choice->count() == 2 && roughness && buttons, "controlli per entrambi i corpi");
            choice->setCurrentIndex(1);
            require(roughness->value() == 46, "editor ricarica la rugosità dal file");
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
}

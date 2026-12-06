// Incluso nel friend ViewportInteractionTest.
static void sceneLightingEditor(bool native) {
    using namespace ForgeCad;
    PdfWindow window;
    auto *view = window.viewport_;
    auto *edit = window.findChild<QAction *>(QStringLiteral("sceneLightingEditorAction"));
    require(view && edit, "editor luci disponibile nel menu della vista");
    auto *menu = qobject_cast<QMenu *>(edit->parent());
    require(menu && menu->title() == QStringLiteral("Luci scena"), "editor nel menu Luci scena");
    QAction *inspection = nullptr;
    for (auto *action : menu->actions())
        if (action->text() == QStringLiteral("Ispezione")) inspection = action;
    require(inspection, "preset Ispezione disponibile");
    inspection->trigger();
    require(inspection->isChecked() && view->lightingPreset() == 2, "attivazione e spunta del preset Ispezione");
    const auto original = view->sceneLights();
    require(original[0].size.height() > 5 * original[0].size.width()
        && original[1].size.height() > 5 * original[1].size.width(), "due sorgenti rettangolari allungate");

    const auto annotations = [&] {
        QImage image(view->size(), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter paint(&image);
        view->drawViewportAnnotations(paint);
        return image;
    };
    const auto withoutGuide = annotations();
    const QString firstName = QStringLiteral("Ispezione / due sorgenti");
    const QString secondName = QStringLiteral("Riflesso più stretto");
    for (bool confirm : {false, true}) {
        std::exception_ptr failure;
        bool inspected = false;
        QTimer::singleShot(0, &window, [&] {
            auto *panel = window.findChild<QDialog *>(QStringLiteral("sceneLightingDialog"));
            try {
                require(panel, "pannello luci aperto");
                auto *x = panel->findChild<QDoubleSpinBox *>(QStringLiteral("sceneLightX"));
                auto *intensity = panel->findChild<QDoubleSpinBox *>(QStringLiteral("sceneLightIntensity"));
                auto *width = panel->findChild<QDoubleSpinBox *>(QStringLiteral("sceneLightWidth"));
                auto *choice = panel->findChild<QComboBox *>(QStringLiteral("sceneLightChoice"));
                auto *enabled = panel->findChild<QCheckBox *>(QStringLiteral("sceneLightEnabled"));
                auto *color = panel->findChild<QPushButton *>(QStringLiteral("sceneLightColor"));
                auto *buttons = panel->findChild<QDialogButtonBox *>();
                auto *configurations = panel->findChild<QComboBox *>(QStringLiteral("sceneLightConfigurations"));
                auto *saveAs = panel->findChild<QPushButton *>(QStringLiteral("sceneLightSaveAs"));
                require(x && intensity && width && choice && enabled && color && buttons && configurations && saveAs,
                    "posizione, intensità, colore, dimensioni e scelta sorgente");
                const auto before = view->sceneLighting(QMatrix4x4());
                const auto beforeGuide = annotations();
                require(view->property("sceneLightGuideIndex").isValid() && beforeGuide != withoutGuide,
                    "l'editor mostra nel viewport la posizione della lampada scelta");
                x->setValue(0.75);
                require(annotations() != beforeGuide, "la guida segue lo spostamento X in anteprima");
                intensity->setValue(42);
                width->setValue(.6);
                choice->setCurrentIndex(1);
                require(view->property("sceneLightGuideIndex").toInt() == 1, "il viewport indica la seconda lampada selezionata");
                enabled->setChecked(false);
                const auto after = view->sceneLighting(QMatrix4x4());
                require(after.positions[0].x() > before.positions[0].x() && after.colors[0].x() < before.colors[0].x()
                    && after.rectangles[0].x() > before.rectangles[0].x() && !after.enabled[1],
                    "posizione, intensità, dimensioni e accensione passano al renderer durante la modifica");
                require(view->sceneLights()[0].offset.x() == .75f && view->sceneLights()[1].offset == original[1].offset,
                    "la seconda luce conserva i propri parametri");
                if (!confirm) {
                    const auto save = [&](const QString &name) {
                        QTimer::singleShot(0, panel, [panel, name] {
                            auto *input = panel->findChild<QInputDialog *>();
                            if (!input) return;
                            input->setTextValue(name);
                            input->accept();
                        });
                        saveAs->click();
                        require(configurations->currentText() == name, "il salvataggio seleziona il nome appena creato");
                    };
                    save(firstName);
                    choice->setCurrentIndex(0);
                    x->setValue(-.55);
                    width->setValue(.28);
                    save(secondName);
                } else {
                    const auto recall = [&](const QString &name) {
                        const int index = configurations->findText(name);
                        require(index > 0, "configurazione salvata disponibile alla riapertura");
                        configurations->setCurrentIndex(index);
                        configurations->activated(index);
                    };
                    recall(secondName);
                    require(view->sceneLights()[0].offset.x() == -.55f && view->sceneLights()[0].size.width() == .28,
                            "la seconda configurazione richiama la propria posizione e larghezza");
                    recall(firstName);
                    require(view->sceneLights()[0].offset.x() == .75f && view->sceneLights()[0].size.width() == .6
                            && !view->sceneLights()[1].enabled, "il salvataggio ripristina entrambe le lampade");
                    require(!QSettings().contains(QStringLiteral("interface/sceneLights/2/0/x")),
                            "il richiamo è temporaneo fino alla conferma");
                    choice->setCurrentIndex(0);
                    QTimer::singleShot(0, panel, [panel] {
                        auto *picker = panel->findChild<QColorDialog *>();
                        if (!picker) return;
                        picker->setCurrentColor(QColor(241, 53, 26));
                        picker->accept();
                    });
                    color->click();
                    require(view->sceneLights()[0].color == QColor(241, 53, 26), "anteprima colore dopo la scelta");
                }
                inspected = true;
                buttons->button(confirm ? QDialogButtonBox::Ok : QDialogButtonBox::Cancel)->click();
            } catch (...) {
                failure = std::current_exception();
                if (panel) panel->reject();
            }
        });
        edit->trigger();
        if (failure) std::rethrow_exception(failure);
        require(inspected && !view->property("sceneLightGuideIndex").isValid(),
                "la guida scompare quando si chiude il pannello");
        QSettings settings;
        if (!confirm) {
            require(view->sceneLights()[0].offset == original[0].offset && view->sceneLights()[1].enabled
                && !settings.contains(QStringLiteral("interface/sceneLights/2/0/x")),
                "Annulla ripristina i riflessi e non registra le modifiche");
        } else {
            const auto saved = loadSceneLights(settings, 2);
            require(saved[0].offset.x() == .75f && std::abs(saved[0].intensity - .42f) < 1e-6f
                && saved[0].color == QColor(241, 53, 26) && !saved[1].enabled,
                "Conferma conserva posizione, intensità, colore e accensione");
            CadViewport reloaded;
            reloaded.setLightingPreset(2);
            require(reloaded.sceneLights()[0].color == saved[0].color
                && reloaded.sceneLights()[0].size == saved[0].size,
                "un'altra vista ricarica il preset personalizzato");
            reloaded.setLightingPreset(0);
            require(reloaded.sceneLights()[0].offset == defaultSceneLights(0)[0].offset
                && reloaded.sceneLighting(QMatrix4x4()).rectangles[0].isNull(), "Studio conserva luci puntiformi e regolazioni proprie");
        }
    }

    if (!native) return;
    PrimitiveParameters box;
    box.size[0] = box.size[1] = 12.0;
    box.size[2] = 1.0;
    box.origin[0] = box.origin[1] = -6.0;
    box.origin[2] = -1.0;
    require(view->createPrimitive(box, QStringLiteral("Piastra")).isEmpty(), "piastra per controllare i riflessi");
    view->setReferencePlanesVisible(false);
    view->setGridVisible(false);
    view->setAxesVisible(false);
    view->setDisplayMode(1);
    view->setViewNormal(0);
    window.resize(1150, 850);
    window.show();
    view->fitAll();
    QApplication::processEvents();

    const auto requested = qEnvironmentVariable("FORGECAD_RENDERER");
    if (requested == QStringLiteral("opengl")) require(view->context(), "contesto OpenGL attivo");
    if (requested == QStringLiteral("vulkan")) require(view->rhiSurface_, "backend QRhi Vulkan attivo");
    if (requested == QStringLiteral("bgfx-vulkan")) require(view->directSurface_, "backend bgfx Vulkan attivo");
    auto lights = defaultSceneLights(2);
    lights[0] = {{-.30f, 0, 2}, QColor(255, 63, 31), .76f, true, {.26, 1.3}};
    lights[1].enabled = false;
    const auto capture = [&] {
        view->setSceneLights(lights);
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 450) {
            QApplication::processEvents();
            QThread::msleep(8);
        }
        const QImage frame = view->grabFramebuffer();
        require(!frame.isNull(), "fotogramma reale del pannello rettangolare");
        return frame;
    };
    const auto sample = [&](const QImage &frame, const QVector3D &point) {
        const auto position = view->projectWorldPoint(point);
        const QPoint pixel(qRound(position.x() * frame.width() / view->width()),
                           qRound(position.y() * frame.height() / view->height()));
        require(frame.rect().contains(pixel), "punti del riflesso nel fotogramma");
        return frame.pixelColor(pixel);
    };
    const auto first = capture();
    const float center = 0.30f * std::hypot(6.0f, std::hypot(6.0f, 0.5f));
    const auto stripe = sample(first, {-center, 0, 0});
    const auto along = sample(first, {-center, 3.0f, 0});
    const auto across = sample(first, {-center + 1.6f, 0, 0});
    require(stripe.red() > across.red() + 85 && along.red() > across.red() + 70
        && stripe.red() > stripe.green() + 70, "riflesso rosso esteso in altezza e delimitato in larghezza");
    lights[0].offset.setX(.30f);
    const auto second = capture();
    require(sample(second, {center, 0, 0}).red() > sample(second, {-center, 0, 0}).red() + 85,
        "il riflesso rettangolare segue la posizione X");
    const auto screenshot = qEnvironmentVariable("FORGECAD_SCENE_LIGHTS_SCREENSHOT");
    if (!screenshot.isEmpty()) require(second.save(screenshot), "cattura del riflesso rettangolare");
    std::cout << "PASS luci: editor, preferenze, rettangoli, colore e posizione nella vista reale" << std::endl;
}

// Prova lo stesso corpo prima e dopo il cambio di colore, senza ricaricarlo.
static void meshEdgeReview() {
    using namespace ForgeCad;
    CadViewport view;
    view.resize(800, 640);
    view.setReferencePlanesVisible(false);
    view.setGridVisible(false);
    view.setAxesVisible(false);
    view.setHiddenEdgesVisible(false);
    view.setDisplayMode(2);
    view.setAntialiasing(0);
    view.setFaceEdgeWidth(2);
    DocumentState scene;
    ExtrusionObject box;
    box.feature = BodyFeature::Primitive;
    box.primitive.size[0] = box.primitive.size[1] = 10;
    box.primitive.size[2] = 4;
    scene.extrusions = {box};
    view.loadDocument(scene);
    view.show();
    QElapsedTimer ready;
    ready.start();
    while ((!view.isValid() || view.renderedFrameSerial() == 0) && ready.elapsed() < 5000) {
        QApplication::processEvents();
        QThread::msleep(8);
    }
    require(view.isValid() && view.renderedFrameSerial() > 0, "vista nativa per la verifica dei bordi");
    if (qEnvironmentVariable("FORGECAD_RENDERER") == QStringLiteral("bgfx-vulkan"))
        require(view.bgfxSurface_, "backend Vulkan richiesto per i bordi");
    view.setViewFrame({1, 0, 0}, {0, 0, 1});
    view.camera_.autoFit_ = false;
    view.camera_.panX_ = view.camera_.panY_ = -5;
    const int model = view.modelBodyIndexForFeature(0);
    require(model >= 0, "corpo con colore modificabile");
    const auto original = view.extrusions_.at(0).display;
    for (const auto mesh : {Qt::white, Qt::black, Qt::yellow, Qt::blue}) {
        view.setModelBodyMeshColor(model, QColor(mesh));
        const auto ink = mesh == Qt::white || mesh == Qt::yellow ? QColor(45, 50, 56) : QColor(209, 232, 245);
        for (const float zoom : {16.f, 24.f}) {
            view.camera_.zoom_ = zoom;
            const float pixel = float(view.pickTolerance(1.0));
            auto display = original;
            // Una corda arretra localmente di un pixel rispetto alla faccia.
            // La seconda linea passa nettamente dietro alla stessa faccia.
            display.edges.append({{2, 6, 4}, {5, 6, 4 - pixel}, {8, 6, 4}});
            display.edges.append({{2, 3, 4 - 8 * pixel}, {8, 3, 4 - 8 * pixel}});
            view.extrusions_[0].display = display;
            const auto frame = view.grabFramebuffer();
            require(!frame.isNull(), "fotogramma per il contrasto dei bordi");
            const auto hasInk = [&](float x, float y) {
                const auto point = (view.projectWorldPoint({x, y, 4}) * view.devicePixelRatioF()).toPoint();
                for (int dy = -3; dy <= 3; ++dy) {
                    const auto c = frame.pixelColor(point.x(), point.y() + dy);
                    if (qAbs(c.red() - ink.red()) <= 5 && qAbs(c.green() - ink.green()) <= 5
                        && qAbs(c.blue() - ink.blue()) <= 5) return true;
                }
                return false;
            };
            require(hasInk(5, 10), "colore del bordo aggiornato dopo il cambio della mesh");
            for (int i = 0; i <= 20; ++i) {
                const float x = 2.5f + i * .25f;
                require(hasInk(x, 6), "bordo continuo anche dove la triangolazione lo coprirebbe");
                require(!hasInk(x, 3), "il bordo realmente coperto resta nascosto");
            }
        }
        view.extrusions_[0].display = original;
    }
}

// Nessun evento Qt fra il cambio camera e il primo controllo: la scena
// visibile è ancora quella precedente, anche su una GPU molto veloce.
static void bgfxRotationAnnotations(CadViewport &view) {
    using namespace ForgeCad;
    const auto camera = view.camera_;
    const auto selection = view.selection_;
    view.setReferencePlanesVisible(true);
    view.setAxesVisible(true);
    view.selection_ = {SceneObjectKind::Plane, 0};
    view.camera_.autoFit_ = false;
    view.camera_.zoom_ = float(3.5 * view.referencePlaneHalf(0));
    view.camera_.panX_ = view.camera_.panY_ = 0;
    view.setViewFrame({1,0,0}, {0,0,1});
    view.setSectionDragCallback([](double) {});
    view.setSection(true, {0,0,2}, {0,0,1});
    const auto overlay = [&] {
        const double scale = view.devicePixelRatioF();
        QImage image(view.size() * scale, QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(scale);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        view.annotationSurface_->render(&painter, {}, {}, QWidget::DrawChildren);
        painter.end();
        return image;
    };
    const auto check = [&](const QImage &image) {
        const auto ink = [&](QPointF position, int radius, QColor color) {
            const auto dpr = image.devicePixelRatio();
            const auto center = (position * dpr).toPoint();
            const int r = qCeil(radius * dpr);
            const auto area = QRect(center-QPoint(r,r), center+QPoint(r,r)).intersected(image.rect());
            for (int y=area.top(); y<=area.bottom(); ++y)
                for (int x=area.left(); x<=area.right(); ++x) {
                    const auto pixel = image.pixelColor(x,y);
                    if (pixel.alpha()>100 && qAbs(pixel.red()-color.red())<10 &&
                        qAbs(pixel.green()-color.green())<10 && qAbs(pixel.blue()-color.blue())<10) return true;
                }
            return false;
        };
        const auto corners = view.planeCorners(0);
        require(ink(view.projectWorldPoint(.75f*corners[0]+.25f*corners[1]), 3, Gui::kSelectionColor),
                "contorno giallo sul piano selezionato");
        const auto x = view.projectWorldPoint({float(1.1*view.axisDisplayLength()),0,0});
        require(ink(x, 10, CadViewport::axisColor(0)), "lettera X sulla proiezione dell'asse");
        require(ink(view.projectWorldPoint(view.sectionCenter()), 2, Qt::white), "gizmo sul centro della sezione");
    };
    require(!view.grabFramebuffer().isNull(), "scena 3D iniziale");
    auto previous = overlay();
    check(previous);
    for (const float angle : {25.f, -35.f, 50.f}) {
        view.camera_.yaw_ = angle;
        view.camera_.pitch_ = angle * .4f;
        view.update();
        require(overlay() == previous, "le annotazioni anticipano la rotazione della scena");
        require(!view.grabFramebuffer().isNull(), "scena 3D ruotata");
        auto current = overlay();
        require(current != previous, "annotazioni ferme dopo la rotazione");
        check(current);
        previous = std::move(current);
    }
    view.setSection(false);
    view.setSectionDragCallback({});
    view.camera_ = camera;
    view.selection_ = selection;
    view.setReferencePlanesVisible(false);
    view.setAxesVisible(false);
    view.update();
}

static void bgfxSketchStrokeReview(PdfWindow &page, PdfWindow &other) {
    using namespace ForgeCad;
    auto &view = *page.viewport_;
    auto *action = page.findChild<QAction *>(QStringLiteral("faceEdgeWidthAction"));
    require(action, "personalizzazione dello spessore dei bordi disponibile");
    const auto original = view.currentDocument();
    QSettings settings;
    const QString key = QStringLiteral("view/faceEdgeWidth");
    const QVariant savedWidth = settings.value(key);
    const int antialiasing = view.antialiasing();
    const double originalWidth = view.faceEdgeWidth();
    const bool referencePlanes = view.referencePlanesVisible(), grid = view.gridVisible(), axes = view.axesVisible();
    const bool hiddenEdges = view.hiddenEdgesVisible();
    const int displayMode = view.displayMode();
    DocumentState scene;
    SketchObject behind, onFace, nearFace;
    behind.segments = {{{2, 4}, {13, 4}}};
    onFace.segments = {{{2, 0}, {8, 0}}};
    onFace.customFrame = true;
    onFace.frame.origin[2] = 4;
    nearFace = onFace;
    nearFace.segments = {{{2, 6}, {8, 6}}};
    nearFace.frame.origin[2] = 3.995; // Simula un piccolo scarto locale della triangolazione.
    scene.sketches = {behind, onFace, nearFace};
    ExtrusionObject box, spatial;
    box.feature = BodyFeature::Primitive;
    box.primitive.size[0] = box.primitive.size[1] = 10;
    box.primitive.size[2] = 4;
    spatial.feature = BodyFeature::SpatialSketch;
    spatial.spatialSketch.entities = {{1, false, false, {{2, 7, 0}, {13, 7, 0}}, {}},
                                     {2, false, false, {{2, 2, 5}, {8, 2, 5}}, {}}};
    spatial.spatialSketch.nextId = 3;
    scene.extrusions = {box, spatial};
    view.loadDocument(scene);
    view.setReferencePlanesVisible(false);
    view.setGridVisible(false);
    view.setAxesVisible(false);
    view.setAntialiasing(0);
    view.setDisplayMode(2);
    view.setViewFrame({1, 0, 0}, {0, 0, 1});
    view.camera_.autoFit_ = false;
    view.camera_.zoom_ = 25.0;
    view.camera_.panX_ = -9.5; // Campioni fuori dalla fascia sfocata del pannello Vincoli.
    view.camera_.panY_ = -5;

    const auto countColor = [&](const QImage &frame, const QVector3D &point, const QColor &expected) {
        const double scale = frame.height() / double(view.height());
        const QPoint pixel = (view.projectWorldPoint(point) * scale).toPoint();
        int count = 0;
        for (int y = pixel.y() - qRound(10 * scale); y <= pixel.y() + qRound(10 * scale); ++y) {
            if (!frame.valid(pixel.x(), y)) continue;
            const auto color = frame.pixelColor(pixel.x(), y);
            if (qAbs(color.red() - expected.red()) <= 5 && qAbs(color.green() - expected.green()) <= 5
                && qAbs(color.blue() - expected.blue()) <= 5) ++count;
        }
        return count / scale;
    };
    for (double width : {1.0, 4.0, 6.0}) {
        bool changed = false;
        QTimer::singleShot(0, &page, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) return;
            if (auto *spin = dialog->findChild<QDoubleSpinBox *>()) {
                spin->setValue(width);
                changed = true;
                dialog->accept();
            } else {
                dialog->reject();
            }
        });
        action->trigger();
        require(changed && view.faceEdgeWidth() == width && other.viewport_->faceEdgeWidth() == width
                && settings.value(key).toDouble() == width, "spessore salvato e applicato alle schede aperte");
        view.setHiddenEdgesVisible(width == 6.0);
        const auto frame = view.grabFramebuffer();
        require(!frame.isNull(), "fotogramma bgfx per la verifica degli spessori");
        const QColor edge(209, 232, 245), line(51, 214, 255), spatialLine(255, 176, 74);
        require(qAbs(countColor(frame, {5, 10, 4}, edge) - width) <= 1.0,
                "il bordo usa lo spessore impostato in pixel logici");
        for (const QVector3D &point : {QVector3D(5, 0, 4), QVector3D(5, 6, 3.995f), QVector3D(11, 4, 0)})
            require(qAbs(countColor(frame, point, line) - (width + 1.0)) <= 1.0,
                    "schizzo 2D visibile sul bordo, vicino alla mesh e fuori dalla sagoma");
        for (const QVector3D &point : {QVector3D(5, 2, 5), QVector3D(11, 7, 0)})
            require(qAbs(countColor(frame, point, spatialLine) - (width + 1.0)) <= 1.0,
                    "schizzo 3D visibile davanti alla mesh e fuori dalla sagoma");
        require(countColor(frame, {5, 4, 0}, line) == 0.0 && countColor(frame, {5, 7, 0}, spatialLine) == 0.0,
                "la mesh nasconde i tratti 2D e 3D realmente occlusi");
        require(countColor(frame, {5, 0, 4}, edge) == 0.0, "il bordo coincidente resta sotto lo schizzo");
    }
    bgfxRotationAnnotations(view);
    const double originalOpacity = view.sketchBodyOpacity();
    view.setHiddenEdgesVisible(false);
    view.sketches_[0].visible = false; // Evita la sovrapposizione con il segmento di prova precedente.
    const int active = view.createSketch(0, QStringLiteral("Polilinea dietro il corpo"));
    view.sketches_[active].segments = {{{2, 4}, {8, 4}}, {{8, 4}, {13, 5}}};
    view.setViewFrame({1, 0, 0}, {0, 0, 1});
    view.camera_.autoFit_ = false;
    view.camera_.zoom_ = 25.0;
    view.camera_.panX_ = -9.5; // Campioni fuori dalla fascia sfocata del pannello Vincoli.
    view.camera_.panY_ = -5;
    const QColor cyan(51, 214, 255);
    // Campiona lontano da estremi e punti medi, disegnati da Qt.
    view.setSketchBodyOpacity(0.5);
    const auto transparent = view.grabFramebuffer();
    require(countColor(transparent, {4, 4, 0}, cyan) >= 6.0
            && countColor(transparent, {9, 4.2f, 0}, cyan) >= 6.0,
            "entrambi i segmenti dello schizzo attivo attraversano la faccia al 50%");
    view.setSketchBodyOpacity(1.0);
    const auto opaque = view.grabFramebuffer();
    require(countColor(opaque, {4, 4, 0}, cyan) == 0.0 && countColor(opaque, {12, 4.8f, 0}, cyan) >= 6.0,
            "il corpo opaco nasconde solo la porzione interna della polilinea");
    view.setSketchBodyOpacity(originalOpacity);
    view.loadDocument(original);
    view.setAntialiasing(antialiasing);
    view.setHiddenEdgesVisible(hiddenEdges);
    view.setReferencePlanesVisible(referencePlanes);
    view.setGridVisible(grid);
    view.setAxesVisible(axes);
    view.setDisplayMode(displayMode);
    view.setFaceEdgeWidth(originalWidth);
    other.viewport_->setFaceEdgeWidth(originalWidth);
    if (savedWidth.isValid()) settings.setValue(key, savedWidth);
    else settings.remove(key);
}

static void bgfxWorkspaceReview(const QString &backend) {
    using namespace ForgeCad;
    require(!backend.isEmpty(), "API bgfx attesa");
    const auto waitFor = [](const auto &condition) {
        QElapsedTimer timeout;
        timeout.start();
        while (!condition() && timeout.elapsed() < 5000) {
            QEventLoop events;
            QTimer::singleShot(15, &events, &QEventLoop::quit);
            events.exec();
        }
        return condition();
    };

    QTemporaryDir models;
    require(models.isValid(), "directory per i modelli di prova");
    QString firstDevice, secondDevice;
    DocumentTabsWindow host;
    auto *first = host.newModel();
    auto *second = host.newModel();
    auto &firstView = *first->viewport_;
    auto &secondView = *second->viewport_;
    firstView.setRendererCallback([&](const QString &name) { firstDevice = name; });
    secondView.setRendererCallback([&](const QString &name) { secondDevice = name; });
    host.show();
    host.resize(1450, 850);
    const auto activate = [&](PdfWindow *page) {
        auto &view = *page->viewport_;
        const auto frame = view.renderedFrameSerial();
        host.activateDocument(page);
        view.update();
        require(waitFor([&] { return host.documentTabs()->currentWidget() == page && view.isVisible()
                                   && view.renderedFrameSerial() > frame; }),
                "nuovo frame dopo il cambio scheda");
    };
    activate(first);
    activate(second);
    const QString expected = QStringLiteral("bgfx ") + backend + QStringLiteral(" |");
    require(firstDevice.startsWith(expected) && secondDevice == firstDevice,
            "entrambe le schede usano bgfx sullo stesso adattatore");
    std::cout << firstDevice.toStdString() << std::endl;
    activate(first);
    bgfxSketchStrokeReview(*first, *second);

    const auto run = [&](PdfWindow *page, PdfWindow *other, const QString &name) {
        activate(page);
        auto &view = *page->viewport_;
        SketchObject work;
        work.name = QStringLiteral("Profilo di prova");
        work.segments = {{{5, 5}, {20, 5}}, {{20, 5}, {20, 24}}, {{20, 24}, {5, 24}}, {{5, 24}, {5, 5}}};
        view.sketches_ = {work};
        view.selectSketch(0);
#ifdef FORGECAD_TEST_BGFX
        if (auto *surface = dynamic_cast<Gui::BgfxViewport *>(view.bgfxSurface_)) {
            // La seconda scheda esercita anche i marcatori memorizzati a
            // risoluzione nativa. Ripristina il profilo prima della feature.
            if (page == second) {
                for (int i = 0; i < 24; ++i) {
                    const double y = 10. + i * .35;
                    view.sketches_[0].segments.append({{6., y}, {8., y}});
                }
            }
            const auto beforeSketch = view.renderedFrameSerial();
            view.update();
            require(waitFor([&] {
                return view.renderedFrameSerial() > beforeSketch && surface->presentedAnnotations()
                    && surface->presentedAnnotations()->logicalSize == view.size();
            }), "prima scena dello schizzo");
            // Il test muove la camera direttamente. Un movimento fisico
            // del puntatore fra due acquisizioni introdurrebbe un secondo pan.
            struct IgnorePointerMotion final : QObject {
                bool eventFilter(QObject *, QEvent *event) override {
                    return event->type() == QEvent::MouseMove;
                }
            } ignorePointerMotion;
            view.installEventFilter(&ignorePointerMotion);
            const auto saved = view.camera_;
            view.camera_.zoom_ = 46.f;
            view.camera_.panX_ = -12.5f;
            view.camera_.panY_ = -14.5f;
            require(!view.grabFramebuffer().isNull(), "fotogramma iniziale dello schizzo");
            const auto aligned = [&](const QImage &image, QPointF middle) {
                const auto hasColor = [&](QPointF logical, QColor target) {
                    const auto pixel = (logical * image.devicePixelRatio()).toPoint();
                    for (int dy = -2; dy <= 2; ++dy) {
                        auto sample = pixel + QPoint(0, dy);
                        if (!image.valid(sample)) continue;
                        const auto c = image.pixelColor(sample);
                        if (qAbs(c.red()-target.red()) < 15 && qAbs(c.green()-target.green()) < 15 &&
                            qAbs(c.blue()-target.blue()) < 15) return true;
                    }
                    qWarning() << "Pan: pixel assente" << target << pixel << image.size() << image.devicePixelRatio()
                               << view.size() << surface->presentedAnnotations()->logicalSize;
                    return false;
                };
                return hasColor(middle, QColor(64,255,89)) && hasColor(middle + QPointF(20,0), QColor(51,214,255));
            };
            const auto middle = [&] { return view.projectWorldPoint(view.mapActiveSketchPoint({12.5, 5})); };
            const auto previous = middle();
            view.panning_ = true;
            view.camera_.panY_ += 5.f;
            view.update();
            require(aligned(view.grab().toImage(), previous), "nessuna annotazione anticipa la scena");
            require(waitFor([&] {
                return surface->presentedAnnotations() && surface->presentedAnnotations()->direct
                    && surface->presentedAnnotations()->logicalSize == view.size();
            }), "pan piano disegnato senza lettura GPU");
            require(surface->presentedAnnotations()->markers.batches.isEmpty() == (page != second),
                    "marcatori della scena densa associati alla scheda corretta");
            require(aligned(view.grab().toImage(), middle()), "punto medio e segmento allineati durante il pan");
            QElapsedTimer timer;
            timer.start();
            constexpr int steps = 12;
            for (int step = 0; step < steps; ++step) {
                const auto serial = view.renderedFrameSerial();
                view.camera_.panY_ += step % 2 ? -1.f : 1.f;
                view.update();
                while (view.renderedFrameSerial() == serial && timer.elapsed() < 5000)
                    QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
                require(view.renderedFrameSerial() > serial && surface->presentedAnnotations()
                        && surface->presentedAnnotations()->direct, "pan continuo senza lettura GPU");
                require(aligned(view.grab().toImage(), middle()), "punto medio e segmento durante il pan continuo");
            }
            std::cout << "Pan diretto, " << steps << " posizioni con acquisizione Qt in "
                      << timer.elapsed() << " ms" << std::endl;
            view.panning_ = false;
            view.update();
            require(waitFor([&] {
                return surface->presentedAnnotations() && !surface->presentedAnnotations()->direct
                    && surface->presentedAnnotations()->logicalSize == view.size();
            }), "ritorno alla scena GPU");
            require(aligned(view.grab().toImage(), middle()), "punto medio e segmento allineati al rilascio");

            const auto preferences = view.wheelZoom_.preferences();
            view.wheelZoom_.setPreferences({ZoomInputMode::AnimatedWheel, 1., .25});
            const QPoint anchor = view.rect().center();
            QWheelEvent wheel(anchor, view.mapToGlobal(anchor), {}, QPoint(0, 360),
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            const auto startZoom = view.camera_.zoom_;
            {
                // Impone passi deterministici lasciando libero il ciclo di paint.
                QSignalBlocker pause(view.wheelZoom_.timer());
                QApplication::sendEvent(&view, &wheel);
                view.advanceWheelZoom(.125);
                require(waitFor([&] {
                    return surface->presentedAnnotations() && surface->presentedAnnotations()->direct;
                }), "zoom animato piano senza lettura GPU");
                require(view.camera_.zoom_ < startZoom && aligned(view.grab().toImage(), middle()),
                        "segmento e punto medio nello stesso fotogramma durante lo zoom");
                view.advanceWheelZoom(.125);
            }
            require(waitFor([&] {
                return surface->presentedAnnotations() && !surface->presentedAnnotations()->direct;
            }), "ritorno alla GPU dopo lo zoom");
            require(aligned(view.grab().toImage(), middle()), "allineamento a fine zoom");
            view.wheelZoom_.setPreferences(preferences);
            if (page == second) view.sketches_[0].segments = work.segments;
            view.camera_ = saved;
            view.update();
        }
#endif
        FloatingPanel *constraints = nullptr;
        for (auto *dialog : view.findChildren<QDialog *>()) {
            if (auto *panel = dynamic_cast<FloatingPanel *>(dialog)) constraints = panel;
        }
        require(constraints && constraints->isVisible(), "Vincoli visibile nello schizzo");

        QAction *command = nullptr;
        for (auto *action : page->findChildren<QAction *>()) {
            if (action->text() == name + QStringLiteral("...")) {
                command = action;
                break;
            }
        }
        require(command && command->isEnabled(), "comando dello schizzo abilitato");
        QTimer poll, watchdog;
        QString error;
        bool confirmed = false;
        watchdog.setSingleShot(true);
        QObject::connect(&watchdog, &QTimer::timeout, &host, [&] {
            for (auto *dialog : page->findChildren<QDialog *>()) {
                if (dialog != constraints) dialog->reject();
            }
        });
        QObject::connect(&poll, &QTimer::timeout, &host, [&] {
            for (auto *opened : view.findChildren<QDialog *>()) {
                auto *panel = dynamic_cast<FunctionDialogPanel *>(opened);
                if (!panel || !panel->isVisible() || panel->windowTitle() != name) continue;
                poll.stop();
                try {
                    if (name == QStringLiteral("Rivoluzione")) {
                        for (auto *box : panel->findChildren<QComboBox *>()) {
                            const int axis = box->findText(QStringLiteral("Asse Y del piano"));
                            if (axis >= 0) box->setCurrentIndex(axis);
                        }
                    }
                    const auto previewReady = [&] {
                        return view.preview_.valid && !view.preview_.display.vertices.isEmpty();
                    };
                    require(waitFor(previewReady), "anteprima con geometria");
                    const auto previewKey = view.preview_.key;
                    activate(other);
                    require(!constraints->isVisible() && !panel->isVisible(), "pannelli confinati alla scheda proprietaria");
                    activate(page);
                    require(waitFor(previewReady) && view.preview_.key == previewKey, "anteprima mantenuta al ritorno");
                    require(constraints->isVisible() && panel->isVisible()
                            && !panel->geometry().intersects(constraints->geometry()),
                            "comando e Vincoli affiancati dopo il cambio scheda");
                    auto *buttons = panel->findChild<QDialogButtonBox *>();
                    auto *confirm = buttons ? buttons->button(QDialogButtonBox::Ok) : nullptr;
                    require(confirm && confirm->isEnabled(), "Conferma disponibile al ritorno");
                    confirm->click();
                    confirmed = true;
                } catch (const std::exception &failure) {
                    error = QString::fromUtf8(failure.what());
                    panel->reject();
                }
                return;
            }
        });
        watchdog.start(20000);
        poll.start(25);
        command->trigger();
        poll.stop();
        if (!error.isEmpty()) throw std::runtime_error(error.toStdString());
        require(confirmed && view.extrusions().size() == 1 && view.extrusions().front().forgeBody,
                "conferma del solido B-rep nel documento attivo");
        std::cout << name.toStdString() << " anteprima, cambio scheda e conferma OK" << std::endl;
    };
    run(first, second, QStringLiteral("Estrusione"));
    run(second, first, QStringLiteral("Rivoluzione"));

    const QString path = models.filePath(QStringLiteral("Provino.prt"));
    require(first->saveDocumentPath(path), "salvataggio del provino per l'anteprima file");
    activate(first);
    auto *mainSurface = host.windowHandle();
    struct SurfaceMonitor final : QObject {
        bool interrupted = false;
        bool eventFilter(QObject *, QEvent *event) override {
            if (event->type() == QEvent::Hide || (event->type() == QEvent::PlatformSurface
                && static_cast<QPlatformSurfaceEvent *>(event)->surfaceEventType()
                    == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed))
                interrupted = true;
            return false;
        }
    } monitor;
    host.installEventFilter(&monitor);

    QString pickerError;
    bool pickerVisible = false;
    QTimer pollPicker;
    QObject::connect(&pollPicker, &QTimer::timeout, &host, [&] {
        auto *picker = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
        if (!picker || !picker->isVisible()) return;
        pollPicker.stop();
        pickerVisible = true;
        const auto closePicker = qScopeGuard([&] { picker->reject(); });
        try {
            require(picker->windowHandle()->transientParent() == mainSurface,
                    "Apri modale associato alla finestra principale");
            auto *fileView = picker->findChild<CadViewport *>(QStringLiteral("documentPreviewViewport"));
            require(fileView, "viewport di anteprima file disponibile");
            bool geometryPresented = false;
            QObject frameObserver;
            QObject::connect(fileView, &CadViewport::frameSwapped, &frameObserver, [&] {
                geometryPresented = !fileView->sceneGeometryPoints().isEmpty();
            });
            picker->currentChanged(path);
            require(waitFor([&] { return geometryPresented && fileView->isValid(); })
                        && fileView->bgfxSurface_ && !fileView->glSurface_,
                    "geometria dell'anteprima presentata con lo stesso backend delle schede");
            const auto image = fileView->grabFramebuffer();
            require(!image.isNull(), "fotogramma bgfx dell'anteprima Apri");
        } catch (const std::exception &failure) {
            pickerError = QString::fromUtf8(failure.what());
        }
    });
    QTimer::singleShot(10000, &pollPicker, [] {
        if (auto *modal = qobject_cast<QDialog *>(QApplication::activeModalWidget())) modal->reject();
    });
    pollPicker.start(15);
    first->openDocument();
    pollPicker.stop();
    require(pickerVisible, "dialogo Apri mostrato dal comando");
    if (!pickerError.isEmpty()) throw std::runtime_error(pickerError.toStdString());
    require(host.isVisible() && host.windowHandle() == mainSurface && !monitor.interrupted,
            "Apri lascia intatta la superficie della finestra principale");
    activate(first);
    activate(second);
    std::cout << firstDevice.toStdString() << " anteprima file e ritorno alle schede OK" << std::endl;
}

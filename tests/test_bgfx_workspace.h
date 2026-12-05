// Incluso in ViewportInteractionTest per verificare lo stato dell'anteprima.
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

    const auto run = [&](PdfWindow *page, PdfWindow *other, const QString &name) {
        activate(page);
        auto &view = *page->viewport_;
        SketchObject work;
        work.name = QStringLiteral("Profilo di prova");
        work.segments = {{{5, 5}, {20, 5}}, {{20, 5}, {20, 24}}, {{20, 24}, {5, 24}}, {{5, 24}, {5, 5}}};
        view.sketches_ = {work};
        view.selectSketch(0);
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
    QString fileDevice;
    QDialog picker(&host);
    auto *layout = new QVBoxLayout(&picker);
    auto *file = new DocumentFilePreview(&picker);
    layout->addWidget(file);
    auto *fileView = file->findChild<CadViewport *>();
    require(fileView, "viewport di anteprima file disponibile");
    fileView->setRendererCallback([&](const QString &name) { fileDevice = name; });
    picker.show();
    file->setPath(path);
    require(waitFor([&] {
        return fileDevice.startsWith(QStringLiteral("QRhi ") + backend + QStringLiteral(" |"))
            && fileView->renderedFrameSerial() > 0 && !fileView->sceneGeometryPoints().isEmpty();
    }), "anteprima file sul proprio dispositivo QRhi");
    picker.hide();
    activate(first);
    activate(second);
    std::cout << fileDevice.toStdString() << " anteprima file e ritorno alle schede OK" << std::endl;
}

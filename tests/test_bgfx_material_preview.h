// Incluso nel friend ViewportInteractionTest.
static void bgfxMaterialPreview() {
    PdfWindow window;
    auto *view = window.viewport_;
    auto *action = window.findChild<QAction *>(QStringLiteral("bgfxMaterialPreviewAction"));
    require(view && action && action->isEnabled(), "prova materiali disponibile in Visualizza con bgfx");
    window.resize(1600, 900);
    window.show();
    QElapsedTimer ready;
    ready.start();
    while (!view->isValid() && ready.elapsed() < 5000) {
        QApplication::processEvents();
        QThread::msleep(8);
    }
    require(view->isValid() && view->directSurface_, "viewport bgfx nativo pronto per la prova materiali");
    const auto bodyCount = view->extrusions_.size();
    const auto screenshot = qEnvironmentVariable("FORGECAD_MATERIAL_PREVIEW_SCREENSHOT");
    std::exception_ptr failure;
    bool compared = false;
    QTimer::singleShot(0, &window, [&] {
        auto *dialog = window.findChild<QDialog *>(QStringLiteral("bgfxMaterialPreviewDialog"));
        try {
            require(dialog, "dialogo di prova aperto dal menu");
            auto *image = dialog->findChild<QLabel *>(QStringLiteral("bgfxMaterialPreviewImage"));
            auto *reflections = dialog->findChild<QCheckBox *>(QStringLiteral("bgfxMaterialReflections"));
            auto *shadows = dialog->findChild<QCheckBox *>(QStringLiteral("bgfxMaterialShadows"));
            require(image && reflections && shadows, "risultato e controlli della prova materiali");
            const QImage studio = image->pixmap().toImage();
            require(studio.width() >= 500 && studio.height() >= 360, "scena campione acquisita da bgfx");
            if (!screenshot.isEmpty()) require(studio.save(screenshot), "salvataggio della scena di prova bgfx");

            reflections->setChecked(false);
            const auto neutral = image->pixmap().toImage();
            require(studio.size() == neutral.size(), "inquadratura stabile durante la prova dei riflessi");
            reflections->setChecked(true);
            shadows->setChecked(false);
            const auto unshadowed = image->pixmap().toImage();
            require(studio.size() == unshadowed.size(), "inquadratura stabile durante la prova delle ombre");
            int reflectsLeft = 0, reflectsRight = 0, shadowedFloor = 0;
            const auto luminance = [](const QColor &c) { return qGray(c.rgb()); };
            for (int y = 0; y < studio.height(); ++y) {
                for (int x = 0; x < studio.width(); ++x) {
                    const int value = luminance(studio.pixelColor(x, y));
                    if (std::abs(value - luminance(neutral.pixelColor(x, y))) > 20) {
                        if (x < studio.width() / 2) ++reflectsLeft;
                        else ++reflectsRight;
                    }
                    if (y > studio.height() / 2 && luminance(unshadowed.pixelColor(x, y)) - value > 12)
                        ++shadowedFloor;
                }
            }
            const int area = studio.width() * studio.height();
            require(reflectsLeft > area / 100 && reflectsRight > area / 100,
                    "l'ambiente cambia i riflessi su entrambi i provini");
            require(shadowedFloor > area / 300, "la mappa ombre scurisce il pavimento sotto i provini");
            compared = true;
        } catch (...) {
            failure = std::current_exception();
        }
        if (dialog) dialog->reject();
    });
    action->trigger();
    if (failure) std::rethrow_exception(failure);
    require(compared && view->extrusions_.size() == bodyCount, "prova completata senza creare corpi nel documento");
}

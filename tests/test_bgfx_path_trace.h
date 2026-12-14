// Incluso nel friend ViewportInteractionTest.
static void bgfxPathTrace() {
    using namespace ForgeCad;
    using ForgeCad::Gui::PathTraceDenoiser;
    using ForgeCad::Gui::TraceMode;
    PdfWindow window;
    auto *view = window.viewport_;
    const auto benchmarkModel = qEnvironmentVariable("FORGECAD_OIDN_BENCHMARK_MODEL");
    QVector<ModelBody> bodies;
    RenderSceneAssets scene;
    if (benchmarkModel.isEmpty()) {
        PrimitiveParameters shape;
        shape.kind = PrimitiveKind::Sphere;
        shape.size[0] = 4;
        shape.origin[0] = -5;
        shape.origin[2] = 4;
        require(view->createPrimitive(shape, QStringLiteral("Acciaio")).isEmpty(), "acciaio sul pavimento");
        shape.origin[0] = 5;
        require(view->createPrimitive(shape, QStringLiteral("Alluminio")).isEmpty(), "alluminio sul pavimento");
        bodies = view->modelBodies();
        bodies[0].renderMaterial = {QColor(210, 218, 228), .98, .10, 1, RenderMaterial::PolishedSteel};
        bodies[1].renderMaterial = {QColor(228, 213, 184), .88, .37, 1, RenderMaterial::SatinAluminum};
        require(view->setRenderMaterials(bodies).isEmpty(), "materiali da riusare nel render finale");
        scene.floor = true;
        scene.floorMaterial.color = QColor(147, 143, 132);
        view->setRenderAssets(scene);
    } else {
        DocumentState document;
        const auto error = loadDocumentFile(benchmarkModel, document);
        if (!error.isEmpty()) std::cerr << error.toStdString() << std::endl;
        require(error.isEmpty(), "apertura del modello per il confronto OIDN");
        view->loadDocument(std::move(document));
    }

    view->setViewPreset(4);
    window.resize(1440, 900);
    window.show();
    view->fitAll();
    QElapsedTimer ready;
    ready.start();
    while (!view->isValid() && ready.elapsed() < 5000) {
        QApplication::processEvents();
        QThread::msleep(8);
    }
    auto *action = window.findChild<QAction *>(QStringLiteral("bgfxPathTraceAction"));
    require(view->isValid() && view->bgfxSurface_ && action && action->isEnabled(), "comando finale nel menu bgfx");
    auto *raster = window.findChild<QAction *>(QStringLiteral("bgfxCadRenderAction"));
    require(raster && !raster->isChecked(), "partenza dal viewport CAD ordinario");

    bool oidnAvailable = false;
    bool oidnMetalAvailable = false;
    const auto render = [&](int bounces, QSize resolution, int samples, bool testCancel = false,
                            const QString &savePath = {}, PathTraceDenoiser denoiser = PathTraceDenoiser::Bgfx,
                            int fixedTile = 0, qint64 *elapsedMs = nullptr, bool hybrid = false,
                            TraceMode mode = TraceMode::Path, int caustics = 0, int abbe = 50) {
        std::exception_ptr failure;
        QImage result;
        QTimer::singleShot(0, &window, [&] {
            auto *dialog = window.findChild<QDialog *>(QStringLiteral("pathTraceDialog"));
            try {
                require(dialog, "dialogo aperto dal comando render finale");
                auto *image = dialog->findChild<QLabel *>(QStringLiteral("pathTracePreview"));
                auto *progress = dialog->findChild<QProgressBar *>(QStringLiteral("pathTraceProgress"));
                auto *status = dialog->findChild<QLabel *>(QStringLiteral("pathTraceStatus"));
                auto *start = dialog->findChild<QPushButton *>(QStringLiteral("pathTraceStart"));
                auto *stop = dialog->findChild<QPushButton *>(QStringLiteral("pathTraceStop"));
                auto *save = dialog->findChild<QPushButton *>(QStringLiteral("pathTraceSave"));
                auto *fullscreen = dialog->findChild<QPushButton *>(QStringLiteral("pathTraceFullscreenButton"));
                auto *filter = dialog->findChild<QComboBox *>(QStringLiteral("pathTraceDenoise"));
                auto *device = dialog->findChild<QComboBox *>(QStringLiteral("pathTraceHybrid"));
                auto *tiling = dialog->findChild<QComboBox *>(QStringLiteral("pathTraceTiling"));
                auto *tileRows = dialog->findChild<QSpinBox *>(QStringLiteral("pathTraceTileRows"));
                require(image && progress && status && start && stop && save && fullscreen && filter && device && tiling && tileRows,
                        "controlli del render finale");
                auto *method = dialog->findChild<QComboBox *>(QStringLiteral("pathTraceMode"));
                require(method && method->findData(int(mode)) >= 0, "metodo di rendering disponibile");
                method->setCurrentIndex(method->findData(int(mode)));
                auto *power = dialog->findChild<QSpinBox *>(QStringLiteral("pathTraceCaustics"));
                require(power && power->minimum() == 0 && power->maximum() == 400, "intensità delle caustiche");
                power->setValue(caustics);
                auto *dispersion = dialog->findChild<QSpinBox *>(QStringLiteral("pathTraceAbbe"));
                require(dispersion && dispersion->maximum() >= 80, "dispersione del vetro");
                dispersion->setValue(abbe);
                device->setCurrentIndex(device->findData(hybrid));
                tiling->setCurrentIndex(tiling->findData(false));
                require(!tileRows->isEnabled(), "la modalità automatica disattiva l’altezza manuale");
                if (fixedTile > 0) {
                    tiling->setCurrentIndex(tiling->findData(true));
                    require(tileRows->isEnabled(), "altezza modificabile in modalità fissa");
                    tileRows->setValue(fixedTile);
                    tiling->setCurrentIndex(tiling->findData(false));
                    require(!tileRows->isEnabled(), "l’automatico ripristina la calibrazione");
                    tiling->setCurrentIndex(tiling->findData(true));
                    require(tileRows->value() == fixedTile, "la scelta manuale resta disponibile");
                }
                oidnAvailable = filter->findData(int(PathTraceDenoiser::Oidn)) >= 0;
                oidnMetalAvailable = filter->findData(int(PathTraceDenoiser::OidnMetal)) >= 0;
#ifndef Q_OS_MACOS
                require(!oidnMetalAvailable, "OIDN Metal disponibile solo su macOS");
#endif
                const int selection = filter->findData(int(denoiser));
                require(selection >= 0, "il denoiser richiesto è selezionabile");
                filter->setCurrentIndex(selection);
                dialog->findChild<QSpinBox *>(QStringLiteral("pathTraceWidth"))->setValue(resolution.width());
                dialog->findChild<QSpinBox *>(QStringLiteral("pathTraceHeight"))->setValue(resolution.height());
                dialog->findChild<QSpinBox *>(QStringLiteral("pathTraceSamples"))->setValue(samples);
                dialog->findChild<QSpinBox *>(QStringLiteral("pathTraceBounces"))->setValue(bounces);
                QElapsedTimer total;
                total.start();
                start->click();
                const bool tuning = status->text().endsWith(QStringLiteral("tasselli…"))
                    || status->text().startsWith(QStringLiteral("Calibrazione"));
                require(tuning == (hybrid || fixedTile == 0) && progress->value() == 0, "calibrazione quando richiesta");
                require(!method->isEnabled() && !power->isEnabled() && !dispersion->isEnabled(), "metodo e caustiche fissi durante il calcolo");
                require(!device->isEnabled(), "dispositivi di calcolo fissi durante il render");
                require(!tiling->isEnabled() && !tileRows->isEnabled(), "i tasselli restano fissi durante il render");
                require(!fullscreen->isEnabled(), "schermo intero disponibile per il render completato");
                if (testCancel) {
                    require(stop->isEnabled(), "calcolo in corso");
                    stop->click();
                    require(start->isEnabled() && !stop->isEnabled(), "interruzione e nuovo avvio");
                    start->click();
                }
                QElapsedTimer timer;
                timer.start();
                bool preview = false, filtering = false;
                bool canceledOidn = false;
                const auto filterStatus = denoiser == PathTraceDenoiser::OidnMetal
                    ? QStringLiteral("Open Image Denoise (Metal)…")
                    : (denoiser == PathTraceDenoiser::Oidn ? QStringLiteral("Open Image Denoise…")
                                                        : QStringLiteral("Riduzione della grana…"));
                while (stop->isEnabled() && timer.elapsed() < (elapsedMs ? 900000 : 45000)) {
                    QApplication::processEvents();
                    preview |= progress->value() > 0 && progress->value() < 100 && !image->pixmap().isNull();
                    const bool runningFilter = status->text() == filterStatus;
                    filtering |= runningFilter;
                    if (testCancel && isPathTraceOidn(denoiser) && runningFilter && !canceledOidn) {
                        stop->click();
                        require(start->isEnabled() && !stop->isEnabled(), "interruzione durante la fase Open Image Denoise");
                        canceledOidn = true;
                        start->click();
                    }
                    QThread::msleep(2);
                }
                if (elapsedMs) *elapsedMs = total.elapsed();
                if (!save->isEnabled()) std::cerr << status->text().toStdString() << std::endl;
                require(save->isEnabled() && progress->value() == 100, "render finale pronto da salvare");
                require(preview, "anteprima prima del completamento dei campioni");
                if (hybrid) {
                    const auto allocation = status->text();
                    require(allocation.contains(QStringLiteral("CPU ")) && allocation.contains(QStringLiteral("GPU ")),
                            "il render ibrido indica entrambe le quote e i tasselli");
                    if (fixedTile > 0)
                        require(allocation.endsWith(QStringLiteral("(%1 righe per tassello)").arg(fixedTile)),
                                "l’altezza fissa GPU è mantenuta nel render ibrido");
                    if (elapsedMs) std::cout << allocation.toStdString() << std::endl;
                } else {
                    require(status->text().contains(fixedTile > 0
                        ? QStringLiteral("tasselli da %1 righe").arg(fixedTile) : QStringLiteral("tasselli da")),
                        "usa e indica il tassello scelto");
                }
                require(filtering == (denoiser != PathTraceDenoiser::None), "il render usa il denoiser selezionato");
                if (testCancel && isPathTraceOidn(denoiser))
                    require(canceledOidn, "riavvio completato dopo l’interruzione di Open Image Denoise");
                if (bounces == 1) {
                    bool nativeSize = false, zoomControls = false;
                    QTimer::singleShot(0, dialog, [&] {
                        auto *viewer = dialog->findChild<QDialog *>(QStringLiteral("pathTraceFullscreen"));
                        if (!viewer) return;
                        auto *graphics = viewer->findChild<QGraphicsView *>();
                        auto *zoomOut = viewer->findChild<QPushButton *>(QStringLiteral("pathTraceZoomOut"));
                        auto *zoomActual = viewer->findChild<QPushButton *>(QStringLiteral("pathTraceZoomActual"));
                        auto *zoomIn = viewer->findChild<QPushButton *>(QStringLiteral("pathTraceZoomIn"));
                        if (graphics && zoomOut && zoomActual && zoomIn) {
                            const auto scale = [&] { return graphics->transform().m11() * graphics->devicePixelRatioF(); };
                            nativeSize = viewer->isFullScreen() && std::abs(scale() - 1.0) < 1e-6
                                && graphics->scene()->itemsBoundingRect().size() == QSizeF(resolution);
                            zoomIn->click();
                            const bool enlarged = std::abs(scale() - 1.25) < 1e-6;
                            const QPoint cursor = graphics->viewport()->rect().center();
                            QWheelEvent wheel(cursor, graphics->viewport()->mapToGlobal(cursor), {}, {0, 120},
                                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
                            QApplication::sendEvent(graphics->viewport(), &wheel);
                            const bool wheelZoomed = std::abs(scale() - 1.5625) < 1e-6;
                            zoomOut->click();
                            const bool reduced = std::abs(scale() - 1.25) < 1e-6;
                            zoomActual->click();
                            zoomControls = enlarged && wheelZoomed && reduced && std::abs(scale() - 1.0) < 1e-6
                                && graphics->scene()->itemsBoundingRect().size() == QSizeF(resolution);
                        }
                        viewer->reject();
                    });
                    fullscreen->click();
                    require(nativeSize, "schermo intero mostra i pixel originali prima del salvataggio");
                    require(zoomControls, "zoom a schermo intero con ruota, pulsanti e ritorno a 1:1");
                }
                if (savePath.isEmpty()) {
                    result = image->pixmap().toImage();
                } else {
                    const bool nativeDialogsDisabled = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
                    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
                    QTimer::singleShot(0, dialog, [&] {
                        auto *picker = dialog->findChild<QFileDialog *>();
                        if (!picker) {
                            if (auto *modal = qobject_cast<QDialog *>(QApplication::activeModalWidget())) modal->reject();
                            return;
                        }
                        const QFileInfo target(savePath);
                        picker->setDirectory(target.absolutePath());
                        if (auto *name = picker->findChild<QLineEdit *>(QStringLiteral("fileNameEdit")))
                            name->setText(target.fileName());
                        QMetaObject::invokeMethod(picker, "accept");
                    });
                    save->click();
                    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, nativeDialogsDisabled);
                    require(result.load(savePath, "PNG"), "Salva PNG produce un file leggibile");
                }
                require(result.size() == resolution, "risoluzione indipendente dal viewport");
            } catch (...) {
                failure = std::current_exception();
            }
            if (dialog) dialog->reject();
        });
        action->trigger();
        if (failure) std::rethrow_exception(failure);
        return result;
    };

    if (benchmarkModel.isEmpty() && qEnvironmentVariableIsSet("FORGECAD_OPTICS_BENCHMARK")) {
        const int samples = qEnvironmentVariableIntValue("FORGECAD_OPTICS_BENCHMARK");
        require(samples == 12 || samples == 48, "scegli 12 o 48 campioni per il confronto ottico");
        RenderSceneLight lamp;
        lamp.position = {-13, 12, 17};
        lamp.intensity = 4;
        scene.lights = QVector<RenderSceneLight>{lamp};
        view->setRenderAssets(scene);
        for (auto &body : bodies) {
            body.renderMaterial = {Qt::white, 0, .12, 0, RenderMaterial::Transparent};
            body.renderMaterial.ior = 1.5;
        }
        require(view->setRenderMaterials(bodies).isEmpty(), "sfere di vetro per il confronto ottico");
        // Scarta il primo render per metodo. Risoluzione, rimbalzi e tasselli
        // fissi isolano il costo degli effetti dalla calibrazione automatica.
        const int repetitions = samples == 12 ? 5 : 3;
        for (int run = 0; run <= repetitions; ++run) {
            for (auto mode : {TraceMode::Path, TraceMode::Ray}) {
                for (int caustics : {0, 100}) for (int abbe : {0, 50}) {
                    if (run == 0 && (!caustics || !abbe)) continue;
                    qint64 elapsed = 0;
                    auto frame = render(4, {360, 240}, samples, false, {}, PathTraceDenoiser::None, 120,
                                        &elapsed, false, mode, caustics, abbe);
                    if (run == 0) continue;
                    const auto rgba = frame.convertToFormat(QImage::Format_RGBA8888);
                    const QByteArrayView data(reinterpret_cast<const char *>(rgba.constBits()), rgba.sizeInBytes());
                    std::cout << (mode == TraceMode::Path ? "PT" : "RT") << " spp=" << samples << " prova=" << run
                              << " Abbe=" << abbe << " caustiche=" << caustics << "% ms=" << elapsed
                              << " SHA256=" << QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex().constData()
                              << std::endl;
                }
            }
        }
        return;
    }

    if (!benchmarkModel.isEmpty()) {
        QTemporaryDir results;
        require(results.isValid(), "cartella per i PNG temporanei del confronto");
        const auto imagePrefix = qEnvironmentVariable("FORGECAD_PATH_TRACE_SCREENSHOT");
        const auto output = [&](const QString &mode) {
            return imagePrefix.isEmpty() ? results.filePath(mode + QStringLiteral(".png"))
                                         : imagePrefix + QStringLiteral(".") + mode + QStringLiteral(".png");
        };
        if (qEnvironmentVariableIsSet("FORGECAD_HYBRID_BENCHMARK")) {
            for (int run = 0; run < 4; ++run) {
                const bool hybrid = run == 1 || run == 2;
                qint64 elapsed = 0;
                const auto mode = hybrid ? QStringLiteral("ibrido") : QStringLiteral("gpu");
                const auto filename = QStringLiteral("%1-%2").arg(mode).arg(run + 1);
                render(8, {960, 640}, 512, false, output(filename), PathTraceDenoiser::Oidn, 0, &elapsed, hybrid);
                std::cout << mode.toStdString() << " 512 campioni, tempo totale " << elapsed << " ms" << std::endl;
            }
            return;
        }
        qint64 cpuMs = 0, repeatedMs = 0;
        const auto cpu = render(8, {960, 640}, 512, false, output(QStringLiteral("cpu")), PathTraceDenoiser::Oidn, 128, &cpuMs);
        std::cout << "OIDN CPU, 512 campioni, tempo totale " << cpuMs << " ms" << std::endl;
        require(cpuMs > 0, "render OIDN CPU completato");
        if (oidnMetalAvailable) {
            const auto gpu = render(8, {960, 640}, 512, false, output(QStringLiteral("metal")),
                                    PathTraceDenoiser::OidnMetal, 128, &repeatedMs);
            std::cout << "OIDN Metal, 512 campioni, tempo totale " << repeatedMs << " ms" << std::endl;
            require(cpu.size() == gpu.size() && repeatedMs > 0, "render OIDN Metal completato");
        } else {
            const auto repeated = render(8, {960, 640}, 512, false, output(QStringLiteral("cpu-riuso")),
                                         PathTraceDenoiser::Oidn, 128, &repeatedMs);
            std::cout << "OIDN CPU con geometria riusata, 512 campioni, tempo totale " << repeatedMs << " ms" << std::endl;
            require(repeated.size() == cpu.size() && repeatedMs > 0, "secondo render OIDN CPU completato");
            // Blocca differenze visive, tollerando l’arrotondamento del filtro CPU.
            qint64 channelError = 0;
            for (int y = 0; y < cpu.height(); ++y) for (int x = 0; x < cpu.width(); ++x) {
                const auto a = cpu.pixel(x, y), b = repeated.pixel(x, y);
                const int red = std::abs(qRed(a) - qRed(b)), green = std::abs(qGreen(a) - qGreen(b));
                const int blue = std::abs(qBlue(a) - qBlue(b));
                require(std::max({red, green, blue}) <= 3 && qAlpha(a) == qAlpha(b),
                        "il riuso della BVH conserva i pixel entro l’arrotondamento OIDN");
                channelError += red + green + blue;
            }
            require(channelError * 100 <= qint64(cpu.width()) * cpu.height() * 3,
                    "il riuso della BVH conserva il risultato complessivo del render");
        }
        return;
    }

    {
        auto *live = window.findChild<QAction *>(QStringLiteral("bgfxPathTracePreviewAction"));
        require(live && live->isEnabled() && live->isCheckable() && !live->isChecked(),
                "anteprima progressiva selezionabile dal menu Rendering");
        const auto samples = [&] { return view->bgfxSurface_->property("bgfxPathPreviewSamples").toInt(); };
        const auto await = [](const auto &condition) {
            QElapsedTimer timeout;
            timeout.start();
            while (!condition() && timeout.elapsed() < 8000) {
                QApplication::processEvents();
                QThread::msleep(3);
            }
            return condition();
        };

#ifdef FORGECAD_TEST_BGFX
        QSignalSpy cadFrames(view, &CadViewport::frameSwapped);
        view->update();
        require(await([&] { return !cadFrames.isEmpty(); }), "vista CAD pronta prima della prova di recupero");
        {
            // Usa target minimi e lascia i framebuffer della finestra in uso.
            std::vector<bgfx::FrameBufferHandle> held;
            const auto cleanup = qScopeGuard([&] {
                for (auto handle : held) bgfx::destroy(handle);
            });
            const auto used = bgfx::getStats()->numFrameBuffers;
            const auto limit = bgfx::getCaps()->limits.maxFrameBuffers;
            for (auto count = uint32_t(used); count < limit; ++count) {
                const auto handle = bgfx::createFrameBuffer(1, 1, bgfx::TextureFormat::RGBA8);
                if (!bgfx::isValid(handle)) break;
                held.push_back(handle);
            }
            require(!held.empty(), "riservati framebuffer per simulare l’errore");
            raster->setChecked(true);
            require(await([&] { return !raster->isChecked(); }), "una risorsa rendering indisponibile riattiva la vista CAD");
        }
        cadFrames.clear();
        view->update();
        require(await([&] { return !cadFrames.isEmpty() && view->isValid(); }),
                "la vista CAD produce un nuovo fotogramma dopo l’errore di rendering");
#endif
        live->trigger();
        require(live->isChecked() && raster->isChecked(), "l’anteprima attiva la vista rendering");
        require(await([&] { return samples() >= 4; }), "l’anteprima accumula campioni nel viewport");
#ifdef FORGECAD_TEST_BGFX
        const auto firstFramebuffers = bgfx::getStats()->numFrameBuffers;
        const auto firstPrograms = bgfx::getStats()->numPrograms;
#endif
        require(await([&] { return samples() == 48; }), "l’anteprima completa il primo giro di campioni");
#ifdef FORGECAD_TEST_BGFX
        require(bgfx::getStats()->numFrameBuffers <= firstFramebuffers && bgfx::getStats()->numPrograms <= firstPrograms,
                "i fotogrammi dell’anteprima non accumulano framebuffer e programmi");
#endif
        const QImage initial = view->grabFramebuffer();
        require(!initial.isNull() && initial.pixelColor(initial.width() / 2, initial.height() / 2).value() > 0,
                "la texture dell’anteprima è visibile nel framebuffer");

        const auto updateAndCheck = [&](const auto &change) {
            change();
            require(await([&] { return samples() == 0; }), "l’anteprima scarta i campioni della vista precedente");
            require(await([&] { return samples() >= 4; }), "l’anteprima riprende a campionare dopo la modifica");
        };
        for (const int preset : {2, 4, 2, 4}) {
            updateAndCheck([&] { view->setViewPreset(preset); });
            require(await([&] { return samples() == 48; }), "l’anteprima completa più di tre giri dopo la rotazione");
#ifdef FORGECAD_TEST_BGFX
            require(bgfx::getStats()->numFrameBuffers <= firstFramebuffers && bgfx::getStats()->numPrograms <= firstPrograms,
                    "la rotazione riusa le risorse GPU di presentazione");
#endif
            if (preset == 2) require(view->grabFramebuffer() != initial, "l’anteprima segue la camera CAD");
        }
        auto *ray = window.findChild<QAction *>(QStringLiteral("bgfxRayTracePreviewAction"));
        require(ray && ray->isCheckable() && !ray->isChecked(), "anteprima ray tracing disponibile");
        updateAndCheck([&] { ray->trigger(); });
        require(ray->isChecked() && !live->isChecked() && raster->isChecked(), "le anteprime sono esclusive");
        require(await([&] { return samples() == 48; }) && view->grabFramebuffer() != initial,
                "il ray tracing ricalcola la stessa vista con il metodo classico");
        updateAndCheck([&] { live->trigger(); });
        require(!ray->isChecked() && live->isChecked(), "ritorno al path tracing");
        const auto previous = view->renderAssets();
        auto adjusted = previous;
        adjusted.lights->front().intensity = 0;
        updateAndCheck([&] { view->setRenderAssets(adjusted); });
        adjusted.lights->append(view->newRenderLight(true, true));
        updateAndCheck([&] { view->setRenderAssets(adjusted); });
        view->setRenderAssets(previous);
        auto changedIor = bodies;
        changedIor[0].renderMaterial.ior = 1.77;
        updateAndCheck([&] {
            require(view->setRenderMaterials(changedIor).isEmpty(), "IOR modificato nell’anteprima progressiva");
            view->update();
        });
        require(view->setRenderMaterials(bodies).isEmpty(), "ripristino IOR dopo l’anteprima");
        view->setViewPreset(4);

        const auto final = render(4, {240, 160}, 8, false, {}, PathTraceDenoiser::None);
        require(!final.isNull() && live->isChecked(), "il render finale conserva la modalità di anteprima scelta");
        require(await([&] { return samples() >= 4; }), "l’anteprima riprende al termine del render finale");

        live->trigger();
        require(!live->isChecked() && raster->isChecked(), "disattivando il path tracing rimane la vista raster");
        require(await([&] { return samples() == 0; }), "la vista raster interrompe il calcolo progressivo");
        raster->setChecked(false);
        require(!view->grabFramebuffer().isNull() && view->isValid(), "si torna alla vista CAD dopo più giri di anteprima");
    }

    const QSize size(240, 160);
    const auto direct = render(1, size, 12, true);
    const auto studio = render(6, size, 12);
    scene = view->renderAssets();
    const auto studioAssets = scene;
    require(render(6, size, 12, false, {}, PathTraceDenoiser::Bgfx, 37) == studio,
            "il tiling manuale gestisce anche l’ultimo tassello parziale e produce la stessa immagine");
    const auto compareHybrid = [](const QImage &gpu, const QImage &hybrid) {
        qint64 delta = 0;
        int strongDifferences = 0;
        for (int y = 0; y < gpu.height(); ++y) {
            for (int x = 0; x < gpu.width(); ++x) {
                const auto a = gpu.pixel(x, y), b = hybrid.pixel(x, y);
                const int red = std::abs(qRed(a) - qRed(b)), green = std::abs(qGreen(a) - qGreen(b)),
                          blue = std::abs(qBlue(a) - qBlue(b));
                delta += red + green + blue;
                strongDifferences += std::max({red, green, blue}) > 15;
                require(qAlpha(a) == qAlpha(b), "il render ibrido copre ogni pixel");
            }
        }
        const int area = gpu.width() * gpu.height();
        std::cout << "Scarto RGB medio CPU + GPU: " << double(delta) / (3 * area) << std::endl;
        require(delta < area * 3 && strongDifferences < area / 100,
                "il render ibrido conserva colori e dettagli senza discontinuità tra tasselli");
    };
    compareHybrid(studio, render(6, size, 12, true, {}, PathTraceDenoiser::Bgfx, 37, nullptr, true));
    const auto classic = render(6, size, 12, true, {}, PathTraceDenoiser::Bgfx, 37, nullptr, false, TraceMode::Ray);
    require(classic != studio && classic != direct, "il ray tracing usa un integratore distinto");
    compareHybrid(classic, render(6, size, 12, false, {}, PathTraceDenoiser::Bgfx, 0, nullptr, true, TraceMode::Ray));
    if (oidnAvailable)
        require(!render(6, size, 12, false, {}, PathTraceDenoiser::Oidn, 0, nullptr, false, TraceMode::Ray).isNull(),
                "ray tracing con guide OIDN");
    int variedPixels = 0;
    int indirectPixels = 0;
    const auto reference = studio.pixel(0, studio.height() - 1);
    for (int y = 0; y < size.height(); ++y) {
        for (int x = 0; x < size.width(); ++x) {
            variedPixels += std::abs(qGray(studio.pixel(x, y)) - qGray(reference)) > 20;
            indirectPixels += std::abs(qGray(studio.pixel(x, y)) - qGray(direct.pixel(x, y))) > 20;
        }
    }
    require(variedPixels > size.width() * size.height() / 30, "mesh CAD, pavimento, riflessi e ombre visibili");
    require(indirectPixels > size.width() * size.height() / 10, "i rimbalzi modificano la luce indiretta");
    const auto modelLights = view->sceneLights();
    auto dimmedModel = modelLights;
    for (auto &light : dimmedModel) light.enabled = false;
    view->setSceneLights(dimmedModel);
    require(render(6, size, 12) == studio, "il render finale conserva le luci proprie dopo modifiche CAD");
    view->setSceneLights(modelLights);
    auto dark = studioAssets;
    for (auto &light : *dark.lights) light.enabled = false;
    view->setRenderAssets(dark);
    const auto unlit = render(6, size, 12);
    require(unlit != studio, "usa le luci regolabili della scena di rendering");
    auto fill = dark;
    fill.lights->append(view->newRenderLight(true, true));
    fill.lights->last().intensity = 4.f;
    view->setRenderAssets(fill);
    const auto thirdLight = render(6, size, 12);
    require(thirdLight != unlit, "il tracciatore GPU usa anche la terza lampada");
    compareHybrid(thirdLight, render(6, size, 12, false, {}, PathTraceDenoiser::Bgfx, 0, nullptr, true));
    view->setRenderAssets(studioAssets);

    auto blackBackdrop = studioAssets;
    blackBackdrop.floor = false;
    view->setRenderAssets(blackBackdrop);
    const auto black = render(6, size, 12);
    const auto blackHybrid = render(6, size, 12, false, {}, PathTraceDenoiser::Bgfx, 0, nullptr, true);
    require(black.pixel(5, 5) == qRgb(0, 0, 0) && blackHybrid.pixel(5, 5) == qRgb(0, 0, 0),
            "sfondo nero senza HDRI, foto o pavimento su GPU e CPU + GPU");
    compareHybrid(black, blackHybrid);
    if (oidnAvailable)
        require(render(6, size, 12, false, {}, PathTraceDenoiser::Oidn, 0, nullptr, true).pixel(5, 5) == qRgb(0, 0, 0),
                "OIDN conserva il nero dello sfondo");
    blackBackdrop.reflections = false;
    view->setRenderAssets(blackBackdrop);
    require(render(6, size, 12) != black, "lo studio illumina per riflessione anche con sfondo nero");

    QBuffer imageBuffer(&scene.background);
    require(imageBuffer.open(QIODevice::WriteOnly), "buffer della foto");
    QImage background(32, 16, QImage::Format_RGB32);
    background.fill(QColor(21, 143, 67));
    require(background.save(&imageBuffer, "PNG"), "foto di sfondo del documento");
    scene.backgroundName = QStringLiteral("Studio verde.png");
    scene.environmentName = QStringLiteral("Riflesso rosso.hdr");
    scene.environment = QByteArray("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 4 +X 8\n");
    for (int row = 0; row < 4; ++row)
        scene.environment.append(QByteArray::fromHex("0202000888908805880a8882"));
    view->setRenderAssets(scene);
    const auto hdr = render(6, size, 12);
    compareHybrid(hdr, render(6, size, 12, false, {}, PathTraceDenoiser::Bgfx, 0, nullptr, true));
    auto dimmed = scene;
    dimmed.environmentIntensity = .2f;
    view->setRenderAssets(dimmed);
    const auto dimmedHdr = render(6, size, 12);
    require(dimmedHdr != hdr && dimmedHdr.pixelColor(5, 5) == hdr.pixelColor(5, 5),
            "l’intensità HDRI cambia l’illuminazione indiretta senza alterare la foto");
    compareHybrid(dimmedHdr, render(6, size, 12, false, {}, PathTraceDenoiser::Bgfx, 0, nullptr, true));
    auto dimmedWithoutLights = dimmed;
    dimmedWithoutLights.lights = dark.lights;
    view->setRenderAssets(dimmedWithoutLights);
    require(render(6, size, 12) != dimmedHdr, "le lampade restano attive con HDRI attenuata");
    view->setRenderAssets(dimmed);
    auto photoOnly = scene;
    photoOnly.environment.clear();
    view->setRenderAssets(photoOnly);
    const auto studioPhoto = render(6, size, 12);
    const auto backdrop = hdr.pixelColor(5, 5);
    require(backdrop.green() > 125 && backdrop.red() < 40 && backdrop == studioPhoto.pixelColor(5, 5),
            "la foto visibile resta indipendente dall’ambiente dei riflessi");
    require(hdr != studioPhoto, "l’HDRI cambia i riflessi sulle mesh CAD");
    auto photoFloor = scene;
    photoFloor.floorShadowsOnPhoto = false;
    photoFloor.floorMaterial = {QColor(210, 218, 228), .98, .10, 1, RenderMaterial::PolishedSteel};
    view->setRenderAssets(photoFloor);
    const auto steelFloor = render(6, size, 12);
    require(steelFloor != hdr && steelFloor.pixelColor(5, 5) != backdrop, "materiale visibile sopra la foto");
    photoFloor.floorMaterial.opacity = .25;
    photoFloor.floorMaterial.ior = 1.8;
    view->setRenderAssets(photoFloor);
    require(render(6, size, 12) != steelFloor, "trasparenza del pavimento sopra la foto");
    auto noFloor = scene;
    noFloor.floor = false;
    view->setRenderAssets(noFloor);
    require(render(6, size, 12) != hdr, "ombre tracciate sul pavimento che compone la foto");
    noFloor.environment.clear();
    view->setRenderAssets(noFloor);
    require(render(6, size, 12).pixelColor(5, 5) == backdrop,
            "una foto esplicita resta visibile senza HDRI e pavimento");
    noFloor.environment = scene.environment;
    noFloor.background.clear();
    view->setRenderAssets(noFloor);
    require(render(6, size, 12).pixel(5, 5) != qRgb(0, 0, 0),
            "l’HDRI resta visibile come sfondo senza pavimento");
    require(!raster->isChecked() && view->modelBodies().size() == bodies.size(), "render separato dal viewport e dal modello");

    auto glassScene = photoOnly;
    glassScene.floor = false;
    glassScene.reflections = false;
    glassScene.lights = QVector<RenderSceneLight>{};
    view->setRenderAssets(glassScene);
    auto glass = bodies;
    const auto setGlass = [&](double opacity, double ior) {
        for (auto &body : glass) {
            body.renderMaterial = {Qt::white, 0, .12, opacity, RenderMaterial::Transparent};
            body.renderMaterial.ior = ior;
        }
        require(view->setRenderMaterials(glass).isEmpty(), "trasparenza impostata su tutti i corpi");
    };
    const auto renderGlass = [&] {
        return render(1, size, 36, false, {}, PathTraceDenoiser::None);
    };
    setGlass(1, 1);
    const auto opaqueGlass = renderGlass();
    setGlass(.5, 1);
    const auto halfGlass = renderGlass();
    const auto classicHalf = render(1, size, 12, false, {}, PathTraceDenoiser::None, 0, nullptr, false, TraceMode::Ray);
    setGlass(0, 1);
    const auto clearGlass = renderGlass();
    const auto classicClear = render(1, size, 12, false, {}, PathTraceDenoiser::None, 0, nullptr, false, TraceMode::Ray);
    int footprint = 0;
    qint64 opaqueGreen = 0, halfGreen = 0, clearGreen = 0;
    for (int y = 0; y < size.height(); ++y) {
        for (int x = 0; x < size.width(); ++x) {
            const auto open = clearGlass.pixelColor(x, y);
            const auto closed = opaqueGlass.pixelColor(x, y);
            require(std::abs(open.green() - backdrop.green()) <= 1, "foto visibile attraverso due interfacce con un rimbalzo");
            if (closed.green() + 40 >= open.green()) continue;
            require(std::abs(classicClear.pixelColor(x, y).green() - backdrop.green()) <= 1,
                    "raggi primari attraverso il vetro neutro");
            const int transmittedGreen = classicHalf.pixelColor(x, y).green();
            require(transmittedGreen > closed.green() && transmittedGreen <= open.green() + 1,
                    "la trasmissione classica conserva un contributo del fondale");
            ++footprint;
            opaqueGreen += closed.green();
            halfGreen += halfGlass.pixelColor(x, y).green();
            clearGreen += open.green();
        }
    }
    require(footprint > 300 && halfGreen > opaqueGreen + 10 * footprint && halfGreen < clearGreen - 10 * footprint,
            "il 50% di trasparenza ha un contributo intermedio misurabile");
    std::cout << "Trasparenza 0/50/100% sul verde del fondale: " << opaqueGreen / double(footprint)
              << " / " << halfGreen / double(footprint) << " / " << clearGreen / double(footprint)
              << " su " << footprint << " pixel" << std::endl;
    setGlass(0, 1.85);
    const auto refractiveGlass = renderGlass();
    const auto classicGlass = render(4, size, 12, false, {}, PathTraceDenoiser::None, 0, nullptr, false, TraceMode::Ray);
    require(classicGlass != classicClear, "Fresnel sul vetro completamente trasparente in ray tracing");
    compareHybrid(classicGlass, render(4, size, 12, false, {}, PathTraceDenoiser::None, 0, nullptr, true, TraceMode::Ray));
    require(refractiveGlass != clearGlass, "il render finale usa l’IOR anche al 100% di trasparenza");
    compareHybrid(refractiveGlass, render(1, size, 36, false, {}, PathTraceDenoiser::None, 0, nullptr, true));
    raster->setChecked(true);
    const auto rasterGlass = [&](double opacity, double ior) {
        setGlass(opacity, ior);
        const auto image = view->grabFramebuffer();
        require(!image.isNull() && view->isValid() && raster->isChecked(),
                "la trasparenza lascia attiva la vista rendering");
        return image;
    };
    const auto glassFrame = rasterGlass(0, 1.85);
    require(glassFrame.pixelColor(5, 5).green() > 125, "al 100% di trasparenza il viewport mostra ancora il fondale");
    const auto opaqueRaster = rasterGlass(1, 1);
    const auto halfRaster = rasterGlass(.5, 1);
    const auto clearRaster = rasterGlass(0, 1);
    int blendedPixels = 0;
    for (int y = 0; y < clearRaster.height(); y += 4) {
        for (int x = 0; x < clearRaster.width(); x += 4) {
            const int open = clearRaster.pixelColor(x, y).green();
            const int closed = opaqueRaster.pixelColor(x, y).green();
            const int partial = halfRaster.pixelColor(x, y).green();
            if (closed + 10 < partial && partial + 10 < open) ++blendedPixels;
        }
    }
    require(blendedPixels > 200, "il raster mostra un contributo intermedio al 50% di trasparenza");
    raster->setChecked(false);
    auto focusScene = studioAssets;
    RenderSceneLight lamp;
    lamp.position = {-13, 12, 17};
    lamp.intensity = 4;
    focusScene.lights = QVector<RenderSceneLight>{lamp};
    view->setRenderAssets(focusScene);
    const auto focused = [&](int percent, TraceMode method = TraceMode::Ray, bool hybrid = false) {
        return render(4, size, 12, false, {}, PathTraceDenoiser::None, 37, nullptr, hybrid, method, percent);
    };
    setGlass(0, 1);
    require(focused(0) == focused(100), "nessuna caustica senza deviazione alla superficie");
    setGlass(0, 1.5);
    const auto off = focused(0);
    const auto on = focused(100);
    const auto strong = focused(200);
    int brighter = 0, amplified = 0;
    for (int y = 0; y < size.height(); ++y) for (int x = 0; x < size.width(); ++x) {
        const int base = qGray(off.pixel(x,y)), lit = qGray(on.pixel(x,y));
        brighter += lit > base + 5;
        amplified += qGray(strong.pixel(x,y)) > lit + 2;
    }
    std::cout << "Caustiche sul vetro, pixel illuminati e intensificati: " << brighter << " / " << amplified << std::endl;
    require(brighter > 50 && amplified > 20, "la luce rifratta si concentra sul pavimento e risponde all’intensità");
    compareHybrid(on, focused(100, TraceMode::Ray, true));
    const auto neutral = render(4, size, 12, false, {}, PathTraceDenoiser::None, 37,
                                nullptr, false, TraceMode::Ray, 100, 0);
    require(neutral != on, "il numero di Abbe modifica le caustiche del solido");
    const auto dispersed = render(4, size, 12, false, {}, PathTraceDenoiser::None, 37,
                                  nullptr, false, TraceMode::Ray, 0, 15);
    require(dispersed != off, "la dispersione cambia anche la rifrazione vista dalla camera");
    require(focused(0, TraceMode::Path) != focused(100, TraceMode::Path), "caustiche anche nel path tracing");
    const auto example = qEnvironmentVariable("FORGECAD_CAUSTICS_SCREENSHOT",
                                              qEnvironmentVariable("FORGECAD_PATH_TRACE_SCREENSHOT"));
    if (!example.isEmpty()) {
        QTemporaryDir images;
        for (const int power : {0, 100}) {
            const auto renderName = QStringLiteral("caustiche-%1.png").arg(power);
            qint64 elapsed = 0;
            const auto output = render(6, {720, 480}, 32, false, images.filePath(renderName),
                                       PathTraceDenoiser::None, 0, &elapsed, false, TraceMode::Ray, power);
            std::cout << "Caustiche " << power << "% 720x480 32 spp " << elapsed << " ms" << std::endl;
            require(output.save(example + "." + renderName), "PNG di confronto delle caustiche");
        }
    }
    require(view->setRenderMaterials(bodies).isEmpty(), "ripristino dopo le prove di trasparenza");
    require(focused(0) != focused(100), "caustiche riflesse dai metalli");

    view->setRenderAssets(studioAssets);
    auto posedFloor = studioAssets;
    posedFloor.floorRotation = {-90, 0, 0};
    posedFloor.floorOffset = {1, 0, 2};
    view->setRenderAssets(posedFloor);
    require(render(6, size, 12) != studio, "il path tracing usa la posa del pavimento");
    view->setRenderAssets(studioAssets);

    auto textured = bodies;
    QBuffer colorTexture(&textured[0].renderMaterial.texture.image);
    require(colorTexture.open(QIODevice::WriteOnly), "buffer per la texture del corpo");
    QImage pattern(16, 16, QImage::Format_RGB32);
    for (int y = 0; y < pattern.height(); ++y)
        for (int x = 0; x < pattern.width(); ++x)
            pattern.setPixelColor(x, y, (x + y) % 8 < 4 ? QColor(205, 47, 21) : QColor(45, 154, 198));
    require(pattern.save(&colorTexture, "PNG"), "texture colore di prova");
    textured[0].renderMaterial.texture.repeat = 4;
    auto tiledFloor = studioAssets;
    tiledFloor.floorMaterial.texture = textured[0].renderMaterial.texture;
    view->setRenderAssets(tiledFloor);
    const auto tiledPath = render(6, size, 12);
    require(tiledPath != studio, "texture del pavimento nel path tracing");
    compareHybrid(tiledPath, render(6, size, 12, false, {}, PathTraceDenoiser::Bgfx, 0, nullptr, true));
    require(render(6, size, 12, false, {}, PathTraceDenoiser::Bgfx, 0, nullptr, false, TraceMode::Ray) != classic,
            "texture del pavimento nel ray tracing");
    tiledFloor.floorMaterial.texture.repeat = 2;
    view->setRenderAssets(tiledFloor);
    const auto repeatedFloor = render(6, size, 12);
    require(repeatedFloor != tiledPath, "ripetizioni della texture del pavimento");
    tiledFloor.floorMaterial.texture.displacement = .5f;
    view->setRenderAssets(tiledFloor);
    const auto reliefFloor = render(6, size, 12);
    require(reliefFloor != repeatedFloor, "rilievo del pavimento nella BVH");
    compareHybrid(reliefFloor, render(6, size, 12, false, {}, PathTraceDenoiser::Bgfx, 0, nullptr, true));
    view->setRenderAssets(studioAssets);
    require(render(6, size, 12) == studio, "ripristino del piano senza rilievo");
    require(view->setRenderMaterials(textured).isEmpty(), "texture applicata solamente al primo corpo");
    const auto flatTexture = render(6, size, 12);
    require(flatTexture != studio, "il path tracing usa il colore della texture");
    const auto rawTexture = render(6, size, 12, false, {}, PathTraceDenoiser::None);
    compareHybrid(rawTexture, render(6, size, 12, false, {}, PathTraceDenoiser::None, 0, nullptr, true));
    textured[0].renderMaterial.texture.displacement = .6f;
    require(view->setRenderMaterials(textured).isEmpty() && render(6, size, 12) != flatTexture,
            "il path tracing usa la mesh con displacement e invalida la BVH precedente");
    require(view->setRenderMaterials(bodies).isEmpty(), "ripristino materiali per il confronto OIDN");

    QTemporaryDir directory;
    require(directory.isValid(), "cartella per l’export PNG");
    const auto screenshot = qEnvironmentVariable("FORGECAD_PATH_TRACE_SCREENSHOT");
    const QSize comparisonSize = screenshot.isEmpty() ? QSize(360, 240) : QSize(720, 480);
    const int comparisonSamples = screenshot.isEmpty() ? 48 : 128;
    const auto raw = render(8, comparisonSize, comparisonSamples, false, directory.filePath(QStringLiteral("Grezzo.png")),
                            PathTraceDenoiser::None);
    const auto filtered = render(8, comparisonSize, comparisonSamples, false, directory.filePath(QStringLiteral("Render.png")));
    const auto rayImage = render(6, comparisonSize, comparisonSamples, false,
                                 directory.filePath(QStringLiteral("Ray.png")), PathTraceDenoiser::None,
                                 0, nullptr, false, TraceMode::Ray);
    if (!screenshot.isEmpty())
        require(rayImage.save(screenshot + QStringLiteral(".ray.png")), "PNG dimostrativo del ray tracing");
    const auto floorNoise = [](const QImage &frame) {
        double energy = 0;
        for (int y = 2; y < frame.height() / 6; ++y) {
            for (int x = 2; x < frame.width() / 5; ++x) {
                const auto light = [&](int px, int py) { return qGray(frame.pixel(px, py)); };
                const int laplacian = 4 * light(x, y) - light(x - 1, y) - light(x + 1, y) - light(x, y - 1) - light(x, y + 1);
                energy += double(laplacian) * laplacian;
            }
        }
        return energy;
    };
    const double noiseRatio = floorNoise(filtered) / std::max(floorNoise(raw), 1.0);
    std::cout << "Energia della grana residua sul pavimento: " << noiseRatio << std::endl;
    require(noiseRatio < 0.35, "il denoiser riduce la grana sul pavimento a parità di campioni");
    const auto highlights = [](const QImage &frame) {
        int count = 0;
        for (int y = frame.height() / 5; y < frame.height() * 11 / 20; ++y)
            for (int x = frame.width() / 5; x < frame.width() / 2; ++x)
                if (qGray(frame.pixel(x, y)) > 212) ++count;
        return count;
    };
    const int rawHighlights = highlights(raw);
    require(rawHighlights > 20 && highlights(filtered) > rawHighlights * 3 / 4,
            "i riflessi brillanti dell’acciaio restano leggibili");
    require(highlights(rayImage) > 20, "il ray tracing restituisce i riflessi dell’acciaio");
    if (oidnAvailable) {
        const auto oidn = render(8, comparisonSize, comparisonSamples, true,
                                 directory.filePath(QStringLiteral("OIDN.png")), PathTraceDenoiser::Oidn);
        const auto fixedOidn = render(8, comparisonSize, comparisonSamples, false,
                                      directory.filePath(QStringLiteral("OIDN fisso.png")), PathTraceDenoiser::Oidn, 128);
        require(oidn == fixedOidn, "OIDN produce la stessa immagine con tiling automatico e fisso");
        compareHybrid(oidn, render(8, comparisonSize, comparisonSamples, false, {},
                                   PathTraceDenoiser::Oidn, 0, nullptr, true));
        const double oidnNoise = floorNoise(oidn) / std::max(floorNoise(raw), 1.0);
        std::cout << "Energia della grana residua sul pavimento con OIDN: " << oidnNoise << std::endl;
        require(oidn != filtered && oidnNoise < 0.35, "OIDN filtra il render HDR a parità di campioni");
        require(highlights(oidn) > rawHighlights * 3 / 4, "OIDN conserva i riflessi brillanti dell’acciaio");
        if (!screenshot.isEmpty())
            require(oidn.save(screenshot + QStringLiteral(".oidn.png")), "PNG dimostrativo di OIDN");
    }
    if (oidnMetalAvailable) {
        const auto metal = render(8, comparisonSize, comparisonSamples, true,
                                  directory.filePath(QStringLiteral("OIDN Metal.png")), PathTraceDenoiser::OidnMetal);
        const double metalNoise = floorNoise(metal) / std::max(floorNoise(raw), 1.0);
        require(metal != raw && metalNoise < 0.35, "OIDN Metal filtra il render HDR a parità di campioni");
        require(highlights(metal) > rawHighlights * 3 / 4, "OIDN Metal conserva i riflessi brillanti dell’acciaio");
        if (!screenshot.isEmpty())
            require(metal.save(screenshot + QStringLiteral(".oidn-metal.png")), "PNG dimostrativo di OIDN Metal");
    }
    const auto testPreferences = [&](bool write) {
        bool verified = false;
        QTimer::singleShot(0, &window, [&] {
            auto *dialog = window.findChild<QDialog *>(QStringLiteral("pathTraceDialog"));
            if (!dialog) return;
            const std::pair<const char *, int> fields[] = {
                {"pathTraceWidth", 641}, {"pathTraceHeight", 411}, {"pathTraceSamples", 123},
                {"pathTraceBounces", 9}, {"pathTraceTileRows", 37}, {"pathTraceCaustics", 135}, {"pathTraceAbbe", 32}
            };
            auto *tiling = dialog->findChild<QComboBox *>(QStringLiteral("pathTraceTiling"));
            auto *filter = dialog->findChild<QComboBox *>(QStringLiteral("pathTraceDenoise"));
            auto *device = dialog->findChild<QComboBox *>(QStringLiteral("pathTraceHybrid"));
            auto *method = dialog->findChild<QComboBox *>(QStringLiteral("pathTraceMode"));
            if (write) {
                method->setCurrentIndex(method->findData(int(TraceMode::Ray)));
                device->setCurrentIndex(device->findData(true));
                tiling->setCurrentIndex(tiling->findData(true));
                filter->setCurrentIndex(filter->findData(int(PathTraceDenoiser::None)));
            }
            verified = method->currentData().toInt() == int(TraceMode::Ray)
                && device->currentData().toBool() && tiling->currentData().toBool()
                && filter->currentData().toInt() == int(PathTraceDenoiser::None);
            for (const auto &[name, value] : fields) {
                auto *box = dialog->findChild<QSpinBox *>(QLatin1String(name));
                if (write) box->setValue(value);
                verified &= box->value() == value;
            }
            dialog->reject();
        });
        action->trigger();
        require(verified, "il pannello ripristina le impostazioni chiuse senza avviare un render");
    };
    testPreferences(true);
    auto anotherDocument = view->documentState();
    anotherDocument.version.documentId = QUuid::createUuid();
    view->loadDocument(std::move(anotherDocument));
    testPreferences(false);

    if (!screenshot.isEmpty()) {
        require(raw.save(screenshot + QStringLiteral(".grezzo.png")), "PNG di confronto senza filtro");
        require(filtered.save(screenshot), "PNG dimostrativo del render filtrato");
    }
}

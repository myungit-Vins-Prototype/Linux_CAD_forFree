// Incluso nel friend ViewportInteractionTest.
// Verso invertito dalla maniglia e sottrazione automatica in estrusione e rivoluzione.
static void extrudeDirectionCutRegressions() {
    using namespace ForgeCad;
    const auto volume = [](const ForgeBody &body) {
        require(bool(body), "B-rep per la misura del volume");
        return Kernel::massProperties(*body).volume;
    };
    const auto near = [](double a, double b) { return std::abs(a - b) < 1e-6; };
    const auto rectangle = [](double x0, double y0, double x1, double y1) {
        SketchObject sketch;
        sketch.segments = {{{x0, y0}, {x1, y0}}, {{x1, y0}, {x1, y1}}, {{x1, y1}, {x0, y1}}, {{x0, y1}, {x0, y0}}};
        return sketch;
    };
    const auto box = [](double x, double y, double z, double sx, double sy, double sz) {
        ExtrusionObject body;
        body.feature = BodyFeature::Primitive;
        body.name = QStringLiteral("Blocco");
        const double origin[] = {x, y, z}, size[] = {sx, sy, sz};
        for (int k = 0; k < 3; ++k) { body.primitive.origin[k] = origin[k]; body.primitive.size[k] = size[k]; }
        return body;
    };
    // Blocco 4x4x2 sotto lo schizzo (z da -2 a 0), profilo 2x2 sulla sua faccia.
    const auto load = [&](CadViewport &view, const QVector<ExtrusionObject> &bodies) {
        view.tessellationQuality_ = 0;
        DocumentState state;
        state.sketches = {rectangle(1, 1, 3, 3)};
        state.extrusions = bodies;
        view.loadDocument(state);
    };
    const auto block = box(0, 0, -2, 4, 4, 2);

    // Costruzione: la stessa richiesta sceglie l'operazione dalla geometria.
    const auto create = [&](const QVector<ExtrusionObject> &bodies, double distance, int base, int sides = 0) {
        CadViewport view;
        load(view, bodies);
        ExtrusionObject d;
        d.sketchIndex = 0; d.distance = distance; d.mergeOperation = base; d.mergeCutOnOverlap = true;
        d.extrudeSides = sides; d.distance2 = 1;
        const QString error = view.createExtrusion(d, QStringLiteral("Automatica"));
        require(error.isEmpty(), qPrintable(error));
        const auto result = view.extrusions_.last();
        require(!result.mergeProbe && !result.mergeCutOnOverlap, "stato provvisorio non conservato nel documento");
        return result;
    };
    auto made = create({block}, 1, 1);
    require(made.mergeOperation == 1 && made.mergeBodies == QVector<int>{0} && near(volume(made.forgeBody), 36), "verso esterno: unione per contatto");
    made = create({block}, -1, 1);
    require(made.mergeOperation == 2 && made.mergeBodies == QVector<int>{0} && near(volume(made.forgeBody), 28), "verso interno: sottrazione");
    made = create({block}, 1, 0);
    require(made.mergeOperation == 0 && made.mergeBodies.isEmpty() && near(volume(made.forgeBody), 4), "solo contatto: resta un corpo nuovo");
    made = create({block}, -1, 0);
    require(made.mergeOperation == 2 && near(volume(made.forgeBody), 28), "corpo nuovo che interseca: sottrazione");
    made = create({block}, 1, 1, 2);
    require(made.mergeOperation == 2 && near(volume(made.forgeBody), 28), "due versi: conta il volume comune");
    made = create({box(1.5, 1.5, 1, 1, 1, 1)}, 4, 0);
    require(made.mergeOperation == 0 && near(volume(made.forgeBody), 16), "un solido inglobato non sparisce");
    made = create({block, box(1.5, 0, 1, 1, 4, 1)}, 3, 1);
    require(made.mergeOperation == 2 && made.mergeBodies == QVector<int>{1} && near(volume(made.forgeBody), 2),
            "si taglia il solo corpo attraversato, non quello a contatto");
    made = create({}, 2, 0);
    require(made.mergeOperation == 0 && near(volume(made.forgeBody), 8), "senza solidi un normale corpo nuovo");

    // Pannelli e maniglia con eventi reali del mouse.
    const auto run = [&](bool revolution, int replaced, CadViewport *view, QMainWindow &window, const ExtrusionObject &initial,
                         const std::function<void(QDialog *)> &steps) {
        std::exception_ptr failure;
        bool visited = false;
        QTimer::singleShot(0, &window, [&] {
            QDialog *panel = nullptr;
            for (auto *dialog : window.findChildren<QDialog *>())
                if (dialog->findChild<QCheckBox *>(QStringLiteral("resultAutomaticCut"))) panel = dialog;
            try {
                require(panel, "pannello con sottrazione automatica");
                steps(panel);
                visited = true;
            } catch (...) { failure = std::current_exception(); if (panel) panel->reject(); }
        });
        const auto apply = [&](const ExtrusionObject &d) {
            if (replaced >= 0) return view->updateBody(replaced, d);
            return revolution ? view->createBody(d) : view->createExtrusion(d, QStringLiteral("Dal pannello"));
        };
        const bool accepted = revolution
            ? revolutionDialog(&window, view, QStringLiteral("Rivoluzione"), replaced, initial, replaced >= 0, apply)
            : extrusionDialog(&window, view, QStringLiteral("Estrusione"), replaced, initial, apply);
        if (failure) std::rethrow_exception(failure);
        require(visited, "passi del pannello eseguiti");
        return accepted;
    };
    struct Scene {
        QMainWindow window;
        CadViewport *view = new CadViewport(&window);
        Scene() {
            window.setCentralWidget(view);
            window.resize(1000, 700);
            view->resize(1000, 700);
        }
        void draw() {
            QImage image(view->size(), QImage::Format_ARGB32_Premultiplied);
            QPainter painter(&image);
            view->drawFeatureHandle(painter);
        }
        void mouse(QEvent::Type type, const QPointF &at) {
            QMouseEvent event(type, at, view->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                              type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(view, &event);
        }
        void wait() {
            QElapsedTimer timer; timer.start();
            while ((view->previewPending() || view->previewRunning_ || view->previewHandlePending_
                    || (view->previewTimer_ && view->previewTimer_->isActive())) && timer.elapsed() < 15000)
                QApplication::processEvents();
            require(view->preview_.valid, qPrintable(QStringLiteral("anteprima: ") + view->previewError()));
        }
        // Trascina la punta fino al valore indicato, a piccoli passi.
        void drag(double target) {
            draw();
            const double start = view->featureHandleValue();
            const bool angular = view->featureHandleDefinition_.feature == BodyFeature::Revolution;
            const auto at = [&](double value) {
                return angular ? view->projectWorldPoint(view->featureHandleOrigin_ + view->featureHandleRadius_ * view->featureHandleRadialAt(value))
                               : view->projectWorldPoint(view->featureHandleOrigin_ + float(value) * view->featureHandleAxis_);
            };
            mouse(QEvent::MouseButtonPress, at(start));
            require(view->featureHandleDragging_, "la maniglia si afferra");
            for (int k = 1; k <= 40; ++k) {
                mouse(QEvent::MouseMove, at(start + (target - start) * k / 40));
                QApplication::processEvents();
            }
            mouse(QEvent::MouseButtonRelease, at(target));
            require(std::abs(view->featureHandleValue() - target) < (angular ? 1.0 : 0.02), "la maniglia segue il puntatore oltre lo zero");
            wait();
        }
    };
    const auto item = [](QDialog *panel) { return panel->findChild<QComboBox *>(QStringLiteral("resultOperation")); };
    const auto automatic = [](QDialog *panel) { return panel->findChild<QCheckBox *>(QStringLiteral("resultAutomaticCut")); };
    const auto confirm = [](QDialog *panel) { panel->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click(); };

    {
        Scene scene;
        load(*scene.view, {block});
        scene.view->setViewPreset(4);
        scene.view->camera_.yaw_ = 30; scene.view->camera_.pitch_ = 25;
        ExtrusionObject d;
        d.sketchIndex = 0; d.distance = 1; d.mergeOperation = 1;
        ForgeBody preview;
        const bool accepted = run(false, -1, scene.view, scene.window, d, [&](QDialog *panel) {
            auto *flip = panel->findChild<QPushButton *>(QStringLiteral("extrusionReverse"));
            auto *distance = panel->findChild<QDoubleSpinBox *>(QStringLiteral("extrusionDistance"));
            scene.wait();
            require(automatic(panel)->isChecked() && item(panel)->currentIndex() == 1, "nuova estrusione automatica, per ora unione");
            scene.drag(-1.5);
            require(flip->isChecked() && std::abs(distance->value() - 1.5) < 0.02, "la maniglia inverte il verso nel pannello");
            require(item(panel)->currentIndex() == 2 && scene.view->preview_.replaced == QVector<int>{0}, "il risultato mostrato passa a Sottrai");
            scene.drag(1.25);
            require(!flip->isChecked() && item(panel)->currentIndex() == 1 && scene.view->preview_.replaced.isEmpty(), "tornando fuori torna l'unione");
            // La scelta a mano vale anche se i solidi si sovrappongono.
            item(panel)->setCurrentIndex(0);
            scene.drag(-1);
            require(!automatic(panel)->isChecked() && item(panel)->currentIndex() == 0
                        && scene.view->preview_.definition.mergeOperation == 0, "Corpo nuovo scelto a mano conservato");
            automatic(panel)->click();
            scene.wait();
            require(item(panel)->currentIndex() == 2, "riattivando l'automatico si sottrae");
            preview = scene.view->preview_.geometry;
            confirm(panel);
        });
        auto &view = *scene.view;
        require(accepted && view.extrusions_.size() == 2, "conferma della sottrazione");
        const auto &cut = view.extrusions_.last();
        require(cut.mergeOperation == 2 && cut.mergeBodies == QVector<int>{0} && cut.distance < 0 && cut.forgeBody == preview,
                "OK riusa il B-rep dell'anteprima automatica");
        require(std::abs(volume(cut.forgeBody) - (32 + 4 * cut.distance)) < 1e-6, "volume della tasca");
        require(cut.modelBodyId == view.extrusions_.first().modelBodyId, "la tasca prosegue la storia del blocco");
        view.undo();
        require(view.extrusions_.size() == 1, "Undo unico");
        view.redo();
        require(view.extrusions_.size() == 2 && view.extrusions_.last().mergeOperation == 2, "Redo della sottrazione");

        // Modifica: senza cambi resta tutto uguale, invertendo torna l'automatico.
        const auto before = view.extrusions_.last().forgeBody;
        require(run(false, 1, scene.view, scene.window, view.extrusions_.at(1), [&](QDialog *panel) {
            scene.wait();
            require(!automatic(panel)->isChecked() && item(panel)->currentIndex() == 2, "in modifica resta l'operazione salvata");
            confirm(panel);
        }) && view.extrusions_.last().forgeBody == before, "modifica invariata senza ricalcolo");
        require(run(false, 1, scene.view, scene.window, view.extrusions_.at(1), [&](QDialog *panel) {
            scene.wait();
            scene.drag(1);
            require(automatic(panel)->isChecked() && item(panel)->currentIndex() != 2, "verso esterno in modifica: niente sottrazione a vuoto");
            scene.drag(-1);
            require(!automatic(panel)->isChecked() && item(panel)->currentIndex() == 2, "tornando al verso salvato torna la scelta salvata");
            panel->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Cancel)->click();
        }) == false && view.extrusions_.last().forgeBody == before, "Annulla non cambia il documento");
    }
    {
        // La simmetrica non ha un verso: la maniglia si ferma a zero.
        CadViewport view;
        load(view, {});
        ExtrusionObject d; d.sketchIndex = 0; d.distance = 1; d.extrudeSides = 1;
        double last = 1;
        view.resize(800, 600);
        view.camera_.yaw_ = 30; view.camera_.pitch_ = 25;
        view.setFeatureHandle(d, [&](double value) { last = value; });
        QImage image(view.size(), QImage::Format_ARGB32_Premultiplied);
        { QPainter painter(&image); view.drawFeatureHandle(painter); }
        view.featureHandleDragValue_ = 1;
        view.featureHandleLastMouse_ = view.projectWorldPoint(view.featureHandleOrigin_ + view.featureHandleAxis_);
        view.dragFeatureHandle(view.projectWorldPoint(view.featureHandleOrigin_ - 3 * view.featureHandleAxis_));
        require(last == 0, "simmetrica limitata a zero");
    }
    {
        // Profilo a x 1..3 attorno all'asse Y dello schizzo: ruotando entra nel
        // blocco solo da un lato.
        Scene scene;
        load(*scene.view, {});
        auto &view = *scene.view;
        view.camera_.yaw_ = 30; view.camera_.pitch_ = 35;
        ExtrusionObject trial;
        trial.feature = BodyFeature::Revolution; trial.sketchIndex = 0; trial.revolveAxis = -2; trial.revolveAngle = 60;
        require(view.createBody(trial).isEmpty(), "settore di prova");
        double lo = 0, hi = 0;
        for (auto vertex : view.extrusions_.last().forgeBody->vertices()) {
            const double z = view.extrusions_.last().forgeBody->vertex(vertex).point.z();
            lo = std::min(lo, z); hi = std::max(hi, z);
        }
        const double free = hi > -lo ? 1 : -1;  // verso con z positiva, lontano dal blocco
        const double full = volume(view.extrusions_.last().forgeBody);
        load(view, {box(-10, -10, -10, 20, 20, 10)});
        auto d = trial;
        d.revolveAngle = 60 * free;
        d.mergeOperation = 1;
        const bool accepted = run(true, -1, scene.view, scene.window, d, [&](QDialog *panel) {
            for (auto *axes : panel->findChildren<QComboBox *>())
                if (axes->findText(QStringLiteral("Asse Y del piano")) >= 0) axes->setCurrentIndex(axes->findText(QStringLiteral("Asse Y del piano")));
            scene.wait();
            require(automatic(panel)->isChecked() && item(panel)->currentIndex() == 1, "rivoluzione fuori dal blocco: unione");
            scene.drag(-60 * free);
            require(item(panel)->currentIndex() == 2 && view.featureHandleValue() * free < 0, "rivoluzione invertita dentro il blocco: sottrazione");
            confirm(panel);
        });
        const auto &cut = view.extrusions_.last();
        require(accepted && cut.mergeOperation == 2 && cut.mergeBodies == QVector<int>{0}, "conferma della rivoluzione sottratta");
        require(std::abs(volume(cut.forgeBody) - (4000 - full * std::abs(cut.revolveAngle) / 60)) < 1e-5, "volume della gola");
    }
    std::cout << "PASS verso dalla maniglia e sottrazione automatica" << std::endl;
}

// Incluso nel friend ViewportInteractionTest.
// Aree racchiuse di uno schizzo: riferimenti, costruzione, file, scelta nella vista e pannelli.
static void sketchAreaRegressions() {
    using namespace ForgeCad;
    const auto volume = [](const ForgeBody &body) {
        require(bool(body), "B-rep per la misura del volume");
        return Kernel::massProperties(*body).volume;
    };
    const auto near = [](double a, double b) { return std::abs(a - b) < 1e-6; };
    const auto circle = [](double x, double y, double r) {
        CurveObject curve;
        curve.tool = DrawingTool::Circle;
        curve.controlPoints = {{x, y}, {x + r, y}};
        recalculateCurve(curve);
        return curve;
    };
    // Rettangolo 10x6 diviso a x = 4, con un cerchio di raggio 1 nella parte destra:
    // tre aree di 24, 36 - pi e pi.
    SketchObject plate;
    plate.segments = {{{0, 0}, {10, 0}}, {{10, 0}, {10, 6}}, {{10, 6}, {0, 6}}, {{0, 6}, {0, 0}}, {{4, 0}, {4, 6}}};
    plate.curves = {circle(7, 3, 1)};
    const QPointF left(2, 3), right(5, 1), hole(7.3, 3.5);  // il centro del cerchio e' un punto trascinabile
    const auto reference = [](const SketchObject &sketch, const QPointF &point) {
        const auto areas = sketchAreas(sketch);
        const int area = sketchAreaAt(areas, point);
        require(area >= 0, "area racchiusa riconosciuta");
        return sketchAreaReference(areas, area);
    };
    const auto extruded = [&](const SketchObject &sketch, const QVector<SketchRegionRef> &areas, QString *error = nullptr, bool surface = false) {
        QString why;
        const auto body = forgeExtrusion(sketch, 2, &why, 0, surface, false, areas);
        if (error) *error = why;
        else require(bool(body), qPrintable(why));
        if (body) require(Kernel::checkBody(*body).empty(), "corpo valido dalle aree");
        return body;
    };
    const auto l = reference(plate, left), r = reference(plate, right), h = reference(plate, hole);
    require(sketchAreas(plate).count() == 3 && sketchAreas(plate).divided(), "tre aree nello schizzo diviso");
    require(near(volume(extruded(plate, {l})), 48) && near(volume(extruded(plate, {r})), 72 - 2 * M_PI)
                && near(volume(extruded(plate, {h})), 2 * M_PI), "ogni area estrusa da sola");
    const auto filled = extruded(plate, {r, h});
    require(near(volume(filled), 72) && filled->faces().size() == 6, "aree adiacenti unite senza facce interne");
    require(near(volume(extruded(plate, {l, r, h})), 120) && extruded(plate, {l, r, h})->faces().size() == 6, "tutte le aree: il rettangolo");
    const auto separate = extruded(plate, {l, h});
    require(near(volume(separate), 48 + 2 * M_PI) && separate->shells().size() == 2, "aree separate: due solidi");
    require(extruded(plate, {l}, nullptr, true)->isSheet() && extruded(plate, {l, h}, nullptr, true)->faces().size() == 5, "aree come sola superficie");

    // Aree che si toccano in un vertice.
    {
        SketchObject cross;
        cross.segments = {{{0, 0}, {4, 0}}, {{4, 0}, {4, 4}}, {{4, 4}, {0, 4}}, {{0, 4}, {0, 0}}, {{2, 0}, {2, 4}}, {{0, 2}, {4, 2}}};
        const auto pair = extruded(cross, {reference(cross, {1, 1}), reference(cross, {3, 3})});
        require(near(volume(pair), 16) && pair->shells().size() == 2, "aree in contatto per un vertice");
    }
    // Il riferimento segue la geometria e non dipende da tratti aggiunti dopo.
    {
        auto changed = plate;
        changed.segments += {{{0, 2}, {4, 5}}, {{-3, 1}, {12, 1}}};
        changed.curves.append(circle(2, 3, 0.5));
        require(near(volume(extruded(changed, {l})), 48) && near(volume(extruded(changed, {r})), 72 - 2 * M_PI), "tratti aggiunti dopo ininfluenti");
        changed = plate;
        changed.segments[4] = {{6, 6}, {6, 0}};
        changed.curves[0] = circle(8, 3, 1);
        // Il tratto percorso al contrario non cambia l'area.
        require(near(volume(extruded(changed, {l})), 72), "area aggiornata con la quota e con il verso del tratto");
        // Raccordo di uno spigolo: il contorno si chiude con l'arco nuovo.
        changed = plate;
        changed.segments[2] = {{10, 6}, {1, 6}};
        changed.segments[3] = {{0, 5}, {0, 0}};
        CurveObject arc;
        arc.tool = DrawingTool::Arc;
        arc.controlPoints = {{1, 5}, {1, 6}, {0, 5}};
        recalculateCurve(arc);
        changed.curves.append(arc);
        require(near(volume(extruded(changed, {l})), 48 - 2 * (1 - M_PI / 4)), "area ritrovata dopo un raccordo");
        QString error;
        changed = plate;
        changed.segmentSources.materialize(5);
        changed.segments.removeAt(4);
        changed.segmentSources.ids.removeAt(4);
        require(!extruded(changed, {l}, &error) && error.contains(QStringLiteral("eliminato")), "lato eliminato: errore esplicito, nessuna area sostituita");
        changed = plate;
        changed.segments[4] = {{20, 0}, {20, 6}};
        require(!extruded(changed, {l}, &error) && !error.isEmpty(), "divisione spostata fuori: errore esplicito");
    }
    // Gemelle: un'ellisse che incrocia un cerchio in quattro punti ha due lunule con gli stessi lati.
    {
        SketchObject twins;
        CurveObject ellipse;
        ellipse.tool = DrawingTool::Ellipse;
        ellipse.controlPoints = {{0, 0}, {4, 0}, {0, 2}};
        recalculateCurve(ellipse);
        twins.curves = {circle(0, 0, 3), ellipse};
        const auto upper = reference(twins, {0, 2.5}), lower = reference(twins, {0, -2.5});
        require(upper.siblings == 2 && upper != lower, "aree gemelle distinte dai frammenti");
        const auto top = extruded(twins, {upper}), bottom = extruded(twins, {lower});
        require(near(volume(top), volume(bottom)) && Kernel::massProperties(*top).centroid.y() > 2 && Kernel::massProperties(*bottom).centroid.y() < -2,
                "ogni gemella resta la sua");
    }
    // Rivoluzione: contano solo le aree scelte, anche se il resto attraversa l'asse.
    {
        auto turned = plate;
        turned.curves.append(circle(-5, 3, 1));
        QString error;
        require(!forgeRevolution(turned, -2, 360, &error) && error.contains(QStringLiteral("attraversa")), "profilo intero a cavallo dell'asse rifiutato");
        const auto body = forgeRevolution(turned, -2, 360, &error, {reference(turned, left)});
        require(body && near(volume(body), 96 * M_PI) && Kernel::checkBody(*body).empty(), qPrintable(QStringLiteral("cilindro dall'area: ") + error));
        const auto ring = forgeRevolution(turned, -2, 90, &error, {reference(turned, hole)});
        require(ring && near(volume(ring), 3.5 * M_PI * M_PI), qPrintable(QStringLiteral("toro parziale: ") + error));
        auto across = plate;
        for (auto &segment : across.segments) segment = {segment.first - QPointF(2, 0), segment.second - QPointF(2, 0)};
        require(!forgeRevolution(across, -2, 360, &error, {reference(across, {0, 3})}) && error.contains(QStringLiteral("attraversa")),
                "area a cavallo dell'asse rifiutata");
    }

    // Un solo schizzo per piu' funzioni; salvataggio e riapertura.
    {
        CadViewport view;
        view.tessellationQuality_ = 0;
        DocumentState state;
        state.sketches = {plate};
        view.loadDocument(state);
        const auto &sketch = view.sketches_.first();
        ExtrusionObject d;
        d.sketchIndex = 0;
        d.distance = 2;
        d.sketchRegions = {reference(sketch, left)};
        require(view.createExtrusion(d, QStringLiteral("Alta")).isEmpty(), "prima funzione");
        d.distance = -1;
        d.sketchRegions = {reference(sketch, right), reference(sketch, hole)};
        d.extrudeSides = 2; d.distance2 = 3;
        require(view.createExtrusion(d, QStringLiteral("Bassa")).isEmpty(), "seconda funzione dallo stesso schizzo");
        ExtrusionObject turn;
        turn.feature = BodyFeature::Revolution; turn.sketchIndex = 0; turn.revolveAxis = -2; turn.revolveAngle = 90;
        turn.sketchRegions = {reference(sketch, hole)};
        require(view.createBody(turn).isEmpty(), "terza funzione dallo stesso schizzo");
        const double volumes[] = {48, 144, 3.5 * M_PI * M_PI};
        for (int i = 0; i < 3; ++i) require(near(volume(view.extrusions_[i].forgeBody), volumes[i]), "tre funzioni, tre insiemi di aree");
        QByteArray data;
        require(encodeDocument(view.documentState(), data, false).isEmpty(), "documento con aree salvato");
        DocumentState restored;
        require(decodeDocument(data, restored).isEmpty(), "documento con aree riletto");
        for (int i = 0; i < 3; ++i)
            require(restored.extrusions[i].sketchRegions == view.extrusions_[i].sketchRegions, "aree conservate nel file");
        CadViewport reopened;
        reopened.tessellationQuality_ = 0;
        reopened.loadDocument(restored);
        for (int i = 0; i < 3; ++i) {
            auto rebuilt = reopened.extrusions_[i];
            rebuilt.forgeBody.reset();
            buildGeometry(rebuilt, i, reopened.sketches_, reopened.extrusions_);
            require(near(volume(rebuilt.forgeBody), volumes[i]), "rigenerazione dalle aree salvate");
        }
    }

    struct Scene {
        QMainWindow window;
        CadViewport *view = new CadViewport(&window);
        Scene() {
            view->tessellationQuality_ = 0;
            window.setCentralWidget(view);
            window.resize(1000, 700);
            view->resize(1000, 700);
        }
        QPointF at(const QPointF &p) { return view->projectWorldPoint(ForgeCad::sketchToDisplay(p, view->sketches_.first())); }
        void send(QEvent::Type type, const QPointF &where, Qt::KeyboardModifiers keys = {}) {
            QMouseEvent event(type, where, view->mapToGlobal(where), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                              type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, keys);
            QApplication::sendEvent(view, &event);
        }
        void click(const QPointF &p, Qt::KeyboardModifiers keys = {}) {
            send(QEvent::MouseMove, at(p), keys);
            send(QEvent::MouseButtonPress, at(p), keys);
            send(QEvent::MouseButtonRelease, at(p), keys);
        }
        void wait() {
            QElapsedTimer timer; timer.start();
            while ((view->previewPending() || view->previewRunning_ || (view->previewTimer_ && view->previewTimer_->isActive())) && timer.elapsed() < 15000)
                QApplication::processEvents();
            require(view->preview_.valid, qPrintable(QStringLiteral("anteprima: ") + view->previewError()));
        }
    };
    const auto run = [&](bool revolution, int replaced, Scene &scene, const ExtrusionObject &initial, const std::function<void(QDialog *)> &steps) {
        std::exception_ptr failure;
        bool visited = false;
        QTimer::singleShot(0, &scene.window, [&] {
            QDialog *panel = nullptr;
            for (auto *dialog : scene.window.findChildren<QDialog *>())
                if (dialog->findChild<QLabel *>(QStringLiteral("sketchAreas"))) panel = dialog;
            try {
                require(panel, "pannello con la scelta delle aree");
                steps(panel);
                visited = true;
            } catch (...) { failure = std::current_exception(); if (panel) panel->reject(); }
        });
        CadViewport *view = scene.view;
        const auto apply = [&](const ExtrusionObject &d) {
            if (replaced >= 0) return view->updateBody(replaced, d);
            return revolution ? view->createBody(d) : view->createExtrusion(d, QStringLiteral("Dal pannello"));
        };
        const bool accepted = revolution ? revolutionDialog(&scene.window, view, QStringLiteral("Rivoluzione"), replaced, initial, replaced >= 0, apply)
                                         : extrusionDialog(&scene.window, view, QStringLiteral("Estrusione"), replaced, initial, apply);
        if (failure) std::rethrow_exception(failure);
        require(visited, "passi del pannello eseguiti");
        return accepted;
    };
    const auto confirm = [](QDialog *panel) { panel->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click(); };
    const auto label = [](QDialog *panel) { return panel->findChild<QLabel *>(QStringLiteral("sketchAreas"))->text(); };

    Scene scene;
    auto &view = *scene.view;
    {
        // Un blocco sotto lo schizzo: dentro le aree il clic non sceglie la sua faccia.
        DocumentState state;
        state.sketches = {plate};
        ExtrusionObject block;
        block.feature = BodyFeature::Primitive;
        const double origin[] = {-1, -1, -3}, size[] = {12, 8, 2};
        for (int k = 0; k < 3; ++k) { block.primitive.origin[k] = origin[k]; block.primitive.size[k] = size[k]; }
        state.extrusions = {block};
        view.loadDocument(state);
        view.selectSketch(0);
    }
    const int entities = view.sketches_.first().segments.size() + view.sketches_.first().curves.size();
    const auto shown = [&] { return view.sketchAreasOf(0, view.sketchRegions_); };
    const auto pixel = [&](const QPointF &p) {
        QImage image(view.size(), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::black);
        QPainter painter(&image);
        view.drawSketchAreas(painter);
        return image.pixelColor(scene.at(p).toPoint());
    };
    scene.send(QEvent::MouseMove, scene.at({-0.4, 3}));
    const auto idle = pixel(left);
    require(idle != QColor(Qt::black) && pixel({-0.4, 3}) == QColor(Qt::black), "aree riconosciute visibili nello schizzo");
    scene.send(QEvent::MouseMove, scene.at(left));
    require(view.sketchAreaHover_ >= 0 && pixel(left).lightness() > idle.lightness() && pixel(right) == idle, "area sotto il puntatore evidenziata");
    scene.send(QEvent::MouseMove, scene.at({4, 2}));
    require(view.sketchAreaHover_ < 0, "sul tratto ha priorità il tratto");
    scene.click(left);
    require(shown().size() == 1 && pixel(left).yellow() > pixel(left).blue(), "clic: area selezionata");
    scene.click(right, Qt::ShiftModifier);
    require(shown().size() == 2, "Maiusc aggiunge");
    scene.click(left, Qt::ShiftModifier);
    require(shown().size() == 1, "Maiusc toglie");
    scene.click(hole);
    require(shown().size() == 1 && shown() == view.sketchAreasOf(0, {reference(view.sketches_.first(), hole)}), "un clic semplice sostituisce la scelta");
    require(view.sketches_.first().segments.size() + view.sketches_.first().curves.size() == entities, "nessun riferimento esterno creato dentro un'area");
    scene.click({4, 2});
    require(view.sketchRegions_.isEmpty() && view.sketchSelections_.size() == 1, "scegliendo un tratto la selezione delle aree si svuota");
    scene.click(left);
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&view, &escape);
    require(view.sketchRegions_.isEmpty() && view.sketchMode_, "Esc toglie le aree e resta nello schizzo");
    const auto depth = view.extrusions_.size();
    scene.click(left);
    {
        // Prima funzione con le aree scelte nello schizzo.
        const SketchViewUnlock unlock(&view);
        ExtrusionObject d;
        d.sketchIndex = 0; d.distance = 2;
        d.sketchRegions = view.initialSketchRegions(0);
        require(run(false, -1, scene, d, [&](QDialog *panel) {
            scene.wait();
            require(label(panel).startsWith(QStringLiteral("1 area")), "il pannello parte dall'area scelta");
            require(near(volume(view.preview_.geometry), 48), "anteprima della sola area");
            // La maniglia parte dal centro dell'area, non da quello dello schizzo.
            require((view.featureHandleSketchCenter(view.featureHandleDefinition_) - sketchToDisplay({2, 3}, view.sketches_.first())).length() < 1e-5, "maniglia sull'area");
            scene.click(hole);
            scene.wait();
            require(label(panel).startsWith(QStringLiteral("2 aree")) && near(volume(view.preview_.geometry), 48 + 2 * M_PI), "clic nella vista: area aggiunta");
            scene.click(hole);
            scene.wait();
            confirm(panel);
        }), "conferma con un'area");
        view.clearSketchRegions();
    }
    require(view.sketchMode_ && view.extrusions_.size() == depth + 1 && near(volume(view.extrusions_.last().forgeBody), 48), "prima funzione creata nello schizzo");
    view.endSketchMode();
    view.camera_.yaw_ = 25; view.camera_.pitch_ = 30;
    {
        // Seconda funzione fuori dallo schizzo, scelta tutta nella vista ruotata.
        ExtrusionObject d;
        d.sketchIndex = 0; d.distance = -0.5; d.mergeAuto = false;
        d.sketchRegions = view.initialSketchRegions(0);
        require(d.sketchRegions.isEmpty(), "con piu' aree si parte da tutto il profilo");
        require(run(false, -1, scene, d, [&](QDialog *panel) {
            auto *all = panel->findChild<QPushButton *>(QStringLiteral("sketchAreasAll"));
            require(label(panel).startsWith(QStringLiteral("Tutto il profilo")) && !all->isVisibleTo(panel), "profilo intero all'apertura");
            panel->findChild<QCheckBox *>(QStringLiteral("resultAutomaticCut"))->setChecked(false);
            scene.click(right);
            scene.wait();
            require(near(volume(view.preview_.geometry), 0.5 * (36 - M_PI)), "area scelta nella vista ruotata");
            scene.click(right);
            require(label(panel).startsWith(QStringLiteral("Tutto il profilo")), "tolta l'ultima area torna tutto il profilo");
            scene.click(hole);
            all->click();
            require(view.areaPickReferences_.isEmpty(), "ripristino di tutto il profilo");
            scene.click(hole);
            scene.wait();
            confirm(panel);
        }), "conferma della seconda funzione");
    }
    require(near(volume(view.extrusions_.last().forgeBody), 0.5 * M_PI) && view.areaPickChanged_ == nullptr, "seconda funzione dallo stesso schizzo");
    {
        ExtrusionObject d;
        d.feature = BodyFeature::Revolution; d.sketchIndex = 0; d.revolveAxis = -2; d.revolveAngle = 90;
        require(run(true, -1, scene, d, [&](QDialog *panel) {
            for (auto *axes : panel->findChildren<QComboBox *>())
                if (axes->findText(QStringLiteral("Asse Y del piano")) >= 0) axes->setCurrentIndex(axes->findText(QStringLiteral("Asse Y del piano")));
            panel->findChild<QCheckBox *>(QStringLiteral("resultAutomaticCut"))->setChecked(false);
            scene.click(hole);
            scene.wait();
            require(near(volume(view.preview_.geometry), 3.5 * M_PI * M_PI), "rivoluzione dell'area scelta");
            confirm(panel);
        }), "conferma della rivoluzione");
    }
    const int turned = int(view.extrusions_.size()) - 1;
    require(view.extrusions_.last().sketchRegions.size() == 1, "area della rivoluzione nel documento");
    require(run(true, turned, scene, view.extrusions_.last(), [&](QDialog *panel) {
        scene.wait();
        require(label(panel).startsWith(QStringLiteral("1 area")), "in modifica si ritrova l'area salvata");
        scene.click(right);
        scene.wait();
        confirm(panel);
    }) && view.extrusions_.at(turned).sketchRegions.size() == 2, "area aggiunta in modifica");
    view.undo();
    require(view.extrusions_.at(turned).sketchRegions.size() == 1, "Undo della modifica");

    // Un rettangolo con i tratti che sporgono: l'area e' gia' scelta.
    {
        SketchObject loose;
        loose.segments = {{{-1, 0}, {5, 0}}, {{4, -1}, {4, 4}}, {{5, 3}, {-1, 3}}, {{0, 4}, {0, -1}}};
        DocumentState state;
        state.sketches = {loose};
        CadViewport other;
        other.loadDocument(state);
        const auto areas = other.initialSketchRegions(0);
        require(areas.size() == 1 && near(volume(extruded(other.sketches_.first(), areas)), 24), "contorno chiuso da tratti che sporgono");
    }
    // Costo del riconoscimento: griglia di 40x40 aree.
    {
        SketchObject grid;
        for (int i = 0; i <= 40; ++i) grid.segments += {{{double(i), 0.}, {double(i), 40.}}, {{0., double(i)}, {40., double(i)}}};
        QElapsedTimer timer; timer.start();
        const auto areas = sketchAreas(grid);
        const auto recognised = timer.nsecsElapsed() / 1e6;
        require(areas.count() == 1600, "griglia riconosciuta");
        timer.restart();
        const auto refs = QVector<SketchRegionRef>{reference(grid, {0.5, 0.5}), reference(grid, {20.5, 20.5})};
        require(near(volume(extruded(grid, refs)), 4), "due aree della griglia");
        std::cout << "griglia 1600 aree " << recognised << " ms, due aree estruse " << timer.nsecsElapsed() / 1e6 << " ms" << std::endl;
    }
    std::cout << "PASS aree racchiuse dello schizzo" << std::endl;
}

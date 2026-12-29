// Incluso nel friend ViewportInteractionTest. Interagisce con il menu vero
// e col dialogo di conferma, senza preparare file sul disco.
    static void sketchOverlapMenuRegressions() {
        using namespace ForgeCad;
        CadViewport view;
        view.resize(940, 700);
        const bool native = QGuiApplication::platformName() != QStringLiteral("offscreen");
        if (native) { view.show(); view.activateWindow(); QApplication::processEvents(); }
        const int delay = native ? 30 : 0;
        SketchObject sketch;
        const QPointF center(6., 4.);
        const QPointF x(5., 0.), y(0., 5.);
        const auto arc = [&](QPointF a, QPointF b) {
            CurveObject curve;
            curve.tool = DrawingTool::Arc;
            curve.controlPoints = {center, center + a, center + b};
            recalculateCurve(curve, 0);
            sketch.curves.append(curve);
        };
        arc(x, y); arc(y, -x); arc(-x, -y);
        CurveObject point;
        point.tool = DrawingTool::Point;
        point.controlPoints = {{0., 0.}};
        recalculateCurve(point, 0);
        sketch.curves.append(point);
        sketch.segments = {{{-10., -4.}, {-3., -4.}}, {{-3., -4.}, {-3., -9.}}, {{3., -4.00005}, {10., -4.00005}}};
        view.sketches_ = {sketch};
        view.selectSketch(0);
        view.history_.clear();
        const auto at = [&](QPointF p) { return view.projectWorldPoint(view.mapSketchPoint(p, sketch)).toPoint(); };
        const auto choose = [&](QPointF p, QString label, ConstraintRef expected, bool control = false,
                                int confirm = -1, bool release = false) {
            QObject scope;
            QStringList entries;
            bool hovered = false, activated = false, dialogOk = false;
            QTimer::singleShot(delay, &scope, [&] {
                auto *menu = view.findChild<QMenu *>(QStringLiteral("sketchContextMenu"));
                if (!menu || !menu->isVisible()) return;
                QAction *target = nullptr;
                for (auto *action : menu->actions()) {
                    if (action->objectName() == QStringLiteral("sketchChooseReference")) entries.append(action->text());
                    if (action->text() == label) target = action;
                }
                if (!target) { menu->close(); return; }
                menu->setActiveAction(target);
                hovered = view.sketchMenuHover_ == expected;
                if (confirm >= 0) QTimer::singleShot(delay, &scope, [&] {
                    auto *dialog = view.findChild<QDialog *>(QStringLiteral("sketchLinkSupportDialog"));
                    if (!dialog) return;
                    auto *list = dialog->findChild<QListWidget *>();
                    auto *buttons = dialog->findChild<QDialogButtonBox *>();
                    if (!list || !buttons || !list->count()) { dialog->reject(); return; }
                    const auto text = list->item(0)->text();
                    dialogOk = view.sketches_.at(0).supportGroups.isEmpty() && !view.canUndo()
                        && (expected.kind == 1
                            ? list->count() == 2 && text.contains("centro") && text.contains("raggio")
                            : list->count() == 1 && text.contains("angolo") && text.contains(QLocale().toString(5.e-5, 'g', 8)));
                    buttons->button(confirm ? QDialogButtonBox::Ok : QDialogButtonBox::Cancel)->click();
                });
                QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, control ? Qt::ControlModifier : Qt::NoModifier);
                QApplication::sendEvent(menu, &enter);
                activated = true;
            });
            const auto pos = at(p);
            if (release) {
                view.contextPending_ = true;
                view.rightDragged_ = false;
                view.lastMousePosition_ = pos;
                QMouseEvent mouse(QEvent::MouseButtonRelease, pos, view.mapToGlobal(pos), Qt::RightButton, Qt::NoButton, Qt::NoModifier);
                view.mouseReleaseEvent(&mouse);
            } else {
                QContextMenuEvent event(QContextMenuEvent::Keyboard, pos, view.mapToGlobal(pos));
                view.contextMenuEvent(&event);
            }
            if (!activated) std::cerr << "Voce mancante " << label.toStdString() << std::endl;
            require(activated && hovered && view.sketchMenuHover_.kind < 0, "il menu evidenzia l'identità scelta e poi la rilascia");
            require(confirm < 0 || dialogOk, "scarti visibili prima di ricollegare, senza modifica o Undo anticipato");
            return entries;
        };
        QVector<ConstraintRef> panel;
        view.setConstraintPanelCallback([&] { panel = view.constraintSelection(); });
        auto entries = choose(center, "Centro - Arco 2", {1, 1, 0});
        require(entries == QStringList{"Centro - Arco 1", "Centro - Arco 2", "Centro - Arco 3"}
                && panel == QVector<ConstraintRef>{{1, 1, 0}}, "fra tre centri il pannello riceve il secondo");
        entries = choose({-3., -4.}, "Estremo 1 - Segmento 2", {0, 1, 0}, true);
        require(entries.contains("Estremo 2 - Segmento 1") && entries.contains("Segmento 1") && entries.contains("Segmento 2")
                && panel == QVector<ConstraintRef>{{1, 1, 0}, {0, 1, 0}}, "Ctrl aggiunge l'estremo richiesto fra due coincidenti");
        choose({-3., -4.}, "Segmento 2", {0, 1, -1});
        require(panel == QVector<ConstraintRef>{{0, 1, -1}}, "scelta del tratto invece dell'estremo");
        entries = choose({}, "Punto 4", {1, 3, 0});
        require(entries.size() == 2 && entries.contains("Origine") && panel == QVector<ConstraintRef>{{1, 3, 0}},
                "punto isolato sovrapposto all'origine senza voci doppie");
        choose({}, "Origine", {2, 0, -1});
        require(panel == QVector<ConstraintRef>{{2, 0, -1}}, "origine distinta dal punto");
        require(view.beginDimensionTool().isEmpty(), "Quota in attesa di un secondo riferimento");
        choose(center, "Centro - Arco 3", {1, 2, 0}, false, -1, true);
        require(panel == QVector<ConstraintRef>{{2, 0, -1}, {1, 2, 0}} && view.dimensionPreviewValid_,
                "rilascio del destro in Quota conserva il primo riferimento e sceglie il terzo centro");
        view.setDrawingTool(DrawingTool::Select);
        view.setConstraintPanelCallback({});
        require(!view.canUndo(), "selezioni senza Undo");
        {
            QObject scope;
            bool opened = false;
            QTimer::singleShot(0, &scope, [&] {
                if (auto *menu = view.findChild<QMenu *>("sketchContextMenu")) { opened = true; menu->close(); }
            });
            const auto pos = at(center);
            view.rightDragged_ = true;
            QContextMenuEvent dragged(QContextMenuEvent::Mouse, pos, view.mapToGlobal(pos));
            view.contextMenuEvent(&dragged);
            view.rightDragged_ = false;
            require(!opened && !view.canUndo(), "la rotazione con il destro non apre il menu");
        }
        const QPointF line(-6., -4.);
        require(choose(line, "Ricollega segmenti…", {0, 0, -1}, false, 0).isEmpty(),
                "singolo elemento senza elenco di scelta");
        require(!view.canUndo() && view.sketches_.at(0).supportGroups.isEmpty(), "annullare la conferma non modifica lo schizzo");
        const auto &samples = sketch.curves.at(0).samples;
        const auto middle = samples.at(samples.size() / 2);
        choose(middle, "Ricollega archi…", {1, 0, -1}, false, 1);
        require(view.canUndo() && view.sketches_.at(0).supportGroups.size() == 1
            && view.sketches_.at(0).supportGroups.front().members.size() == 3, "conferma unica dei tre archi");
        choose(middle, "Scollega dall'originale", {1, 0, -1});
        require(!sketchSupportLinked(view.sketches_.at(0), {1, 0}) && sketchSupportLinked(view.sketches_.at(0), {1, 2}),
                "scollega il pezzo richiesto, lascia legati gli altri");
        view.undo();
        require(sketchSupportLinked(view.sketches_.at(0), {1, 0}), "Annulla Scollega");
        view.undo();
        require(!view.canUndo() && view.sketches_.at(0).supportGroups.isEmpty(), "Annulla Ricollega in un passo");
        view.redo();
        require(sketchSupportLinked(view.sketches_.at(0), {1, 0}), "Ripeti Ricollega");
        view.redo();
        require(!sketchSupportLinked(view.sketches_.at(0), {1, 0}) && sketchSupportLinked(view.sketches_.at(0), {1, 2}),
                "Ripeti Scollega");
        std::cout << "PASS menu schizzo sovrapposti, Vincoli, Quota, scarti, Annulla/Ripeti" << std::endl;
    }

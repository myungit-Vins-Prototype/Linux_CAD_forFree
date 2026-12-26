// Incluso nel friend ViewportInteractionTest: esercita i veri gestori mouse.
    static void sketchEqualDivision() {
        using namespace ForgeCad;
        using namespace ForgeCad::Kernel;
        SketchObject line;
        line.segments = {{{0, 0}, {12, 16}}, {{10.5, 14}, {13, 14}}};
        line.constructionSegments = {0};
        SketchConstraint contact;
        contact.type = ConstraintType::PointOnCurve;
        contact.first = {0, 1, 0};
        contact.second = {0, 0, -1};
        contact.value = 1.;
        line.geometricConstraints = {contact};
        for (int n : {-1, 0, 1, kMaxSketchDivisionParts + 1})
            require(!divideSketchEntity(line, {0, 0}, n).error.isEmpty() && line.segments.size() == 2,
                    "numero di parti non valido senza modifiche");
        const auto split = divideSketchEntity(line, {0, 0}, 4);
        require(split.error.isEmpty() && line.divisions.size() == 1 && line.segments.size() == 6
                && line.divisions.front().parts.size() == 4 && line.geometricConstraints.front().second == ConstraintRef{0, 0, -1},
                "la divisione conserva la sorgente e i vincoli");
        for (int i : line.divisions.front().parts) {
            const auto &s = line.segments.at(i);
            require(line.isConstructionSegment(i) && s.second - s.first == QPointF(3, 4),
                    "segmenti uguali e di costruzione");
        }
        SketchObject measured;
        measured.segments = {{{0, 0}, {20, 0}}};
        auto dimension = makeConstraint(measured, ConstraintType::Distance, {{0, 0, -1}});
        measured.geometricConstraints = {dimension};
        require(divideSketchEntity(measured, {0, 0}, 4).error.isEmpty(), "divisione del segmento quotato");
        measured.geometricConstraints[0].value = 36.;
        require(solveSketch(measured).ok, "modifica della quota sorgente");
        for (int i : measured.divisions[0].parts)
            require(std::abs(QLineF(measured.segments[i].first, measured.segments[i].second).length() - 9.) < 1.e-8,
                    "ogni tratto segue la quota sorgente");
        measured.segments.append({{0, 2}, {5, 2}});
        require(divideSketchEntity(measured, {0, 5}, 3).error.isEmpty()
                && divideSketchEntity(measured, {0, 3}, 2).error.isEmpty() && measured.divisions.size() == 2
                && measured.divisions[1].source == 3 && validSketchDivisions(measured), "due divisioni e compattazione");
        removeSketchEntities(measured, {0}, {});
        require(measured.divisions.size() == 1 && validSketchDivisions(measured) && measured.segments.size() == 4
                && measured.divisions[0].source == 0, "elimina un gruppo e conserva la seconda divisione");
        SketchObject small;
        small.segments = {{{0, 0}, {3 * sketchConnectionTolerance(), 0}}};
        require(!divideSketchEntity(small, {0, 0}, 4).error.isEmpty() && small.segments.size() == 1,
                "rifiuta frammenti troppo corti");
        auto link = std::make_shared<SketchLinkedReference>();
        link->entities = {{0, 0, -1}};
        line.linkedReferences = {link};
        require(!divideSketchEntity(line, {0, 0}, 3).error.isEmpty() && line.segments.size() == 6,
                "divisione bloccata sui riferimenti associativi");

        const auto checkCurve = [](CurveObject curve, int n) {
            recalculateCurve(curve);
            SketchObject sketch;
            sketch.curves = {curve};
            const auto original = curveGeometry(curve).front();
            const auto length = arcLength(*original.curve, original.range);
            const auto preview = previewSketchDivision(sketch, {1, 0}, n);
            const bool circle = curve.tool == DrawingTool::Circle;
            require(preview.error.isEmpty() && preview.cuts.size() == (circle ? n : n - 1)
                    && std::abs(preview.partLength - length / n) < 1.e-8, "tagli e lunghezza in anteprima");
            const auto result = divideSketchEntity(sketch, {1, 0}, n);
            require(result.error.isEmpty() && sketch.curves.size() == n + 1 && sketch.divisions.size() == 1
                    && sketch.divisions[0].parts.size() == n && sketch.curves[0].construction,
                    "sorgente di costruzione e tratti di profilo separati");
            for (int i = 0; i < n; ++i) {
                const auto &part = sketch.curves.at(i + 1);
                require(part.tool == (circle ? DrawingTool::Arc : curve.tool) && part.construction == curve.construction,
                        "tipo della curva divisa");
                const auto geometry = curveGeometry(part).front();
                require(std::abs(arcLength(*geometry.curve, geometry.range) - length / n) < 1.e-8,
                        "lunghezza uniforme sulla geometria risultante");
                for (double f : {0., 0.3, 0.7, 1.}) {
                    const auto p = geometry.curve->point(geometry.range.lo + f * geometry.range.length());
                    require(projectPoint(*original.curve, p, original.range).distance < 1.e-8, "forma della curva invariata");
                }
                const int start = part.tool == DrawingTool::Arc ? 1 : 0;
                if (i || circle) {
                    const auto &previous = sketch.curves.at(1 + (i + n - 1) % n);
                    require(part.controlPoints[start] == previous.controlPoints.back()
                            && QLineF(preview.cuts.at(circle ? i : i - 1), part.controlPoints[start]).length() < 1.e-8,
                            "taglio comune identico e coerente con l'anteprima");
                }
            }
            DocumentState document, restored;
            document.sketches = {sketch};
            QByteArray bytes;
            require(encodeDocument(document, bytes, false).isEmpty() && decodeDocument(bytes, restored).isEmpty()
                    && restored.sketches.size() == 1 && restored.sketches[0].divisions.size() == 1
                    && restored.sketches[0].divisions[0].parts.size() == n, "divisione associativa PRT senza cache");
            auto &loaded = restored.sketches.front();
            if (circle) require(loaded.curves[1].controlPoints[1] == curve.controlPoints[1], "origine sul raggio del cerchio");
            const auto checkLengths = [&](int count) {
                const auto source = curveGeometry(loaded.curves.front()).front();
                const double target = arcLength(*source.curve, source.range) / count;
                require(loaded.divisions.size() == 1 && loaded.divisions[0].parts.size() == count
                        && loaded.curves.size() == count + 1, "nessuna divisione annidata");
                for (int i : loaded.divisions[0].parts) {
                    const auto shape = curveGeometry(loaded.curves.at(i));
                    require(shape.size() == 1 && std::abs(arcLength(*shape.front().curve, shape.front().range) - target) < 1.e-8,
                            "lunghezza uniforme dopo modifica di numero o sorgente");
                }
            };
            checkLengths(n);
            require(divideSketchEntity(loaded, {1, 1}, n + 2).error.isEmpty(), "aumenta le parti dal tratto selezionato");
            checkLengths(n + 2);
            if (curve.tool == DrawingTool::Spline) loaded.curves[0].tangentHandles[0].second += QPointF(2, 6);
            else if (curve.tool == DrawingTool::Nurbs) loaded.curves[0].weights[1] = 2.6;
            else loaded.curves[0].controlPoints[1] += QPointF(0, -3);
            require(solveSketch(loaded).ok, "rigenerazione della divisione dopo modifica della curva");
            checkLengths(n + 2);
            require(divideSketchEntity(loaded, {1, 0}, 3).error.isEmpty(), "riduci le parti dopo riapertura");
            checkLengths(3);
            loaded.divisions[0].parts[1] = 0;
            require(!validSketchDivisions(loaded) && !encodeDocument(restored, bytes, false).isEmpty(),
                    "esclusi cicli e indici duplicati");
        };
        CurveObject curve;
        curve.tool = DrawingTool::Circle;
        curve.controlPoints = {{3, 4}, {3, -6}};
        checkCurve(curve, 2);
        checkCurve(curve, 7);
        curve.tool = DrawingTool::Arc;
        curve.controlPoints.append({13, 4});
        checkCurve(curve, 3);
        curve = {};
        curve.tool = DrawingTool::Spline;
        curve.controlPoints = {{0, 0}, {1, 4}, {26, 6}, {28, -8}};
        checkCurve(curve, 9);
        curve.controlPoints = {{0, 0}, {5, 0}, {10, 0}};
        checkCurve(curve, 2); // Divisione esatta su un nodo esistente.
        curve = {};
        curve.tool = DrawingTool::Nurbs;
        curve.construction = true;
        curve.degree = 2;
        curve.controlPoints = {{0, 0}, {3, 8}, {12, 4}, {17, -6}, {30, 2}};
        curve.weights = {1, .32, 2, 1.4, 1};
        curve.knots = {2, 2, 2, 2.2, 7, 10, 10, 10};
        checkCurve(curve, 11);
    }

    static void sketchDividePanel() {
        QMainWindow window;
        CadViewport view(&window);
        view.resize(800, 600);
        view.createSketch(0, QStringLiteral("Divisione"));
        view.sketches_[0].segments = {{{-3, 0}, {3, 0}}};
        bool opened = false, picked = false, preview = false;
        const auto findPanel = [&] {
            auto *panel = window.findChild<QDialog *>();
            if (!panel)
                for (auto *widget : QApplication::topLevelWidgets())
                    if (auto *other = qobject_cast<QDialog *>(widget)) other->reject();
            return panel;
        };
        QTimer::singleShot(0, &window, [&] {
            auto *dialog = findPanel();
            if (!dialog) return;
            auto *buttons = dialog->findChild<QDialogButtonBox *>();
            auto *count = dialog->findChild<QSpinBox *>();
            opened = buttons && count && !buttons->button(QDialogButtonBox::Ok)->isEnabled();
            if (opened) {
                const auto at = view.projectWorldPoint(view.mapSketchPoint(QPointF(2, 0), view.sketches_[0]));
                QMouseEvent press(QEvent::MouseButtonPress, at, at, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                view.mousePressEvent(&press);
                QMouseEvent release(QEvent::MouseButtonRelease, at, at, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                view.mouseReleaseEvent(&release);
                picked = buttons->button(QDialogButtonBox::Ok)->isEnabled();
                count->setValue(5);
                preview = view.sketchDivisionPreview_.size() == 4 && view.sketches_[0].segments.size() == 1;
            }
            dialog->reject();
        });
        require(!sketchDivideDialog(&window, &view) && opened && picked && preview && !view.sketchEditSelectionCallback_
                && view.sketchDivisionPreview_.isEmpty() && view.sketches_[0].segments.size() == 1,
                "Dividi selezione, anteprima e annullamento");
        view.sketchSelections_ = {{0, 0}};
        QTimer::singleShot(0, &window, [&] {
            if (auto *dialog = findPanel()) {
                dialog->findChild<QSpinBox *>()->setValue(4);
                auto *ok = dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
                if (ok->isEnabled()) ok->click();
                else dialog->reject();
            }
        });
        require(sketchDivideDialog(&window, &view) && view.sketches_[0].segments.size() == 5
                && view.sketches_[0].divisions.size() == 1 && view.sketchDivisionPreview_.isEmpty(),
                "Dividi conferma con preselezione e legame persistente");
        view.undo();
        require(view.sketches_[0].segments.size() == 1 && view.sketches_[0].divisions.isEmpty(), "Undo singolo di Dividi");
        view.redo();
        require(view.sketches_[0].segments.size() == 5, "Redo di Dividi");
        view.selectSketch(0);
        view.sketchSelections_ = {{0, 3}};
        bool stored = false;
        QTimer::singleShot(0, &window, [&] {
            if (auto *dialog = findPanel()) {
                auto *box = dialog->findChild<QSpinBox *>();
                stored = box->value() == 4 && view.sketchDivisionPreview_.size() == 3;
                box->setValue(6);
                dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            }
        });
        require(sketchDivideDialog(&window, &view) && stored && view.sketches_[0].divisions[0].parts.size() == 6,
                "modifica da pannello della divisione esistente");
        view.pointDragPosition_ = {3, 0};
        view.dragSnapshot_ = view.documentState();
        view.dragRecorded_ = false;
        view.dragSketchPoint({9, 0});
        for (int i : view.sketches_[0].divisions[0].parts)
            require(view.sketches_[0].segments[i].second - view.sketches_[0].segments[i].first == QPointF(2, 0),
                    "divisione uniforme durante il trascinamento");
        view.undo();
        require(view.sketches_[0].divisions[0].parts.size() == 6 && view.sketches_[0].segments[0].second == QPointF(3, 0),
                "Undo del trascinamento conserva il numero di parti");
        view.undo();
        require(view.sketches_[0].divisions[0].parts.size() == 4, "Undo del numero di parti");
    }

    static void sketchInputFeedback() {
        QString renderer;
        CadViewport view;
        view.resize(720, 520);
        view.sketches_ = {SketchObject{}};
        view.selectSketch(0);
        view.geometrySnap_ = view.originSnap_ = true;
        view.gridSnap_ = false;
        view.setDrawingTool(DrawingTool::Circle);

        const auto screenshot = qEnvironmentVariable("FORGECAD_TEST_SKETCH_FEEDBACK_SCREENSHOT");
        if (!screenshot.isEmpty()) {
            view.setRendererCallback([&renderer](const QString &description) { renderer = description; });
            view.setAntialiasing(8);
            view.show();
            for (int attempt = 0; attempt < 100 && !view.isValid(); ++attempt) QTest::qWait(20);
            const auto requested = qgetenv("FORGECAD_RENDERER");
            const auto expected = requested == "bgfx-vulkan" ? QStringLiteral("bgfx Vulkan") : QStringLiteral("bgfx OpenGL");
            require(view.isValid() && view.annotationSurface_ && renderer.contains(expected), "backend bgfx nativo attivo");
            require(view.antialiasing() == 8, "MSAA 8x attivo nella prova bgfx");
        }
        const auto project = [&](const QPointF &point) {
            return view.projectWorldPoint(view.mapSketchPoint(point, view.sketches_.first()));
        };
        const auto send = [&](QEvent::Type type, const QPointF &at) {
            const bool press = type == QEvent::MouseButtonPress;
            QMouseEvent event(type, at, view.mapToGlobal(at),
                              type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                              press ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(&view, &event);
        };
        const auto click = [&](const QPointF &at) {
            send(QEvent::MouseButtonPress, at);
            send(QEvent::MouseButtonRelease, at);
        };
        const auto capture = [&] {
            if (!screenshot.isEmpty()) QTest::qWait(35);
            const auto dpr = view.devicePixelRatioF();
            QImage image(view.size() * dpr, QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(dpr);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            if (screenshot.isEmpty()) view.drawViewportAnnotations(painter);
            else view.annotationSurface_->render(&painter, {}, QRegion(), QWidget::DrawChildren);
            painter.end();
            return image;
        };
        const auto hasInk = [](const QImage &image, const QPointF &point, int minimumGreen, int maximumGreen) {
            const QPoint center = (point * image.devicePixelRatio()).toPoint();
            const auto region = QRect(center - QPoint(2, 2), QSize(5, 5)).intersected(image.rect());
            for (int y = region.top(); y <= region.bottom(); ++y)
                for (int x = region.left(); x <= region.right(); ++x) {
                    const auto ink = image.pixelColor(x, y);
                    if (ink.alpha() >= 95 && ink.red() > 200 && ink.green() >= minimumGreen
                        && ink.green() <= maximumGreen && ink.blue() < 90) return true;
                }
            return false;
        };

        const QPointF origin = project({});
        const QPointF nearOrigin = origin + QPointF(3, 2);
        send(QEvent::MouseMove, nearOrigin);
        require(view.lastSnapKind_ != SnapKind::None && view.lastSnapPoint_ == QPointF(), "snap reale all'origine");
        const auto snap = capture();
        require(hasInk(snap, origin + QPointF(5.5, 0), 180, 240)
                && hasInk(snap, origin + QPointF(0, -5.5), 180, 240), "cerchio di snap nelle annotazioni");

        view.setDrawingTool(DrawingTool::Line); // Il comando Linea usa Polilinea.
        click(origin + QPointF(-130, 85));
        send(QEvent::MouseMove, nearOrigin);
        require(view.hasPendingPoint_ && view.currentInference_.point == QPointF()
                && view.sketches_.first().segments.isEmpty(), "prima del secondo clic lo snap non crea il segmento");
        const auto start = project(view.pendingPoint_);
        const auto midpoint = (start + project(view.currentInference_.point)) * 0.5;
        const auto preview = capture();
        require(hasInk(preview, midpoint, 80, 155), "anteprima della polilinea prima del secondo clic");
        require(hasInk(preview, start + QPointF(0, 4), 80, 155)
                && !hasInk(preview, start - QPointF(8, 0), 80, 155), "il punto iniziale è un marcatore circolare");
        if (!screenshot.isEmpty()) {
            auto scene = view.grabFramebuffer();
            require(!scene.isNull(), "scena bgfx acquisita");
            scene.setDevicePixelRatio(view.devicePixelRatioF());
            QPainter painter(&scene);
            painter.drawImage(QPointF(), preview);
            painter.end();
            require(scene.save(screenshot), "cattura dello snap e del tratto in anteprima");
            std::cout << renderer.toStdString() << std::endl;
        }
        click(nearOrigin);
        send(QEvent::MouseMove, origin + QPointF(110, 75));
        require(view.hasPendingPoint_ && view.sketches_.first().segments.size() == 1, "la polilinea prosegue dal punto confermato");
        const auto nextMidpoint = (project(view.pendingPoint_) + project(view.currentInference_.point)) * 0.5;
        require(hasInk(capture(), nextMidpoint, 80, 155), "anteprima del tratto successivo");
        QKeyEvent cancel(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(&view, &cancel);
        require(!view.hasPendingPoint_ && view.sketches_.first().segments.size() == 1
                && !hasInk(capture(), nextMidpoint, 80, 155), "Esc toglie l'anteprima e conserva il tratto confermato");
    }

    static void sketchMarkerPixels() {
        using namespace ForgeCad::Gui;
        CadViewport view;
        view.resize(800, 570);
        SketchObject work;
        for (int i = 0; i < 80; ++i) {
            const double x = (i % 10) * 8.13 - 38., y = (i / 10) * 7.07 - 25.;
            work.segments.append({{x, y}, {x + 5.32, y + 1.17}});
        }
        view.sketches_ = {work};
        view.selectSketch(0);
        view.camera_.autoFit_ = false;
        view.camera_.zoom_ = 72;
        view.camera_.panX_ = view.camera_.panY_ = 0;
        SketchMarkerLayer markers;
        QPicture base;
        {
            QPainter painter(&base);
            view.drawViewportAnnotations(painter, &markers);
        }
        require(markers.batches.size() == 2 && markers.batches[0].points.size() == 160
                && markers.batches[1].points.size() == 80 && !markers.foreground.isNull(),
                "il fotogramma conserva tutti gli estremi, punti medi e annotazioni");
        const auto first = view.projectWorldPoint(view.mapActiveSketchPoint(work.segments.first().first));
        require(markers.batches.first().points.first() == first, "posizione subpixel registrata");
        view.camera_.panX_ += 5;
        require(markers.batches.first().points.first() == first, "un pan non altera la scena già pubblicata");
        // Riferimento vettoriale allo stesso diametro. Incluse fasi frazionarie,
        // cambio di schermo e riuso a scala costante.
        for (double dpr : {1., 1.5, 2., 2., 1.}) {
            QImage reference(view.size() * dpr, QImage::Format_ARGB32_Premultiplied);
            reference.setDevicePixelRatio(dpr);
            reference.fill(Qt::transparent);
            auto actual = reference;
            {
                QPainter painter(&reference);
                painter.setRenderHint(QPainter::Antialiasing);
                for (const auto &batch : markers.batches) {
                    painter.setPen(QPen(batch.color, 7., Qt::SolidLine, Qt::RoundCap));
                    painter.drawPoints(batch.points.constData(), int(batch.points.size()));
                }
            }
            {
                QPainter painter(&actual);
                markers.paint(painter);
            }
            for (const auto &batch : markers.batches)
                for (const auto &point : batch.points)
                    require(actual.pixelColor((point * dpr).toPoint()) == batch.color, "colore pieno al centro di ogni punto");
            qint64 error = 0, coverage = 0;
            for (int y = 0; y < actual.height(); ++y) {
                const auto *a = reinterpret_cast<const QRgb *>(actual.constScanLine(y));
                const auto *b = reinterpret_cast<const QRgb *>(reference.constScanLine(y));
                for (int x = 0; x < actual.width(); ++x) {
                    const int delta = qAbs(qAlpha(a[x]) - qAlpha(b[x]));
                    require(delta <= 12, "antialias del bordo dei punti entro 12 livelli su 255");
                    error += delta;
                    coverage += qAlpha(b[x]);
                }
            }
            require(error * 200 < coverage, "scarto di copertura dei marcatori inferiore allo 0,5%");
        }
        // Il fotogramma dei vincoli deve sopravvivere al cambio di camera,
        // selezione e visibilita' fino all'arrivo della lettura GPU.
        for (int i = 0; i < work.segments.size(); ++i)
            work.geometricConstraints.append(ForgeCad::makeConstraint(work, ConstraintType::Fix, {{0, i, 0}}));
        work.geometricConstraints.append(ForgeCad::makeConstraint(work, ConstraintType::Coincident, {{0, 0, 1}, {0, 1, 0}}));
        view.sketches_[0] = work;
        view.constraintsVisible_ = true;
        view.selectedConstraints_ = {1, 3};
        view.constraintHover_ = 2;
        SketchMarkerLayer frame;
        {
            QPainter painter(&base);
            view.drawViewportAnnotations(painter, &frame);
        }
        require(frame.paintConstraints && !frame.overlay.isNull(), "simboli e selezione nello stesso fotogramma");
        QVector<QImage> expected;
        for (double dpr : {1., 1.5, 2.}) {
            QImage image(view.size() * dpr, QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(dpr);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            view.drawSketchConstraints(painter);
            painter.end();
            expected.append(image);
        }
        view.camera_.panX_ += 5;
        view.constraintsVisible_ = false;
        view.selectedConstraints_.clear();
        view.constraintHover_ = -1;
        for (const auto &reference : expected) {
            QImage image(reference.size(), reference.format());
            image.setDevicePixelRatio(reference.devicePixelRatioF());
            image.fill(Qt::transparent);
            QPainter painter(&image);
            frame.paintConstraints(painter);
            painter.end();
            require(image == reference, "simboli, punti, hover e selezione identici alla pittura diretta");
        }

        // Ancore condivise e individuali devono produrre gli stessi dati.
        const auto groups = ForgeCad::constraintAnchorGroups(work);
        require(groups.size() == work.geometricConstraints.size(), "numero gruppi di ancore");
        for (int i = 0; i < groups.size(); ++i) {
            const auto one = ForgeCad::constraintAnchors(work, work.geometricConstraints.at(i));
            require(one.size() == groups.at(i).size(), "numero di simboli per vincolo");
            for (int j = 0; j < one.size(); ++j) {
                const auto &anchor = groups.at(i).at(j);
                require(anchor.point == one.at(j).point && anchor.direction == one.at(j).direction
                        && anchor.onPoint == one.at(j).onPoint, "ancora del simbolo invariata");
            }
        }
        // Tutti i punti di fissaggio sono distinti. Due gruppi piccoli forzano
        // il riferimento vettoriale senza cambiare disposizione ne' ordine.
        view.constraintsVisible_ = true;
        for (double dpr : {1., 1.5, 2.}) {
            QImage native(view.size() * dpr, QImage::Format_ARGB32_Premultiplied);
            native.setDevicePixelRatio(dpr);
            native.fill(Qt::transparent);
            auto cached = native;
            auto &constraints = view.sketches_[0].geometricConstraints;
            QPainter raster(&cached), vector(&native);
            constraints = work.geometricConstraints;
            view.drawSketchConstraints(raster);
            raster.end();
            constraints = work.geometricConstraints.mid(0, 40);
            view.drawSketchConstraints(vector);
            constraints = work.geometricConstraints.mid(40);
            view.drawSketchConstraints(vector);
            vector.end();
            qint64 error = 0, ink = 0;
            for (int y = 0; y < native.height(); ++y) {
                const auto *a = native.constScanLine(y);
                const auto *b = cached.constScanLine(y);
                for (int x = 0; x < native.width() * 4; ++x) {
                    error += qAbs(int(a[x]) - int(b[x]));
                    ink += a[x];
                }
            }
            require(ink > 0 && error * 200 < ink, "scarto RGBA dei simboli rispetto al vettoriale sotto lo 0,5%");
        }
    }

    static void sketchEditOverlayFeedback() {
        sketchMarkerPixels();
        SketchObject sketch;
        sketch.segments = {{{12, -9}, {32, -19}}, {{-34, -28}, {25, -28}}, {{-30, 39}, {23, 39}}};
        sketch.constructionSegments = {1, 2};
        sketch.symmetryAxes = {2};
        CurveObject spline;
        spline.tool = DrawingTool::Spline;
        spline.controlPoints = {{-32, 12}, {-20, 27}, {-7, 17}};
        spline.tangentHandles = {{{-36, 8}, {-28, 16}}, {{-26, 26}, {-14, 28}}, {{-12, 21}, {-2, 13}}};
        ForgeCad::recalculateCurve(spline);
        sketch.curves = {spline};

        QString renderer;
        CadViewport view;
        view.resize(800, 570);
        view.sketches_ = {sketch};
        view.selectSketch(0);
        view.setPlaneVisible(0, false);
        view.setPlaneVisible(2, false);
        view.setAxesVisible(false);
        view.setGridVisible(false);
        const auto screenshot = qEnvironmentVariable("FORGECAD_TEST_SKETCH_EDIT_SCREENSHOT");
        if (!screenshot.isEmpty()) {
            view.setRendererCallback([&renderer](const QString &description) { renderer = description; });
            view.show();
            for (int attempt = 0; attempt < 100 && !view.isValid(); ++attempt) QTest::qWait(20);
            const auto expected = qEnvironmentVariable("FORGECAD_TEST_SKETCH_EDIT_BACKEND");
            require(view.isValid() && view.annotationSurface_ && !expected.isEmpty() && renderer.contains(expected),
                    "composizione del backend nativo attiva");
        }

        const auto project = [&](const QPointF &point) {
            return view.projectWorldPoint(view.mapSketchPoint(point, view.sketches_.first()));
        };
        const auto capture = [&] {
            const auto dpr = view.devicePixelRatioF();
            QImage image(view.size() * dpr, QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(dpr);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            if (screenshot.isEmpty()) view.drawViewportAnnotations(painter);
            else view.annotationSurface_->render(&painter, {}, QRegion(), QWidget::DrawChildren);
            painter.end();
            return image;
        };
        const auto hasColor = [](const QImage &image, const QPointF &point, const QColor &color) {
            const auto center = (point * image.devicePixelRatio()).toPoint();
            const auto area = QRect(center - QPoint(2, 2), QSize(5, 5)).intersected(image.rect());
            for (int y = area.top(); y <= area.bottom(); ++y)
                for (int x = area.left(); x <= area.right(); ++x) {
                    const auto ink = image.pixelColor(x, y);
                    if (ink.alpha() >= 95 && qAbs(ink.red() - color.red()) <= 8
                        && qAbs(ink.green() - color.green()) <= 8 && qAbs(ink.blue() - color.blue()) <= 8)
                        return true;
                }
            return false;
        };

        const auto base = capture();
        const auto &active = view.sketches_.first();
        const auto &line = active.segments.first();
        const auto &curve = active.curves.first();
        const auto &node = curve.controlPoints.at(1);
        const auto &handle = curve.tangentHandles.at(1).second;
        require(hasColor(base, project(line.first), QColor(255, 217, 38))
                && hasColor(base, project(line.second), QColor(255, 217, 38))
                && hasColor(base, project((line.first + line.second) * .5), QColor(64, 255, 89)),
                "estremi e punto medio della linea visibili senza selezione");
        const QColor tangentColor(139, 91, 246);
        require(hasColor(base, project(node), QColor(255, 89, 191))
                && hasColor(base, project(handle), tangentColor)
                && hasColor(base, project((node + handle) * .5), tangentColor),
                "nodo e freccia tangente della spline con colori distinti");
        const QPointF delta = project(handle) - project(node);
        const QPointF direction = delta / std::hypot(delta.x(), delta.y());
        const QPointF normal(-direction.y(), direction.x());
        const QPointF head = project(handle) - 7.0 * direction;
        require(hasColor(base, head + 4.0 * normal, tangentColor)
                && hasColor(base, head - 4.0 * normal, tangentColor)
                && !hasColor(base, project(handle) + 4.0 * direction, tangentColor),
                "la maniglia ha due alette e termina alla punta della freccia");

        view.sketchCombVisible_ = true;
        const auto &teeth = view.sketchCurveComb(0, curve);
        const auto comb = capture();
        bool combVisible = false;
        for (qsizetype i = 0; i + 1 < teeth.size(); i += 2) {
            const auto &first = teeth.at(i), &second = teeth.at(i + 1);
            const auto mid = (first.position + second.position) * 0.5f;
            const auto &color = first.color;
            if (hasColor(comb, project(QPointF(mid.x(), mid.y())),
                         QColor::fromRgbF(color.x(), color.y(), color.z(), color.w()))) {
                combVisible = true;
                break;
            }
        }
        require(combVisible, "pettine di curvatura nella superficie di annotazioni");
        view.sketchCombVisible_ = false;
        view.previewErrorSketch_ = view.activeSketch_;
        const auto lineQuarter = project(line.first + .25 * (line.second - line.first));
        require(hasColor(capture(), lineQuarter, QColor(255, 217, 51)),
                "contorno della sezione loft in errore nelle annotazioni");
        view.previewErrorSketch_ = -1;

        using Pass = ForgeCad::Gui::ViewportFrame::Pass;
        const auto noArrows = view.buildViewportFrame();
#ifdef FORGECAD_TEST_BGFX
        const bool usesBgfx = dynamic_cast<const ForgeCad::Gui::BgfxViewport *>(view.bgfxSurface_) != nullptr;
#else
        constexpr bool usesBgfx = false;
#endif
        const auto &strokes = noArrows.batches[size_t(usesBgfx ? Pass::SketchStrokes : Pass::Overlay)];
        const QVector4D construction = usesBgfx ? QVector4D(.28f, .72f, .83f, 1) : QVector4D(.55f, .78f, .92f, 1);
        const auto countColor = [&](QVector4D color) {
            return std::count_if(strokes.cbegin(), strokes.cend(), [&](const auto &vertex) { return vertex.color == color; });
        };
        require(countColor(construction) > 2 && countColor({.35f, .92f, .82f, 1}) > 2,
                "costruzioni e assi di simmetria emessi come trattini nella passata dello schizzo");
        view.setAxesVisible(true);
        view.setAxesOnTop(false);
        const auto behind = view.buildViewportFrame();
        require(behind.batches[size_t(Pass::GuideFaces)].size() > noArrows.batches[size_t(Pass::GuideFaces)].size(),
                "punte degli assi nella passata delle guide");
        view.setAxesOnTop(true);
        const auto inFront = view.buildViewportFrame();
        require(inFront.batches[size_t(Pass::PickHighlight)].size() > noArrows.batches[size_t(Pass::PickHighlight)].size(),
                "punte degli assi nella passata in sovrimpressione");
        view.setAxesVisible(false);
        view.latticeTrialOutline_ = {{-3, -12, 0}, {3, -12, 0}};
        const auto lattice = view.buildViewportFrame();
        require(lattice.batches[size_t(Pass::PickHighlight)].size() > noArrows.batches[size_t(Pass::PickHighlight)].size(),
                "contorno della prova volumetrica nel frame del viewport");
        view.latticeTrialOutline_.clear();

        const auto corners = view.planeCorners(1);
        const auto a = view.projectWorldPoint(corners.at(0)), b = view.projectWorldPoint(corners.at(1));
        const auto c = view.projectWorldPoint(corners.at(2));
        require(view.distanceToSegment(c, a, b) < 1e-3, "piano di riferimento visto di taglio");
        const auto planePoint = ((a + b) * .5).toPoint();
        require(view.rect().contains(planePoint), "proiezione del piano dentro il viewport");
        const QColor hover(90, 205, 255);
        require(!hasColor(base, planePoint, hover), "piano neutro prima dell'hover");
        QMouseEvent move(QEvent::MouseMove, planePoint, view.mapToGlobal(planePoint),
                         Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&view, &move);
        const auto hovered = capture();
        require(hasColor(hovered, planePoint, hover) && view.sketches_.first().linkedReferences.isEmpty(),
                "piano evidenziato senza creare il riferimento");
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(&view, &leave);
        require(!hasColor(capture(), planePoint, hover), "l'evidenziazione sparisce quando esce il cursore");
        QApplication::sendEvent(&view, &move);
        for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            QMouseEvent click(type, planePoint, view.mapToGlobal(planePoint), Qt::LeftButton,
                              type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(&view, &click);
        }
        const auto &selected = view.sketches_.first();
        require(selected.linkedReferences.size() == 1 && selected.linkedReferences.first()->source.kind == 1
                && selected.linkedReferences.first()->source.index == 1 && view.sketchSelections_.size() == 1,
                "il clic seleziona l'intersezione associativa XZ per i vincoli");

        if (!screenshot.isEmpty()) {
            auto scene = view.grabFramebuffer();
            require(!scene.isNull(), "scena schizzo acquisita");
            scene.setDevicePixelRatio(view.devicePixelRatioF());
            QPainter painter(&scene);
            painter.drawImage(QPointF(), hovered);
            painter.end();
            require(scene.save(screenshot), "cattura dei marcatori e del piano");
        }

        ExtrusionObject body;
        body.display.edges = {{QVector3D(-5, -12, 0), QVector3D(5, -12, 0)}};
        body.display.edgeIds = {42};
        view.extrusions_.append(std::move(body));
        view.topologyIdsVisible_ = true;
        view.topologyHighlightBody_ = 0;
        view.topologyHighlightEdge_ = 42;
        QImage topology(view.size(), QImage::Format_ARGB32_Premultiplied);
        topology.fill(Qt::transparent);
        QPainter painter(&topology);
        view.drawTopologyHighlight(painter);
        painter.end();
        require(hasColor(topology, view.projectWorldPoint(QVector3D(0, -12, 0)), QColor(90, 245, 255)),
                "contorno dello spigolo topologico nelle annotazioni condivise");
    }

    static void spatialBridgeAfterFreeCurveEdit() {
        using namespace ForgeCad;
        using namespace ForgeCad::Kernel;
        SketchObject sketch;
        sketch.storyId = 7862;
        sketch.beforeFeatureId = 7863;
        CurveObject spline;
        spline.tool = DrawingTool::Spline;
        spline.controlPoints = {{0,0},{10,0},{20,0},{30,5},{40,0}};
        recalculateCurve(spline);
        sketch.curves = {spline};
        const auto anchor = [](double position, bool whole) {
            SpatialBridgeEnd end;
            end.source.kind = 7; end.source.index = 0; end.source.featureId = 7862;
            if (!whole) end.source.element = {1,0,-1};
            end.position = position;
            end.curvature = true;
            return end;
        };
        const auto setup = [](CadViewport &v, const SketchObject &input, SpatialBridgeEnd first, SpatialBridgeEnd last) {
            SpatialCurve3D entity;
            entity.id = 1; entity.spline = true; entity.bridge = SpatialBridge{first, last};
            ExtrusionObject body;
            body.feature = BodyFeature::SpatialSketch; body.featureId = 7863; body.spatialSketch = {2, {entity}};
            v.resize(800, 600); v.sketches_ = {input}; v.extrusions_ = {body}; v.selectSketch(0);
        };
        const auto ends = [](const CadViewport &v) { return *v.extrusions_[0].spatialSketch.entities.front().bridge; };
        const auto click = [](CadViewport &v, int row, const char *action) {
            bool clicked = false;
            QTimer::singleShot(0, [&] {
                auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if (!dialog) return;
                if (auto *button = dialog->findChild<QPushButton *>(QLatin1String(action))) {
                    clicked = button->isEnabled();
                    button->click();
                }
                dialog->accept();
            });
            v.editFreeCurve(0, row);
            require(clicked, "il pannello applica la modifica richiesta ai nodi della spline");
        };
        const auto check = [](const SpatialBridgeEnd &before, const SketchObject &input, const SpatialBridgeEnd &after,
                              const QVector<SketchObject> &sketches) {
            std::array<Vec3,3> a, b;
            require(spatialBridgeJet(before, 0, {input}, {}, {}, a) && spatialBridgeJet(after, 0, sketches, {}, {}, b),
                    "l'aggancio alla campata cubica superstite resta risolvibile");
            require(distance(a[0], b[0]) < 1e-8 && (!before.tangent ||
                    (distance(normalized(a[1]), normalized(b[1])) < 1e-8 && distance(a[2], b[2]) < 1e-8)),
                    "punto, tangente e derivata seconda sullo stesso lato del nodo");
        };
        {
            CadViewport v;
            const auto first = anchor(.625, false), last = anchor(.875, true);
            setup(v, sketch, first, last);
            v.addControlPointToCurve({5,0});
            require(v.sketches_[0].curves[0].controlPoints.size() == 6, "inserimento di un nodo prima di due campate superstiti");
            const auto mapped = ends(v);
            check(first, sketch, mapped[0], v.sketches_);
            check(last, sketch, mapped[1], v.sketches_);
            require(mapped[0].position == .7 && mapped[1].position == .9 && mapped[1].source.element.kind == -1,
                    "posizioni locali aggiornate sia sulla curva diretta che sul percorso intero");
            v.undo();
            require(ends(v)[0].position == first.position && v.sketches_[0].curves[0].controlPoints.size() == 5,
                    "Annulla ripristina la posizione sulla curva di quattro campate");
            v.redo();
            QByteArray bytes;
            DocumentState restored;
            require(encodeDocument(v.currentDocument(), bytes, false).isEmpty() && decodeDocument(bytes, restored).isEmpty(),
                    "Ripeti e riapertura di una spline modificata senza cache");
            const auto &loaded = *restored.extrusions[0].spatialSketch.entities.front().bridge;
            check(first, sketch, loaded[0], restored.sketches);
            check(last, sketch, loaded[1], restored.sketches);
        }
        {
            CadViewport v;
            const auto first = anchor(.625, false), changed = anchor(.375, true);
            setup(v, sketch, first, changed);
            click(v, 1, "freeCurveRemove");
            const auto mapped = ends(v);
            check(first, sketch, mapped[0], v.sketches_);
            require(mapped[0].position == .5 && mapped[1].source.element == ConstraintRef{1,-1,-1},
                    "rimuovere un nodo conserva solo la campata sopravvissuta");
        }
        {
            auto backwards = sketch;
            backwards.segments = {{{50,0},{40,0}}};
            auto &curve = backwards.curves[0];
            curve.tangentLinked[2] = false;
            curve.tangentHandles[2] = {{18,0},{20,3}};
            recalculateCurve(curve);
            const auto ordered = spatialBridgeSketchPath(backwards);
            require(ordered.sources.size() == 2 && ordered.sources.back().reversed, "la catena percorre la spline al contrario");
            CadViewport v;
            const auto right = anchor(.5, false);
            auto left = anchor(.5, true); left.piece = 1;
            setup(v, backwards, right, left);
            click(v, 1, "freeCurveAdd");
            const auto mapped = ends(v);
            check(right, backwards, mapped[0], v.sketches_);
            require(mapped[1].source.element == ConstraintRef{1,-1,-1},
                    "al nodo con spigolo il lato modificato non acquisisce la tangente opposta");
        }
        {
            CadViewport v;
            const auto tangent = anchor(1., false);
            auto point = tangent; point.tangent = point.curvature = false;
            auto corner = sketch;
            corner.curves[0].tangentLinked[4] = false;
            corner.curves[0].tangentHandles[4].second = {40,5};
            recalculateCurve(corner.curves[0]);
            setup(v, corner, tangent, point);
            click(v, 4, "freeCurveAdd");
            const auto mapped = ends(v);
            require(mapped[0].source.element == ConstraintRef{1,-1,-1}, "l'estremo divenuto nodo interno non scambia il lato della tangente");
            check(point, corner, mapped[1], v.sketches_);
        }
        {
            auto nurbs = sketch;
            nurbs.curves[0].tool = DrawingTool::Nurbs;
            recalculateCurve(nurbs.curves[0]);
            CadViewport v;
            setup(v, nurbs, anchor(.625, false), anchor(.875, true));
            click(v, 1, "freeCurveAdd");
            const auto mapped = ends(v);
            require(v.sketches_[0].curves[0].controlPoints.size() == 6
                    && mapped[0].source.element == ConstraintRef{1,-1,-1} && mapped[1].source.element == ConstraintRef{1,-1,-1},
                    "i poli NURBS non identificano le campate di una spline cubica interpolante");
        }
    }

    static void spatialBridgeAfterSketchBlend() {
        using namespace ForgeCad;
        using namespace ForgeCad::Kernel;
        SketchObject chain;
        chain.storyId = 7862; chain.beforeFeatureId = 7863;
        chain.segments = {{{0,0},{10,0}},{{10,0},{10,10}},{{10,10},{20,10}}};
        const auto anchor = [](int segment, double position) {
            SpatialBridgeEnd end;
            end.source.kind = 7; end.source.index = 0; end.source.featureId = 7862;
            end.source.element = {0,segment,-1}; end.position = position; end.curvature = true;
            return end;
        };
        const auto whole = [&](const SketchObject &sketch, int segment, double position) {
            auto end = anchor(segment, position);
            const auto path = spatialBridgeSketchPath(sketch);
            for (std::size_t i = 0; i < path.sources.size(); ++i) {
                if (path.sources[i].entity != end.source.element) continue;
                end.piece = int(i);
                end.source.element = {};
                end.reverse = path.sources[i].reversed;
                if (end.reverse) end.position = 1. - end.position;
                return end;
            }
            throw std::runtime_error("segmento assente dal percorso originale del raccordo");
        };
        const auto setup = [](CadViewport &v, const SketchObject &sketch, SpatialBridgeEnd first, SpatialBridgeEnd last, bool chamfer) {
            SpatialCurve3D entity;
            entity.id = 1; entity.spline = true; entity.bridge = SpatialBridge{first, last};
            ExtrusionObject body;
            body.feature = BodyFeature::SpatialSketch; body.featureId = 7863; body.spatialSketch = {2, {entity}};
            v.resize(800, 600); v.sketches_ = {sketch}; v.extrusions_ = {body}; v.selectSketch(0);
            v.setDrawingTool(chamfer ? DrawingTool::Chamfer : DrawingTool::Fillet);
            v.setSketchBlendSize(chamfer, 2.);
        };
        const auto ends = [](const CadViewport &v) { return *v.extrusions_[0].spatialSketch.entities.front().bridge; };
        const auto check = [](const SpatialBridgeEnd &before, const SketchObject &sketch, const SpatialBridgeEnd &after,
                              const QVector<SketchObject> &sketches) {
            std::array<Vec3,3> a, b;
            require(spatialBridgeJet(before, 0, {sketch}, {}, {}, a) && spatialBridgeJet(after, 0, sketches, {}, {}, b),
                    "l'aggancio al segmento superstite del raccordo resta disponibile");
            require(distance(a[0], b[0]) < 1e-8 && distance((before.reverse ? -1. : 1.) * normalized(a[1]),
                        (after.reverse ? -1. : 1.) * normalized(b[1])) < 1e-8,
                    "raccordo e smusso mantengono punto e verso della tangente sul segmento di partenza");
        };
        {
            CadViewport v;
            const auto first = anchor(0,.5), last = anchor(1,.6);
            setup(v, chain, first, last, false);
            v.applyEditTool({10,0});
            require(v.sketches_[0].curves.size() == 1, "raccordo al vertice comune confermato");
            const auto changed = ends(v);
            check(first, chain, changed[0], v.sketches_);
            check(last, chain, changed[1], v.sketches_);
        }
        {
            auto reversed = chain;
            std::swap(reversed.segments[0].first, reversed.segments[0].second);
            std::swap(reversed.segments[1].first, reversed.segments[1].second);
            CadViewport v;
            const auto first = whole(reversed, 0,.5), last = whole(reversed, 1,.4);
            setup(v, reversed, first, last, true);
            v.applyEditTool({10,0});
            const auto changed = ends(v);
            require(spatialBridgeSketchPath(v.sketches_[0]).sources.size() == 4 && changed[0].source.element.kind == -1
                    && changed[1].source.element.kind == -1, "smusso con segmenti invertiti sullo schizzo intero");
            check(first, reversed, changed[0], v.sketches_);
            check(last, reversed, changed[1], v.sketches_);
        }
        {
            CadViewport v;
            const auto boundary = anchor(0,.8), removed = anchor(1,std::nextafter(.2,0.));
            setup(v, chain, boundary, removed, true);
            v.applyEditTool({10,0});
            const auto changed = ends(v);
            check(boundary, chain, changed[0], v.sketches_);
            require(changed[0].position == 1. && changed[1].source.element == ConstraintRef{0,-1,-1},
                    "il parametro sul taglio sopravvive e quello appena oltre diventa mancante");
        }
        {
            CadViewport v;
            const auto first = whole(chain, 1,.6), last = whole(chain, 2,.375);
            setup(v, chain, first, last, false);
            v.applyEditTool({10,0});
            const auto changed = ends(v);
            require(changed[1].piece != last.piece && changed[1].source.element.kind == -1,
                    "il tratto successivo al raccordo cambia indice nel percorso");
            check(first, chain, changed[0], v.sketches_);
            check(last, chain, changed[1], v.sketches_);
            v.endSketchMode();
            require(v.extrusions_[0].curve && v.extrusions_[0].error.isEmpty(), "uscire dallo schizzo rigenera il ponte dopo il raccordo");
            v.undo();
            require(v.sketches_[0].curves.isEmpty() && ends(v)[1].piece == last.piece, "Annulla ripristina il percorso prima del raccordo");
            v.redo();
            QByteArray bytes;
            DocumentState restored;
            require(encodeDocument(v.currentDocument(), bytes, false).isEmpty() && decodeDocument(bytes, restored).isEmpty(),
                    "Ripeti e riapertura del raccordo senza cache");
            const auto &loaded = *restored.extrusions[0].spatialSketch.entities.front().bridge;
            check(first, chain, loaded[0], restored.sketches);
            check(last, chain, loaded[1], restored.sketches);
        }
        {
            auto disjoint = chain;
            disjoint.segments = {{{0,0},{4,0}},{{10,4},{10,10}}};
            CadViewport v;
            const auto first = anchor(0,.5), last = anchor(1,.5);
            setup(v, disjoint, first, last, true);
            v.applyEditTool({2,0});
            require(v.blendFirst_ == 0 && ends(v)[0].position == .5, "la scelta del primo segmento lascia intatti gli agganci");
            v.applyEditTool({10,7});
            require(spatialBridgeSketchPath(v.sketches_[0]).sources.size() == 3, "smusso con prolungamento dei due segmenti disgiunti");
            const auto changed = ends(v);
            check(first, disjoint, changed[0], v.sketches_);
            check(last, disjoint, changed[1], v.sketches_);
        }
    }

    static void sketchBlendDimensions() {
        using namespace ForgeCad;
        SketchObject corner;
        corner.segments = {{{0,0},{10,0}},{{10,0},{16,8}}};
        corner.geometricConstraints = {
            makeConstraint(corner, ConstraintType::Fix, {{0,0,0}}),
            makeConstraint(corner, ConstraintType::Fix, {{0,1,1}}),
            makeConstraint(corner, ConstraintType::Horizontal, {{0,0,-1}}),
            makeConstraint(corner, ConstraintType::Angle, {{0,1,-1},{2,1,-1}}),
            makeConstraint(corner, ConstraintType::Coincident, {{0,0,1},{0,1,0}})
        };
        for (const bool chamfer : {false, true}) {
            CadViewport v;
            v.resize(800, 600);
            v.sketches_ = {corner};
            v.selectSketch(0);
            v.setDrawingTool(chamfer ? DrawingTool::Chamfer : DrawingTool::Fillet);
            v.setSketchBlendSize(chamfer, 2.);
            v.applyEditTool({10,0});
            const auto type = chamfer ? ConstraintType::Distance : ConstraintType::Radius;
            const auto &constraints = v.sketches_[0].geometricConstraints;
            const auto dimension = std::find_if(constraints.begin(), constraints.end(),
                                                [&](const auto &c) { return c.type == type; });
            require(dimension != constraints.end() && dimension->value == 2.
                    && std::count_if(constraints.begin(), constraints.end(), [&](const auto &c) { return c.type == type; }) == 1,
                    "raccordo e smusso aggiungono una sola quota del valore impostato");
            const int index = int(dimension - constraints.begin());
            const auto check = [&](double value) {
                const auto &sketch = v.sketches_[0];
                const auto &quota = sketch.geometricConstraints.at(index);
                const auto distance = [](const QPointF &a, const QPointF &b) { return std::hypot(a.x()-b.x(), a.y()-b.y()); };
                require(quota.type == type && quota.value == value && constraintError(sketch, quota) < 1e-7,
                        "la quota del raccordo o dello smusso è soddisfatta");
                if (chamfer) {
                    const auto &bevel = sketch.segments.at(2);
                    int first = -1, second = -1;
                    QPointF pickFirst, pickSecond;
                    require(sketchCornerAt(sketch, bevel.first, 1e-5, first, pickFirst, second, pickSecond)
                            && !sketch.isConstructionSegment(first) && !sketch.isConstructionSegment(second),
                            "i prolungamenti lasciano selezionabile lo spigolo del profilo");
                    require(sketch.isConstructionSegment(quota.first.element)
                            && spatialBridgeSketchPath(sketch).sources.size() == 3
                            && std::abs(distance(bevel.first, {10,0}) - value) < 1e-7
                            && std::abs(distance(bevel.second, {10,0}) - value) < 1e-7
                            && std::abs(distance(bevel.first, bevel.second) - value) > 0.1,
                            "la quota dello smusso misura entrambi gli arretramenti, separati dal profilo");
                } else {
                    require(quota.first == ConstraintRef{1,0,-1} && sketch.curves.size() == 1,
                            "la quota del raccordo è il raggio dell’arco aggiunto");
                    require(std::count_if(sketch.geometricConstraints.begin(), sketch.geometricConstraints.end(),
                                         [](const auto &c) { return c.type == ConstraintType::Tangent; }) == 2,
                            "il raccordo mantiene la tangenza a entrambi i lati");
                }
                for (const auto &c : sketch.geometricConstraints)
                    require(constraintError(sketch, c) < 1e-7, "la modifica della quota conserva i vincoli del raccordo o dello smusso");
            };
            check(2.);
            require(v.setConstraintValue(index, 3.).isEmpty(), "la quota creata è modificabile in uno schizzo vincolato");
            check(3.);
            v.undo();
            check(2.);
            v.redo();
            check(3.);
            QByteArray saved;
            DocumentState restored;
            require(encodeDocument(v.documentState(), saved, false).isEmpty()
                    && decodeDocument(saved, restored).isEmpty(),
                    "raccordo e smusso quotati salvati e riaperti");
            const auto &savedSketch = restored.sketches.front();
            const auto &savedDimension = savedSketch.geometricConstraints.at(index);
            require(savedDimension.type == type && savedDimension.value == 3.
                    && constraintError(savedSketch, savedDimension) < 1e-7,
                    "la quota di raccordo o smusso resta associativa nel PRT");
        }
    }

    static void sketchDimensionWorkflow() {
        PdfWindow window;
        auto *view = window.viewport_;
        using Mode = CadViewport::SketchDimensionMode;
        SketchObject sketch;
        CurveObject circle;
        circle.tool = DrawingTool::Circle;
        circle.controlPoints = {{4, 3}, {7, 3}};
        ForgeCad::recalculateCurve(circle, 0);
        sketch.curves = {circle};
        view->sketches_ = {sketch};
        view->selectSketch(0);
        window.resize(1400, 900);
        window.show();
        window.activateWindow();
        require(QTest::qWaitForWindowActive(&window), "finestra attiva per le scorciatoie di schizzo");

        auto *tree = window.modelTree_;
        tree->setFocus();
        QTest::keyClick(window.windowHandle(), Qt::Key_D);
        require(view->drawingTool_ == DrawingTool::Dimension && view->dimensionMode_ == Mode::Standard && view->hasFocus(),
                "D attiva Quota e riporta il focus al viewport");

        bool chamferOpened = false;
        QTimer closeChamfer;
        QObject::connect(&closeChamfer, &QTimer::timeout, &window, [&] {
            for (auto *dialog : view->findChildren<QDialog *>()) {
                if (dialog->isVisible() && dialog->windowTitle() == QStringLiteral("Smusso")) {
                    chamferOpened = true;
                    dialog->reject();
                }
            }
        });
        closeChamfer.start(5);
        tree->setFocus();
        require(tree->hasFocus(), "un controllo fuori dal viewport riceve il tasto M");
        QTest::keyClick(window.windowHandle(), Qt::Key_M);
        require(view->drawingTool_ == DrawingTool::Dimension && view->dimensionMode_ == Mode::Maximum && !chamferOpened,
                "M passa a Quota massima con il focus fuori dal viewport");

        auto *maximum = window.findChild<QAction *>("sketchMaximumDimensionAction");
        require(maximum && !maximum->icon().isNull(), "Quota massima disponibile come comando con icona");
        maximum->trigger();
        require(view->drawingTool_ == DrawingTool::Dimension && view->dimensionMode_ == Mode::Maximum,
                "il comando esplicito mantiene attiva Quota massima");
        view->dimensionToolClick({7, 3});
        view->dimensionToolClick({0, 0});
        require(view->dimensionPreviewValid_ && view->dimensionPreview_.type == ConstraintType::MaximumDistance
                    && std::abs(view->dimensionPreview_.value - 8.0) < 1e-7,
                "il comando esplicito quota il massimo tra bordo e origine");

        tree->setFocus();
        QTest::keyClick(window.windowHandle(), Qt::Key_M);
        require(view->drawingTool_ == DrawingTool::Dimension && view->dimensionMode_ == Mode::Minimum
                    && view->dimensionPreviewValid_ && view->dimensionPreview_.type == ConstraintType::MinimumDistance
                    && std::abs(view->dimensionPreview_.value - 2.0) < 1e-7 && !chamferOpened,
                "M passa da Massimo a Minimo conservando i riferimenti e aggiornando l'anteprima");
        view->setFocus();
        QTest::keyClick(window.windowHandle(), Qt::Key_H);
        require(view->dimensionPreviewValid_ && view->dimensionPreview_.type == ConstraintType::MinimumHorizontalDistance
                    && std::abs(view->dimensionPreview_.value - 1.0) < 1e-7,
                "H seleziona l'orientamento orizzontale minimo");
        QTest::keyClick(window.windowHandle(), Qt::Key_V);
        require(view->dimensionPreviewValid_ && view->dimensionPreview_.type == ConstraintType::MinimumVerticalDistance
                    && std::abs(view->dimensionPreview_.value) < 1e-7,
                "V aggiorna l'anteprima minima per una proiezione coincidente");
        QTest::keyClick(window.windowHandle(), Qt::Key_O);
        require(view->dimensionPreviewValid_ && view->dimensionPreview_.type == ConstraintType::MinimumDistance,
                "O seleziona la quota minima allineata");
        QTest::keyClick(window.windowHandle(), Qt::Key_A);
        require(view->dimensionOrientation_ == 0 && view->dimensionPreviewValid_
                    && view->dimensionPreview_.type == ConstraintType::MinimumDistance,
                "A ripristina l'orientamento automatico della quota minima");
        QTest::keyClick(window.windowHandle(), Qt::Key_M);
        require(view->drawingTool_ == DrawingTool::Dimension && view->dimensionMode_ == Mode::Standard
                    && view->dimensionPreviewValid_ && !circularExtremumDimension(view->dimensionPreview_.type) && !chamferOpened,
                "M chiude il ciclo tornando alla quota ordinaria al centro");

        auto *minimum = window.findChild<QAction *>("sketchMinimumDimensionAction");
        require(minimum && !minimum->icon().isNull(), "Quota minima disponibile come comando con icona");
        minimum->trigger();
        require(view->drawingTool_ == DrawingTool::Dimension && view->dimensionMode_ == Mode::Minimum
                    && view->dimensionPreviewValid_ && view->dimensionPreview_.type == ConstraintType::MinimumDistance,
                "il comando esplicito attiva Quota minima sui riferimenti selezionati");

        require(!window.findChild<QAction *>("sketchHandleAngleDimensionAction"),
                "la quota angolare della maniglia è disponibile nel comando Quota ordinario");

        CurveObject spline;
        spline.tool = DrawingTool::Spline;
        spline.controlPoints = {{0, 0}, {8, 5}};
        spline.tangentHandles = {{{-4, -2}, {4, 2}}, {{6, 4}, {10, 6}}};
        spline.tangentLinked = {false, false};
        ForgeCad::recalculateCurve(spline, 0);
        sketch.curves = {spline};
        sketch.segments = {{{0, -6}, {10, -6}}};
        view->sketches_ = {sketch};
        view->selectSketch(0);
        tree->setFocus();
        QTest::keyClick(window.windowHandle(), Qt::Key_D);
        require(view->drawingTool_ == DrawingTool::Dimension && view->dimensionMode_ == Mode::Standard,
                "D apre Quota ordinaria nello schizzo con spline");

        const auto click = [&](const QPointF &point) {
            const QPoint pixel = view->projectWorldPoint(view->mapSketchPoint(point, sketch)).toPoint();
            require(view->rect().contains(pixel), "il punto da cliccare è nel viewport");
            QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, pixel);
        };
        const ConstraintRef handle{1, 0, handlePoint(0, 1)}, segment{0, 0, -1};
        const QPointF tip = spline.tangentHandles.front().second;
        const QPointF stem = (tip + spline.controlPoints.front()) / 2.0;
        click({5, -6});
        click(tip);
        require(view->dimensionPreviewValid_ && view->dimensionPreview_.type == ConstraintType::Distance
                    && view->dimensionPreview_.first == handle && view->dimensionPreview_.second == segment
                    && std::abs(view->dimensionPreview_.value - 8.0) < 1e-7,
                "clic sul segmento e sulla punta prepara la distanza perpendicolare");
        click(stem);
        require(view->dimensionPreviewValid_ && view->dimensionPreview_.type == ConstraintType::Angle,
                "clic sul tratto della stessa maniglia mantiene il segmento e prepara l’angolo");

        QSettings settings;
        const QString dockKey = QStringLiteral("view/functionPanelDockSide");
        const QString heightKey = QStringLiteral("view/functionPanelFullHeight");
        const auto savedDock = settings.value(dockKey), savedHeight = settings.value(heightKey);
        settings.setValue(dockKey, 2);
        settings.setValue(heightKey, true);
        const auto visibleQuotePanel = [view]() -> QDialog * {
            for (auto *dialog : view->findChildren<QDialog *>(QString(), Qt::FindDirectChildrenOnly)) {
                if (!dialog->isVisible()) continue;
                if (auto *panel = dynamic_cast<FunctionDialogPanel *>(dialog); panel && panel->isCompact()) return panel;
            }
            return qobject_cast<QDialog *>(QApplication::activeModalWidget());
        };
        bool selectedOnClick = false, selectedOnEdit = false;
        bool edited = false, compact = false, nearCursor = false, fitsExpression = false, floatsAtEdge = false;
        QTimer::singleShot(20, view, [&] {
            auto *dialog = visibleQuotePanel();
            if (!dialog) return;
            QTimer::singleShot(2000, dialog, &QDialog::reject);
            auto *panel = dynamic_cast<FunctionDialogPanel *>(dialog);
            auto *value = dialog->findChild<QDoubleSpinBox *>();
            auto *buttons = dialog->findChild<QDialogButtonBox *>();
            auto *editor = value ? value->findChild<QLineEdit *>() : nullptr;
            if (!panel || !editor || !buttons || !buttons->button(QDialogButtonBox::Ok)) return;
            const auto *dock = panel->findChild<QToolButton *>("functionPanelDockMenu");
            const auto *grip = panel->findChild<QWidget *>("functionPanelResizeGrip");
            const QRect start = panel->geometry();
            compact = panel->parentWidget() == view && panel->isEmbedded() && panel->isCompact()
                && start.height() < 236 && dock && !dock->isVisible() && grip && !grip->isVisible();
            const QPoint pointer = view->mapFromGlobal(QCursor::pos());
            const QRect available = view->rect().adjusted(8, qMax(8, view->property("functionPanelTopInset").toInt()), -8, -8);
            const QPoint anchor(qBound(available.left(), pointer.x(), available.right()),
                                qBound(available.top(), pointer.y(), available.bottom()));
            nearCursor = start.adjusted(-14, -14, 14, 14).contains(anchor) && available.contains(start);
            const QString expression = QStringLiteral("100 + 100 + 100 + 100 + 100 + 100 + 100 + 100 + 100 + 100");
            editor->setText(expression + value->suffix());
            QApplication::sendPostedEvents(panel, QEvent::LayoutRequest);
            fitsExpression = panel->width() > start.width() && view->rect().contains(panel->geometry());
            const QPoint handle = panel->mapToGlobal(QPoint(12, 12));
            panel->beginEmbeddedMove(handle);
            panel->updateEmbeddedMove(handle - QPoint(panel->x(), 0));
            panel->endEmbeddedMove();
            floatsAtEdge = panel->x() <= 24 && panel->dockSide() == 0 && !panel->fullHeight()
                && settings.value(dockKey).toInt() == 2 && settings.value(heightKey).toBool();
            editor->deselect();
            QTest::mouseClick(editor, Qt::LeftButton);
            selectedOnClick = editor->selectedText() == expression;
            QTest::keyClicks(value, "70/2");
            QTest::keyClick(value, Qt::Key_Return);
            edited = panel->result() == QDialog::Accepted;
            if (!edited) buttons->button(QDialogButtonBox::Ok)->click();
        });
        click({5, 1.3});
        if (savedDock.isValid()) settings.setValue(dockKey, savedDock); else settings.remove(dockKey);
        if (savedHeight.isValid()) settings.setValue(heightKey, savedHeight); else settings.remove(heightKey);
        require(compact, "Quota incorporata e compatta");
        require(nearCursor, "Quota accanto al puntatore nel viewport");
        require(fitsExpression, "Quota adattabile al testo");
        require(floatsAtEdge, "Quota flottante al bordo");
        const auto &solved = view->sketches_.front();
        require(edited && solved.geometricConstraints.size() == 1, "clic nel vuoto apre e conferma l'editor Quota");
        const auto &angle = solved.geometricConstraints.front();
        require(angle.type == ConstraintType::Angle
                    && ((angle.first == handle && angle.second == segment) || (angle.first == segment && angle.second == handle))
                    && std::abs(std::abs(ForgeCad::currentMeasure(solved, angle)) - 35.0) < 1e-7,
                "la quota angolare posizionata guida l'angolo tra maniglia e segmento");

        bool editedPanel = false;
        QTimer::singleShot(20, view, [&] {
            auto *dialog = visibleQuotePanel();
            if (!dialog) return;
            auto *panel = dynamic_cast<FunctionDialogPanel *>(dialog);
            QTimer::singleShot(2000, dialog, &QDialog::reject);
            if (auto *spin = dialog->findChild<QDoubleSpinBox *>()) {
                if (auto *line = spin->findChild<QLineEdit *>()) {
                    line->deselect();
                    QTest::mouseClick(line, Qt::LeftButton);
                    selectedOnEdit = line->hasSelectedText() && line->selectedText() == spin->cleanText();
                }
            }
            QTest::keyClick(dialog, Qt::Key_Escape);
            editedPanel = panel && panel->isCompact() && panel->parentWidget() == view && !panel->isVisible();
        });
        view->editConstraintValue(0);
        require(selectedOnClick, "clic seleziona la formula della nuova quota");
        require(selectedOnEdit, "clic seleziona il valore della quota esistente");
        require(editedPanel, "modifica della quota nello stesso pannello, Esc annulla");

        {
            FunctionDialogPanel panel(view);
            panel.setWindowTitle(QStringLiteral("Quota"));
            auto *form = panel.createCompactForm();
            auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &panel);
            form->addRow(buttons);
            int attempts = 0;
            bool errorFits = false;
            QTimer::singleShot(0, &panel, [&] {
                const int initialHeight = panel.height();
                buttons->button(QDialogButtonBox::Ok)->click();
                QApplication::sendPostedEvents(&panel, QEvent::LayoutRequest);
                const auto *error = panel.findChild<QLabel *>("functionApplyError");
                errorFits = error && error->isVisible() && panel.height() > initialHeight
                    && panel.rect().contains(error->geometry()) && view->rect().contains(panel.geometry());
                buttons->button(QDialogButtonBox::Ok)->click();
                if (panel.isVisible()) panel.reject();
            });
            const bool applied = ForgeCad::Gui::runUntilApplied(panel, form, buttons, [&] {
                return ++attempts == 1 ? QStringLiteral("Le due entità sono già bloccate e la distanza richiesta non può essere risolta.") : QString();
            });
            require(applied && attempts == 2 && errorFits, "Quota si adatta al messaggio e permette una seconda conferma");
        }

        view->setDrawingTool(DrawingTool::Select);
        QApplication::processEvents();
        window.activateWindow();
        require(QTest::qWaitForWindowActive(&window), "finestra riattivata dopo l’editor della quota");
        view->setFocus();
        QTest::keyClick(window.windowHandle(), Qt::Key_M);
        require(chamferOpened && view->drawingTool_ == DrawingTool::Chamfer,
                "M apre Smusso dopo l’uscita da Quota");
    }

    static void sketchCircularExtremumDimensions() {
        using namespace ForgeCad;
        using T = ConstraintType;
        const auto close = [](double actual, double expected) { return std::abs(actual-expected)<1e-7; };
        CadViewport view;
        SketchObject sketch;
        CurveObject circle;
        circle.tool = DrawingTool::Circle;
        circle.controlPoints = {{4, 3}, {7, 3}};
        sketch.curves.append(circle);
        view.sketches_ = {sketch};
        view.selectSketch(0);
        const QVector<ConstraintRef> refs{{1,0,-1},{2,0,-1}};
        SketchConstraint dim;
        view.dimensionOrientation_ = 1;
        require(view.buildDimension(refs, {10,10}, dim) && dim.type == T::Distance && close(dim.value, 5),
                "quota ordinaria al centro");
        view.cycleDimensionMode();
        require(!view.buildDimension({refs.front()}, {10,10}, dim), "la quota massima richiede un riferimento");
        require(view.buildDimension(refs, {10,10}, dim) && dim.type == T::MaximumDistance && close(dim.value, 8),
                "quota allineata al massimo");
        QPointF p, q;
        require(dimensionPoints(sketch, dim, p, q) && close(pointDistance(p,QPointF(6.4,4.8)),0),
                "aggancio obliquo sulla circonferenza");
        view.dimensionOrientation_ = 2;
        require(view.buildDimension(refs, {10,10}, dim) && dim.type == T::MaximumHorizontalDistance && close(dim.value, 7)
                && dimensionPoints(sketch, dim, p, q) && close(pointDistance(p,QPointF(7,3)),0),
                "il massimo orizzontale usa il quadrante");
        sketch.geometricConstraints = {makeConstraint(sketch,T::Fix,{{1,0,0}}),dim};
        sketch.geometricConstraints.last().value=9;
        require(solveSketch(sketch).ok && close(currentMeasure(sketch,sketch.geometricConstraints.last()),9),
                "la quota massima modifica la geometria");
        DocumentState state;
        state.sketches={sketch};
        QByteArray bytes;
        DocumentState loaded;
        require(encodeDocument(state,bytes,false).isEmpty()&&decodeDocument(bytes,loaded).isEmpty()
                && loaded.sketches.front().geometricConstraints.back().type==T::MaximumHorizontalDistance,
                "persistenza della quota massima nello schizzo");
        view.cycleDimensionMode();
        require(view.buildDimension(refs, {10,10}, dim) && dim.type == T::MinimumHorizontalDistance && close(dim.value, 1)
                    && dimensionPoints(view.sketches_.front(), dim, p, q) && close(pointDistance(p, {1,3}), 0),
                "il minimo orizzontale aggancia il quadrante vicino al riferimento");
        SketchObject minimumSketch = view.sketches_.front();
        minimumSketch.geometricConstraints = {makeConstraint(minimumSketch, T::Fix, {{1,0,0}}), dim};
        minimumSketch.geometricConstraints.last().value = 2;
        require(solveSketch(minimumSketch).ok && close(currentMeasure(minimumSketch, minimumSketch.geometricConstraints.last()), 2),
                "la quota minima guida la geometria");
        state.sketches.append(minimumSketch);
        require(encodeDocument(state, bytes, false).isEmpty() && decodeDocument(bytes, loaded).isEmpty()
                    && loaded.sketches.back().geometricConstraints.back().type == T::MinimumHorizontalDistance
                    && close(loaded.sketches.back().geometricConstraints.back().value, 2),
                "persistenza della quota minima nello schizzo");

        view.dimensionOrientation_ = 3;
        CadViewport::DimensionGraphic zeroGraphic;
        require(view.buildDimension(refs, {10,10}, dim) && dim.type == T::MinimumVerticalDistance && close(dim.value, 0)
                    && view.dimensionGraphic(view.sketches_.front(), dim, zeroGraphic)
                    && !zeroGraphic.text.isEmpty() && zeroGraphic.arrows.size() == 2,
                "la quota minima a zero è posizionabile e ha un'anteprima grafica");
        view.dimensionOrientation_ = 1;
        view.sketches_.front().segments = {{{0, 2}, {8, 2}}};
        const QVector<ConstraintRef> lineRefs{refs.front(), {0, 0, -1}};
        require(view.buildDimension(lineRefs, {10,10}, dim) && dim.type == T::MinimumDistance && close(dim.value, 0),
                "la quota minima misura zero tra un cerchio e una retta secante");
        view.sketches_.front().geometricConstraints.append(dim);
        require(solveSketch(view.sketches_.front()).ok
                    && close(currentMeasure(view.sketches_.front(), dim), 0),
                "la quota minima zero è valida e risolvibile");

        view.dimensionOrientation_ = 2;
        view.sketches_.front().segments = {{{0, 5}, {8, 13}}};
        require(view.buildDimension(lineRefs, {10,10}, dim) && dim.type == T::MinimumHorizontalDistance
                    && close(dim.value, 3.0 - 3.0 / std::sqrt(2.0))
                    && dimensionPoints(view.sketches_.front(), dim, p, q) && close(std::abs(p.x()-q.x()), dim.value),
                "la quota orizzontale usa la componente X della distanza dalla retta");

        auto &arc=sketch.curves.front();
        arc.tool=DrawingTool::Arc;
        arc.controlPoints={{4,3},{4,6},{1,3}};
        const auto arcDim=makeConstraint(sketch,T::MaximumDistance,refs);
        require(close(arcDim.value,std::hypot(4.0,6.0))&&dimensionPoints(sketch,arcDim,p,q)
                && close(pointDistance(p,QPointF(4,6)),0),
                "arco: massimo all'estremo quando il punto stazionario è fuori dalla rifilatura");
    }

    static void sketchInteractionRegressions() {
        sketchCircularExtremumDimensions();
        sketchDimensionWorkflow();
        spatialBridgeAfterSketchBlend();
        sketchBlendDimensions();
        spatialBridgeAfterFreeCurveEdit();
        using namespace ForgeCad;
        const auto near=[](QPointF a,QPointF b){return pointDistance(a,b)<1e-7;};
        const auto setup=[](CadViewport &v,const SketchObject &s){
            if(v.sketchMode_)v.endSketchMode();
            v.resize(1000,700);v.sketches_={s};v.selectSketch(0);
            v.geometrySnap_=v.gridSnap_=v.originSnap_=false;v.setDrawingTool(DrawingTool::Select);v.history_.clear();
        };
        const auto mouse=[](CadViewport &v,QPointF p,int phase){
            const QPointF pixel=v.projectWorldPoint(v.mapSketchPoint(p,v.sketches_[0]));
            QMouseEvent event(phase==0?QEvent::MouseButtonPress:phase==2?QEvent::MouseButtonRelease:QEvent::MouseMove,
                pixel,pixel,phase==1?Qt::NoButton:Qt::LeftButton,phase==2?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
            if(phase==0)v.mousePressEvent(&event);else if(phase==1)v.mouseMoveEvent(&event);else v.mouseReleaseEvent(&event);
        };
        {
            using namespace Kernel;
            SketchObject chain;
            chain.storyId = 7862;
            chain.beforeFeatureId = 7863;
            chain.segments = {{{0,0},{12,0}},{{12,0},{12,12}},{{12,12},{24,12}}};
            CurveObject converted;
            converted.tool = DrawingTool::Converted;
            converted.degree = 1;
            converted.controlPoints = {{24,12},{24,0}};
            converted.knots = {0,0,1,1};
            recalculateCurve(converted);
            chain.curves = {converted};
            const auto anchor = [](int piece) {
                SpatialBridgeEnd end;
                end.source.kind = 7; end.source.index = 0; end.source.featureId = 7862;
                end.piece = piece; end.position = .375; end.curvature = true;
                return end;
            };
            SpatialCurve3D entity;
            entity.id = 1; entity.spline = true; entity.bridge = SpatialBridge{anchor(1), anchor(3)};
            ExtrusionObject body;
            body.feature = BodyFeature::SpatialSketch; body.featureId = 7863;
            body.spatialSketch = {2, {entity}};
            const auto checkAttachment = [&](const SpatialBridgeEnd &end, ConstraintRef source,
                                             const QVector<SketchObject> &sketches) {
                auto expected = anchor(0);
                expected.source.element = source;
                std::array<Vec3,3> a, b;
                require(spatialBridgeJet(expected, 0, sketches, {}, {}, a)
                        && spatialBridgeJet(end, 0, sketches, {}, {}, b), "entrambi gli agganci si risolvono dopo il gesto");
                require(distance(a[0], b[0]) < 1e-8
                        && distance(normalized(a[1]), (end.reverse ? -1. : 1.) * normalized(b[1])) < 1e-8,
                        "il ponte segue il punto e il verso originali sul tratto trascinato");
            };
            enum class DragCase { Endpoint, Segment, CachedEndpoint };
            for (auto gesture : {DragCase::Endpoint, DragCase::Segment, DragCase::CachedEndpoint}) {
                CadViewport v;
                v.extrusions_ = {body};
                setup(v, chain);
                const bool translate = gesture == DragCase::Segment;
                if (gesture == DragCase::CachedEndpoint) {
                    // L'istantanea Undo scarta questo asse temporaneo posto prima dei segmenti di profilo.
                    auto &s = v.sketches_[0];
                    s.segments.prepend({{-100,0},{100,0}});
                    s.constructionSegments = {0};
                    auto link = std::make_shared<SketchLinkedReference>();
                    link->source.kind = 2; link->source.index = 0;
                    link->entities = {{0,0,-1}};
                    s.linkedReferences = {link};
                }
                const QPointF from = translate ? QPointF(18,12) : QPointF(24,12);
                const QPointF to = from + QPointF(-4,6);
                mouse(v, from, 0);
                require(translate ? v.bodyDragSegment_ == 2 : v.pointDragActive_, "evento mouse sul tratto o sul suo estremo");
                if (gesture == DragCase::CachedEndpoint)
                    require(v.dragSnapshot_.sketches[0].segments.size() == 3 && v.sketches_[0].segments.size() == 4,
                            "gli indici della storia compatta differiscono dagli indici vivi del trascinamento");
                mouse(v, to, 1);
                require(v.dragRecorded_ && spatialBridgeSketchPath(v.sketches_[0]).pieces.empty(),
                        "il segmento si separa dalla curva convertita durante il gesto");
                mouse(v, to, 2);
                const auto &ends = *v.extrusions_[0].spatialSketch.entities.front().bridge;
                require(ends[0].source.element == ConstraintRef{0,1,-1} && ends[1].source.element == ConstraintRef{1,0,-1},
                        "il rilascio del mouse conserva i due agganci sui tratti superstiti");
                checkAttachment(ends[0], {0,1,-1}, v.sketches_);
                checkAttachment(ends[1], {1,0,-1}, v.sketches_);
                if (gesture == DragCase::Endpoint) {
                    v.endSketchMode();
                    require(v.extrusions_[0].curve && v.extrusions_[0].error.isEmpty(), "rigenerazione del ponte al termine del drag");
                    v.undo();
                    const auto &original = *v.extrusions_[0].spatialSketch.entities.front().bridge;
                    require(original[0].source.element.kind == -1 && original[1].source.element.kind == -1,
                            "Annulla il trascinamento ripristina lo schizzo intero");
                    v.redo();
                    QByteArray bytes;
                    DocumentState restored;
                    require(encodeDocument(v.currentDocument(), bytes, false).isEmpty()
                            && decodeDocument(bytes, restored).isEmpty(), "riapertura del trascinamento dopo Ripeti, senza cache");
                    const auto &loaded = *restored.extrusions[0].spatialSketch.entities.front().bridge;
                    checkAttachment(loaded[0], {0,1,-1}, restored.sketches);
                    checkAttachment(loaded[1], {1,0,-1}, restored.sketches);
                }
            }
            CadViewport back;
            back.extrusions_ = {body};
            setup(back, chain);
            back.geometrySnap_ = true;
            mouse(back, {24,12}, 0);
            mouse(back, {20,18}, 1);
            require(spatialBridgeSketchPath(back.sketches_[0]).pieces.empty(), "disconnessione transitoria durante il gesto");
            mouse(back, {24,12}, 1);
            mouse(back, {24,12}, 2);
            const auto &connected = *back.extrusions_[0].spatialSketch.entities.front().bridge;
            require(connected[0].source.element.kind == -1 && connected[1].source.element.kind == -1,
                    "rientrare sul raccordo prima del rilascio conserva entrambi i riferimenti allo schizzo intero");
            checkAttachment(connected[0], {0,1,-1}, back.sketches_);
            checkAttachment(connected[1], {1,0,-1}, back.sketches_);

            CadViewport closed;
            auto clockwise = chain;
            clockwise.segments = {{{0,0},{0,12}},{{0,12},{12,12}},{{12,12},{12,0}},{{12,0},{4,3}}};
            clockwise.curves.clear();
            closed.extrusions_ = {body};
            setup(closed, clockwise);
            closed.geometrySnap_ = true;
            mouse(closed, {4,3}, 0);
            mouse(closed, {0,0}, 1);
            mouse(closed, {0,0}, 2);
            const auto &loop = closed.sketches_[0];
            require(loop.segments.back().second == loop.segments.front().first, "l'estremo trascinato chiude il contorno");
            const auto &ends = *closed.extrusions_[0].spatialSketch.entities.front().bridge;
            require(ends[0].source.element.kind == -1 && ends[1].source.element.kind == -1,
                    "un contorno chiuso mantiene il riferimento all'intero schizzo");
            require(ends[0].reverse && ends[1].reverse && ends[0].piece != 1 && ends[1].piece != 3,
                    "la chiusura del contorno orario aggiorna verso e ordine dei due tratti");
            checkAttachment(ends[0], {0,1,-1}, closed.sketches_);
            checkAttachment(ends[1], {0,3,-1}, closed.sketches_);
        }
        // Un cursore fuori dalla retta ammessa non blocca il grado di liberta' X.
        {
            SketchObject s;s.segments={{{0,0},{10,0}}};
            s.geometricConstraints={makeConstraint(s,ConstraintType::Fix,{{0,0,0}}),makeConstraint(s,ConstraintType::Horizontal,{{0,0,-1}})};
            CadViewport v;setup(v,s);mouse(v,{10,0},0);QElapsedTimer timer;timer.start();
            for(int i=1;i<=60;++i){mouse(v,{10+.1*i,2+std::sin(.1*i)},1);const auto &line=v.sketches_[0].segments[0];require(near(line.first,{0,0})&&std::abs(line.second.y())<1e-8,"drag orizzontale conserva Fix e orizzontalita'");}
            require(v.sketches_[0].segments[0].second.x()>15.5,"drag segue la componente consentita del cursore");
            require(near(v.pointDragPosition_,v.sketches_[0].segments[0].second),"tracking della posizione effettivamente risolta");
            require(timer.elapsed()<3000,"60 eventi di trascinamento vincolato senza stalli");mouse(v,{16,2},2);
            const auto moved=v.sketches_[0].segments[0].second;v.undo();require(near(v.sketches_[0].segments[0].second,{10,0}),"Undo atomico del drag parzialmente vincolato");v.redo();require(near(v.sketches_[0].segments[0].second,moved),"Redo del drag proiettato");
        }
        // Traiettoria curva: il punto resta a distanza10 dal punto fissato.
        {
            SketchObject s;s.segments={{{0,0},{10,0}}};
            s.geometricConstraints={makeConstraint(s,ConstraintType::Fix,{{0,0,0}}),makeConstraint(s,ConstraintType::Distance,{{0,0,0},{0,0,1}})};
            CadViewport v;setup(v,s);mouse(v,{10,0},0);mouse(v,{6,8.7},1);
            require(v.sketches_[0].segments[0].second.y()>7,"punto segue la circonferenza dei gradi di liberta'");
            require(std::abs(pointLength(v.sketches_[0].segments[0].second)-10)<1e-7,"quota di distanza invariata durante drag");mouse(v,{6,8.7},2);
            s.geometricConstraints={makeConstraint(s,ConstraintType::Fix,{{0,0,-1}})};setup(v,s);mouse(v,{10,0},0);mouse(v,{13,3},1);mouse(v,{13,3},2);
            require(near(v.sketches_[0].segments[0].second,{10,0})&&!v.canUndo()&&!v.hasPendingSketchChanges(),"entita' fissa non si sposta e non produce Undo vuoti");
        }
        {
            SketchObject s;s.segments={{{0,0},{10,0}}};CadViewport v;setup(v,s);mouse(v,{5,0},0);require(v.bodyDragSegment_==0,"presa del corpo del segmento");mouse(v,{15,0},1);mouse(v,{15,0},2);
            require(std::abs(v.sketches_[0].segments[0].first.x()-10)<.05&&std::abs(v.sketches_[0].segments[0].second.x()-20)<.05,"traslazione pari alla lunghezza non muove due volte un estremo");
        }
        // Cerchio: solo centro, quadranti in hover, niente punto del raggio.
        CurveObject circle;circle.tool=DrawingTool::Circle;circle.controlPoints={{0,0},{5,0}};recalculateCurve(circle);
        {
            SketchObject s;s.curves={circle};CadViewport v;setup(v,s);
            require(CadViewport::curveEditMarkers(circle,false)==QVector<QPointF>{{0,0}},"un solo marcatore permanente del cerchio");
            const auto hover=CadViewport::curveEditMarkers(circle,true);require(hover.size()==5&&hover.contains({0,5})&&hover.contains({-5,0}),"quattro quadranti solo in hover");
            require(!CadViewport::isPickableCurvePoint(circle,1),"il raggio interno non e' un punto selezionabile");
            require(v.snapCandidates(s)==QVector<QPointF>{{0,0}},"nessun falso estremo del cerchio fra gli snap");
            int c=-1,k=-1;EditablePointKind kind;
            require(!v.findCurveEditPoint({5,0},c,k,kind),"circonferenza non intercettata da un controllo nascosto");
            mouse(v,{0,5},0);require(v.circleRadiusDrag_==0,"clic sulla circonferenza avvia resize raggio");mouse(v,{0,8},1);
            require(near(v.sketches_[0].curves[0].controlPoints[0],{0,0})&&std::abs(pointLength(v.sketches_[0].curves[0].controlPoints[1])-8)<.05,"resize del cerchio con centro fermo");
            mouse(v,{0,8},2);const auto resized=v.sketches_[0].curves[0].controlPoints;v.undo();require(v.sketches_[0].curves[0].controlPoints==circle.controlPoints,"Undo resize cerchio");v.redo();require(v.sketches_[0].curves[0].controlPoints==resized,"Redo resize cerchio");
            setup(v,s);mouse(v,{0,0},0);mouse(v,{3,4},1);mouse(v,{3,4},2);const auto &moved=v.sketches_[0].curves[0];
            require(pointLength(moved.controlPoints[0])>4.8&&std::abs(pointDistance(moved.controlPoints[0],moved.controlPoints[1])-5)<1e-7,"drag centro trasla il cerchio conservando raggio");
            s.geometricConstraints={makeConstraint(s,ConstraintType::Radius,{{1,0,-1}})};setup(v,s);mouse(v,{0,5},0);require(v.circleRadiusDrag_==0,"presa reale anche del cerchio quotato");mouse(v,{0,8},1);mouse(v,{0,8},2);
            require(near(v.sketches_[0].curves[0].controlPoints[0],{0,0})&&std::abs(pointLength(v.sketches_[0].curves[0].controlPoints[1])-5)<1e-7,"raggio quotato non aggirato muovendo il centro");
            require(!v.canUndo(),"resize bloccato non produce Undo vuoto");
        }
        // Spline chiusa: stessa traslazione dei nodi e delle quattro maniglie.
        for(bool linked:{false,true}){
            CurveObject curve;curve.tool=DrawingTool::Spline;curve.controlPoints={{0,0},{6,0},{6,6},{0,0}};recalculateCurve(curve);const int last=3;
            curve.tangentLinked[0]=curve.tangentLinked[last]=linked;
            // Cuspide iniziale conservata trascinando il nodo, senza imporre C1.
            const auto initial=curve;SketchObject s;s.curves={curve};CadViewport v;setup(v,s);
            mouse(v,{0,0},0);mouse(v,{-2,2},1);mouse(v,{-2,2},2);const auto moved=v.sketches_[0].curves[0];const auto delta=moved.controlPoints[0]-initial.controlPoints[0];
            require(pointLength(delta)>1&&near(moved.controlPoints[0],moved.controlPoints[last]),"nodo di chiusura unico durante drag");
            for(int i:{0,last})require(near(moved.tangentHandles[i].first,initial.tangentHandles[i].first+delta)&&near(moved.tangentHandles[i].second,initial.tangentHandles[i].second+delta),"quattro maniglie seguono il nodo di cucitura");
            v.undo();require(v.sketches_[0].curves[0].controlPoints==initial.controlPoints&&v.sketches_[0].curves[0].tangentHandles==initial.tangentHandles,"Undo nodo chiuso e maniglie");
            // Entrambe le maniglie visibili: muovere l'una ruota anche l'altra
            // se collegate, conservandone la lunghezza; svincolo rispettato.
            for(int index:{0,last}){
                auto copy=initial;const int side=index==0?1:0;const auto other=index==0?initial.tangentHandles[last].first:initial.tangentHandles[0].second;
                CadViewport::moveSplineHandle(copy,index,side,{2,3});const auto opposite=index==0?copy.tangentHandles[last].first:copy.tangentHandles[0].second;
                if(linked){require(std::abs(2*opposite.y()-3*opposite.x())<1e-7&&QPointF::dotProduct(opposite,{2,3})<0,"maniglie visibili della cucitura ruotano insieme");require(std::abs(pointLength(opposite)-pointLength(other))<1e-7,"lunghezza della maniglia accoppiata conservata");}
                else require(opposite==other,"maniglie esplicitamente svincolate restano indipendenti");
            }
            if(linked){
                setup(v,s);const auto start=initial.tangentHandles[0].second;mouse(v,start,0);require(v.draggingControlPoint_&&v.draggingPointKind_==EditablePointKind::TangentOut,"presa reale della maniglia visibile alla chiusura");mouse(v,{2,3},1);mouse(v,{2,3},2);
                const auto dragged=v.sketches_[0].curves[0];const auto a=dragged.tangentHandles[0].second-dragged.controlPoints[0],b=dragged.tangentHandles[last].first-dragged.controlPoints[last];require(std::abs(a.x()*b.y()-a.y()*b.x())<1e-7&&QPointF::dotProduct(a,b)<0,"drag mouse accoppia le maniglie della cucitura");v.undo();require(v.sketches_[0].curves[0].tangentHandles==initial.tangentHandles,"Undo entrambe le maniglie della cucitura");v.redo();require(v.sketches_[0].curves[0].tangentHandles==dragged.tangentHandles,"Redo entrambe le maniglie della cucitura");
            }
            // Il solver conserva chiusura e tangente dopo un target numerico.
            CadViewport::moveSplineHandle(curve,0,1,{2,3});s.curves={curve};const auto r=solveSketch(s,{{{1,0,0},{-1,1}}});
            require(r.ok&&near(s.curves[0].controlPoints[0],s.curves[0].controlPoints[last]),"chiusura mantenuta dal solver anche cambiando un riferimento");
        }
        // La feature conserva il vecchio B-rep fino all'uscita, anche tra piu'
        // operazioni e Undo/Redo. Lo stato transitorio viaggia nella cronologia.
        {
            SketchObject s;s.segments={{{0,0},{5,0}},{{5,0},{5,4}},{{5,4},{0,4}},{{0,4},{0,0}}};CadViewport v;setup(v,s);
            ExtrusionObject body;body.sketchIndex=0;body.distance=3;v.extrusions_={body};buildBody(v.extrusions_[0],0,v.sketches_,v.extrusions_,0);require(bool(v.extrusions_[0].forgeBody),"feature iniziale per test differimento");
            const auto oldBody=v.extrusions_[0].forgeBody;
            v.recordUndo();for(auto &line:v.sketches_[0].segments){line.first.rx()*=1.5;line.second.rx()*=1.5;}v.sketchEdited();
            require(v.extrusions_[0].forgeBody==oldBody&&v.hasPendingSketchChanges(),"prima modifica dello schizzo non rigenera feature");
            v.recordUndo();for(auto &line:v.sketches_[0].segments){line.first.rx()*=4./3;line.second.rx()*=4./3;}v.sketchEdited();
            require(v.extrusions_[0].forgeBody==oldBody,"seconda modifica non rigenera feature");v.undo();require(v.extrusions_[0].forgeBody==oldBody&&v.hasPendingSketchChanges(),"Undo in schizzo resta differito");v.redo();require(v.extrusions_[0].forgeBody==oldBody,"Redo in schizzo resta differito");
            QTemporaryDir folder;const auto path=folder.filePath("pending.prt");require(saveDocumentFile(path,v.currentDocument(),true).isEmpty(),"Salva durante editing senza uscire");DocumentState loaded;require(loadDocumentFile(path,loaded).isEmpty(),"riapertura del file salvato durante editing");
            require(!loaded.extrusions[0].forgeBody&&!loaded.extrusions[0].cachedGeometry,"nessuna cache obsoleta nel file salvato");CadViewport reopened;reopened.loadDocument(loaded);require(reopened.extrusions_[0].forgeBody&&std::abs(Kernel::massProperties(*reopened.extrusions_[0].forgeBody).volume-120)<1e-6,"rigenerazione corretta al caricamento del file salvato in editing");
            require(v.sketchMode_&&v.extrusions_[0].forgeBody==oldBody,"Salva non chiude lo schizzo ne' rigenera il modello aperto");
            v.endSketchMode();const auto result=v.extrusions_[0].forgeBody;require(result&&result!=oldBody&&!v.hasPendingSketchChanges(),"rigenerazione all'uscita dallo schizzo");require(std::abs(Kernel::massProperties(*result).volume-120)<1e-6,"modello finale segue lo schizzo modificato");
            v.endSketchMode();require(v.extrusions_[0].forgeBody==result,"nessuna seconda rigenerazione senza nuove modifiche");v.undo();require(std::abs(Kernel::massProperties(*v.extrusions_[0].forgeBody).volume-90)<1e-6,"Undo fuori schizzo rigenera l'istantanea differita");v.redo();require(std::abs(Kernel::massProperties(*v.extrusions_[0].forgeBody).volume-120)<1e-6,"Redo fuori schizzo coerente");
        }
        if(QApplication::arguments().contains(QStringLiteral("--render"))){
            SketchObject s;s.curves={circle};CadViewport v;setup(v,s);v.show();QApplication::processEvents();
            require(v.isValid(),"contesto GL nativo per verifica dei cerchi");
            require(v.grabFramebuffer().save("/tmp/sketch-four-fixes/circle-center.png"),"immagine cerchio solo centro");
            v.sketchHover_={1,0};v.update();QApplication::processEvents();
            require(v.grabFramebuffer().save("/tmp/sketch-four-fixes/circle-hover.png"),"immagine quadranti in hover");
            v.hide();
        }
        std::cout<<"PASS sketch DOF drag, circle center/radius/hover, closed spline seam and deferred rebuild/save/Undo/Redo"<<std::endl;
    }

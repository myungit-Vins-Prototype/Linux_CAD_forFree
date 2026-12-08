// Incluso nel friend ViewportInteractionTest: esercita i veri gestori mouse.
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

    static void sketchEditOverlayFeedback() {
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

#ifdef FORGECAD_HAS_RHI
        using Pass = ForgeCad::Gui::RhiViewportFrame::Pass;
        const auto noArrows = view.buildRhiFrame();
#ifdef FORGECAD_TEST_BGFX
        const bool usesBgfx = dynamic_cast<const ForgeCad::Gui::BgfxViewport *>(view.directSurface_) != nullptr;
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
        const auto behind = view.buildRhiFrame();
        require(behind.batches[size_t(Pass::GuideFaces)].size() > noArrows.batches[size_t(Pass::GuideFaces)].size(),
                "punte degli assi nella passata delle guide");
        view.setAxesOnTop(true);
        const auto inFront = view.buildRhiFrame();
        require(inFront.batches[size_t(Pass::PickHighlight)].size() > noArrows.batches[size_t(Pass::PickHighlight)].size(),
                "punte degli assi nella passata in sovrimpressione");
        view.setAxesVisible(false);
        view.latticeTrialOutline_ = {{-3, -12, 0}, {3, -12, 0}};
        const auto lattice = view.buildRhiFrame();
        require(lattice.batches[size_t(Pass::PickHighlight)].size() > noArrows.batches[size_t(Pass::PickHighlight)].size(),
                "contorno della prova volumetrica nel frame RHI");
        view.latticeTrialOutline_.clear();
#endif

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

    static void sketchInteractionRegressions() {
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

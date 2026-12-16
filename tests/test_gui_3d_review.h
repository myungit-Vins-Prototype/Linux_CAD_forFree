// Incluso nel friend ViewportInteractionTest: regressioni GUI della review.
static void gui3dReviewRegressions(bool openGl) {
    // Il contratto della selezione e' la leggibilita', indipendentemente
    // dall'accento grafico. Esercita entrambe le palette dell'applicazione.
    for (bool dark : {false, true}) {
        QWidget owner;
        QPalette palette = owner.palette();
        palette.setColor(QPalette::Window, QColor(dark ? "#182330" : "#f4f8fc"));
        owner.setPalette(palette);
        FunctionDialogPanel panel(&owner, false);
        panel.setPanelOpacity(100);
        panel.ensurePolished();
        QComboBox field(&panel);
        field.addItem(QStringLiteral("Voce"));
        field.ensurePolished();
        const auto colors = panel.palette();
        for (auto group : {QPalette::Active, QPalette::Inactive}) {
            require(std::abs(colors.color(group, QPalette::Highlight).lightness()
                             - colors.color(group, QPalette::HighlightedText).lightness()) > 100,
                    "contrasto della selezione nei temi chiaro e scuro");
            require(std::abs(field.palette().color(group, QPalette::Base).lightness()
                             - field.palette().color(group, QPalette::Text).lightness()) > 100,
                    "contrasto dei campi nei temi chiaro e scuro");
        }
    }
    {
        CadViewport view;
        view.resize(800, 600);
        view.camera_.zoom_ = 20;
        QKeyEvent override(QEvent::ShortcutOverride, Qt::Key_Space, Qt::NoModifier);
        QApplication::sendEvent(&view, &override);
        require(override.isAccepted(), "il tasto pan prevale sulle scorciatoie della finestra");
        QKeyEvent down(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier);
        QApplication::sendEvent(&view, &down);
        const QPointF from(300, 250), to(360, 280);
        QMouseEvent press(QEvent::MouseButtonPress, from, from, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&view, &press);
        QMouseEvent move(QEvent::MouseMove, to, to, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&view, &move);
        require(view.panning_ && std::abs(view.camera_.panX_ - 2) < 1e-6
                    && std::abs(view.camera_.panY_ + 1) < 1e-6,
                "tasto pan e trascinamento aggiornano la camera nelle unita' della vista");
        QKeyEvent repeatedUp(QEvent::KeyRelease, Qt::Key_Space, Qt::NoModifier, QString(), true);
        QKeyEvent repeatedDown(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier, QString(), true);
        QApplication::sendEvent(&view, &repeatedUp);
        QApplication::sendEvent(&view, &repeatedDown);
        require(view.panKeyHeld_ && view.panning_ && view.cursor().shape() == Qt::ClosedHandCursor,
                "ripetizione del tasto conserva il trascinamento e la mano chiusa");
        QKeyEvent up(QEvent::KeyRelease, Qt::Key_Space, Qt::NoModifier);
        QApplication::sendEvent(&view, &up);
        require(!view.panKeyHeld_ && view.panning_, "rilascio del tasto conserva il pan fino al rilascio del mouse");
        QMouseEvent release(QEvent::MouseButtonRelease, to, to, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&view, &release);
        require(!view.panning_ && !view.panKeyHeld_ && view.cursor().shape() != Qt::ClosedHandCursor,
                "rilascio del mouse termina il pan");
        QApplication::sendEvent(&view, &down);
        QApplication::sendEvent(&view, &press);
        QFocusEvent lost(QEvent::FocusOut);
        QApplication::sendEvent(&view, &lost);
        require(!view.panKeyHeld_ && !view.panning_, "perdita del focus annulla i tasti trattenuti");
    }
    {
        // Confronta le cifre disegnate, non solo il valore numerico salvato.
        // Il suffisso e la posizione del cursore restano uguali.
        CadViewport view;
        view.setFeatureHandle(ExtrusionObject{},[](double){});
        auto *distance=view.featureHandleBox_;
        const QSignalBlocker blocker(distance);
        auto *line=distance->findChild<QLineEdit *>();
        require(line,"editor della freccia 3D");
        const auto digits=[&](int number,bool selected) {
            distance->setValue(number);
            if (selected) distance->selectAll();
            else line->setCursorPosition(0);
            const auto image=distance->grab().toImage();
            require(line->width()>=line->fontMetrics().horizontalAdvance(line->displayText()),
                    "spazio per cifre e unità nella quota 3D");
            return image;
        };
        const auto differs=[](const QImage &a,const QImage &b) {
            require(!a.isNull() && a.size()==b.size(),"area di testo della quota 3D");
            int changed=0;
            for (int y=0;y<a.height();++y) for (int x=0;x<a.width();++x)
                if (qAbs(qGray(a.pixel(x,y))-qGray(b.pixel(x,y)))>60) ++changed;
            return changed>5;
        };
        const auto normal=digits(88,false);
        require(differs(normal,digits(33,false)),"cifre visibili sulla freccia 3D");
        const auto selected=digits(88,true);
        require(differs(selected,digits(33,true)),"cifre selezionate visibili sulla freccia 3D");
        require(differs(normal,selected),"evidenziazione visibile sulla freccia 3D");
    }
    {
        PdfWindow window;
        auto &view = *window.viewport_;
        view.resize(800, 600);
        view.camera_.autoFit_ = false;
        view.camera_.zoom_ = 20;
        PrimitiveParameters box;
        box.size[0] = box.size[1] = box.size[2] = 4;
        require(view.createPrimitive(box, QStringLiteral("Sezione ruotata")).isEmpty(), "solido per la rotazione della sezione");
        auto *action = window.findChild<QAction *>("sectionViewAction");
        auto *reset = window.findChild<QPushButton *>("sectionResetOrientation");
        auto *offset = window.findChild<QDoubleSpinBox *>("sectionOffset");
        auto *visible = window.findChild<QCheckBox *>("sectionPlaneVisible");
        auto *inclination = window.findChild<QDoubleSpinBox *>("sectionInclination");
        auto *flip = window.findChild<QCheckBox *>("sectionFlipSide");
        require(action && reset && offset && visible && inclination && flip, "comandi Sezione 3D");
        auto *panel = dynamic_cast<FunctionDialogPanel *>(window.findChild<QDialog *>("sectionPanel"));
        require(panel && panel->isEmbedded() && !panel->isWindow() && panel->parentWidget()==&view &&
                !panel->isAncestorOf(inclination) && inclination->parentWidget()==&view,
                "pannello integrato con un solo campo angolare in vista");
        view.setFeatureHandle(ExtrusionObject{},[](double){});
        auto *distance=view.featureHandleBox_;
        require(inclination->buttonSymbols()==QAbstractSpinBox::NoButtons &&
                distance->buttonSymbols()==QAbstractSpinBox::NoButtons &&
                !inclination->styleSheet().isEmpty() && inclination->styleSheet()==distance->styleSheet(),
                "campi angolo e distanza con stile comune e senza pulsanti");
#ifdef Q_OS_MACOS
        require(!inclination->graphicsEffect() && !distance->graphicsEffect(), "testo diretto nelle quote 3D su macOS");
#else
        require(inclination->graphicsEffect() && distance->graphicsEffect(), "ombra delle quote 3D");
#endif
        const auto clickValue=[](QDoubleSpinBox *box) {
            auto *line=box->findChild<QLineEdit *>();
            require(line,"editor interno della quota");
            for (QWidget *target:{static_cast<QWidget *>(box),static_cast<QWidget *>(line)}) {
                line->deselect();
                const QPoint at=target==box ? QPoint(3,box->height()/2) : line->rect().center();
                for (auto type:{QEvent::MouseButtonPress,QEvent::MouseButtonRelease}) {
                    QMouseEvent event(type,at,target->mapToGlobal(at),Qt::LeftButton,
                                      type==QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,Qt::NoModifier);
                    QApplication::sendEvent(target,&event);
                    require(!box->cleanText().isEmpty() && line->selectedText()==box->cleanText(),
                            "un clic seleziona solo il valore numerico del gizmo");
                }
            }
        };
        const auto typeValue=[](QDoubleSpinBox *box) {
            for (int digit:{3,5}) {
                QKeyEvent key(QEvent::KeyPress,Qt::Key_0+digit,Qt::NoModifier,QString::number(digit));
                QApplication::sendEvent(box,&key);
            }
            QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
            QApplication::sendEvent(box,&enter);
        };
        const auto unit=distance->suffix();
        clickValue(distance);
        typeValue(distance);
        require(distance->value()==35. && distance->suffix()==unit,"sostituzione della quota con unità invariata");
        view.clearFeatureHandle();
        action->setChecked(true);
        offset->setValue(.75);
        require(view.sectionEnabled(), "sezione attiva");
        const QString zeroTilt = inclination->text();
        require(inclination->value() == 0. && zeroTilt.endsWith(QChar(u'°')), "inclinazione iniziale a zero");

        using Handle=CadViewport::SectionHandle;
        const auto layout=[&] {
            CadViewport::AxisGizmo g;
            require(view.layoutSectionGizmo(g),"gizmo di sezione nella vista");
            return g;
        };
        const auto drag = [&](QPointF from, QPointF to, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
            QMouseEvent press(QEvent::MouseButtonPress, from, from, Qt::LeftButton, Qt::LeftButton, modifiers);
            QApplication::sendEvent(&view, &press);
            require(view.sectionDrag_ != CadViewport::SectionHandle::None, "il puntatore afferra il manipolatore");
            const bool rotating = view.sectionRotationDragging();
            const QString before = inclination->text();
            QMouseEvent move(QEvent::MouseMove, to, to, Qt::NoButton, Qt::LeftButton, modifiers);
            QApplication::sendEvent(&view, &move);
            if (modifiers.testFlag(Qt::ShiftModifier)) require(view.sectionSnap_.has_value(), "Shift mostra il punto agganciato");
            require((inclination->text() != before) == rotating,
                    "il campo in vista aggiorna l'angolo durante la rotazione");
            QMouseEvent release(QEvent::MouseButtonRelease, to, to, Qt::LeftButton, Qt::NoButton, modifiers);
            QApplication::sendEvent(&view, &release);
            require(view.sectionDrag_ == CadViewport::SectionHandle::None && !view.sectionSnap_, "rilascio del manipolatore");
        };
        const auto checkNormalDrag=[&](int primary) {
            const auto g=layout();
            const auto normal=view.section_.normal;
            const auto direction=flip->isChecked() ? -normal : normal;
            const auto before=offset->value();
            for (int k=0;k<3;++k) {
                require(g.enabled(k)==(k==primary) &&
                        view.sectionHandleAt(g.arrows[k].toPoint())==(k==primary ? Handle(k) : Handle::None),
                        "solo la freccia normale è attiva anche invertendo il taglio");
                bool reachable=false;
                for (const auto &point:g.rings[k])
                    if (view.sectionHandleAt(point.toPoint())==Handle(k+3)) { reachable=true; break; }
                require(reachable==(k!=primary),"anello sulla normale bloccato, due anelli di inclinazione attivi");
                require(std::abs(QVector3D::dotProduct(g.axes[k],direction)-(k==primary?1.f:0.f))<1e-5f,
                        "terna solidale al piano inclinato");
            }
            const auto arrow=g.arrows[primary];
            drag(arrow,arrow+.2*(arrow-g.center));
            const double moved=offset->value()-before;
            require(moved>.1 && (view.section_.normal-normal).length()<1e-5 &&
                    (view.sectionCenter()-g.pivot-float(moved)*direction).length()<1e-4,
                    "la freccia trasla il piano lungo la normale senza variare angolo o verso");
            offset->setValue(before);
        };
        const QVector3D initial = view.section_.normal;
        for (const auto handle : {Handle::RotateX, Handle::RotateY}) {
            const bool faceOn = handle == Handle::RotateX;
            view.setViewFrame(QVector3D(0, 1, 0), faceOn ? QVector3D(1, 0, 0) : QVector3D(0, 0, 1));
            const int k=int(handle)-3;
            const auto arc=layout().rings[k];
            int start = 4;
            for (; start < 30 && view.sectionHandleAt(arc[start].toPoint()) != handle; ++start) {}
            require(start < 30, "anello selezionabile sia di fronte sia di taglio");
            const auto pivot=view.sectionCenter();
            QVector3D axis;
            axis[k]=1;
            drag(arc[start], arc[start + 10]);
            const auto normal = view.section_.normal;
            const float cosine = std::clamp(QVector3D::dotProduct(initial, normal), -1.f, 1.f);
            require(cosine < .996f, "l'anello cambia la normale del piano");
            const QString tilt = inclination->text();
            const double degrees = inclination->value();
            require(tilt.endsWith(QChar(u'°')) && std::abs(degrees - std::acos(cosine) * 180.0 / std::acos(-1.0)) < .001,
                    "i gradi riportano l'inclinazione rispetto al piano iniziale");
            flip->setChecked(!flip->isChecked());
            require(inclination->text() == tilt &&
                        (view.section_.normal + normal).length() < 1e-5,
                    "invertire il lato non cambia l'inclinazione");
            flip->setChecked(!flip->isChecked());
            require(std::abs(QVector3D::dotProduct(axis, normal)) < 1e-5f, "la rotazione conserva l'asse afferrato");
            require(std::abs(QVector3D::dotProduct(pivot - view.section_.point, normal)) < 1e-5f,
                    "il piano ruota attorno al punto afferrato");
            require(std::abs(offset->value() - .75) < 1e-6 &&
                        view.sectionRemoves(pivot + normal) && !view.sectionRemoves(pivot - normal),
                    "l'offset conserva la quota e il taglio segue la normale ruotata");

            checkNormalDrag(2);
            if (!faceOn) {
                const auto quad=view.sectionQuad();
                const auto edge=view.projectWorldPoint(quad[0]);
                require(view.sectionHandleAt(edge.toPoint())==Handle::Border,"bordo del piano inclinato selezionabile");
                drag(edge,edge+view.projectWorldPoint(pivot+normal)-view.projectWorldPoint(pivot));
                require(std::abs(offset->value()-.75)>.1 && (view.section_.normal-normal).length()<1e-5,
                        "il bordo trasla lungo la normale anche dopo la rotazione");
                offset->setValue(.75);
            }
            const auto editPivot = view.sectionCenter();
            inclination->setValue(23.75);
            const auto edited = view.section_.normal;
            const double expectedCosine = std::cos(23.75 * std::acos(-1.0) / 180.);
            require(std::abs(QVector3D::dotProduct(edited, initial) - expectedCosine) < 1e-5 &&
                        std::abs(inclination->value()-23.75)<1.e-4,
                    "il campo numerico ruota il piano e aggiorna il valore nel viewport");
            require(std::abs(QVector3D::dotProduct(edited, axis)) < 1e-5 &&
                        std::abs(QVector3D::dotProduct(editPivot - view.section_.point, edited)) < 1e-5,
                    "l'input numerico conserva direzione e perno");
            reset->click();
            require((view.section_.normal - initial).length() < 1e-5 && std::abs(offset->value() - .75) < 1e-6,
                    "ripristina orientamento mantenendo la posizione numerica");
            require(inclination->text() == zeroTilt && inclination->value()==0., "ripristino a zero gradi");
        }

        view.setViewFrame(QVector3D(1, 0, 0), QVector3D(0, 0, 1));
        flip->setChecked(false);
        const QPoint facePixel = view.projectWorldPoint({1.25f, 1.5f, 4.f}).toPoint();
        offset->setValue(2.);
        require(!view.sectionSnapAt(facePixel), "lo snap esclude le facce dietro la campitura");
        offset->setValue(5.);
        const QVector3D vertex(0, 0, 4);
        const auto vertexSnap = view.sectionSnapAt(view.projectWorldPoint(vertex).toPoint());
        require(vertexSnap && (*vertexSnap - vertex).length() < 1e-5f, "aggancio al vertice visibile davanti a quello nascosto");
        const auto edgeSnap = view.sectionSnapAt(view.projectWorldPoint({1, 0, 4}).toPoint());
        require(edgeSnap && std::abs(edgeSnap->y()) < 1e-5f && std::abs(edgeSnap->z() - 4) < 1e-5f,
                "aggancio allo spigolo nella geometria esatta");
        drag(layout().arrows[2], facePixel, Qt::ShiftModifier);
        require(std::abs(offset->value() - 4.) < 1e-5 && inclination->value() == 0.,
                "lo snap fa passare il piano per la faccia mantenendo l'inclinazione");

        // Vista frontale: la diagonale di riserva della normale coincide con X.
        view.setViewFrame(QVector3D(1, -1, 0).normalized(), QVector3D(0, 0, 1));
        checkNormalDrag(2);
        view.setViewFrame(QVector3D(1, -1, 0).normalized(), QVector3D(1, 1, 1).normalized());
        auto *planes=panel->findChild<QComboBox *>();
        require(planes && planes->itemText(0)=="Piano XY","scelta del piano di sezione");
        for (int index:{1,2,0}) {
            planes->setCurrentIndex(index);
            for (bool reverse:{true,false}) {
                flip->setChecked(reverse);
                checkNormalDrag(2-index);
                for (double angle:{23.75,90.,135.,180.}) {
                    inclination->setValue(angle);
                    require(std::abs(inclination->value()-angle)<1e-4,"inclinazione numerica applicata");
                    checkNormalDrag(2-index);
                }
                reset->click();
            }
        }
        // Dopo due rotazioni successive resta attivo lo stesso asse locale.
        for (int k:{0,1}) {
            const auto g=layout();
            int hit=1;
            while (hit<50 && view.sectionHandleAt(g.rings[k][hit].toPoint())!=Handle(k+3)) ++hit;
            require(hit<50,"anello di inclinazione selezionabile");
            drag(g.rings[k][hit],g.rings[k][hit+6]);
            require(std::abs(QVector3D::dotProduct(g.axes[k],view.section_.normal))<1e-5,
                    "rotazione attorno all'asse locale selezionato");
            checkNormalDrag(2);
        }
        reset->click();
        QImage gizmo(view.size(), QImage::Format_ARGB32_Premultiplied);
        gizmo.fill(Qt::transparent);
        {
            QPainter painter(&gizmo);
            view.drawSectionHandle(painter);
        }
        require(!inclination->isHidden() && view.rect().contains(inclination->geometry()) &&
                !inclination->geometry().contains(layout().center.toPoint()), "campo accanto al gizmo");
        panel->hide();
        require(!inclination->isHidden() && view.sectionEnabled(), "chiudere i parametri lascia il campo in vista");
        clickValue(inclination);
        typeValue(inclination);
        require(std::abs(inclination->value()-35.)<1e-4 &&
                std::abs(view.section_.normal.z()-std::cos(35.*std::acos(-1.)/180.))<1e-5,
                "digitare i gradi nella vista e premere Invio inclina il piano");
        reset->click();
        view.setAssemblyDocument(true);
        view.setAssemblyGizmoEnabled(true);
        view.selectObject(SceneObjectKind::Extrusion,0);
        require(!view.layoutAssemblyGizmo(),"la sezione ha priorità sul gizmo del componente");
        visible->setChecked(false);
        require(view.sectionEnabled() && !view.sectionHandlesAvailable() && inclination->isHidden(),"nascondi piano conserva il taglio");
        require(view.layoutAssemblyGizmo(),"nascondi piano ripristina il gizmo di assieme");
        view.assemblyGizmo_.pivot=view.sectionCenter();
        QImage assembly(view.size(),gizmo.format());
        assembly.fill(Qt::transparent);
        {
            QPainter painter(&assembly);
            view.drawAssemblyGizmo(painter);
        }
        require(assembly!=gizmo,"le frecce bloccate si distinguono da quelle dell'assieme");
        auto restricted=view.assemblyGizmo_;
        restricted.normalAxis=2;
        assembly.fill(Qt::transparent);
        {
            QPainter painter(&assembly);
            restricted.draw(painter,-1);
        }
        require(assembly==gizmo,"stessa grafica del gizmo di assieme a parità di assi attivi");
        const auto g=layout();
        for (int k=0;k<3;++k) {
            require(g.rings[k].size()==65 && view.assemblyHandleAt(g.arrows[k])==k,
                    "tre anelli e tre frecce XYZ con selezione condivisa");
        }
        action->setChecked(false);
        require(!view.sectionEnabled(), "spegnere la sezione arresta il taglio");
    }
    if (!openGl) {
        std::cout << "PASS GUI review: palette, tasto pan e manipolatore di sezione; OpenGL non richiesto" << std::endl;
        return;
    }
    require(QGuiApplication::platformName() != QStringLiteral("offscreen"), "la prova GL richiede una sessione grafica");
    QWidget firstWindow, secondWindow;
    firstWindow.resize(800, 600); secondWindow.resize(800, 600);
    auto *view = new CadViewport(&firstWindow);
    view->resize(800, 600);
    view->setReferencePlanesVisible(false);
    view->setAxesVisible(false);
    view->setGridVisible(false);
    PrimitiveParameters box; box.size[0] = box.size[1] = box.size[2] = 4;
    require(view->createPrimitive(box, QStringLiteral("Contesto GL")).isEmpty(), "corpo per la ricreazione GL");
    view->setViewPreset(4);
    view->fitAll();
    view->setGlassPanel(0x1234, QRect(20, 20, 200, 160), 14, 16, true);
    firstWindow.show(); view->show();
    const auto capture = [&] {
        view->update();
        for (int i = 0; i < 4; ++i) QApplication::processEvents();
        require(view->isValid(), "contesto OpenGL valido");
        const auto image = view->grabFramebuffer();
        require(!image.isNull() && view->gpuGlassAvailable()
                    && view->glassCompositor_.glassSource_ && view->glassCompositor_.glassSource_->isValid()
                    && view->glassCompositor_.glassPing_ && view->glassCompositor_.glassPing_->isValid()
                    && view->glassCompositor_.glassBlur_ && view->glassCompositor_.glassBlur_->isValid(),
                "shader e framebuffer del vetro creati nel contesto corrente");
        require(view->gpuPickBody(QPoint(view->width() / 2, view->height() / 2)) == 0,
                "picking GPU del corpo dopo il rendering");
        view->makeCurrent();
        require(view->glGetError() == GL_NO_ERROR, "rendering e picking senza errori GL");
        view->doneCurrent();
        return image;
    };
    const auto initial = capture();
    const auto qaDirectory = qEnvironmentVariable("FORGECAD_GUI_REVIEW_QA_DIR");
    if (!qaDirectory.isEmpty())
        require(QDir().mkpath(qaDirectory) && initial.save(QDir(qaDirectory).filePath(QStringLiteral("initial.png"))),
                "cattura iniziale della review GUI");
    view->makeCurrent();
    std::cout << "GL " << reinterpret_cast<const char *>(view->glGetString(GL_RENDERER))
              << " | " << reinterpret_cast<const char *>(view->glGetString(GL_VERSION)) << std::endl;
    view->doneCurrent();
    const QPoint center(view->width() / 2, view->height() / 2);
    const quint64 frameBeforeChanges = view->renderedFrameSerial();
    view->setModelBodyVisible(view->modelBodyIndexForFeature(0), false);
    require(view->gpuPickBody(center) == -1 && view->pickSceneObject(center, false).kind == SceneObjectKind::None,
            "corpo nascosto non selezionabile anche prima del repaint");
    view->setModelBodyVisible(view->modelBodyIndexForFeature(0), true);
    require(view->gpuPickBody(center) == 0, "corpo nuovamente visibile selezionabile prima del repaint");
    view->pickBodies_ = {1};
    require(view->gpuPickBody(center) == -1, "filtro di selezione aggiornato prima del repaint");
    view->pickBodies_.clear();
    require(view->gpuPickBody(center) == 0, "rimozione del filtro di selezione prima del repaint");
    const QPointF panEnd = QPointF(center) + QPointF(2 * view->width(), 0);
    QMouseEvent panPress(QEvent::MouseButtonPress, center, center, Qt::MiddleButton, Qt::MiddleButton, Qt::NoModifier);
    QMouseEvent panMove(QEvent::MouseMove, panEnd, panEnd, Qt::NoButton, Qt::MiddleButton, Qt::NoModifier);
    QMouseEvent panRelease(QEvent::MouseButtonRelease, panEnd, panEnd, Qt::MiddleButton, Qt::NoButton, Qt::NoModifier);
    const double originalPan = view->camera_.panX_;
    QApplication::sendEvent(view, &panPress);
    QApplication::sendEvent(view, &panMove);
    QApplication::sendEvent(view, &panRelease);
    require(view->gpuPickBody(center) == -1 && view->pickSceneObject(center, false).kind == SceneObjectKind::None,
            "camera spostata non seleziona la vecchia proiezione prima del repaint");
    view->camera_.panX_ = originalPan;
    const auto originalDisplay = view->extrusions_[0].display;
    auto &display = view->extrusions_[0].display;
    display.instancedBase = std::make_shared<BodyDisplay>(originalDisplay);
    display.instanceTransforms = {QMatrix4x4()};
    require(view->gpuPickBody(center) == 0, "picking di un'istanza senza repaint");
    display.instanceTransforms[0].translate(100, 0, 0);
    require(view->gpuPickBody(center) == -1, "trasformazione dell'istanza aggiornata prima del repaint");
    display = originalDisplay;
    require(view->renderedFrameSerial() == frameBeforeChanges, "regressioni picking esercitate senza un nuovo frame");
    capture();
    for (int move = 0; move < 2; ++move) {
        QPointer<QOpenGLContext> oldContext(view->context());
        bool destroyed = false, resourcesCleared = false;
        const auto connection = QObject::connect(oldContext, &QOpenGLContext::aboutToBeDestroyed, &firstWindow, [&] {
            destroyed = true;
            resourcesCleared = !view->gpuGlassAvailable() && !view->glassCompositor_.glassShader_
                && !view->glassCompositor_.glassSource_ && !view->glassCompositor_.glassPing_
                && !view->glassCompositor_.glassBlur_;
        }, Qt::DirectConnection);
        QWidget *destination = move == 0 ? &secondWindow : &firstWindow;
        view->setParent(destination);
        view->resize(800, 600); destination->show(); view->show();
        const auto recreated = capture();
        if (!qaDirectory.isEmpty())
            require(recreated.save(QDir(qaDirectory).filePath(QStringLiteral("recreated-%1.png").arg(move + 1))),
                    "cattura dopo la ricreazione del contesto GL");
        require(destroyed && oldContext.isNull() && resourcesCleared,
                "distruzione del vecchio contesto libera tutte le risorse del vetro");
        require(recreated.size() == initial.size(), "dimensione del framebuffer conservata dopo il cambio finestra");
        require(view->glassCompositor_.glassPanels_.contains(0x1234), "pannelli conservati dopo la ricreazione GL");
        QObject::disconnect(connection);
    }
    delete view;
    std::cout << "PASS GUI review: palette, pan, picking prima del repaint e due ricreazioni reali del contesto GL" << std::endl;
}
